#version 460 core

out vec4 color;

in vec3 vDir;
uniform samplerCube uSkybox;
uniform float uSunStrength;

void main() {
	vec3 sky = texture(uSkybox, vDir).rgb;

	float night = 1.0 - uSunStrength;

	// scaling lum with brightness to balance bright/dark pixels
	float lum = (sky.r + sky.g + sky.b) / 3.0;
	lum *= 0.4;

	float dim = 1.0 - lum * night;
	dim = mix(0.06, dim, uSunStrength);

	color = vec4(sky * dim, 1.0);
}