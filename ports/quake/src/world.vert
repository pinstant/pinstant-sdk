#version 330 core
layout(location = 0) in vec3 position;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec2 lightUV;
uniform mat4 mvp;
out vec2 st;
out vec2 lm;
void main() {
    gl_Position = mvp * vec4(position, 1.0);
    st = uv;
    lm = lightUV;
}
