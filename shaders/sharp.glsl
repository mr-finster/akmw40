#if defined(VERTEX)
#if __VERSION__ >= 130
#define COMPAT_VARYING out
#define COMPAT_ATTRIBUTE in
#else
#define COMPAT_VARYING varying
#define COMPAT_ATTRIBUTE attribute
#endif
COMPAT_ATTRIBUTE vec4 VertexCoord;
COMPAT_ATTRIBUTE vec4 TexCoord;
COMPAT_VARYING vec2 vTex;
uniform mat4 MVPMatrix;
void main() {
    gl_Position = MVPMatrix * VertexCoord;
    vTex = TexCoord.xy;
}
#elif defined(FRAGMENT)
#if __VERSION__ >= 130
#define COMPAT_VARYING in
#define COMPAT_TEXTURE texture
out vec4 FragColor;
#else
#define COMPAT_VARYING varying
#define FragColor gl_FragColor
#define COMPAT_TEXTURE texture2D
#endif
COMPAT_VARYING vec2 vTex;
uniform sampler2D Texture;
uniform float MegaDrive;
vec3 md(vec3 v) {
    vec3 x = clamp(v * 255.0, 0.0, 255.0);
    vec3 best = 52.0 * vec3(greaterThan(x, vec3(26.0))) + 35.0 * vec3(greaterThan(x, vec3(69.5))) +
                29.0 * vec3(greaterThan(x, vec3(101.5))) + 28.0 * vec3(greaterThan(x, vec3(130.0))) +
                28.0 * vec3(greaterThan(x, vec3(158.0))) + 34.0 * vec3(greaterThan(x, vec3(189.0))) +
                49.0 * vec3(greaterThan(x, vec3(230.5)));
    return best / 255.0;
}
uniform vec2 OutputSize;
uniform float AreaOld;
#if __VERSION__ >= 130
vec3 area() {
    vec2 ts = vec2(textureSize(Texture, 0));
    vec2 r = ts / max(OutputSize, vec2(1.0));
    vec2 c = vTex * ts;
    vec2 a = c - 0.5 * r, b = c + 0.5 * r;
    if (r.x <= 1.0 && r.y <= 1.0) {
        vec2 e = floor(b);
        vec2 pos = e - 0.5 + clamp((b - e) / r, 0.0, 1.0);
        return COMPAT_TEXTURE(Texture, pos / ts).rgb;
    }
    if (r.x > 2.0 || r.y > 2.0) return COMPAT_TEXTURE(Texture, vTex).rgb;
    vec2 n = floor(a);
    vec2 w0 = max(vec2(0.0), min(b, n + 1.0) - a);
    vec2 w1 = max(vec2(0.0), min(b, n + 2.0) - max(a, n + 1.0));
    vec2 w2 = max(vec2(0.0), b - max(a, n + 2.0));
    vec2 wa = w0 + 0.5 * w1, wb = 0.5 * w1 + w2;
    vec2 pa = n + 0.5 + 0.5 * w1 / max(wa, vec2(1e-6));
    vec2 pb = n + 1.5 + w2 / max(wb, vec2(1e-6));
    vec3 sum = wa.x * wa.y * COMPAT_TEXTURE(Texture, vec2(pa.x, pa.y) / ts).rgb +
               wb.x * wa.y * COMPAT_TEXTURE(Texture, vec2(pb.x, pa.y) / ts).rgb +
               wa.x * wb.y * COMPAT_TEXTURE(Texture, vec2(pa.x, pb.y) / ts).rgb +
               wb.x * wb.y * COMPAT_TEXTURE(Texture, vec2(pb.x, pb.y) / ts).rgb;
    return sum / (r.x * r.y);
}
#endif
void main() {
#if __VERSION__ >= 130
    if (AreaOld < 0.5) {
        vec3 c = area();
        if (MegaDrive > 0.5) {
            vec3 m = md(c);
            c = mix(c, m, vec3(lessThanEqual(abs(m - c), vec3(3.5 / 255.0))));
        }
        FragColor = vec4(c, 1.0);
        return;
    }
#endif
    vec3 c = COMPAT_TEXTURE(Texture, vTex).rgb;
    if (MegaDrive > 0.5) c = md(c);
    FragColor = vec4(c, 1.0);
}
#endif
