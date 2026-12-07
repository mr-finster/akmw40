#version 450
in vec2 vUV;
in vec4 vColor;
out vec4 oColor;
uniform sampler2D uFont;
void main() {
    float a = texelFetch(uFont, ivec2(floor(vUV)), 0).r;
    if (a < 0.5) discard;
    oColor = vColor;
}
