#pragma parameter CURVE "Curvature" 0.08 0.0 0.25 0.01
#pragma parameter SCANLINE "Scanline strength" 0.5 0.0 1.0 0.05
#pragma parameter MASK "Mask strength" 0.3 0.0 1.0 0.05
#pragma parameter VIGNETTE "Vignette" 0.35 0.0 1.0 0.05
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
uniform vec2 OutputSize;
#ifdef PARAMETER_UNIFORM
uniform float CURVE, SCANLINE, MASK, VIGNETTE;
#else
#define CURVE 0.08
#define SCANLINE 0.5
#define MASK 0.3
#define VIGNETTE 0.35
#endif
void main() {
    vec2 q = vTex * 2.0 - 1.0;
    float aspect = InputSize.x / InputSize.y;
    q *= 1.0 + CURVE * vec2(q.y * q.y / aspect, q.x * q.x * aspect) * 0.5;
    vec2 p = q * 0.5 + 0.5;
    vec2 e = smoothstep(vec2(0.0), vec2(0.004 * vec2(1.0, aspect)), p) * smoothstep(vec2(0.0), vec2(0.004 * vec2(1.0, aspect)), 1.0 - p);
    if (p.x < 0.0 || p.y < 0.0 || p.x > 1.0 || p.y > 1.0) { FragColor = vec4(0.0, 0.0, 0.0, 1.0); return; }
    vec2 uv = p * InputSize / TextureSize;
    vec3 c = COMPAT_TEXTURE(Texture, uv).rgb;
    c *= c;
    float f = fract(uv.y * TextureSize.y) - 0.5;
    float lum = dot(c, vec3(0.3, 0.6, 0.1));
    float width = mix(0.3, 0.5, lum);
    c *= mix(1.0, exp(-f * f / (2.0 * width * width)) * 1.2, SCANLINE);
    vec2 px = floor(vTex * OutputSize);
    float m = mod(px.x + mod(floor(px.y / 2.0), 2.0) * 1.5, 3.0);
    vec3 mask = vec3(1.0 - MASK);
    if (m < 1.0) mask.r = 1.0; else if (m < 2.0) mask.g = 1.0; else mask.b = 1.0;
    c *= mask * (1.0 + MASK * 0.7);
    float v = 1.0 - VIGNETTE * dot(q * 0.7, q * 0.7);
    c *= v * e.x * e.y;
    FragColor = vec4(sqrt(clamp(c, 0.0, 1.0)), 1.0);
}
#endif
