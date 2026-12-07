// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan swapchain.

module;

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:swapchain;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.helpers;
import cielim.platform;
import cielim.result;
import cielim.utils;
import :surface;

export namespace cielim::render::vk {

/// Presents rendered images to the window via its corresponding Vulkan surface object.
///
/// Each window has its own corresponding swapchain.
class Swapchain {
public:
    // Delete copy constructors.
    Swapchain(const Swapchain&) = delete;
    auto operator=(const Swapchain&) -> Swapchain& = delete;

    // Use default move constructor and delete move assignment.
    Swapchain(Swapchain&&) = default;
    auto operator=(Swapchain&&) -> Swapchain& = delete;

    ~Swapchain() {
        this->cleanup();
    }

    /// Creates the swapchain for the Vulkan context and window.
    ///
    /// The swapchain is left empty if the window has a size of 0x0.
    ///
    /// @param context The Vulkan context.
    /// @param surface The surface to which the swapchain is connected.
    /// @param window The window to which the swapchain is connected.
    /// @return A `Swapchain` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context, const Surface& surface, const platform::Window& window)
        -> Result<Swapchain> {
        Swapchain swapchain;

        if (const auto result = swapchain.init(context, surface, window);
            !result.has_value() && result.error().errc != error::VkSwapchainError::NullExtent) {
            return result.propagate();
        }

        return swapchain;
    }

    /// Destroys the swapchain and recreates it.
    ///
    /// Returns an error if the window has a size of 0x0, leaving the swapchain empty until a successful recreate.
    ///
    /// @param context The Vulkan context.
    /// @param surface The surface to which the swapchain is connected.
    /// @param window The window to which the swapchain is connected.
    /// @return Void on success or an error code otherwise.
    auto recreate(const gpu::vk::Context& context, const Surface& surface, const platform::Window& window)
        -> Result<void> {
        // Wait for the device to finish whatever it's doing.
        vkDeviceWaitIdle(this->vk_device_handle_);

        // Destroy everything.
        this->cleanup();

        return this->init(context, surface, window);
    }

    /// Returns the Vulkan swapchain handle.
    [[nodiscard]] auto get_handle() const -> VkSwapchainKHR {
        return this->swapchain_.get();
    }

    /// Returns the size of the swapchain images.
    [[nodiscard]] auto get_extent() const -> VkExtent2D {
        return this->extent_;
    }

    /// Returns the number of images in the swapchain.
    [[nodiscard]] auto get_num_images() const -> uint32_t {
        return this->swapchain_images_.size();
    }

    /// Returns a swapchain image.
    ///
    /// @param index The index of the swapchain image.
    auto get_image(const uint32_t index) const -> Result<VkImage> {
        return try_at(this->swapchain_images_, index);
    }

    /// Returns the image view of a swapchain image.
    ///
    /// @param index The index of the swapchain image.
    auto get_view(const uint32_t index) const -> Result<VkImageView> {
        return try_at(this->swapchain_views_, index);
    }

    /// Returns the format of the swapchain images.
    [[nodiscard]] auto get_format() const -> VkFormat {
        return this->format_;
    }

    /// Returns the color space of the swapchain images.
    [[nodiscard]] auto get_color_space() const -> VkColorSpaceKHR {
        return this->color_space_;
    }

    /// Returns the semaphore signaled when a swapchain image has finished rendering.
    ///
    /// @param index The index of the swapchain image.
    auto get_semaphore(const uint32_t index) const -> Result<VkSemaphore> {
        return try_at(this->image_finished_semaphores_, index);
    }

private:
    // Only constructible through create.
    Swapchain() = default;

    /// Builds the swapchain, gets its images, and creates its views and semaphores.
    ///
    /// This is only called by `create` and `recreate`.
    auto init(const gpu::vk::Context& context, const Surface& surface, const platform::Window& window) -> Result<void> {
        this->vk_device_handle_ = context.get_device(); // This is specifically a non-owning (borrow) handle.

        // Get surface capabilities.

        const VkPhysicalDeviceSurfaceInfo2KHR surface_info = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
            .surface = surface.get_handle(),
        };

        VkSurfaceCapabilities2KHR surface_capabilities2 = {.sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR};

        if (const auto result = vkGetPhysicalDeviceSurfaceCapabilities2KHR(
                context.get_physical_device(), &surface_info, &surface_capabilities2
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::SurfaceCapabilitiesError),
                    .detail = string_VkResult(result),
                }
            );
        }

        const VkSurfaceCapabilitiesKHR& surface_capabilities = surface_capabilities2.surfaceCapabilities;

        if ((surface_capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::MissingImageUsage),
                    .detail = "VK_IMAGE_USAGE_TRANSFER_DST_BIT",
                }
            );
        } else if ((surface_capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::MissingImageUsage),
                    .detail = "VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT",
                }
            );
        }

        // Get surface formats.

        uint32_t surface_format_count = 0;
        vkGetPhysicalDeviceSurfaceFormats2KHR(
            context.get_physical_device(), &surface_info, &surface_format_count, nullptr
        );

        std::vector<VkSurfaceFormat2KHR> surface_formats(
            surface_format_count, VkSurfaceFormat2KHR{.sType = VK_STRUCTURE_TYPE_SURFACE_FORMAT_2_KHR}
        );

        if (const auto result = vkGetPhysicalDeviceSurfaceFormats2KHR(
                context.get_physical_device(), &surface_info, &surface_format_count, surface_formats.data()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::SurfaceFormatsError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Check that the required formats are supported (standard sRGB).

        this->format_ = VK_FORMAT_B8G8R8A8_UNORM;               // Gamma correction is applied manually.
        this->color_space_ = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR; // The color space corresponds to the format.

        bool found_format = false;
        for (const auto& surface_format2 : surface_formats) {
            const auto& [format, color_space] = surface_format2.surfaceFormat;

            if (format == this->format_ && color_space == this->color_space_) {
                found_format = true;
            }
        }

        if (!found_format) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::MissingSurfaceFormats),
                    .detail = "",
                }
            );
        }

        // We'll skip querying present modes and use VK_PRESENT_MODE_FIFO_KHR which is always present.
        VkPresentModeKHR req_present_mode = VK_PRESENT_MODE_FIFO_KHR;

        // Set the size of the swapchain images.

        // Max value indicates the window manager wants us to choose the swapchain image extent explicitly.
        if (surface_capabilities.currentExtent.width == std::numeric_limits<uint32_t>::max()) {
            auto window_size = window.get_size();

            if (!window_size.has_value()) {
                return window_size.propagate();
            }

            this->extent_.width = window_size.value().first;
            this->extent_.height = window_size.value().second;

            this->extent_.width = std::clamp<uint32_t>(
                this->extent_.width,
                surface_capabilities.minImageExtent.width,
                surface_capabilities.maxImageExtent.width
            );

            this->extent_.height = std::clamp<uint32_t>(
                this->extent_.height,
                surface_capabilities.minImageExtent.height,
                surface_capabilities.maxImageExtent.height
            );
        } else {
            this->extent_ = surface_capabilities.currentExtent;
        }

        // Null extent is not a valid swapchain size. This is non-fatal though and should be handled.
        if (this->extent_.width == 0 || this->extent_.height == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::NullExtent),
                    .detail = "",
                }
            );
        }

        // Minimum number of images the swapchain should contain as dictated by the window manager.
        uint32_t min_image_count = surface_capabilities.minImageCount;

        // Don't know how this would happen but might as well check.
        if (surface_capabilities.maxImageCount > 0 && min_image_count > surface_capabilities.maxImageCount) {
            min_image_count = surface_capabilities.maxImageCount;
        }

        // Create the swapchain.

        VkSwapchainCreateInfoKHR swapchain_create_info = {
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = surface.get_handle(),
            .minImageCount = min_image_count,
            .imageFormat = this->format_,
            .imageColorSpace = this->color_space_,
            .imageExtent = this->extent_,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = req_present_mode,
        };

        if (const auto result
            = vkCreateSwapchainKHR(this->vk_device_handle_, &swapchain_create_info, nullptr, this->swapchain_.put());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::SwapchainCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Get all of the images from the swapchain and map to our list of VkImages.

        uint32_t image_count = 0;
        vkGetSwapchainImagesKHR(this->vk_device_handle_, this->swapchain_.get(), &image_count, nullptr);

        if (image_count > 0) {
            this->swapchain_images_.resize(image_count);
            this->swapchain_views_.resize(image_count);
        }

        if (const auto result = vkGetSwapchainImagesKHR(
                this->vk_device_handle_, this->swapchain_.get(), &image_count, this->swapchain_images_.data()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::GetImageError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Create an image view for each image in the swapchain.
        //
        // TODO: The views aren't used but could be later for a fullscreen presentation pass (better downscaling, false
        // color, zoom, etc.) or a debug UI.

        VkImageViewCreateInfo view_create_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = this->format_,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
        };

        for (int i = 0; auto& image : this->swapchain_images_) {
            view_create_info.image = image;

            if (const auto result
                = vkCreateImageView(this->vk_device_handle_, &view_create_info, nullptr, &this->swapchain_views_[i]);
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkSwapchainError::ViewCreateError),
                        .detail = string_VkResult(result),
                    }
                );
            }

            i++;
        }

        // Create render finished semaphores.

        constexpr VkSemaphoreCreateInfo BINARY_SEMAPHORE_INFO = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };

        this->image_finished_semaphores_.resize(this->swapchain_images_.size());

        for (auto& semaphore : this->image_finished_semaphores_) {
            if (const auto result
                = vkCreateSemaphore(this->vk_device_handle_, &BINARY_SEMAPHORE_INFO, nullptr, &semaphore);
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkResourcesError::SemaphoreCreateError),
                        .detail = std::string("image finished semaphore: ") + string_VkResult(result),
                    }
                );
            }
        }

        utils::log::info(
            "Created swapchain with extent {}x{}, {} images",
            this->extent_.width,
            this->extent_.height,
            this->swapchain_images_.size()
        );

        return {};
    }

    /// Destroys the swapchain and its views and semaphores.
    auto cleanup() -> void {
        for (const auto& view : this->swapchain_views_) {
            if (view != nullptr) {
                vkDestroyImageView(this->vk_device_handle_, view, nullptr);
            }
        }

        this->swapchain_views_.clear();
        this->swapchain_images_.clear();

        if (this->swapchain_) {
            vkDestroySwapchainKHR(this->vk_device_handle_, this->swapchain_.get(), nullptr);
            this->swapchain_.reset();
        }

        for (const auto& semaphore : image_finished_semaphores_) {
            if (semaphore != nullptr) {
                vkDestroySemaphore(this->vk_device_handle_, semaphore, nullptr);
            }
        }

        image_finished_semaphores_.clear();
    }

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;
    /// Vulkan swapchain.
    UniqueHandle<VkSwapchainKHR> swapchain_;
    /// Size of the swapchain.
    VkExtent2D extent_{};

    /// List of available images in the swapchain.
    std::vector<VkImage> swapchain_images_;
    /// List of views corresponding one-to-one to available images in the swapchain.
    std::vector<VkImageView> swapchain_views_;

    /// Format of the swapchain images.
    VkFormat format_ = VK_FORMAT_MAX_ENUM;
    /// Color space of the swapchain images.
    VkColorSpaceKHR color_space_ = VK_COLOR_SPACE_MAX_ENUM_KHR;

    /// List of semaphores used to signal when a swapchain image has finished rendering and can be presented.
    std::vector<VkSemaphore> image_finished_semaphores_;
};

} // namespace cielim::render::vk
