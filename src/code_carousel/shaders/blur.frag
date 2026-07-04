// joined directives
out vec4 color;

in vec2 vTexCoord;

uniform sampler2D uMoments;

const int RADIUS = 3;	// kernel 7
const float SIGMA = 2.5;

vec4 sample_at(vec2 uv) {
	return texture(uMoments, uv);
}

void main() {
	color = vec4(blur_1d(vTexCoord, RADIUS, SIGMA).xy, 0.0, 1.0);
}