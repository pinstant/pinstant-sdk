#version 310 es
precision highp float;
in vec4 color;
uniform sampler2D image0;
out vec4 result;
void main() {
    result = color * texture(image0, vec2(0.5));
}
