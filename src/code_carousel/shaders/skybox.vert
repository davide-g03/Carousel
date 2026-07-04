#version 460 core
layout(location = 0) in vec3 aPosition;

uniform mat4 uProj;
uniform mat4 uView;

out vec3 vDir;

void main() {
	vDir = vec3(aPosition.x, aPosition.y, aPosition.z);
	vec4 pos = uProj * uView * vec4(aPosition, 1.0);
	gl_Position = pos.xyww;	// forcing z = w to get depth = 1.0 in NDC (always on background)
}