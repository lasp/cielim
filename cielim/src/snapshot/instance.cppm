// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

/* Purpose: An instance is an instantiation of a mesh with a position, orientation, and scale. */

module;

export module cielim.snapshot:instance;

import cielim.math;
import cielim.mesh;

export namespace cielim::snapshot
{

struct Instance
{
    // Handle to the mesh used by this instance
    mesh::MeshHandle mesh_handle{};
    // Double precision absolute position in global inertial frame in meters
    math::DVec3 position{};
    // Absolute orientation in global inertial frame
    math::Quat orientation{};
    // Scale factor applied to the mesh
    math::Vec3 scale{};
};

} // namespace cielim::snapshot
