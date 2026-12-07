#pragma parameter BLUR "Softness" 0.6 0.0 1.5 0.05
#pragma parameter BLEED "Colour bleed" 0.5 0.0 1.0 0.05
#pragma parameter LINES "Scanlines" 0.2 0.0 1.0 0.05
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
uniform vec2 TextureSize;
uniform vec2 InputSize;
#ifdef PARAMETER_UNIFORM
uniform float BLUR, BLEED, LINES;
#else
#define BLUR 0.6
#define BLEED 0.5
#define LINES 0.2
#endif
const mat3 toYiq = mat3(0.299, 0.596, 0.211, 0.587, -0.274, -0.523, 0.114, -0.322, 0.312);
const mat3 toRgb = mat3(1.0, 1.0, 1.0, 0.956, -0.272, -1.106, 0.621, -0.647, 1.703);
void main() {
    vec2 uv = vTex * InputSize / TextureSize;
    float dx = BLUR / TextureSize.x;
    vec3 y = vec3(0.0), iq = vec3(0.0);
    float wy = 0.0, wc = 0.0;
    for (int i = -3; i <= 3; i++) {
        vec3 s = toYiq * COMPAT_TEXTURE(Texture, uv + vec2(float(i) * dx, 0.0)).rgb;
        float a = exp(-float(i * i) / 2.0), b = exp(-float(i * i) / (2.0 + 6.0 * BLEED));
        y += s * a; wy += a;
        iq += s * b; wc += b;
    }
    vec3 c = toRgb * vec3(y.x / wy, iq.y / wc, iq.z / wc);
    float f = fract(uv.y * TextureSize.y) - 0.5;
    c *= 1.0 - LINES * (f * f * 4.0);
    FragColor = vec4(clamp(c, 0.0, 1.0), 1.0);
}
#endif
