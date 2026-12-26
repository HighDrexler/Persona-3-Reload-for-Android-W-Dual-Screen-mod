#version 450
layout(set = 0, binding = 0) uniform sampler2D t;
layout(location = 0) in vec2 at; layout(location = 0) out vec4 o;
void main() { o = vec4(textureLod(t, at, 0.0).rgb, 1.0); }
