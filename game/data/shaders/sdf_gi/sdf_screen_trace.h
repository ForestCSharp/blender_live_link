#ifndef SDF_SCREEN_TRACE_H
#define SDF_SCREEN_TRACE_H

// Screen-space march against the G-buffer, shared by the SDF GI probe rays and
// reflections. The hit's colour is last frame's TAA output there: lit, with
// sub-voxel detail and objects the SDF lacks (skinned meshes). Callers continue
// in the SDF from out_clear_distance on a miss.
// shortcut: the TAA output includes fog, so hits carry a little of it; use a
// pre-fog history if fogged scenes show haze in GI or reflections.
// Requires sdf_common.h with SDF_PARAMS_SET (view_projection, previous_view_projection).

bool sdf_project_uv(mat4 view_projection, vec3 world_position, out vec2 screen_uv, out float view_depth)
{
	vec4 clip_position = view_projection * vec4(world_position, 1.0);
	view_depth = clip_position.w;
	if (clip_position.w <= 1e-4) return false;
	vec2 normalized_device_coords = clip_position.xy / clip_position.w;
	screen_uv = vec2(normalized_device_coords.x * 0.5 + 0.5, 0.5 - normalized_device_coords.y * 0.5);	// temporal_aa.frag convention
	return all(greaterThanEqual(screen_uv, vec2(0.0))) && all(lessThan(screen_uv, vec2(1.0)));
}

// Returns the hit's confidence (0 = no usable hit; fades at the screen edge).
// out_clear_distance: how far the ray stayed in front of the depth buffer (where an SDF
// continuation can start without skipping anything the screen saw).
float sdf_screen_trace(sampler2D gbuffer_position_tex, sampler2D gbuffer_normal_tex, sampler2D previous_color_tex,
	vec3 ray_origin, vec3 ray_direction, float max_distance, int step_count, float jitter,
	out vec3 out_radiance, out float out_clear_distance)
{
	out_radiance = vec3(0.0);
	out_clear_distance = 0.0;
	float previous_distance = 0.0;
	for (int step_index = 0; step_index < step_count; ++step_index)
	{
		float step_fraction = (float(step_index) + jitter) / float(step_count);
		float ray_distance = max_distance * step_fraction * step_fraction;	// dense near the surface, where SDF voxels are too coarse
		vec2 screen_uv;
		float ray_depth;
		if (!sdf_project_uv(sdf.view_projection, ray_origin + ray_direction * ray_distance, screen_uv, ray_depth)) return 0.0;
		vec4 gbuffer_surface = textureLod(gbuffer_position_tex, screen_uv, 0.0);
		if (gbuffer_surface.w < 0.5)
		{
			previous_distance = ray_distance;
			out_clear_distance = ray_distance;
			continue;	// sky behind this step
		}
		float depth_behind_surface = ray_depth - (sdf.view_projection * vec4(gbuffer_surface.xyz, 1.0)).w;
		if (depth_behind_surface > 0.0)
		{
			float surface_thickness = max(0.1, 2.0 * (ray_distance - previous_distance)) + 0.01 * ray_depth;
			// Passed behind something thick: unknown what is there, let the SDF answer.
			if (depth_behind_surface > surface_thickness) return 0.0;
			vec3 surface_normal = textureLod(gbuffer_normal_tex, screen_uv, 0.0).xyz;
			if (dot(surface_normal, ray_direction) > 0.0) return 0.0;	// back face
			vec2 previous_uv;
			float previous_depth;
			if (!sdf_project_uv(sdf.previous_view_projection, gbuffer_surface.xyz, previous_uv, previous_depth)) return 0.0;
			out_radiance = textureLod(previous_color_tex, previous_uv, 0.0).rgb;
			float edge_distance = min(min(screen_uv.x, screen_uv.y), min(1.0 - screen_uv.x, 1.0 - screen_uv.y));
			return smoothstep(0.0, 0.08, edge_distance);
		}
		previous_distance = ray_distance;
		out_clear_distance = ray_distance;
	}
	return 0.0;
}

#endif // SDF_SCREEN_TRACE_H
