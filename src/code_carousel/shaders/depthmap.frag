#version 460 core

out vec4 color;

in vec2 vTexCoord;
uniform sampler2D uDiffuseMap;
uniform int uUseAlpha;

float PlaneApprox(float approx) {
	// Compute partial derivatives of depth.
	float dx = dFdx(gl_FragCoord.z);
	float dy = dFdy(gl_FragCoord.z);

	// Compute second moment E[x^2] over the pixel extents.
	return gl_FragCoord.z*gl_FragCoord.z + approx*(dx*dx + dy*dy);
}

void main(void)
{
	if (uUseAlpha == 1) {
		if (texture(uDiffuseMap, vTexCoord).a < 0.5)
			discard;
	}

	// vec4( E[x], E[x^2], 0, 1.0 )
	color = vec4(gl_FragCoord.z, PlaneApprox(0.25), 0.0, 1.0);
}
