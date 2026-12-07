#pragma parameter GAP "Gap darkness" 0.45 0.0 1.0 0.05
#pragma parameter GAPW "Gap width" 0.12 0.02 0.4 0.02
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
uniform float GAP, GAPW;
#else
#define GAP 0.45
#define GAPW 0.12
#endif
void main() {
    vec2 uv = vTex * InputSize / TextureSize;
    vec3 c = COMPAT_TEXTURE(Texture, uv).rgb;
    vec2 cell = fract(uv * TextureSize);
    vec2 aa = vec2(TextureSize / OutputSize) * 1.5;
    vec2 g = smoothstep(vec2(0.0), vec2(GAPW) + aa, cell) * smoothstep(vec2(0.0), vec2(GAPW) + aa, 1.0 - cell);
    c *= mix(1.0 - GAP, 1.0, g.x * g.y);
    FragColor = vec4(c, 1.0);
}
#endif
