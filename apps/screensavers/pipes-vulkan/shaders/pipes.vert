#version 450
layout(location=0) in vec3 position;
layout(location=1) in vec4 packed_color;
layout(location=0) out vec3 color;
layout(push_constant) uniform Scene { mat4 matrix; float opacity; } scene;
void main() {
    gl_Position=scene.matrix*vec4(position,1.0);
    color=packed_color.bgr;
}
