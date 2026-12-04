#version 450

// The HUD image over the view: it's premultiplied by its coverage (drawn
// into a transparent image) and sRGB-encoded, as the view's output is.
// Stretched over `area` of the view (its corner and size, in the view's
// texture coordinates); past it, its edges carry on (a clamped sampler).

layout(location = 0) in vec2 inUv;
layout(set = 2, binding = 0) uniform sampler2D hud;
layout(set = 3, binding = 0) uniform HudCompositeFS
{
    vec4 area;
};
layout(location = 0) out vec4 outColor;

void main()
{
    outColor = texture(hud, (inUv - area.xy) / area.zw);
}
