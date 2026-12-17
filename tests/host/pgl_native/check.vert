#version 310 es
precision highp float;
layout(location = 0) in vec2 pos;
layout(location = 1) in vec4 tint;
uniform vec2 offset;
out vec4 color;
void main() {
    gl_Position = vec4(pos + offset + vec2(float(gl_InstanceID), 0.0), 0.0, 1.0);
    color = tint;
}
