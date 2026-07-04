#define MAX_SPOTS 32

struct SpotLight {
	vec3 pos;
	vec3 dir;
	vec3 color;
	float cos_in;
	float cos_out;
	float range;
	int shadow_idx;
};

float linstep(float low, float high, float v) {
	return clamp((v-low) / (high-low), 0.0, 1.0);
}

vec3 phong(vec3 L, vec3 V, vec3 N, vec3 lightColor, vec3 diffuseColor, int shininess, float specFactor) {
	float LN = max(0.0, dot(L, N));
	vec3 R = normalize(-L + 2.0 * dot(L, N) * N);	// reflect(-L, N);
	float spec = (LN > 0.0) ? pow(max(0.0, dot(V, R)), shininess) : 0.0;
	vec3 diffuse = LN * diffuseColor * lightColor;
	vec3 specular = specFactor * spec * lightColor;
	return diffuse + specular;
}

float VSM_lit(vec2 moments, float depthLS) {
	if (depthLS <= moments.x) return 1.0;
	float variance = moments.y - (moments.x * moments.x);	// variance = sigma^2
	variance = max(variance, 1e-6);	// clamp
	float diff = depthLS - moments.x;
	return linstep(0.02, 1.0, variance / (variance + diff * diff));	// Chebyshev upper bound
}

vec3 spot_eval(SpotLight s, vec3 P, vec3 N, mat4 light_matrix, sampler2DArray sm) {
	// -- SPOT CONTRIBUTION ---
	// early exit: range
	vec3 Ld = s.pos - P;
	float d = length(Ld);
	if (d > s.range) return vec3(0.0);	// out of cone -> no light

	// early exit: cone 
	vec3 L = Ld / d;
	float cone = smoothstep(s.cos_out, s.cos_in, dot(-L, s.dir));	// wider -> less light
	if (cone <= 0.0) return vec3(0.0);	// == 0 actually

	// early exit: lambert
	float NL = max(dot(N, L), 0.0);
	if (NL <= 0.0) return vec3(0.0);

	float att = 1.0 - smoothstep(0.0, s.range, d);	// further -> less light

	// --- SHADOW LIT ---
	float shadow = 1.0;
	float layer = s.shadow_idx;
	if (layer >= 0) {	// no shadow in array -> in light
		vec4 vCoordLS = light_matrix * vec4(P, 1.0);
		if (vCoordLS.w > 0.0) {		// not in spotlight frustum -> in light
			vec4 pLS = (vCoordLS / vCoordLS.w)*0.5 + 0.5;
			if (pLS.x >= 0.0 && pLS.x <= 1.0 && pLS.y >= 0.0 && pLS.y <= 1.0) {		// note*
				shadow = VSM_lit(texture(sm, vec3(pLS.xy, layer)).xy, pLS.z);
			}
		}
	}
	return s.color * (NL * cone * att * shadow);
}

// note*
// if:		u < 0 || v < 0 || u > 1 || v > 1
// then:	it is in light
//
// in our case:
// if:		u >= 0 && u <= 1 && v >= 0 && v <= 0
// then:	it is in shadow, eval it