#version 450
in vec2 vUV;
in vec2 vPos;
out vec4 oColor;
uniform sampler2D uFigs;
uniform sampler2D uCanvas;
uniform vec2 uSpan;
uniform vec4 uCanvasAt;
void main() {
    ivec2 t = ivec2(floor(vPos + uCanvasAt.xy));
    if (t.x >= 0 && t.y >= 0 && float(t.x) < uCanvasAt.z && float(t.y) < uCanvasAt.w) {
        int a = int(floor(texelFetch(uCanvas, t, 0).a * 255.0 + 0.5));
        if ((a & 64) != 0) discard;
    }
    vec2 pos = vUV;
    if (uSpan.x <= 1.0 && uSpan.y <= 1.0) {
        vec2 b = vUV + 0.5 * uSpan;
        vec2 e = floor(b);
        pos = e - 0.5 + clamp((b - e) / uSpan, 0.0, 1.0);
    }
    vec4 c = texture(uFigs, pos / vec2(textureSize(uFigs, 0)));
    if (c.a < 0.004) discard;
    oColor = vec4(c.rgb / c.a, c.a);
}
