#version 450

// VCSNX (2026-10-17): the glow's horizontal pass. Output (i, y) sums the five blocks 4i + 1 + 3k of the bright pass,
// which sit at its columns 4i + 6 + 3k; past the right edge every block reads the last column.
layout(set = 0, binding = 0) uniform sampler2D bright;

layout(location = 0) out vec4 out_color;

void main() {
    const float w[5] = float[5](0.06136, 0.24477, 0.38774, 0.24477, 0.06136);
    ivec2 size = textureSize(bright, 0);
    ivec2 p = ivec2(gl_FragCoord.xy);
    vec3 sum = vec3(0.0);
    for (int k = -2; k <= 2; ++k) {
        int x = min(4 * p.x + 6 + 3 * k, size.x - 1);
        sum += texelFetch(bright, ivec2(x, p.y), 0).rgb * w[k + 2];
    }
    out_color = vec4(sum, 0.0);
}
