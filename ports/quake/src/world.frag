#version 330 core
uniform sampler2D diffuse;
uniform sampler2D illumination;
in vec2 st;
in vec2 lm;
out vec4 color;
void main() {
    vec4 base = texture(diffuse, st);
    color = vec4(base.rgb * (1.0 - texture(illumination, lm).r), base.a);
}
