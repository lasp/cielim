// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: Shades meshes with Lambertian reflectance and ray-traced shadows from the sun.

import bvh_traversal;
import push_constants;
import ray;

[[vk::push_constant]]
SceneDataPushConstants pc;

/// One astronomical unit in meters.
static const float AU = 1.496e11f;
/// The reciprocal of pi.
static const float INV_PI = 0.31830988618f;
/// The surface lambertian albedo; this is fixed until materials are added.
static const float ALBEDO = 1.0f;

/// Vertex data passed from the vertex shader to the fragment shader.
struct VertexOutput {
    /// Position of the vertex in clip space.
    float4 sv_position : SV_Position;
    /// Position of the vertex in camera-relative world space.
    float3 world_pos : POSITION;
    /// Shading normal of the vertex in camera-relative world space.
    float3 normal : NORMAL;
};

/// Transforms an instance's vertex into clip space.
///
/// @param vid The index of the vertex in the mesh registry's vertex buffer.
/// @param iid The index of the instance in scene's instance list.
/// @return A `VertexOutput` object containing vertex data.
[shader("vertex")]
VertexOutput VertMain(uint vid : SV_VulkanVertexID, uint iid : SV_VulkanInstanceID) {
    VertexOutput output;

    const GeometryInfo geometry = *pc.geometry_info_address;
    const ViewInfo view = *pc.view_info_address;

    const InstanceTransform instance_transform = view.instance_transforms_address[iid];

    Vertex v = geometry.vertex_address[vid];

    float3 world_pos = mul(instance_transform.object_to_world, float4(v.position, 1.0));

    output.sv_position = mul(view.view_projection, float4(world_pos, 1.0));
    output.world_pos = world_pos;
    output.normal = normalize(mul(transpose((float3x3)instance_transform.world_to_object), v.normal));

    return output;
}

/// Shades a fragment by its Lambertian reflectance of the sun or black if the sun is occluded.
///
/// @param vert_info The interpolated vertex data.
/// @return The fragment's color.
[shader("fragment")]
float4 FragMain(VertexOutput vert_info) : SV_Target {
    const SceneInfo scene = *pc.scene_info_address;
    const ViewInfo view = *pc.view_info_address;

    float3 n_normal = normalize(vert_info.normal);

    // Compute geometric normal from screen-space world position derivatives.

    const float3 derivative_tangent = cross(ddx(vert_info.world_pos), ddy(vert_info.world_pos));
    const float magnitude_2 = dot(derivative_tangent, derivative_tangent);

    float3 geo_normal = magnitude_2 > 0.0f ? derivative_tangent * rsqrt(magnitude_2) : n_normal;

    // Make sure the geometric normal is facing the same direction as the shading normal.
    if (dot(geo_normal, n_normal) < 0.0f) {
        geo_normal = -geo_normal;
    }

    const float3 to_sun = view.sun_position - vert_info.world_pos;
    float3 sun_dir = normalize(to_sun);

    const float n_dot_sun_dir = dot(n_normal, sun_dir);

    // Don't trace ray if the surface is already facing away from the sun.
    if (n_dot_sun_dir <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    // Don't trace ray if the triangle is facing away from the sun, otherwise the ray will go into the mesh.
    if (dot(geo_normal, sun_dir) <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    // TODO: Improve shadow terminator for smooth shading. This will probably need the visibility buffer.

    const Ray shadow_ray = {
        offset_ray_origin(vert_info.world_pos, geo_normal),
        0.0f,
        sun_dir,
        length(to_sun),
    };

    const float lit = is_occluded(*pc.geometry_info_address, *pc.scene_info_address, view, shadow_ray) ? 0.0f : 1.0f;

    // Scale the 1 AU solar irradiance to the surface's distance from the sun.
    const float au_over_distance = AU / length(to_sun);
    const float3 irradiance = scene.solar_irradiance_au * (au_over_distance * au_over_distance);

    const float3 radiance = irradiance * ALBEDO * INV_PI * n_dot_sun_dir * lit;

    return float4(radiance, 1.0f);
}
