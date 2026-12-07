#ifndef SDF_COMMON_H
#define SDF_COMMON_H

// SDF GI (render/passes/sdf_gi/sdf_gi.h): camera-centred clipmap of
// SDF_LEVEL_COUNT cubes of SDF_LEVEL_RES^3 voxels, level N's voxel twice
// level N-1's. All levels share one volume per quantity, stacked along z
// (level N occupies z in [N*RES, (N+1)*RES)), so one binding serves every level.

#include "shared/octahedral_helpers.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SDF_LEVEL_COUNT 4
#define SDF_LEVEL_RES 128
#define SDF_SKY_RES 32
#define SDF_PROBE_TILE 16
#define SDF_PROBE_RES 8
#define SDF_JFA_INVALID 0xFFFFFFFFu
// SDF reflections trace up to this roughness; rougher keeps the probe SH (faded in above 70%).
#define SDF_REFLECTION_MAX_ROUGHNESS 0.5

// std140; mirrors SdfGi::GpuParams.
struct SdfGiParams
{
	vec4 level_origin_voxel[SDF_LEVEL_COUNT];	// xyz = level min corner, w = voxel size
	mat4 view_projection;
	mat4 previous_view_projection;
	vec4 camera_position;						// w = unused
	vec4 sun_direction;							// xyz = direction TO the sun, w = 1 when a sun exists
	ivec4 counts;								// x = point lights, y = spot lights, z = frame index, w = ready level mask
	ivec4 screen;								// xy = render size, zw = probe grid size
	vec4 settings;								// x = voxel hysteresis, y = probe hysteresis, z = sdf shadows, w = voxel bounce
	ivec4 debug;								// x = ESdfGiDebugView, y = temporal on, z = spatial filter on, w = history valid
	mat4 inverse_view_projection;
};

#if defined(SDF_PARAMS_SET)

layout(std140, set = SDF_PARAMS_SET, binding = 0) uniform SdfGiParamsBlock { SdfGiParams sdf; };
layout(set = SDF_PARAMS_SET, binding = 1) uniform sampler3D sdf_distance_tex;
layout(set = SDF_PARAMS_SET, binding = 2) uniform sampler3D sdf_albedo_tex;			// a = occupancy
layout(set = SDF_PARAMS_SET, binding = 3) uniform sampler3D sdf_normal_emission_tex;	// xyz = n*0.5+0.5, a = encoded emission
#if defined(SDF_RADIANCE_STORAGE)
// Voxel lighting reads the previous radiance from the images it is updating
// (in place: a neighbour may already hold this frame's value, which only
// speeds up convergence). a = accumulated sample count.
layout(set = SDF_PARAMS_SET, binding = 4, rgba16f) uniform image3D sdf_radiance_front_image;
layout(set = SDF_PARAMS_SET, binding = 5, rgba16f) uniform image3D sdf_radiance_back_image;
#define SDF_FETCH_RADIANCE_FRONT(texel) imageLoad(sdf_radiance_front_image, texel)
#define SDF_FETCH_RADIANCE_BACK(texel) imageLoad(sdf_radiance_back_image, texel)
#else
layout(set = SDF_PARAMS_SET, binding = 4) uniform sampler3D sdf_radiance_front_tex;	// lit with +n
layout(set = SDF_PARAMS_SET, binding = 5) uniform sampler3D sdf_radiance_back_tex;	// lit with -n
#define SDF_FETCH_RADIANCE_FRONT(texel) texelFetch(sdf_radiance_front_tex, texel, 0)
#define SDF_FETCH_RADIANCE_BACK(texel) texelFetch(sdf_radiance_back_tex, texel, 0)
#endif
layout(set = SDF_PARAMS_SET, binding = 6) uniform sampler2D sdf_sky_tex;				// octahedral sky radiance

float sdf_voxel_size(int level) { return sdf.level_origin_voxel[level].w; }

bool sdf_level_ready(int level) { return (sdf.counts.w & (1 << level)) != 0; }

// Inside the level with a 1-voxel margin, so trilinear taps never leave its slab.
bool sdf_level_contains(int level, vec3 world_position)
{
	vec3 voxel_coordinates = (world_position - sdf.level_origin_voxel[level].xyz) / sdf_voxel_size(level);
	return sdf_level_ready(level)
		&& all(greaterThanEqual(voxel_coordinates, vec3(1.0)))
		&& all(lessThanEqual(voxel_coordinates, vec3(float(SDF_LEVEL_RES) - 1.0)));
}

int sdf_finest_level(vec3 world_position)
{
	for (int level = 0; level < SDF_LEVEL_COUNT; ++level)
	{
		if (sdf_level_contains(level, world_position)) return level;
	}
	return -1;
}

vec3 sdf_level_uvw(int level, vec3 world_position)
{
	vec3 voxel_coordinates = (world_position - sdf.level_origin_voxel[level].xyz) / sdf_voxel_size(level);
	return vec3(voxel_coordinates.xy / float(SDF_LEVEL_RES),
		(voxel_coordinates.z + float(level * SDF_LEVEL_RES)) / float(SDF_LEVEL_RES * SDF_LEVEL_COUNT));
}

float sdf_sample_distance(int level, vec3 world_position)
{
	return textureLod(sdf_distance_tex, sdf_level_uvw(level, world_position), 0.0).r;
}

// Ray distance to where it leaves the level's inner (margin) box.
float sdf_level_exit_distance(int level, vec3 world_position, vec3 ray_direction)
{
	float voxel_size = sdf_voxel_size(level);
	vec3 box_min = sdf.level_origin_voxel[level].xyz + voxel_size;
	vec3 box_max = sdf.level_origin_voxel[level].xyz + voxel_size * float(SDF_LEVEL_RES - 1);
	vec3 inverse_direction = 1.0 / max(abs(ray_direction), vec3(1e-6)) * sign(ray_direction + vec3(1e-12));
	vec3 far_distances = max((box_min - world_position) * inverse_direction, (box_max - world_position) * inverse_direction);
	return max(min(min(far_distances.x, far_distances.y), far_distances.z), 0.0);
}

struct SdfHit
{
	vec3 position;
	int level;
	int steps;
};

// Sphere-traces the clipmap from the finest level containing ray_origin, moving out a
// level whenever the ray leaves one. Steps are clamped to the level's exit, as
// a level's distances only know about geometry inside it.
bool sdf_trace(vec3 ray_origin, vec3 ray_direction, float max_distance, out SdfHit hit)
{
	hit.position = ray_origin;
	hit.level = sdf_finest_level(ray_origin);
	hit.steps = 0;
	if (hit.level < 0) return false;
	float traveled_distance = 0.0;
	for (int step_index = 0; step_index < 64; ++step_index)
	{
		vec3 sample_position = ray_origin + ray_direction * traveled_distance;
		while (hit.level < SDF_LEVEL_COUNT && !sdf_level_contains(hit.level, sample_position)) hit.level++;
		if (hit.level >= SDF_LEVEL_COUNT || traveled_distance > max_distance) break;
		hit.steps = step_index + 1;
		float voxel_size = sdf_voxel_size(hit.level);
		float surface_distance = sdf_sample_distance(hit.level, sample_position);
		if (surface_distance < 0.3 * voxel_size)
		{
			hit.position = sample_position;
			return true;
		}
		float level_exit_distance = sdf_level_exit_distance(hit.level, sample_position, ray_direction);
		traveled_distance += max(min(surface_distance, level_exit_distance + 0.5 * voxel_size), 0.25 * voxel_size);
	}
	hit.level = min(hit.level, SDF_LEVEL_COUNT - 1);
	return false;
}

// Soft-ish visibility toward a direction (1 = unoccluded).
float sdf_visibility(vec3 ray_origin, vec3 ray_direction, float max_distance)
{
	SdfHit hit;
	return sdf_trace(ray_origin, ray_direction, max_distance, hit) ? 0.0 : 1.0;
}

ivec3 sdf_level_texel(int level, ivec3 voxel_coord)
{
	return ivec3(voxel_coord.xy, voxel_coord.z + level * SDF_LEVEL_RES);
}

// Radiance seen at a hit: occupancy-weighted trilinear over the 8 nearest
// voxels (empty voxels hold no light), front or back side by the ray's
// direction against each voxel's stored normal. a = 0 when nothing occupied.
vec4 sdf_sample_hit_radiance(int level, vec3 hit_position, vec3 ray_direction)
{
	vec3 voxel_coordinates = (hit_position - sdf.level_origin_voxel[level].xyz) / sdf_voxel_size(level) - 0.5;
	ivec3 base_voxel = ivec3(floor(voxel_coordinates));
	vec3 fractional_offset = voxel_coordinates - vec3(base_voxel);
	vec3 radiance_sum = vec3(0.0);
	float weight_sum = 0.0;
	for (int corner_index = 0; corner_index < 8; ++corner_index)
	{
		ivec3 corner_offset = ivec3(corner_index & 1, (corner_index >> 1) & 1, (corner_index >> 2) & 1);
		ivec3 voxel_coord = clamp(base_voxel + corner_offset, ivec3(0), ivec3(SDF_LEVEL_RES - 1));
		ivec3 texel = sdf_level_texel(level, voxel_coord);
		float occupancy = texelFetch(sdf_albedo_tex, texel, 0).a;
		if (occupancy <= 0.0) continue;
		vec3 axis_weights = mix(1.0 - fractional_offset, fractional_offset, vec3(corner_offset));
		float sample_weight = axis_weights.x * axis_weights.y * axis_weights.z * occupancy + 1e-4;
		vec3 voxel_normal = texelFetch(sdf_normal_emission_tex, texel, 0).xyz * 2.0 - 1.0;
		vec3 radiance = dot(voxel_normal, ray_direction) <= 0.0
			? SDF_FETCH_RADIANCE_FRONT(texel).rgb
			: SDF_FETCH_RADIANCE_BACK(texel).rgb;
		radiance_sum += radiance * sample_weight;
		weight_sum += sample_weight;
	}
	return weight_sum > 0.0 ? vec4(radiance_sum / weight_sum, 1.0) : vec4(0.0);
}

// Albedo at a hit, weighted like sdf_sample_hit_radiance (debug view).
vec3 sdf_sample_hit_albedo(int level, vec3 hit_position)
{
	vec3 voxel_coordinates = (hit_position - sdf.level_origin_voxel[level].xyz) / sdf_voxel_size(level) - 0.5;
	ivec3 base_voxel = ivec3(floor(voxel_coordinates));
	vec3 fractional_offset = voxel_coordinates - vec3(base_voxel);
	vec4 albedo_sum = vec4(0.0);
	for (int corner_index = 0; corner_index < 8; ++corner_index)
	{
		ivec3 corner_offset = ivec3(corner_index & 1, (corner_index >> 1) & 1, (corner_index >> 2) & 1);
		ivec3 voxel_coord = clamp(base_voxel + corner_offset, ivec3(0), ivec3(SDF_LEVEL_RES - 1));
		vec4 albedo = texelFetch(sdf_albedo_tex, sdf_level_texel(level, voxel_coord), 0);
		vec3 axis_weights = mix(1.0 - fractional_offset, fractional_offset, vec3(corner_offset));
		albedo_sum += vec4(albedo.rgb, 1.0) * (axis_weights.x * axis_weights.y * axis_weights.z * albedo.a);
	}
	return albedo_sum.a > 0.0 ? albedo_sum.rgb / albedo_sum.a : vec3(1.0, 0.0, 1.0);
}

vec3 sdf_sample_sky(vec3 direction)
{
	return textureLod(sdf_sky_tex, octahedral_encode(direction) * 0.5 + 0.5, 0.0).rgb;
}

// Distance gradient: the surface normal at a hit.
vec3 sdf_gradient(int level, vec3 world_position)
{
	float step_offset = 0.5 * sdf_voxel_size(level);
	vec2 axis_step = vec2(step_offset, 0.0);
	return normalize(vec3(
		sdf_sample_distance(level, world_position + axis_step.xyy) - sdf_sample_distance(level, world_position - axis_step.xyy),
		sdf_sample_distance(level, world_position + axis_step.yxy) - sdf_sample_distance(level, world_position - axis_step.yxy),
		sdf_sample_distance(level, world_position + axis_step.yyx) - sdf_sample_distance(level, world_position - axis_step.yyx)) + vec3(1e-6));
}

#endif // SDF_PARAMS_SET

// Emission strength in [0, ~65000] packed into an 8-bit unorm.
float sdf_encode_emission(float strength) { return clamp(log2(1.0 + strength) / 16.0, 0.0, 1.0); }
float sdf_decode_emission(float encoded) { return exp2(encoded * 16.0) - 1.0; }

uint sdf_jfa_pack(ivec3 voxel_coord) { return uint(voxel_coord.x) | (uint(voxel_coord.y) << 8) | (uint(voxel_coord.z) << 16); }
ivec3 sdf_jfa_unpack(uint packed) { return ivec3(packed & 0xFFu, (packed >> 8) & 0xFFu, (packed >> 16) & 0xFFu); }

// Hash -> [0,1) for per-frame jitter.
float sdf_hash(uvec3 seed)
{
	seed = seed * 1664525u + 1013904223u;
	seed.x += seed.y * seed.z; seed.y += seed.z * seed.x; seed.z += seed.x * seed.y;
	seed ^= seed >> 16u;
	seed.x += seed.y * seed.z; seed.y += seed.z * seed.x; seed.z += seed.x * seed.y;
	return float(seed.x & 0x00FFFFFFu) / float(0x01000000u);
}

#endif // SDF_COMMON_H
