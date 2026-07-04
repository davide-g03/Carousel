# NOTE C++
> In C++ la referenza &, una volta indirizzata ad una cella di memoria, NON può essere riassegnata come i classici puntatori. Tuttavia ha comportamenti ingannevoli:
```cpp
render_context ctx = {
	.sh = depth_shader
}
ctx.sh = basic_shader	// NON ASSEGNA***
```
***: In questo caso l'operazione NON fallisce, piuttosto copia tutti i campi di `basic_shader` in `depth_shader`! Quindi può essere un bug molto ingannevole.

---
# Note progetto
## TO DO
- Migliorare l'ottimizzazione.

## Note asset
- `realistic_tree`: 0.6f
- `low_poly_tree`: 0.02f 

## Note `to_track`
Esempio `cols=3` e `num_points=4`:
```
i=0:  [0]  [1]  [2]
i=1:  [3]  [4]  [5]
i=2:  [6]  [7]  [8]
i=3:  [9]  [10] [11]
```
Nastro k=0 (colonne 0-1) [più il ponte di cui dopo]:
```
0, 1, 3, 4, 6, 7, 9, 10, [10, 1]
```
Per k=1 (colonne 1-2) si ha k>0 quindi si chiude l'anello creando un "ponte" (10, 1) per collegare i nastri usando vertici invisibili. Poi effettiva creazione del nastro k=1, con primo vertice emesso: k (=1).
```
10, 1
```
Quindi nella GPU si ha:
```
..., 9, 10, 10, 1, 1, 2, 4, 5, ...
```
Ottenendo così il comportamento desiderato:
```
(9, 10, 10) -> 2 vertici uguali -> area 0 -> invisibile
(10, 1, 1)  -> 2 vertici uguali -> area 0 -> invisibile
(1, 1, 2)   -> 2 vertici uguali -> area 0 -> invisibile
(2, 4, 5)   -> primo triangolo visibile del nastro k
```

## Note kernel size
Filtro Gaussiano 1D:
$$
f(x) = \frac{e^{\frac{-x^2}{2 \sigma^2}}}{\sigma \sqrt{2\pi}}
$$
Con $x = i$ per $i = 0, \dots, \text{RADIUS}$ ma si evita il calcolo della radice quadrata e l'introduzione del $\pi$ (che essendo irrazionale è meglio evitare) sommando i vari valori al fine di ottenere la somma totale `sum`, necessaria a normalizzare subito dopo i singoli termini.

Pseudocodice, in realtà adattato affinché si possa cambiare radius e sigma per ogni shader/chiamata:
```cpp
const int RADIUS = 4;		// kernel size: 2*RADIUS + 1
const float SIGMA = 2.0;	// distribution
vec4 sample_at(vec2 uv);
uniform vec2 uDir;			// == uBlur: (1.0/w, 0) row [1st pass], (0, 1.0/h) column [2nd pass]

vec4 blur_1d(vec2 texCoord) {
	float w[RADIUS + 1];
	float sum = 0.0;
	for (int i = 0; i <= RADIUS; ++i) {
		w[i] = exp(-float(i * i) / (2.0 * SIGMA * SIGMA));
		sum += (i == 0) ? w[i] : 2.0 * w[i];
	}
	for (int i = 0; i <= RADIUS; ++i) {
		w[i] /= sum;
	}
	vec4 m = sample_at(texCoord) * w[0];	// center of Gaussian distribution taken only once
	for (int i = 1; i <= RADIUS; ++i) {
		m += sample_at(texCoord + float(i) * uDir) * w[i];
		m += sample_at(texCoord - float(i) * uDir) * w[i];
	}
	return m;
}
```

## Ottimizzazioni
- Assunzioni che il lampione non illuminerà mai gli alberi.
```cpp
bool skip_trees; bool skip_ground; bool skip_cameramen;
```
- Un layer `uSpots[i].shadow_idx`, ovvero una depthmap di `sampler2DArray uSpotShadow`, va renderizzata solo il primo frame ed ogni volta che almeno una macchina (unico occlusore previsto) è nel range della spotlight.
```cpp
static bool first_frame = true;
std::vector<glm::vec3> car_pos(r.cars().size());
for (unsigned int i = 0; i < r.cars().size(); ++i)
	car_pos[i] = glm::vec3(world * r.cars()[i].frame * glm::vec4(0, 0, 0, 1));

for (unsigned int i = 0; i < spots.size(); ++i) {
	...
	if (i < n_lamp_spots) {
		for (unsigned int j = 0; j < car_pos.size(); ++j)
			if (glm::distance(car_pos[j], s.proj.pos) < s.range) { dirty = true; break; }
	} else { dirty = true; }
	if (!dirty) continue;
	render_context ctx_spot = {...}
	...
	render_scene(ctx_spot);
}
```
- Non serve renderizzare i lampioni e i fari di giorno, analogo per il sole di notte:
```cpp
const float EPS = 0.15f;
bool spots_active = (t_sun < EPS);
bool sun_active   = (t_sun > EPS);

if (sun_active)   { /* sun depth pass + blur_texture(fbo.id_tex, ...) */ }
if (spots_active) { /* loop generazione + blur shadow spot */ }
glUniform1i(basic_shader["uNumSpots"], spots_active ? (int)spots.size() : 0);
```

## Nota glsl
- `common/shaders.h`: operator[] non risolve struct uniform tipo `uSpots[0].pos`, che invece `glGetUniformLocation` risolve. Tuttavia quest'ultimo restituisce -1 anche se un'uniform esiste ma non è attiva (di solito il compilatore ottimizza tagliando tale uniform e non viene trovata), quindi per debugging eventualmente commento `exit(0)`.
```cpp
int operator[](std::string name) {
	auto it = uni.find(name);
	if (it != uni.end()) return it->second;
	GLint loc = glGetUniformLocation(program, name.c_str());
	if (loc == -1) {
		std::cout << "No location for uniform variable " << name << std::endl;
		exit(0);	// comment if debugging
	}
	uni[name] = loc;	// cache for next frames
	return loc;
}
```

## Note shear normali
È sbagliato se sono presenti trasformazioni non uniformi in uModel (in questo codice per ora no), quindi ho cambiato `basic.vert`. Infatti il seguente codice usava `TBN: tangent -> object` e quindi `TF: object -> tangent`, ma così non si considerava il problema dello shearing delle normali causato da uModel, risolto invece lavorando in world piuttosto che object.
```cpp
void main(void)
{
	...
	...

	// build tangent frame (TBN)
	vec3 tangent = normalize(aTangent);
	vec3 bitangent = normalize(cross(aNormal, tangent));
	mat3 TF;
	TF[0]	= tangent;
	TF[1]	= bitangent;
	TF[2]	= normalize(aNormal);

	vTBN	= mat3(uModel) * TF;	// frag nor WS
	vPosWS	= (uModel * vec4(aPosition, 1.0)).xyz;	// frag pos WS

	TF		= transpose(TF);

	// light direction in tangent space (diffusive)
	vLdirTS = TF * (inverse(uModel) * vLWS).xyz;

	vec3 viewVS = (vec4(0.0,0.0,0.0,1.0) - uView*uModel*vec4(aPosition, 1.0)).xyz; 
	// view direction in tangent space (specular)
	vVdirTS = TF * (inverse(uModel)*inverse(uView)*vec4(viewVS,0.0)).xyz;

	gl_Position = uProj * uView * uModel * vec4(aPosition, 1.0); 
}
```
