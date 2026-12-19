// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan swapchain.

module;

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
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

export namespace cielim::render::vk {

/// Owns and manages a window's surface and swapchain to which images are presented.
class Swapchain {
public:
    // Delete copy constructors.
    Swapchain(const Swapchain&) = delete;
    auto operator=(const Swapchain&) -> Swapchain& = delete;

    // Use default move constructor and delete move assignment.
    Swapchain(Swapchain&&) = default;
    auto operator=(Swapchain&&) -> Swapchain& = delete;

    ~Swapchain() {
        this->resources_.reset();
        if (this->surface_) {
            vkDestroySurfaceKHR(this->vk_instance_handle_, this->surface_.get(), nullptr);
        }
    }

    /// Creates the swapchain for the Vulkan context and window.
    ///
    /// The swapchain is left empty if the window has a size of 0x0.
    ///
    /// @param context The Vulkan context.
    /// @param window The window to which the swapchain is connected.
    /// @return A `Swapchain` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context, const platform::Window& window) -> Result<Swapchain> {
        Swapchain swapchain;

        swapchain.vk_instance_handle_ = context.get_instance(); // This is specifically a non-owning (borrow) handle.

        // Create the surface corresponding to the swapchain.
        if (const auto result = window.vk_create_surface(swapchain.vk_instance_handle_, swapchain.surface_.put());
            !result.has_value()) {
            return result.propagate();
        }

        // Check that the device supports presentation to the window's surface.
        VkBool32 surface_supported = VK_FALSE;
        if (const auto result = vkGetPhysicalDeviceSurfaceSupportKHR(
                context.get_physical_device(), context.get_queue_family(), swapchain.surface_.get(), &surface_supported
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::SurfaceSupportError),
                    .detail = string_VkResult(result),
                }
            );
        }
        if (surface_supported == VK_FALSE) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::SurfaceUnsupported),
                    .detail = "",
                }
            );
        }

        auto build_result = swapchain.build(context, window);

        if (!build_result.has_value()) {
            return build_result.propagate();
        }

        auto resources_opt = std::move(build_result).value();

        // Leave the swapchain empty if it could not be created with a valid extent.
        if (!resources_opt.has_value()) {
            utils::log::info("Created empty swapchain");
            return swapchain;
        }

        auto resources = std::move(resources_opt).value();

        swapchain.resources_.emplace(std::move(resources));

        utils::log::info(
            "Created swapchain with extent {}x{}, {} images",
            swapchain.resources_.value().extent.width,
            swapchain.resources_.value().extent.height,
            swapchain.resources_.value().images.size()
        );

        return swapchain;
    }

    /// Recreates the swapchain and destroys the old one.
    ///
    /// The swapchain is left empty if the window has a size of 0x0.
    ///
    /// @param context The Vulkan context.
    /// @param window The window to which the swapchain is connected.
    /// @return Void on success or an error code otherwise.
    auto recreate(const gpu::vk::Context& context, const platform::Window& window) -> Result<void> {
        auto build_result = this->build(context, window);

        if (!build_result.has_value()) {
            return build_result.propagate();
        }

        auto resources_opt = std::move(build_result).value();

        // Wait for the device to finish whatever it's doing if the previous swapchain was not empty.
        if (this->resources_.has_value()) {
            vkDeviceWaitIdle(context.get_device());
        }

        // Empty the swapchain if it could not be created with a valid extent.
        if (!resources_opt.has_value()) {
            if (this->resources_.has_value()) {
                utils::log::info("Emptied swapchain since window has invalid extent");
            }
            this->resources_.reset();
            return {};
        }

        this->resources_.emplace(std::move(resources_opt).value());

        utils::log::info(
            "Recreated swapchain with extent {}x{}, {} images",
            this->resources_.value().extent.width,
            this->resources_.value().extent.height,
            this->resources_.value().images.size()
        );

        return {};
    }

    /// Returns whether the swapchain is empty in which case it can't be presented to.
    [[nodiscard]] auto is_empty() const -> bool {
        return !this->resources_.has_value();
    }

    /// Returns the Vulkan swapchain handle or an error if the swapchain is empty.
    auto get_handle() const -> Result<VkSwapchainKHR> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain handle",
                }
            );
        }
        return this->resources_.value().handle.get();
    }

    /// Returns the size of the swapchain images or an error if the swapchain is empty.
    auto get_extent() const -> Result<VkExtent2D> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain extent",
                }
            );
        }
        return this->resources_.value().extent;
    }

    /// Returns the number of images in the swapchain or an error if the swapchain is empty.
    auto get_num_images() const -> Result<uint32_t> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain image number",
                }
            );
        }
        return static_cast<uint32_t>(this->resources_.value().images.size());
    }

    /// Returns a swapchain image or an error if the swapchain is empty.
    ///
    /// @param index The index of the swapchain image.
    auto get_image(const uint32_t index) const -> Result<VkImage> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain image",
                }
            );
        }
        const auto result = try_at(this->resources_.value().images, index);
        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to access swapchain image"));
        }
        return result.value();
    }

    /// Returns the image view of a swapchain image or an error if the swapchain is empty.
    ///
    /// @param index The index of the swapchain image.
    auto get_view(const uint32_t index) const -> Result<VkImageView> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain view",
                }
            );
        }
        const auto result = try_at(this->resources_.value().views, index);
        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to access swapchain view"));
        }
        return result.value();
    }

    /// Returns the semaphore signaled when a swapchain image has finished rendering or an error if the swapchain is
    /// empty.
    ///
    /// @param index The index of the swapchain image.
    auto get_semaphore(const uint32_t index) const -> Result<VkSemaphore> {
        if (!this->resources_.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::ResourceAccessError),
                    .detail = "swapchain is empty",
                    .trace = "failed to access swapchain semaphore",
                }
            );
        }
        const auto result = try_at(this->resources_.value().finished_semaphores, index);
        if (!result.has_value()) {
            return Err(result.error().with_trace("failed to access swapchain semaphore"));
        }
        return result.value();
    }

    /// Returns the format of the swapchain images.
    [[nodiscard]] static auto get_format() -> VkFormat {
        return IMAGE_FORMAT;
    }

    /// Returns the color space of the swapchain images.
    [[nodiscard]] static auto get_color_space() -> VkColorSpaceKHR {
        return IMAGE_COLOR_SPACE;
    }

private:
    /// Contains handles and info for the swapchain.
    struct Resources {
        /// Non-owning handle for the Vulkan logical device.
        VkDevice vk_device_handle = nullptr;
        /// Vulkan swapchain.
        UniqueHandle<VkSwapchainKHR> handle;
        /// Size of the swapchain.
        VkExtent2D extent{};
        /// List of available images in the swapchain.
        std::vector<VkImage> images;
        /// List of views corresponding one-to-one to available images in the swapchain.
        std::vector<VkImageView> views;
        /// List of semaphores used to signal when a swapchain image has finished rendering and can be presented.
        std::vector<VkSemaphore> finished_semaphores;

        Resources() = default;

        // Delete copy constructors.
        Resources(const Resources&) = delete;
        auto operator=(const Resources&) -> Resources& = delete;

        // Use default move constructor and delete move assignment.
        Resources(Resources&&) = default;
        auto operator=(Resources&&) -> Resources& = delete;

        ~Resources() {
            for (const auto& semaphore : this->finished_semaphores) {
                if (semaphore != nullptr) {
                    vkDestroySemaphore(this->vk_device_handle, semaphore, nullptr);
                }
            }
            for (const auto& view : this->views) {
                if (view != nullptr) {
                    vkDestroyImageView(this->vk_device_handle, view, nullptr);
                }
            }
            if (this->handle) {
                vkDestroySwapchainKHR(this->vk_device_handle, this->handle.get(), nullptr);
            }
        }
    };

    /// Swapchain images should be linear and normalized since gamma correction is done manually in the post chain.
    static constexpr VkFormat IMAGE_FORMAT = VK_FORMAT_B8G8R8A8_UNORM;
    /// Swapchain images should have standard gamma-corrected sRGB color gamut.
    static constexpr VkColorSpaceKHR IMAGE_COLOR_SPACE = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;

    // Only constructible through the `create` static factory to prevent partial construction.
    Swapchain() = default;

    /// Builds the swapchain, gets its images, and creates its views and semaphores.
    ///
    /// This is only called by `create` and `recreate`.
    auto build(const gpu::vk::Context& context, const platform::Window& window) const
        -> Result<std::optional<Resources>> {
        Resources resources;

        resources.vk_device_handle = context.get_device(); // This is specifically a non-owning (borrow) handle.

        auto capabilities_result = this->get_surface_capabilities(context);

        if (!capabilities_result.has_value()) {
            return capabilities_result.propagate();
        }

        const auto capabilities = std::move(capabilities_result).value();

        // Check that the surface supports required usages.
        if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::MissingImageUsage),
                    .detail = "VK_IMAGE_USAGE_TRANSFER_DST_BIT",
                }
            );
        }
        if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::MissingImageUsage),
                    .detail = "VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT",
                }
            );
        }

        const auto max_im_count = capabilities.maxImageCount;
        // The maximum number of swapchain images supported by the surface.
        const uint32_t max_images = max_im_count == 0 ? std::numeric_limits<uint32_t>::max() : max_im_count;
        // One more than the minimum images allowed by the window compositor. This is done to allow for rendering while
        // the compositor is holding the others for presentation. TODO: Add low-latency setting that's just the minimum.
        const uint32_t num_images = std::max(1u, std::min(capabilities.minImageCount + 1, max_images));

        // Check that the format and color space are supported by the surface.
        if (const auto result = this->check_formats(context); !result.has_value()) {
            return result.propagate();
        }

        // Set the size of the swapchain images.
        //
        // The swapchain image extent typically comes from the window surface capabilities. If these values are at max,
        // then the window manager wants us to choose the swapchain image extent explicitly. This usually only happens
        // on Wayland.
        if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
            resources.extent = capabilities.currentExtent;
        } else {
            auto window_size = window.get_size();

            if (!window_size.has_value()) {
                return window_size.propagate();
            }

            resources.extent.width = window_size.value().first;
            resources.extent.height = window_size.value().second;

            resources.extent.width = std::clamp<uint32_t>(
                resources.extent.width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width
            );

            resources.extent.height = std::clamp<uint32_t>(
                resources.extent.height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height
            );
        }

        // Null extent is not a valid swapchain size. This is non-fatal though and should be handled.
        if (resources.extent.width == 0 || resources.extent.height == 0) {
            return std::nullopt;
        }

        // We'll skip querying present modes and use VK_PRESENT_MODE_FIFO_KHR which is always present.
        //
        // TODO: Add optional support for other presentation modes.
        VkPresentModeKHR req_present_mode = VK_PRESENT_MODE_FIFO_KHR;

        // Create the swapchain.

        VkSwapchainCreateInfoKHR swapchain_create_info = {
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = this->surface_.get(),
            .minImageCount = num_images,
            .imageFormat = IMAGE_FORMAT,
            .imageColorSpace = IMAGE_COLOR_SPACE,
            .imageExtent = resources.extent,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
            .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = req_present_mode,
            .oldSwapchain = this->resources_.has_value() ? this->resources_.value().handle.get() : nullptr,
        };

        if (const auto result
            = vkCreateSwapchainKHR(resources.vk_device_handle, &swapchain_create_info, nullptr, resources.handle.put());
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
        vkGetSwapchainImagesKHR(resources.vk_device_handle, resources.handle.get(), &image_count, nullptr);

        if (image_count > 0) {
            resources.images.resize(image_count);
            resources.views.resize(image_count);
        } else {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::GetImageError),
                    .detail = "swapchain doesn't have any images",
                }
            );
        }

        if (const auto result = vkGetSwapchainImagesKHR(
                resources.vk_device_handle, resources.handle.get(), &image_count, resources.images.data()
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
        // TODO: The views aren't used but could be later for a fullscreen presentation pass or a debug UI.

        VkImageViewCreateInfo view_create_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = IMAGE_FORMAT,
            .subresourceRange = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1},
        };

        for (int i = 0; auto& image : resources.images) {
            view_create_info.image = image;

            if (const auto result
                = vkCreateImageView(resources.vk_device_handle, &view_create_info, nullptr, &resources.views[i]);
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

        // Create the render finished semaphores for each swapchain image.

        constexpr VkSemaphoreCreateInfo BINARY_SEMAPHORE_INFO = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        };

        resources.finished_semaphores.resize(resources.images.size());

        for (auto& semaphore : resources.finished_semaphores) {
            if (const auto result
                = vkCreateSemaphore(resources.vk_device_handle, &BINARY_SEMAPHORE_INFO, nullptr, &semaphore);
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkResourcesError::SemaphoreCreateError),
                        .detail = std::string("image finished semaphore: ") + string_VkResult(result),
                    }
                );
            }
        }

        return resources;
    }

    /// Gets the capabilities of the window surface.
    auto get_surface_capabilities(const gpu::vk::Context& context) const -> Result<VkSurfaceCapabilitiesKHR> {
        const VkPhysicalDeviceSurfaceInfo2KHR surface_info = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
            .surface = this->surface_.get(),
        };

        VkSurfaceCapabilities2KHR surface_capabilities2 = {
            .sType = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
            .surfaceCapabilities = {
                .currentTransform = VK_SURFACE_TRANSFORM_FLAG_BITS_MAX_ENUM_KHR,
            },
        };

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

        return surface_capabilities2.surfaceCapabilities;
    }

    /// Checks that the surface supports the required formats.
    auto check_formats(const gpu::vk::Context& context) const -> Result<void> {
        const VkPhysicalDeviceSurfaceInfo2KHR surface_info = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
            .surface = this->surface_.get(),
        };

        // Get the supported surface formats.

        uint32_t surface_format_count = 0;
        vkGetPhysicalDeviceSurfaceFormats2KHR(
            context.get_physical_device(), &surface_info, &surface_format_count, nullptr
        );

        std::vector surface_formats(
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

        // Check that the required formats are supported.

        bool found_format = false;
        for (const auto& surface_format2 : surface_formats) {
            const auto& [format, color_space] = surface_format2.surfaceFormat;

            if (format == IMAGE_FORMAT && color_space == IMAGE_COLOR_SPACE) {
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

        return {};
    }

    /// Non-owning handle for the Vulkan instance.
    VkInstance vk_instance_handle_ = nullptr;

    /// Vulkan surface corresponding to the window this was created for.
    UniqueHandle<VkSurfaceKHR> surface_;
    /// The swapchain resources.
    std::optional<Resources> resources_;
};

} // namespace cielim::render::vk
