// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan frame recorder.

module;

#include <array>
#include <cstdint>
#include <optional>
#include <span>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:recorder;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.result;
import cielim.snapshot;
import cielim.utils;
import :frame_counter;
import :frame_resources;
import :mesh_registry;
import :pipeline;
import :push_constants;
import :render_target;
import :swapchain;

export namespace cielim::render::vk {

/// The pipelines use for a full render.
struct RenderPipelines {
    /// The pipeline for the scene rendering shaders.
    const Pipeline& scene_pipeline;
    /// The pipeline for the sensor shaders.
    const Pipeline& sensor_pipeline;
    /// The pipeline for the gamma correction shaders.
    const Pipeline& gamma_pipeline;
};

/// The status outcome of a render.
enum class RenderStatus : std::uint8_t {
    /// The render happened with no issues.
    Success,
    /// The swapchain to which the frame was to be presented is empty.
    SwapchainEmpty,
    /// The swapchain to which the frame was to be presented is out of date.
    SwapchainOutOfDate,
    /// The swapchain to which the frame was to be presented is suboptimal.
    SwapchainSubOptimal,
};

/// Records and submits a frame's rendering commands using Vulkan objects.
class Recorder {
public:
    Recorder() = default;

    // Delete copy constructors.
    Recorder(const Recorder&) = delete;
    auto operator=(const Recorder&) -> Recorder& = delete;

    // Use default move constructors.
    Recorder(Recorder&&) = default;
    auto operator=(Recorder&&) -> Recorder& = default;

    /// Draws a frame.
    ///
    /// This function does not wait on the timeline semaphore for the current frame. It is assumed this has already been
    /// done by the caller and all of the resources are up-to-date.
    ///
    /// @param context The Vulkan context.
    /// @param swapchain The swapchain to which the frame should be presented.
    /// @param frame_resources The frame resources to use for drawing.
    /// @param frame_counter The frame counter used to pace this stream's frames and reuse of its frame resources.
    /// @param frame_index The current frame index.
    /// @param render_target The render target holding the images to render to.
    /// @param render_pipelines The pipelines to be used for rendering.
    /// @param scene_data_addresses Push constant struct containing scene data device addresses.
    /// @param post_process_addresses Push constant struct containing post-processing data device addresses.
    /// @param mesh_registry The mesh registry from which the meshes to be rendered are pulled.
    /// @param instances The list of instances to render.
    /// @return Void on success or an error code otherwise.
    static auto draw_frame(
        const gpu::vk::Context& context,
        const Swapchain& swapchain,
        const FrameResources& frame_resources,
        FrameCounter& frame_counter,
        const uint32_t frame_index,
        const RenderTarget& render_target,
        const RenderPipelines& render_pipelines,
        const SceneDataPushConstants& scene_data_addresses,
        const PostProcessPushConstants& post_process_addresses,
        const MeshRegistry& mesh_registry,
        const std::span<const snapshot::Instance> instances
    ) -> Result<RenderStatus> {
        // This is used to determine the status of the render and is returned at the end.
        auto status = RenderStatus::Success;

        // Check that the swapchain is actually valid before rendering.
        if (swapchain.get_handle() == nullptr) {
            return RenderStatus::SwapchainEmpty;
        }

        const VkDevice vk_device_handle = context.get_device();

        // We use the first queue in the queue family.
        VkQueue graphics_queue;
        vkGetDeviceQueue(vk_device_handle, context.get_queue_family(), 0, &graphics_queue);

        // This semaphore is signaled when the image has been acquired and can be rendered to.
        const auto image_acquire_semaphore_result = frame_resources.get_semaphore(frame_index);

        if (!image_acquire_semaphore_result.has_value()) {
            return image_acquire_semaphore_result.propagate();
        }

        VkSemaphore image_acquire_semaphore = image_acquire_semaphore_result.value();

        // The image in the list of swapchain images this frame should be presented to.
        uint32_t image_index;

        const auto image_acquire_result = vkAcquireNextImageKHR(
            vk_device_handle, swapchain.get_handle(), UINT64_MAX, image_acquire_semaphore, nullptr, &image_index
        );

        // If the swapchain is out of date, skip the frame and try again.
        if (image_acquire_result == VK_ERROR_OUT_OF_DATE_KHR) {
            utils::log::warn("Swapchain is out of date on acquire, skipping frame");
            return RenderStatus::SwapchainOutOfDate;
        }
        // If the swapchain is suboptimal, only warn and continue rendering.
        if (image_acquire_result == VK_SUBOPTIMAL_KHR) {
            utils::log::warn("Swapchain is suboptimal on acquire");
            status = RenderStatus::SwapchainSubOptimal;
        }
        // Return an error otherwise.
        else if (image_acquire_result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkSwapchainError::AcquireImageError),
                    .detail = string_VkResult(image_acquire_result),
                }
            );
        }

        // This semaphore is signaled when the GPU is done rendering the frame.
        const auto render_finished_semaphore_result = swapchain.get_semaphore(image_index);

        if (!render_finished_semaphore_result.has_value()) {
            return render_finished_semaphore_result.propagate();
        }

        VkSemaphore render_finished_semaphore = render_finished_semaphore_result.value();

        const auto swapchain_image_result = swapchain.get_image(image_index);

        if (!swapchain_image_result.has_value()) {
            return swapchain_image_result.propagate();
        }

        VkImage swapchain_image = swapchain_image_result.value();

        // Get GPU command resources for the frame in the frame buffer we're rendering to.

        const auto command_pool_result = frame_resources.get_command_pool(frame_index);

        if (!command_pool_result.has_value()) {
            return command_pool_result.propagate();
        }

        VkCommandPool command_pool = command_pool_result.value();

        const auto command_buffer_result = frame_resources.get_command_buffer(frame_index);

        if (!command_buffer_result.has_value()) {
            return command_buffer_result.propagate();
        }

        VkCommandBuffer command_buffer = command_buffer_result.value();

        // Flush all commands from previous rendering.
        if (const auto result = vkResetCommandPool(vk_device_handle, command_pool, 0); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandPoolResetError),
                    .detail = string_VkResult(result),
                }
            );
        }

        constexpr VkCommandBufferBeginInfo BEGIN_INFO = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        };

        // Start recording commands to the command buffer.
        if (const auto result = vkBeginCommandBuffer(command_buffer, &BEGIN_INFO); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandBufferBeginError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Transition the first radiance image to color write.
        transition_image_layout(
            command_buffer,
            render_target.get_radiance1_ref().get_image(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        VkRenderingAttachmentInfo radiance1_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = render_target.get_radiance1_ref().get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.color = CLEAR_COLOR},
        };

        // Transition the depth image to depth attachment.
        transition_image_layout(
            command_buffer,
            render_target.get_depth_ref().get_image(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT
        );

        VkRenderingAttachmentInfo depth_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = render_target.get_depth_ref().get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, // This could be changed to STORE if sampling is later added.
            .clearValue = {.depthStencil = CLEAR_DEPTH},
        };

        VkExtent2D target_extent = render_target.get_extent();

        VkRenderingInfo scene_render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {.x = 0, .y = 0}, .extent = target_extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &radiance1_attachment_info,
            .pDepthAttachment = &depth_attachment_info,
        };

        vkCmdBeginRendering(command_buffer, &scene_render_info);

        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, render_pipelines.scene_pipeline.get_handle()
        );

        VkViewport viewport = {
            .x = 0.0f,
            .y = 0.0f,
            .width = static_cast<float>(target_extent.width),
            .height = static_cast<float>(target_extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };

        vkCmdSetViewport(command_buffer, 0, 1, &viewport);

        VkRect2D scissor = {
            .offset = {.x = 0, .y = 0},
            .extent = target_extent,
        };

        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        // Inject the push constants.
        vkCmdPushConstants(
            command_buffer,
            render_pipelines.scene_pipeline.get_layout(),
            render_pipelines.scene_pipeline.get_push_stages(),
            0,
            sizeof(scene_data_addresses),
            &scene_data_addresses
        );

        vkCmdBindIndexBuffer(command_buffer, mesh_registry.get_index_handle(), 0, VK_INDEX_TYPE_UINT32);

        // Render instances with the same mesh with a single draw call. This assumes all instances with a given mesh are
        // contiguous, otherwise each instance will use a single draw call which is inefficient.
        for (uint32_t first_instance = 0; first_instance < instances.size();) {
            uint32_t next_mesh_instance = first_instance + 1;
            while (
                next_mesh_instance < instances.size()
                && instances[next_mesh_instance].mesh_handle.index == instances[first_instance].mesh_handle.index
            ) {
                next_mesh_instance++;
            }

            if (const auto mesh = mesh_registry.get_mesh(instances[first_instance].mesh_handle); mesh.has_value()) {
                uint32_t instance_count = next_mesh_instance - first_instance;
                vkCmdDrawIndexed(
                    command_buffer,
                    mesh->index_count,
                    instance_count,
                    mesh->index_offset,
                    mesh->vertex_offset,
                    first_instance
                );
            }

            first_instance = next_mesh_instance;
        }

        vkCmdEndRendering(command_buffer);

        // Transition the first radiance image to shader read.
        transition_image_layout(
            command_buffer,
            render_target.get_radiance1_ref().get_image(),
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        // Transition the second radiance image to color write.
        transition_image_layout(
            command_buffer,
            render_target.get_radiance2_ref().get_image(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        VkRenderingAttachmentInfo radiance2_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = render_target.get_radiance2_ref().get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };

        VkRenderingInfo sensor_render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {.x = 0, .y = 0}, .extent = target_extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &radiance2_attachment_info,
        };

        vkCmdBeginRendering(command_buffer, &sensor_render_info);

        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, render_pipelines.sensor_pipeline.get_handle()
        );

        vkCmdSetViewport(command_buffer, 0, 1, &viewport);

        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        // Inject the push constants.
        vkCmdPushConstants(
            command_buffer,
            render_pipelines.sensor_pipeline.get_layout(),
            render_pipelines.sensor_pipeline.get_push_stages(),
            0,
            sizeof(post_process_addresses),
            &post_process_addresses
        );

        push_input_image(command_buffer, render_pipelines.sensor_pipeline, render_target.get_radiance1_ref());

        vkCmdDraw(command_buffer, 3, 1, 0, 0);

        vkCmdEndRendering(command_buffer);

        // Transition the second radiance image to shader read.
        transition_image_layout(
            command_buffer,
            render_target.get_radiance2_ref().get_image(),
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        // Transition the output image to color write.
        transition_image_layout(
            command_buffer,
            render_target.get_output_ref().get_image(),
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            {},
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        VkRenderingAttachmentInfo output_attachment_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = render_target.get_output_ref().get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };

        VkRenderingInfo gamma_render_info = {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {.x = 0, .y = 0}, .extent = target_extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &output_attachment_info,
        };

        vkCmdBeginRendering(command_buffer, &gamma_render_info);

        vkCmdBindPipeline(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, render_pipelines.gamma_pipeline.get_handle()
        );

        vkCmdSetViewport(command_buffer, 0, 1, &viewport);

        vkCmdSetScissor(command_buffer, 0, 1, &scissor);

        // Inject the push constants.
        vkCmdPushConstants(
            command_buffer,
            render_pipelines.gamma_pipeline.get_layout(),
            render_pipelines.gamma_pipeline.get_push_stages(),
            0,
            sizeof(post_process_addresses),
            &post_process_addresses
        );

        push_input_image(command_buffer, render_pipelines.gamma_pipeline, render_target.get_radiance2_ref());

        vkCmdDraw(command_buffer, 3, 1, 0, 0);

        vkCmdEndRendering(command_buffer);

        // Transition the output image to transfer source.
        transition_image_layout(
            command_buffer,
            render_target.get_output_ref().get_image(),
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        // Transition the swapchain image to blit destination.
        transition_image_layout(
            command_buffer,
            swapchain_image,
            VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            {},
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        VkImageBlit2 blit_region = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2,
            .srcSubresource
            = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
            .srcOffsets
            = {{.x = 0, .y = 0, .z = 0},
               {.x = static_cast<int32_t>(target_extent.width),
                .y = static_cast<int32_t>(target_extent.height),
                .z = 1,},},
            .dstSubresource
            = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1},
            .dstOffsets
            = {{.x = 0, .y = 0, .z = 0},
               {.x = static_cast<int32_t>(swapchain.get_extent().width),
                .y = static_cast<int32_t>(swapchain.get_extent().height),
                .z = 1,},},
        };

        VkBlitImageInfo2 blit_info = {
            .sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2,
            .srcImage = render_target.get_output_ref().get_image(),
            .srcImageLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            .dstImage = swapchain_image,
            .dstImageLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .regionCount = 1,
            .pRegions = &blit_region,
            .filter = VK_FILTER_LINEAR,
        };

        vkCmdBlitImage2(command_buffer, &blit_info);

        // Transition the swapchain image to presentation.
        transition_image_layout(
            command_buffer,
            swapchain_image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
            VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
            {},
            VK_IMAGE_ASPECT_COLOR_BIT
        );

        if (const auto result = vkEndCommandBuffer(command_buffer); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkResourcesError::CommandBufferEndError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Submit commands to the graphics queue.

        // Don't begin output transfer to swapchain until image acquisition is completed.
        VkSemaphoreSubmitInfo wait_acquire_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = image_acquire_semaphore,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
        };

        // Signal when the presentation layout transition has completed.
        VkSemaphoreSubmitInfo signal_render_finished_info = {
            .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
            .semaphore = render_finished_semaphore,
            .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        };

        // Signal the frame counter when all commands have been executed and the pool can be reused.
        VkSemaphoreSubmitInfo signal_timeline_info
            = frame_counter.get_signal_info(VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);

        std::array wait_semaphores = {wait_acquire_info};
        std::array signal_semaphores = {signal_render_finished_info, signal_timeline_info};

        VkCommandBufferSubmitInfo buffer_submit_info = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = command_buffer,
        };

        VkSubmitInfo2 submit_info = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .waitSemaphoreInfoCount = wait_semaphores.size(),
            .pWaitSemaphoreInfos = wait_semaphores.data(),
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos = &buffer_submit_info,
            .signalSemaphoreInfoCount = signal_semaphores.size(),
            .pSignalSemaphoreInfos = signal_semaphores.data(),
        };

        if (const auto result = vkQueueSubmit2(graphics_queue, 1, &submit_info, nullptr); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkRenderError::QueueSubmitError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // The frame's commands have been submitted, so its slot in the frame counter is now spoken for.
        frame_counter.increment();

        // Submit the render output presentation command to the swapchain.

        VkSwapchainKHR swapchain_handle = swapchain.get_handle();

        VkPresentInfoKHR present_info = {
            .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
            .waitSemaphoreCount = 1,
            .pWaitSemaphores = &render_finished_semaphore, // Presentation should wait until rendering is done.
            .swapchainCount = 1,
            .pSwapchains = &swapchain_handle,
            .pImageIndices = &image_index,
        };

        const auto present_result = vkQueuePresentKHR(graphics_queue, &present_info);

        // If the swapchain is out of date, warn and continue rendering.
        if (present_result == VK_ERROR_OUT_OF_DATE_KHR) {
            utils::log::warn("Swapchain is out of date on present");
            status = RenderStatus::SwapchainOutOfDate;
        }
        // If the swapchain is suboptimal, only warn and continue rendering.
        else if (present_result == VK_SUBOPTIMAL_KHR) {
            utils::log::warn("Swapchain is suboptimal on present");
            status = RenderStatus::SwapchainSubOptimal;
        }
        // Return an error otherwise.
        else if (present_result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkRenderError::QueuePresentError),
                    .detail = string_VkResult(present_result),
                }
            );
        }

        return status;
    }

private:
    /// Pushes an image as binding 0 of the pipeline's push descriptor set.
    ///
    /// @param command_buffer The command buffer into which the push should be recorded.
    /// @param pipeline The pipeline whose push descriptor set the image should be pushed into.
    /// @param input_image The image that the pass reads.
    static auto
    push_input_image(const VkCommandBuffer command_buffer, const Pipeline& pipeline, const gpu::vk::Image& input_image)
        -> void {
        // Every image in the render target has the same extent, so the shader uses `Load` and needs no sampler.
        const VkDescriptorImageInfo image_info = {
            .sampler = VK_NULL_HANDLE,
            .imageView = input_image.get_view(),
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };

        const VkWriteDescriptorSet descriptor_write = {
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .pImageInfo = &image_info,
        };

        vkCmdPushDescriptorSet(
            command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.get_layout(), 0, 1, &descriptor_write
        );
    }

    /// Transitions an image from one layout to another.
    ///
    /// @param command_buffer The command buffer into which this transition should be recorded.
    /// @param image The image whose layout is to be transitioned.
    /// @param old_layout The current (old) layout of the image before the transition.
    /// @param new_layout The desired (new) layout of the image after the transition.
    /// @param src_stage_mask The pipeline stage(s) that must complete before the transition can begin.
    /// @param src_access_mask The access types that must complete before the transition occurs.
    /// @param dst_stage_mask The pipeline stage(s) that must wait for the transition to complete before proceeding.
    /// @param dst_access_mask The access types that must wait for the transition to complete.
    /// @param aspect_flags The type of data contained in the image being transitioned.
    static auto transition_image_layout(
        const VkCommandBuffer command_buffer,
        const VkImage image,
        const VkImageLayout old_layout,
        const VkImageLayout new_layout,
        const VkPipelineStageFlags2 src_stage_mask,
        const VkAccessFlags2 src_access_mask,
        const VkPipelineStageFlags2 dst_stage_mask,
        const VkAccessFlags2 dst_access_mask,
        const VkImageAspectFlags aspect_flags
    ) -> void {
        VkImageMemoryBarrier2 barrier = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = src_stage_mask,
            .srcAccessMask = src_access_mask,
            .dstStageMask = dst_stage_mask,
            .dstAccessMask = dst_access_mask,
            .oldLayout = old_layout,
            .newLayout = new_layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = {
                .aspectMask = aspect_flags,
                .baseMipLevel = 0,
                .levelCount = 1, // TODO: This needs to be changed when multiple mipped textures are supported.
                .baseArrayLayer = 0,
                .layerCount = 1,
            },
        };

        const VkDependencyInfo dependency_info = {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .dependencyFlags = {},
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };

        vkCmdPipelineBarrier2(command_buffer, &dependency_info);
    }

    // The clear color is set to black with an alpha of 1.0f.
    static constexpr VkClearColorValue CLEAR_COLOR = {0.0f, 0.0f, 0.0f, 1.0f};
    // The clear depth is set to 0.0f, i.e., the far-plane value.
    static constexpr VkClearDepthStencilValue CLEAR_DEPTH = {.depth = 0.0f, .stencil = 0};
};

} // namespace cielim::render::vk
