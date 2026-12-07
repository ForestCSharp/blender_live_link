#include <cassert>
#include <cstdio>
#include <initializer_list>

#include "render/passes/sdf_gi/sdf_gi_math.h"

// A level that doesn't contain the camera (with margin) leaves the screen
// probes nearest the camera without a distance field to trace.

using namespace SdfGi;

static bool is_near(f32 first, f32 second) { return fabsf(first - second) < 1e-4f; }

int main()
{
	const f32 voxel_size = 0.25f;
	const f32 level_extent = voxel_size * LEVEL_RES;
	const f32 snap_step = voxel_size * SNAP_VOXELS;

	// The camera sits well inside its level, at least half the level minus one
	// snap step from every face, for positive and negative coordinates.
	for (f32 coordinate : { -1000.3f, -2.0f, -0.01f, 0.0f, 0.7f, 5.99f, 123.456f })
	{
		const HMM_Vec3 camera_position = HMM_V3(coordinate, -coordinate * 0.5f, coordinate * 2.0f);
		const HMM_Vec3 level_origin = level_target_origin(camera_position, voxel_size);
		for (i32 axis = 0; axis < 3; ++axis)
		{
			const f32 camera_offset_in_level = camera_position.Elements[axis] - level_origin.Elements[axis];
			assert(camera_offset_in_level >= level_extent * 0.5f - 1e-3f);
			assert(camera_offset_in_level <= level_extent * 0.5f + snap_step + 1e-3f);
			// Origins land on the snap grid.
			const f32 snap_step_count = level_origin.Elements[axis] / snap_step;
			assert(is_near(snap_step_count, roundf(snap_step_count)));
		}
	}

	// Moving less than one snap step inside a cell keeps the origin (no rebuild).
	const HMM_Vec3 origin_initial = level_target_origin(HMM_V3(0.1f, 0.1f, 0.1f), voxel_size);
	const HMM_Vec3 origin_within_snap_step = level_target_origin(HMM_V3(0.1f + snap_step * 0.5f, 0.1f, 0.1f), voxel_size);
	assert(is_near(origin_initial.X, origin_within_snap_step.X)
		&& is_near(origin_initial.Y, origin_within_snap_step.Y)
		&& is_near(origin_initial.Z, origin_within_snap_step.Z));
	const HMM_Vec3 origin_next_snap_step = level_target_origin(HMM_V3(0.1f + snap_step, 0.1f, 0.1f), voxel_size);
	assert(is_near(origin_next_snap_step.X - origin_initial.X, snap_step));

	// Edit regions: inside, touching a face and outside the level.
	const HMM_Vec3 level_origin = HMM_V3(0, 0, 0);
	assert(level_overlaps(level_origin, voxel_size, { HMM_V3(1, 1, 1), HMM_V3(2, 2, 2) }));
	assert(level_overlaps(level_origin, voxel_size, { HMM_V3(level_extent, 1, 1), HMM_V3(level_extent + 5, 2, 2) }));
	assert(!level_overlaps(level_origin, voxel_size, { HMM_V3(level_extent + 0.1f, 1, 1), HMM_V3(level_extent + 5, 2, 2) }));
	assert(!level_overlaps(level_origin, voxel_size, { HMM_V3(1, -5, 1), HMM_V3(2, -0.1f, 2) }));

	printf("SDF_GI_MATH_TESTS_PASSED\n");
	return 0;
}
