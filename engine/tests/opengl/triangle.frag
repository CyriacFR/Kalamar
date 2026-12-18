#version 430 core
// The vertex shader omits this location. Maxwell supplies (0, 0, 0, 1).
layout(location=8) in vec4 missing;
layout(location=0) out vec4 pixel;
layout(origin_upper_left) in vec4 gl_FragCoord;
void main() {
    // Split the 144-row test target at the center to expose inverted Y.
    float green = gl_FragCoord.y < 72.0 ? 1.0 : 0.0;
    pixel = vec4(missing.w, missing.x + green, missing.y, 1.0 - missing.z);
}
