// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Definitions of the elements structs. Each struct must match its C++ counterpart byte for byte.

module elements;

// ----- Mesh elements -----

/// A single mesh vertex.
public struct Vertex {
    /// Position vectors in the mesh's local frame in meters.
    public float3 position;
    /// Normal vectors in the mesh's local frame.
    public float3 normal;
};

/// A BVH binary tree node in the Aila-Laine layout.
public struct BvhGpuNode {
    /// Left child node axis-aligned bounding box min corner position (in local frame) in meters.
    public float3 left_min;
    /// (Bit 31 = 0): Index into nodes pointing to left child. (Bit 31 = 1): A leaf with bits 24-30 being the triangle
    /// count (up to 127) and bits 0-23 being the index for the first triangle in triangles.
    public uint left;
    /// Left child node axis-aligned bounding box max corner position (in local frame) in meters.
    public float3 left_max;
    /// (Bit 31 = 0): Index into nodes pointing to right child. (Bit 31 = 1): A leaf with bits 24-30 being the triangle
    /// count (up to 127) and bits 0-23 being the index for the first triangle in triangles.
    public uint right;
    /// Right child node axis-aligned bounding box min corner position (in local frame) in meters.
    public float3 right_min;
    /// Unused in this layout as leaves live in `left` and `right`.
    public uint tri_count;
    /// Right child node axis-aligned bounding box max corner position (in local frame) in meters.
    public float3 right_max;
    /// Unused in this layout as leaves live in `left` and `right`.
    public uint first_tri;
};

/// A triangle in BVH leaf order.
public struct BvhGpuTriangle {
    /// The triangle's first vertex (x, y, z, w), where w is the triangle's index in the mesh.
    public float4 v0;
    /// The triangle's first vertex subtracted from its second (v1 - v0).
    public float4 edge1;
    /// The triangle's first vertex subtracted from its third (v2 - v0).
    public float4 edge2;
};

// ----- Render elements -----

/// Mesh data locations on the GPU.
public struct GeometryInfo {
    /// Address of the frame-in-flight's copy of the registry's mesh info table.
    public MeshInfo* mesh_info_address;
    /// Address of the mesh registry's vertex buffer.
    public Vertex* vertex_address;
    /// Address of the mesh registry's index buffer.
    ///
    /// TODO: Not used yet.
    public uint* index_address;
    /// Address of the mesh registry's BLAS node buffer.
    public BvhGpuNode* bvh_node_address;
    /// Address of the mesh registry's BLAS triangle buffer.
    public BvhGpuTriangle* bvh_triangle_address;
};

/// Individual mesh data locations in the mesh registry's buffers.
public struct MeshInfo {
    /// Index of the mesh's first vertex within the flat vertex buffer (is signed).
    public int vertex_offset;
    /// Index of the mesh's first index within the flat index buffer.
    public uint index_offset;
    /// The number of indices the mesh has.
    public uint index_count;
    /// Index of the mesh's first node within the flat BLAS node buffer.
    public uint node_offset;
    /// Index of the mesh's first triangle within the flat BLAS triangle buffer.
    public uint tri_offset;
};

/// Information pertaining to an individual mesh instance in a scene.
public struct InstanceInfo {
    /// The index in the mesh registry's list of meshes.
    public uint mesh_index;
    /// TODO: Not used yet.
    public uint flags;
};

/// Information specific to the scene being rendered.
public struct SceneInfo {
    /// Address of the GPU list of instances in the scene.
    public InstanceInfo* instances_address;
    /// Number of instances in the scene.
    public uint instance_count;
    /// The (shortest to longest) sample wavelengths in meters.
    public float3 wavelengths;
    /// The inverse energy of the sample wavelengths in inverse Joules.
    public float3 inv_energy;
    /// Solar irradiance at 1 AU at the sample wavelengths in Watts per cubic meters.
    public float3 solar_irradiance_au;
};

/// Transforms for an individual instance relative to the associated camera of a view.
public struct InstanceTransform {
    /// Transforms 4d vectors in object space to 3d vectors in camera-relative world space.
    public float3x4 object_to_world;
    /// Transforms 4d vectors in camera-relative world space to 3d vectors in object space.
    public float3x4 world_to_object;
};

/// Camera parameters.
public struct CameraInfo {
    /// The exposure time of the camera in seconds.
    public float exposure_time;
    /// The transmission of the sample wavelengths through the lens [0, 1].
    public float3 transmission;
    /// The geometric etendue of the camera in square meters steradians.
    public float geometric_etendue;
    /// The quantum efficiency of the sample wavelengths for three channels (row per channel, column per wavelength).
    public float3x3 qe_matrix;
    /// The correction factor to apply to quantum efficiency integration.
    public float correction_factor;
    /// The inverse full well capacity of the camera sensor in inverse electrons.
    public float inv_full_well_capacity;
    /// The inverse gamma to apply to the image data.
    public float inv_gamma;
};

/// Information specific to a view of the scene.
public struct ViewInfo {
    /// Address of the GPU list of instance transforms.
    public InstanceTransform* instance_transforms_address;
    /// Parameters for the view's attached camera.
    public CameraInfo camera_info;
    /// Transformation matrix that converts camera-relative world space coordinates to clip space.
    public float4x4 view_projection;
    /// Position of the sun in camera-relative world space.
    public float3 sun_position;
};
