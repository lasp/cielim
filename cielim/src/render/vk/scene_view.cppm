// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The scene view.

module;

#include <cstdint>
#include <numbers>
#include <span>
#include <utility>

#include <volk/volk.h>

export module cielim.render.vk:scene_view;

import cielim.error;
import cielim.gpu.vk;
import cielim.math;
import cielim.result;
import cielim.snapshot;
import :elements;

export namespace cielim::render::vk {

/// Views an active scene and is used to render its view to a render target every frame.
class SceneView {
public:
    // Delete copy constructors.
    SceneView(const SceneView&) = delete;
    auto operator=(const SceneView&) -> SceneView& = delete;

    // Use default move constructor and delete move assignment.
    SceneView(SceneView&&) = default;
    auto operator=(SceneView&&) -> SceneView& = delete;

    ~SceneView() = default;

    /// Creates the scene view.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param frames_in_flight The number of frames in flight.
    /// @param init_instance_capacity The initial number of instances the view should hold.
    /// @return A `SceneView` object on success or an error on failure.
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t frames_in_flight,
        const uint32_t init_instance_capacity
    ) -> Result<SceneView> {
        // These flags are needed so that we can fetch buffer contents from shaders with device addresses.
        constexpr VkBufferUsageFlags FLAGS
            = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        auto instance_transform_result = gpu::vk::BufferRing<InstanceTransform>::create(
            context, allocator, frames_in_flight, init_instance_capacity, FLAGS
        );

        if (!instance_transform_result.has_value()) {
            return Err(instance_transform_result.error().with_trace("failed to create scene view"));
        }

        auto view_info_result = gpu::vk::BufferRing<ViewInfo>::create(context, allocator, frames_in_flight, 1, FLAGS);

        if (!view_info_result.has_value()) {
            return Err(view_info_result.error().with_trace("failed to create scene view"));
        }

        return SceneView(std::move(instance_transform_result).value(), std::move(view_info_result).value());
    }

    /// Updates the view's info in its buffers from a list of instances and a camera.
    ///
    /// This should only be called after waiting on the frame index's frame counter slot.
    ///
    /// @param frame_index The current frame index.
    /// @param instances The list of instances this view should render.
    /// @param camera The camera from which to update.
    /// @param sun_pos The position of the sun in the scene inertial frame.
    /// @return Void on success or an error code otherwise.
    auto update(
        const uint32_t frame_index,
        const std::span<const snapshot::Instance> instances,
        const snapshot::Camera& camera,
        const math::DVec3& sun_pos
    ) const -> Result<void> {
        // Check this first to immediately catch out of bounds error before altering buffer state.
        const auto address_result = this->instance_transforms_.get_address(frame_index);

        if (!address_result.has_value()) {
            return Err(address_result.error().with_trace("failed to update scene view"));
        }

        // TODO: This will error if there are more instances than instance_transforms_ was initially sized for. This
        // will be resolved later with auto buffer resizing.
        for (uint32_t i = 0; const auto& instance : instances) {
            const auto t_mat = math::translate(math::Mat4(1.0f), camera.get_relative_position(instance.position));
            const auto r_mat = math::mat4_cast(instance.orientation);
            const auto s_mat = math::scale(math::Mat4(1.0f), instance.scale);

            const math::Mat4 model_matrix = t_mat * r_mat * s_mat;

            const InstanceTransform instance_transform = {
                .object_to_world = math::Mat3x4(model_matrix),
                .world_to_object = math::Mat3x4(math::inverse(model_matrix)),
            };

            if (const auto result = this->instance_transforms_.write(frame_index, i, instance_transform);
                !result.has_value()) {
                return Err(result.error().with_trace("failed to update scene view"));
            }

            i++;
        }

        const auto [res_width, res_height] = camera.get_resolution();
        const auto [fov_x, fov_y] = camera.get_fov();

        const float pixel_width
            = 2.0f * camera.optics_.focal_length * math::tan(fov_x / 2.0f) / static_cast<float>(res_width);
        const float pixel_height
            = 2.0f * camera.optics_.focal_length * math::tan(fov_y / 2.0f) / static_cast<float>(res_height);
        const float pixel_area = pixel_width * pixel_height;

        const float aperture_area = std::numbers::pi_v<float> * math::pow(camera.optics_.aperture_radius, 2.0f);
        const float etendue = pixel_area * aperture_area / math::pow(camera.optics_.focal_length, 2.0f);

        const ViewInfo view_info = {
            .instance_transforms_address = address_result.value(),
            .camera_info = {
                .exposure_time = camera.optics_.exposure_time,
                .transmission = camera.optics_.transmission,
                .geometric_etendue = etendue,
                .qe_matrix = camera.optics_.qe_matrix,
                .correction_factor = camera.optics_.correction_factor,
                .inv_full_well_capacity = 1.0f / static_cast<float>(camera.optics_.full_well_capacity),
                .inv_gamma = 1.0f / camera.optics_.gamma,
            },
            .view_projection = camera.get_projection_matrix() * camera.get_view_rotation_matrix(),
            .sun_position = camera.get_relative_position(sun_pos),
        };

        if (const auto result = this->view_info_.write(frame_index, 0, view_info); !result.has_value()) {
            return Err(result.error().with_trace("failed to update scene view"));
        }

        return {};
    }

    /// Returns the address of the view info buffer for a frame.
    ///
    /// @param frame_index The current frame index.
    auto get_view_info_address(const uint32_t frame_index) const -> Result<VkDeviceAddress> {
        return this->view_info_.get_address(frame_index);
    }

private:
    SceneView(gpu::vk::BufferRing<InstanceTransform>&& instance_transforms, gpu::vk::BufferRing<ViewInfo>&& view_info) :
        instance_transforms_(std::move(instance_transforms)), view_info_(std::move(view_info)) {
    }

    /// The list of instance transform matrices.
    gpu::vk::BufferRing<InstanceTransform> instance_transforms_;
    /// The list of view info buffers for each frame in flight.
    gpu::vk::BufferRing<ViewInfo> view_info_;
};

} // namespace cielim::render::vk
