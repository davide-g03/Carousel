// joined directives
layout (location = 0) in vec3 aPosition; 
layout (location = 1) in vec3 aColor; 
layout (location = 2) in vec3 aNormal;
layout (location = 3) in vec3 aTangent;
layout (location = 4) in vec2 aTexCoord;

// *: any value for pointX fine as long as it draws the line

out vec2 vTexCoord;
out vec4 vCoordLS;
out vec3 vLdirTS;
out vec3 vVdirTS;

out mat3 vTBN;
out vec3 vPosWS;

uniform int uTexScale;
uniform mat4 uProj;
uniform mat4 uView;
uniform mat4 uModel;
uniform mat4 uLightMatrix;

void main(void)
{
	vCoordLS = uLightMatrix * uModel * vec4(aPosition, 1.0);
	vec4 vCoordLS_NDC = (vCoordLS / vCoordLS.w);	// [-1, 1]
	vec4 f = vec4(vCoordLS_NDC.xy,  1, 1.0);		// far* (point0 in NDC)
	vec4 n = vec4(vCoordLS_NDC.xy, -1, 1.0);		// near (point1 in NDC)
	vec4 fWS = inverse(uLightMatrix) * f;
	fWS /= fWS.w;	// point0 in WS
	vec4 nWS = inverse(uLightMatrix) * n;
	nWS /= nWS.w;	// point1 in WS

	// line (point1 - point0) = uModel*light
	vec4 vLWS = normalize(nWS - fWS);

	vTexCoord = aTexCoord * uTexScale;	// scale UV

	// build tangent frame (TBN)
	mat3 normalMatrix = transpose(inverse(mat3(uModel)));

	vec3 T = normalize(mat3(uModel) * aTangent);	// tangent
	vec3 N = normalize(normalMatrix * aNormal);		// normal
	T = normalize(T - dot(T, N) * N);				// Gram-Schmidt
	vec3 B = cross(N, T);							// bitangent

	// tangent -> world
	vTBN = mat3(T, B, N);	// frag nor WS
	vPosWS = (uModel * vec4(aPosition, 1.0)).xyz;	// frag pos WS

	// world -> tangent
	mat3 TF_WS = transpose(vTBN);

	// light direction in tangent space (diffusive)
	vLdirTS = TF_WS * vLWS.xyz;

	vec3 viewVS = (vec4(0.0,0.0,0.0,1.0) - uView*uModel*vec4(aPosition, 1.0)).xyz; 
	// view direction in tangent space (specular)
	vVdirTS = TF_WS * (inverse(uView)*vec4(viewVS,0.0)).xyz;

	gl_Position = uProj * uView * uModel * vec4(aPosition, 1.0); 
}
