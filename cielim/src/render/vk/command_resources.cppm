// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The per-frame rendering resources.

module;

#include <cstdint>
#include <string>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:command_resources;

import cielim.error;
import cielim.gpu.vk;
import cielim.helpers;
import cielim.result;

export namespace cielim::render::vk {

/// Groups a list of command pools and command buffers based on number of frames in flight.
class CommandResources {
public:
    // Delete copy constructors.
    CommandResources(const CommandResources&) = delete;
    auto operator=(const CommandResources&) -> CommandResources& = delete;

    // Use default move constructor and delete move assignment.
    CommandResources(CommandResources&&) = default;
    auto operator=(CommandResources&&) -> CommandResources& = delete;

    ~CommandResources() {
        // Destroying a command pool destroys its associated command buffers as well.
        for (const auto& pool : this->command_pools_) {
            if (pool != nullptr) {
                vkDestroyCommandPool(this->vk_device_handle_, pool, nullptr);
            }
        }
    }

    /// Creates various frame resources for rendering.
    ///
    /// @param context The Vulkan context.
    /// @param frames_in_flight The number of frames in flight.
    /// @return A `CommandResources` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context, const uint32_t frames_in_flight) -> Result<CommandResources> {
        CommandResources command_resources;

        command_resources.vk_device_handle_
            = context.get_device(); // This is specifically a non-owning (borrow) handle.

        // Create command pools and command buffers.

        command_resources.command_pools_.resize(frames_in_flight);
        command_resources.command_buffers_.resize(frames_in_flight);

        for (uint32_t i = 0; i < frames_in_flight; i++) {
            VkCommandPoolCreateInfo command_pool_create_info = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .flags = {},
                .queueFamilyIndex = context.get_queue_family(),
            };

            if (const auto result = vkCreateCommandPool(
                    command_resources.vk_device_handle_,
                    &command_pool_create_info,
                    nullptr,
                    &command_resources.command_pools_[i]
                );
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkResourcesError::CommandPoolCreateError),
                        .detail = string_VkResult(result),
                    }
                );
            }

            VkCommandBufferAllocateInfo command_buffer_allocate_info = {
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = command_resources.command_pools_[i],
                .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = 1,
            };

            if (const auto result = vkAllocateCommandBuffers(
                    command_resources.vk_device_handle_,
                    &command_buffer_allocate_info,
                    &command_resources.command_buffers_[i]
                );
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkResourcesError::CommandBufferCreateError),
                        .detail = string_VkResult(result),
                    }
                );
            }
        }

        return command_resources;
    }

    /// Returns the command pool for a frame.
    ///
    /// @param index The frame index.
    auto get_command_pool(const uint32_t index) const -> Result<VkCommandPool> {
        return try_at(this->command_pools_, index);
    }

    /// Returns the command buffer for a frame.
    ///
    /// @param index The frame index.
    auto get_command_buffer(const uint32_t index) const -> Result<VkCommandBuffer> {
        return try_at(this->command_buffers_, index);
    }

private:
    CommandResources() = default;

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;

    /// List of GPU command pools to allocate whose count should equal frames in flight x recording threads.
    std::vector<VkCommandPool> command_pools_;
    /// List of GPU command buffers, one-to-one with command pools for now.
    std::vector<VkCommandBuffer> command_buffers_;
};

} // namespace cielim::render::vk
