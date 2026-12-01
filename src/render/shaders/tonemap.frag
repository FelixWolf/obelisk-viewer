#version 450
#extension GL_GOOGLE_include_directive : require
#include "tonemap.glsl"

// HDR scene -> display: exposure (the setting times the dynamic exposure),
// then the official viewer's tonemap (ACES, mixed with the untouched color:
// RenderTonemapMix), then sRGB encoding (the swapchain is UNORM, so the
// shader does the encoding), then the glow added (glow_blur.frag), then
// the fog of a sight limit (RLV's @camdraw: spheres around the avatar).

layout(location = 0) in vec2 inUv;
layout(set = 2, binding = 0) uniform sampler2D hdrScene;
layout(set = 2, binding = 1) uniform sampler2D exposureMap; // 1x1: the dynamic exposure
layout(set = 2, binding = 2) uniform sampler2D glowMap;     // the blurred glow (or black)
layout(set = 2, binding = 3) uniform sampler2D sceneDepth;
layout(set = 3, binding = 0) uniform TonemapFS
{
    vec4 settings; // x exposure, y how much of the tonemapped color (the rest linear),
                   // z the resolution divisor (1: full)
    mat4 inverseViewProjection;
    vec4 sightCenter; // xyz: scene coordinates; w: 1 if there's a limit
    vec4 sightRange;  // min distance, max distance, alpha at min, alpha at max
    vec4 sightColor;  // as displayed
};
layout(location = 0) out vec4 outColor;

// Noise of under one 8-bit step, so slow gradients (the sky) don't show
// bands when the display rounds them.
float dither()
{
    return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) - 0.5;
}

// How thick the fog is in front of what's at this pixel: nothing nearer
// the center than the first sphere, rising to the last's beyond it (the sky
// too: it's past every sphere).
float sightFog(vec2 uv)
{
    const ivec2 size = textureSize(sceneDepth, 0);
    const float depth =
        texelFetch(sceneDepth, clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1), 0).r;
    if(depth >= 1.0)
    {
        return sightRange.w;
    }
    // v grows downwards; NDC's y up.
    const vec4 clip = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    const vec4 scene = inverseViewProjection * clip;
    const float r = distance(scene.xyz / scene.w, sightCenter.xyz);
    if(r < sightRange.x)
    {
        return 0.0;
    }
    const float span = sightRange.y - sightRange.x;
    return span > 0.0 ? mix(sightRange.z, sightRange.w, clamp((r - sightRange.x) / span, 0.0, 1.0))
                      : sightRange.w;
}

// What's shown at a point: the view tonemapped, the glow on top (as the
// official viewer's glow combine adds it), under the sight limit's fog.
vec3 shownAt(vec2 uv, float exposure)
{
    vec3 shown =
        displayColor(texture(hdrScene, uv).rgb, exposure, settings.y) + texture(glowMap, uv).rgb;
    if(sightCenter.w > 0.0)
    {
        shown = mix(shown, sightColor.rgb, clamp(sightFog(uv), 0.0, 1.0));
    }
    return shown;
}

void main()
{
    const float exposure = settings.x * texelFetch(exposureMap, ivec2(0), 0).r;
    vec3 shown;
    if(settings.z > 1.0)
    {
        // At 1/N of the resolution, stretched back with linear filtering
        // (blurry, as the official viewer's RenderResolutionDivisor): one
        // sample for each N by N block, at its middle, blended between the
        // four nearest.
        const vec2 size = vec2(textureSize(hdrScene, 0));
        const vec2 at = inUv * size / settings.z - 0.5;
        const vec2 cell = floor(at);
        const vec2 f = at - cell;
        const vec2 step = settings.z / size;
        const vec2 uv = (cell + 0.5) * step;
        shown = mix(
            mix(shownAt(uv, exposure), shownAt(uv + vec2(step.x, 0.0), exposure), f.x),
            mix(shownAt(uv + vec2(0.0, step.y), exposure), shownAt(uv + step, exposure), f.x), f.y);
    }
    else
    {
        shown = shownAt(inUv, exposure);
    }
    outColor = vec4(shown + dither() / 255.0, 1.0);
}
