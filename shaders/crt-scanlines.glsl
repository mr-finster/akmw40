#pragma parameter SCANLINE "Scanline strength" 0.55 0.0 1.0 0.05
#pragma parameter MASK "Mask strength" 0.25 0.0 1.0 0.05
#pragma parameter GLOW "Glow" 0.15 0.0 0.6 0.05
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
uniform float SCANLINE, MASK, GLOW;
#else
#define SCANLINE 0.55
#define MASK 0.25
#define GLOW 0.15
#endif
vec3 lin(vec3 c) { return c * c; }
void main() {
    vec2 uv = vTex * InputSize / TextureSize;
    vec2 texel = 1.0 / TextureSize;
    float line = uv.y * TextureSize.y;
    float f = fract(line) - 0.5;
    vec3 c = lin(COMPAT_TEXTURE(Texture, uv).rgb);
    vec3 glow = lin(COMPAT_TEXTURE(Texture, uv + vec2(texel.x, 0.0)).rgb) + lin(COMPAT_TEXTURE(Texture, uv - vec2(texel.x, 0.0)).rgb) +
                lin(COMPAT_TEXTURE(Texture, uv + vec2(0.0, texel.y)).rgb) + lin(COMPAT_TEXTURE(Texture, uv - vec2(0.0, texel.y)).rgb);
    float lum = dot(c, vec3(0.3, 0.6, 0.1));
    float width = mix(0.28, 0.5, lum);
    float beam = exp(-f * f / (2.0 * width * width));
    c *= mix(1.0, beam * 1.25, SCANLINE);
    float m = mod(floor(vTex.x * OutputSize.x), 3.0);
    vec3 mask = vec3(m == 0.0 ? 1.0 : 1.0 - MASK, m == 1.0 ? 1.0 : 1.0 - MASK, m == 2.0 ? 1.0 : 1.0 - MASK);
    c = c * mask * (1.0 + MASK * 0.6) + glow * 0.25 * GLOW;
    FragColor = vec4(sqrt(clamp(c, 0.0, 1.0)), 1.0);
}
#endif
