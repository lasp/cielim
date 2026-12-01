// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Fundamental mesh element definitions.

module;

#include <array>
#include <cstdint>
#include <vector>

export module cielim.mesh:elements;

export namespace cielim::mesh {

/// A single mesh vertex.
struct Vertex {
    /// Position vectors in the mesh's local frame in meters.
    std::array<float, 3> position;
    /// Normal vectors in the mesh's local frame.
    std::array<float, 3> normal;
};

/// The vertex and index data of a single mesh.
struct MeshData {
    /// The mesh's vertices.
    std::vector<Vertex> vertices;
    /// The mesh's indices used to index into `vertices`.
    std::vector<uint32_t> indices;
};

/// A handle to a mesh uploaded to the mesh registry.
struct MeshHandle {
    /// Index in the mesh registry's array of mesh info.
    uint32_t index;
};

/// A BVH binary tree node in the Aila-Laine layout.
struct BvhGpuNode {
    /// Left child node axis-aligned bounding box min corner position (in local frame) in meters.
    std::array<float, 3> left_min;
    /// (Bit 31 = 0): Index into nodes pointing to left child. (Bit 31 = 1): A leaf with bits 24-30 being the triangle
    /// count (up to 127) and bits 0-23 being the index for the first triangle in triangles.
    uint32_t left;
    /// Left child node axis-aligned bounding box max corner position (in local frame) in meters.
    std::array<float, 3> left_max;
    /// (Bit 31 = 0): Index into nodes pointing to right child. (Bit 31 = 1): A leaf with bits 24-30 being the triangle
    /// count (up to 127) and bits 0-23 being the index for the first triangle in triangles.
    uint32_t right;
    /// Right child node axis-aligned bounding box min corner position (in local frame) in meters.
    std::array<float, 3> right_min;
    /// Unused in this layout as leaves live in `left` and `right`.
    uint32_t tri_count;
    /// Right child node axis-aligned bounding box max corner position (in local frame) in meters.
    std::array<float, 3> right_max;
    /// Unused in this layout as leaves live in `left` and `right`.
    uint32_t first_tri;
};

/// A triangle in BVH leaf order.
struct BvhGpuTriangle {
    /// The triangle's first vertex (x, y, z, w), where w is the triangle's index in the mesh.
    std::array<float, 4> v0;
    /// The triangle's first vertex subtracted from its second (v1 - v0).
    std::array<float, 4> edge1;
    /// The triangle's first vertex subtracted from its third (v2 - v0).
    std::array<float, 4> edge2;
};

/// A mesh's BVH in the Aila-Laine layout.
struct BvhData {
    /// The BVH's nodes with the root at index 0.
    std::vector<BvhGpuNode> nodes;
    /// The mesh's triangles in BVH leaf order.
    std::vector<BvhGpuTriangle> triangles;

    /// Min corner of the whole mesh's bounds (in local frame) in meters.
    std::array<float, 3> aabb_min;
    /// Max corner of the whole mesh's bounds (in local frame) in meters.
    std::array<float, 3> aabb_max;
};

} // namespace cielim::mesh
