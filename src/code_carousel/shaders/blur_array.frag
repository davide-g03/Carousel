// joined directives
out vec4 color;

in vec2 vTexCoord;

uniform int uLayer;
uniform sampler2DArray uMoments;

const int RADIUS = 6;	// kernel 13
const float SIGMA = 4.0;

vec4 sample_at(vec2 uv) {
	return texture(uMoments, vec3(uv, float(uLayer)));
}

void main() {
	color = vec4(blur_1d(vTexCoord, RADIUS, SIGMA).xy, 0.0, 1.0);
}
