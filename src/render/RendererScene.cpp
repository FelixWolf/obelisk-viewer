// Scene rendering: pipelines for the four material families, the HDR + depth
// pass, tonemapping into the swapchain, and screenshots.

#include "RendererPasses.hpp"
#include "RendererPipelines.hpp"
#include "viewer/render/Clusters.hpp"
#include "viewer/render/Renderer.hpp"
#include "viewer/render/ShadowCascades.hpp"

#include "viewer/core/Log.hpp"
#include "viewer/render/ShaderBytecode.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_timer.h>

#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <span>
#include <tuple>

namespace viewer::render
{

namespace
{

// Dynamic exposure's luminance and exposure maps.
constexpr SDL_GPUTextureFormat kExposureFormat = SDL_GPU_TEXTUREFORMAT_R16_FLOAT;

// Data for the shaders (RendererPasses.hpp has the blocks they share); must
// match them.
// An object draw's data, std430 (common.glsl DrawData): one storage buffer
// holds every draw's, so drawing needs no uniform pushes per draw.
struct DrawData
{
    glm::mat4 model;
    glm::mat4 normalMatrix;
    glm::vec4 uvRow0;
    glm::vec4 uvRow1;
    glm::vec4 material[3];
    glm::uvec4 skin;
    glm::vec4 mapUv[4]; // normal map's rows, then the specular map's
};
static_assert(sizeof(DrawData) == 288);
// Material family and anything else that picks the pipeline (2 bits).
uint64_t materialKind(const ObjectDraw& draw)
{
    if(const auto* t = std::get_if<PbrMaterial>(&draw.material))
    {
        return t->doubleSided ? 3 : 1;
    }
    return 0;
}

// One local light, std430 (lights.glsl LocalLight).
struct LightData
{
    glm::vec4 positionRange;
    glm::vec4 colorFalloff;
    glm::mat4 projector;
    glm::vec4 originLayer;
    glm::vec4 axisFocus;
    glm::vec4 projectorParams;
};
struct TonemapFS
{
    glm::vec4 settings;
    // How far can be seen (SightLimit): from the view's depth back to the
    // scene, the fog's center (w: on), its distances and alphas, its color.
    glm::mat4 inverseViewProjection;
    glm::vec4 sightCenter;
    glm::vec4 sightRange; // min distance, max distance, min alpha, max alpha
    glm::vec4 sightColor;
};
struct FxaaFS
{
    glm::vec4 settings;
    float steps[12];
};

// FXAA 3.11's quality presets 12, 25 and 39, by strength.
constexpr FxaaFS kFxaaPresets[] = {
    {{0.166f, 0.0833f, 0.5f, 5.0f}, {1.0f, 1.5f, 2.0f, 4.0f, 12.0f}},
    {{0.125f, 0.0625f, 0.75f, 8.0f}, {1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 8.0f}},
    {{0.063f, 0.0312f, 1.0f, 12.0f},
     {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.5f, 2.0f, 2.0f, 2.0f, 2.0f, 4.0f, 8.0f}},
};
struct ExposureFS
{
    glm::vec4 params;  // luminance taken as bright, least and most exposure, speed error
    glm::vec4 params2; // seconds since last frame, 1 if last frame's is valid, speed target
};

// Vertex layouts.
// Object layouts have a second, per-instance buffer: the draw indices
// 0, 1, 2, ..., so a draw drawn as instance N reads draw data N.
const SDL_GPUVertexBufferDescription objectBuffers[] = {
    {0, sizeof(ObjectVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0},
    {1, sizeof(uint32_t), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0},
};
const SDL_GPUVertexAttribute objectAttributes[] = {
    {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(ObjectVertex, position)},
    {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(ObjectVertex, normal)},
    {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(ObjectVertex, tangent)},
    {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(ObjectVertex, uv)},
    {4, 1, SDL_GPU_VERTEXELEMENTFORMAT_UINT, 0},
};
const SDL_GPUVertexBufferDescription skinnedBuffers[] = {
    {0, sizeof(SkinnedVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0},
    {1, sizeof(uint32_t), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0},
};
const SDL_GPUVertexAttribute skinnedAttributes[] = {
    {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SkinnedVertex, position)},
    {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SkinnedVertex, normal)},
    {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SkinnedVertex, tangent)},
    {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SkinnedVertex, uv)},
    {4, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, offsetof(SkinnedVertex, joints)},
    {5, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(SkinnedVertex, weights)},
    {6, 1, SDL_GPU_VERTEXELEMENTFORMAT_UINT, 0},
};
const SDL_GPUVertexBufferDescription terrainBuffer = {0, sizeof(TerrainVertex),
                                                      SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
const SDL_GPUVertexAttribute terrainAttributes[] = {
    {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(TerrainVertex, position)},
    {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(TerrainVertex, normal)},
    {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(TerrainVertex, blend)},
};

constexpr auto kObject = VertexLayout::Object;
constexpr auto kSkinned = VertexLayout::Skinned;
constexpr auto kTerrain = VertexLayout::Terrain;

// An object's or terrain's pipeline; `coverage`: alpha to coverage.
SDL_GPUGraphicsPipeline* surfacePipeline(SDL_GPUDevice* device, SDL_GPUTextureFormat depthFormat,
                                         SDL_GPUShader* vert, SDL_GPUShader* frag,
                                         VertexLayout layout, const char* name, bool blend,
                                         bool bothSides, SDL_GPUTextureFormat format,
                                         uint32_t samples = 1, bool coverage = false)
{
    if(!vert || !frag)
    {
        return nullptr;
    }
    SDL_GPUColorTargetDescription targets[2] = {};
    SDL_GPUColorTargetDescription& color = targets[0];
    color.format = format;
    if(blend)
    {
        color.blend_state.enable_blend = true;
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    }

    SDL_GPUGraphicsPipelineCreateInfo info = {};
    info.vertex_shader = vert;
    info.fragment_shader = frag;
    info.vertex_input_state.num_vertex_buffers = layout == VertexLayout::Terrain ? 1 : 2;
    switch(layout)
    {
    case VertexLayout::Object:
        info.vertex_input_state.vertex_buffer_descriptions = objectBuffers;
        info.vertex_input_state.vertex_attributes = objectAttributes;
        info.vertex_input_state.num_vertex_attributes =
            static_cast<Uint32>(std::size(objectAttributes));
        break;
    case VertexLayout::Skinned:
        info.vertex_input_state.vertex_buffer_descriptions = skinnedBuffers;
        info.vertex_input_state.vertex_attributes = skinnedAttributes;
        info.vertex_input_state.num_vertex_attributes =
            static_cast<Uint32>(std::size(skinnedAttributes));
        break;
    case VertexLayout::Terrain:
        info.vertex_input_state.vertex_buffer_descriptions = &terrainBuffer;
        info.vertex_input_state.vertex_attributes = terrainAttributes;
        info.vertex_input_state.num_vertex_attributes =
            static_cast<Uint32>(std::size(terrainAttributes));
        break;
    }
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
    info.rasterizer_state.cull_mode = bothSides ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.depth_stencil_state.enable_depth_test = true;
    // Blended rigged mesh writes depth, as the official viewer's: it's
    // drawn in attachment order, and later layers must stay behind
    // earlier ones on the same body.
    info.depth_stencil_state.enable_depth_write = !blend || layout == VertexLayout::Skinned;
    // Less or equal, as the official viewer: layers made of the same
    // geometry (a plate over a body) show the later one, not a mix.
    info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    setSceneTargets(info, targets, samples);
    info.target_info.has_depth_stencil_target = true;
    info.target_info.depth_stencil_format = depthFormat;
    info.multisample_state.sample_count = sampleCount(samples);
    info.multisample_state.enable_alpha_to_coverage = coverage && samples > 1;
    SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device, &info);
    if(!pipeline)
    {
        log::error("creating the {} pipeline failed: {}", name, SDL_GetError());
    }
    return pipeline;
}

} // namespace

bool Renderer::createPipelines()
{
    pipelines_ = std::make_unique<Pipelines>();
    Pipelines& p = *pipelines_;
    p.device = device_;

    depthFormat_ = SDL_GPUTextureSupportsFormat(device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                                SDL_GPU_TEXTURETYPE_2D,
                                                SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                       ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                       : SDL_GPU_TEXTUREFORMAT_D24_UNORM;

    using namespace shaders;
    SDL_GPUShader* objectVert =
        createShader(device_, {kObjectVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 1}, "object.vert");
    SDL_GPUShader* skinnedVert =
        createShader(device_, {kSkinnedVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1, 2}, "skinned.vert");
    SDL_GPUShader* blinnPhongFrag = createShader(
        device_, {kBlinnphongFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 9, 1, 4}, "blinnphong.frag");
    SDL_GPUShader* pbrFrag =
        createShader(device_, {kPbrFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 10, 1, 4}, "pbr.frag");
    SDL_GPUShader* terrainVert =
        createShader(device_, {kTerrainVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 2}, "terrain.vert");
    SDL_GPUShader* terrainBlinnPhongFrag =
        createShader(device_, {kTerrainBlinnphongFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 8, 1, 3},
                     "terrain_blinnphong.frag");
    SDL_GPUShader* terrainPbrFrag = createShader(
        device_, {kTerrainPbrFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 11, 2, 3}, "terrain_pbr.frag");
    SDL_GPUShader* fullscreenVert = createShader(
        device_, {kFullscreenVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0}, "fullscreen.vert");
    SDL_GPUShader* tonemapFrag =
        createShader(device_, {kTonemapFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1}, "tonemap.frag");
    SDL_GPUShader* fxaaFrag =
        createShader(device_, {kFxaaFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "fxaa.frag");
    SDL_GPUShader* glowMaskFrag = createShader(
        device_, {kGlowMaskFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 1}, "glow_mask.frag");
    SDL_GPUShader* glowExtractFrag = createShader(
        device_, {kGlowExtractFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 1}, "glow_extract.frag");
    SDL_GPUShader* occlusionReduceFrag =
        createShader(device_, {kOcclusionReduceFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1},
                     "occlusion_reduce.frag");
    SDL_GPUShader* glowBlurFrag = createShader(
        device_, {kGlowBlurFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "glow_blur.frag");
    SDL_GPUShader* luminanceFrag = createShader(
        device_, {kLuminanceFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0}, "luminance.frag");
    SDL_GPUShader* exposureFrag =
        createShader(device_, {kExposureFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 1}, "exposure.frag");
    SDL_GPUShader* shadowFrag =
        createShader(device_, {kShadowFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0}, "shadow.frag");
    SDL_GPUShader* shadowMaskedFrag = createShader(
        device_, {kShadowMaskedFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1}, "shadow_masked.frag");
    SDL_GPUShader* skyFrag =
        createShader(device_, {kSkyFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 3, 2}, "sky.frag");
    SDL_GPUShader* probeRadianceFrag = createShader(
        device_, {kProbeRadianceFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "probe_radiance.frag");
    SDL_GPUShader* probeIrradianceFrag =
        createShader(device_, {kProbeIrradianceFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1},
                     "probe_irradiance.frag");
    SDL_GPUShader* outlineMaskFrag = createShader(
        device_, {kOutlineMaskFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0}, "outline_mask.frag");
    SDL_GPUShader* outlineFrag =
        createShader(device_, {kOutlineFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "outline.frag");
    SDL_GPUShader* labelVert =
        createShader(device_, {kLabelVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0}, "label.vert");
    SDL_GPUShader* waterVert =
        createShader(device_, {kWaterVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1}, "water.vert");
    SDL_GPUShader* waterFrag =
        createShader(device_, {kWaterFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 8, 2, 2}, "water.frag");
    // The water mask: one channel, its own depth (the water's squares
    // against the exclusion surfaces only), both sides.
    SDL_GPUShader* waterMaskFrag = createShader(
        device_, {kWaterMaskFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 1}, "water_mask.frag");
    SDL_GPUShader* waterMaskObjectVert =
        createShader(device_, {kWaterMaskObjectVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 2},
                     "water_mask_object.vert");
    if(waterVert && waterMaskFrag && waterMaskObjectVert)
    {
        SDL_GPUColorTargetDescription mask = {};
        mask.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.fragment_shader = waterMaskFrag;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.vertex_input_state.num_vertex_attributes = 1;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = &mask;
        info.target_info.num_color_targets = 1;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        const SDL_GPUVertexAttribute position = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
        info.vertex_input_state.vertex_attributes = &position;
        const SDL_GPUVertexBufferDescription squares = {0, sizeof(glm::vec3),
                                                        SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        info.vertex_input_state.vertex_buffer_descriptions = &squares;
        info.vertex_shader = waterVert;
        p.waterMask = SDL_CreateGPUGraphicsPipeline(device_, &info);
        const SDL_GPUVertexBufferDescription objects = {0, sizeof(ObjectVertex),
                                                        SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        info.vertex_input_state.vertex_buffer_descriptions = &objects;
        info.vertex_shader = waterMaskObjectVert;
        p.waterMaskObject = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!p.waterMask || !p.waterMaskObject)
        {
            log::error("creating the water mask pipelines failed: {}", SDL_GetError());
        }
    }
    for(SDL_GPUShader* shader : {waterMaskFrag, waterMaskObjectVert})
    {
        if(shader)
        {
            SDL_ReleaseGPUShader(device_, shader);
        }
    }
    // Particles' (kept: their pipelines are made as blends are needed).
    p.particleVert =
        createShader(device_, {kParticleVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1}, "particle.vert");
    p.particleFrag = createShader(device_, {kParticleFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1, 2},
                                  "particle.frag");
    p.particleGlowFrag = createShader(
        device_, {kParticleGlowFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0}, "particle_glow.frag");
    SDL_GPUShader* labelFrag =
        createShader(device_, {kLabelFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0}, "label.frag");
    SDL_GPUShader* panelImageFrag = createShader(
        device_, {kPanelImageFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0}, "panel_image.frag");
    SDL_GPUShader* pickFrag =
        createShader(device_, {kPickFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1}, "pick.frag");
    SDL_GPUShader* hudLegacyFrag = createShader(
        device_, {kHudLegacyFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1}, "hud_legacy.frag");
    SDL_GPUShader* hudPbrFrag =
        createShader(device_, {kHudPbrFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 1}, "hud_pbr.frag");
    SDL_GPUShader* hudCompositeFrag = createShader(
        device_, {kHudCompositeFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "hud_composite.frag");
    SDL_GPUShader* hudPanelVert =
        createShader(device_, {kHudPanelVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1}, "hud_panel.vert");
    SDL_GPUShader* hudPanelFrag = createShader(
        device_, {kHudPanelFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0}, "hud_panel.frag");
    SDL_GPUShader* impostorVert =
        createShader(device_, {kImpostorVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 1}, "impostor.vert");
    SDL_GPUShader* impostorFrag =
        createShader(device_, {kImpostorFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1}, "impostor.frag");
    p.eyeCopyVert = createShader(device_, {kFullscreenVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0},
                                 "fullscreen.vert");
    p.eyeCopyFrag =
        createShader(device_, {kEyeCopyFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1}, "eye_copy.frag");
    SDL_GPUShader* depthResolveFrag = createShader(
        device_, {kDepthResolveFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0}, "depth_resolve.frag");
    SDL_GPUShader* brdfTableFrag = createShader(
        device_, {kBrdfTableFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0}, "brdf_table.frag");

    // HUD attachments: opaque [0] and blended [1], into the HUD image.
    for(int blend = 0; blend < 2; blend++)
    {
        p.hudLegacy[blend] =
            surfacePipeline(device_, depthFormat_, objectVert, hudLegacyFrag, kObject,
                            "HUD (legacy)", blend != 0, false, kHudFormat);
        p.hudPbr[blend] = surfacePipeline(device_, depthFormat_, objectVert, hudPbrFrag, kObject,
                                          "HUD (PBR)", blend != 0, false, kHudFormat);
    }

    if(fullscreenVert && tonemapFrag)
    {
        SDL_GPUColorTargetDescription color = {};
        color.format = swapchainFormat();
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = tonemapFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        p.tonemap = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!p.tonemap)
        {
            log::error("creating the tonemap pipeline failed: {}", SDL_GetError());
        }
        if(fxaaFrag)
        {
            info.fragment_shader = fxaaFrag;
            p.fxaa = SDL_CreateGPUGraphicsPipeline(device_, &info);
            if(!p.fxaa)
            {
                log::error("creating the FXAA pipeline failed: {}", SDL_GetError());
            }
        }
    }
    // Dynamic exposure's passes: one value per pixel, half floats.
    auto exposurePipeline = [&](SDL_GPUShader* frag, const char* name) -> SDL_GPUGraphicsPipeline*
    {
        if(!fullscreenVert || !frag)
        {
            return nullptr;
        }
        SDL_GPUColorTargetDescription color = {};
        color.format = kExposureFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = frag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!pipeline)
        {
            log::error("creating the {} pipeline failed: {}", name, SDL_GetError());
        }
        return pipeline;
    };
    p.luminance = exposurePipeline(luminanceFrag, "luminance");
    p.exposure = exposurePipeline(exposureFrag, "exposure");
    // Reflection probes: full-screen passes into a cube face (HDR), and the
    // split-sum table (two half floats).
    auto fullscreenPipeline = [&](SDL_GPUShader* frag, SDL_GPUTextureFormat format,
                                  const char* name) -> SDL_GPUGraphicsPipeline*
    {
        if(!fullscreenVert || !frag)
        {
            return nullptr;
        }
        SDL_GPUColorTargetDescription color = {};
        color.format = format;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = frag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!pipeline)
        {
            log::error("creating the {} pipeline failed: {}", name, SDL_GetError());
        }
        return pipeline;
    };
    p.probeRadiance = fullscreenPipeline(probeRadianceFrag, kHdrFormat, "probe radiance");
    p.probeIrradiance = fullscreenPipeline(probeIrradianceFrag, kHdrFormat, "probe irradiance");
    p.brdfTable =
        fullscreenPipeline(brdfTableFrag, SDL_GPU_TEXTUREFORMAT_R16G16_FLOAT, "BRDF table");

    // The HUD image, premultiplied: over the view (the swapchain) and on a
    // panel in the scene (HDR, depth tested, both sides).
    SDL_GPUColorTargetDescription premultiplied = {};
    premultiplied.blend_state.enable_blend = true;
    premultiplied.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    premultiplied.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    premultiplied.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    premultiplied.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    premultiplied.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    premultiplied.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    if(fullscreenVert && hudCompositeFrag)
    {
        SDL_GPUColorTargetDescription color = premultiplied;
        color.format = swapchainFormat();
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = hudCompositeFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        p.hudComposite = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    // Picking: four targets (pick id, then position, normal and binormal
    // with the texture coordinates in their w); faces' back sides culled as
    // when they're drawn (a face turned away isn't hit, on the HUD as in
    // the world), but for double-sided materials.
    if(objectVert && pickFrag)
    {
        SDL_GPUColorTargetDescription colors[4] = {};
        colors[0].format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_UINT;
        for(int i = 1; i < 4; i++)
        {
            colors[i].format = SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT;
        }
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.fragment_shader = pickFrag;
        info.vertex_input_state.num_vertex_buffers = 2;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = colors;
        info.target_info.num_color_targets = 4;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        for(int skinned = 0; skinned < 2; skinned++)
        {
            if(skinned && !skinnedVert)
            {
                break;
            }
            info.vertex_shader = skinned ? skinnedVert : objectVert;
            info.vertex_input_state.vertex_buffer_descriptions =
                skinned ? skinnedBuffers : objectBuffers;
            info.vertex_input_state.vertex_attributes =
                skinned ? skinnedAttributes : objectAttributes;
            info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(
                skinned ? std::size(skinnedAttributes) : std::size(objectAttributes));
            for(int bothSides = 0; bothSides < 2; bothSides++)
            {
                info.rasterizer_state.cull_mode =
                    bothSides ? SDL_GPU_CULLMODE_NONE : SDL_GPU_CULLMODE_BACK;
                p.pick[skinned * 2 + bothSides] = SDL_CreateGPUGraphicsPipeline(device_, &info);
            }
        }
    }
    // The outline: the prim's mask (depth tested against the view, both
    // sides), then the outline over the view (blended).
    if(objectVert && outlineMaskFrag)
    {
        SDL_GPUColorTargetDescription color = {};
        color.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = objectVert;
        info.fragment_shader = outlineMaskFrag;
        info.vertex_input_state.num_vertex_buffers = 2;
        info.vertex_input_state.vertex_buffer_descriptions = objectBuffers;
        info.vertex_input_state.vertex_attributes = objectAttributes;
        info.vertex_input_state.num_vertex_attributes =
            static_cast<Uint32>(std::size(objectAttributes));
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = false;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        p.outlineMask = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    // Glow: the mask adds up (depth tested against the view, both sides of
    // faces); the glow image and its blurring overwrite.
    for(const bool skinned : {false, true})
    {
        SDL_GPUShader* vert = skinned ? skinnedVert : objectVert;
        if(!vert || !glowMaskFrag)
        {
            break;
        }
        SDL_GPUColorTargetDescription color = {};
        color.format = kGlowMaskFormat;
        color.blend_state.enable_blend = true;
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = vert;
        info.fragment_shader = glowMaskFrag;
        info.vertex_input_state.num_vertex_buffers = 2;
        info.vertex_input_state.vertex_buffer_descriptions =
            skinned ? skinnedBuffers : objectBuffers;
        info.vertex_input_state.vertex_attributes = skinned ? skinnedAttributes : objectAttributes;
        info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(
            skinned ? std::size(skinnedAttributes) : std::size(objectAttributes));
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = false;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        (skinned ? p.glowMaskSkinned : p.glowMask) = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    for(SDL_GPUShader* frag : {glowExtractFrag, glowBlurFrag})
    {
        if(!fullscreenVert || !frag)
        {
            break;
        }
        SDL_GPUColorTargetDescription color = {};
        color.format = kGlowFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = frag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        (frag == glowExtractFrag ? p.glowExtract : p.glowBlur) =
            SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if(fullscreenVert && occlusionReduceFrag)
    {
        SDL_GPUColorTargetDescription color = {};
        color.format = kOcclusionFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = occlusionReduceFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        p.occlusionReduce = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!p.occlusionReduce)
        {
            log::error("creating the occlusion pipeline failed: {}", SDL_GetError());
        }
    }
    if(!p.glowMask || !p.glowMaskSkinned || !p.glowExtract || !p.glowBlur)
    {
        log::error("creating the glow pipelines failed: {}", SDL_GetError());
    }

    // Labels (and panels, pointer lines): glyph quads (clip space position,
    // atlas coordinates, color, flags), premultiplied.
    if(labelVert && labelFrag)
    {
        const SDL_GPUVertexBufferDescription buffer = {0, 32, SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        const SDL_GPUVertexAttribute attributes[] = {
            {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0},
            {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 16},
            {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, 24},
            {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT, 28},
        };
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = labelVert;
        info.fragment_shader = labelFrag;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.vertex_input_state.vertex_buffer_descriptions = &buffer;
        info.vertex_input_state.vertex_attributes = attributes;
        info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(std::size(attributes));
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.num_color_targets = 1;

        SDL_GPUColorTargetDescription color = premultiplied;
        color.format = swapchainFormat();
        info.target_info.color_target_descriptions = &color;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = false;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        p.label = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(panelImageFrag)
        {
            info.fragment_shader = panelImageFrag;
            p.panelImage = SDL_CreateGPUGraphicsPipeline(device_, &info);
            info.fragment_shader = labelFrag;
        }

        SDL_GPUColorTargetDescription hudColor = premultiplied;
        hudColor.format = kHudFormat;
        info.target_info.color_target_descriptions = &hudColor;
        info.depth_stencil_state = {};
        info.target_info.has_depth_stencil_target = false;
        info.target_info.depth_stencil_format = SDL_GPU_TEXTUREFORMAT_INVALID;
        p.hudLabel = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if(fullscreenVert && outlineFrag)
    {
        SDL_GPUColorTargetDescription color = {};
        color.format = swapchainFormat();
        color.blend_state.enable_blend = true;
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = outlineFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.target_info.color_target_descriptions = &color;
        info.target_info.num_color_targets = 1;
        p.outline = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if(!p.hudComposite || !p.pick[0] || !p.pick[1] || !p.pick[2] || !p.pick[3] || !p.outlineMask || !p.outline || !p.label ||
       !p.hudLabel || !p.panelImage)
    {
        log::error("creating the HUD pipelines failed: {}", SDL_GetError());
    }

    // Shadow maps: depth only, both sides of every face (prims are often
    // open, and thin), pushed back a little against self-shadowing.
    auto shadowPipeline = [&](SDL_GPUShader* vert, SDL_GPUShader* frag, VertexLayout layout,
                              const char* name) -> SDL_GPUGraphicsPipeline*
    {
        if(!vert || !frag)
        {
            return nullptr;
        }
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = vert;
        info.fragment_shader = frag;
        info.vertex_input_state.num_vertex_buffers = layout == VertexLayout::Terrain ? 1 : 2;
        switch(layout)
        {
        case VertexLayout::Object:
            info.vertex_input_state.vertex_buffer_descriptions = objectBuffers;
            info.vertex_input_state.vertex_attributes = objectAttributes;
            info.vertex_input_state.num_vertex_attributes =
                static_cast<Uint32>(std::size(objectAttributes));
            break;
        case VertexLayout::Skinned:
            info.vertex_input_state.vertex_buffer_descriptions = skinnedBuffers;
            info.vertex_input_state.vertex_attributes = skinnedAttributes;
            info.vertex_input_state.num_vertex_attributes =
                static_cast<Uint32>(std::size(skinnedAttributes));
            break;
        case VertexLayout::Terrain:
            info.vertex_input_state.vertex_buffer_descriptions = &terrainBuffer;
            info.vertex_input_state.vertex_attributes = terrainAttributes;
            info.vertex_input_state.num_vertex_attributes =
                static_cast<Uint32>(std::size(terrainAttributes));
            break;
        }
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.rasterizer_state.enable_depth_bias = true;
        info.rasterizer_state.depth_bias_constant_factor = 1.0f;
        info.rasterizer_state.depth_bias_slope_factor = 2.0f;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        info.target_info.num_color_targets = 0;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = shadowFormat_;
        SDL_GPUGraphicsPipeline* pipeline = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!pipeline)
        {
            log::error("creating the {} pipeline failed: {}", name, SDL_GetError());
        }
        return pipeline;
    };
    shadowFormat_ = SDL_GPUTextureSupportsFormat(
                        device_, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D_ARRAY,
                        SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D16_UNORM;
    p.shadowObject = shadowPipeline(objectVert, shadowFrag, kObject, "shadow");
    p.shadowObjectMasked = shadowPipeline(objectVert, shadowMaskedFrag, kObject, "shadow (masked)");
    p.shadowSkinned = shadowPipeline(skinnedVert, shadowFrag, kSkinned, "shadow (skinned)");
    p.shadowSkinnedMasked =
        shadowPipeline(skinnedVert, shadowMaskedFrag, kSkinned, "shadow (skinned, masked)");
    p.shadowTerrain = shadowPipeline(terrainVert, shadowFrag, kTerrain, "shadow (terrain)");

    for(SDL_GPUShader* s :
        {tonemapFrag,   fxaaFrag,           luminanceFrag,     exposureFrag,
         shadowFrag,    shadowMaskedFrag,   probeRadianceFrag, probeIrradianceFrag,
         brdfTableFrag, hudLegacyFrag,      hudPbrFrag,        hudCompositeFrag,
         pickFrag,      outlineMaskFrag,    outlineFrag,       labelVert,
         labelFrag,     panelImageFrag,     glowMaskFrag,      glowExtractFrag,
         glowBlurFrag,  occlusionReduceFrag})
    {
        if(s)
        {
            SDL_ReleaseGPUShader(device_, s);
        }
    }

    if(fullscreenVert && depthResolveFrag)
    {
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = depthResolveFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true; // to write it
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_ALWAYS;
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        p.depthResolve = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if(depthResolveFrag)
    {
        SDL_ReleaseGPUShader(device_, depthResolveFrag);
    }
    p.sceneShaders = {
        {"objectVert", objectVert},
        {"skinnedVert", skinnedVert},
        {"blinnPhongFrag", blinnPhongFrag},
        {"pbrFrag", pbrFrag},
        {"terrainVert", terrainVert},
        {"terrainBlinnPhongFrag", terrainBlinnPhongFrag},
        {"terrainPbrFrag", terrainPbrFrag},
        {"fullscreenVert", fullscreenVert},
        {"skyFrag", skyFrag},
        {"hudPanelVert", hudPanelVert},
        {"hudPanelFrag", hudPanelFrag},
        {"impostorVert", impostorVert},
        {"impostorFrag", impostorFrag},
        {"waterVert", waterVert},
        {"waterFrag", waterFrag},
        {"blinnPhongCoverageFrag",
         createShader(device_, {kBlinnphongCoverageFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 9, 1, 4},
                      "blinnphong_coverage.frag")},
        {"pbrCoverageFrag",
         createShader(device_, {kPbrCoverageFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 10, 1, 4},
                      "pbr_coverage.frag")},
    };
    const bool sceneReady = createScenePipelines(p.scene[0], 1);

    SDL_GPUSamplerCreateInfo sampler = {};
    sampler.min_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mag_filter = SDL_GPU_FILTER_LINEAR;
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    sampler.enable_anisotropy = true;
    sampler.max_anisotropy = 8.0f;
    sampler.max_lod = 1000.0f;
    p.repeatSampler = SDL_CreateGPUSampler(device_, &sampler);
    sampler.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler.enable_anisotropy = false;
    p.clampSampler = SDL_CreateGPUSampler(device_, &sampler);
    {
        SDL_GPUSamplerCreateInfo point = sampler;
        point.min_filter = SDL_GPU_FILTER_NEAREST;
        point.mag_filter = SDL_GPU_FILTER_NEAREST;
        point.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        point.max_lod = 0.0f;
        p.pointSampler = SDL_CreateGPUSampler(device_, &point);
    }
    sampler.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    sampler.max_lod = 0.0f;
    sampler.enable_compare = true;
    sampler.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL; // 1 where lit
    p.shadowSampler = SDL_CreateGPUSampler(device_, &sampler);

    return sceneReady && p.tonemap && p.luminance && p.exposure && p.probeRadiance &&
           p.probeIrradiance && p.brdfTable && p.hudLegacy[0] && p.hudLegacy[1] && p.hudPbr[0] &&
           p.hudPbr[1] && p.hudComposite && p.pick[0] && p.pick[1] && p.pick[2] && p.pick[3] && p.outlineMask && p.outline &&
           p.label && p.hudLabel && p.glowMask && p.glowMaskSkinned && p.glowExtract &&
           p.glowBlur && p.occlusionReduce && p.shadowObject && p.shadowObjectMasked &&
           p.shadowSkinned && p.shadowSkinnedMasked && p.shadowTerrain && p.waterMask &&
           p.waterMaskObject && p.repeatSampler && p.clampSampler && p.pointSampler &&
           p.shadowSampler;
}

bool Renderer::createScenePipelines(ScenePipelines& set, uint32_t samples)
{
    const Pipelines& p = *pipelines_;
    auto shader = [&](std::string_view name)
    {
        const auto it = p.sceneShaders.find(name);
        return it != p.sceneShaders.end() ? it->second : nullptr;
    };
    SDL_GPUShader* objectVert = shader("objectVert");
    SDL_GPUShader* skinnedVert = shader("skinnedVert");
    SDL_GPUShader* blinnPhongFrag = shader("blinnPhongFrag");
    SDL_GPUShader* pbrFrag = shader("pbrFrag");
    SDL_GPUShader* terrainVert = shader("terrainVert");
    SDL_GPUShader* terrainBlinnPhongFrag = shader("terrainBlinnPhongFrag");
    SDL_GPUShader* terrainPbrFrag = shader("terrainPbrFrag");
    SDL_GPUShader* fullscreenVert = shader("fullscreenVert");
    SDL_GPUShader* skyFrag = shader("skyFrag");
    SDL_GPUShader* hudPanelVert = shader("hudPanelVert");
    SDL_GPUShader* hudPanelFrag = shader("hudPanelFrag");
    SDL_GPUShader* impostorVert = shader("impostorVert");
    SDL_GPUShader* impostorFrag = shader("impostorFrag");
    SDL_GPUShader* waterVert = shader("waterVert");
    SDL_GPUShader* waterFrag = shader("waterFrag");
    // Opaque objects' alpha masks, multisampled.
    SDL_GPUShader* blinnPhongOpaque =
        samples > 1 ? shader("blinnPhongCoverageFrag") : blinnPhongFrag;
    SDL_GPUShader* pbrOpaque = samples > 1 ? shader("pbrCoverageFrag") : pbrFrag;
    set.samples = samples;
    const SDL_GPUSampleCount count = sampleCount(samples);
    auto scenePipeline = [&](SDL_GPUShader* vert, SDL_GPUShader* frag, VertexLayout layout,
                             const char* name, bool blend = false, bool bothSides = false)
    {
        return surfacePipeline(device_, depthFormat_, vert, frag, layout, name, blend, bothSides,
                               kHdrFormat, samples, frag == blinnPhongOpaque || frag == pbrOpaque);
    };
    set.blinnPhong = scenePipeline(objectVert, blinnPhongOpaque, kObject, "Blinn-Phong");
    set.blinnPhongBlend =
        scenePipeline(objectVert, blinnPhongFrag, kObject, "Blinn-Phong (blended)", true);
    set.pbr = scenePipeline(objectVert, pbrOpaque, kObject, "PBR");
    set.blinnPhongSkinned =
        scenePipeline(skinnedVert, blinnPhongOpaque, kSkinned, "Blinn-Phong (skinned)");
    set.blinnPhongSkinnedBlend = scenePipeline(skinnedVert, blinnPhongFrag, kSkinned,
                                               "Blinn-Phong (skinned, blended)", true);
    set.pbrSkinned = scenePipeline(skinnedVert, pbrOpaque, kSkinned, "PBR (skinned)");
    for(int blend = 0; blend < 2; blend++)
    {
        for(int sides = 0; sides < 2; sides++)
        {
            for(int skinned = 0; skinned < 2; skinned++)
            {
                SDL_GPUGraphicsPipeline*& v = set.pbrVariants[blend][sides][skinned];
                if(!blend && !sides)
                {
                    v = skinned ? set.pbrSkinned : set.pbr;
                    continue;
                }
                v = scenePipeline(skinned ? skinnedVert : objectVert, blend ? pbrFrag : pbrOpaque,
                                  skinned ? kSkinned : kObject, "PBR (variant)", blend != 0,
                                  sides != 0);
            }
        }
    }
    set.terrainBlinnPhong =
        scenePipeline(terrainVert, terrainBlinnPhongFrag, kTerrain, "terrain Blinn-Phong");
    set.terrainPbr = scenePipeline(terrainVert, terrainPbrFrag, kTerrain, "terrain PBR");
    if(waterVert && waterFrag)
    {
        // Squares of positions; opaque (it shows what's behind itself),
        // seen from both sides, writing depth.
        const SDL_GPUVertexBufferDescription buffer = {0, sizeof(glm::vec3),
                                                       SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
        const SDL_GPUVertexAttribute attribute = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
        SDL_GPUColorTargetDescription targets[2] = {};
        targets[0].format = kHdrFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = waterVert;
        info.fragment_shader = waterFrag;
        info.vertex_input_state.num_vertex_buffers = 1;
        info.vertex_input_state.vertex_buffer_descriptions = &buffer;
        info.vertex_input_state.vertex_attributes = &attribute;
        info.vertex_input_state.num_vertex_attributes = 1;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        setSceneTargets(info, targets, samples);
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        info.multisample_state.sample_count = count;
        set.water = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!set.water)
        {
            log::error("creating the water pipeline failed: {}", SDL_GetError());
        }
    }
    if(hudPanelVert && hudPanelFrag)
    {
        // Premultiplied.
        SDL_GPUColorTargetDescription targets[2] = {};
        SDL_GPUColorTargetDescription& color = targets[0];
        color.format = kHdrFormat;
        color.blend_state.enable_blend = true;
        color.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
        color.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        color.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        color.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = hudPanelVert;
        info.fragment_shader = hudPanelFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = false;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        setSceneTargets(info, targets, samples);
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        info.multisample_state.sample_count = count;
        set.hudPanel = SDL_CreateGPUGraphicsPipeline(device_, &info);
    }
    if(impostorVert && impostorFrag)
    {
        // Opaque where its picture has something (it discards the rest),
        // writing that something's depth.
        SDL_GPUColorTargetDescription targets[2] = {};
        targets[0].format = kHdrFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = impostorVert;
        info.fragment_shader = impostorFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        info.depth_stencil_state.enable_depth_test = true;
        info.depth_stencil_state.enable_depth_write = true;
        info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        setSceneTargets(info, targets, samples);
        info.target_info.has_depth_stencil_target = true;
        info.target_info.depth_stencil_format = depthFormat_;
        info.multisample_state.sample_count = count;
        set.impostor = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!set.impostor)
        {
            log::error("creating the impostor pipeline failed: {}", SDL_GetError());
        }
    }
    if(fullscreenVert && skyFrag)
    {
        SDL_GPUColorTargetDescription targets[2] = {};
        targets[0].format = kHdrFormat;
        SDL_GPUGraphicsPipelineCreateInfo info = {};
        info.vertex_shader = fullscreenVert;
        info.fragment_shader = skyFrag;
        info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        // The sky is far: the depth target stays as cleared.
        setSceneTargets(info, targets, samples);
        info.target_info.has_depth_stencil_target = true; // in the scene pass, unused
        info.target_info.depth_stencil_format = depthFormat_;
        info.multisample_state.sample_count = count;
        set.sky = SDL_CreateGPUGraphicsPipeline(device_, &info);
        if(!set.sky)
        {
            log::error("creating the sky pipeline failed: {}", SDL_GetError());
        }
    }

    return set.complete();
}

ScenePipelines& Renderer::scenePipelines()
{
    return pipelines_->scene[sampleIndex(samples_)];
}

void Renderer::setSamples(uint32_t samples)
{
    samples = samples >= 8 ? 8 : samples >= 4 ? 4 : samples >= 2 ? 2 : 1;
    while(samples > 1)
    {
        const SDL_GPUSampleCount count = sampleCount(samples);
        ScenePipelines& set = pipelines_->scene[sampleIndex(samples)];
        if(pipelines_->depthResolve &&
           SDL_GPUTextureSupportsSampleCount(device_, kHdrFormat, count) &&
           SDL_GPUTextureSupportsSampleCount(device_, kSceneDepthFormat, count) &&
           SDL_GPUTextureSupportsSampleCount(device_, depthFormat_, count))
        {
            if(set.complete() || createScenePipelines(set, samples))
            {
                break;
            }
            set.release(device_);
        }
        log::warn("{}x multisampling isn't available", samples);
        samples /= 2;
    }
    if(samples != samples_)
    {
        samples_ = samples;
        releaseTargets(); // made again with the next frame
        targetsGeneration_++;
    }
}

void Renderer::setPostAntialiasing(PostAntialiasing method, uint32_t strength)
{
    if(method == PostAntialiasing::Fxaa && !pipelines_->fxaa)
    {
        log::warn("FXAA isn't available");
        method = PostAntialiasing::None;
    }
    if(method == PostAntialiasing::Smaa && !pipelines_->smaaBlend && !createSmaa())
    {
        log::warn("SMAA isn't available");
        method = PostAntialiasing::None;
    }
    if(method != postAa_)
    {
        postAa_ = method;
        releaseTargets(); // made again with the next frame
        targetsGeneration_++;
    }
    postAaStrength_ = std::clamp(strength, 1u, 3u);
}

void Renderer::releaseTargets()
{
    for(SDL_GPUTexture** t :
        {&hdrTarget_, &depthTarget_, &msaaColor_, &msaaDepth_, &msaaSceneDepth_, &sceneDepth_,
         &aaSource_, &smaaEdges_, &smaaWeights_})
    {
        if(*t)
        {
            SDL_ReleaseGPUTexture(device_, *t);
            *t = nullptr;
        }
    }
}

void Renderer::resolveDepth(SDL_GPUCommandBuffer* commands)
{
    if(samples_ == 1)
    {
        return;
    }
    SDL_GPUDepthStencilTargetInfo depth = {};
    depth.texture = depthTarget_;
    depth.load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, nullptr, 0, &depth);
    SDL_BindGPUGraphicsPipeline(pass, pipelines_->depthResolve);
    const SDL_GPUTextureSamplerBinding from = {sceneDepth_, pipelines_->clampSampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &from, 1);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

bool Renderer::createDefaultTextures()
{
    {
        SDL_GPUBufferCreateInfo info = {};
        info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
        info.size = 256;
        emptyStorage_ = GpuBuffer(device_, SDL_CreateGPUBuffer(device_, &info), info.size);
        if(!emptyStorage_)
        {
            log::error("creating the empty storage buffer failed: {}", SDL_GetError());
            return false;
        }
    }
    auto solid = [](uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        image::TextureData t;
        t.levels.push_back(image::MipLevel{1, 1, {r, g, b, a}});
        return t;
    };
    const image::TextureData white = solid(255, 255, 255, 255);
    const image::TextureData black = solid(0, 0, 0, 255);
    const image::TextureData flat = solid(128, 128, 255, 255); // +Z, full glossiness

    const image::TextureData* singles[] = {&white, &black, &flat};
    auto textures = uploadTextures(singles, false);
    white_ = std::move(textures[0]);
    black_ = std::move(textures[1]);
    flatNormal_ = std::move(textures[2]);
    const image::TextureData gray = solid(0x7f, 0x7f, 0x7f, 255);
    const image::TextureData* grayPointer = &gray;
    loading_ = std::move(uploadTextures({&grayPointer, 1}, true)[0]); // sRGB, as the textures

    const image::TextureData* whites[] = {&white, &white, &white, &white};
    const image::TextureData* blacks[] = {&black, &black, &black, &black};
    const image::TextureData* flats[] = {&flat, &flat, &flat, &flat};
    whiteLayers_ = uploadTextureArray(whites, false);

    // Terrain blend ramp: rows (v = blend noise) of falloffs from ~1 to ~0
    // across u. Stands in for the official viewer's alpha_gradient_2d image,
    // with transitions of varying position and sharpness.
    image::TextureData ramp;
    image::MipLevel rampLevel{256, 256, std::vector<uint8_t>(256 * 256 * 4)};
    for(uint32_t y = 0; y < 256; y++)
    {
        const float v = static_cast<float>(y) / 255.0f;
        const float center =
            0.5f + 0.15f * std::sin(v * 12.566f) + 0.05f * std::sin(v * 43.98f + 1.3f);
        const float width = 0.3f + 0.12f * std::sin(v * 18.85f + 0.7f);
        for(uint32_t x = 0; x < 256; x++)
        {
            const float u = static_cast<float>(x) / 255.0f;
            const float t = glm::clamp((u - (center - width)) / (2.0f * width), 0.0f, 1.0f);
            const float alpha = 1.0f - t * t * (3.0f - 2.0f * t);
            const auto value = static_cast<uint8_t>(8.0f + alpha * 246.0f);
            uint8_t* px = &rampLevel.pixels[(y * 256 + x) * 4];
            px[0] = px[1] = px[2] = value;
            px[3] = 255;
        }
    }
    ramp.levels.push_back(std::move(rampLevel));
    const image::TextureData* rampPointer = &ramp;
    // The default particle image: a soft white dot.
    image::TextureData dot;
    image::MipLevel dotLevel{32, 32, std::vector<uint8_t>(32 * 32 * 4)};
    for(uint32_t y = 0; y < 32; y++)
    {
        for(uint32_t x = 0; x < 32; x++)
        {
            const glm::vec2 d =
                (glm::vec2(static_cast<float>(x), static_cast<float>(y)) + 0.5f) / 16.0f - 1.0f;
            const float falloff = std::max(1.0f - glm::dot(d, d), 0.0f);
            uint8_t* px = &dotLevel.pixels[(y * 32 + x) * 4];
            px[0] = px[1] = px[2] = 255;
            px[3] = static_cast<uint8_t>(falloff * falloff * 255.0f);
        }
    }
    dot.levels.push_back(std::move(dotLevel));
    const image::TextureData* dotPointer = &dot;
    particleImage_ = std::move(uploadTextures({&dotPointer, 1}, true)[0]);
    terrainBlendRamp_ = std::move(uploadTextures({&rampPointer, 1}, false)[0]);
    blackLayers_ = uploadTextureArray(blacks, false);
    flatNormalLayers_ = uploadTextureArray(flats, false);
    // The shadow map: one layer per cascade.
    SDL_GPUTextureCreateInfo shadow = {};
    shadow.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    shadow.format = shadowFormat_;
    shadow.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    shadow.width = kShadowMapSize;
    shadow.height = kShadowMapSize;
    shadow.layer_count_or_depth = kShadowCascades;
    shadow.num_levels = 1;
    shadowMap_ = SDL_CreateGPUTexture(device_, &shadow);
    if(!shadowMap_)
    {
        log::error("creating the shadow map failed: {}", SDL_GetError());
    }

    SDL_GPUTextureCreateInfo projectors = {};
    projectors.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    projectors.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB;
    // Blits write it, which takes a color target.
    projectors.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    projectors.width = kProjectorSize;
    projectors.height = kProjectorSize;
    projectors.layer_count_or_depth = kProjectorLayers;
    projectors.num_levels = kProjectorLevels;
    projectors_ = SDL_CreateGPUTexture(device_, &projectors);
    if(!projectors_)
    {
        log::error("creating the projector textures failed: {}", SDL_GetError());
    }

    return white_ && black_ && flatNormal_ && loading_ && whiteLayers_ && blackLayers_ &&
           flatNormalLayers_ && shadowMap_ && terrainBlendRamp_ && projectors_;
}

bool Renderer::ensureTargets(uint32_t width, uint32_t height)
{
    if(hdrTarget_ && width == targetWidth_ && height == targetHeight_)
    {
        return true;
    }
    releaseTargets();

    SDL_GPUTextureCreateInfo info = {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;

    info.format = kHdrFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    hdrTarget_ = SDL_CreateGPUTexture(device_, &info);

    info.format = depthFormat_;
    // Sampled afterwards by dynamic exposure (sky or not).
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    depthTarget_ = SDL_CreateGPUTexture(device_, &info);

    if(samples_ > 1)
    {
        info.sample_count = sampleCount(samples_);
        info.format = kHdrFormat;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        msaaColor_ = SDL_CreateGPUTexture(device_, &info);
        info.format = depthFormat_;
        info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        msaaDepth_ = SDL_CreateGPUTexture(device_, &info);
        info.format = kSceneDepthFormat;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        msaaSceneDepth_ = SDL_CreateGPUTexture(device_, &info);
        // What it's resolved into.
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        sceneDepth_ = SDL_CreateGPUTexture(device_, &info);
        if(!msaaColor_ || !msaaDepth_ || !msaaSceneDepth_ || !sceneDepth_)
        {
            log::error("creating {}x{} render targets with {} samples failed: {}; drawing "
                       "with one",
                       width, height, samples_, SDL_GetError());
            samples_ = 1;
            for(SDL_GPUTexture** t : {&msaaColor_, &msaaDepth_, &msaaSceneDepth_, &sceneDepth_})
            {
                if(*t)
                {
                    SDL_ReleaseGPUTexture(device_, *t);
                    *t = nullptr;
                }
            }
        }
    }

    if(postAa_ != PostAntialiasing::None)
    {
        info.sample_count = SDL_GPU_SAMPLECOUNT_1;
        info.format = swapchainFormat();
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        aaSource_ = SDL_CreateGPUTexture(device_, &info);
        if(postAa_ == PostAntialiasing::Smaa)
        {
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8_UNORM;
            smaaEdges_ = SDL_CreateGPUTexture(device_, &info);
            info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            smaaWeights_ = SDL_CreateGPUTexture(device_, &info);
        }
        if(!aaSource_ || (postAa_ == PostAntialiasing::Smaa && (!smaaEdges_ || !smaaWeights_)))
        {
            log::error("creating the {}x{} antialiasing targets failed: {}; drawing without", width,
                       height, SDL_GetError());
            for(SDL_GPUTexture** t : {&aaSource_, &smaaEdges_, &smaaWeights_})
            {
                if(*t)
                {
                    SDL_ReleaseGPUTexture(device_, *t);
                    *t = nullptr;
                }
            }
        }
    }

    if(!hdrTarget_ || !depthTarget_)
    {
        log::error("creating {}x{} render targets failed: {}", width, height, SDL_GetError());
        return false;
    }
    targetWidth_ = width;
    targetHeight_ = height;
    return true;
}

void Renderer::drawViews(SDL_GPUCommandBuffer* commands, const Scene& scene,
                         std::span<const View> views)
{
    // The snapshot camera's view after the views, at its own size, into
    // its own targets (swapped in while it's drawn); alone, if there are
    // no others (a headset that isn't showing, while it streams).
    std::vector<View> allViews(views.begin(), views.end());
    std::optional<size_t> snapshotView;
    if(scene.snapshot && scene.snapshot->width > 0 && scene.snapshot->height > 0 &&
       ensureSnapshotImage(scene.snapshot->width, scene.snapshot->height))
    {
        snapshotView = allViews.size();
        allViews.push_back(View{&scene.snapshot->camera, snapshotImage_, scene.snapshot->width,
                                scene.snapshot->height});
    }
    if(allViews.empty() || (!views.empty() && !ensureTargets(views[0].width, views[0].height)))
    {
        return;
    }
    const Pipelines& p = *pipelines_;
    // New meshes' contents first: submitted before this frame's commands.
    meshPool_->flush();

    // What every view shares is done once, from the scene's camera (the
    // views' middle): uploads, shadows, probes, the pick, the HUD.
    const uint32_t firstWidth = allViews[0].width;
    const uint32_t firstHeight = allViews[0].height;
    const Camera& center = scene.camera;
    const float aspect = static_cast<float>(firstWidth) / static_cast<float>(firstHeight);
    auto viewOf = [](const Camera& c) { return c.view(); };
    auto projectionOf = [&](const Camera& c) { return c.projection(aspect); };
    const Lighting& light = scene.lighting;
    const Atmosphere& atmo = light.atmosphere;
    const bool shadows = scene.shadows.enabled && shadowMap_;
    const Cascades cascades =
        shadows ? computeCascades(center, aspect, scene.shadows, kShadowMapSize) : Cascades{};
    FrameFS frameFs{
        glm::vec4(center.position, 1.0f),
        glm::vec4(glm::normalize(light.sunDirection), 0.0f),
        glm::vec4(light.sunColor, 1.0f),
        glm::vec4(light.skyAmbient, 1.0f),
        glm::vec4(light.groundAmbient, 1.0f),
        glm::vec4(atmo.lightDirection, atmo.enabled ? 1.0f : 0.0f),
        glm::vec4(atmo.sunlight, atmo.sunUp ? 1.0f : 0.0f),
        glm::vec4(atmo.ambient, atmo.cloudShadow),
        glm::vec4(atmo.blueHorizon, atmo.hazeHorizon),
        glm::vec4(atmo.blueDensity, atmo.hazeDensity),
        glm::vec4(atmo.densityMultiplier, atmo.distanceMultiplier, atmo.maxY, atmo.sunMoonGlow),
        glm::vec4(atmo.glow, atmo.starBrightness),
        glm::vec4(atmo.sunDirection, 0.0f),
        glm::vec4(atmo.moonDirection, 0.0f),
        glm::vec4(atmo.moonBrightness, atmo.skyHdrScale, light.classic ? 1.0f : 0.0f, 0.0f),
        glm::vec4(atmo.cloudColor, atmo.cloudScale),
        glm::vec4(atmo.cloudPosDensity1, atmo.cloudVariance),
        glm::vec4(atmo.cloudPosDensity2, atmo.clouds && *atmo.clouds ? 1.0f : 0.0f),
        glm::vec4(atmo.domeRadius, atmo.domeOffset, 0.0f, 0.0f),
        {cascades.matrices[0], cascades.matrices[1], cascades.matrices[2], cascades.matrices[3]},
        cascades.splits,
        cascades.texels,
        glm::vec4(shadows ? 1.0f : 0.0f, 1.0f / static_cast<float>(kShadowMapSize), 0.0f, 0.0f),
        glm::vec4(glm::normalize(center.target - center.position), 0.0f),
        glm::vec4(0.0f), // local lights: below
        glm::vec4(0.0f), // probes: below
    };

    // Draw data and joint matrices go up before the render pass (copy passes
    // can't nest).
    const bool drawsReady = uploadDraws(commands, scene);
    // Room in the instance stream for every pass's draws: each view's, each
    // shadow cascade's, a probe face's and the impostor pictures' (each draw
    // in at most one).
    instanceStreamUsed_ = 0;
    instanceStreamCycled_ = false;
    if(drawsReady)
    {
        const auto perPass = static_cast<uint32_t>(scene.objects.size() * sizeof(uint32_t));
        reserve(instanceStream_,
                perPass * static_cast<uint32_t>(allViews.size() + kShadowCascades + 2),
                SDL_GPU_BUFFERUSAGE_VERTEX);
    }
    lightsUsed_ = uploadLights(commands, scene);
    frameFs.lightInfo.x = static_cast<float>(lightsUsed_);
    if(shadows)
    {
        drawShadows(commands, scene, cascades, drawsReady);
    }
    // Reflection probes: the ones surfaces use (into frameFs), and the next
    // face of whichever is being captured.
    updateProbes(commands, scene, frameFs, drawsReady);
    // Impostors' pictures, lit as the view (after the shadows and probes).
    captureImpostors(commands, scene, frameFs, drawsReady);
    drawPick(commands, scene, drawsReady);
    // Labels (the HUD's, and the first view's) up before the HUD is drawn.
    const Camera& first = *allViews[0].camera;
    uploadLabels(commands, scene, first, projectionOf(first) * viewOf(first), firstWidth,
                 firstHeight);
    // Until a view's water mask: all water (probe captures don't read it).
    waterMaskBinding_ = {white_.get(), p.clampSampler};
    uploadParticles(commands, scene, first.position);
    uploadWater(commands, scene);
    // HUD attachments into their own image (as big as the view over the
    // screen, a virtual screen's elsewhere), with their labels.
    const size_t hudSurfaces = scene.hud.surfaces.size();
    std::vector<bool> hud(hudSurfaces, false);
    for(size_t h = 0; h < hudSurfaces; h++)
    {
        hud[h] = drawHud(commands, scene, h, drawsReady);
        if(hud[h])
        {
            drawLabels(commands, hudImages_[h].image, true, h);
        }
    }
    // Over the view on `onto`: its labels and panels, and the HUDs placed
    // over it. Those over a headset's eyes go between the labels and the
    // panels (the menus stay usable over a blindfold), stretched over what
    // the display shows of the eye, not its overscan.
    bool overEyes = false;
    for(size_t h = 0; h < hudSurfaces; h++)
    {
        overEyes =
            overEyes || (hud[h] && scene.hud.surfaces[h].placement == HudSurface::Placement::Eyes);
    }
    const float overscan = std::clamp(scene.hud.eyesOverscan, 0.0f, 0.5f);
    const float shown = 1.0f / (1.0f + 2.0f * overscan); // of the eye, across and up
    const glm::vec4 eyeArea(overscan * shown, overscan * shown, shown, shown);
    auto overView = [&](SDL_GPUTexture* onto)
    {
        if(overEyes)
        {
            drawLabels(commands, onto, false, 0, LabelPart::Labels);
            for(size_t h = 0; h < hudSurfaces; h++)
            {
                if(hud[h] && scene.hud.surfaces[h].placement == HudSurface::Placement::Eyes)
                {
                    compositeHud(commands, onto, h, eyeArea);
                }
            }
            drawLabels(commands, onto, false, 0, LabelPart::Panels);
        }
        else
        {
            drawLabels(commands, onto, false);
        }
        for(size_t h = 0; h < hudSurfaces; h++)
        {
            if(hud[h] && scene.hud.surfaces[h].placement == HudSurface::Placement::Screen)
            {
                compositeHud(commands, onto, h);
            }
        }
    };

    for(size_t v = 0; v < allViews.size(); v++)
    {
        const bool snapshot = v == snapshotView;
        const Camera& camera = *allViews[v].camera;
        SDL_GPUTexture* target = allViews[v].target;
        const uint32_t width = allViews[v].width;
        const uint32_t height = allViews[v].height;
        if(snapshot)
        {
            swapSnapshotTargets();
            if(snapshotTargets_.generation != targetsGeneration_)
            {
                releaseTargets(); // made another way since (samples, antialiasing)
                snapshotTargets_.generation = targetsGeneration_;
            }
            if(!ensureTargets(width, height))
            {
                swapSnapshotTargets();
                break;
            }
        }
        // Each view only draws what's in its own frustum while the snapshot
        // camera's adds what it sees to the scene's lists.
        const Frustum* cull = !scene.snapshotFrustum ? nullptr
                              : snapshot             ? &*scene.snapshotFrustum
                                                     : &scene.frustum;
        const glm::mat4 view = viewOf(camera);
        const glm::mat4 projection =
            camera.projection(static_cast<float>(width) / static_cast<float>(height));
        const FrameVS frameVs{projection * view, glm::vec4(camera.position, 1.0f)};
        FrameFS viewFs = frameFs;
        viewFs.cameraPosition = glm::vec4(camera.position, 1.0f);
        viewFs.viewAxis = glm::vec4(glm::normalize(camera.target - camera.position), 0.0f);
        if(scene.water.enabled)
        {
            // The fog's ks as the official (WATER_FOG_LIGHT_CLAMP 0.3).
            const bool under = camera.position.z < scene.water.height;
            viewFs.waterInfo =
                glm::vec4(scene.water.height, 1.0f,
                          under ? scene.water.fogDensityBelow : scene.water.fogDensity,
                          1.0f / std::max(scene.lighting.sunDirection.z, 0.3f));
            viewFs.waterFog = glm::vec4(scene.water.fogColor, 0.0f);
        }
        if(v > 0 && !snapshot)
        {
            uploadLabels(commands, scene, camera, projection * view, width, height);
        }

        SDL_GPUColorTargetInfo color = {};
        color.texture = hdrTarget_;
        color.clear_color = SDL_FColor{light.skyColor.r, light.skyColor.g, light.skyColor.b, 1.0f};
        color.load_op = SDL_GPU_LOADOP_CLEAR;
        color.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPUDepthStencilTargetInfo depth = {};
        depth.texture = depthTarget_;
        depth.clear_depth = 1.0f;
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.store_op = SDL_GPU_STOREOP_STORE; // dynamic exposure tells the sky by it
        depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth.cycle = true;

        // Water shows what's behind it: the pass is broken off there.
        const bool water =
            scene.water.enabled && !scene.water.patches.empty() && waterVertices_.buffer;
        if(samples_ > 1)
        {
            color.texture = msaaColor_;
            color.resolve_texture = hdrTarget_;
            color.store_op = water ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_RESOLVE;
            depth.texture = msaaDepth_;
            depth.cycle = false; // big, and only read by this frame's own passes
        }
        // The scene pass's targets: the color and, multisampled, the depth
        // as a color (setSceneTargets), loaded and stored as the color is.
        SDL_GPUColorTargetInfo targets[2] = {};
        const auto sceneTargets = [&]
        {
            targets[0] = color;
            targets[1] = {};
            targets[1].texture = msaaSceneDepth_;
            targets[1].resolve_texture = sceneDepth_;
            targets[1].clear_color = SDL_FColor{1.0f, 0.0f, 0.0f, 0.0f}; // far, as depth
            targets[1].load_op = color.load_op;
            targets[1].store_op = color.store_op;
            return samples_ > 1 ? 2u : 1u;
        };

        // Opaque objects, then blended ones from far to near (as the official
        // viewer: each face by its own center's depth along the view, moved
        // forward by a quarter of its size), then blended rigged mesh by wearer
        // and attachment order.
        std::vector<const ObjectDraw*> opaque;
        struct Blended
        {
            float depth;  // faces: along the view; rigged: the wearer's distance
            size_t index; // scene order, to keep ties stable
            const ObjectDraw* draw;
        };
        std::vector<Blended> blended;
        std::vector<Blended> blendedRigged;
        const glm::vec3 viewAxis = glm::normalize(camera.target - camera.position);
        for(const ObjectDraw& draw : scene.objects)
        {
            // The snapshot camera sees our avatar whole in first person.
            const bool unseen =
                snapshot ? (draw.shadowOnly && !draw.cameraSees) || draw.firstPersonShrunk
                         : draw.shadowOnly;
            if(!drawsReady || !draw.mesh || !*draw.mesh ||
               draw.mesh->layout == VertexLayout::Terrain || unseen || draw.hud || draw.pickOnly ||
               draw.impostor >= 0)
            {
                continue;
            }
            if(draw.mesh->layout == VertexLayout::Skinned && draw.joints.empty())
            {
                continue;
            }
            if(cull && draw.mesh->layout != VertexLayout::Skinned)
            {
                const glm::vec3 middle = (draw.mesh->boundsMin + draw.mesh->boundsMax) * 0.5f;
                const glm::mat3 m(draw.transform);
                const glm::mat3 absolute(glm::abs(m[0]), glm::abs(m[1]), glm::abs(m[2]));
                const glm::vec3 extent = absolute * (draw.mesh->boundsMax - draw.mesh->boundsMin);
                if(!cull->containsSphere(glm::vec3(draw.transform * glm::vec4(middle, 1.0f)),
                                         0.5f * glm::length(extent)))
                {
                    continue;
                }
            }
            const auto* bp = std::get_if<BlinnPhongMaterial>(&draw.material);
            const auto* pbrBlend = std::get_if<PbrMaterial>(&draw.material);
            if((bp && bp->blend) || (pbrBlend && pbrBlend->blend))
            {
                const size_t index = static_cast<size_t>(&draw - scene.objects.data());
                if(draw.mesh->layout == VertexLayout::Skinned)
                {
                    const glm::vec3 d = glm::vec3(draw.transform[3]) - camera.position;
                    blendedRigged.push_back({glm::dot(d, d), index, &draw});
                    continue;
                }
                const glm::vec3 localCenter = (draw.mesh->boundsMin + draw.mesh->boundsMax) * 0.5f;
                const glm::vec3 faceCenter(draw.transform * glm::vec4(localCenter, 1.0f));
                // The face's box in world axes: |rotation and scale| times its size.
                const glm::mat3 m(draw.transform);
                const glm::mat3 absolute(glm::abs(m[0]), glm::abs(m[1]), glm::abs(m[2]));
                const glm::vec3 size = absolute * (draw.mesh->boundsMax - draw.mesh->boundsMin);
                const glm::vec3 toward = faceCenter - camera.position - 0.25f * size * viewAxis;
                blended.push_back({glm::dot(toward, viewAxis), index, &draw});
            }
            else
            {
                opaque.push_back(&draw);
            }
        }
        // Opaque draws: wholly opaque ones, then alpha-masked ones, as the
        // official viewer's passes (simple before alpha mask): where a masked
        // layer lies on another (fur on a body, made to fit it), the depth
        // test (less or equal) lets the later one show. Otherwise grouped by
        // pipeline, then texture, then buffer block, so state changes between
        // neighbours are rare. One packed key: masked (1 bit), layout (2),
        // material kind (2), texture (43: its address, which only needs to
        // tell textures apart), block (16).
        auto stateKey = [](const ObjectDraw* draw)
        {
            const void* firstTexture = nullptr;
            bool masked = false;
            if(const auto* m = std::get_if<BlinnPhongMaterial>(&draw->material))
            {
                firstTexture = m->diffuse;
                masked = m->alphaCutoff >= 0.0f;
            }
            else if(const auto* t = std::get_if<PbrMaterial>(&draw->material))
            {
                firstTexture = t->albedo;
                masked = t->alphaCutoff >= 0.0f;
            }
            const uint64_t textureBits =
                (reinterpret_cast<uintptr_t>(firstTexture) >> 4) & ((1ull << 43) - 1);
            return static_cast<uint64_t>(masked) << 63 |
                   static_cast<uint64_t>(draw->mesh->layout) << 61 |
                   static_cast<uint64_t>(materialKind(*draw)) << 59 | textureBits << 16 |
                   (draw->mesh->block->index & 0xFFFFu);
        };
        keyedDraws_.clear();
        for(const ObjectDraw* draw : opaque)
        {
            keyedDraws_.emplace_back(stateKey(draw), draw);
        }
        // Then by mesh, so the same mesh with the same textures ends up
        // side by side (drawn as one). Then always in the same order: the
        // same mesh worn twice (a body and a hands attachment made from the
        // same hands) lies exactly on itself, and the one drawn last shows;
        // if that changed from frame to frame they'd flicker. In attachment
        // order (ObjectDraw::layer), the later attached last so that it shows
        // (hands made to replace the body's), then as listed.
        std::ranges::sort(keyedDraws_,
                          [](const auto& a, const auto& b)
                          {
                              if(a.first != b.first)
                              {
                                  return a.first < b.first;
                              }
                              if(a.second->mesh != b.second->mesh)
                              {
                                  return a.second->mesh < b.second->mesh;
                              }
                              if(a.second->layer != b.second->layer)
                              {
                                  return a.second->layer < b.second->layer;
                              }
                              return a.second < b.second;
                          });
        for(size_t i = 0; i < keyedDraws_.size(); i++)
        {
            opaque[i] = keyedDraws_[i].second;
        }
        std::ranges::sort(blended, [](const Blended& a, const Blended& b)
                          { return a.depth != b.depth ? a.depth > b.depth : a.index < b.index; });
        std::ranges::sort(blendedRigged,
                          [](const Blended& a, const Blended& b)
                          {
                              if(a.draw->wearer != b.draw->wearer)
                              {
                                  // Farther wearers first; the pointer breaks ties.
                                  return a.depth != b.depth ? a.depth > b.depth
                                                            : a.draw->wearer < b.draw->wearer;
                              }
                              if(a.draw->layer != b.draw->layer)
                              {
                                  return a.draw->layer > b.draw->layer;
                              }
                              return a.index < b.index;
                          });
        const size_t opaqueCount = opaque.size();
        std::vector<const ObjectDraw*> order = std::move(opaque);
        for(const Blended& b : blended)
        {
            order.push_back(b.draw);
        }
        for(const Blended& b : blendedRigged)
        {
            order.push_back(b.draw);
        }

        // Their draw indices in draw order, for instanced draws of neighbours
        // that are the same.
        instanceOrder_.clear();
        for(const ObjectDraw* draw : order)
        {
            instanceOrder_.push_back(static_cast<uint32_t>(draw - scene.objects.data()));
        }
        const auto instanceBase = pushInstances(commands, instanceOrder_);

        // This view's clusters: which lights and probes reach each part of it.
        SDL_GPUBuffer* clusters = emptyStorage_.get();
        if(clusterBuffers_.size() < allViews.size())
        {
            clusterBuffers_.resize(allViews.size());
        }
        if(scene.clusters && (!clusterLights_.empty() || !clusterProbes_.empty()))
        {
            const ClusterGrid grid = ClusterGrid::forView(width, height, camera.nearPlane,
                                                          std::min(camera.farPlane, kClusterFar));
            const std::vector<uint32_t> data =
                buildClusters(grid, view, projection, clusterLights_, clusterProbes_);
            FrameBuffer& b = clusterBuffers_[v];
            const auto bytes = static_cast<uint32_t>(data.size() * sizeof(uint32_t));
            if(reserve(b, bytes, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ))
            {
                std::memcpy(SDL_MapGPUTransferBuffer(device_, b.transfer, true), data.data(),
                            bytes);
                SDL_UnmapGPUTransferBuffer(device_, b.transfer);
                SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
                const SDL_GPUTransferBufferLocation source = {b.transfer, 0};
                const SDL_GPUBufferRegion destination = {b.buffer.get(), 0, bytes};
                SDL_UploadToGPUBuffer(copy, &source, &destination, true);
                SDL_EndGPUCopyPass(copy);
                clusters = b.buffer.get();
                viewFs.clusterGrid =
                    glm::vec4(static_cast<float>(width) / static_cast<float>(grid.tilesX),
                              static_cast<float>(height) / static_cast<float>(grid.tilesY),
                              static_cast<float>(grid.tilesX), static_cast<float>(grid.tilesY));
                viewFs.clusterDepth = glm::vec4(static_cast<float>(grid.slices), grid.near,
                                                std::log(grid.far / grid.near), 1.0f);
            }
        }

        drawWaterMask(commands, scene, frameVs, width, height);
        uint32_t targetCount = sceneTargets();
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, targets, targetCount, &depth);
        ScenePass scenePass(commands, pass, scenePipelines(), frameVs, viewFs,
                            storageOr(lightBuffer_), storageOr(probeBuffer_), clusters);
        if(atmo.enabled)
        {
            drawSky(scenePass, atmo, view, projection);
        }
        // Terrain first: it covers the most screen, so it fills depth early.
        drawTerrain(scenePass, scene);

        const std::span<const ObjectDraw* const> all(order);
        const auto inFrontSize = snapshot ? std::nullopt : std::optional(glm::uvec2(width, height));
        const auto blendedBase =
            instanceBase ? std::optional(*instanceBase + static_cast<uint32_t>(opaqueCount))
                         : std::nullopt;
        drawObjects(scenePass, scene, all.first(opaqueCount), instanceBase, inFrontSize);
        drawImpostors(scenePass, scene, projection * view);
        // Water: the view so far copied for it to show through, then it,
        // then what's blended over it (another pass, loading the first's).
        // The occlusion map is made before, so what's under it isn't hidden.
        std::optional<ScenePass> second;
        SDL_GPURenderPass* blendPass = pass;
        if(water)
        {
            SDL_EndGPURenderPass(pass);
            if(v == 0 && !snapshot)
            {
                resolveDepth(commands);
                drawOcclusion(commands, scene, projection * view);
            }
            copyForWater(commands, width, height);
            color.load_op = SDL_GPU_LOADOP_LOAD;
            depth.load_op = SDL_GPU_LOADOP_LOAD;
            depth.cycle = false;
            if(samples_ > 1)
            {
                color.store_op = SDL_GPU_STOREOP_RESOLVE;
            }
            targetCount = sceneTargets();
            blendPass = SDL_BeginGPURenderPass(commands, targets, targetCount, &depth);
            second.emplace(commands, blendPass, scenePipelines(), frameVs, viewFs,
                           storageOr(lightBuffer_), storageOr(probeBuffer_), clusters);
            drawWater(*second, scene, camera, width, height);
        }
        ScenePass& over = second ? *second : scenePass;
        drawObjects(over, scene, all.subspan(opaqueCount), blendedBase, inFrontSize);
        drawParticles(over);
        for(size_t h = 0; h < hudSurfaces; h++)
        {
            if(hud[h] && scene.hud.surfaces[h].placement == HudSurface::Placement::World &&
               !snapshot)
            {
                drawHudPanel(over, scene.hud, h, projection * view);
            }
        }
        SDL_EndGPURenderPass(blendPass);
        resolveDepth(commands);

        // The first view also makes the occlusion map and measures the
        // exposure, which the others use too.
        if(v == 0)
        {
            if(!water && !snapshot)
            {
                drawOcclusion(commands, scene, projection * view);
            }
            if(scene.dynamicExposure)
            {
                updateExposure(commands, light);
            }
        }
        drawGlow(commands, scene, light, width, height, frameVs, drawsReady);
        drawTonemap(commands, target, light, scene.sight, glm::inverse(projection * view),
                    scene.resolutionDivisor, true);
        if(snapshot)
        {
            // Nothing over it: it's the world's alone.
            if(scene.snapshot->photo)
            {
                keepPhoto(commands);
            }
            swapSnapshotTargets();
            continue;
        }
        drawOutline(commands, scene, target, width, height, frameVs);
        overView(target);

        if(v == 0 && screenshotRequested_)
        {
            screenshotRequested_ = false;
            if(screenshotTexture_ && (screenshotWidth_ != width || screenshotHeight_ != height))
            {
                SDL_ReleaseGPUTexture(device_, screenshotTexture_);
                SDL_ReleaseGPUTransferBuffer(device_, screenshotTransfer_);
                screenshotTexture_ = nullptr;
                screenshotTransfer_ = nullptr;
            }
            if(!screenshotTexture_)
            {
                SDL_GPUTextureCreateInfo info = {};
                info.type = SDL_GPU_TEXTURETYPE_2D;
                info.format = swapchainFormat();
                info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
                info.width = width;
                info.height = height;
                info.layer_count_or_depth = 1;
                info.num_levels = 1;
                screenshotTexture_ = SDL_CreateGPUTexture(device_, &info);
                SDL_GPUTransferBufferCreateInfo transfer = {};
                transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
                transfer.size = width * height * 4;
                screenshotTransfer_ = SDL_CreateGPUTransferBuffer(device_, &transfer);
                screenshotWidth_ = width;
                screenshotHeight_ = height;
            }
            if(screenshotTexture_ && screenshotTransfer_)
            {
                drawTonemap(commands, screenshotTexture_, light, scene.sight,
                            glm::inverse(projection * view), scene.resolutionDivisor, true);
                drawOutline(commands, scene, screenshotTexture_, width, height, frameVs);
                overView(screenshotTexture_);
                // Read back at the frame's end (endFrame), after what's
                // drawn over the window is drawn over it too.
                screenshotDrawn_ = true;
            }
        }
    }
}

void Renderer::drawObjects(ScenePass& pass, const Scene& scene,
                           std::span<const ObjectDraw* const> order,
                           std::optional<uint32_t> instanceBase, std::optional<glm::uvec2> viewSize)
{
    // In-front draws: the view's depth squeezed into its nearest sliver.
    bool inFront = false;
    auto depthFor = [&](bool front)
    {
        if(!viewSize || front == inFront)
        {
            return;
        }
        inFront = front;
        const SDL_GPUViewport viewport = {0.0f,
                                          0.0f,
                                          static_cast<float>(viewSize->x),
                                          static_cast<float>(viewSize->y),
                                          0.0f,
                                          front ? kInFrontDepth : 1.0f};
        SDL_SetGPUViewport(pass.pass(), &viewport);
    };
    const Pipelines& p = *pipelines_;
    const ScenePipelines& s = pass.pipelines();
    auto texture = [](const GpuTexture* t, const GpuTexture& fallback)
    { return t && *t ? t->get() : fallback.get(); };
    // A base color: none is white, one not in yet is gray.
    auto baseColor = [&](const GpuTexture* t, bool loading)
    { return texture(t, loading ? loading_ : white_); };
    const auto probes = probeSamplers();

    // Each draw's state: its pipeline and textures.
    struct State
    {
        SDL_GPUGraphicsPipeline* pipeline = nullptr;
        std::array<SDL_GPUTexture*, 4> textures{};
        bool operator==(const State&) const = default;
    };
    auto stateOf = [&](const ObjectDraw& draw)
    {
        State st;
        const bool skinned = draw.mesh->layout == VertexLayout::Skinned;
        if(const auto* m = std::get_if<BlinnPhongMaterial>(&draw.material))
        {
            st.pipeline = skinned ? (m->blend ? s.blinnPhongSkinnedBlend : s.blinnPhongSkinned)
                                  : (m->blend ? s.blinnPhongBlend : s.blinnPhong);
            st.textures = {baseColor(m->diffuse, m->diffuseLoading),
                           texture(m->normal, flatNormal_), texture(m->specular, white_), nullptr};
        }
        else if(const auto* t = std::get_if<PbrMaterial>(&draw.material))
        {
            st.pipeline = s.pbrVariants[t->blend ? 1 : 0][t->doubleSided ? 1 : 0][skinned ? 1 : 0];
            st.textures = {baseColor(t->albedo, t->albedoLoading), texture(t->orm, white_),
                           texture(t->emissive, white_), texture(t->normal, flatNormal_)};
        }
        return st;
    };
    auto sameMesh = [](const Mesh& a, const Mesh& b)
    {
        return a.vertexBuffer() == b.vertexBuffer() && a.indexBuffer() == b.indexBuffer() &&
               a.firstIndex == b.firstIndex && a.indexCount == b.indexCount &&
               a.firstVertex == b.firstVertex;
    };

    // Every object pipeline reads the same storage buffers and instance
    // buffer; bound again with each pipeline, to be safe across backends.
    SDL_GPUGraphicsPipeline* objectResourcesFor = nullptr;
    // Runs of neighbours with the same state and mesh are one instanced
    // draw (their draw indices are in the instance stream, in this order).
    size_t i = 0;
    while(i < order.size())
    {
        const ObjectDraw& draw = *order[i];
        const State st = stateOf(draw);
        size_t end = i + 1;
        if(instanceBase)
        {
            while(end < order.size() && sameMesh(*order[end]->mesh, *draw.mesh) &&
                  order[end]->inFront == draw.inFront && stateOf(*order[end]) == st)
            {
                end++;
            }
        }
        depthFor(draw.inFront);
        pass.bindPipeline(st.pipeline);
        if(std::holds_alternative<BlinnPhongMaterial>(draw.material))
        {
            const SDL_GPUTextureSamplerBinding samplers[] = {
                {st.textures[0], p.repeatSampler},
                {st.textures[1], p.repeatSampler},
                {st.textures[2], p.repeatSampler},
                {shadowMap_, p.shadowSampler},
                {projectors_, p.clampSampler},
                probes[0],
                probes[1],
                probes[2],
                waterMaskBinding_,
            };
            pass.bindSamplers(samplers);
        }
        else
        {
            const SDL_GPUTextureSamplerBinding samplers[] = {
                {st.textures[0], p.repeatSampler},
                {st.textures[1], p.repeatSampler},
                {st.textures[2], p.repeatSampler},
                {st.textures[3], p.repeatSampler},
                {shadowMap_, p.shadowSampler},
                {projectors_, p.clampSampler},
                probes[0],
                probes[1],
                probes[2],
                waterMaskBinding_,
            };
            pass.bindSamplers(samplers);
        }
        if(objectResourcesFor != pass.boundPipeline())
        {
            objectResourcesFor = pass.boundPipeline();
            // Without skinned draws there's no joint buffer: any buffer
            // fills the slot.
            SDL_GPUBuffer* vertexStorage[] = {drawBuffer_.buffer.get(),
                                              jointBuffer_.buffer ? jointBuffer_.buffer.get()
                                                                  : drawBuffer_.buffer.get()};
            SDL_BindGPUVertexStorageBuffers(pass.pass(), 0, vertexStorage, 2);
            SDL_GPUBuffer* fragmentStorage[] = {drawBuffer_.buffer.get(), storageOr(lightBuffer_),
                                                storageOr(probeBuffer_), pass.clusters()};
            SDL_BindGPUFragmentStorageBuffers(pass.pass(), 0, fragmentStorage, 4);
            const SDL_GPUBufferBinding instances = {
                instanceBase ? instanceStream_.buffer.get() : instanceBuffer_.buffer.get(), 0};
            SDL_BindGPUVertexBuffers(pass.pass(), 1, &instances, 1);
        }
        if(instanceBase)
        {
            pass.drawMesh(*draw.mesh, *instanceBase + static_cast<uint32_t>(i),
                          static_cast<uint32_t>(end - i));
        }
        else
        {
            pass.drawMesh(*draw.mesh, static_cast<uint32_t>(order[i] - scene.objects.data()));
        }
        i = end;
    }
    depthFor(false);
}

std::optional<uint32_t> Renderer::pushInstances(SDL_GPUCommandBuffer* commands,
                                                std::span<const uint32_t> indices)
{
    if(indices.empty() || !instanceStream_.buffer || !instanceStream_.transfer)
    {
        return std::nullopt;
    }
    const uint32_t capacity = instanceStream_.buffer.size() / sizeof(uint32_t);
    if(instanceStreamUsed_ + indices.size() > capacity)
    {
        return std::nullopt; // no room left this frame: drawn one by one
    }
    const uint32_t first = instanceStreamUsed_;
    const uint32_t offset = first * static_cast<uint32_t>(sizeof(uint32_t));
    const auto bytes = static_cast<uint32_t>(indices.size_bytes());
    // The first push of a frame starts fresh buffers (the last frame may
    // still be reading its own); later ones fill in beside it.
    const bool fresh = !instanceStreamCycled_;
    auto* mapped =
        static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, instanceStream_.transfer, fresh));
    if(!mapped)
    {
        return std::nullopt;
    }
    std::memcpy(mapped + offset, indices.data(), bytes);
    SDL_UnmapGPUTransferBuffer(device_, instanceStream_.transfer);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source = {instanceStream_.transfer, offset};
    const SDL_GPUBufferRegion destination = {instanceStream_.buffer.get(), offset, bytes};
    SDL_UploadToGPUBuffer(copy, &source, &destination, fresh);
    SDL_EndGPUCopyPass(copy);
    instanceStreamCycled_ = true;
    instanceStreamUsed_ += static_cast<uint32_t>(indices.size());
    return first;
}

void Renderer::drawSky(ScenePass& pass, const Atmosphere& atmo, const glm::mat4& view,
                       const glm::mat4& projection)
{
    SDL_BindGPUGraphicsPipeline(pass.pass(), pass.pipelines().sky);
    pass.forgetPipeline();
    auto loaded = [](const GpuTexture* t) { return t && *t; };
    const SDL_GPUTextureSamplerBinding samplers[] = {
        {loaded(atmo.clouds) ? atmo.clouds->get() : white_.get(), pipelines_->repeatSampler},
        {loaded(atmo.sunTexture) ? atmo.sunTexture->get() : white_.get(), pipelines_->clampSampler},
        {loaded(atmo.moonTexture) ? atmo.moonTexture->get() : white_.get(),
         pipelines_->clampSampler}};
    pass.bindSamplers(samplers);
    pushFragmentUniforms(pass.commands(), 0, pass.frameFs());
    // Rotation only: the shader wants directions, which don't need the
    // camera's position (leaving it out keeps them precise).
    SkyFS sky{};
    sky.inverseViewProjection = glm::inverse(projection * glm::mat4(glm::mat3(view)));
    // The quads as llvosky.cpp updateHeavenlyBodyGeometry makes them: 0.1
    // of their distance times the disc radius (sun 0.5, moon 0.45) times
    // the settings' scale, a little bigger nearer the horizon.
    auto body = [](const glm::vec3& direction, float radius, float scale, bool drawn,
                   glm::vec4& center, glm::vec4& right, glm::vec4& up)
    {
        const glm::vec3 to = glm::normalize(direction);
        glm::vec3 r = glm::cross(to, glm::vec3(0.0f, 0.0f, 1.0f));
        if(glm::dot(r, r) < 1e-6f || to.z > 0.99f)
        {
            r = glm::vec3(0.0f, -1.0f, 0.0f); // at the zenith
        }
        r = glm::normalize(r);
        const glm::vec3 u = glm::normalize(glm::cross(r, to));
        const float enlarge = 1.0f - to.z;
        const float size = 0.1f * radius * scale;
        center = glm::vec4(to, drawn ? 1.0f : 0.0f);
        right = glm::vec4(r * size * (1.0f + enlarge * 0.3f), 0.0f);
        up = glm::vec4(u * size * (1.0f + enlarge * 0.2f), 0.0f);
    };
    body(atmo.sunDirection, 0.5f, atmo.sunScale, loaded(atmo.sunTexture), sky.sunCenter,
         sky.sunRight, sky.sunUp);
    body(atmo.moonDirection, 0.45f, atmo.moonScale, loaded(atmo.moonTexture), sky.moonCenter,
         sky.moonRight, sky.moonUp);
    pushFragmentUniforms(pass.commands(), 1, sky);
    SDL_DrawGPUPrimitives(pass.pass(), 3, 1, 0, 0);
}

void Renderer::drawTerrain(ScenePass& pass, const Scene& scene)
{
    const Pipelines& p = *pipelines_;
    // Texture position of the scene origin, so terrain textures follow
    // global coordinates. Computed in double precision: global coordinates
    // are large.
    auto textureOffset = [&](float repeatsPerMeter)
    {
        const double period = 1.0 / static_cast<double>(repeatsPerMeter);
        return glm::vec2(static_cast<float>(std::fmod(scene.worldOrigin.x, period) / period),
                         static_cast<float>(std::fmod(scene.worldOrigin.y, period) / period));
    };
    auto terrainVs = [&](const glm::mat4& model, float repeatsPerMeter)
    {
        const glm::vec2 offset = textureOffset(repeatsPerMeter);
        return TerrainVS{model, glm::vec4(repeatsPerMeter, 0.0f, offset.x, offset.y)};
    };
    auto texture = [](const GpuTexture* t, const GpuTexture& fallback)
    { return t && *t ? t->get() : fallback.get(); };
    const auto probes = probeSamplers();
    for(const TerrainDraw& draw : scene.terrain)
    {
        if(!draw.mesh || !*draw.mesh || draw.mesh->layout != VertexLayout::Terrain)
        {
            continue;
        }
        // Out of the view's frustum: only for passes that see all around.
        if(draw.shadowOnly && !pass.allAround())
        {
            continue;
        }
        if(const auto* m = std::get_if<TerrainBlinnPhongMaterial>(&draw.material))
        {
            pass.bindPipeline(pass.pipelines().terrainBlinnPhong);
            const SDL_GPUTextureSamplerBinding samplers[] = {
                {texture(m->diffuseLayers, whiteLayers_), p.repeatSampler},
                {terrainBlendRamp_.get(), p.clampSampler},
                {shadowMap_, p.shadowSampler},
                {projectors_, p.clampSampler},
                probes[0],
                probes[1],
                probes[2],
                waterMaskBinding_};
            pass.bindSamplers(samplers);
            pushVertexUniforms(pass.commands(), 1,
                               terrainVs(draw.transform, m->textureRepeatsPerMeter));
        }
        else if(const auto* t = std::get_if<TerrainPbrMaterial>(&draw.material))
        {
            pass.bindPipeline(pass.pipelines().terrainPbr);
            const SDL_GPUTextureSamplerBinding samplers[] = {
                {texture(t->albedoLayers, whiteLayers_), p.repeatSampler},
                {texture(t->ormLayers, whiteLayers_), p.repeatSampler},
                {texture(t->emissiveLayers, blackLayers_), p.repeatSampler},
                {texture(t->normalLayers, flatNormalLayers_), p.repeatSampler},
                {terrainBlendRamp_.get(), p.clampSampler},
                {shadowMap_, p.shadowSampler},
                {projectors_, p.clampSampler},
                probes[0],
                probes[1],
                probes[2],
                waterMaskBinding_,
            };
            pass.bindSamplers(samplers);
            pushVertexUniforms(pass.commands(), 1,
                               // Region-local meters: each layer's transform
                               // does the rest (the official UV origin is the
                               // region's corner).
                               TerrainVS{draw.transform, glm::vec4(1.0f, 0.0f, -draw.transform[3].x,
                                                                   -draw.transform[3].y)});
            TerrainPbrFS fs{};
            for(size_t i = 0; i < 4; i++)
            {
                const auto& layer = t->layers[i];
                fs.baseColorFactor[i] = layer.baseColorFactor;
                fs.emissiveTint[i] = glm::vec4(layer.emissiveTint, layer.emissiveStrength);
                fs.factors[i] =
                    glm::vec4(layer.roughness, layer.metallic, layer.occlusionStrength, 0.0f);
                fs.uvRow0[i] = glm::vec4(layer.uvRow0, 0.0f);
                fs.uvRow1[i] = glm::vec4(layer.uvRow1, 0.0f);
                const glm::mat2 linear(layer.uvRow0.x, layer.uvRow1.x, layer.uvRow0.y,
                                       layer.uvRow1.y); // columns
                const glm::mat2 inverse = std::abs(glm::determinant(linear)) > 1e-12f
                                              ? glm::inverse(linear)
                                              : glm::mat2(1.0f);
                fs.uvInverse[i] =
                    glm::vec4(inverse[0][0], inverse[1][0], inverse[0][1], inverse[1][1]);
            }
            pushFragmentUniforms(pass.commands(), 1, fs);
        }
        pass.drawMesh(*draw.mesh);
    }
}

void Renderer::updateExposure(SDL_GPUCommandBuffer* commands, const Lighting& light)
{
    if(!luminance_)
    {
        SDL_GPUTextureCreateInfo info = {};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = kExposureFormat;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
        info.width = kLuminanceSize;
        info.height = kLuminanceSize;
        info.layer_count_or_depth = 1;
        info.num_levels = kLuminanceLevels;
        luminance_ = SDL_CreateGPUTexture(device_, &info);
        info.width = 1;
        info.height = 1;
        info.num_levels = 1;
        for(SDL_GPUTexture*& t : exposureMaps_)
        {
            t = SDL_CreateGPUTexture(device_, &info);
        }
        exposureHistory_ = false;
    }
    const uint64_t now = SDL_GetTicksNS();
    const float seconds =
        std::clamp(static_cast<float>(now - lastExposureTicks_) * 1e-9f, 0.0f, 1.0f);
    lastExposureTicks_ = now;

    SDL_GPUColorTargetInfo color = {};
    color.texture = luminance_;
    color.load_op = SDL_GPU_LOADOP_DONT_CARE;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipelines_->luminance);
    const SDL_GPUTextureSamplerBinding scene[] = {{hdrTarget_, pipelines_->clampSampler},
                                                  {depthTarget_, pipelines_->clampSampler}};
    SDL_BindGPUFragmentSamplers(pass, 0, scene, 2);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    SDL_GenerateMipmapsForGPUTexture(commands, luminance_);

    const uint32_t previous = exposureIndex_;
    exposureIndex_ ^= 1u;
    color.texture = exposureMaps_[exposureIndex_];
    pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipelines_->exposure);
    const SDL_GPUTextureSamplerBinding inputs[] = {
        {luminance_, pipelines_->clampSampler},
        {exposureMaps_[previous], pipelines_->clampSampler}};
    SDL_BindGPUFragmentSamplers(pass, 0, inputs, 2);
    // The official viewer's RenderDynamicExposureCoefficient (settings.xml's
    // 0.5; the 0.175 in pipeline.cpp is only the fallback for a missing
    // setting), SpeedError and SpeedTarget: a luminance of 0.5 takes the
    // least exposure, and 90% of the way to a new exposure takes 2 s.
    pushFragmentUniforms(
        commands, 0,
        ExposureFS{glm::vec4(0.5f, light.exposureMin, light.exposureMax, 0.1f),
                   glm::vec4(seconds, exposureHistory_ ? 1.0f : 0.0f, 2.0f, 0.0f)});
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    exposureHistory_ = true;
}

void Renderer::drawTonemap(SDL_GPUCommandBuffer* commands, SDL_GPUTexture* target,
                           const Lighting& light, const SightLimit& sight,
                           const glm::mat4& inverseViewProjection, uint32_t divisor, bool clear)
{
    // With FXAA or SMAA it's tonemapped into aaSource_ first, then smoothed
    // into the target (before the outline, labels and HUD, which are sharp).
    SDL_GPUTexture* const finalTarget = target;
    const bool post = postAa_ != PostAntialiasing::None && aaSource_ && samples_ == 1;
    SDL_GPUColorTargetInfo color = {};
    if(post)
    {
        target = aaSource_;
        clear = false;
        color.cycle = true; // each view's, and the screenshot's, its own
    }
    color.texture = target;
    color.load_op = clear  ? SDL_GPU_LOADOP_CLEAR
                    : post ? SDL_GPU_LOADOP_DONT_CARE
                           : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, &color, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipelines_->tonemap);
    const SDL_GPUTextureSamplerBinding inputs[] = {
        {hdrTarget_, pipelines_->clampSampler},
        {exposureMap(), pipelines_->clampSampler},
        {glowResult_ ? glowResult_ : black_.get(), pipelines_->clampSampler},
        {depthTarget_, pipelines_->clampSampler}};
    SDL_BindGPUFragmentSamplers(pass, 0, inputs, 4);
    pushFragmentUniforms(
        commands, 0,
        TonemapFS{glm::vec4(light.exposure, light.tonemapMix,
                            static_cast<float>(std::clamp(divisor, 1u, 64u)), 0.0f),
                  inverseViewProjection,
                  glm::vec4(sight.center, sight.enabled ? 1.0f : 0.0f),
                  glm::vec4(sight.minDistance, std::max(sight.maxDistance, sight.minDistance),
                            sight.minAlpha, sight.maxAlpha),
                  glm::vec4(sight.color, 1.0f)});
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
    if(!post)
    {
        return;
    }
    if(postAa_ == PostAntialiasing::Smaa)
    {
        drawSmaa(commands, finalTarget);
        return;
    }

    SDL_GPUColorTargetInfo out = {};
    out.texture = finalTarget;
    out.load_op = SDL_GPU_LOADOP_DONT_CARE; // every pixel written
    out.store_op = SDL_GPU_STOREOP_STORE;
    pass = SDL_BeginGPURenderPass(commands, &out, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipelines_->fxaa);
    const SDL_GPUTextureSamplerBinding source = {aaSource_, pipelines_->clampSampler};
    SDL_BindGPUFragmentSamplers(pass, 0, &source, 1);
    pushFragmentUniforms(commands, 0, kFxaaPresets[postAaStrength_ - 1]);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

void Renderer::finishScreenshot()
{
    // Called after the frame's command buffer was submitted and waited on.
    screenshotPending_ = false;
    const auto* mapped =
        static_cast<const uint8_t*>(SDL_MapGPUTransferBuffer(device_, screenshotTransfer_, false));
    if(!mapped)
    {
        log::error("mapping the screenshot failed: {}", SDL_GetError());
        return;
    }
    image::MipLevel shot;
    shot.width = screenshotWidth_;
    shot.height = screenshotHeight_;
    shot.pixels.assign(mapped, mapped + static_cast<size_t>(shot.width) * shot.height * 4);
    SDL_UnmapGPUTransferBuffer(device_, screenshotTransfer_);
    const SDL_GPUTextureFormat format = swapchainFormat();
    if(format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
       format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB)
    {
        for(size_t i = 0; i < shot.pixels.size(); i += 4)
        {
            std::swap(shot.pixels[i], shot.pixels[i + 2]);
        }
    }
    screenshot_ = std::move(shot);
}

// --- resources -------------------------------------------------------------------

void Renderer::setTerrainBlendRamp(const image::TextureData& ramp)
{
    const image::TextureData* pointer = &ramp;
    if(GpuTexture texture = std::move(uploadTextures({&pointer, 1}, false)[0]))
    {
        terrainBlendRamp_ = std::move(texture);
    }
}

namespace
{

template <typename Vertex>
void measure(Mesh& mesh, std::span<const Vertex> vertices)
{
    if(vertices.empty())
    {
        return;
    }
    mesh.boundsMin = mesh.boundsMax = vertices[0].position;
    for(const Vertex& v : vertices)
    {
        mesh.boundsMin = glm::min(mesh.boundsMin, v.position);
        mesh.boundsMax = glm::max(mesh.boundsMax, v.position);
    }
}

} // namespace

Mesh Renderer::createMesh(std::span<const ObjectVertex> vertices, std::span<const uint32_t> indices)
{
    Mesh mesh = createMesh(vertices.data(), vertices.size_bytes(), indices, VertexLayout::Object);
    measure(mesh, vertices);
    return mesh;
}

Mesh Renderer::createMesh(std::span<const SkinnedVertex> vertices,
                          std::span<const uint32_t> indices)
{
    Mesh mesh = createMesh(vertices.data(), vertices.size_bytes(), indices, VertexLayout::Skinned);
    measure(mesh, vertices);
    return mesh;
}

bool Renderer::reserve(FrameBuffer& b, uint32_t bytes, SDL_GPUBufferUsageFlags usage)
{
    if(b.buffer && b.buffer.size() >= bytes)
    {
        return true;
    }
    // Grow to the next power of two, so it settles quickly.
    uint32_t size = 64u << 10;
    while(size < bytes)
    {
        size *= 2;
    }
    SDL_GPUBufferCreateInfo info = {};
    info.usage = usage;
    info.size = size;
    b.buffer = GpuBuffer(device_, SDL_CreateGPUBuffer(device_, &info), size);
    if(b.transfer)
    {
        SDL_ReleaseGPUTransferBuffer(device_, b.transfer);
    }
    SDL_GPUTransferBufferCreateInfo transferInfo = {};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = size;
    b.transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    if(!b.buffer || !b.transfer)
    {
        log::error("creating a {} byte frame buffer failed: {}", size, SDL_GetError());
        b.buffer.reset();
        return false;
    }
    return true;
}

void Renderer::drawShadows(SDL_GPUCommandBuffer* commands, const Scene& scene,
                           const Cascades& cascades, bool drawsReady)
{
    const Pipelines& p = *pipelines_;
    auto texture = [](const GpuTexture* t, const GpuTexture& fallback)
    { return t && *t ? t->get() : fallback.get(); };

    // The casters: opaque, masked and blended faces (the last two cast
    // where they're at least half opaque), with a sphere around each.
    enum Kind : uint8_t
    {
        Opaque,
        Masked,
        SkinnedOpaque,
        SkinnedMasked,
    };
    struct Caster
    {
        uint64_t key; // kind, then texture: few state changes
        uint32_t index;
    };
    std::vector<Caster> casters;
    casterSpheres_.assign(scene.objects.size(), glm::vec4(0.0f));
    for(size_t i = 0; drawsReady && i < scene.objects.size(); i++)
    {
        const ObjectDraw& draw = scene.objects[i];
        if(!draw.mesh || !*draw.mesh || draw.mesh->layout == VertexLayout::Terrain || draw.hud ||
           draw.pickOnly || !draw.castsShadow || draw.impostor >= 0)
        {
            continue;
        }
        const bool skinned = draw.mesh->layout == VertexLayout::Skinned;
        if(skinned && draw.joints.empty())
        {
            continue;
        }
        bool masked = false;
        const void* diffuse = nullptr;
        if(const auto* m = std::get_if<BlinnPhongMaterial>(&draw.material))
        {
            if(m->fullbright && m->blend)
            {
                continue; // glowing see-through things (signs, effects) cast nothing
            }
            masked = m->blend || m->alphaCutoff >= 0.0f;
            diffuse = m->diffuse;
        }
        else if(const auto* t = std::get_if<PbrMaterial>(&draw.material))
        {
            masked = t->alphaCutoff >= 0.0f || t->blend;
            diffuse = t->albedo;
        }
        if(skinned)
        {
            // Skinned vertices move with the skeleton: a generous sphere
            // around the root covers a body and what it wears.
            casterSpheres_[i] = glm::vec4(glm::vec3(draw.transform[3]), 4.0f);
        }
        else
        {
            const glm::vec3 localCenter = (draw.mesh->boundsMin + draw.mesh->boundsMax) * 0.5f;
            const glm::mat3 m(draw.transform);
            const glm::mat3 absolute(glm::abs(m[0]), glm::abs(m[1]), glm::abs(m[2]));
            const glm::vec3 size = absolute * (draw.mesh->boundsMax - draw.mesh->boundsMin);
            casterSpheres_[i] = glm::vec4(glm::vec3(draw.transform * glm::vec4(localCenter, 1.0f)),
                                          0.5f * glm::length(size));
        }
        const uint64_t kind =
            skinned ? (masked ? SkinnedMasked : SkinnedOpaque) : (masked ? Masked : Opaque);
        const uint64_t textureBits =
            masked ? (reinterpret_cast<uintptr_t>(diffuse) >> 4) & ((1ull << 48) - 1) : 0;
        casters.push_back({kind << 56 | textureBits, static_cast<uint32_t>(i)});
    }
    // By kind and texture, then by mesh: the same mesh side by side is one
    // instanced draw.
    std::ranges::sort(casters,
                      [&](const Caster& a, const Caster& b)
                      {
                          return a.key != b.key
                                     ? a.key < b.key
                                     : scene.objects[a.index].mesh < scene.objects[b.index].mesh;
                      });
    // In light view coordinates, for the per-cascade tests.
    std::vector<glm::vec4> inLight(casters.size());
    for(size_t c = 0; c < casters.size(); c++)
    {
        const glm::vec4& sphere = casterSpheres_[casters[c].index];
        inLight[c] = glm::vec4(
            glm::vec3(cascades.lightRotation * glm::vec4(glm::vec3(sphere), 1.0f)), sphere.w);
    }

    // Each cascade's casters (positions in `casters`): not too small to
    // matter at its resolution (a shadow of a texel or two), and reaching
    // it. Their draw indices go into the instance stream, cascade after
    // cascade.
    std::array<std::vector<uint32_t>, kShadowCascades> culled;
    instanceOrder_.clear();
    std::array<uint32_t, kShadowCascades> firstOf{};
    for(uint32_t cascade = 0; cascade < kShadowCascades; cascade++)
    {
        firstOf[cascade] = static_cast<uint32_t>(instanceOrder_.size());
        for(size_t c = 0; c < casters.size(); c++)
        {
            if(inLight[c].w <
                   kMinCasterTexels * cascades.texels[static_cast<glm::length_t>(cascade)] ||
               !castsInto(glm::vec3(inLight[c]), inLight[c].w, cascades.bounds[cascade]))
            {
                continue;
            }
            culled[cascade].push_back(static_cast<uint32_t>(c));
            instanceOrder_.push_back(casters[c].index);
        }
    }
    const auto instanceBase = pushInstances(commands, instanceOrder_);

    for(uint32_t cascade = 0; cascade < kShadowCascades; cascade++)
    {
        SDL_GPUDepthStencilTargetInfo depth = {};
        depth.texture = shadowMap_;
        depth.clear_depth = 1.0f;
        depth.load_op = SDL_GPU_LOADOP_CLEAR;
        depth.store_op = SDL_GPU_STOREOP_STORE;
        depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        depth.cycle = cascade == 0; // last frame may still be reading it
        depth.layer = static_cast<Uint8>(cascade);
        SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commands, nullptr, 0, &depth);
        const FrameVS frameVs{cascades.matrices[cascade], glm::vec4(0.0f)};
        shadowDrawCounts_[cascade] = 0;

        SDL_GPUBuffer* boundVertices = nullptr;
        SDL_GPUBuffer* boundIndices = nullptr;
        SDL_GPUGraphicsPipeline* boundPipeline = nullptr;
        SDL_GPUTexture* boundTexture = nullptr;
        auto bindMesh = [&](const Mesh& mesh)
        {
            if(mesh.vertexBuffer() != boundVertices)
            {
                boundVertices = mesh.vertexBuffer();
                const SDL_GPUBufferBinding binding = {boundVertices, 0};
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            }
            if(mesh.indexBuffer() != boundIndices)
            {
                boundIndices = mesh.indexBuffer();
                const SDL_GPUBufferBinding binding = {boundIndices, 0};
                SDL_BindGPUIndexBuffer(pass, &binding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            }
        };
        auto drawMesh = [&](const Mesh& mesh, uint32_t instance)
        {
            bindMesh(mesh);
            SDL_DrawGPUIndexedPrimitives(pass, mesh.indexCount, 1, mesh.firstIndex,
                                         static_cast<Sint32>(mesh.firstVertex), instance);
        };

        // Terrain: hills shade the land behind them.
        for(const TerrainDraw& draw : scene.terrain)
        {
            if(!draw.mesh || !*draw.mesh || draw.mesh->layout != VertexLayout::Terrain)
            {
                continue;
            }
            if(boundPipeline != p.shadowTerrain)
            {
                boundPipeline = p.shadowTerrain;
                SDL_BindGPUGraphicsPipeline(pass, boundPipeline);
                pushVertexUniforms(commands, 0, frameVs);
            }
            pushVertexUniforms(commands, 1, TerrainVS{draw.transform, glm::vec4(0.0f)});
            drawMesh(*draw.mesh, 0);
        }

        const std::vector<uint32_t>& list = culled[cascade];
        size_t at = 0;
        while(at < list.size())
        {
            const size_t c = list[at];
            const ObjectDraw& draw = scene.objects[casters[c].index];
            const auto kind = static_cast<Kind>(casters[c].key >> 56);
            // Neighbours of the same kind and texture (key) and mesh: one draw.
            size_t end = at + 1;
            if(instanceBase)
            {
                const Mesh& mesh = *draw.mesh;
                while(end < list.size())
                {
                    const Caster& next = casters[list[end]];
                    const Mesh& m = *scene.objects[next.index].mesh;
                    if(next.key != casters[c].key || m.vertexBuffer() != mesh.vertexBuffer() ||
                       m.indexBuffer() != mesh.indexBuffer() || m.firstIndex != mesh.firstIndex ||
                       m.indexCount != mesh.indexCount || m.firstVertex != mesh.firstVertex)
                    {
                        break;
                    }
                    end++;
                }
            }
            SDL_GPUGraphicsPipeline* pipeline = kind == Opaque          ? p.shadowObject
                                                : kind == Masked        ? p.shadowObjectMasked
                                                : kind == SkinnedOpaque ? p.shadowSkinned
                                                                        : p.shadowSkinnedMasked;
            if(pipeline != boundPipeline)
            {
                boundPipeline = pipeline;
                SDL_BindGPUGraphicsPipeline(pass, pipeline);
                pushVertexUniforms(commands, 0, frameVs);
                SDL_GPUBuffer* vertexStorage[] = {drawBuffer_.buffer.get(),
                                                  jointBuffer_.buffer ? jointBuffer_.buffer.get()
                                                                      : drawBuffer_.buffer.get()};
                SDL_BindGPUVertexStorageBuffers(pass, 0, vertexStorage, 2);
                const SDL_GPUBufferBinding instances = {
                    instanceBase ? instanceStream_.buffer.get() : instanceBuffer_.buffer.get(), 0};
                SDL_BindGPUVertexBuffers(pass, 1, &instances, 1);
                if(kind == Masked || kind == SkinnedMasked)
                {
                    SDL_GPUBuffer* fragmentStorage = drawBuffer_.buffer.get();
                    SDL_BindGPUFragmentStorageBuffers(pass, 0, &fragmentStorage, 1);
                }
                boundTexture = nullptr;
            }
            if(kind == Masked || kind == SkinnedMasked)
            {
                const GpuTexture* diffuse = nullptr;
                if(const auto* m = std::get_if<BlinnPhongMaterial>(&draw.material))
                {
                    diffuse = m->diffuse;
                }
                else if(const auto* t = std::get_if<PbrMaterial>(&draw.material))
                {
                    diffuse = t->albedo;
                }
                SDL_GPUTexture* tex = texture(diffuse, white_);
                if(tex != boundTexture)
                {
                    boundTexture = tex;
                    const SDL_GPUTextureSamplerBinding binding = {tex, p.repeatSampler};
                    SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
                }
            }
            if(instanceBase)
            {
                const Mesh& mesh = *draw.mesh;
                bindMesh(mesh);
                SDL_DrawGPUIndexedPrimitives(pass, mesh.indexCount, static_cast<Uint32>(end - at),
                                             mesh.firstIndex, static_cast<Sint32>(mesh.firstVertex),
                                             *instanceBase + firstOf[cascade] +
                                                 static_cast<uint32_t>(at));
            }
            else
            {
                drawMesh(*draw.mesh, casters[c].index);
            }
            shadowDrawCounts_[cascade]++;
            at = end;
        }
        SDL_EndGPURenderPass(pass);
    }
}

uint32_t Renderer::uploadLights(SDL_GPUCommandBuffer* commands, const Scene& scene)
{
    clusterLights_.clear();
    // The buffer always exists (the shaders bind it), with room for one.
    if(!reserve(lightBuffer_,
                static_cast<uint32_t>(
                    sizeof(LightData) *
                    std::max<size_t>(1, std::min<size_t>(scene.lights.size(), kMaxLights))),
                SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ))
    {
        return 0;
    }
    // Those reaching the view, nearest (to their reach) first.
    std::vector<std::pair<float, const LocalLight*>> chosen;
    for(const LocalLight& light : scene.lights)
    {
        if(light.range <= 0.0f || glm::dot(light.color, light.color) < 1e-6f ||
           (!scene.frustum.containsSphere(light.position, light.range) &&
            !scene.inSnapshot(light.position, light.range)))
        {
            continue;
        }
        chosen.emplace_back(
            std::max(0.0f, glm::length(light.position - scene.camera.position) - light.range),
            &light);
    }
    const size_t count = std::min<size_t>(chosen.size(), kMaxLights);
    std::partial_sort(chosen.begin(), chosen.begin() + static_cast<ptrdiff_t>(count), chosen.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
    if(count == 0)
    {
        return 0;
    }
    // Projector textures into their layers first (blits go outside passes).
    lightUploads_++;
    std::vector<LightData> data(count);
    for(size_t i = 0; i < count; i++)
    {
        clusterLights_.push_back({chosen[i].second->position, chosen[i].second->range});
    }
    for(size_t i = 0; i < count; i++)
    {
        const LocalLight& l = *chosen[i].second;
        LightData& d = data[i];
        d.positionRange = glm::vec4(l.position, l.range);
        d.colorFalloff = glm::vec4(l.color, l.falloff);
        d.originLayer = glm::vec4(0.0f, 0.0f, 0.0f, -2.0f); // a point light
        if(!l.projector)
        {
            continue;
        }
        const LocalLight::Projector& pr = *l.projector;
        int layer = -1; // gray, until its texture is in
        float maxLod = 0.0f;
        float lodBias = 0.0f;
        if(pr.texture && *pr.texture && projectors_)
        {
            layer = projectorLayer(commands, *pr.texture);
            if(layer >= 0)
            {
                // Mip levels as the texture's own (official viewer): level
                // n here is level n + bias of the original.
                maxLod = std::log2(static_cast<float>(std::max(pr.texture->width(), 1u)));
                lodBias = maxLod - std::log2(static_cast<float>(kProjectorSize));
            }
        }
        d.projector = pr.matrix;
        d.originLayer = glm::vec4(pr.origin, static_cast<float>(layer));
        d.axisFocus = glm::vec4(pr.axis, pr.focus);
        d.projectorParams = glm::vec4(pr.depth, maxLod, pr.ambiance, lodBias);
    }
    auto* out =
        static_cast<LightData*>(SDL_MapGPUTransferBuffer(device_, lightBuffer_.transfer, true));
    std::copy(data.begin(), data.end(), out);
    SDL_UnmapGPUTransferBuffer(device_, lightBuffer_.transfer);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTransferBufferLocation source = {lightBuffer_.transfer, 0};
    const SDL_GPUBufferRegion destination = {lightBuffer_.buffer.get(), 0,
                                             static_cast<uint32_t>(count * sizeof(LightData))};
    SDL_UploadToGPUBuffer(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);
    return static_cast<uint32_t>(count);
}

int Renderer::projectorLayer(SDL_GPUCommandBuffer* commands, const GpuTexture& texture)
{
    ProjectorLayer* oldest = nullptr;
    for(ProjectorLayer& layer : projectorLayers_)
    {
        if(layer.source == texture.get() && layer.width == texture.width())
        {
            layer.usedIn = lightUploads_;
            return static_cast<int>(&layer - projectorLayers_.data());
        }
        if(layer.usedIn != lightUploads_ && (!oldest || layer.usedIn < oldest->usedIn))
        {
            oldest = &layer;
        }
    }
    if(!oldest)
    {
        return -1;
    }
    oldest->source = texture.get();
    oldest->width = texture.width();
    oldest->usedIn = lightUploads_;
    const auto index = static_cast<uint32_t>(oldest - projectorLayers_.data());
    // Each level from the source level nearest its size (at least as big),
    // scaled to fit.
    for(uint32_t level = 0; level < kProjectorLevels; level++)
    {
        const uint32_t size = std::max(kProjectorSize >> level, 1u);
        uint32_t from = 0;
        while(from + 1 < texture.levels() && std::max(texture.width() >> (from + 1), 1u) >= size &&
              std::max(texture.height() >> (from + 1), 1u) >= size)
        {
            from++;
        }
        SDL_GPUBlitInfo blit = {};
        blit.source.texture = texture.get();
        blit.source.mip_level = from;
        blit.source.w = std::max(texture.width() >> from, 1u);
        blit.source.h = std::max(texture.height() >> from, 1u);
        blit.destination.texture = projectors_;
        blit.destination.mip_level = level;
        blit.destination.layer_or_depth_plane = index;
        blit.destination.w = size;
        blit.destination.h = size;
        blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
        blit.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(commands, &blit);
    }
    return static_cast<int>(index);
}

bool Renderer::uploadDraws(SDL_GPUCommandBuffer* commands, const Scene& scene)
{
    const size_t count = scene.objects.size();
    if(count == 0)
    {
        return false;
    }
    // Joints: a rigged mesh's faces share one palette (one after another
    // in the draws), uploaded once.
    size_t jointCount = 0;
    const glm::mat4* lastPalette = nullptr;
    for(const ObjectDraw& draw : scene.objects)
    {
        if(!draw.joints.empty() && draw.joints.data() != lastPalette)
        {
            jointCount += draw.joints.size();
            lastPalette = draw.joints.data();
        }
    }
    const auto drawBytes = static_cast<uint32_t>(count * sizeof(DrawData));
    const auto jointBytes = static_cast<uint32_t>(jointCount * sizeof(glm::mat4));
    const auto instanceBytes = static_cast<uint32_t>(count * sizeof(uint32_t));
    const bool newInstances =
        !instanceBuffer_.buffer || instanceBuffer_.buffer.size() < instanceBytes;
    if(!reserve(drawBuffer_, drawBytes, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ) ||
       (jointBytes > 0 &&
        !reserve(jointBuffer_, jointBytes, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ)) ||
       !reserve(instanceBuffer_, instanceBytes, SDL_GPU_BUFFERUSAGE_VERTEX))
    {
        return false;
    }

    // Cycled: the previous frame may still be reading the old contents.
    auto* draws =
        static_cast<DrawData*>(SDL_MapGPUTransferBuffer(device_, drawBuffer_.transfer, true));
    uint32_t jointBase = 0;
    uint32_t paletteBase = 0;
    lastPalette = nullptr;
    for(size_t i = 0; i < count; i++)
    {
        const ObjectDraw& draw = scene.objects[i];
        DrawData& out = draws[i];
        out.model = draw.transform;
        // Only its upper 3x3 is used: cheaper than inverting the 4x4.
        out.normalMatrix = glm::mat4(glm::inverseTranspose(glm::mat3(draw.transform)));
        out.uvRow0 = glm::vec4(draw.uvRow0, draw.planar ? 1.0f : 0.0f);
        out.uvRow1 = glm::vec4(draw.uvRow1, 0.0f);
        if(const auto* m = std::get_if<BlinnPhongMaterial>(&draw.material))
        {
            out.material[0] = m->diffuseTint;
            out.material[1] = glm::vec4(m->specularTint, m->glossiness);
            out.material[2] = glm::vec4(m->alphaCutoff, m->fullbright ? 1.0f : 0.0f,
                                        m->emissiveMask ? 1.0f : 0.0f, m->opaque ? 1.0f : 0.0f);
        }
        else if(const auto* t = std::get_if<PbrMaterial>(&draw.material))
        {
            out.material[0] = t->baseColorFactor;
            out.material[1] = glm::vec4(t->emissiveTint, t->emissiveStrength);
            out.material[2] =
                glm::vec4(t->roughness, t->metallic, t->occlusionStrength, t->alphaCutoff);
        }
        // The joints' first matrix; the pick id (low, high) and whether the
        // draw is only for picking (pick.frag).
        if(!draw.joints.empty() && draw.joints.data() != lastPalette)
        {
            paletteBase = jointBase;
            jointBase += static_cast<uint32_t>(draw.joints.size());
            lastPalette = draw.joints.data();
        }
        const auto* legacy = std::get_if<BlinnPhongMaterial>(&draw.material);
        // Picking ignores the texture's alpha on faces drawn only to be
        // picked, and where a legacy face's alpha mode does (none,
        // emissive, or a mask cut at 0: LLVOVolume::lineSegmentIntersect).
        const bool pickAnyAlpha =
            draw.pickOnly ||
            (legacy && (legacy->opaque || legacy->emissiveMask || legacy->alphaCutoff == 0.0f));
        out.skin = glm::uvec4(draw.joints.empty() ? jointBase : paletteBase,
                              static_cast<uint32_t>(draw.pickId),
                              static_cast<uint32_t>(draw.pickId >> 32), pickAnyAlpha ? 1u : 0u);
        if(legacy && legacy->mapTransforms)
        {
            out.mapUv[0] = glm::vec4(legacy->normalUv[0], 0.0f);
            out.mapUv[1] = glm::vec4(legacy->normalUv[1], 0.0f);
            out.mapUv[2] = glm::vec4(legacy->specularUv[0], 0.0f);
            out.mapUv[3] = glm::vec4(legacy->specularUv[1], 0.0f);
        }
        else
        {
            out.mapUv[0] = out.mapUv[2] = glm::vec4(draw.uvRow0, 0.0f);
            out.mapUv[1] = out.mapUv[3] = glm::vec4(draw.uvRow1, 0.0f);
        }
        // Environment intensity rides along in a normal map row's w.
        if(legacy)
        {
            out.mapUv[1].w = legacy->environment;
        }
        // Glow (glow_mask.frag): how much, and whether the material is PBR.
        out.uvRow1.w = draw.glow;
        out.mapUv[0].w = legacy ? 0.0f : 1.0f;
    }
    SDL_UnmapGPUTransferBuffer(device_, drawBuffer_.transfer);

    if(jointBytes > 0)
    {
        auto* joints =
            static_cast<glm::mat4*>(SDL_MapGPUTransferBuffer(device_, jointBuffer_.transfer, true));
        lastPalette = nullptr;
        for(const ObjectDraw& draw : scene.objects)
        {
            if(!draw.joints.empty() && draw.joints.data() != lastPalette)
            {
                std::memcpy(joints, draw.joints.data(), draw.joints.size_bytes());
                joints += draw.joints.size();
                lastPalette = draw.joints.data();
            }
        }
        SDL_UnmapGPUTransferBuffer(device_, jointBuffer_.transfer);
    }

    if(newInstances)
    {
        // 0, 1, 2, ...: written once per size.
        auto* ids = static_cast<uint32_t*>(
            SDL_MapGPUTransferBuffer(device_, instanceBuffer_.transfer, false));
        const uint32_t capacity = instanceBuffer_.buffer.size() / sizeof(uint32_t);
        for(uint32_t i = 0; i < capacity; i++)
        {
            ids[i] = i;
        }
        SDL_UnmapGPUTransferBuffer(device_, instanceBuffer_.transfer);
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    auto upload = [&](const FrameBuffer& b, uint32_t bytes, bool cycle)
    {
        const SDL_GPUTransferBufferLocation source = {b.transfer, 0};
        const SDL_GPUBufferRegion destination = {b.buffer.get(), 0, bytes};
        SDL_UploadToGPUBuffer(copy, &source, &destination, cycle);
    };
    upload(drawBuffer_, drawBytes, true);
    if(jointBytes > 0)
    {
        upload(jointBuffer_, jointBytes, true);
    }
    if(newInstances)
    {
        upload(instanceBuffer_, instanceBuffer_.buffer.size(), false);
    }
    SDL_EndGPUCopyPass(copy);
    return true;
}

Mesh Renderer::createMesh(std::span<const TerrainVertex> vertices,
                          std::span<const uint32_t> indices)
{
    return createMesh(vertices.data(), vertices.size_bytes(), indices, VertexLayout::Terrain);
}

Mesh Renderer::createMesh(const void* vertices, size_t vertexBytes,
                          std::span<const uint32_t> indices, VertexLayout layout)
{
    const size_t stride = vertexStride(layout);
    if(vertexBytes == 0 || indices.empty() || vertexBytes / stride > UINT32_MAX ||
       indices.size() > UINT32_MAX)
    {
        return {};
    }
    return meshPool_->create(layout, vertices, static_cast<uint32_t>(vertexBytes / stride),
                             indices);
}

GpuTexture Renderer::uploadTextureArray(std::span<const image::TextureData* const> layers,
                                        bool srgb)
{
    if(layers.empty() || layers[0]->levels.empty())
    {
        return {};
    }
    const image::TextureData& first = *layers[0];
    size_t totalBytes = 0;
    for(const image::TextureData* layer : layers)
    {
        if(layer->levels.size() != first.levels.size() || layer->width() != first.width() ||
           layer->height() != first.height())
        {
            log::error("uploadTextureArray: layers differ in size or mip count");
            return {};
        }
        for(const auto& level : layer->levels)
        {
            totalBytes += level.byteSize();
        }
    }

    SDL_GPUTextureCreateInfo createInfo = {};
    createInfo.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    createInfo.format =
        srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    createInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    createInfo.width = first.width();
    createInfo.height = first.height();
    createInfo.layer_count_or_depth = static_cast<Uint32>(layers.size());
    createInfo.num_levels = static_cast<Uint32>(first.levels.size());
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &createInfo);
    if(!texture)
    {
        log::error("creating a texture array failed: {}", SDL_GetError());
        return {};
    }

    SDL_GPUTransferBufferCreateInfo transferInfo = {};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transferInfo.size = static_cast<Uint32>(totalBytes);
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transferInfo);
    auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    Uint32 offset = 0;
    for(size_t layer = 0; layer < layers.size(); layer++)
    {
        for(size_t level = 0; level < first.levels.size(); level++)
        {
            const image::MipLevel& mip = layers[layer]->levels[level];
            std::memcpy(mapped + offset, mip.pixels.data(), mip.byteSize());
            SDL_GPUTextureTransferInfo source = {};
            source.transfer_buffer = transfer;
            source.offset = offset;
            source.pixels_per_row = mip.width;
            source.rows_per_layer = mip.height;
            SDL_GPUTextureRegion destination = {};
            destination.texture = texture;
            destination.mip_level = static_cast<Uint32>(level);
            destination.layer = static_cast<Uint32>(layer);
            destination.w = mip.width;
            destination.h = mip.height;
            destination.d = 1;
            SDL_UploadToGPUTexture(copy, &source, &destination, false);
            offset += static_cast<Uint32>(mip.byteSize());
        }
    }
    SDL_EndGPUCopyPass(copy);
    SDL_UnmapGPUTransferBuffer(device_, transfer);
    SDL_SubmitGPUCommandBuffer(commands);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);
    return GpuTexture(device_, texture, first.width(), first.height(),
                      static_cast<uint32_t>(first.levels.size()));
}

} // namespace viewer::render
