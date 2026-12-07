#version 450

// SDF GI voxelization: static meshes drawn with an orthographic projection
// along one axis of a clipmap level (three draws per level, X/Y/Z, since there
// are no geometry shaders to pick each triangle's dominant axis).

#include "geometry/geometry_common.h"

layout(location = 0) in vec4 in_position;
layout(location = 1) in vec4 in_normal;
layout(location = 2) in vec2 in_texcoord;

layout(push_constant) uniform PushConstants
{
	mat4 view_projection;
	vec4 level_origin_voxel;	// xyz = level min corner, w = voxel size
	ivec4 level;				// x = level index
} push_constants;

layout(location = 0) out vec4 out_world_position;
layout(location = 1) out vec4 out_world_normal;
layout(location = 2) out vec2 out_texcoord;
layout(location = 3) flat out int out_material_index;

void main()
{
	ObjectData instance_data = object_data_array[gl_InstanceIndex];
	GeometryVertexSample vertex = geometry_static_vertex(in_position, in_normal);
	GeometryWorldVertex world_vertex = geometry_world_vertex(
		instance_data.model_matrix, instance_data.rotation_matrix, vertex.local_position, vertex.local_normal);
	out_world_position = world_vertex.position;
	out_world_normal = world_vertex.normal;
	out_texcoord = in_texcoord;
	out_material_index = instance_data.material_index;
	gl_Position = push_constants.view_projection * out_world_position;
}
