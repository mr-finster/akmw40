#version 450
in vec2 vUV;
out vec4 oColor;
uniform sampler2D uCanvas;
uniform sampler2D uCanvasHi;
uniform float uHiScale;
uniform vec2 uCanvasSize;

const float CONTENT = 128.0, FAR = 32.0;
bool has(float a, float bit) { return mod(floor(a / bit), 2.0) == 1.0; }

bool skyPx(vec2 q) {
    ivec2 t = ivec2(floor(q));
    if (t.x < 0 || t.y < 0 || float(t.x) >= uCanvasSize.x || float(t.y) >= uCanvasSize.y) return false;
    float a = floor(texelFetch(uCanvas, t, 0).a * 255.0 + 0.5);
    if (!has(a, CONTENT) || has(a, FAR)) return false;
    ivec2 n = ivec2(uCanvasSize * uHiScale);
    vec3 k = texelFetch(uCanvasHi, clamp(ivec2(floor(q * uHiScale)), ivec2(0), n - 1), 0).rgb;
    if (!(k.b > 0.5 && k.b > k.r + 0.3 && k.b > k.g + 0.2)) return false;
    for (int i = 0; i < 4; i++) {
        vec2 d = i == 0 ? vec2(3.0, 0.0) : i == 1 ? vec2(-3.0, 0.0) : i == 2 ? vec2(0.0, 3.0) : vec2(0.0, -3.0);
        vec3 o = texelFetch(uCanvasHi, clamp(ivec2(floor((q + d) * uHiScale)), ivec2(0), n - 1), 0).rgb;
        if (any(greaterThan(abs(o - k), vec3(0.01)))) return false;
    }
    return true;
}

void main() {
    vec2 p = floor(vUV * uCanvasSize) + 0.5;
    float sd = 99.0;
    for (int ri = 0; ri < 4 && sd > 98.0; ri++) {
        float r = 4.0 + 6.0 * float(ri);
        for (int di = 0; di < 8; di++) {
            float ang = float(di) * 0.7853982;
            vec2 d = vec2(cos(ang), sin(ang));
            if (skyPx(p + d * r) && skyPx(p + d * (r + 16.0)) && skyPx(p + d * (r + 32.0)) && skyPx(p + d * (r + 48.0))) {
                sd = r;
                break;
            }
        }
    }
    oColor = vec4(sd / 255.0, 0.0, 0.0, 1.0);
}
