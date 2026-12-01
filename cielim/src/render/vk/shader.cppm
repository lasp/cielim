// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan shader module.

module;

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.render.vk:shader;

import cielim.error;
import cielim.gpu.vk;
import cielim.handle;
import cielim.result;
import cielim.utils;

export namespace cielim::render::vk {

/// A shader module created from a compiled SPIR-V shader file.
class Shader {
public:
    // Delete copy constructors.
    Shader(const Shader&) = delete;
    auto operator=(const Shader&) -> Shader& = delete;

    // Use default move constructor and delete move assignment.
    Shader(Shader&&) = default;
    auto operator=(Shader&&) -> Shader& = delete;

    ~Shader() {
        if (this->shader_) {
            vkDestroyShaderModule(this->vk_device_handle_, this->shader_.get(), nullptr);
        }
    }

    /// Creates a shader module object from compiled SPIR-V bytecode.
    ///
    /// @param context The Vulkan context.
    /// @param path The path to the .spv shader file.
    /// @return A `Shader` object on success or an error on failure.
    static auto create(const gpu::vk::Context& context, const std::filesystem::path& path) -> Result<Shader> {
        Shader shader;

        shader.vk_device_handle_ = context.get_device(); // This is specifically a non-owning (borrow) handle.

        auto file_result = utils::file::read_file32(path);

        const std::string file_name = path.filename().string();

        if (!file_result.has_value()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkShaderModuleError::FileOpenError),
                    .detail = "'" + file_name + "': " + error::sanitize_fragment(file_result.error().message()),
                }
            );
        }

        const VkShaderModuleCreateInfo module_create_info = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = file_result.value().size() * sizeof(uint32_t),
            .pCode = file_result.value().data(),
        };

        if (const auto result
            = vkCreateShaderModule(shader.vk_device_handle_, &module_create_info, nullptr, shader.shader_.put());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkShaderModuleError::ModuleCreateError),
                    .detail = "'" + file_name + "': " + string_VkResult(result),
                }
            );
        }

        utils::log::info("Loaded shader '{}'", file_name);

        return shader;
    }

    /// Returns the Vulkan shader module handle.
    [[nodiscard]] auto get_handle() const -> VkShaderModule {
        return this->shader_.get();
    }

private:
    Shader() = default;

    /// Non-owning handle for the Vulkan logical device.
    VkDevice vk_device_handle_ = nullptr;
    /// The shader module.
    UniqueHandle<VkShaderModule> shader_;
};

} // namespace cielim::render::vk
