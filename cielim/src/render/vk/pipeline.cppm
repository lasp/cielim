// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The render pipeline as well as the config and shader stages from which it is built.

module;

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:pipeline;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.result;
import cielim.utils;
import :shader;

export namespace cielim::render::vk {

/// Configuration settings for a pipeline.
struct PipelineConfig {
    /// The image format for the color output.
    VkFormat color_format{};
    /// The image format for the depth buffer.
    VkFormat depth_format{};
    /// The shader stages that should receive push constants.
    VkShaderStageFlags push_stages{};
    /// The size in bytes of the push constants that shaders should receive.
    uint32_t push_size{};
    /// The bindings of the push descriptor set.
    std::span<const VkDescriptorSetLayoutBinding> push_descriptor_bindings;
};

/// A single programmable shader stage of a pipeline.
struct ShaderStage {
    /// The pipeline stage the shader runs in.
    VkShaderStageFlagBits stage_flag;
    /// The shader module containing the stage's entry point.
    const Shader& shader_module;
    /// The name of the shader's entry point function.
    std::string entry_point;
};

/// An immutable object dictating the parameters for fixed pipeline stages such as rasterization that also enumerates
/// all of the programmable shader stages to be run.
///
/// A pipeline must exist for every unique combination of shader stages.
class Pipeline {
public:
    // Delete copy constructors.
    Pipeline(const Pipeline&) = delete;
    auto operator=(const Pipeline&) -> Pipeline& = delete;

    // Use default move constructor and delete move assignment.
    Pipeline(Pipeline&&) = default;
    auto operator=(Pipeline&&) -> Pipeline& = delete;

    ~Pipeline() {
        if (pipeline_layout_) {
            vkDestroyPipelineLayout(this->vk_device_handle_, pipeline_layout_.get(), nullptr);
        }
        if (pipeline_) {
            vkDestroyPipeline(this->vk_device_handle_, pipeline_.get(), nullptr);
        }
        if (push_descriptor_layout_) {
            vkDestroyDescriptorSetLayout(this->vk_device_handle_, push_descriptor_layout_.get(), nullptr);
        }
    }

    /// Creates the Vulkan pipeline object.
    ///
    /// Vulkan pipelines are immutable, so changing any of its state requires creating a new pipeline.
    ///
    /// @param context The Vulkan context.
    /// @param config The configuration settings for the pipeline.
    /// @param stages List of shader stages to include in the pipeline.
    /// @return A `Pipeline` object on success or an error on failure.
    static auto
    create(const gpu::vk::Context& context, const PipelineConfig& config, const std::span<const ShaderStage> stages)
        -> Result<Pipeline> {
        Pipeline pipeline;

        pipeline.vk_device_handle_ = context.get_device(); // This is specifically a non-owning (borrow) handle.

        // Specify shader uniform data layout.

        pipeline.push_stages_ = config.push_stages;

        VkPushConstantRange push_constant_range = {
            .stageFlags = config.push_stages,
            .offset = 0,
            .size = config.push_size,
        };

        // Create the push descriptor set layout if the pipeline has one.
        if (!config.push_descriptor_bindings.empty()) {
            const VkDescriptorSetLayoutCreateInfo set_layout_create_info = {
                .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT,
                .bindingCount = static_cast<uint32_t>(config.push_descriptor_bindings.size()),
                .pBindings = config.push_descriptor_bindings.data(),
            };

            if (const auto result = vkCreateDescriptorSetLayout(
                    pipeline.vk_device_handle_, &set_layout_create_info, nullptr, pipeline.push_descriptor_layout_.put()
                );
                result != VK_SUCCESS) {
                return Err(
                    error::DetailedError{
                        .errc = make_error_code(error::VkPipelineError::SetLayoutCreateError),
                        .detail = string_VkResult(result),
                    }
                );
            }
        }

        const VkDescriptorSetLayout push_descriptor_layout = pipeline.push_descriptor_layout_.get();

        VkPipelineLayoutCreateInfo layout_create_info = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = push_descriptor_layout != nullptr ? 1U : 0U,
            .pSetLayouts = &push_descriptor_layout,
            .pushConstantRangeCount = config.push_size > 0 ? 1U : 0U,
            .pPushConstantRanges = &push_constant_range,
        };

        if (const auto result = vkCreatePipelineLayout(
                pipeline.vk_device_handle_, &layout_create_info, nullptr, pipeline.pipeline_layout_.put()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkPipelineError::LayoutCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Collect all of the shader stage info structs.

        std::vector<VkPipelineShaderStageCreateInfo> shader_stages;

        shader_stages.reserve(stages.size());

        for (const auto& [stage_flag, shader_module, entry_point] : stages) {
            shader_stages.emplace_back(
                VkPipelineShaderStageCreateInfo{
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .stage = stage_flag,
                    .module = shader_module.get_handle(),
                    .pName = entry_point.c_str(),
                }
            );
        }

        // Set up and create rendering pipeline and stages.

        // This is empty for now because the shader pulls vertices from the vertex buffer itself.
        VkPipelineVertexInputStateCreateInfo vertex_input_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
        };

        VkPipelineInputAssemblyStateCreateInfo input_assembly_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
        };

        VkPipelineViewportStateCreateInfo viewport_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
            .viewportCount = 1,
            .scissorCount = 1,
        };

        VkPipelineRasterizationStateCreateInfo rasterization_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .depthClampEnable = VK_FALSE,
            .rasterizerDiscardEnable = VK_FALSE,
            .polygonMode = VK_POLYGON_MODE_FILL,
            .cullMode = VK_CULL_MODE_BACK_BIT,
            .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
            .depthBiasEnable = VK_FALSE,
            .lineWidth = 1.0f,
        };

        VkPipelineMultisampleStateCreateInfo multisample_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
            .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
            .sampleShadingEnable = VK_FALSE,
        };

        VkPipelineDepthStencilStateCreateInfo depth_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
            .depthTestEnable = static_cast<VkBool32>(config.depth_format != VK_FORMAT_UNDEFINED),
            .depthWriteEnable = static_cast<VkBool32>(config.depth_format != VK_FORMAT_UNDEFINED),
            .depthCompareOp = VK_COMPARE_OP_GREATER, // Far-plane maps to 0.0f in reverse-Z projection.
            .depthBoundsTestEnable = VK_FALSE,
            .stencilTestEnable = VK_FALSE,
        };

        VkPipelineColorBlendAttachmentState color_blend_attachment_state = {
            .blendEnable = VK_FALSE,
            .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
            .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp = VK_BLEND_OP_ADD,
            .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO,
            .alphaBlendOp = VK_BLEND_OP_ADD,
            .colorWriteMask
            = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
        };

        VkPipelineColorBlendStateCreateInfo color_blend_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .logicOpEnable = VK_FALSE,
            .logicOp = VK_LOGIC_OP_COPY,
            .attachmentCount = 1,
            .pAttachments = &color_blend_attachment_state,
        };

        std::array dynamic_states = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};

        VkPipelineDynamicStateCreateInfo dynamic_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
            .dynamicStateCount = static_cast<uint32_t>(dynamic_states.size()),
            .pDynamicStates = dynamic_states.data(),
        };

        VkPipelineRenderingCreateInfo pipeline_rendering_state = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &config.color_format,
            .depthAttachmentFormat = config.depth_format,
        };

        VkGraphicsPipelineCreateInfo pipeline_info = {
            .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
            .pNext = &pipeline_rendering_state,
            .stageCount = static_cast<uint32_t>(stages.size()),
            .pStages = shader_stages.data(),
            .pVertexInputState = &vertex_input_state,
            .pInputAssemblyState = &input_assembly_state,
            .pViewportState = &viewport_state,
            .pRasterizationState = &rasterization_state,
            .pMultisampleState = &multisample_state,
            .pDepthStencilState = &depth_state,
            .pColorBlendState = &color_blend_state,
            .pDynamicState = &dynamic_state,
            .layout = pipeline.pipeline_layout_.get(),
            .renderPass = nullptr,
        };

        if (const auto result = vkCreateGraphicsPipelines(
                pipeline.vk_device_handle_, nullptr, 1, &pipeline_info, nullptr, pipeline.pipeline_.put()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkPipelineError::PipelineCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        utils::log::info("Created pipeline with {} shader stages", stages.size());

        return pipeline;
    }

    /// Returns the shader stages that receive push constants.
    [[nodiscard]] auto get_push_stages() const -> VkShaderStageFlags {
        return this->push_stages_;
    }

    /// Returns the pipeline layout handle.
    [[nodiscard]] auto get_layout() const -> VkPipelineLayout {
        return this->pipeline_layout_.get();
    }

    /// Returns the pipeline handle.
    [[nodiscard]] auto get_handle() const -> VkPipeline {
        return this->pipeline_.get();
    }

private:
    Pipeline() = default;

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;

    /// The shader stages that should receive push constants.
    VkShaderStageFlags push_stages_ = 0;

    /// Vulkan pipeline layout (assumed unique per pipeline for now, may not be the case later).
    UniqueHandle<VkPipelineLayout> pipeline_layout_;
    /// Vulkan render pipeline.
    UniqueHandle<VkPipeline> pipeline_;
    /// The push descriptor set layout, or null if the pipeline has none.
    UniqueHandle<VkDescriptorSetLayout> push_descriptor_layout_;
};

} // namespace cielim::render::vk
