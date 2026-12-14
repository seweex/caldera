#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/structs.hpp>

namespace caldera::test {
struct ValidationState {
    std::atomic<uint32_t> errorCount{0u};
    std::atomic<bool> suppress{false};
};

struct ScopedValidationSuppress {
    explicit ScopedValidationSuppress(ValidationState &state) noexcept : m_state(state) {
        m_state.suppress.store(true);
    }

    ~ScopedValidationSuppress() noexcept { m_state.suppress.store(false); }

    ScopedValidationSuppress(ScopedValidationSuppress const &) = delete;
    ScopedValidationSuppress &operator=(ScopedValidationSuppress const &) = delete;

  private:
    ValidationState &m_state;
};

struct VmaSnapshot {
    uint32_t allocationCount = 0u;
    vk::DeviceSize allocationBytes = 0u;

    [[nodiscard]] bool operator==(VmaSnapshot const &) const = default;
};

struct MemorySpan {
    vk::DeviceMemory memory;
    vk::DeviceSize offset;
    vk::DeviceSize size;
};

[[nodiscard]] inline VmaSnapshot snapshot_vma(VmaAllocator const allocator) noexcept {
    VmaTotalStatistics stats{};
    vmaCalculateStatistics(allocator, &stats);
    return VmaSnapshot{
        .allocationCount = stats.total.statistics.allocationCount,
        .allocationBytes = stats.total.statistics.allocationBytes,
    };
}

[[nodiscard]] inline MemorySpan allocation_span(VmaAllocator const allocator, VmaAllocation const allocation) noexcept {
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation, &info);
    return MemorySpan{.memory = info.deviceMemory, .offset = info.offset, .size = info.size};
}

[[nodiscard]] inline bool spans_overlap(MemorySpan const a, MemorySpan const b) noexcept {
    if (a.memory != b.memory) {
        return false;
    }
    return a.offset < (b.offset + b.size) && b.offset < (a.offset + a.size);
}

[[nodiscard]] inline vk::MemoryPropertyFlags allocation_memory_flags(vk::PhysicalDevice const physicalDevice,
                                                                     VmaAllocator const allocator,
                                                                     VmaAllocation const allocation) noexcept {
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation, &info);
    auto const memoryProps = physicalDevice.getMemoryProperties();
    return memoryProps.memoryTypes[info.memoryType].propertyFlags;
}

[[nodiscard]] inline bool has_device_only_memory_type(vk::PhysicalDevice const physicalDevice,
                                                      uint32_t const memoryTypeBits) noexcept {
    auto const memoryProps = physicalDevice.getMemoryProperties();
    for (uint32_t i = 0; i < memoryProps.memoryTypeCount; ++i) {
        if ((memoryTypeBits & (1u << i)) == 0u) {
            continue;
        }
        auto const flags = memoryProps.memoryTypes[i].propertyFlags;
        if ((flags & vk::MemoryPropertyFlagBits::eDeviceLocal) && !(flags & vk::MemoryPropertyFlagBits::eHostVisible)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] inline vk::DeviceSize total_memory_bytes(vk::PhysicalDevice const physicalDevice) noexcept {
    auto const memoryProps = physicalDevice.getMemoryProperties();
    vk::DeviceSize total = 0u;
    for (uint32_t i = 0; i < memoryProps.memoryHeapCount; ++i) {
        total += memoryProps.memoryHeaps[i].size;
    }
    return total;
}

[[nodiscard]] inline ImageDescription make_image_desc(vk::Format const format, vk::Extent3D const extent,
                                                      uint32_t const mipLevels = 1u, uint32_t const arrayLayers = 1u,
                                                      vk::ImageType const type = vk::ImageType::e2D) noexcept {
    return ImageDescription{
        .flags = {},
        .type = type,
        .format = format,
        .extent = extent,
        .mipLevels = mipLevels,
        .arrayLayers = arrayLayers,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
    };
}

[[nodiscard]] inline BufferDescription make_buffer_desc(vk::DeviceSize const size) noexcept {
    return BufferDescription{.flags = {}, .size = size};
}

[[nodiscard]] inline ImageViewDescription make_image_view_desc(vk::ImageViewType const type, vk::Format const format,
                                                               vk::ImageAspectFlags const aspect,
                                                               uint32_t const mipLevels = 1u,
                                                               uint32_t const arrayLayers = 1u,
                                                               uint32_t const baseMip = 0u,
                                                               uint32_t const baseLayer = 0u) noexcept {
    return ImageViewDescription{
        .flags = {},
        .type = type,
        .format = format,
        .mapping = vk::ComponentMapping{},
        .subresource = vk::ImageSubresourceRange{aspect, baseMip, mipLevels, baseLayer, arrayLayers},
    };
}

class GpuTestFixture : public ::testing::Test {
  protected:
    static VKAPI_ATTR VkBool32 VKAPI_CALL debug_callback(VkDebugUtilsMessageSeverityFlagBitsEXT const severity,
                                                         VkDebugUtilsMessageTypeFlagsEXT const /*type*/,
                                                         VkDebugUtilsMessengerCallbackDataEXT const *const data,
                                                         void *const userData) {
        auto *const state = static_cast<ValidationState *>(userData);
        if ((severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) != 0 && !state->suppress.load()) {
            state->errorCount.fetch_add(1u, std::memory_order_relaxed);
            ADD_FAILURE() << "Vulkan Validation Error: " << (data != nullptr ? data->pMessage : "<null>");
        }
        return VK_FALSE;
    }

    static void SetUpTestSuite() {
        vk::ApplicationInfo const appInfo{"caldera_gpu_tests", 1u, "caldera", 1u, VK_API_VERSION_1_3};

        uint32_t layerCount = 0u;
        ASSERT_EQ(vk::enumerateInstanceLayerProperties(&layerCount, nullptr), vk::Result::eSuccess);
        std::vector<vk::LayerProperties> availableLayers(layerCount);
        ASSERT_EQ(vk::enumerateInstanceLayerProperties(&layerCount, availableLayers.data()), vk::Result::eSuccess);

        uint32_t extCount = 0u;
        ASSERT_EQ(vk::enumerateInstanceExtensionProperties(nullptr, &extCount, nullptr), vk::Result::eSuccess);
        std::vector<vk::ExtensionProperties> availableExts(extCount);
        ASSERT_EQ(vk::enumerateInstanceExtensionProperties(nullptr, &extCount, availableExts.data()),
                  vk::Result::eSuccess);

        std::vector<char const *> enabledLayers;
        if (std::ranges::any_of(availableLayers, [](vk::LayerProperties const &layer) {
                return std::strcmp(layer.layerName, "VK_LAYER_KHRONOS_validation") == 0;
            })) {
            enabledLayers.push_back("VK_LAYER_KHRONOS_validation");
        }

        std::vector<char const *> enabledExts;
        bool const hasDebugUtils = std::ranges::any_of(availableExts, [](vk::ExtensionProperties const &ext) {
            return std::strcmp(ext.extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0;
        });
        if (hasDebugUtils) {
            enabledExts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }

        vk::InstanceCreateInfo instanceInfo{};
        instanceInfo.pApplicationInfo = &appInfo;
        instanceInfo.enabledLayerCount = static_cast<uint32_t>(enabledLayers.size());
        instanceInfo.ppEnabledLayerNames = enabledLayers.data();
        instanceInfo.enabledExtensionCount = static_cast<uint32_t>(enabledExts.size());
        instanceInfo.ppEnabledExtensionNames = enabledExts.data();

        ASSERT_EQ(vk::createInstance(&instanceInfo, nullptr, &s_instance), vk::Result::eSuccess);

        if (hasDebugUtils) {
            auto const createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s_instance, "vkCreateDebugUtilsMessengerEXT"));
            if (createMessenger != nullptr) {
                VkDebugUtilsMessengerCreateInfoEXT const dbgInfo{
                    .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
                    .pNext = nullptr,
                    .flags = 0,
                    .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                                       VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
                    .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                   VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
                    .pfnUserCallback = &debug_callback,
                    .pUserData = &s_validation,
                };
                ASSERT_EQ(createMessenger(s_instance, &dbgInfo, nullptr, &s_messenger), VK_SUCCESS);
            }
        }

        uint32_t devCount = 0u;
        ASSERT_EQ(s_instance.enumeratePhysicalDevices(&devCount, nullptr), vk::Result::eSuccess);
        ASSERT_GT(devCount, 0u) << "No Vulkan physical devices available";
        std::vector<vk::PhysicalDevice> devices(devCount);
        ASSERT_EQ(s_instance.enumeratePhysicalDevices(&devCount, devices.data()), vk::Result::eSuccess);

        s_physicalDevice = pick_physical_device(devices);
        ASSERT_TRUE(static_cast<bool>(s_physicalDevice)) << "No suitable Vulkan 1.3 physical device found";
        s_families = pick_queue_families(s_physicalDevice);
    }

    static void TearDownTestSuite() {
        if (s_messenger != VK_NULL_HANDLE) {
            auto const destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(s_instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyMessenger != nullptr) {
                destroyMessenger(s_instance, s_messenger, nullptr);
            }
            s_messenger = VK_NULL_HANDLE;
        }
        if (s_instance) {
            s_instance.destroy();
            s_instance = vk::Instance{};
        }
        s_physicalDevice = vk::PhysicalDevice{};
    }

    void SetUp() override {
        ASSERT_TRUE(static_cast<bool>(s_physicalDevice));

        s_validation.errorCount.store(0u);
        s_validation.suppress.store(false);

        std::vector<uint32_t> uniqueFamilies{s_families.graphics, s_families.transfer, s_families.compute};
        std::ranges::sort(uniqueFamilies);
        auto const [eraseFirst, eraseLast] = std::ranges::unique(uniqueFamilies);
        uniqueFamilies.erase(eraseFirst, eraseLast);

        float const priority = 1.0f;
        std::vector<vk::DeviceQueueCreateInfo> queueInfos;
        queueInfos.reserve(uniqueFamilies.size());
        for (uint32_t const familyIdx : uniqueFamilies) {
            queueInfos.emplace_back(vk::DeviceQueueCreateFlags{}, familyIdx, 1u, &priority);
        }

        vk::PhysicalDeviceVulkan13Features supported13{};
        vk::PhysicalDeviceFeatures2 supportedFeatures{};
        supportedFeatures.pNext = &supported13;
        s_physicalDevice.getFeatures2(&supportedFeatures);

        vk::PhysicalDeviceVulkan13Features enabled13{};
        enabled13.synchronization2 = supported13.synchronization2;
        enabled13.dynamicRendering = supported13.dynamicRendering;

        vk::DeviceCreateInfo devInfo{};
        devInfo.pNext = &enabled13;
        devInfo.queueCreateInfoCount = static_cast<uint32_t>(queueInfos.size());
        devInfo.pQueueCreateInfos = queueInfos.data();

        ASSERT_EQ(s_physicalDevice.createDevice(&devInfo, nullptr, &m_device), vk::Result::eSuccess);
        m_device.getQueue(s_families.graphics, 0u, &m_graphicsQueue);

        vk::CommandPoolCreateInfo const poolInfo{vk::CommandPoolCreateFlagBits::eResetCommandBuffer,
                                                 s_families.graphics};
        ASSERT_EQ(m_device.createCommandPool(&poolInfo, nullptr, &m_commandPool), vk::Result::eSuccess);

        VmaAllocatorCreateInfo const vmaInfo{
            .flags = 0,
            .physicalDevice = s_physicalDevice,
            .device = m_device,
            .preferredLargeHeapBlockSize = 0,
            .pAllocationCallbacks = nullptr,
            .pDeviceMemoryCallbacks = nullptr,
            .pHeapSizeLimit = nullptr,
            .pVulkanFunctions = nullptr,
            .instance = s_instance,
            .vulkanApiVersion = VK_API_VERSION_1_3,
            .pTypeExternalMemoryHandleTypes = nullptr,
        };
        ASSERT_EQ(vmaCreateAllocator(&vmaInfo, &m_vma), VK_SUCCESS);
    }

    void TearDown() override {
        if (m_device) {
            ASSERT_EQ(vkDeviceWaitIdle(m_device), VK_SUCCESS);
        }

        if (m_vma != nullptr) {
            vmaDestroyAllocator(m_vma);
            m_vma = nullptr;
        }
        if (m_commandPool) {
            m_device.destroyCommandPool(m_commandPool);
            m_commandPool = vk::CommandPool{};
        }
        if (m_device) {
            m_device.destroy();
            m_device = vk::Device{};
        }

        EXPECT_EQ(s_validation.errorCount.load(), 0u);
    }

    [[nodiscard]] VmaSnapshot current_vma_stats() const noexcept { return snapshot_vma(m_vma); }

    [[nodiscard]] vk::Format pick_supported_depth_stencil_format() const noexcept {
        constexpr std::array candidates{vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint,
                                        vk::Format::eD16UnormS8Uint};
        for (auto const fmt : candidates) {
            auto const props = s_physicalDevice.getFormatProperties(fmt);
            if (props.optimalTilingFeatures & vk::FormatFeatureFlagBits::eDepthStencilAttachment) {
                return fmt;
            }
        }
        return vk::Format::eUndefined;
    }

    [[nodiscard]] vk::Format find_unsupported_color_attachment_format() const noexcept {
        constexpr std::array candidates{
            vk::Format::eBc1RgbaUnormBlock,
            vk::Format::eBc7UnormBlock,
            vk::Format::eEtc2R8G8B8UnormBlock,
            vk::Format::eAstc4x4UnormBlock,
            vk::Format::eR64G64B64A64Sfloat,
        };
        for (auto const fmt : candidates) {
            vk::ImageFormatProperties fmtProps{};
            auto const rCode = s_physicalDevice.getImageFormatProperties(
                fmt, vk::ImageType::e2D, vk::ImageTiling::eOptimal, vk::ImageUsageFlagBits::eColorAttachment,
                vk::ImageCreateFlags{}, &fmtProps);
            if (rCode == vk::Result::eErrorFormatNotSupported) {
                return fmt;
            }
        }
        return vk::Format::eUndefined;
    }

    template <class RecordFn> void submit_immediate(RecordFn &&recordFn) {
        vk::CommandBufferAllocateInfo const allocInfo{m_commandPool, vk::CommandBufferLevel::ePrimary, 1u};
        vk::CommandBuffer cmd{};
        ASSERT_EQ(m_device.allocateCommandBuffers(&allocInfo, &cmd), vk::Result::eSuccess);

        vk::CommandBufferBeginInfo const beginInfo{vk::CommandBufferUsageFlagBits::eOneTimeSubmit};
        ASSERT_EQ(cmd.begin(&beginInfo), vk::Result::eSuccess);
        recordFn(cmd);
        ASSERT_EQ(vkEndCommandBuffer(cmd), VK_SUCCESS);

        vk::SubmitInfo submitInfo{};
        submitInfo.commandBufferCount = 1u;
        submitInfo.pCommandBuffers = &cmd;
        ASSERT_EQ(m_graphicsQueue.submit(1u, &submitInfo, vk::Fence{}), vk::Result::eSuccess);
        ASSERT_EQ(vkQueueWaitIdle(m_graphicsQueue), VK_SUCCESS);

        m_device.freeCommandBuffers(m_commandPool, 1u, &cmd);
    }

    static inline vk::Instance s_instance{};
    static inline VkDebugUtilsMessengerEXT s_messenger = VK_NULL_HANDLE;
    static inline vk::PhysicalDevice s_physicalDevice{};
    static inline FamilyNumbers s_families{};
    static inline ValidationState s_validation{};

    vk::Device m_device{};
    vk::Queue m_graphicsQueue{};
    vk::CommandPool m_commandPool{};
    VmaAllocator m_vma = nullptr;

  private:
    [[nodiscard]] static bool has_graphics_queue(vk::PhysicalDevice const dev) {
        uint32_t count = 0u;
        dev.getQueueFamilyProperties(&count, nullptr);
        std::vector<vk::QueueFamilyProperties> props(count);
        dev.getQueueFamilyProperties(&count, props.data());
        return std::ranges::any_of(props, [](vk::QueueFamilyProperties const &p) {
            return static_cast<bool>(p.queueFlags & vk::QueueFlagBits::eGraphics);
        });
    }

    [[nodiscard]] static vk::PhysicalDevice pick_physical_device(std::vector<vk::PhysicalDevice> const &devices) {
        vk::PhysicalDevice fallback{};
        for (auto const dev : devices) {
            auto const props = dev.getProperties();
            if (props.apiVersion < VK_API_VERSION_1_3) {
                continue;
            }
            if (!has_graphics_queue(dev)) {
                continue;
            }
            if (props.deviceType == vk::PhysicalDeviceType::eDiscreteGpu) {
                return dev;
            }
            if (!fallback) {
                fallback = dev;
            }
        }
        return fallback;
    }

    [[nodiscard]] static FamilyNumbers pick_queue_families(vk::PhysicalDevice const dev) {
        uint32_t count = 0u;
        dev.getQueueFamilyProperties(&count, nullptr);
        std::vector<vk::QueueFamilyProperties> props(count);
        dev.getQueueFamilyProperties(&count, props.data());

        uint32_t graphics = UINT32_MAX;
        uint32_t compute = UINT32_MAX;
        uint32_t transfer = UINT32_MAX;

        for (uint32_t i = 0; i < count; ++i) {
            auto const flags = props[i].queueFlags;
            if (graphics == UINT32_MAX && (flags & vk::QueueFlagBits::eGraphics)) {
                graphics = i;
            }
            if ((flags & vk::QueueFlagBits::eCompute) && !(flags & vk::QueueFlagBits::eGraphics)) {
                compute = i;
            }
            if ((flags & vk::QueueFlagBits::eTransfer) && !(flags & vk::QueueFlagBits::eGraphics) &&
                !(flags & vk::QueueFlagBits::eCompute)) {
                transfer = i;
            }
        }

        if (compute == UINT32_MAX) {
            compute = graphics;
        }
        if (transfer == UINT32_MAX) {
            transfer = graphics;
        }
        return FamilyNumbers{.graphics = graphics, .transfer = transfer, .compute = compute};
    }
};
} // namespace caldera::test