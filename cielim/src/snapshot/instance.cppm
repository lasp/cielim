// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The snapshot mesh instance.

module;

export module cielim.snapshot:instance;

import cielim.math;
import cielim.mesh;

export namespace cielim::snapshot {

/// An instantiation of a mesh with a position, orientation, and scale.
struct Instance {
    /// Handle to the mesh used by this instance.
    mesh::MeshHandle mesh_handle{};
    /// Absolute position in the global inertial frame in meters.
    math::DVec3 position{};
    /// Absolute orientation in the global inertial frame.
    math::Quat orientation{};
    /// Scale factor applied to the mesh along each axis.
    math::Vec3 scale{};
};

} // namespace cielim::snapshot
