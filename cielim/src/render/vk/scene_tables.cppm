// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The scene tables.

module;

#include <cstdint>
#include <numbers>
#include <span>
#include <utility>

#include <volk/volk.h>

export module cielim.render.vk:scene_tables;

import cielim.error;
import cielim.gpu.vk;
import cielim.math;
import cielim.result;
import cielim.snapshot;
import cielim.utils;
import :elements;

export namespace cielim::render::vk {

/// GPU copies of the scene's tables (instances and the scene info that locates them), one per frame in flight.
class SceneTables {
public:
    // Delete copy constructors.
    SceneTables(const SceneTables&) = delete;
    auto operator=(const SceneTables&) -> SceneTables& = delete;

    // Use default move constructor and delete move assignment.
    SceneTables(SceneTables&&) = default;
    auto operator=(SceneTables&&) -> SceneTables& = delete;

    ~SceneTables() = default;

    /// Creates the scene tables.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param frames_in_flight The number of frames in flight.
    /// @param init_instance_capacity The initial number of instances the scene tables should hold.
    /// @return A `SceneTables` object on success or an error on failure.
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t frames_in_flight,
        const uint32_t init_instance_capacity
    ) -> Result<SceneTables> {
        // These flags are needed so that we can fetch buffer contents from shaders with device addresses.
        constexpr VkBufferUsageFlags FLAGS
            = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        auto instance_info_result = gpu::vk::BufferRing<InstanceInfo>::create(
            context, allocator, frames_in_flight, init_instance_capacity, FLAGS
        );

        if (!instance_info_result.has_value()) {
            return Err(instance_info_result.error().with_trace("failed to create scene tables"));
        }

        auto scene_info_result = gpu::vk::BufferRing<SceneInfo>::create(context, allocator, frames_in_flight, 1, FLAGS);

        if (!scene_info_result.has_value()) {
            return Err(scene_info_result.error().with_trace("failed to create scene tables"));
        }

        return SceneTables(std::move(instance_info_result).value(), std::move(scene_info_result).value());
    }

    /// Updates the scene tables' info buffers from a list of instances and the sample wavelengths.
    ///
    /// This should only be called after waiting on the frame index's frame counter slot.
    ///
    /// @param frame_index The current frame index.
    /// @param instances The list of instances being rendered.
    /// @param wavelengths The sample wavelengths in nanometers.
    /// @return Void on success or an error code otherwise.
    auto update(
        const uint32_t frame_index,
        const std::span<const snapshot::Instance> instances,
        const std::span<const float, 3> wavelengths
    ) const -> Result<void> {
        // Check this first to immediately catch out of bounds error before altering buffer state.
        const auto address_result = this->instance_infos_.get_address(frame_index);

        if (!address_result.has_value()) {
            return Err(address_result.error().with_trace("failed to update scene tables"));
        }

        // TODO: This will error if there are more instances than instance_infos_ was initially sized for. This will be
        // resolved later with auto buffer resizing.
        for (uint32_t i = 0; const auto& instance : instances) {
            const InstanceInfo instance_info = {
                .mesh_index = instance.mesh_handle.index,
                .flags = 0, // This doesn't do anything for now.
            };

            if (const auto result = this->instance_infos_.write(frame_index, i, instance_info); !result.has_value()) {
                return Err(result.error().with_trace("failed to update scene tables"));
            }

            i++;
        }

        const float w1_nm = wavelengths[0];
        const float w2_nm = wavelengths[1];
        const float w3_nm = wavelengths[2];

        constexpr float NM_TO_M = 1e-9f;
        const auto w_m = NM_TO_M * math::Vec3(w1_nm, w2_nm, w3_nm);

        // Use Planck's law to calculate 1 AU solar irradiance at specified wavelengths.

        constexpr float SUN_RADIUS = 6.957e8f;            // This is in meters.
        constexpr float SUN_TEMP = 5778.0f;               // This is in Kelvin.
        constexpr float RADIATION_CONSTANT1 = 1.191e-16f; // This is in Watt-square meters per steradian.
        constexpr float RADIATION_CONSTANT2 = 1.439e-2f;  // This is in meter-Kelvins.
        constexpr float ENERGY_CONSTANT = 5.034e24f;      // This is in inverse Joule-meters.

        // This is in Watts * meters^-3 * steradians^-1.
        const math::Vec3 w_radiance
            = RADIATION_CONSTANT1
            / (math::pow(w_m, math::Vec3(5.0f)) * (math::exp(RADIATION_CONSTANT2 / (w_m * SUN_TEMP)) - 1.0f));

        constexpr float AU = 1.496e11f;
        const float sun_solid_angle = std::numbers::pi_v<float> * math::pow(SUN_RADIUS, 2.0f) / math::pow(AU, 2.0f);

        // These are in Watts * meters^-3.
        const math::Vec3 w_irradiance = w_radiance * sun_solid_angle;

        const SceneInfo scene_info = {
            .instances_address = address_result.value(),
            .instance_count = static_cast<uint32_t>(instances.size()),
            .wavelengths = w_m,
            .inv_energy = ENERGY_CONSTANT * w_m,
            .solar_irradiance_au = w_irradiance,
        };

        if (const auto result = this->scene_info_.write(frame_index, 0, scene_info); !result.has_value()) {
            return Err(result.error().with_trace("failed to update scene tables"));
        }

        return {};
    }

    /// Returns the address of the scene info buffer for a frame.
    ///
    /// @param frame_index The current frame index.
    auto get_scene_info_address(const uint32_t frame_index) const -> Result<VkDeviceAddress> {
        return this->scene_info_.get_address(frame_index);
    }

private:
    SceneTables(gpu::vk::BufferRing<InstanceInfo>&& instance_infos, gpu::vk::BufferRing<SceneInfo>&& scene_info) :
        instance_infos_(std::move(instance_infos)), scene_info_(std::move(scene_info)) {
    }

    /// The list of instance info objects.
    gpu::vk::BufferRing<InstanceInfo> instance_infos_;
    /// The list of scene info buffers for each frame in flight.
    gpu::vk::BufferRing<SceneInfo> scene_info_;
};

} // namespace cielim::render::vk
