#include "viewer/render/Renderer.hpp"

#include "RendererPipelines.hpp"

#include "viewer/core/Log.hpp"

#include <SDL3/SDL_error.h>

#include <cassert>
#include <cstring>

namespace viewer::render
{

std::unique_ptr<Renderer> Renderer::create(SDL_Window* window, const RendererOptions& options)
{
    // Shaders are built as SPIR-V only for now, which selects Vulkan (Linux,
    // Windows). Metal (MSL) and D3D12 (DXIL) need converted shaders first.
    const SDL_GPUShaderFormat formats = SDL_GPU_SHADERFORMAT_SPIRV;

    auto createDevice = [&](bool extended)
    {
        const SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN,
                               (formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0);
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN,
                               options.gpuDebug);
        if(extended)
        {
            options.deviceProperties(props);
        }
        SDL_GPUDevice* made = SDL_CreateGPUDeviceWithProperties(props);
        SDL_DestroyProperties(props);
        return made;
    };
    bool extended = static_cast<bool>(options.deviceProperties);
    SDL_GPUDevice* device = createDevice(extended);
    if(!device && extended)
    {
        log::warn("making the GPU device for the headset failed ({}): without it", SDL_GetError());
        extended = false;
        device = createDevice(false);
    }
    if(!device)
    {
        log::error("SDL_CreateGPUDevice failed: {}", SDL_GetError());
        return nullptr;
    }

    if(!SDL_ClaimWindowForGPUDevice(device, window))
    {
        log::error("SDL_ClaimWindowForGPUDevice failed: {}", SDL_GetError());
        SDL_DestroyGPUDevice(device);
        return nullptr;
    }

    SDL_GPUPresentMode present = SDL_GPU_PRESENTMODE_VSYNC;
    // A headset sets the pace: the window mustn't hold frames back.
    if(!options.vsync || extended)
    {
        present = SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_IMMEDIATE)
                      ? SDL_GPU_PRESENTMODE_IMMEDIATE
                  : SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_MAILBOX)
                      ? SDL_GPU_PRESENTMODE_MAILBOX
                      : SDL_GPU_PRESENTMODE_VSYNC;
    }
    SDL_SetGPUSwapchainParameters(device, window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, present);

    log::info("GPU device created (driver: {})", SDL_GetGPUDeviceDriver(device));
    std::unique_ptr<Renderer> renderer(new Renderer(window, device, extended));
    if(!renderer->createPipelines() || !renderer->createDefaultTextures() ||
       !renderer->createProbes())
    {
        return nullptr;
    }
    return renderer;
}

Renderer::Renderer(SDL_Window* window, SDL_GPUDevice* device, bool extendedDevice)
    : window_(window), device_(device), extendedDevice_(extendedDevice),
      meshPool_(std::make_unique<MeshPool>(device))
{
}

Renderer::~Renderer()
{
    SDL_WaitForGPUIdle(device_);
    for(const InFlight& f : inFlight_)
    {
        SDL_ReleaseGPUFence(device_, f.fence);
    }
    for(const OcclusionSlot& slot : occlusionSlots_)
    {
        if(slot.transfer)
        {
            SDL_ReleaseGPUTransferBuffer(device_, slot.transfer);
        }
    }
    releaseSnapshot();
    // Everything created on the device goes before the device itself.
    pipelines_.reset();
    emptyStorage_.reset();
    white_.reset();
    particleImage_.reset();
    black_.reset();
    flatNormal_.reset();
    loading_.reset();
    whiteLayers_.reset();
    blackLayers_.reset();
    flatNormalLayers_.reset();
    terrainBlendRamp_.reset();
    smaaArea_.reset();
    smaaSearch_.reset();
    for(SDL_GPUTexture* t :
        {hdrTarget_,      depthTarget_,     msaaColor_,      msaaDepth_,        screenshotTexture_,
         aaSource_,       smaaEdges_,       smaaWeights_,    msaaSceneDepth_,   sceneDepth_,
         shadowMap_,      projectors_,      luminance_,      exposureMaps_[0],  exposureMaps_[1],
         probeRadiance_,  probeIrradiance_, probeCapture_,   probeDepth_,       brdfTable_,
         pickTargets_[0], pickTargets_[1],   pickTargets_[2],
         pickTargets_[3], pickDepth_,       outlineMask_,    glyphTexture_,     glowMask_,
         glowImages_[0],  glowImages_[1],   glowImages_[2],  occlusionTexture_, eyeImages_[0],
         eyeImages_[1],   impostorColor_[0], impostorColor_[1], impostorDepth_[0],
         impostorDepth_[1]})
    {
        if(t)
        {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    for(HudImage& h : hudImages_)
    {
        for(SDL_GPUTexture* t : {h.image, h.depth})
        {
            if(t)
            {
                SDL_ReleaseGPUTexture(device_, t);
            }
        }
        h = {};
    }
    waterVertices_.buffer.reset();
    if(waterVertices_.transfer)
    {
        SDL_ReleaseGPUTransferBuffer(device_, waterVertices_.transfer);
    }
    for(SDL_GPUTexture* t : {waterScene_, waterMask_, waterMaskDepth_})
    {
        if(t)
        {
            SDL_ReleaseGPUTexture(device_, t);
        }
    }
    particleVertices_.buffer.reset();
    if(particleVertices_.transfer)
    {
        SDL_ReleaseGPUTransferBuffer(device_, particleVertices_.transfer);
    }
    particleIndices_.reset();
    for(FrameBuffer& b : clusterBuffers_)
    {
        b.buffer.reset();
        if(b.transfer)
        {
            SDL_ReleaseGPUTransferBuffer(device_, b.transfer);
        }
    }
    meshPool_.reset();
    for(FrameBuffer* b : {&drawBuffer_, &jointBuffer_, &instanceBuffer_, &lightBuffer_,
                          &probeBuffer_, &labelBuffer_, &instanceStream_})
    {
        b->buffer.reset();
    }
    for(SDL_GPUTransferBuffer* t :
        {screenshotTransfer_, pickTransfer_, textureStaging_, drawBuffer_.transfer,
         jointBuffer_.transfer, instanceBuffer_.transfer, lightBuffer_.transfer,
         probeBuffer_.transfer, labelBuffer_.transfer, glyphTransfer_, instanceStream_.transfer})
    {
        if(t)
        {
            SDL_ReleaseGPUTransferBuffer(device_, t);
        }
    }
    SDL_ReleaseWindowFromGPUDevice(device_, window_);
    SDL_DestroyGPUDevice(device_);
}

SDL_GPUTextureFormat Renderer::swapchainFormat() const
{
    return SDL_GetGPUSwapchainTextureFormat(device_, window_);
}

const char* Renderer::driverName() const
{
    return SDL_GetGPUDeviceDriver(device_);
}

std::optional<Frame> Renderer::beginFrame(bool waitForWindow, bool window)
{
    assert(!currentCommands_ && "beginFrame called twice without endFrame");

    currentCommands_ = SDL_AcquireGPUCommandBuffer(device_);
    if(!currentCommands_)
    {
        log::error("SDL_AcquireGPUCommandBuffer failed: {}", SDL_GetError());
        return std::nullopt;
    }

    Frame frame;
    frame.commands = currentCommands_;
    if(!waitForWindow)
    {
        if(!window || !SDL_AcquireGPUSwapchainTexture(currentCommands_, window_, &frame.target,
                                                      &frame.width, &frame.height))
        {
            frame.target = nullptr;
        }
        return frame;
    }
    if(!SDL_WaitAndAcquireGPUSwapchainTexture(currentCommands_, window_, &frame.target,
                                              &frame.width, &frame.height))
    {
        log::error("SDL_WaitAndAcquireGPUSwapchainTexture failed: {}", SDL_GetError());
        return std::nullopt;
    }
    if(!frame.target)
    {
        return std::nullopt; // minimized or too many frames in flight
    }
    return frame;
}

std::vector<GpuTexture>
Renderer::uploadTextures(std::span<const image::TextureData* const> textures, bool srgb)
{
    std::vector<GpuTexture> out(textures.size());
    std::lock_guard lock(uploadMutex_);

    uint64_t totalBytes = 0;
    for(const image::TextureData* t : textures)
    {
        for(const auto& level : t->levels)
        {
            totalBytes += level.byteSize();
        }
    }
    if(totalBytes == 0 || totalBytes > UINT32_MAX)
    {
        if(totalBytes > UINT32_MAX)
        {
            log::error("uploadTextures: batch of {} bytes exceeds 4 GiB", totalBytes);
        }
        return out;
    }

    // Batches that fit go through one kept staging buffer (cycled: SDL
    // hands out fresh memory while the GPU still reads the last batch);
    // larger ones get their own. Creating a staging buffer per batch made
    // loading frames slow.
    constexpr uint32_t kStagingSize = 32u << 20;
    const bool kept = totalBytes <= kStagingSize;
    if(kept && !textureStaging_)
    {
        SDL_GPUTransferBufferCreateInfo info = {};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = kStagingSize;
        textureStaging_ = SDL_CreateGPUTransferBuffer(device_, &info);
    }
    SDL_GPUTransferBuffer* transfer = kept ? textureStaging_ : nullptr;
    if(!kept)
    {
        SDL_GPUTransferBufferCreateInfo info = {};
        info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
        info.size = static_cast<Uint32>(totalBytes);
        transfer = SDL_CreateGPUTransferBuffer(device_, &info);
    }
    if(!transfer)
    {
        log::error("SDL_CreateGPUTransferBuffer failed: {}", SDL_GetError());
        return out;
    }
    auto release = [&]
    {
        if(!kept)
        {
            SDL_ReleaseGPUTransferBuffer(device_, transfer); // deferred until the upload completes
        }
    };

    auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, kept));
    if(!mapped)
    {
        log::error("SDL_MapGPUTransferBuffer failed: {}", SDL_GetError());
        release();
        return out;
    }

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device_);
    if(!commands)
    {
        log::error("SDL_AcquireGPUCommandBuffer failed: {}", SDL_GetError());
        SDL_UnmapGPUTransferBuffer(device_, transfer);
        release();
        return out;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);

    Uint32 offset = 0;
    for(size_t i = 0; i < textures.size(); i++)
    {
        const image::TextureData& data = *textures[i];
        if(data.levels.empty())
        {
            continue;
        }

        SDL_GPUTextureCreateInfo createInfo = {};
        createInfo.type = SDL_GPU_TEXTURETYPE_2D;
        createInfo.format =
            srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        createInfo.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        createInfo.width = data.width();
        createInfo.height = data.height();
        createInfo.layer_count_or_depth = 1;
        createInfo.num_levels = static_cast<Uint32>(data.levels.size());
        createInfo.sample_count = SDL_GPU_SAMPLECOUNT_1;

        SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &createInfo);
        if(!texture)
        {
            log::error("SDL_CreateGPUTexture failed: {}", SDL_GetError());
            for(const auto& level : data.levels)
            {
                offset += static_cast<Uint32>(level.byteSize());
            }
            continue;
        }

        for(size_t level = 0; level < data.levels.size(); level++)
        {
            const image::MipLevel& mip = data.levels[level];
            std::memcpy(mapped + offset, mip.pixels.data(), mip.byteSize());

            SDL_GPUTextureTransferInfo source = {};
            source.transfer_buffer = transfer;
            source.offset = offset;
            source.pixels_per_row = mip.width;
            source.rows_per_layer = mip.height;

            SDL_GPUTextureRegion destination = {};
            destination.texture = texture;
            destination.mip_level = static_cast<Uint32>(level);
            destination.w = mip.width;
            destination.h = mip.height;
            destination.d = 1;

            SDL_UploadToGPUTexture(copy, &source, &destination, false);
            offset += static_cast<Uint32>(mip.byteSize());
        }
        out[i] = GpuTexture(device_, texture, data.width(), data.height(),
                            static_cast<uint32_t>(data.levels.size()));
    }

    SDL_EndGPUCopyPass(copy);
    SDL_UnmapGPUTransferBuffer(device_, transfer);
    if(!SDL_SubmitGPUCommandBuffer(commands))
    {
        log::error("SDL_SubmitGPUCommandBuffer (upload) failed: {}", SDL_GetError());
    }
    release();
    return out;
}

void Renderer::endFrame()
{
    meshPool_->flush(); // also when nothing was drawn
    if(!currentCommands_)
    {
        return;
    }
    if(screenshotDrawn_)
    {
        screenshotDrawn_ = false;
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(currentCommands_);
        SDL_GPUTextureRegion source = {};
        source.texture = screenshotTexture_;
        source.w = screenshotWidth_;
        source.h = screenshotHeight_;
        source.d = 1;
        SDL_GPUTextureTransferInfo destination = {};
        destination.transfer_buffer = screenshotTransfer_;
        SDL_DownloadFromGPUTexture(copy, &source, &destination);
        SDL_EndGPUCopyPass(copy);
        screenshotPending_ = true;
    }
    if(screenshotPending_ || pickSubmitted_ || occlusionSlot_ >= 0 || photoSubmitted_)
    {
        // A pick and the occlusion map are read once this frame is done
        // (pollFrames); a screenshot (rare) simply waits for it.
        SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(currentCommands_);
        currentCommands_ = nullptr;
        if(fence && screenshotPending_)
        {
            SDL_WaitForGPUFences(device_, true, &fence, 1);
            finishScreenshot();
        }
        if(fence && (pickSubmitted_ || occlusionSlot_ >= 0 || photoSubmitted_))
        {
            inFlight_.push_back({fence, pickSubmitted_, occlusionSlot_, photoSubmitted_});
            pickInFlight_ = pickInFlight_ || pickSubmitted_;
            photoInFlight_ = photoInFlight_ || photoSubmitted_;
        }
        else
        {
            if(fence)
            {
                SDL_ReleaseGPUFence(device_, fence);
            }
            if(occlusionSlot_ >= 0)
            {
                occlusionSlots_[static_cast<size_t>(occlusionSlot_)].busy = false;
            }
        }
        screenshotPending_ = false;
        pickSubmitted_ = false;
        photoSubmitted_ = false;
        occlusionSlot_ = -1;
        meshPool_->endFrame();
        return;
    }
    if(!SDL_SubmitGPUCommandBuffer(currentCommands_))
    {
        log::error("SDL_SubmitGPUCommandBuffer failed: {}", SDL_GetError());
    }
    currentCommands_ = nullptr;
    meshPool_->endFrame();
}

uint64_t Renderer::meshPoolBytes() const
{
    return meshPool_ ? meshPool_->stats().bytes : 0;
}

} // namespace viewer::render
