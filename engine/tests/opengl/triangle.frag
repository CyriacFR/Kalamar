#version 430 core
// The vertex shader omits this location. Maxwell supplies (0, 0, 0, 1).
layout(location=8) in vec4 missing;
layout(location=0) out vec4 pixel;
void main() { pixel = vec4(missing.w, missing.x, missing.y, 1.0 - missing.z); }
