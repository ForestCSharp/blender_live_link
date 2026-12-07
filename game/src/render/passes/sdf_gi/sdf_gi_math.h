#pragma once

#include <cmath>

#include "core/types.h"

// Clipmap placement for SDF GI (sdf_gi.h; tests/sdf_gi_math_tests.cpp).
// Mirrored by data/shaders/sdf_gi/sdf_common.h's SDF_LEVEL_* constants.
namespace SdfGi
{
	constexpr i32 LEVEL_COUNT = 4;		// SDF_LEVEL_COUNT
	constexpr i32 LEVEL_RES = 128;		// SDF_LEVEL_RES
	constexpr i32 SNAP_VOXELS = 8;		// level origins move in steps of this many voxels

	// Camera-centred, snapped so a level only moves (and rebuilds) every SNAP_VOXELS voxels.
	inline HMM_Vec3 level_target_origin(HMM_Vec3 in_camera_position, f32 in_voxel_size)
	{
		const f32 snap_step = in_voxel_size * (f32) SNAP_VOXELS;
		const f32 half_level_extent = in_voxel_size * (f32) (LEVEL_RES / 2);
		return HMM_V3(
			floorf(in_camera_position.X / snap_step) * snap_step - half_level_extent,
			floorf(in_camera_position.Y / snap_step) * snap_step - half_level_extent,
			floorf(in_camera_position.Z / snap_step) * snap_step - half_level_extent);
	}

	inline bool level_overlaps(const HMM_Vec3 in_level_origin, f32 in_voxel_size, const BoundingBox& in_bounding_box)
	{
		const f32 level_extent = in_voxel_size * (f32) LEVEL_RES;
		return in_bounding_box.min.X <= in_level_origin.X + level_extent && in_bounding_box.max.X >= in_level_origin.X
			&& in_bounding_box.min.Y <= in_level_origin.Y + level_extent && in_bounding_box.max.Y >= in_level_origin.Y
			&& in_bounding_box.min.Z <= in_level_origin.Z + level_extent && in_bounding_box.max.Z >= in_level_origin.Z;
	}
}
