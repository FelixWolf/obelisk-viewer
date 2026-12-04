#include "viewer/image/J2kEncoder.hpp"

#include <openjpeg.h>

#include <algorithm>
#include <cstring>

namespace viewer::image
{

namespace
{

// The codestream written into memory.
struct Output
{
    std::vector<uint8_t> data;
    size_t pos = 0;
};

OPJ_SIZE_T streamWrite(void* buffer, OPJ_SIZE_T bytes, void* user)
{
    auto* out = static_cast<Output*>(user);
    if(out->pos + bytes > out->data.size())
    {
        out->data.resize(out->pos + bytes);
    }
    std::memcpy(out->data.data() + out->pos, buffer, bytes);
    out->pos += bytes;
    return bytes;
}

OPJ_OFF_T streamSkip(OPJ_OFF_T bytes, void* user)
{
    auto* out = static_cast<Output*>(user);
    const auto target = std::max<OPJ_OFF_T>(static_cast<OPJ_OFF_T>(out->pos) + bytes, 0);
    if(static_cast<size_t>(target) > out->data.size())
    {
        out->data.resize(static_cast<size_t>(target));
    }
    out->pos = static_cast<size_t>(target);
    return bytes;
}

OPJ_BOOL streamSeek(OPJ_OFF_T pos, void* user)
{
    auto* out = static_cast<Output*>(user);
    if(pos < 0)
    {
        return OPJ_FALSE;
    }
    if(static_cast<size_t>(pos) > out->data.size())
    {
        out->data.resize(static_cast<size_t>(pos));
    }
    out->pos = static_cast<size_t>(pos);
    return OPJ_TRUE;
}

void quietHandler(const char*, void*) {}

} // namespace

std::vector<uint8_t> encodeJ2c(const MipLevel& rgba)
{
    if(rgba.width == 0 || rgba.height == 0 ||
       rgba.pixels.size() < static_cast<size_t>(rgba.width) * rgba.height * 4)
    {
        return {};
    }
    opj_image_cmptparm_t components[3] = {};
    for(opj_image_cmptparm_t& c : components)
    {
        c.dx = 1;
        c.dy = 1;
        c.w = rgba.width;
        c.h = rgba.height;
        c.prec = 8;
        c.sgnd = 0;
    }
    opj_image_t* image = opj_image_create(3, components, OPJ_CLRSPC_SRGB);
    if(!image)
    {
        return {};
    }
    image->x0 = 0;
    image->y0 = 0;
    image->x1 = rgba.width;
    image->y1 = rgba.height;
    const size_t count = static_cast<size_t>(rgba.width) * rgba.height;
    for(size_t i = 0; i < count; i++)
    {
        for(size_t c = 0; c < 3; c++)
        {
            image->comps[c].data[i] = rgba.pixels[i * 4 + c];
        }
    }

    opj_cparameters_t parameters;
    opj_set_default_encoder_parameters(&parameters);
    // Lossy (the 9/7 wavelet), RGB decorrelated, in layers of rising
    // quality (compression ratios), as the grid's textures are.
    parameters.irreversible = 1;
    parameters.tcp_mct = 1;
    constexpr float kRates[] = {1920.0f, 480.0f, 120.0f, 30.0f, 10.0f};
    parameters.tcp_numlayers = static_cast<int>(std::size(kRates));
    for(size_t i = 0; i < std::size(kRates); i++)
    {
        parameters.tcp_rates[i] = kRates[i];
    }
    parameters.cp_disto_alloc = 1;
    // Levels down to a few pixels across (at most OpenJPEG's own limit).
    int resolutions = 1;
    for(uint32_t side = std::min(rgba.width, rgba.height); side > 4 && resolutions < 7; side /= 2)
    {
        resolutions++;
    }
    parameters.numresolution = resolutions;

    opj_codec_t* codec = opj_create_compress(OPJ_CODEC_J2K);
    std::vector<uint8_t> result;
    if(codec)
    {
        opj_set_info_handler(codec, quietHandler, nullptr);
        opj_set_warning_handler(codec, quietHandler, nullptr);
        opj_set_error_handler(codec, quietHandler, nullptr);
        Output out;
        opj_stream_t* stream = opj_stream_create(OPJ_J2K_STREAM_CHUNK_SIZE, OPJ_FALSE);
        if(stream && opj_setup_encoder(codec, &parameters, image))
        {
            opj_stream_set_user_data(stream, &out, nullptr);
            opj_stream_set_write_function(stream, streamWrite);
            opj_stream_set_skip_function(stream, streamSkip);
            opj_stream_set_seek_function(stream, streamSeek);
            if(opj_start_compress(codec, image, stream) && opj_encode(codec, stream) &&
               opj_end_compress(codec, stream))
            {
                result = std::move(out.data);
            }
        }
        if(stream)
        {
            opj_stream_destroy(stream);
        }
        opj_destroy_codec(codec);
    }
    opj_image_destroy(image);
    return result;
}

} // namespace viewer::image
