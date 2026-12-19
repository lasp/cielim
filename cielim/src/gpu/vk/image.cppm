// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The VMA-allocated image.

module;

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

#include <vma/vk_mem_alloc.h>

export module cielim.gpu.vk:image;

import cielim.error;
import cielim.handle;
import cielim.result;
import :allocator;
import :context;

export namespace cielim::gpu::vk {

/// The GPU usage state of an image.
struct ImageState {
    /// The layout of the image.
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    /// The pipeline stages using the image.
    VkPipelineStageFlags2 stages = VK_PIPELINE_STAGE_2_NONE;
    /// How the pipeline stages are accessing the image.
    VkAccessFlags2 access = VK_ACCESS_2_NONE;
};

/// An image allocated through VMA.
class Image {
public:
    // Delete copy constructors.
    Image(const Image&) = delete;
    auto operator=(const Image&) -> Image& = delete;

    // Use default move constructor and delete move assignment.
    Image(Image&&) = default;
    auto operator=(Image&&) -> Image& = delete;

    ~Image() {
        if (this->image_view_) {
            vkDestroyImageView(this->vk_device_handle_, this->image_view_.get(), nullptr);
        }
        if (this->image_) {
            vmaDestroyImage(this->vma_allocator_handle_, this->image_.get(), this->allocation_.get());
        }
    }

    /// Creates the image and allocates its memory.
    ///
    /// @param context The Vulkan context.
    /// @param allocator The VMA allocator.
    /// @param format The format that the image should take.
    /// @param extent The width, height, and depth of the image.
    /// @param usage_flags The intended use(s) of the image.
    /// @param aspect_flags The type of data in the image.
    /// @param mip_levels The number of mip levels for the image.
    /// @param alloc_flags Memory allocation flags.
    /// @param memory_usage Intended memory usage for the buffer which determines the memory type.
    /// @return An 'Image' object on success or an error on failure.
    static auto create(
        const Context& context,
        const Allocator& allocator,
        const VkFormat format,
        const VkExtent3D& extent,
        const VkImageUsageFlags usage_flags,
        const VkImageAspectFlags aspect_flags,
        const uint32_t mip_levels = 1,
        const VmaAllocationCreateFlags alloc_flags = {},
        const VmaMemoryUsage memory_usage = VMA_MEMORY_USAGE_AUTO
    ) -> Result<Image> {
        Image image;

        image.vk_device_handle_ = context.get_device();
        image.vma_allocator_handle_ = allocator.get_handle();

        if (mip_levels < 1) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkImageError::InvalidMipCount),
                    .detail = "mip count must be greater than or equal to 1",
                }
            );
        }

        image.format_ = format;
        image.extent_ = extent;
        image.usage_flags_ = usage_flags;
        image.aspect_flags_ = aspect_flags;
        image.mip_levels_ = mip_levels;

        const VkImageCreateInfo image_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType = VK_IMAGE_TYPE_2D,
            .format = format,
            .extent = extent,
            .mipLevels = mip_levels,
            .arrayLayers = 1,
            .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL,
            .usage = usage_flags,
            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        };

        const VmaAllocationCreateInfo allocation_create_info = {
            .flags = alloc_flags,
            .usage = memory_usage,
        };

        if (const auto result = vmaCreateImage(
                image.vma_allocator_handle_,
                &image_info,
                &allocation_create_info,
                image.image_.put(),
                image.allocation_.put(),
                nullptr
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkImageError::ImageCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        const VkImageViewCreateInfo view_info = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
            .image = image.image_.get(),
            .viewType = VK_IMAGE_VIEW_TYPE_2D,
            .format = format,
            .subresourceRange = {
                .aspectMask = aspect_flags,
                .baseMipLevel = 0,
                .levelCount = mip_levels,
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };

        if (const auto result
            = vkCreateImageView(image.vk_device_handle_, &view_info, nullptr, image.image_view_.put());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkImageError::ImageViewCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        return image;
    }

    /// Returns the Vulkan image handle.
    [[nodiscard]] auto get_image() const -> VkImage {
        return this->image_.get();
    }

    /// Returns the Vulkan image view handle.
    [[nodiscard]] auto get_view() const -> VkImageView {
        return this->image_view_.get();
    }

    /// Returns the aspect flags of the image.
    [[nodiscard]] auto get_aspect() const -> VkImageAspectFlags {
        return this->aspect_flags_;
    }

    /// The usage state of the image.
    ImageState state_;

private:
    Image() = default;

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;
    /// Non-owning handle for the VMA allocator.
    VmaAllocator vma_allocator_handle_ = nullptr;

    /// The image object.
    UniqueHandle<VkImage> image_;
    /// The image view object.
    UniqueHandle<VkImageView> image_view_;
    /// The memory allocation for the image object.
    UniqueHandle<VmaAllocation> allocation_;

    /// The image format.
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    /// The image dimensions and depth.
    VkExtent3D extent_ = {.width = 0, .height = 0, .depth = 0};
    /// How the GPU is allowed to use the image.
    VkImageUsageFlags usage_flags_ = 0;
    /// The type of data in the image.
    VkImageAspectFlags aspect_flags_ = VK_IMAGE_ASPECT_NONE;
    /// The number of mip levels for the image.
    uint32_t mip_levels_ = 0;
};

} // namespace cielim::gpu::vk
