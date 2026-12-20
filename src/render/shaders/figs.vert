#version 450
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;
uniform vec4 uView;
out vec2 vUV;
out vec2 vPos;
void main() {
    vec2 n = (aPos - uView.xy) / uView.zw;
    gl_Position = vec4(n.x * 2.0 - 1.0, 1.0 - n.y * 2.0, 0.0, 1.0);
    vUV = aUV;
    vPos = aPos;
}
