#version 450
// The finished picture into a window whose panel is mounted sideways (turn.inc): one triangle over the viewport. A place in the picture is o + x * ax + y * ay, x and y from 0 to 1 over the viewport. upscale.py makes turn_spv.h
layout(push_constant) uniform P { vec2 o, ax, ay; };
layout(location = 0) out vec2 at;
void main() { vec2 q = vec2(gl_VertexIndex == 1 ? 2.0 : 0.0, gl_VertexIndex == 2 ? 2.0 : 0.0); at = o + q.x * ax + q.y * ay; gl_Position = vec4(q * 2.0 - 1.0, 0.0, 1.0); }
