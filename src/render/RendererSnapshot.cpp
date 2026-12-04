// The snapshot camera: one more view of the scene (Scene::snapshot), drawn
// at its own size into an image of its own, with targets of its own (its
// size isn't the views'), swapped in while it's drawn. A photo is that
// image copied and read back, without waiting on the GPU (pollFrames).

#include "RendererPasses.hpp"
#include "RendererPipelines.hpp"
#include "viewer/render/Renderer.hpp"

#include "viewer/core/Log.hpp"

#include <SDL3/SDL_error.h>

#include <algorithm>
#include <utility>

namespace viewer::render
{

void Renderer::swapSnapshotTargets()
{
    ViewTargets& t = snapshotTargets_;
    std::swap(t.hdr, hdrTarget_);
    std::swap(t.depth, depthTarget_);
    std::swap(t.msaaColor, msaaColor_);
    std::swap(t.msaaDepth, msaaDepth_);
    std::swap(t.msaaSceneDepth, msaaSceneDepth_);
    std::swap(t.sceneDepth, sceneDepth_);
    std::swap(t.aaSource, aaSource_);
    std::swap(t.smaaEdges, smaaEdges_);
    std::swap(t.smaaWeights, smaaWeights_);
    std::swap(t.width, targetWidth_);
    std::swap(t.height, targetHeight_);
    std::swap(t.waterMask, waterMask_);
    std::swap(t.waterMaskDepth, waterMaskDepth_);
    std::swap(t.waterMaskWidth, waterMaskWidth_);
    std::swap(t.waterMaskHeight, waterMaskHeight_);
    std::swap(t.waterScene, waterScene_);
    std::swap(t.waterSceneWidth, waterSceneWidth_);
    std::swap(t.waterSceneHeight, waterSceneHeight_);
    std::swap(t.glowMask, glowMask_);
    std::swap(t.glowMaskWidth, glowMaskWidth_);
    std::swap(t.glowMaskHeight, glowMaskHeight_);
}

void Renderer::releaseSnapshot()
{
    ViewTargets& t = snapshotTargets_;
    for(SDL_GPUTexture* texture :
        {t.hdr, t.depth, t.msaaColor, t.msaaDepth, t.msaaSceneDepth, t.sceneDepth, t.aaSource,
         t.smaaEdges, t.smaaWeights, t.waterMask, t.waterMaskDepth, t.waterScene, t.glowMask,
         snapshotImage_, photoImage_})
    {
        if(texture)
        {
            SDL_ReleaseGPUTexture(device_, texture);
        }
    }
    t = {};
    snapshotImage_ = nullptr;
    photoImage_ = nullptr;
    if(photoTransfer_)
    {
        SDL_ReleaseGPUTransferBuffer(device_, photoTransfer_);
        photoTransfer_ = nullptr;
    }
}

bool Renderer::ensureSnapshotImage(uint32_t width, uint32_t height)
{
    if(snapshotImage_ && snapshotWidth_ == width && snapshotHeight_ == height)
    {
        return true;
    }
    if(snapshotImage_)
    {
        SDL_ReleaseGPUTexture(device_, snapshotImage_);
    }
    SDL_GPUTextureCreateInfo info = {};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = swapchainFormat();
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    snapshotImage_ = SDL_CreateGPUTexture(device_, &info);
    snapshotWidth_ = snapshotImage_ ? width : 0;
    snapshotHeight_ = snapshotImage_ ? height : 0;
    if(!snapshotImage_)
    {
        log::error("creating the {}x{} snapshot image failed: {}", width, height, SDL_GetError());
        return false;
    }
    return true;
}

void Renderer::dropPhoto()
{
    if(photoImage_ && !photoInFlight_ && !photoSubmitted_)
    {
        SDL_ReleaseGPUTexture(device_, photoImage_);
        photoImage_ = nullptr;
        photoWidth_ = 0;
        photoHeight_ = 0;
    }
    photo_.reset();
}

void Renderer::keepPhoto(SDL_GPUCommandBuffer* commands)
{
    if(!snapshotImage_ || photoInFlight_ || photoSubmitted_)
    {
        return; // one at a time
    }
    const uint32_t width = snapshotWidth_;
    const uint32_t height = snapshotHeight_;
    if(photoImage_ && (photoWidth_ != width || photoHeight_ != height))
    {
        SDL_ReleaseGPUTexture(device_, photoImage_);
        photoImage_ = nullptr;
    }
    if(!photoImage_)
    {
        SDL_GPUTextureCreateInfo info = {};
        info.type = SDL_GPU_TEXTURETYPE_2D;
        info.format = swapchainFormat();
        info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.width = width;
        info.height = height;
        info.layer_count_or_depth = 1;
        info.num_levels = 1;
        photoImage_ = SDL_CreateGPUTexture(device_, &info);
        photoWidth_ = photoImage_ ? width : 0;
        photoHeight_ = photoImage_ ? height : 0;
    }
    const uint32_t bytes = width * height * 4;
    if(photoTransfer_ && photoTransferBytes_ != bytes)
    {
        SDL_ReleaseGPUTransferBuffer(device_, photoTransfer_);
        photoTransfer_ = nullptr;
    }
    if(!photoTransfer_)
    {
        SDL_GPUTransferBufferCreateInfo transfer = {};
        transfer.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
        transfer.size = bytes;
        photoTransfer_ = SDL_CreateGPUTransferBuffer(device_, &transfer);
        photoTransferBytes_ = photoTransfer_ ? bytes : 0;
    }
    if(!photoImage_ || !photoTransfer_)
    {
        log::error("making room for a {}x{} photo failed: {}", width, height, SDL_GetError());
        return;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
    const SDL_GPUTextureLocation from = {snapshotImage_, 0, 0, 0, 0, 0};
    const SDL_GPUTextureLocation to = {photoImage_, 0, 0, 0, 0, 0};
    SDL_CopyGPUTextureToTexture(copy, &from, &to, width, height, 1, false);
    SDL_GPUTextureRegion source = {};
    source.texture = photoImage_;
    source.w = width;
    source.h = height;
    source.d = 1;
    SDL_GPUTextureTransferInfo destination = {};
    destination.transfer_buffer = photoTransfer_;
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);
    photoSubmitted_ = true;
}

void Renderer::readPhoto()
{
    photoInFlight_ = false;
    if(!photoTransfer_ || photoWidth_ == 0)
    {
        return;
    }
    const auto* mapped =
        static_cast<const uint8_t*>(SDL_MapGPUTransferBuffer(device_, photoTransfer_, false));
    if(!mapped)
    {
        log::error("mapping the photo failed: {}", SDL_GetError());
        return;
    }
    image::MipLevel shot;
    shot.width = photoWidth_;
    shot.height = photoHeight_;
    shot.pixels.assign(mapped, mapped + static_cast<size_t>(shot.width) * shot.height * 4);
    SDL_UnmapGPUTransferBuffer(device_, photoTransfer_);
    const SDL_GPUTextureFormat format = swapchainFormat();
    if(format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM ||
       format == SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB)
    {
        for(size_t i = 0; i < shot.pixels.size(); i += 4)
        {
            std::swap(shot.pixels[i], shot.pixels[i + 2]);
        }
    }
    for(size_t i = 3; i < shot.pixels.size(); i += 4)
    {
        shot.pixels[i] = 255; // opaque, whatever the passes left in alpha
    }
    photo_ = std::move(shot);
}

void Renderer::drawSnapshotOver(const Frame& frame)
{
    if(!frame.target || frame.width == 0 || frame.height == 0)
    {
        return;
    }
    SDL_GPUColorTargetInfo color = {};
    color.texture = frame.target;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
    color.store_op = SDL_GPU_STOREOP_STORE;
    SDL_EndGPURenderPass(SDL_BeginGPURenderPass(frame.commands, &color, 1, nullptr));
    if(!snapshotImage_)
    {
        return;
    }
    // As big as fits, in the middle.
    const float scale =
        std::min(static_cast<float>(frame.width) / static_cast<float>(snapshotWidth_),
                 static_cast<float>(frame.height) / static_cast<float>(snapshotHeight_));
    const auto w = std::max(1u, static_cast<uint32_t>(static_cast<float>(snapshotWidth_) * scale));
    const auto h = std::max(1u, static_cast<uint32_t>(static_cast<float>(snapshotHeight_) * scale));
    SDL_GPUBlitInfo blit = {};
    blit.source.texture = snapshotImage_;
    blit.source.w = snapshotWidth_;
    blit.source.h = snapshotHeight_;
    blit.destination.texture = frame.target;
    blit.destination.x = (frame.width - std::min(w, frame.width)) / 2;
    blit.destination.y = (frame.height - std::min(h, frame.height)) / 2;
    blit.destination.w = std::min(w, frame.width);
    blit.destination.h = std::min(h, frame.height);
    blit.load_op = SDL_GPU_LOADOP_LOAD;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(frame.commands, &blit);
}

} // namespace viewer::render
