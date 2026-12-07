#version 450

// Writes each fragment's material into the voxel holding its world position.
// The viewport is 2x the level resolution, so a triangle seen along its
// dominant axis covers every voxel it passes through. Last writer wins.

#include "geometry/geometry_common.h"
#include "sdf_gi/sdf_common.h"

layout(location = 0) in vec4 in_world_position;
layout(location = 1) in vec4 in_world_normal;
layout(location = 2) in vec2 in_texcoord;
layout(location = 3) flat in int in_material_index;

layout(push_constant) uniform PushConstants
{
	mat4 view_projection;
	vec4 level_origin_voxel;
	ivec4 level;
} push_constants;

layout(set = 1, binding = 0, rgba8) uniform writeonly image3D albedo_image;
layout(set = 1, binding = 1, rgba8) uniform writeonly image3D normal_emission_image;

layout(location = 0) out vec4 out_unused;	// dummy target; color writes are masked off

void main()
{
	out_unused = vec4(0.0);
	ivec3 voxel_coord = ivec3(floor((in_world_position.xyz - push_constants.level_origin_voxel.xyz) / push_constants.level_origin_voxel.w));
	if (any(lessThan(voxel_coord, ivec3(0))) || any(greaterThanEqual(voxel_coord, ivec3(SDF_LEVEL_RES))))
	{
		return;
	}
	GeometryMaterialSample material_sample = geometry_sample_material(in_material_index, in_texcoord);
	ivec3 texel = ivec3(voxel_coord.xy, voxel_coord.z + push_constants.level.x * SDF_LEVEL_RES);
	vec3 world_normal = normalize(in_world_normal.xyz);
	imageStore(albedo_image, texel, vec4(clamp(material_sample.color.rgb, 0.0, 1.0), 1.0));
	imageStore(normal_emission_image, texel,
		vec4(world_normal * 0.5 + 0.5, sdf_encode_emission(material_sample.roughness_metallic_emissive.b)));
}
