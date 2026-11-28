#version 450

// A glyph: the atlas's coverage (its alpha) times its color, premultiplied
// (blended over sRGB-encoded values, as the official viewer's text is); a
// color glyph (an emoji's) its own colors, already premultiplied, faded by
// its color's alpha.

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec4 inColor;
layout(location = 2) flat in uint inFlags;
layout(set = 2, binding = 0) uniform sampler2D glyphs;
layout(location = 0) out vec4 outColor;

void main()
{
    const vec4 texel = texture(glyphs, inUv);
    if(inFlags != 0u)
    {
        outColor = texel * inColor.a;
        if(outColor.a <= 0.0)
        {
            discard;
        }
        return;
    }
    const float alpha = texel.a * inColor.a;
    if(alpha <= 0.0)
    {
        discard;
    }
    outColor = vec4(inColor.rgb * alpha, alpha);
}
