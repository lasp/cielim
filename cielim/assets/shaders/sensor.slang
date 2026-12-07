// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The sensor post-processing pass which converts radiance to a normalized sensor signal.

import fullscreen_triangle;
import push_constants;

[[vk::push_constant]]
PostProcessPushConstants pc;

/// The image with the input radiance values.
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

/// Transforms the input radiance to a normalized sensor signal with quantum efficiency.
///
/// @param sv_position The fragment's position in clip space.
/// @return The fragment's value.
[shader("fragment")]
float4 FragMain(float4 sv_position : SV_Position) : SV_Target {
    const SceneInfo scene = *pc.scene_info_address;
    const ViewInfo view = *pc.view_info_address;
    const CameraInfo camera = view.camera_info;

    // The input radiance is in W/m^3/str.
    const float4 radiance = input_image.Load(int3(int2(sv_position.xy), 0));

    // This is in W/m (power per wavelength).
    const float3 spectral_power = radiance.rgb * camera.transmission * camera.geometric_etendue;
    // This is in photons/m (photons per wavelength).
    const float3 spectral_photons = spectral_power * scene.inv_energy * camera.exposure_time;

    // Approximate integration over spectrum using Simpson's rule.
    const float simpson_factor = (1.0f / 6.0f) * abs(scene.wavelengths.z - scene.wavelengths.x);
    const float3 weighted_photons = simpson_factor * float3(1.0f, 4.0f, 1.0f) * spectral_photons;
    const float3 num_electrons = camera.correction_factor * mul(camera.qe_matrix, weighted_photons);

    return saturate(float4(num_electrons * camera.inv_full_well_capacity, 1.0f));
}
