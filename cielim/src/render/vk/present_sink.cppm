// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The presentation sink.

module;

#include <cstdint>
#include <optional>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:present_sink;

import cielim.error;
import cielim.gpu.vk;
import cielim.helpers;
import cielim.result;
import cielim.utils;
import :swapchain;

export namespace cielim::render::vk {

/// The status outcome of an acquisition or presentation.
///
/// This should be used to determine whether a swapchain needs to be recreated.
enum class PresentStatus : std::uint8_t {
    /// There were no issues.
    Success,
    /// The swapchain to which the frame was to be presented is out of date.
    SwapchainOutOfDate,
    /// The swapchain to which the frame was to be presented is suboptimal.
    SwapchainSubOptimal,
};

/// An image sink that presents a rendered image to a swapchain.
class PresentSink {
public:
    // Delete copy constructors.
    PresentSink(const PresentSink&) = delete;
    auto operator=(const PresentSink&) -> PresentSink& = delete;

    // Use default move constructor and delete move assignment.
    PresentSink(PresentSink&&) = default;
    auto operator=(PresentSink&&) -> PresentSink& = delete;

    ~PresentSink() {
        for (const auto& semaphore : this->acquire_semaphores_) {
            if (semaphore != nullptr) {
                vkDestroySemaphore(this->vk_device_handle_, semaphore, nullptr);
            }
        }
    }

    /// Creates the presentation sink.
    ///
    /// @param context The Vulkan context.
    /// @param swapchain The swapchain to which the presentation sink should send rendered images.
    /// @param triple_buffer Whether rendering should be triple buffered. If not, it will be double buffered.
    /// @return A `PresentSink` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context, const Swapchain& swapchain, const bool triple_buffer)
        -> Result<PresentSink> {
        PresentSink present_sink(swapchain);

        present_sink.vk_device_handle_ = context.get_device(); // This is specifically a non-owning (borrow) handle.

        // Frames in flight are two for double buffering or three for triple buffering.
        const auto frames_in_flight = triple_buffer ? 3 : 2;

        present_sink.acquire_semaphores_.resize(frames_in_flight);

        constexpr VkSemaphoreCreateInfo BINARY_SEMAPHORE_INFO = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };

        for (auto& semaphore : present_sink.acquire_semaphores_) {
            if (const auto result
                = vkCreateSemaphore(present_sink.vk_device_handle_, &BINARY_SEMAPHORE_INFO, nullptr, &semaphore);
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkResourcesError::SemaphoreCreateError),
                        .detail = string_VkResult(result),
                        .trace = "failed to create presentation sink",
                    }
                );
            }
        }

        return present_sink;
    }

    /// Acquire an image from the swapchain.
    ///
    /// @param frame_index The current frame index.
    /// @return A `PresentStatus` on success or an error code otherwise.
    auto acquire_image(const uint32_t frame_index) -> Result<PresentStatus> {
        const auto handle_result = this->swapchain_ref_.get_handle();

        if (!handle_result.has_value()) {
            return Err(handle_result.error().with_trace("failed to acquire image"));
        }

        const VkSwapchainKHR swapchain_handle = handle_result.value();

        const auto acquire_semaphore_result = try_at(this->acquire_semaphores_, frame_index);

        if (!acquire_semaphore_result.has_value()) {
            return Err(acquire_semaphore_result.error().with_trace("failed to acquire image"));
        }

        const VkSemaphore acquire_semaphore = acquire_semaphore_result.value();

        uint32_t temp_image_index;

        // Tell the presentation engine to signal the acquisition semaphore when a swapchain image is ready.
        const auto acquire_result = vkAcquireNextImageKHR(
            this->vk_device_handle_, swapchain_handle, UINT64_MAX, acquire_semaphore, nullptr, &temp_image_index
        );

        auto status = PresentStatus::Success;

        // Give a warning if the swapchain is out of date, and rendering should skip.
        if (acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
            utils::log::warn("Swapchain is out of date on acquire, skipping frame");
            return PresentStatus::SwapchainOutOfDate;
        }
        // Give a warning if the swapchain is suboptimal, but rendering should continue.
        if (acquire_result == VK_SUBOPTIMAL_KHR) {
            utils::log::warn("Swapchain is suboptimal on acquire");
            status = PresentStatus::SwapchainSubOptimal;
        }
        // Return an error otherwise.
        else if (acquire_result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::AcquireImageError),
                    .detail = string_VkResult(acquire_result),
                    .trace = "failed to acquire image",
                }
            );
        }

        // Only set image index after acquisition has succeeded.
        this->image_index_.emplace(temp_image_index);

        return status;
    }

    /// Presents an image to the swapchain.
    ///
    /// This must be called after `acquire_image` or else it may attempt to present an unavailable swapchain image.
    ///
    /// @param context The Vulkan context.
    /// @return A `PresentStatus` on success or an error code otherwise.
    auto present_to_swapchain(const gpu::vk::Context& context) -> Result<PresentStatus> {
        if (!this->image_index_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain image has not been acquired",
                    .trace = "failed to present image",
                }
            );
        }

        const auto handle_result = this->swapchain_ref_.get_handle();

        if (!handle_result.has_value()) {
            return Err(handle_result.error().with_trace("failed to present image"));
        }

        const VkSwapchainKHR swapchain_handle = handle_result.value();

        const auto render_finished_semaphore_result = this->swapchain_ref_.get_semaphore(this->image_index_.value());

        if (!render_finished_semaphore_result.has_value()) {
            return Err(render_finished_semaphore_result.error().with_trace("failed to present image"));
        }

        VkSemaphore render_finished_semaphore = render_finished_semaphore_result.value();

        const VkPresentInfoKHR present_info = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &render_finished_semaphore, // Presentation has to wait until rendering is done.
            .swapchainCount = 1,
            .pSwapchains = &swapchain_handle,
            .pImageIndices = &this->image_index_.value(),
        };

        const auto present_result = vkQueuePresentKHR(context.get_queue(), &present_info);

        // Reset image index so that it cannot be used again for presentation until re-acquired first.
        this->image_index_.reset();

        // Give a warning if the swapchain is out of date.
        if (present_result == VK_ERROR_OUT_OF_DATE_KHR) {
            utils::log::warn("Swapchain is out of date on present");
            return PresentStatus::SwapchainOutOfDate;
        }
        // Give a warning if the swapchain is suboptimal.
        if (present_result == VK_SUBOPTIMAL_KHR) {
            utils::log::warn("Swapchain is suboptimal on present");
            return PresentStatus::SwapchainSubOptimal;
        }
        // Return an error otherwise.
        if (present_result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkRenderError::QueuePresentError),
                    .detail = string_VkResult(present_result),
                    .trace = "failed to present image",
                }
            );
        }

        return PresentStatus::Success;
    }

    /// Returns info for semaphores that should be waited on during rendering.
    ///
    /// @param frame_index The current frame index.
    auto get_wait_info(const uint32_t frame_index) const -> Result<VkSemaphoreSubmitInfo> {
        const auto acquire_semaphore_result = try_at(acquire_semaphores_, frame_index);

        if (!acquire_semaphore_result.has_value()) {
            return Err(acquire_semaphore_result.error().with_trace("failed to get wait semaphore info"));
        }

        const VkSemaphore acquire_semaphore = acquire_semaphore_result.value();

        return VkSemaphoreSubmitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = acquire_semaphore,
            // The transfer to the swapchain image must wait until image acquisition has been completed and signaled.
            .stageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        };
    }

    /// Returns info for semaphores that should be signaled during rendering.
    auto get_signal_info() const -> Result<VkSemaphoreSubmitInfo> {
        if (!this->image_index_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain image has not been acquired",
                    .trace = "failed to get signal semaphore info",
                }
            );
        }

        const auto render_finished_semaphore_result = this->swapchain_ref_.get_semaphore(this->image_index_.value());

        if (!render_finished_semaphore_result.has_value()) {
            return Err(render_finished_semaphore_result.error().with_trace("failed to get signal semaphore info"));
        }

        const VkSemaphore render_finished_semaphore = render_finished_semaphore_result.value();

        return VkSemaphoreSubmitInfo{
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = render_finished_semaphore,
            // The semaphore should be triggered when rendering has fully completed.
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        };
    }

    /// Returns the destination image of the sink.
    auto get_dest_image() const -> Result<VkImage> {
        if (!this->image_index_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain image has not been acquired",
                    .trace = "failed to get sink destination image",
                }
            );
        }
        return this->swapchain_ref_.get_image(this->image_index_.value());
    }

    /// Returns the 2D extent of the destination image of the sink.
    auto get_dest_extent() const -> Result<VkExtent2D> {
        return this->swapchain_ref_.get_extent();
    }

    /// Returns whether the sink is available.
    [[nodiscard]] auto is_available() const -> bool {
        return !this->swapchain_ref_.is_empty();
    }

private:
    explicit PresentSink(const Swapchain& swapchain) : swapchain_ref_(swapchain) {
    }

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;
    /// Non-owning borrow of a swapchain object.
    ///
    /// The swapchain must outlive the sink and must not move or else this will dangle.
    const Swapchain& swapchain_ref_;

    /// List of semaphores used that signal when a swapchain image can be rendered to.
    ///
    /// There is one semaphore per frame in flight.
    std::vector<VkSemaphore> acquire_semaphores_;
    /// The index of the currently available swapchain image.
    std::optional<uint32_t> image_index_;
};

} // namespace cielim::render::vk
