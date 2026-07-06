// joined directives

out vec4 color;

in vec2 vTexCoord;
in vec4 vCoordLS;
in vec3 vLdirTS;	// diffusive
in vec3 vVdirTS;	// specular

uniform vec3 uColor;
uniform int uEmissive;
uniform sampler2D uShadowMap;
uniform sampler2D uDiffuseMap;
uniform sampler2D uNormalMap;
uniform int uUseAlpha;

// SPOTS
in vec3 vPosWS;
in mat3 vTBN;

uniform SpotLight uSpots[MAX_SPOTS];
uniform mat4 uSpotMatrix[MAX_SPOTS];
uniform sampler2DArray uSpotShadow;
uniform int uNumSpots;
uniform float uSunStrength;

void main(void)
{
	if (uEmissive == 1) {
		color = vec4(uColor, 1.0);
		return;
	}
	
	vec4 tex = texture(uDiffuseMap, vTexCoord.xy);
	if (uUseAlpha == 1) {
		if (tex.a < 0.5)
			discard;
	}

	vec4 pLS = (vCoordLS / vCoordLS.w)*0.5 + 0.5;

	// [0, 1] RGB -> [-1, 1]
	vec3 N = texture(uNormalMap, vTexCoord.xy).xyz;
	bool hasNormalMap = dot(N, N) > 0.0001;	// if not, set flat normal
	N = hasNormalMap ? normalize(N * 2.0 - 1.0) : vec3(0.0, 0.0, 1.0);
	vec3 L = normalize(vLdirTS);
	vec3 V = normalize(vVdirTS);

	vec3 lightColor = vec3(1.0);	// sunset color maybe?
	float ambient = 0.15;

	float lit = VSM_lit(texture(uShadowMap, pLS.xy).xy, pLS.z);
	float specFactor = hasNormalMap ? 0.8 : 0.0;	// no specular for terrain
	vec3 ph = phong(L, V, N, lightColor, tex.xyz, 32, specFactor);

	vec3 norWS = normalize(vTBN * N);
	vec3 spots_tot = vec3(0.0);
	for (int i = 0; i < uNumSpots; ++i) {
		spots_tot += spot_eval(uSpots[i], vPosWS, norWS, uSpotMatrix[i], uSpotShadow);
	}
	color = vec4(tex.xyz * ambient + ph * lit * uSunStrength + tex.xyz * spots_tot, 1.0);
}
