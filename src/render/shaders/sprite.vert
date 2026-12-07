#version 450
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
layout(location = 2) in float aAlpha;
layout(location = 3) in vec2 aBase;
uniform vec4 uView;
out vec2 vUV;
out vec2 vPos;
out float vAlpha;
out vec2 vBase;
void main() {
    vec2 n = (aPos - uView.xy) / uView.zw;
    gl_Position = vec4(n.x * 2.0 - 1.0, 1.0 - n.y * 2.0, 0.0, 1.0);
    vUV = aUV;
    vPos = aPos;
    vAlpha = aAlpha;
    vBase = aBase;
}
