#define NANOSVG_IMPLEMENTATION	// Expands implementation
#include "3dparty/nanosvg/src/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "3dparty/nanosvg/src/nanosvgrast.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image.h>
#include <stb_image_write.h>

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <string>
#include <algorithm>
#include <iostream>
#include <random>
#include <filesystem>

#include "../common/debugging.h"
#include "../common/renderable.h"
#include "../common/shaders.h"
#include "../common/simple_shapes.h"
#include "../common/carousel/carousel.h"
#include "../common/carousel/carousel_to_renderable.h"
#include "../common/carousel/carousel_loader.h"
#include "../common/matrix_stack.h"
#include "../common/intersection.h"
#include "../common/texture.h"
#include "../common/frame_buffer_object.h"
#include "../common/trackball.h"
#include "../common/view_manipulator.h"

#undef STB_IMAGE_IMPLEMENTATION
#undef STB_IMAGE_WRITE_IMPLEMENTATION
#define TINYGLTF_IMPLEMENTATION
#include "../common/gltf_loader.h"

const int MAX_SPOTS = 32;	// must match #define of fragment

struct projector {
	glm::mat4 view_matrix, proj_matrix;
	glm::vec3 pos, dir;
	int sm_size_x, sm_size_y;	// shadow map texels

	glm::mat4 uP_uV() {
		return proj_matrix * view_matrix;
	}

	void update_from_frame(const glm::mat4& frame, float fov, float near_p, float far_p, float aspect) {
		glm::vec3 eye = glm::vec3(frame * glm::vec4(0, 0, 0, 1));
		glm::vec3 forward =	glm::normalize(glm::vec3(frame * glm::vec4(0, 0, -1, 0)));
		glm::vec3 up = glm::normalize(glm::vec3(frame * glm::vec4(0, 1, 0, 0)));	// alt_up not needed

		view_matrix = glm::lookAt(eye, eye + forward, up);
		proj_matrix = glm::perspective(fov, aspect, near_p, far_p);
	}

	void update_perspective(const glm::vec3& _pos, const glm::vec3& _dir, float fov, float near_p, float far_p) {
		update_view(_pos, _dir);
		proj_matrix = glm::perspective(fov, 1.f, near_p, far_p);
	}

	void update_orthographic(const glm::vec3& _pos, const glm::vec3& _dir, float ortho_size, float near_p, float far_p) {
		update_view(_pos, _dir); 
		proj_matrix = glm::ortho(-ortho_size, ortho_size, -ortho_size, ortho_size, near_p, far_p);
	}

	projector() {}
	projector(glm::mat4 uV, glm::mat4 uP):
		view_matrix(uV), proj_matrix(uP) {}
	projector(int x, int y):
		sm_size_x(x), sm_size_y(y) {}

private:
	glm::vec3 alt_up(glm::vec3 _dir) {
		return (std::abs(dir.z) > std::abs(dir.x)) ? glm::vec3(1.f, 0.f, 0.f) : glm::vec3(0.f, 0.f, 1.f);
	}

	void update_view(const glm::vec3& _pos, const glm::vec3& _dir) {
		pos = _pos;
		dir = glm::normalize(_dir - pos);	// == target - position
		
		// avoid gimbal lock
		glm::vec3 up = (std::abs(dir.y) > 0.99f) ? this->alt_up(_dir) : glm::vec3(0.f, 1.f, 0.f);
		
		view_matrix = glm::lookAt(pos, _dir, up);
	}
};

struct spot_desc {
	glm::vec4 head_local;
	glm::vec4 target_local;
	float inner, outer;
	float near_plane, far_plane;
	glm::vec3 color;
};

struct spot_light {
	projector proj;			// pos, dir, view_matrix, proj_matrix
	glm::vec3 color;
	float cos_in, cos_out, range;
	int shadow_idx = -1;	// layer in array, -1 = no shadow
};
std::vector<spot_light> spots;
shadow_map_array sm_spots;
shadow_map_array sm_spots_blur;
const int SPOTS_SM_SIZE = 512;
const int SUN_SM_SIZE = 4096;

trackball tb[2];			// only 1 is actually used
int curr_tb;

int active_camera = -1;		// -1 = trackball/default
int cameraman_idx = 0;

view_manipulator view_man;
glm::vec3 freefly_pos;
float freefly_speed = 0.4f;	// scene units per second

int width, height;

glm::mat4 proj;
glm::mat4 view;
projector Vproj_world(
	glm::lookAt(glm::vec3(0, 1.f, 1.5f), glm::vec3(0.f), glm::vec3(0.f, 1.f, 0.f)),
	glm::perspective(glm::radians(45.f), 1.f, 0.1f, 10.f)
);
projector Vproj_camera(
	NULL,
	glm::perspective(glm::radians(60.f), 1.f, 0.01f, 5.f)
);
projector Lproj_sun(SUN_SM_SIZE, SUN_SM_SIZE);

frame_buffer_object fbo, fbo_blur, fbo_spot_blur;
matrix_stack stack;

struct render_context {
	bool depth_pass;
	shader& sh;
	glm::mat4 light_matrix;
	bool skip_trees;
	bool skip_ground;
	bool skip_cameramen;

	race& r;
	renderable& r_sun;
	renderable& r_terrain;
	renderable& r_track;
	std::vector<renderable>& obj_car;
	std::vector<renderable>& obj_tree;
	std::vector<renderable>& obj_lamp;
	std::vector<renderable>& obj_camera;

	const glm::mat4 world;
	const glm::vec3 sun_pos;
	const glm::vec3 sun_color;
};

void update_freefly_camera(GLFWwindow* window, float dt) {
	if (glfwGetKey(window, GLFW_KEY_E) == GLFW_PRESS) freefly_speed *= (1.f + 1.5f * dt);
	if (glfwGetKey(window, GLFW_KEY_Q) == GLFW_PRESS) freefly_speed *= (1.f - 1.5f * dt);
	freefly_speed = glm::clamp(freefly_speed, 0.05f, 3.f);
	
	// R is like lookAt, so the inverse of view_frame. Therefore read by row, not column:
	// R[column][row] in glm, so first row is [i][0] for i = 0,...,2
	glm::mat3 R = glm::mat3(view_man.apply_to_view(glm::mat4(1.f)));
	glm::vec3 right = glm::vec3(R[0][0], R[1][0], R[2][0]);
	// glm::vec3 right =  glm::vec3(glm::inverse(R) * glm::vec3(1, 0, 0));
	glm::vec3 forward = -glm::vec3(R[0][2], R[1][2], R[2][2]);
	glm::vec3 world_up = glm::vec3(0.f, 1.f, 0.f);

	float v = freefly_speed * dt;
	if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) freefly_pos += forward * v;
	if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) freefly_pos -= forward * v;
	if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) freefly_pos += right * v;
	if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) freefly_pos -= right * v;
	if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS) freefly_pos += world_up * v;
	if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL)  == GLFW_PRESS ||
		glfwGetKey(window, GLFW_KEY_RIGHT_CONTROL) == GLFW_PRESS) freefly_pos -= world_up * v;
}

static void cursor_position_callback(GLFWwindow * window, double xpos, double ypos) {
	if (active_camera == 2)
		view_man.mouse_move(xpos, ypos);
	else if (active_camera == -1)
		tb[curr_tb].mouse_move(proj, view, xpos, ypos);
}

void mouse_button_callback(GLFWwindow * window, int button, int action, int mods) {
	if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_PRESS) {
		double xpos, ypos;
		glfwGetCursorPos(window, &xpos, &ypos);
		if (active_camera == 2)
			view_man.mouse_press(xpos, ypos);
		else if (active_camera == -1)
			tb[curr_tb].mouse_press(proj, view, xpos, ypos);
	}
	else if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE) {
		if (active_camera == 2)
			view_man.mouse_release();
		else if (active_camera == -1)
			tb[curr_tb].mouse_release();
	}
}

void scroll_callback(GLFWwindow * window, double xoffset, double yoffset) {
	if (active_camera == -1 && curr_tb == 0)
		tb[0].mouse_scroll(xoffset, yoffset);
}

// KEY_1: scene view; KEY_2: cameraman view;
void key_callback(GLFWwindow * window, int key, int scancode, int action, int mods) {
	if (action != GLFW_PRESS)
		return;

	if (key == GLFW_KEY_1) {
		active_camera = -1;
		tb[0].reset();
		tb[0].set_center_radius(glm::vec3(0,0,0), 1.f);
		view = Vproj_world.view_matrix;
		proj = Vproj_world.proj_matrix;
	}

	if (key == GLFW_KEY_2) {
		if (active_camera != 1) {
			tb[0].reset();
			tb[0].set_center_radius(glm::vec3(0, 0, 0), 1.f);
		}
		active_camera = 1;
		cameraman_idx++;
	}

	if (key == GLFW_KEY_3) {
		if (active_camera != 2) {
			view_man.reset();
			freefly_pos = glm::vec3(0.f, 0.5f, 1.5f);
			tb[0].reset();
			tb[0].set_center_radius(glm::vec3(0, 0, 0), 1.f);
		}
		active_camera = 2;
	}
}

void window_size_callback(GLFWwindow* window, int _width, int _height) {
	width = _width;
	height = _height;
	glViewport(0, 0, width, height);
	proj = glm::perspective(glm::radians(40.f), width / float(height), 2.f, 100.f);
}

void draw_full_screen_quad(renderable& quad) {
	quad.bind();
	glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, 0);
}

void blur_spot_layer(int L, shader& sh, renderable& quad) {
	GLint at;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &at);

	glUseProgram(sh.program);
	glUniform1i(sh["uMoments"], 3);

	// PASS 1 (vertical): sm_spots[L] -> temp[0]
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D_ARRAY, sm_spots.id_tex);
	sm_spots_blur.bind_layer(0);
	glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
	glUniform1i(sh["uLayer"], L);
	glUniform2f(sh["uDir"], 0.f, 1.f / sm_spots_blur.h);
	draw_full_screen_quad(quad);

	// PASS 2 (horizontal): temp[0] -> sm_spots[L]
	glBindTexture(GL_TEXTURE_2D_ARRAY, sm_spots_blur.id_tex);
	sm_spots.bind_layer(L);
	glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
	glUniform1i(sh["uLayer"], 0);
	glUniform2f(sh["uDir"], 1.f / sm_spots_blur.w, 0.f);
	draw_full_screen_quad(quad);

	glUseProgram(0);
	glActiveTexture(at);
}

void blur_texture(GLint tex_id, shader& sh, renderable& quad) {
	GLint at;
	glGetIntegerv(GL_ACTIVE_TEXTURE, &at);

	glUseProgram(sh.program);
	glUniform1i(sh["uMoments"], 3);

	// PASS 1 (vertical): tex_id -> fbo_blur.id_tex
	glActiveTexture(GL_TEXTURE3);
	glBindTexture(GL_TEXTURE_2D, tex_id);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo_blur.id_fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, fbo_blur.id_tex, 0);
	glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
	glUniform2f(sh["uDir"], 0.f, 1.f / fbo_blur.h);
	draw_full_screen_quad(quad);

	// PASS 2 (horizontal): fbo_blur.id_tex -> tex_id
	glBindTexture(GL_TEXTURE_2D, fbo_blur.id_tex);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_id, 0);
	glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
	glUniform2f(sh["uDir"], 1.f / fbo_blur.w, 0.f);
	draw_full_screen_quad(quad);

	glUseProgram(0);
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glActiveTexture(at);
}

/* requires frame F without extra_rotation to avoid asset dependencies, so that -Z
	is forward as expected by track_rotation_frame(), which is called by build_frame() */
spot_light make_spot(const spot_desc& sD, const glm::mat4& F, int shadow_idx) {
	spot_light s;
	glm::vec3 pos = glm::vec3(F * sD.head_local);
	glm::vec3 target = glm::vec3(F * sD.target_local);

	s.proj.update_perspective(pos, target, 2.f * sD.outer, sD.near_plane, sD.far_plane);

	s.color = sD.color;
	s.cos_in = cosf(sD.inner);
	s.cos_out = cosf(sD.outer);
	s.range = sD.far_plane;
	s.shadow_idx = shadow_idx;
	return s;
}

void render_scene(render_context ctx) {
	glUseProgram(ctx.sh.program);

	if (!ctx.depth_pass) {
		glUniformMatrix4fv(ctx.sh["uProj"], 1, GL_FALSE, &proj[0][0]);
		glUniformMatrix4fv(ctx.sh["uView"], 1, GL_FALSE, &view[0][0]);

		// bind uShadowMap
		glActiveTexture(GL_TEXTURE2);
		glBindTexture(GL_TEXTURE_2D, fbo.id_tex);
	}
	glUniformMatrix4fv(ctx.sh["uLightMatrix"], 1, GL_FALSE, &ctx.light_matrix[0][0]);

	stack.load_identity();
	stack.push();
	stack.mult(tb[0].matrix());
	stack.push();

	if (!ctx.depth_pass) {
		// SUN
		stack.push();
		stack.mult(glm::translate(glm::mat4(1.f), ctx.sun_pos));
		stack.mult(glm::scale(glm::vec3(0.05f)));

		ctx.r_sun.bind();
		glUniform1i(ctx.sh["uEmissive"], 1);
		glUniform3fv(ctx.sh["uColor"], 1, &ctx.sun_color[0]);
		glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);

		glDrawElements(ctx.r_sun().mode, ctx.r_sun().count, ctx.r_sun().itype, 0);
		glUniform1i(ctx.sh["uEmissive"], 0);
		stack.pop();
	}

	// uModel matrix := uWorld * uFrame * uAsset
	stack.mult(ctx.world);

	// TERRAIN
	if (!ctx.skip_ground) {
		stack.push();
		// avoid z-fighting
		stack.mult(glm::translate(glm::mat4(1.f), glm::vec3(0, 1, 0) * -0.07f));

		ctx.r_terrain.bind();
		if (!ctx.depth_pass) {
			glUniform1i(ctx.sh["uTexScale"], 8);

			glActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D, ctx.r_terrain.mater.base_color_texture);
			glActiveTexture(GL_TEXTURE1);
			glBindTexture(GL_TEXTURE_2D, ctx.r_terrain.mater.normal_texture);
		}
		glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);

		glDrawElements(ctx.r_terrain().mode, ctx.r_terrain().count, ctx.r_terrain().itype, 0);
		if (!ctx.depth_pass) glUniform1i(ctx.sh["uTexScale"], 1);
		stack.pop();
	}

	// TRACK
	ctx.r_track.bind();
	if (!ctx.depth_pass) {
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, ctx.r_track.mater.base_color_texture);
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, ctx.r_track.mater.normal_texture);
	}
	glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);

	glDrawElements(ctx.r_track().mode, ctx.r_track().count, ctx.r_track().itype, 0);

	// CARS
	for (unsigned int i = 0; i < ctx.r.cars().size(); ++i) {
		stack.push();
		stack.mult(ctx.r.cars()[i].renderFrame);

		for (unsigned int mesh_idx = 0; mesh_idx < ctx.obj_car.size(); ++mesh_idx) {
			ctx.obj_car[mesh_idx].bind();
			stack.push();
			stack.mult(ctx.obj_car[mesh_idx].transform);

			if (!ctx.depth_pass) {
				glActiveTexture(GL_TEXTURE0);
				glBindTexture(GL_TEXTURE_2D, ctx.obj_car[mesh_idx].mater.base_color_texture);
				glActiveTexture(GL_TEXTURE1);
				glBindTexture(GL_TEXTURE_2D, ctx.obj_car[mesh_idx].mater.normal_texture);
			}

			glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);
			glDrawElements(ctx.obj_car[mesh_idx]().mode, ctx.obj_car[mesh_idx]().count, ctx.obj_car[mesh_idx]().itype, 0);
			stack.pop();
		}
		stack.pop();
	}

	// CAMERAMEN
	if (!ctx.skip_cameramen) {
		for (unsigned int i = 0; i < ctx.r.cameramen().size(); ++i) {
			stack.push();
			stack.mult(ctx.r.cameramen()[i].renderFrame);

			for (unsigned int mesh_idx = 0; mesh_idx < ctx.obj_camera.size(); ++mesh_idx) {
				ctx.obj_camera[mesh_idx].bind();
				stack.push();
				stack.mult(ctx.obj_camera[mesh_idx].transform);

				if (!ctx.depth_pass) {
					glActiveTexture(GL_TEXTURE0);
					glBindTexture(GL_TEXTURE_2D, ctx.obj_camera[mesh_idx].mater.base_color_texture);
					glActiveTexture(GL_TEXTURE1);
					glBindTexture(GL_TEXTURE_2D, ctx.obj_camera[mesh_idx].mater.normal_texture);
				}

				glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);
				glDrawElements(ctx.obj_camera[mesh_idx]().mode, ctx.obj_camera[mesh_idx]().count, ctx.obj_camera[mesh_idx]().itype, 0);
				stack.pop();
			}
			stack.pop();
		}
	}

	// LAMPS
	for (unsigned int i = 0; i < ctx.r.lamps().size(); ++i) {
		stack.push();
		stack.mult(ctx.r.lamps()[i].renderFrame);

		for (unsigned int mesh_idx = 0; mesh_idx < ctx.obj_lamp.size(); ++mesh_idx) {
			ctx.obj_lamp[mesh_idx].bind();
			stack.push();
			stack.mult(ctx.obj_lamp[mesh_idx].transform);

			if (!ctx.depth_pass) {
				glActiveTexture(GL_TEXTURE0);
				glBindTexture(GL_TEXTURE_2D, ctx.obj_lamp[mesh_idx].mater.base_color_texture);
				glActiveTexture(GL_TEXTURE1);
				glBindTexture(GL_TEXTURE_2D, ctx.obj_lamp[mesh_idx].mater.normal_texture);
			}

			glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);
			glDrawElements(ctx.obj_lamp[mesh_idx]().mode, ctx.obj_lamp[mesh_idx]().count, ctx.obj_lamp[mesh_idx]().itype, 0);
			stack.pop();
		}
		stack.pop();
	}

	// TREES
	if (!ctx.skip_trees) {
		for (unsigned int i = 0; i < ctx.r.trees().size(); ++i) {
			stack.push();
			stack.mult(ctx.r.trees()[i].renderFrame);

			for (unsigned int mesh_idx = 0; mesh_idx < ctx.obj_tree.size(); ++mesh_idx) {
				ctx.obj_tree[mesh_idx].bind();
				stack.push();
				stack.mult(ctx.obj_tree[mesh_idx].transform);

				std::string tex_name = ctx.obj_tree[mesh_idx].mater.name;
				bool is_leaf = (tex_name.find("trunk") == std::string::npos);
				glUniform1i(ctx.sh["uUseAlpha"], is_leaf ? 1 : 0);

				if (is_leaf) {
					glActiveTexture(GL_TEXTURE0);
					glBindTexture(GL_TEXTURE_2D, ctx.obj_tree[mesh_idx].mater.base_color_texture);

					glDisable(GL_CULL_FACE);
				} else {
					glEnable(GL_CULL_FACE);
				}

				if (!ctx.depth_pass) {
					if (is_leaf) {
						glEnable(GL_BLEND);
					} else {
						glDisable(GL_BLEND);
					}
					glActiveTexture(GL_TEXTURE1);
					glBindTexture(GL_TEXTURE_2D, ctx.obj_tree[mesh_idx].mater.normal_texture);
				}

				glUniformMatrix4fv(ctx.sh["uModel"], 1, GL_FALSE, &stack.m()[0][0]);
				glDrawElements(ctx.obj_tree[mesh_idx]().mode, ctx.obj_tree[mesh_idx]().count, ctx.obj_tree[mesh_idx]().itype, 0);
				stack.pop();
			}
			stack.pop();
		}
	}
	glUniform1i(ctx.sh["uUseAlpha"], 0);
	glDisable(GL_CULL_FACE);
	glDisable(GL_BLEND);

	stack.pop();
	stack.pop();
}

void load_model(std::string name_obj, std::vector<renderable>& obj, int debug=1) {
	static int k = 0;
	gltf_loader l;
	box3 bbox;
	l.load_to_renderable(name_obj, obj, bbox);

	if (debug) {
		std::string name = std::filesystem::path(name_obj).filename().string();
		for (unsigned int mesh_idx = 0; mesh_idx < obj.size(); ++mesh_idx)
			obj[mesh_idx].mater.info(name + obj[mesh_idx].mater.name);
	}
}

std::random_device rd;
std::mt19937 gen(rd());
std::uniform_real_distribution<float> distrib(0.0f, 360.0f);
static int fps;

int main(int argc, char** argv)
{
	race r;
	carousel_loader::load("small_test.svg", "terrain_256.png", r);

	width = 800;
	height = 800;

	for (int i = 0; i < 10; ++i)
		r.add_car();

	GLFWwindow* window;
	if (!glfwInit())
		return -1;

	glfwWindowHint(GLFW_SAMPLES, 4);
	window = glfwCreateWindow(width, height, "CarOusel", NULL, NULL);
	if (!window) {
		glfwTerminate();
		return -1;
	}
	/* declare the callback functions on mouse events */
	if (glfwRawMouseMotionSupported())
		glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);

	glfwSetCursorPosCallback(window, cursor_position_callback);
	glfwSetMouseButtonCallback(window, mouse_button_callback);
	glfwSetScrollCallback(window, scroll_callback);
	glfwSetKeyCallback(window, key_callback);
	glfwSetWindowSizeCallback(window, window_size_callback);

	glfwMakeContextCurrent(window);

	if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress)) {
		std::fprintf(stderr, "Failed to initialize GLAD/n");
		glfwDestroyWindow(window);
		glfwTerminate();
		return EXIT_FAILURE;
	}

	glEnable(GL_MULTISAMPLE);
	printout_opengl_glsl_info();
	check_gl_errors(__LINE__, __FILE__, true);

	renderable r_cube = shape_maker::cube();

	renderable r_quad = shape_maker::quad();

	renderable r_sun = shape_maker::sphere(3);
	float distance_light = 1.2f;

	renderable r_track;
	r_track.create();
	game_to_renderable::to_track(r, r_track);

	renderable r_terrain;
	r_terrain.create();
	game_to_renderable::to_heightfield(r, r_terrain);

	std::cout << "\n --- TEXTURE DEBUGGING --- " << std::endl;

	// https://sketchfab.com/3d-models/realistic-tree-d989c0f801d847b9a74992ec4ddcfdfc
	// https://sketchfab.com/3d-models/low-poly-tree-615cb8f099cb4da1a3d4289bc05aeeb3
	std::string name_tree = "./models/low_poly_tree.glb";
	std::vector<renderable> obj_tree;
	load_model(name_tree, obj_tree);
	for (unsigned int i = 0; i < r.trees().size(); ++i) {
		glm::mat4 frame = build_frame(
			r.trees()[i].pos, r,
			true, false, true,
			0.02f,	// TBD
			glm::rotate(glm::mat4(1.f), glm::radians(distrib(gen)), glm::vec3(0.0f, 1.0f, 0.0f))
		);
		r.setRenderFrame_tree(i, frame);
	}

	// https://sketchfab.com/3d-models/antique-movie-camera-e3bfab76da80435fa5af1d8e0b1f2b17
	std::string name_camera = "./models/antique_camera.glb";
	std::vector<renderable> obj_camera;
	load_model(name_camera, obj_camera);
	glm::mat4 mat_camera =
		glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f))
		* glm::scale(glm::mat4(1.0f), glm::vec3(1.2f));	// TBD

	// https://sketchfab.com/3d-models/old-car-vaz-2107-91270dab9d1a47c7ba7ffaaf8c8b0beb
	std::string name_car = "./models/old_car.glb";
	std::vector<renderable> obj_car;
	load_model(name_car, obj_car);
	float car_asset_scale = 0.01f;	// TBD
	glm::mat4 mat_car =
		glm::rotate(glm::mat4(1.0f), glm::radians(180.0f), glm::vec3(0.0f, 1.0f, 0.0f))
		* glm::scale(glm::mat4(1.0f), glm::vec3(car_asset_scale));

	spot_desc car_desc = {	// TBD
		{0.f, 3.f, -1.5f, 1.f}, {0.f, 0.f, -4.f, 1.f},
		glm::radians(22.f), glm::radians(35.f),
		0.02f, 0.4f,
		{1.0f, 0.95f, 0.85f}
	};

	// https://sketchfab.com/3d-models/rusty-streetlight-d75f8d8a26054e3584f55eb07644801a
	std::string name_lamp = "./models/rusty_streetlight.glb";
	std::vector<renderable> obj_lamp;
	load_model(name_lamp, obj_lamp);
	float lamp_asset_scale = 0.7f;	// TBD
	for (unsigned int i = 0; i < r.lamps().size(); ++i) {
		glm::mat4 frame = build_frame(
			r.lamps()[i].pos, r,
			true, true, true,
			lamp_asset_scale,
			glm::rotate(glm::mat4(1.f), glm::radians(90.f), glm::vec3(0.0f, 1.0f, 0.0f))
		);
		r.setRenderFrame_lamp(i, frame);
	}
	spot_desc lamp_desc = {	// TBD
		{0.f, 6.f, -2.5f, 1.f}, {0.f, 0.f, -3.f, 1.f},
		glm::radians(24.f), glm::radians(36.f),
		0.01f, 0.1f,
		{1.0f, 0.85f, 0.6f}
	};

	// bbox world transformation
	float s = 1.f/r.bbox().diagonal();
	glm::vec3 c = r.bbox().center();
	glm::mat4 world =
		glm::scale(glm::mat4(1.f), glm::vec3(s))
		* glm::translate(glm::mat4(1.f), -c);

	// LAMPS SPOTLIGHT (static, outside loop)
	for (unsigned int i = 0; i < r.lamps().size(); ++i) {
		spots.push_back(make_spot(
			lamp_desc, world * build_frame(r.lamps()[i].pos, r, true, true, true, lamp_asset_scale), (int)i
		));
	}
	const size_t n_lamp_spots = spots.size();
	sm_spots.create(SPOTS_SM_SIZE, SPOTS_SM_SIZE, MAX_SPOTS);
	sm_spots_blur.create(SPOTS_SM_SIZE, SPOTS_SM_SIZE, 1);
	// only 1 so could use fbo, but this way blur_spot_layer use the same shader

	// https://3dtextures.me/2018/01/05/grass-001-2/
	texture terrain_diff, terrain_norm;
	terrain_diff.load("./textures/grass_diff_1024.jpg", 0);
	terrain_norm.load("./textures/grass_nor_1024.jpg", 1);
	r_terrain.mater.base_color_texture = terrain_diff.id;
	r_terrain.mater.normal_texture = terrain_norm.id;

	// https://3dtextures.me/2021/04/14/road-001/
	texture track_diff, track_norm;
	track_diff.load("./textures/road_diff_1024.jpg", 0);
	track_norm.load("./textures/road_nor_1024.jpg", 1);
	r_track.mater.base_color_texture = track_diff.id;
	r_track.mater.normal_texture = track_norm.id;

	texture skybox_tex;
	skybox_tex.load_cubemap(
		"./textures/skybox/posx.png",  "./textures/skybox/negx.png",
		"./textures/skybox/posy.png",  "./textures/skybox/negy.png",
		"./textures/skybox/posz.png",  "./textures/skybox/negz.png",
		0
	);
	glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);

	shader basic_shader;
	shader depth_shader;
	shader blur_shader;
	shader blur_array_shader;
	shader skybox_shader;

	std::string shaders_path = "./shaders/";
	basic_shader.create_program(
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "common.glsl").c_str(),
			(shaders_path + "basic.vert").c_str()
		),
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "common.glsl").c_str(),
			(shaders_path + "basic.frag").c_str()
		)
	);
	depth_shader.create_program(
		(shaders_path + "depthmap.vert").c_str(),
		(shaders_path + "depthmap.frag").c_str()
	);
	blur_shader.create_program(
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "fsq.vert").c_str()
		),
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "blur_common.glsl").c_str(),
			(shaders_path + "blur.frag").c_str()
		)
	);
	blur_array_shader.create_program(
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "fsq.vert").c_str()
		),
		join(
			(shaders_path + "directives.glsl").c_str(),
			(shaders_path + "blur_common.glsl").c_str(),
			(shaders_path + "blur_array.frag").c_str()
		)
	);
	skybox_shader.create_program(
		(shaders_path + "skybox.vert").c_str(),
		(shaders_path + "skybox.frag").c_str()
	);

	fbo.create(Lproj_sun.sm_size_x, Lproj_sun.sm_size_y, true);
	fbo_blur.create(Lproj_sun.sm_size_x, Lproj_sun.sm_size_y, true);

	// BASIC SHADER
	glUseProgram(basic_shader.program);
	glUniform1i(basic_shader["uDiffuseMap"], 0);
	glUniform1i(basic_shader["uNormalMap"], 1);
	glUniform1i(basic_shader["uShadowMap"], 2);
	glUniform1i(basic_shader["uTexScale"], 1);
	glUniform1i(basic_shader["uSpotShadow"], 4);
	check_gl_errors(__LINE__, __FILE__, true);

	// VIEWPORT
	glViewport(0, 0, width, height);

	tb[0].reset();
	tb[0].set_center_radius(glm::vec3(0, 0, 0), 1.f);
	curr_tb = 0;

	r.start(12, 0, 0, 2);
	r.update();

	glEnable(GL_DEPTH_TEST);

	double timer_fps = glfwGetTime();
	double prev_time = timer_fps;
	int n_frames = 0;

	while (!glfwWindowShouldClose(window))
	{
		double curr_time = glfwGetTime();
		float dt = float(curr_time - prev_time);
		prev_time = curr_time;
		n_frames++;
		if (curr_time - timer_fps >= 1.0) {
			fps = n_frames;
			n_frames = 0;
			timer_fps += 1.0;
			std::cout << "FPS: " << fps << std::endl;
		}

		// RENDER
		glClearColor(0.3f, 0.3f, 0.3f, 1.f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

		check_gl_errors(__LINE__, __FILE__);

		r.update();

		for (unsigned int i = 0; i < r.cars().size(); ++i) {
			glm::mat4 frame = r.cars()[i].frame;
			r.setRenderFrame_car(i, frame * mat_car);
		}

		for (unsigned int i = 0; i < r.cameramen().size(); ++i) {
			glm::mat4 frame = r.cameramen()[i].frame;
			r.setRenderFrame_cameraman(i, frame * mat_camera);
		}

		if (!r.cameramen().empty())
			cameraman_idx %= r.cameramen().size();

		float aspect = float(width) / float(height);
		if (active_camera == -1) {				// GLFW_KEY_1
			view = Vproj_world.view_matrix;
			proj = glm::perspective(glm::radians(45.f), aspect, 0.1f, 10.f);
		} else if (active_camera == 2) {		// GLFW_KEY_2
			update_freefly_camera(window, dt);
			glm::mat4 R = view_man.apply_to_view(glm::mat4(1.f));

			view = R * glm::translate(glm::mat4(1.f), -freefly_pos);
			proj = glm::perspective(glm::radians(60.f), aspect, 0.01f, 50.f);
		} else {								// GLFW_KEY_3
			glm::mat4 camFrame = world * r.cameramen()[cameraman_idx].frame;
			Vproj_camera.update_from_frame(camFrame, glm::radians(60.f), 0.01f, 5.f, aspect);
			view = Vproj_camera.view_matrix;
			proj = Vproj_camera.proj_matrix;
		}

		// OPTIMIZATION 1
		static bool first_frame = true;
		std::vector<glm::vec3> car_pos(r.cars().size());
		for (unsigned int i = 0; i < r.cars().size(); ++i)
			car_pos[i] = glm::vec3(world * r.cars()[i].frame * glm::vec4(0, 0, 0, 1));

		// CARS SPOTLIGHT (dynamic)
		spots.resize(n_lamp_spots);
		for (unsigned int i = 0; i < r.cars().size(); ++i)
			spots.push_back(make_spot(car_desc,
				world * r.cars()[i].frame, (int)(n_lamp_spots + i)));
		assert(spots.size() <= (size_t)MAX_SPOTS);

		// SUN COMPUTATION: sunlight_direction goes from the centre of the scene the sun
		glm::vec3 sun_dir = glm::normalize(r.sunlight_direction());
		glm::vec3 sun_pos = distance_light * sun_dir;
		
		Lproj_sun.update_orthographic(sun_pos, glm::vec3(0.0f), 0.7f, 0.5f, 2.0f);

		float t_sun = glm::clamp(sun_dir.y, 0.0f, 1.0f);
		t_sun = glm::smoothstep(0.0f, 1.0f, t_sun);
		glm::vec3 sunsetColor(1.0f, 0.6f, 0.0f);
		glm::vec3 noonColor(1.0f, 1.0f, 0.0f);
		glm::vec3 sun_color = glm::mix(sunsetColor, noonColor, t_sun);

		glm::mat4 itb = glm::inverse(tb[0].matrix());	// to invert trackball, because light/shadow pivot around the scene
		float s_tb = glm::length(glm::vec3(tb[0].matrix()[0]));	// any XYZ vector norm to preserve distances (s.range)

		render_context ctx_depth_sun = {
			true, depth_shader, Lproj_sun.uP_uV() * itb,
			false, false, false,
			r, r_sun, r_terrain, r_track,
			obj_car, obj_tree, obj_lamp, obj_camera,
			world, sun_pos, sun_color
		};
		render_context ctx_color = {
			false, basic_shader, Lproj_sun.uP_uV() * itb,
			false, false, false,
			r, r_sun, r_terrain, r_track,
			obj_car, obj_tree, obj_lamp, obj_camera,
			world, sun_pos, sun_color
		};

		// RENDERING DEPTH
		glClearColor(1.f, 1.f, 1.f, 1.f);

		// OPTIMIZATION 2
		const float EPS = 0.15f;
		bool spots_active = (t_sun < EPS);
		bool sun_active   = (t_sun > EPS);

		if (sun_active) {
			// SUN
			glBindFramebuffer(GL_FRAMEBUFFER, fbo.id_fbo);
			glViewport(0, 0, Lproj_sun.sm_size_x, Lproj_sun.sm_size_y);
			glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
			render_scene(ctx_depth_sun);

			// BLUR SUN SHADOW
			glDisable(GL_DEPTH_TEST);
			glViewport(0, 0, Lproj_sun.sm_size_x, Lproj_sun.sm_size_y);
			blur_texture(fbo.id_tex, blur_shader, r_quad);
			glEnable(GL_DEPTH_TEST);
		}
		
		if (spots_active) {
			// SPOTS: LAMPS - CARS
			for (unsigned int i = 0; i < spots.size(); ++i) {
				spot_light& s = spots[i];
				if (s.shadow_idx < 0) continue;

				// OPTIMIZATION 1
				bool dirty = first_frame;
				if (i < n_lamp_spots) {
					for (unsigned int j = 0; j < car_pos.size(); ++j)
						if (glm::distance(car_pos[j], s.proj.pos) < s.range) { dirty = true; break; }
				} else { dirty = true; }
				if (!dirty) continue;

				render_context ctx_depth_spot = {
					true, depth_shader, s.proj.uP_uV() * itb,
					true, i < n_lamp_spots ? true : false, true,
					r, r_sun, r_terrain, r_track,
					obj_car, obj_tree, obj_lamp, obj_camera,
					world, sun_pos, sun_color
				};
				sm_spots.bind_layer(s.shadow_idx);
				glViewport(0, 0, SPOTS_SM_SIZE, SPOTS_SM_SIZE);
				glClear(GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
				render_scene(ctx_depth_spot);

				// BLUR SPOT SHADOW
				glDisable(GL_DEPTH_TEST);
				blur_spot_layer(s.shadow_idx, blur_array_shader, r_quad);
				glEnable(GL_DEPTH_TEST);
			}
			first_frame = false;
		}

		// RENDERING SCENE
		glClearColor(0.3f, 0.3f, 0.3f, 1.f);

		glUseProgram(basic_shader.program);
		glUniform1i(basic_shader["uNumSpots"], spots_active ? (int)spots.size() : 0);
		glUniform1f(basic_shader["uSunStrength"], t_sun);

		glActiveTexture(GL_TEXTURE4);
		glBindTexture(GL_TEXTURE_2D_ARRAY, sm_spots.id_tex);

		for (unsigned int i = 0; i < spots.size(); ++i) {
			spot_light& s = spots[i];
			std::string b = "uSpots[" + std::to_string(i) + "].";
			glm::vec3 p = glm::vec3(tb[0].matrix() * glm::vec4(s.proj.pos, 1.f));
			glm::vec3 d = glm::normalize(glm::mat3(tb[0].matrix()) * s.proj.dir);
			glm::vec3 col = (1.f - t_sun) * s.color;
			glm::mat4 m = s.proj.uP_uV() * itb;

			glUniform3fv(basic_shader[(b + "pos").c_str()],   1, &p[0]);
			glUniform3fv(basic_shader[(b + "dir").c_str()],   1, &d[0]);
			glUniform3fv(basic_shader[(b + "color").c_str()], 1, &col[0]);
			glUniform1f (basic_shader[(b + "cos_in").c_str()],  s.cos_in);
			glUniform1f (basic_shader[(b + "cos_out").c_str()], s.cos_out);
			glUniform1f (basic_shader[(b + "range").c_str()],   s.range * s_tb);
			glUniform1i (basic_shader[(b + "shadow_idx").c_str()], s.shadow_idx);
			glUniformMatrix4fv(basic_shader[("uSpotMatrix[" + std::to_string(i) + "]").c_str()], 1, GL_FALSE, &m[0][0]);
		}

		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, width, height);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
		render_scene(ctx_color);


		// SKYBOX
		glDepthFunc(GL_LEQUAL);	// now pos.xyww trick is fine (depth <= 1.0 is set)
		glDisable(GL_CULL_FACE);

		glUseProgram(skybox_shader.program);
		glUniform1f(skybox_shader["uSunStrength"], t_sun);
		glm::mat4 sky_view = glm::mat4(glm::mat3(view * tb[0].matrix()));
		glUniformMatrix4fv(skybox_shader["uProj"], 1, GL_FALSE, &proj[0][0]);
		glUniformMatrix4fv(skybox_shader["uView"], 1, GL_FALSE, &sky_view[0][0]);

		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_CUBE_MAP, skybox_tex.id);
		glUniform1i(skybox_shader["uSkybox"], 0);

		r_cube.bind();
		glDrawElements(r_cube().mode, r_cube().count, r_cube().itype, 0);

		glDepthFunc(GL_LESS);	// set depth < 1.0 back

		/* Swap front and back buffers */
		glfwSwapBuffers(window);

		/* Poll for and process events */
		glfwPollEvents();
	}
	glUseProgram(0);
	glfwTerminate();
	return 0;
}

