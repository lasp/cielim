// Copyright (c) 2026 Laboratory for Atmospheric and Space Physics
// SPDX-License-Identifier: GPL-3.0+

// Purpose: The Vulkan context.

module;

#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include <volk/volk.h>
#include <vulkan/vk_enum_string_helper.h>

export module cielim.gpu.vk:context;

import cielim.error;
import cielim.handle;
import cielim.platform;
import cielim.result;
import cielim.utils;

#ifndef NDEBUG
namespace {
/// Debug callback function for the Vulkan context, only visible in the context module.
VKAPI_ATTR auto VKAPI_CALL debug_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT message_severity,
    VkDebugUtilsMessageTypeFlagsEXT message_type,
    const VkDebugUtilsMessengerCallbackDataEXT* p_callback_data,
    void* p_user_data
) -> VkBool32 {
    (void)p_user_data; // We don't do anything with this for now.

    // Drop the message if the logger can't be found.
    if (const auto logger = cielim::utils::log::get("log-vulkan")) {
        std::string message_type_str;

        if (message_type == VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT) {
            message_type_str = "General";
        } else if (message_type == VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) {
            message_type_str = "Performance";
        } else if (message_type == VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT) {
            message_type_str = "Validation";
        }

        if (message_severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT) {
            logger->info("Vulkan-{} -- {}", message_type_str, p_callback_data->pMessage);
        } else if (message_severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
            logger->warn("Vulkan-{} -- {}", message_type_str, p_callback_data->pMessage);
        } else if (message_severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
            logger->error("Vulkan-{} -- {}", message_type_str, p_callback_data->pMessage);
        } else {
            logger->trace("Vulkan-{} -- {}", message_type_str, p_callback_data->pMessage);
        }
    }

    return VK_FALSE; // Always return VK_FALSE.
}
} // namespace
#endif

export namespace cielim::gpu::vk {

/// Contains global context and state for Vulkan.
///
/// This class contains and manages the Vulkan instance and the logical device. Only one instance should exist at a
/// time. The context can be initialized for windowed or headless presentation modes.
class Context {
public:
    // Delete copy constructors.
    Context(const Context&) = delete;
    auto operator=(const Context&) -> Context& = delete;

    // Use default move constructor and delete move assignment.
    Context(Context&&) = default;
    auto operator=(Context&&) -> Context& = delete;

    ~Context() {
#ifndef NDEBUG
        if (this->debug_messenger_) {
            vkDestroyDebugUtilsMessengerEXT(this->instance_.get(), this->debug_messenger_.get(), nullptr);
        }
#endif
        if (this->device_) {
            vkDestroyDevice(this->device_.get(), nullptr);
        }

        if (this->instance_) {
            vkDestroyInstance(this->instance_.get(), nullptr);
        }
    }

    /// Creates the Vulkan context.
    ///
    /// @param headless Whether the context should be initialized for headless (offscreen-only) use with no window
    /// presentation capability.
    /// @return A `Context` object on success or an error on failure.
    static auto create(const bool headless = false) -> Result<Context> {
        Context context;

        // Init the Vulkan instance.
        if (const auto result = context.init_instance(headless); !result.has_value()) {
            return result.propagate();
        }

        // Find physical devices.
        if (const auto result = context.find_physical_device(headless); !result.has_value()) {
            return result.propagate();
        }

        // Init the logical device.
        if (const auto result = context.init_device(headless); !result.has_value()) {
            return result.propagate();
        }

        return context;
    }

    /// Returns the Vulkan instance handle.
    [[nodiscard]] auto get_instance() const -> VkInstance {
        return this->instance_.get();
    }

    /// Returns the Vulkan physical device handle.
    [[nodiscard]] auto get_physical_device() const -> VkPhysicalDevice {
        return this->physical_device_.get();
    }

    /// Returns the index of the queue family used for rendering.
    [[nodiscard]] auto get_queue_family() const -> uint32_t {
        return this->queue_family_index_;
    }

    /// Returns the Vulkan logical device handle.
    [[nodiscard]] auto get_device() const -> VkDevice {
        return this->device_.get();
    }

    /// Returns the queue in the queue family used for rendering.
    [[nodiscard]] auto get_queue() const -> VkQueue {
        return this->queue_;
    }

private:
    Context() = default;

    /// Initializes the Vulkan instance with the required API version, layers, and extensions, omitting windowing
    /// extensions when in headless mode.
    auto init_instance(const bool headless) -> Result<void> {
        uint32_t vk_api_version = 0;
        if (const auto result = vkEnumerateInstanceVersion(&vk_api_version); result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::EnumerateVersionError),
                    .detail = string_VkResult(result),
                }
            );
        }

        utils::log::info(
            "Detected Vulkan loader API version: {}.{}.{}",
            VK_API_VERSION_MAJOR(vk_api_version),
            VK_API_VERSION_MINOR(vk_api_version),
            VK_API_VERSION_PATCH(vk_api_version)
        );

        if (vk_api_version < VK_API_VERSION_1_4) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::VersionUnsupported),
                    .detail = "",
                }
            );
        }

        // Set up application info.
        constexpr VkApplicationInfo APP_INFO = {
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "Cielim",
            .applicationVersion = VK_MAKE_VERSION(0, 1, 0),
            .pEngineName = "CielimEngine",
            .engineVersion = VK_MAKE_VERSION(0, 1, 0),
            .apiVersion = VK_API_VERSION_1_4,
        };

        // Check if any required Vulkan instance layers are missing.

        std::vector<const char*> req_inst_layers;

#ifndef NDEBUG
        req_inst_layers.push_back("VK_LAYER_KHRONOS_validation"); // Add validation layers in debug builds.
#endif

        uint32_t inst_layer_count = 0;
        vkEnumerateInstanceLayerProperties(&inst_layer_count, nullptr);

        std::vector<VkLayerProperties> inst_layers(inst_layer_count);

        if (const auto result = vkEnumerateInstanceLayerProperties(&inst_layer_count, inst_layers.data());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::EnumerateInstanceLayersError),
                    .detail = string_VkResult(result),
                }
            );
        }

        if (const auto missing = check_missing_layers(req_inst_layers, inst_layers); !missing.empty()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::MissingInstanceLayer),
                    .detail = fmt::format("{}", fmt::join(missing, ", ")),
                }
            );
        }

        // Check if any required Vulkan instance extensions are missing.

        std::vector<const char*> req_inst_extensions;

        // Windowing extensions are only needed for window presentation mode.
        if (!headless) {
            auto ext_result = platform::Window::vk_get_extensions();

            if (!ext_result.has_value()) {
                return ext_result.propagate();
            }

            req_inst_extensions = std::move(ext_result).value();

            // Support querying extended surface info.
            req_inst_extensions.push_back("VK_KHR_get_surface_capabilities2");
        }

#ifndef NDEBUG
        req_inst_extensions.push_back("VK_EXT_debug_utils"); // Add debug extension in debug builds.
#endif
#ifdef __APPLE__
        req_inst_extensions.push_back("VK_KHR_portability_enumeration"); // Add portability extension for Apple.
#endif

        uint32_t inst_ext_count = 0;
        vkEnumerateInstanceExtensionProperties(nullptr, &inst_ext_count, nullptr);

        std::vector<VkExtensionProperties> inst_extensions(inst_ext_count);

        if (const auto result
            = vkEnumerateInstanceExtensionProperties(nullptr, &inst_ext_count, inst_extensions.data());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::EnumerateInstanceExtsError),
                    .detail = string_VkResult(result),
                }
            );
        }

        if (const auto missing = check_missing_extensions(req_inst_extensions, inst_extensions); !missing.empty()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::MissingInstanceExt),
                    .detail = fmt::format("{}", fmt::join(missing, ", ")),
                }
            );
        }

        // Create Vulkan instance.

#ifndef NDEBUG
        VkDebugUtilsMessengerCreateInfoEXT debug_messenger_create_info = {
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity
            = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT
            | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType
            = VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
            .pfnUserCallback = debug_callback,
        };
#endif

        const VkInstanceCreateInfo instance_create_info = {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
#ifndef NDEBUG
            .pNext = &debug_messenger_create_info,
#endif
#ifdef __APPLE__
            .flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
#endif
            .pApplicationInfo = &APP_INFO,
            .enabledLayerCount = static_cast<uint32_t>(req_inst_layers.size()),
            .ppEnabledLayerNames = req_inst_layers.data(),
            .enabledExtensionCount = static_cast<uint32_t>(req_inst_extensions.size()),
            .ppEnabledExtensionNames = req_inst_extensions.data(),
        };

        if (const auto result = vkCreateInstance(&instance_create_info, nullptr, this->instance_.put());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::InstanceCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Initialize Vulkan instance.
        volkLoadInstance(this->instance_.get());

#ifndef NDEBUG
        if (const auto result = vkCreateDebugUtilsMessengerEXT(
                this->instance_.get(), &debug_messenger_create_info, nullptr, this->debug_messenger_.put()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::DebugMessengerCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }
#endif

        return {};
    }

    /// Finds a suitable physical device for rendering, compute, and (if not headless) presentation.
    auto find_physical_device(const bool headless) -> Result<void> {
        VkPhysicalDevice physical_device = nullptr;
        uint32_t graphics_queue_family = std::numeric_limits<uint32_t>::max();

        // Get physical devices.

        uint32_t num_devices = 0;
        vkEnumeratePhysicalDevices(this->instance_.get(), &num_devices, nullptr);

        std::vector<VkPhysicalDevice> physical_devices(num_devices);

        if (const auto result
            = vkEnumeratePhysicalDevices(this->instance_.get(), &num_devices, physical_devices.data());
            result != VK_SUCCESS || physical_devices.empty()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::EnumeratePhysicalDevicesError),
                    .detail = string_VkResult(result),
                }
            );
        }

        // Find a suitable physical device.
        //
        // TODO: Make this more robust instead of choosing first suitable device.

        bool found_device = false;

        for (const auto& device : physical_devices) {
            VkPhysicalDeviceProperties2 device_properties2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};

            vkGetPhysicalDeviceProperties2(device, &device_properties2);

            const VkPhysicalDeviceProperties& device_properties = device_properties2.properties;

            // Reject devices that can't support Vulkan 1.4+.
            if (device_properties.apiVersion < VK_API_VERSION_1_4) {
                continue;
            }

            std::vector<std::pair<VkFormat, VkFormatFeatureFlags2>> req_formats;

            // This is needed for the 32-bit float depth buffer.
            req_formats.emplace_back(VK_FORMAT_D32_SFLOAT, VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT);
            // This is needed for the 32-bit float radiance images.
            req_formats.emplace_back(
                VK_FORMAT_R32G32B32A32_SFLOAT,
                VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT
            );
            // This is needed for the 16-bit normalized (0.0f to 1.0f) output image.
            req_formats.emplace_back(
                VK_FORMAT_R16G16B16A16_UNORM,
                VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_BLIT_SRC_BIT
                    | VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT
            );
            // This is needed for the final swapchain image.
            req_formats.emplace_back(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_FEATURE_2_BLIT_DST_BIT);

            // Reject devices that don't support the required formats and features.
            if (!check_formats(device, req_formats)) {
                continue;
            }

            uint32_t num_queue_families = 0;
            vkGetPhysicalDeviceQueueFamilyProperties2(device, &num_queue_families, nullptr);

            std::vector queue_families2(
                num_queue_families, VkQueueFamilyProperties2{.sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2}
            );

            vkGetPhysicalDeviceQueueFamilyProperties2(device, &num_queue_families, queue_families2.data());

            // Find the first queue family that supports graphics, and presentation if a window was given.
            for (uint32_t index = 0; const auto& queue_family2 : queue_families2) {
                const auto& queue_family = queue_family2.queueFamilyProperties;

                const bool supports_graphics = (queue_family.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
                const bool supports_presentation
                    = headless
                   || platform::Window::vk_get_presentation_support(this->instance_.get(), device, index).has_value();

                // Check that the GPU supports required properties.
                if (supports_graphics && supports_presentation) {
                    physical_device = device;
                    graphics_queue_family = index;
                    found_device = true;
                    break;
                }
                index++;
            }

            if (found_device) {
                break;
            }
        }

        // The physical device should've been found and the queue index should never reach max 32 bit value.
        if (physical_device == nullptr || graphics_queue_family == std::numeric_limits<uint32_t>::max()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::NoSupportedDevice),
                    .detail = "",
                }
            );
        }

        *this->physical_device_.put() = physical_device;
        this->queue_family_index_ = graphics_queue_family;

        // Log properties of the physical device.

        VkPhysicalDeviceProperties2 found_device_properties2
            = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};

        vkGetPhysicalDeviceProperties2(physical_device, &found_device_properties2);

        const VkPhysicalDeviceProperties& found_device_properties = found_device_properties2.properties;

        utils::log::info(
            "Found device {} (graphics queue family {})", found_device_properties.deviceName, graphics_queue_family
        );

        VkPhysicalDeviceMemoryProperties2 memory_properties2
            = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};

        vkGetPhysicalDeviceMemoryProperties2(physical_device, &memory_properties2);

        const VkPhysicalDeviceMemoryProperties& memory_properties = memory_properties2.memoryProperties;

        // Total heap size in bytes for device.
        VkDeviceSize dev_local_bytes = 0;
        for (uint32_t i = 0; i < memory_properties.memoryHeapCount; i++) {
            if ((memory_properties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                dev_local_bytes += memory_properties.memoryHeaps[i].size;
            }
        }

        constexpr float BYTES_IN_GB = 1073741824.0f;

        utils::log::info("Device heap total: {:.2f} GiB", static_cast<float>(dev_local_bytes) / BYTES_IN_GB);

        return {};
    }

    /// Initializes the logical device from the physical device and instance, leaving out swapchain support when
    /// in headless mode.
    auto init_device(const bool headless) -> Result<void> {
        // List required Vulkan features.
        //
        // TODO: Add checking for support for each feature, assuming support for basic features for now.

        VkPhysicalDeviceVulkan14Features req_dev_vulkan14_features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_4_FEATURES,
            .pushDescriptor = VK_TRUE,
        };
        VkPhysicalDeviceVulkan13Features req_dev_vulkan13_features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
            .pNext = &req_dev_vulkan14_features,
            .synchronization2 = VK_TRUE,
            .dynamicRendering = VK_TRUE,
            .maintenance4 = VK_TRUE,
        };
        VkPhysicalDeviceVulkan12Features req_dev_vulkan12_features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
            .pNext = &req_dev_vulkan13_features,
            .scalarBlockLayout = VK_TRUE,
            .timelineSemaphore = VK_TRUE,
            .bufferDeviceAddress = VK_TRUE,
        };
        VkPhysicalDeviceVulkan11Features req_dev_vulkan11_features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
            .pNext = &req_dev_vulkan12_features,
            .shaderDrawParameters = VK_TRUE,
        };
        VkPhysicalDeviceFeatures2 req_dev_features = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
            .pNext = &req_dev_vulkan11_features,
            .features = {
                .samplerAnisotropy = VK_TRUE,
                .shaderInt64 = VK_TRUE,
            },
        };

        // Check if any required device extensions are missing.

        std::vector<const char*> req_dev_extensions;

        // Swapchain support is only needed when this context will present to a window.
        if (!headless) {
            req_dev_extensions.push_back("VK_KHR_swapchain");
        }
        req_dev_extensions.push_back("VK_EXT_memory_budget"); // Lets VMA query memory budget and pressure.
#ifdef __APPLE__
        req_dev_extensions.push_back("VK_KHR_portability_subset");
#endif

        uint32_t dev_ext_count = 0;
        vkEnumerateDeviceExtensionProperties(this->physical_device_.get(), nullptr, &dev_ext_count, nullptr);

        std::vector<VkExtensionProperties> dev_extensions(dev_ext_count);

        if (const auto result = vkEnumerateDeviceExtensionProperties(
                this->physical_device_.get(), nullptr, &dev_ext_count, dev_extensions.data()
            );
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::EnumerateDeviceExtsError),
                    .detail = string_VkResult(result),
                }
            );
        }

        if (const auto missing = check_missing_extensions(req_dev_extensions, dev_extensions); !missing.empty()) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::MissingDeviceExt),
                    .detail = fmt::format("{}", fmt::join(missing, ", ")),
                }
            );
        }

        // Create the logical device.

        float queue_priority = 1.0f;
        const VkDeviceQueueCreateInfo queue_info = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = this->queue_family_index_,
            .queueCount = 1,
            .pQueuePriorities = &queue_priority,
        };

        const VkDeviceCreateInfo device_info = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = &req_dev_features,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &queue_info,
            .enabledExtensionCount = static_cast<uint32_t>(req_dev_extensions.size()),
            .ppEnabledExtensionNames = req_dev_extensions.data(),
        };

        if (const auto result
            = vkCreateDevice(this->physical_device_.get(), &device_info, nullptr, this->device_.put());
            result != VK_SUCCESS) {
            return Err(
                error::DetailedError{
                    .errc = make_error_code(error::VkContextError::DeviceCreateError),
                    .detail = string_VkResult(result),
                }
            );
        }

        volkLoadDevice(this->device_.get());

        // Get the first queue in the queue family which will be used for rendering.
        vkGetDeviceQueue(this->device_.get(), this->get_queue_family(), 0, &this->queue_);

        return {};
    }

    /// Returns whether a physical device supports formats with specified features.
    ///
    /// TODO: This could be updated to allow for fallback formats.
    static auto check_formats(
        const VkPhysicalDevice device, const std::span<const std::pair<VkFormat, VkFormatFeatureFlags2>> req_items
    ) -> bool {
        for (const auto& [format, features] : req_items) {
            VkFormatProperties3 fmt_properties3 = {
                .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_3,
            };
            VkFormatProperties2 fmt_properties2 = {
                .sType = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,
                .pNext = &fmt_properties3,
            };
            vkGetPhysicalDeviceFormatProperties2(device, format, &fmt_properties2);

            // We only care about checking optimally tiled images for now.
            if ((fmt_properties3.optimalTilingFeatures & features) != features) {
                return false;
            }
        }

        return true;
    }

    /// Returns a list of required layers that are missing.
    static auto
    check_missing_layers(const std::span<const char*> req_items, const std::span<const VkLayerProperties> layers)
        -> std::vector<const char*> {
        std::vector<const char*> missing_items;

        for (const char* req_item : req_items) {
            bool found = false;

            for (const auto& layer : layers) {
                if (std::strcmp(req_item, layer.layerName) == 0) {
                    found = true;
                    break;
                }
            }

            if (!found) {
                missing_items.push_back(req_item);
            }
        }

        return missing_items;
    }

    /// Returns a list of required extensions that are missing.
    static auto check_missing_extensions(
        const std::span<const char*> req_items, const std::span<const VkExtensionProperties> extensions
    ) -> std::vector<const char*> {
        std::vector<const char*> missing_items;

        for (const char* req_item : req_items) {
            bool found = false;

            for (const auto& [extension_name, spec_version] : extensions) {
                if (std::strcmp(req_item, extension_name) == 0) {
                    found = true;
                    break;
                }
            }

            if (!found) {
                missing_items.push_back(req_item);
            }
        }

        return missing_items;
    }

#ifndef NDEBUG
    /// Vulkan debug messenger; this is only included in debug builds.
    UniqueHandle<VkDebugUtilsMessengerEXT> debug_messenger_;
#endif
    /// Vulkan instance, corresponds to the Vulkan version present on the user's system.
    UniqueHandle<VkInstance> instance_;
    /// Vulkan physical device, corresponds to the physical rendering hardware.
    UniqueHandle<VkPhysicalDevice> physical_device_;
    /// The index for the queue family to use for rendering.
    uint32_t queue_family_index_ = 0;
    /// Vulkan logical device, corresponds to device driver instance.
    UniqueHandle<VkDevice> device_;
    /// The queue in the queue family used for rendering; this is a non-owning handle.
    VkQueue queue_ = nullptr;
};

} // namespace cielim::gpu::vk
