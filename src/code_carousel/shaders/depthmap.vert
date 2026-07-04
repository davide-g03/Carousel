#version 460 core 
layout (location = 0) in vec3 aPosition;
layout (location = 4) in vec2 aTexCoord;

out vec2 vTexCoord;

uniform mat4 uModel;
uniform mat4 uLightMatrix;

void main(void)
{
	vTexCoord = aTexCoord;
	gl_Position = uLightMatrix * uModel * vec4(aPosition, 1.0); 
}
