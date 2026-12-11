#version 450
layout(location=0) in vec3 color;
layout(location=0) out vec4 result;
layout(push_constant) uniform Scene { mat4 matrix; float opacity; } scene;
void main() {
    result=vec4(mix(vec3(13.0,11.0,16.0)/255.0,color,scene.opacity),1.0);
}
