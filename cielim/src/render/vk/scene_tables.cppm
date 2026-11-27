// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

/* Purpose: GPU copies of the scene's tables (instances and the scene info that locates them), one per frame in flight.
 */

module;

#include <cstdint>
#include <span>
#include <utility>

#include <volk/volk.h>

export module cielim.render.vk:scene_tables;

import cielim.error;
import cielim.gpu.vk;
import cielim.result;
import cielim.snapshot;
import :elements;

export namespace cielim::render::vk
{

class SceneTables
{
public:
    // Delete copy constructors

    SceneTables(const SceneTables&) = delete;
    auto operator=(const SceneTables&) -> SceneTables& = delete;

    // Use default move constructor, delete move assignment

    SceneTables(SceneTables&&) = default;
    auto operator=(SceneTables&&) -> SceneTables& = delete;

    ~SceneTables() = default;

    /**
     * @brief Creates the scene table.
     * @param context The Vulkan context.
     * @param allocator The VMA allocator.
     * @param frames_in_flight The number of frames in flight.
     * @param init_instance_capacity The initial number of instances the scene tables should hold.
     * @return The scene tables object on success, error code on failure.
     */
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t frames_in_flight,
        const uint32_t init_instance_capacity
    ) -> Result<SceneTables>
    {
        // These flags are needed so that we can fetch buffer contents from shaders with device addresses
        constexpr VkBufferUsageFlags FLAGS
            = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

        auto instance_info_result = gpu::vk::BufferRing<InstanceInfo>::create(
            context, allocator, frames_in_flight, init_instance_capacity, FLAGS
        );

        if (!instance_info_result.has_value())
            return Err(instance_info_result.error().with_trace("failed to create scene tables"));

        auto scene_info_result = gpu::vk::BufferRing<SceneInfo>::create(context, allocator, frames_in_flight, 1, FLAGS);

        if (!scene_info_result.has_value())
            return Err(scene_info_result.error().with_trace("failed to create scene tables"));

        return SceneTables(std::move(instance_info_result).value(), std::move(scene_info_result).value());
    }

    /**
     * @brief Updates the scene tables' info in its buffers from a list of instances.
     * @details This should only be called after waiting on the frame index's frame counter slot.
     * @param instances The list of instances being rendered.
     * @param frame_index The current frame index.
     * @return Void on success, error code on failure.
     */
    auto update(const std::span<const snapshot::Instance> instances, const uint32_t frame_index) const -> Result<void>
    {
        /* TODO: This will error if there are more instances than instance_infos_ was initially size for. This will be
         * resolved later with auto buffer resizing. */
        for (uint32_t i = 0; const auto& instance : instances)
        {
            const InstanceInfo instance_info = {
                .mesh_index = instance.mesh_handle.index,
                .flags = 0, // This doesn't do anything for now
            };

            if (const auto result = this->instance_infos_.write(frame_index, i, instance_info); !result.has_value())
                return Err(result.error().with_trace("failed to update scene tables"));

            i++;
        }

        const auto address_result = this->instance_infos_.get_address(frame_index);

        if (!address_result.has_value())
            return Err(address_result.error().with_trace("failed to update scene tables"));

        const SceneInfo scene_info = {
            .instances_address = address_result.value(),
            .instance_count = static_cast<uint32_t>(instances.size()),
        };

        if (const auto result = this->scene_info_.write(frame_index, 0, scene_info); !result.has_value())
            return Err(result.error().with_trace("failed to update scene tables"));

        return {};
    }

    auto get_scene_info_address(const uint32_t frame_index) const -> Result<VkDeviceAddress>
    { return this->scene_info_.get_address(frame_index); }

private:
    SceneTables(gpu::vk::BufferRing<InstanceInfo>&& instance_infos, gpu::vk::BufferRing<SceneInfo>&& scene_info) :
        instance_infos_(std::move(instance_infos)), scene_info_(std::move(scene_info))
    {
    }

    // The list of instance info objects
    gpu::vk::BufferRing<InstanceInfo> instance_infos_;

    // The list of scene info buffers for each frame in flight
    gpu::vk::BufferRing<SceneInfo> scene_info_;
};

} // namespace cielim::render::vk
