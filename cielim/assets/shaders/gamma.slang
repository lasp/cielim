// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The gamma post-processing pass which applies gamma correction and writes to the output image.

import fullscreen_triangle;
import push_constants;

[[vk::push_constant]]
PostProcessPushConstants pc;

/// The image with the final sensor values.
[[vk::binding(0, 0)]]
Texture2D<float4> input_image;

/// Creates a fullscreen triangle.
///
/// @param vid The index of the vertex of the fullscreen triangle.
/// @return The clip-space position of the vertex.
[shader("vertex")]
float4 VertMain(uint vid : SV_VulkanVertexID) : SV_Position {
    return fullscreen_triangle_position(vid);
}

/// Applies gamma correction to the input.
///
/// @param sv_position The fragment's position in clip space.
/// @return The fragment's value.
[shader("fragment")]
float4 FragMain(float4 sv_position : SV_Position) : SV_Target {
    const ViewInfo view = *pc.view_info_address;
    const CameraInfo camera = view.camera_info;

    const float4 in = input_image.Load(int3(int2(sv_position.xy), 0));

    return float4(pow(in.rgb, float3(camera.inv_gamma)), in.a);
}
