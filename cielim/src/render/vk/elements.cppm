// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Render element definitions corresponding to those used in shaders. These C++ side definitions must match
// the corresponding shader structs exactly in layout and size.

module;

#include <cstdint>

#include <volk/volk.h>

export module cielim.render.vk:elements;

import cielim.math;

export namespace cielim::render::vk {

/// Mesh data locations on the GPU.
struct GeometryInfo {
    /// Address of the frame-in-flight's copy of the registry's mesh info table.
    VkDeviceAddress mesh_info_address{};
    /// Address of the mesh registry's vertex buffer.
    VkDeviceAddress vertex_address{};
    /// Address of the mesh registry's index buffer.
    VkDeviceAddress index_address{};
    /// Address of the mesh registry's BLAS node buffer.
    VkDeviceAddress bvh_node_address{};
    /// Address of the mesh registry's BLAS triangle buffer.
    VkDeviceAddress bvh_triangle_address{};
};

/// Individual mesh data locations in the mesh registry's buffers.
struct MeshInfo {
    /// Index of the mesh's first vertex within the flat vertex buffer (is signed).
    int32_t vertex_offset{};
    /// Index of the mesh's first index within the flat index buffer.
    uint32_t index_offset{};
    /// The number of indices the mesh has.
    uint32_t index_count{};
    /// Index of the mesh's first node within the flat BLAS node buffer.
    uint32_t node_offset{};
    /// Index of the mesh's first triangle within the flat BLAS triangle buffer.
    uint32_t tri_offset{};
};

/// Information pertaining to an individual mesh instance in a scene.
struct InstanceInfo {
    /// The index in the mesh registry's list of meshes.
    uint32_t mesh_index{};
    /// TODO: Not used yet.
    uint32_t flags{};
};

/// Information specific to the scene being rendered.
struct SceneInfo {
    /// Address of the GPU list of instances in the scene.
    VkDeviceAddress instances_address{};
    /// Number of instances in the scene.
    uint32_t instance_count{};
};

/// Transforms for an individual instance relative to the associated camera of a view.
struct InstanceTransform {
    /// Transforms 4d vectors in object space to 3d vectors in camera-relative world space.
    math::Mat3x4 object_to_world{};
    /// Transforms 4d vectors in camera-relative world space to 3d vectors in object space.
    math::Mat3x4 world_to_object{};
};

/// Information specific to a view of the scene.
struct ViewInfo {
    /// Address of the GPU list of instance transforms.
    VkDeviceAddress instance_transforms_address{};
    /// Transformation matrix that converts camera-relative world space coordinates to clip space.
    math::Mat4 view_projection{};
    /// Position of the sun in camera-relative world space.
    math::Vec3 sun_position{};
};

} // namespace cielim::render::vk
