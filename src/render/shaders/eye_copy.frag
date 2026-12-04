#version 450

// An eye's image (sRGB-encoded, as the views' output) into a headset's
// image, pixel for pixel, as linear values: OpenXR takes them as linear (an
// sRGB image encodes them again on the way in).
//
// And the comfort vignette (Renderer::Vignette): darkened by each pixel's
// angle from the eye's axis, clear within `radii.x` (radians), black past
// `radii.y`; as wide at every headset and overscan, being in angles.

layout(set = 2, binding = 0) uniform sampler2D eye;
layout(set = 3, binding = 0) uniform EyeCopyFS
{
    // The eye's edges as tangents (left, right, down, up), as
    // render::Camera::edges.
    vec4 edges;
    // x clear within, y black past (radians); x >= y: no vignette.
    // zw the image's size (pixels).
    vec4 radii;
};
layout(location = 0) out vec4 outColor;

vec3 decode(vec3 c)
{
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main()
{
    const vec4 c = texelFetch(eye, ivec2(gl_FragCoord.xy), 0);
    vec3 color = decode(c.rgb);
    if(radii.x < radii.y)
    {
        // The pixel's direction as tangents from the axis (the image's
        // first row at the top).
        const vec2 uv = gl_FragCoord.xy / radii.zw;
        const vec2 t = vec2(mix(edges.x, edges.y, uv.x), mix(edges.w, edges.z, uv.y));
        const float angle = atan(length(t));
        color *= 1.0 - smoothstep(radii.x, radii.y, angle);
    }
    outColor = vec4(color, 1.0);
}
