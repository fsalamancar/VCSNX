#version 450

// VCSNX (2026-10-17, docs/superpowers/specs/2026-10-17-cheaper-post-design.md §3.1): the glow's bright pass, one tap
// per 2x2 block of the frame. Texel p of this image holds the block starting at p - 5, tapped where bloom.frag tapped
// it (full-resolution coordinate p - 4), so the sampler clamps to the edge exactly as before.
layout(push_constant) uniform BloomPushConstants {
    vec2 texel_size;
    float threshold;
    float intensity;
} pc;

layout(set = 0, binding = 0) uniform sampler2D scene_color;

layout(location = 0) out vec4 out_color;

float luminance(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
    vec2 position = floor(gl_FragCoord.xy) - 4.0;
    vec3 c = texture(scene_color, position * pc.texel_size).rgb;
    float l = luminance(c);
    float weight = max(l - pc.threshold, 0.0) / max(1.0 - pc.threshold, 1.0e-4);
    out_color = vec4(c * clamp(weight, 0.0, 1.0), 0.0);
}
