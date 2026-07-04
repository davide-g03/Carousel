// joined directives
uniform vec2 uDir;

vec4 sample_at(vec2 uv);

// kernel size: 2*RADIUS + 1
vec4 blur_1d(vec2 texCoord, int radius, float sigma) {
	float sum = 0.0;
	vec4 m = vec4(0.0);
	for (int i = 0; i <= radius; ++i) {
		float w = exp(-float(i * i) / (2.0 * sigma * sigma));
		if (i == 0) {
			m += sample_at(texCoord) * w;
			sum += w;
		} else {
			m += sample_at(texCoord + float(i) * uDir) * w;
			m += sample_at(texCoord - float(i) * uDir) * w;
			sum += 2.0 * w;
		}
	}
	return m / sum;
}