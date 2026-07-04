#pragma once
#include "../renderable.h"
#include "carousel.h"

struct game_to_renderable {
	
	static void ct(float* dst, glm::vec3 src) {
		dst[0] = src.x;
		dst[1] = src.y;
		dst[2] = src.z;
	}

	// curbs[0] (sx)   U=0.0, V=0.0 |----------------------------| U=0.0, V=1.0
	// 								| pista -- -- -- -- -- -- -- | 
	// curbs[1] (dx)   U=1.0, V=0.0 |----------------------------| U=1.0, V=1.0					
	static void to_track(const race & r, renderable& r_t)  {
		assert(r.t().curbs[0].size() == r.t().curbs[1].size());
		const unsigned int num_points = static_cast<unsigned int>(r.t().curbs[0].size());

		// add an extra ring (first one duplicated) at the end to allow
		// the V coordinate to keep going and not jump back to 0.0
		const unsigned int total_rings = num_points + 1;

		std::vector<float> dist_accumulated(total_rings, 0.0f);
    	float current_distance = 0.0f;
		for (unsigned int i = 1; i < total_rings; ++i) {
			unsigned int prev = i - 1;
        	unsigned int curr = i % num_points;

			glm::vec3 prev_center = (r.t().curbs[0][prev] + r.t().curbs[1][prev]) * 0.5f;
			glm::vec3 curr_center = (r.t().curbs[0][curr] + r.t().curbs[1][curr])     * 0.5f;
			current_distance += glm::distance(curr_center, prev_center);
			dist_accumulated[i] = current_distance;
		}

		// hoping to avoid distortions :/
		float accumulated_width = 0.0f;
		for (unsigned int i = 0; i < num_points; ++i) {
			accumulated_width += glm::distance(r.t().curbs[0][i], r.t().curbs[1][i]);
		}
		float avg_track_width = accumulated_width / static_cast<float>(num_points);

		// how big the cells are (actually the terrain is squared so they're equal...)
		const float cell_x = r.ter().rect_xz[2] / r.ter().size_pix[0];
		const float cell_z = r.ter().rect_xz[3] / r.ter().size_pix[1];
		// std::cout << cell_x << cell_z << std::endl;
		
		// vertices along the width -> cols-1 subdivisions	(+1 just to be sure)
		const unsigned int cols = std::ceil(avg_track_width / std::min(cell_x, cell_z)) + 1;

		std::vector<unsigned int> buffer_id;
		std::vector<float> buffer_pos(total_rings * cols * 3);
		std::vector<float> tex2d(total_rings * cols * 2);
		std::vector<float> nor3d(total_rings * cols * 3);
		std::vector<float> tang3d(total_rings * cols * 3);

		for (unsigned int i = 0; i < total_rings; ++i) {
			unsigned int idx_curr = i % num_points;

			glm::vec3 p_left = r.t().curbs[0][idx_curr];
			glm::vec3 p_right = r.t().curbs[1][idx_curr];

			// same progressive V based on avg_distance of both curbs
			float v_coord = dist_accumulated[i] / avg_track_width;

			unsigned int idx_prev = (idx_curr == 0) ? num_points - 1 : idx_curr - 1;
			unsigned int idx_next = (idx_curr + 1) % num_points;

			// nor - tang
			glm::vec3 tangX_left  = r.t().curbs[0][idx_next] - r.t().curbs[0][idx_prev];
			glm::vec3 tangX_right = r.t().curbs[1][idx_next] - r.t().curbs[1][idx_prev];
			glm::vec3 tangZ = p_right - p_left;

			// right-handed -> X*Z
			glm::vec3 norm_left  = glm::normalize(glm::cross(tangX_left, tangZ));
			glm::vec3 norm_right = glm::normalize(glm::cross(tangX_right, tangZ));
			tangX_left  = glm::normalize(tangX_left);
			tangX_right = glm::normalize(tangX_right);

			for (unsigned int k = 0; k < cols; ++k) {
				float u_coord = k / float(cols - 1);
				unsigned int idx = i * cols + k;	// default (2*i + 0/1)

				glm::vec3 p = glm::mix(p_left, p_right, u_coord);
				p.y = r.ter().y(p.x, p.z);
				ct(&buffer_pos[idx * 3], p);

				tex2d[idx * 2    ] = u_coord;		// default U: 0.0/1.0, now interpolated
				tex2d[idx * 2 + 1] = v_coord;

				ct(&nor3d [idx * 3], glm::normalize(glm::mix(norm_left,  norm_right, u_coord)));
				ct(&tang3d[idx * 3], glm::normalize(glm::mix(tangX_left, tangX_right, u_coord)));
			}
		}
		
		for (unsigned int k = 0; k < cols-1; ++k) {
			if (k > 0) {
				// fake triangles with null area just to connect stripes (see readme.MD)
				buffer_id.push_back(buffer_id.back());
				buffer_id.push_back(k);
			}
			// default (2*i + 0/1)
			for (unsigned int i = 0; i < total_rings; ++i) {
				buffer_id.push_back(i * cols + k);
				buffer_id.push_back(i * cols + k + 1);
			}
		}

		r_t.add_vertex_attribute<float>(&buffer_pos[0], static_cast<unsigned int>(buffer_pos.size()), 0, 3);	// loc0
		r_t.add_vertex_attribute<float>(&nor3d[0], static_cast<unsigned int>(nor3d.size()), 2, 3);				// loc2
		r_t.add_vertex_attribute<float>(&tang3d[0], static_cast<unsigned int>(tang3d.size()), 3, 3);			// loc3
		r_t.add_vertex_attribute<float>(&tex2d[0], static_cast<unsigned int>(tex2d.size()), 4, 2);				// loc4
		r_t.add_indices<unsigned int>(&buffer_id[0], static_cast<unsigned int>(buffer_id.size()), GL_TRIANGLE_STRIP);
	}

	static void to_stick_object(const std::vector<stick_object>& vec, renderable& r_t) {
		std::vector<float> buffer_pos;
		buffer_pos.resize((vec.size()*2) * 3 );
		for (unsigned int i = 0; i < vec.size(); ++i) {
			ct(&buffer_pos[(2 * i) * 3], vec[i].pos);
			ct(&buffer_pos[(2 * i+1) * 3], vec[i].pos+glm::vec3(0, vec[i].height,0));
		}

		r_t.add_vertex_attribute<float>(&buffer_pos[0], static_cast<unsigned int>(buffer_pos.size()), 0, 3);
	}

	static void to_tree(const race& r, renderable& r_t) {
		to_stick_object(r.trees(), r_t);
	}
	
	static void to_lamps(const race& r, renderable& r_t) {
		to_stick_object(r.lamps(), r_t);
	}

	static void to_heightfield(const race& r, renderable& r_hf) {
		const unsigned int& Z =static_cast<unsigned int>(r.ter().size_pix[1]);
		const unsigned int& X =static_cast<unsigned int>(r.ter().size_pix[0]);

		terrain ter = r.ter();

		std::vector<unsigned int > buffer_id;
		std::vector<float> hf3d;
		std::vector<float> nor3d;
		std::vector<float> tang3d;
		std::vector<float> tex2d;

		// hf - tex - nor - tang
		for (unsigned int iz = 0; iz < Z; ++iz)
			for (unsigned int ix = 0; ix < X; ++ix) {
				hf3d.push_back(ter.rect_xz[0] + (ix / float(X)) * ter.rect_xz[2]);
				hf3d.push_back(r.ter().hf(ix, iz));
				hf3d.push_back(ter.rect_xz[1] + (iz / float(Z)) * ter.rect_xz[3]);

				tex2d.push_back(ix / float(X - 1));
				tex2d.push_back(iz / float(Z - 1));

				float hl = r.ter().hf(ix > 0 ? ix - 1 : ix, iz);		// left
				float hr = r.ter().hf(ix < X - 1 ? ix + 1 : ix, iz);	// right
				float hd = r.ter().hf(ix, iz > 0 ? iz - 1 : iz);		// down
				float hu = r.ter().hf(ix, iz < Z - 1 ? iz + 1 : iz);	// up

				float deltaX = ter.rect_xz[2] / float(X - 1);
				float deltaZ = ter.rect_xz[3] / float(Z - 1);
				
				// |<-- deltaX -->|<-- deltaX -->|
				// |<--------- 2 * deltaX ------>|
				glm::vec3 tangX(2.0f * deltaX, hr - hl, 0.0f);
				glm::vec3 tangZ(0.0f, hu - hd, 2.0f * deltaZ);
				glm::vec3 norm = glm::normalize(glm::cross(tangZ, tangX));

				nor3d.push_back(norm.x);
				nor3d.push_back(norm.y);
				nor3d.push_back(norm.z);

				tang3d.push_back(tangX.x);
				tang3d.push_back(tangX.y);
				tang3d.push_back(tangX.z);
			}

		// idx
		for (unsigned int iz = 0; iz < Z-1; ++iz)
			for (unsigned int ix = 0; ix < X-1; ++ix) {
				buffer_id.push_back((iz * Z) + ix);
				buffer_id.push_back((iz * Z) + ix + 1);
				buffer_id.push_back((iz + 1) * Z + ix + 1);

				buffer_id.push_back((iz * Z) + ix);
				buffer_id.push_back((iz + 1) * Z + ix + 1);
				buffer_id.push_back((iz + 1) * Z + ix);
			}

		// .size() would be better but at least once for clarity :)
		r_hf.add_vertex_attribute<float>(&hf3d[0], X * Z * 3, 0, 3);	// loc0
		r_hf.add_vertex_attribute<float>(&nor3d[0], X * Z * 3, 2, 3);	// loc2
		r_hf.add_vertex_attribute<float>(&tang3d[0], X * Z * 3, 3, 3);	// loc3
		r_hf.add_vertex_attribute<float>(&tex2d[0], X * Z * 2, 4, 2);	// loc4
		r_hf.add_indices<unsigned int>(&buffer_id[0], static_cast<unsigned int>(buffer_id.size()), GL_TRIANGLES);
	}

};