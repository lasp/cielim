// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The render target.

module;

#include <cstdint>
#include <optional>
#include <utility>

#include <volk/volk.h>

export module cielim.render.vk:render_target;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.result;

export namespace cielim::render::vk {

/// Holds the images needed for rendering including the radiance images, depth buffer, and output image.
///
/// Two radiance images are required for image ping-pong in the post-processing chain.
class RenderTarget {
public:
    // Delete copy constructors.
    RenderTarget(const RenderTarget&) = delete;
    auto operator=(const RenderTarget&) -> RenderTarget& = delete;

    // Use default move constructor and delete move assignment.
    RenderTarget(RenderTarget&&) = default;
    auto operator=(RenderTarget&&) -> RenderTarget& = delete;

    ~RenderTarget() = default;

    /// The format of the depth buffer.
    static constexpr VkFormat DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
    /// The format of the radiance images.
    static constexpr VkFormat RADIANCE_FORMAT = VK_FORMAT_R32G32B32A32_SFLOAT;
    /// The format of the output image.
    static constexpr VkFormat OUTPUT_FORMAT = VK_FORMAT_R16G16B16A16_UNORM;

    /// Creates the render target.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param width The width of the viewport this render target is for.
    /// @param height The height of the viewport this render target is for.
    /// @return A `RenderTarget` object on success or an error on failure.
    static auto create(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t width,
        const uint32_t height
    ) -> Result<RenderTarget> {
        RenderTarget render_target;

        if (const auto result = render_target.build(context, allocator, width, height); !result.has_value()) {
            return result.propagate();
        }

        return render_target;
    }

    /// Recreates the render target's images with a new extent.
    ///
    /// Waits for the device to go idle before the old images are destroyed.
    ///
    /// On failure, the render target is left unchanged.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param width The width of the viewport this render target is for.
    /// @param height The height of the viewport this render target is for.
    /// @return Void on success or an error on failure.
    auto recreate(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t width,
        const uint32_t height
    ) -> Result<void> {
        // Wait for the GPU to be finished with the current images before they are destroyed.
        vkDeviceWaitIdle(context.get_device());

        if (const auto result = this->build(context, allocator, width, height); !result.has_value()) {
            return Err(result.error().with_trace("failed to recreate render target"));
        }

        return {};
    }

    /// Returns the extent of the images.
    [[nodiscard]] auto get_extent() const -> VkExtent2D {
        return this->extent_;
    }

    /// Returns a constant reference to the depth buffer.
    [[nodiscard]] auto get_depth_ref() const -> const gpu::vk::Image& {
        return this->depth_buffer_.value();
    }

    /// Returns a constant reference to the first radiance image.
    [[nodiscard]] auto get_radiance1_ref() const -> const gpu::vk::Image& {
        return this->radiance_1_.value();
    }

    /// Returns a constant reference to the second radiance image.
    [[nodiscard]] auto get_radiance2_ref() const -> const gpu::vk::Image& {
        return this->radiance_2_.value();
    }

    /// Returns a constant reference to the output image.
    [[nodiscard]] auto get_output_ref() const -> const gpu::vk::Image& {
        return this->output_.value();
    }

private:
    RenderTarget() = default;

    /// Builds the images for the render target.
    ///
    /// This is only called by `create` and `recreate`.
    auto build(
        const gpu::vk::Context& context,
        const gpu::vk::Allocator& allocator,
        const uint32_t width,
        const uint32_t height
    ) -> Result<void> {
        // Every image should have the same extent, and depth is always 1 for 2D images.
        const VkExtent3D image_extent = {.width = width, .height = height, .depth = 1};

        auto depth_result = gpu::vk::Image::create(
            context,
            allocator,
            DEPTH_FORMAT,
            image_extent,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT
        );

        if (!depth_result.has_value()) {
            return Err(depth_result.error().with_trace("failed to build render target"));
        }

        auto radiance_1_result = gpu::vk::Image::create(
            context,
            allocator,
            RADIANCE_FORMAT,
            image_extent,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        if (!radiance_1_result.has_value()) {
            return Err(radiance_1_result.error().with_trace("failed to build render target"));
        }

        auto radiance_2_result = gpu::vk::Image::create(
            context,
            allocator,
            RADIANCE_FORMAT,
            image_extent,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        if (!radiance_2_result.has_value()) {
            return Err(radiance_2_result.error().with_trace("failed to build render target"));
        }

        auto output_result = gpu::vk::Image::create(
            context,
            allocator,
            OUTPUT_FORMAT,
            image_extent,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        if (!output_result.has_value()) {
            return Err(output_result.error().with_trace("failed to build render target"));
        }

        // Replace the old images with the new ones.
        this->extent_ = {.width = width, .height = height};
        this->depth_buffer_.emplace(std::move(depth_result).value());
        this->radiance_1_.emplace(std::move(radiance_1_result).value());
        this->radiance_2_.emplace(std::move(radiance_2_result).value());
        this->output_.emplace(std::move(output_result).value());

        return {};
    }

    /// The viewport extent.
    VkExtent2D extent_ = {.width = 0, .height = 0};

    // The images are optional so they can be reconstructed in place, they never hold a null value.

    /// The depth buffer image.
    std::optional<gpu::vk::Image> depth_buffer_;
    /// The first radiance image.
    std::optional<gpu::vk::Image> radiance_1_;
    /// The second radiance image.
    std::optional<gpu::vk::Image> radiance_2_;
    /// The output image.
    std::optional<gpu::vk::Image> output_;
};

} // namespace cielim::render::vk
