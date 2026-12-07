#version 450
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uTex;
uniform float uSpan;
uniform float uWipe;
uniform float uDissolve;
uniform float uPx;
uniform vec4 uIris;
void main() {
    if (uIris.z >= 0.0) {
        if (length(vec2((vUV.x - uIris.x) * uIris.w, vUV.y - uIris.y)) < uIris.z) discard;
        oColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    if (vUV.x > uWipe) discard;
    if (uDissolve < 1.0) {
        ivec2 q = ivec2(mod(floor(gl_FragCoord.xy / max(uPx, 1.0)), 4.0));
        int bm[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
        if ((float(bm[q.y * 4 + q.x]) + 0.5) / 16.0 < uDissolve) discard;
    }
    float u = (vUV.x - 0.5) * uSpan + 0.5;
    vec3 c = (u < 0.0 || u > 1.0) ? vec3(0.0) : texture(uTex, vec2(u, vUV.y)).rgb;
    float edge = uWipe - vUV.x;
    if (uWipe < 1.0) c = mix(c, vec3(1.0, 0.97, 0.8), clamp(1.0 - edge * 160.0, 0.0, 1.0) * 0.85);
    oColor = vec4(c, 1.0);
}
