// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The frame counter.

module;

#include <cstdint>
#include <string>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:frame_counter;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.result;

export namespace cielim::render::vk {

/// Tracks GPU frame-completion pacing for one output stream via a timeline semaphore.
///
/// It should be used to find out when it is safe to reuse a GPU resource.
class FrameCounter {
public:
    // Delete copy constructors.
    FrameCounter(const FrameCounter&) = delete;
    auto operator=(const FrameCounter&) -> FrameCounter& = delete;

    // Use default move constructor and delete move assignment.
    FrameCounter(FrameCounter&&) = default;
    auto operator=(FrameCounter&&) -> FrameCounter& = delete;

    ~FrameCounter() {
        if (this->timeline_semaphore_) {
            vkDestroySemaphore(this->vk_device_handle_, this->timeline_semaphore_.get(), nullptr);
        }
    }

    /// Creates the frame counter.
    ///
    /// @param context The Vulkan context.
    /// @return A `FrameCounter` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context) -> Result<FrameCounter> {
        FrameCounter frame_counter;

        frame_counter.vk_device_handle_ = context.get_device(); // This is specifically a non-owning (borrow) handle.

        VkSemaphoreTypeCreateInfo timeline_semaphore_type_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
            .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
            .initialValue = 0,
        };

        const VkSemaphoreCreateInfo timeline_semaphore_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
            .pNext = &timeline_semaphore_type_info,
        };

        if (const auto result = vkCreateSemaphore(
                frame_counter.vk_device_handle_,
                &timeline_semaphore_info,
                nullptr,
                frame_counter.timeline_semaphore_.put()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::SemaphoreCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        return frame_counter;
    }

    /// Waits on the current thread for the nth frame to finish on the GPU.
    ///
    /// Frame counting starts at 0, so if one wants to wait on the first frame drawn, `frame_number` should be zero.
    ///
    /// Does nothing if the nth frame has not been drawn yet.
    ///
    /// @param frame_number The nth frame to wait on.
    /// @return Void on success or an error code otherwise.
    auto wait_for_frame(const uint64_t frame_number) const -> Result<void> {
        if (!this->timeline_semaphore_) {
            return {}; // The timeline semaphore is null and can't be waited on.
        }
        if (this->frame_counter_ <= frame_number) {
            return {}; // The frame has yet to be drawn.
        }

        VkSemaphore timeline_semaphore_handle = this->timeline_semaphore_.get();

        // Each frame signals its number + 1, so for example: frame 0 signals value 1, frame 1 signals value 2, etc.
        uint64_t wait_value = frame_number + 1;

        const VkSemaphoreWaitInfo wait_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
            .semaphoreCount = 1,
            .pSemaphores = &timeline_semaphore_handle,
            .pValues = &wait_value,
        };

        if (const auto result = vkWaitSemaphores(this->vk_device_handle_, &wait_info, UINT64_MAX);
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::SemaphoreWaitError),
                    .detail = string_VkResult(result),
                }
            );
        }

        return {};
    }

    /// Waits for the value signaled by the frame `pool_size` slots back.
    ///
    /// Does nothing if fewer than `pool_size` frames have been submitted.
    ///
    /// @param pool_size The number of slots in the resource pool asking to reuse a slot.
    /// @return Void on success or an error code otherwise.
    auto wait_for_slot(const uint32_t pool_size) const -> Result<void> {
        if (this->frame_counter_ < pool_size) {
            return {}; // Nothing has used this slot yet.
        }
        return this->wait_for_frame(this->frame_counter_ - pool_size);
    }

    /// Waits for every submitted frame to finish on the GPU.
    ///
    /// @return Void on success or an error code otherwise.
    auto wait_for_all() const -> Result<void> {
        // The current frame counter is the most recent submitted value, so we just need to wait on that.
        return this->wait_for_slot(1);
    }

    /// Returns the slot index into a resource pool with `pool_size` slots for the current frame.
    ///
    /// Calculated as `counter % pool_size`.
    ///
    /// @param pool_size The number of slots in the resource pool.
    [[nodiscard]] auto get_current_index(const uint32_t pool_size) const -> uint32_t {
        return static_cast<uint32_t>(this->frame_counter_ % pool_size);
    }

    /// Returns submit info that signals the timeline semaphore.
    ///
    /// The nth frame will signal the nth + 1 value of the timeline semaphore.
    ///
    /// @param stage_mask The pipeline stages at which the semaphore is signaled.
    [[nodiscard]] auto get_signal_info(const VkPipelineStageFlags2 stage_mask) const -> VkSemaphoreSubmitInfo {
        return VkSemaphoreSubmitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = this->timeline_semaphore_.get(),
            .value = this->frame_counter_ + 1,
            .stageMask = stage_mask,
        };
    }

    /// Increments the counter.
    ///
    /// This should only be called after the frame's commands have been submitted.
    auto increment() -> void {
        this->frame_counter_++;
    }

private:
    FrameCounter() = default;

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;

    /// Monotonically increasing counter.
    uint64_t frame_counter_ = 0;
    /// Timeline semaphore corresponding to the counter to be signaled once per frame after command submission.
    UniqueHandle<VkSemaphore> timeline_semaphore_;
};

} // namespace cielim::render::vk
