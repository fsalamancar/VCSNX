#version 450

// VCSNX (2026-10-17): the glow's vertical pass, into the quarter-resolution glow the add pass reads. Output (i, j)
// sums rows 4j + 6 + 3l of the horizontal pass, then applies bloom.frag's intensity and tint.
layout(push_constant) uniform BloomPushConstants {
    vec2 texel_size;
    float threshold;
    float intensity;
} pc;

layout(set = 0, binding = 0) uniform sampler2D horizontal;

layout(location = 0) out vec4 out_color;

void main() {
    const float w[5] = float[5](0.06136, 0.24477, 0.38774, 0.24477, 0.06136);
    ivec2 size = textureSize(horizontal, 0);
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 sum = vec3(0.0);
    for (int l = -2; l <= 2; ++l) {
        int y = min(4 * p.y + 6 + 3 * l, size.y - 1);
        sum += texelFetch(horizontal, ivec2(p.x, y), 0).rgb * w[l + 2];
    }
    out_color = vec4(sum * pc.intensity * vec3(1.0, 0.93, 0.97), 1.0);
}
