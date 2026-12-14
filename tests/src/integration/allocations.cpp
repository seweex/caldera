#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <vector>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/caldera.hpp>
#include <caldera/detail/graph_allocator.hpp>

namespace {
namespace detail = caldera::detail;

using caldera::BufferDescription;
using caldera::BufferID;
using caldera::FamilyNumbers;
using caldera::FamilyType;
using caldera::GraphIR;
using caldera::ImageDescription;
using caldera::ImageID;
using caldera::ImageViewDescription;

struct ValidationState {
    std::atomic<uint32_t> errorCount{0};
    std::atomic<bool> suppress{false};
};

struct VmaSnapshot {
    uint32_t allocationCount = 0;
    vk::DeviceSize allocationBytes = 0;

    bool operator==(VmaSnapshot const &) const = default;
};

struct MemorySpan {
    vk::DeviceMemory memory;
    vk::DeviceSize offset;
    vk::DeviceSize size;
};

struct ScopedGraphResources {
    detail::GraphAllocator *allocator = nullptr;
    detail::GraphResources resources{};

    ~ScopedGraphResources() { release(); }

    void release() {
        if (allocator != nullptr) {
            allocator->deallocate(resources);
            allocator = nullptr;
        }
    }
};

[[nodiscard]] VmaSnapshot snapshot_vma(VmaAllocator const allocator) noexcept {
    VmaTotalStatistics stats{};
    vmaCalculateStatistics(allocator, &stats);
    return VmaSnapshot{
        .allocationCount = stats.total.statistics.allocationCount,
        .allocationBytes = stats.total.statistics.allocationBytes,
    };
}

[[nodiscard]] MemorySpan allocation_span(VmaAllocator const allocator, VmaAllocation const allocation) noexcept {
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation, &info);
    return MemorySpan{.memory = info.deviceMemory, .offset = info.offset, .size = info.size};
}

[[nodiscard]] bool spans_overlap(MemorySpan const a, MemorySpan const b) noexcept {
    if (a.memory != b.memory) {
        return false;
    }
    return a.offset < (b.offset + b.size) && b.offset < (a.offset + a.size);
}

[[nodiscard]] vk::MemoryPropertyFlags allocation_memory_flags(vk::PhysicalDevice const physicalDevice,
                                                              VmaAllocator const allocator,
                                                              VmaAllocation const allocation) noexcept {
    VmaAllocationInfo info{};
    vmaGetAllocationInfo(allocator, allocation, &info);
    auto const memoryProps = physicalDevice.getMemoryProperties();
    return memoryProps.memoryTypes[info.memoryType].propertyFlags;
}

[[nodiscard]] bool has_device_only_memory_type(vk::PhysicalDevice const physicalDevice,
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

[[nodiscard]] vk::DeviceSize total_memory_bytes(vk::PhysicalDevice const physicalDevice) noexcept {
    auto const memoryProps = physicalDevice.getMemoryProperties();
    vk::DeviceSize total = 0;
    for (uint32_t i = 0; i < memoryProps.memoryHeapCount; ++i) {
        total += memoryProps.memoryHeaps[i].size;
    }
    return total;
}

[[nodiscard]] ImageDescription make_image_desc(vk::Format const format, vk::Extent3D const extent,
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

[[nodiscard]] BufferDescription make_buffer_desc(vk::DeviceSize const size) noexcept {
    return BufferDescription{.flags = {}, .size = size};
}

[[nodiscard]] detail::ImageTrackedInfo make_image_tracking(vk::ImageUsageFlags const usages,
                                                           vk::ImageAspectFlags const aspect = vk::ImageAspectFlagBits::eColor,
                                                           uint32_t const firstPass = 0u,
                                                           uint32_t const lastPass = 0u,
                                                           FamilyType const family = FamilyType::graphics) noexcept {
    detail::ImageTouch const first{
        .stages = {},
        .access = {},
        .layout = vk::ImageLayout::eUndefined,
        .family = family,
        .passIdx = firstPass,
    };
    detail::ImageTouch const last{
        .stages = {},
        .access = {},
        .layout = vk::ImageLayout::eUndefined,
        .family = family,
        .passIdx = lastPass,
    };
    return detail::ImageTrackedInfo{
        .firstTouch = first,
        .lastTouch = last,
        .usages = usages,
        .aspect = aspect,
    };
}

[[nodiscard]] detail::BufferTrackedInfo make_buffer_tracking(vk::BufferUsageFlags const usages,
                                                             uint8_t const mappedAccessPercentage = 0u,
                                                             bool const hasRandomMappedAccess = false,
                                                             bool const hasMappedReading = false,
                                                             uint32_t const firstPass = 0u,
                                                             uint32_t const lastPass = 0u,
                                                             FamilyType const family = FamilyType::graphics) noexcept {
    detail::BufferTouch const first{
        .stages = {},
        .access = {},
        .family = family,
        .passIdx = firstPass,
    };
    detail::BufferTouch const last{
        .stages = {},
        .access = {},
        .family = family,
        .passIdx = lastPass,
    };
    return detail::BufferTrackedInfo{
        .firstTouch = first,
        .lastTouch = last,
        .usages = usages,
        .mappedAccessPercentage = mappedAccessPercentage,
        .hasRandomMappedAccess = hasRandomMappedAccess,
        .hasMappedReading = hasMappedReading,
    };
}

void push_image_view_request(GraphIR &ir, uint32_t const imageIdx, vk::ImageViewType const type,
                             vk::Format const format, vk::ImageAspectFlags const aspect,
                             uint32_t const mipLevels = 1u, uint32_t const arrayLayers = 1u,
                             uint32_t const baseMip = 0u, uint32_t const baseLayer = 0u) {
    ir.imageViewRequests.push_back(detail::ImageViewRequest{
        .image = ImageID{.isTransient = 1, .index = imageIdx},
        .passIdx = 0u,
        .description =
            ImageViewDescription{
                .flags = {},
                .type = type,
                .format = format,
                .mapping = vk::ComponentMapping{},
                .subresource = vk::ImageSubresourceRange{aspect, baseMip, mipLevels, baseLayer, arrayLayers},
            },
    });
}

class GraphAllocation : public ::testing::Test {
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
        vk::ApplicationInfo const appInfo{"caldera_allocation_tests", 1u, "caldera", 1u, VK_API_VERSION_1_3};

        uint32_t layerCount = 0;
        ASSERT_EQ(vk::enumerateInstanceLayerProperties(&layerCount, nullptr), vk::Result::eSuccess);
        std::vector<vk::LayerProperties> availableLayers(layerCount);
        ASSERT_EQ(vk::enumerateInstanceLayerProperties(&layerCount, availableLayers.data()), vk::Result::eSuccess);

        uint32_t extCount = 0;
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

        uint32_t devCount = 0;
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
    }

    void SetUp() override {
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

        vk::DeviceCreateInfo devInfo{};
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

        m_allocator.emplace(m_device, m_vma, s_families);
    }

    void TearDown() override {
        if (m_device) {
            ASSERT_EQ(vkDeviceWaitIdle(m_device), VK_SUCCESS);
        }

        m_allocator.reset();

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

    [[nodiscard]] static bool has_graphics_queue(vk::PhysicalDevice const dev) {
        uint32_t count = 0;
        dev.getQueueFamilyProperties(&count, nullptr);
        std::vector<vk::QueueFamilyProperties> props(count);
        dev.getQueueFamilyProperties(&count, props.data());
        return std::ranges::any_of(props, [](vk::QueueFamilyProperties const &p) {
            return static_cast<bool>(p.queueFlags & vk::QueueFlagBits::eGraphics);
        });
    }

    [[nodiscard]] static FamilyNumbers pick_queue_families(vk::PhysicalDevice const dev) {
        uint32_t count = 0;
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
    std::optional<detail::GraphAllocator> m_allocator;
};
} // namespace

TEST_F(GraphAllocation, AllocateCreatesExactResourceCountsWithMatchingParameters) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 128u, 1u}, 4u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled));

    ir.transientImages.push_back(
        make_image_desc(vk::Format::eR16G16B16A16Sfloat, vk::Extent3D{64u, 64u, 1u}, 2u, 6u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eTransferDst));

    ir.transientImages.push_back(make_image_desc(vk::Format::eD32Sfloat, vk::Extent3D{128u, 128u, 1u}, 1u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 2u},
                     make_image_tracking(vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth));

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst));

    ir.transientBuffers.push_back(make_buffer_desc(65536u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eUniformBuffer | vk::BufferUsageFlagBits::eTransferSrc));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    ASSERT_EQ(guard.resources.transientImages.size(), ir.transientImages.size());
    ASSERT_EQ(guard.resources.transientBuffers.size(), ir.transientBuffers.size());

    for (uint32_t i = 0; i < ir.transientImages.size(); ++i) {
        auto const &desc = ir.transientImages[i];
        auto const &tracked = imgTrack.at(ImageID{.isTransient = 1, .index = i});
        auto const handle = guard.resources.transientImages[i].handle;
        ASSERT_TRUE(static_cast<bool>(handle));

        uint32_t const family = s_families.get(tracked.firstTouch.family);
        vk::ImageCreateInfo const refInfo{
            desc.flags,   desc.type,      desc.format,  desc.extent,           desc.mipLevels,
            desc.arrayLayers, desc.samples, desc.tiling, tracked.usages,        vk::SharingMode::eExclusive,
            1u,           &family,        vk::ImageLayout::eUndefined,
        };
        vk::Image refImg{};
        ASSERT_EQ(m_device.createImage(&refInfo, nullptr, &refImg), vk::Result::eSuccess);

        vk::MemoryRequirements expectedReq{};
        vk::MemoryRequirements actualReq{};
        m_device.getImageMemoryRequirements(refImg, &expectedReq);
        m_device.getImageMemoryRequirements(handle, &actualReq);
        m_device.destroyImage(refImg);

        EXPECT_EQ(actualReq.size, expectedReq.size);
        EXPECT_EQ(actualReq.alignment, expectedReq.alignment);
        EXPECT_EQ(actualReq.memoryTypeBits, expectedReq.memoryTypeBits);

        auto const viewType = desc.arrayLayers > 1u ? vk::ImageViewType::e2DArray : vk::ImageViewType::e2D;
        vk::ImageViewCreateInfo const probeInfo{
            vk::ImageViewCreateFlags{},
            handle,
            viewType,
            desc.format,
            vk::ComponentMapping{},
            vk::ImageSubresourceRange{tracked.aspect, 0u, desc.mipLevels, 0u, desc.arrayLayers},
        };
        vk::ImageView probeView{};
        ASSERT_EQ(m_device.createImageView(&probeInfo, nullptr, &probeView), vk::Result::eSuccess);
        m_device.destroyImageView(probeView);
    }

    for (uint32_t i = 0; i < ir.transientBuffers.size(); ++i) {
        auto const &desc = ir.transientBuffers[i];
        auto const &tracked = bufTrack.at(BufferID{.isTransient = 1, .index = i});
        auto const handle = guard.resources.transientBuffers[i].handle;
        ASSERT_TRUE(static_cast<bool>(handle));

        uint32_t const family = s_families.get(tracked.firstTouch.family);
        vk::BufferCreateInfo const refInfo{desc.flags, desc.size, tracked.usages, vk::SharingMode::eExclusive, 1u,
                                           &family};
        vk::Buffer refBuf{};
        ASSERT_EQ(m_device.createBuffer(&refInfo, nullptr, &refBuf), vk::Result::eSuccess);

        vk::MemoryRequirements expectedReq{};
        vk::MemoryRequirements actualReq{};
        m_device.getBufferMemoryRequirements(refBuf, &expectedReq);
        m_device.getBufferMemoryRequirements(handle, &actualReq);
        m_device.destroyBuffer(refBuf);

        EXPECT_EQ(actualReq.size, expectedReq.size);
        EXPECT_EQ(actualReq.alignment, expectedReq.alignment);
        EXPECT_EQ(actualReq.memoryTypeBits, expectedReq.memoryTypeBits);
    }
}

TEST_F(GraphAllocation, AllocatedResourcesIncludeAllTrackedUsageFlags) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    auto const allImageUsages = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
                                vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eTransferSrc |
                                vk::ImageUsageFlagBits::eTransferDst;
    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{64u, 64u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u}, make_image_tracking(allImageUsages));

    auto const allBufferUsages = vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eTransferDst |
                                 vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eUniformBuffer |
                                 vk::BufferUsageFlagBits::eVertexBuffer | vk::BufferUsageFlagBits::eIndexBuffer;
    ir.transientBuffers.push_back(make_buffer_desc(1024u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u}, make_buffer_tracking(allBufferUsages));

    ir.transientBuffers.push_back(make_buffer_desc(1024u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eTransferDst));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    auto const image = guard.resources.transientImages[0].handle;
    auto const buf0 = guard.resources.transientBuffers[0].handle;
    auto const buf1 = guard.resources.transientBuffers[1].handle;

    vk::ImageViewUsageCreateInfo viewUsage{vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
                                           vk::ImageUsageFlagBits::eStorage};
    vk::ImageViewCreateInfo viewInfo{
        vk::ImageViewCreateFlags{},
        image,
        vk::ImageViewType::e2D,
        vk::Format::eR8G8B8A8Unorm,
        vk::ComponentMapping{},
        vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0u, 1u, 0u, 1u},
    };
    viewInfo.pNext = &viewUsage;

    vk::ImageView probeView{};
    ASSERT_EQ(m_device.createImageView(&viewInfo, nullptr, &probeView), vk::Result::eSuccess);
    m_device.destroyImageView(probeView);

    std::array<vk::DescriptorSetLayoutBinding, 2> bindings{};
    bindings[0].binding = 0u;
    bindings[0].descriptorType = vk::DescriptorType::eUniformBuffer;
    bindings[0].descriptorCount = 1u;
    bindings[0].stageFlags = vk::ShaderStageFlagBits::eCompute;
    bindings[1].binding = 1u;
    bindings[1].descriptorType = vk::DescriptorType::eStorageBuffer;
    bindings[1].descriptorCount = 1u;
    bindings[1].stageFlags = vk::ShaderStageFlagBits::eCompute;

    vk::DescriptorSetLayoutCreateInfo dslInfo{};
    dslInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    dslInfo.pBindings = bindings.data();
    vk::DescriptorSetLayout dsl{};
    ASSERT_EQ(m_device.createDescriptorSetLayout(&dslInfo, nullptr, &dsl), vk::Result::eSuccess);

    std::array<vk::DescriptorPoolSize, 2> poolSizes{
        vk::DescriptorPoolSize{vk::DescriptorType::eUniformBuffer, 1u},
        vk::DescriptorPoolSize{vk::DescriptorType::eStorageBuffer, 1u},
    };
    vk::DescriptorPoolCreateInfo dpInfo{};
    dpInfo.maxSets = 1u;
    dpInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    dpInfo.pPoolSizes = poolSizes.data();
    vk::DescriptorPool pool{};
    ASSERT_EQ(m_device.createDescriptorPool(&dpInfo, nullptr, &pool), vk::Result::eSuccess);

    vk::DescriptorSetAllocateInfo dsAllocInfo{};
    dsAllocInfo.descriptorPool = pool;
    dsAllocInfo.descriptorSetCount = 1u;
    dsAllocInfo.pSetLayouts = &dsl;
    vk::DescriptorSet ds{};
    ASSERT_EQ(m_device.allocateDescriptorSets(&dsAllocInfo, &ds), vk::Result::eSuccess);

    vk::DescriptorBufferInfo const bufInfo{buf0, 0u, 1024u};
    std::array<vk::WriteDescriptorSet, 2> writes{};
    writes[0].dstSet = ds;
    writes[0].dstBinding = 0u;
    writes[0].descriptorCount = 1u;
    writes[0].descriptorType = vk::DescriptorType::eUniformBuffer;
    writes[0].pBufferInfo = &bufInfo;
    writes[1].dstSet = ds;
    writes[1].dstBinding = 1u;
    writes[1].descriptorCount = 1u;
    writes[1].descriptorType = vk::DescriptorType::eStorageBuffer;
    writes[1].pBufferInfo = &bufInfo;
    m_device.updateDescriptorSets(static_cast<uint32_t>(writes.size()), writes.data(), 0u, nullptr);

    m_device.destroyDescriptorPool(pool);
    m_device.destroyDescriptorSetLayout(dsl);

    submit_immediate([&](vk::CommandBuffer const cmd) {
        vk::ImageSubresourceRange const range{vk::ImageAspectFlagBits::eColor, 0u, 1u, 0u, 1u};

        vk::ImageMemoryBarrier toDst{};
        toDst.dstAccessMask = vk::AccessFlagBits::eTransferWrite;
        toDst.oldLayout = vk::ImageLayout::eUndefined;
        toDst.newLayout = vk::ImageLayout::eTransferDstOptimal;
        toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDst.image = image;
        toDst.subresourceRange = range;
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTopOfPipe, vk::PipelineStageFlagBits::eTransfer,
                            vk::DependencyFlags{}, 0u, nullptr, 0u, nullptr, 1u, &toDst);

        vk::ClearColorValue const clearColor{std::array<float, 4>{0.f, 0.f, 0.f, 1.f}};
        cmd.clearColorImage(image, vk::ImageLayout::eTransferDstOptimal, &clearColor, 1u, &range);

        vk::ImageMemoryBarrier toSrc = toDst;
        toSrc.srcAccessMask = vk::AccessFlagBits::eTransferWrite;
        toSrc.dstAccessMask = vk::AccessFlagBits::eTransferRead;
        toSrc.oldLayout = vk::ImageLayout::eTransferDstOptimal;
        toSrc.newLayout = vk::ImageLayout::eTransferSrcOptimal;
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                            vk::DependencyFlags{}, 0u, nullptr, 0u, nullptr, 1u, &toSrc);

        vk::BufferImageCopy const imgToBuf{
            0u, 0u, 0u, vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0u, 0u, 1u},
            vk::Offset3D{0, 0, 0}, vk::Extent3D{16u, 16u, 1u},
        };
        cmd.copyImageToBuffer(image, vk::ImageLayout::eTransferSrcOptimal, buf0, 1u, &imgToBuf);

        vk::MemoryBarrier const memBar{vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eTransferRead};
        cmd.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer, vk::PipelineStageFlagBits::eTransfer,
                            vk::DependencyFlags{}, 1u, &memBar, 0u, nullptr, 0u, nullptr);

        vk::BufferCopy const copyRegion{0u, 0u, 1024u};
        cmd.copyBuffer(buf0, buf1, 1u, &copyRegion);

        vk::DeviceSize const vertexOffset = 0u;
        cmd.bindVertexBuffers(0u, 1u, &buf0, &vertexOffset);
        cmd.bindIndexBuffer(buf0, 0u, vk::IndexType::eUint32);
    });
}

TEST_F(GraphAllocation, RequestedImageViewsMatchTypeFormatAspectAndIndices) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{64u, 64u, 1u}, 3u, 2u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled));

    ir.transientImages.push_back(make_image_desc(vk::Format::eD32Sfloat, vk::Extent3D{64u, 64u, 1u}, 1u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled,
                                         vk::ImageAspectFlagBits::eDepth));

    push_image_view_request(ir, 0u, vk::ImageViewType::e2DArray, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor, 3u, 2u);
    push_image_view_request(ir, 1u, vk::ImageViewType::e2D, vk::Format::eD32Sfloat, vk::ImageAspectFlagBits::eDepth,
                            1u, 1u);
    push_image_view_request(ir, 0u, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor, 1u, 1u);
    push_image_view_request(ir, 0u, vk::ImageViewType::e2DArray, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor, 1u, 2u);

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    ASSERT_EQ(guard.resources.transientImageViews.size(), ir.imageViewRequests.size());
    for (uint32_t i = 0; i < guard.resources.transientImageViews.size(); ++i) {
        EXPECT_TRUE(static_cast<bool>(guard.resources.transientImageViews[i].handle)) << "Null view at index " << i;
    }

    vk::AttachmentDescription colorAtt{};
    colorAtt.format = vk::Format::eR8G8B8A8Unorm;
    colorAtt.samples = vk::SampleCountFlagBits::e1;
    colorAtt.loadOp = vk::AttachmentLoadOp::eClear;
    colorAtt.storeOp = vk::AttachmentStoreOp::eDontCare;
    colorAtt.stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
    colorAtt.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    colorAtt.initialLayout = vk::ImageLayout::eUndefined;
    colorAtt.finalLayout = vk::ImageLayout::eColorAttachmentOptimal;

    vk::AttachmentDescription depthAtt{};
    depthAtt.format = vk::Format::eD32Sfloat;
    depthAtt.samples = vk::SampleCountFlagBits::e1;
    depthAtt.loadOp = vk::AttachmentLoadOp::eClear;
    depthAtt.storeOp = vk::AttachmentStoreOp::eDontCare;
    depthAtt.stencilLoadOp = vk::AttachmentLoadOp::eDontCare;
    depthAtt.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    depthAtt.initialLayout = vk::ImageLayout::eUndefined;
    depthAtt.finalLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;

    std::array attachments{colorAtt, depthAtt};
    vk::AttachmentReference const colorRef{0u, vk::ImageLayout::eColorAttachmentOptimal};
    vk::AttachmentReference const depthRef{1u, vk::ImageLayout::eDepthStencilAttachmentOptimal};
    vk::SubpassDescription subpass{};
    subpass.pipelineBindPoint = vk::PipelineBindPoint::eGraphics;
    subpass.colorAttachmentCount = 1u;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    vk::RenderPassCreateInfo rpInfo{};
    rpInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    rpInfo.pAttachments = attachments.data();
    rpInfo.subpassCount = 1u;
    rpInfo.pSubpasses = &subpass;

    vk::RenderPass colorDepthRp{};
    ASSERT_EQ(m_device.createRenderPass(&rpInfo, nullptr, &colorDepthRp), vk::Result::eSuccess);

    std::array fbViews{
        guard.resources.transientImageViews[2].handle,
        guard.resources.transientImageViews[1].handle,
    };
    vk::FramebufferCreateInfo fbInfo{};
    fbInfo.renderPass = colorDepthRp;
    fbInfo.attachmentCount = static_cast<uint32_t>(fbViews.size());
    fbInfo.pAttachments = fbViews.data();
    fbInfo.width = 64u;
    fbInfo.height = 64u;
    fbInfo.layers = 1u;

    vk::Framebuffer fbColorDepth{};
    ASSERT_EQ(m_device.createFramebuffer(&fbInfo, nullptr, &fbColorDepth), vk::Result::eSuccess);
    m_device.destroyFramebuffer(fbColorDepth);
    m_device.destroyRenderPass(colorDepthRp);

    vk::SubpassDescription arraySubpass{};
    arraySubpass.pipelineBindPoint = vk::PipelineBindPoint::eGraphics;
    arraySubpass.colorAttachmentCount = 1u;
    arraySubpass.pColorAttachments = &colorRef;

    vk::RenderPassCreateInfo arrayRpInfo{};
    arrayRpInfo.attachmentCount = 1u;
    arrayRpInfo.pAttachments = &colorAtt;
    arrayRpInfo.subpassCount = 1u;
    arrayRpInfo.pSubpasses = &arraySubpass;

    vk::RenderPass arrayRp{};
    ASSERT_EQ(m_device.createRenderPass(&arrayRpInfo, nullptr, &arrayRp), vk::Result::eSuccess);

    auto const arrayView = guard.resources.transientImageViews[3].handle;
    vk::FramebufferCreateInfo arrayFbInfo{};
    arrayFbInfo.renderPass = arrayRp;
    arrayFbInfo.attachmentCount = 1u;
    arrayFbInfo.pAttachments = &arrayView;
    arrayFbInfo.width = 64u;
    arrayFbInfo.height = 64u;
    arrayFbInfo.layers = 2u;

    vk::Framebuffer fbArray{};
    ASSERT_EQ(m_device.createFramebuffer(&arrayFbInfo, nullptr, &fbArray), vk::Result::eSuccess);
    m_device.destroyFramebuffer(fbArray);
    m_device.destroyRenderPass(arrayRp);
}

TEST_F(GraphAllocation, HostAccessedBuffersAreHostVisibleAndMappedWhileDeviceBuffersStayOnDevice) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eUniformBuffer, 80u, false, false));

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eTransferDst, 45u, true, true));

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 2u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 15u, false, false));

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 3u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    auto const &persistentCoherent = guard.resources.bufferHeaps[guard.resources.transientBuffers[0].heapIdx];
    auto const &persistentNonCoherent = guard.resources.bufferHeaps[guard.resources.transientBuffers[1].heapIdx];
    auto const &dynamicNonCoherent = guard.resources.bufferHeaps[guard.resources.transientBuffers[2].heapIdx];
    auto const &deviceOnly = guard.resources.bufferHeaps[guard.resources.transientBuffers[3].heapIdx];

    auto const flags0 = allocation_memory_flags(s_physicalDevice, m_vma, persistentCoherent.handle);
    EXPECT_TRUE(static_cast<bool>(flags0 & vk::MemoryPropertyFlagBits::eHostVisible));
    EXPECT_TRUE(static_cast<bool>(flags0 & vk::MemoryPropertyFlagBits::eHostCoherent));
    ASSERT_NE(persistentCoherent.mapped, nullptr);
    std::memset(persistentCoherent.mapped, 0x5A, 256u);

    auto const flags1 = allocation_memory_flags(s_physicalDevice, m_vma, persistentNonCoherent.handle);
    EXPECT_TRUE(static_cast<bool>(flags1 & vk::MemoryPropertyFlagBits::eHostVisible));
    ASSERT_NE(persistentNonCoherent.mapped, nullptr);
    std::memset(persistentNonCoherent.mapped, 0xA5, 256u);
    EXPECT_EQ(vmaFlushAllocation(m_vma, persistentNonCoherent.handle, 0u, 256u), VK_SUCCESS);

    auto const flags2 = allocation_memory_flags(s_physicalDevice, m_vma, dynamicNonCoherent.handle);
    EXPECT_TRUE(static_cast<bool>(flags2 & vk::MemoryPropertyFlagBits::eHostVisible));
    EXPECT_EQ(dynamicNonCoherent.mapped, nullptr);
    void *mappedPtr = nullptr;
    ASSERT_EQ(vmaMapMemory(m_vma, dynamicNonCoherent.handle, &mappedPtr), VK_SUCCESS);
    ASSERT_NE(mappedPtr, nullptr);
    std::memset(mappedPtr, 0x3C, 256u);
    vmaUnmapMemory(m_vma, dynamicNonCoherent.handle);

    auto const flags3 = allocation_memory_flags(s_physicalDevice, m_vma, deviceOnly.handle);
    EXPECT_EQ(deviceOnly.mapped, nullptr);
    EXPECT_TRUE(static_cast<bool>(flags3 & vk::MemoryPropertyFlagBits::eDeviceLocal));

    vk::MemoryRequirements devBufReq{};
    m_device.getBufferMemoryRequirements(guard.resources.transientBuffers[3].handle, &devBufReq);
    if (has_device_only_memory_type(s_physicalDevice, devBufReq.memoryTypeBits)) {
        EXPECT_FALSE(static_cast<bool>(flags3 & vk::MemoryPropertyFlagBits::eHostVisible));
    }
}

TEST_F(GraphAllocation, HeapIndicesPointToValidHeapsAndCountMatchesAllocatorPolicy) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{64u, 64u, 1u}));
    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{1024u, 1024u, 1u}));
    ir.transientImages.push_back(make_image_desc(vk::Format::eR16G16B16A16Sfloat, vk::Extent3D{128u, 128u, 1u}));

    for (uint32_t i = 0; i < ir.transientImages.size(); ++i) {
        imgTrack.emplace(ImageID{.isTransient = 1, .index = i},
                         make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
                                             vk::ImageAspectFlagBits::eColor, i, i));
    }

    for (uint32_t i = 0; i < 3u; ++i) {
        ir.transientBuffers.push_back(make_buffer_desc(4096u * (i + 1u)));
        bufTrack.emplace(BufferID{.isTransient = 1, .index = i},
                         make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, i, i));
    }

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    EXPECT_EQ(guard.resources.imageHeaps.size(), ir.transientImages.size());
    EXPECT_EQ(guard.resources.bufferHeaps.size(), ir.transientBuffers.size());

    for (uint32_t i = 0; i < guard.resources.transientImages.size(); ++i) {
        auto const heapIdx = guard.resources.transientImages[i].heapIdx;
        ASSERT_LT(heapIdx, guard.resources.imageHeaps.size());

        auto const &heap = guard.resources.imageHeaps[heapIdx];
        ASSERT_NE(heap.handle, nullptr);
        EXPECT_TRUE(static_cast<bool>(heap.memory));

        VmaAllocationInfo info{};
        vmaGetAllocationInfo(m_vma, heap.handle, &info);
        EXPECT_EQ(heap.memory, vk::DeviceMemory{info.deviceMemory});
        EXPECT_EQ(heap.mapped, info.pMappedData);
    }

    for (uint32_t i = 0; i < guard.resources.transientBuffers.size(); ++i) {
        auto const heapIdx = guard.resources.transientBuffers[i].heapIdx;
        ASSERT_LT(heapIdx, guard.resources.bufferHeaps.size());

        auto const &heap = guard.resources.bufferHeaps[heapIdx];
        ASSERT_NE(heap.handle, nullptr);
        EXPECT_TRUE(static_cast<bool>(heap.memory));

        VmaAllocationInfo info{};
        vmaGetAllocationInfo(m_vma, heap.handle, &info);
        EXPECT_EQ(heap.memory, vk::DeviceMemory{info.deviceMemory});
        EXPECT_EQ(heap.mapped, info.pMappedData);
    }
}

TEST_F(GraphAllocation, OverlappingLifetimesDoNotShareMemory) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    for (uint32_t i = 0; i < 3u; ++i) {
        ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 256u, 1u}));
        ir.transientBuffers.push_back(make_buffer_desc(65536u));
    }

    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment, vk::ImageAspectFlagBits::eColor, 0u, 2u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment, vk::ImageAspectFlagBits::eColor, 1u, 3u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 2u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment, vk::ImageAspectFlagBits::eColor, 2u, 4u));

    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, 0u, 2u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, 1u, 3u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 2u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, 2u, 4u));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    std::array const imgSpans{
        allocation_span(m_vma, guard.resources.imageHeaps[guard.resources.transientImages[0].heapIdx].handle),
        allocation_span(m_vma, guard.resources.imageHeaps[guard.resources.transientImages[1].heapIdx].handle),
        allocation_span(m_vma, guard.resources.imageHeaps[guard.resources.transientImages[2].heapIdx].handle),
    };
    EXPECT_FALSE(spans_overlap(imgSpans[0], imgSpans[1]));
    EXPECT_FALSE(spans_overlap(imgSpans[0], imgSpans[2]));
    EXPECT_FALSE(spans_overlap(imgSpans[1], imgSpans[2]));

    std::array const bufSpans{
        allocation_span(m_vma, guard.resources.bufferHeaps[guard.resources.transientBuffers[0].heapIdx].handle),
        allocation_span(m_vma, guard.resources.bufferHeaps[guard.resources.transientBuffers[1].heapIdx].handle),
        allocation_span(m_vma, guard.resources.bufferHeaps[guard.resources.transientBuffers[2].heapIdx].handle),
    };
    EXPECT_FALSE(spans_overlap(bufSpans[0], bufSpans[1]));
    EXPECT_FALSE(spans_overlap(bufSpans[0], bufSpans[2]));
    EXPECT_FALSE(spans_overlap(bufSpans[1], bufSpans[2]));
}

TEST_F(GraphAllocation, DISABLED_NonOverlappingLifetimesShareMemoryWhenAliasingIsImplemented) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    for (uint32_t i = 0; i < 2u; ++i) {
        ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 256u, 1u}));
        ir.transientBuffers.push_back(make_buffer_desc(65536u));
    }

    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment, vk::ImageAspectFlagBits::eColor, 0u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment, vk::ImageAspectFlagBits::eColor, 2u, 3u));

    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, 0u, 1u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer, 0u, false, false, 2u, 3u));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    EXPECT_LT(guard.resources.imageHeaps.size(), ir.transientImages.size());
    EXPECT_LT(guard.resources.bufferHeaps.size(), ir.transientBuffers.size());
}

TEST_F(GraphAllocation, ImagesOfDifferentFormatsAndAspectsHaveValidViews) {
    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
                                         vk::ImageAspectFlagBits::eColor));
    push_image_view_request(ir, 0u, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor);

    ir.transientImages.push_back(make_image_desc(vk::Format::eR16G16B16A16Sfloat, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
                                         vk::ImageAspectFlagBits::eColor));
    push_image_view_request(ir, 1u, vk::ImageViewType::e2D, vk::Format::eR16G16B16A16Sfloat,
                            vk::ImageAspectFlagBits::eColor);

    ir.transientImages.push_back(make_image_desc(vk::Format::eD32Sfloat, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 2u},
                     make_image_tracking(vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled,
                                         vk::ImageAspectFlagBits::eDepth));
    push_image_view_request(ir, 2u, vk::ImageViewType::e2D, vk::Format::eD32Sfloat, vk::ImageAspectFlagBits::eDepth);

    auto const dsFormat = pick_supported_depth_stencil_format();
    ASSERT_NE(dsFormat, vk::Format::eUndefined) << "No supported depth-stencil format found on this GPU";

    ir.transientImages.push_back(make_image_desc(dsFormat, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 3u},
                     make_image_tracking(vk::ImageUsageFlagBits::eDepthStencilAttachment,
                                         vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil));
    push_image_view_request(ir, 3u, vk::ImageViewType::e2D, dsFormat,
                            vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil);
    push_image_view_request(ir, 3u, vk::ImageViewType::e2D, dsFormat, vk::ImageAspectFlagBits::eDepth);
    push_image_view_request(ir, 3u, vk::ImageViewType::e2D, dsFormat, vk::ImageAspectFlagBits::eStencil);

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    EXPECT_EQ(guard.resources.transientImages.size(), ir.transientImages.size());
    EXPECT_EQ(guard.resources.transientImageViews.size(), ir.imageViewRequests.size());
    for (auto const &view : guard.resources.transientImageViews) {
        EXPECT_TRUE(static_cast<bool>(view.handle));
    }
}

TEST_F(GraphAllocation, OversizedBufferReturnsErrorWithoutLeakingPartialResources) {
    auto const before = snapshot_vma(m_vma);
    auto const impossibleSize = std::max<vk::DeviceSize>(total_memory_bytes(s_physicalDevice) * 4u, vk::DeviceSize{1} << 40);

    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 256u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment));

    ir.transientBuffers.push_back(make_buffer_desc(4096u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer));

    ir.transientBuffers.push_back(make_buffer_desc(impossibleSize));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 1u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer));

    s_validation.suppress.store(true);
    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    s_validation.suppress.store(false);

    if (allocated.has_value()) {
        m_allocator->deallocate(*allocated);
    }

    ASSERT_FALSE(allocated.has_value());
    EXPECT_LT(allocated.error(), vk::Result::eSuccess);
    EXPECT_EQ(snapshot_vma(m_vma), before);
}

TEST_F(GraphAllocation, OversizedImageReturnsErrorWithoutLeakingPartialResources) {
    auto const before = snapshot_vma(m_vma);
    auto const limits = s_physicalDevice.getProperties().limits;
    uint32_t const dim = std::min(limits.maxImageDimension2D, 8192u);
    uint32_t const layers = std::min(limits.maxImageArrayLayers, 1024u);

    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eSampled));

    ir.transientImages.push_back(
        make_image_desc(vk::Format::eR32G32B32A32Sfloat, vk::Extent3D{dim, dim, 1u}, 1u, layers));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eSampled));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    if (allocated.has_value()) {
        m_allocator->deallocate(*allocated);
    }

    ASSERT_FALSE(allocated.has_value());
    EXPECT_LT(allocated.error(), vk::Result::eSuccess);
    EXPECT_EQ(snapshot_vma(m_vma), before);
}

TEST_F(GraphAllocation, UnsupportedFormatReturnsErrorWithoutLeakingPartialResources) {
    auto const unsupportedFormat = find_unsupported_color_attachment_format();
    if (unsupportedFormat == vk::Format::eUndefined) {
        GTEST_SKIP() << "Could not find an unsupported color attachment format on this device";
    }

    auto const before = snapshot_vma(m_vma);

    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment));

    ir.transientImages.push_back(make_image_desc(unsupportedFormat, vk::Extent3D{128u, 128u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment));

    s_validation.suppress.store(true);
    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    s_validation.suppress.store(false);

    if (allocated.has_value()) {
        m_allocator->deallocate(*allocated);
    }

    ASSERT_FALSE(allocated.has_value());
    EXPECT_LT(allocated.error(), vk::Result::eSuccess);
    EXPECT_EQ(snapshot_vma(m_vma), before);
}

TEST_F(GraphAllocation, DeallocateReleasesAllResourcesAndRestoresVmaStatistics) {
    auto const before = snapshot_vma(m_vma);

    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{512u, 512u, 1u}, 3u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled));
    push_image_view_request(ir, 0u, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor, 3u, 1u);

    ir.transientBuffers.push_back(make_buffer_desc(1024u * 1024u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer));

    auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
    ASSERT_TRUE(allocated.has_value()) << vk::to_string(allocated.error());
    ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

    auto const during = snapshot_vma(m_vma);
    EXPECT_GT(during.allocationCount, before.allocationCount);
    EXPECT_GT(during.allocationBytes, before.allocationBytes);

    guard.release();

    EXPECT_TRUE(guard.resources.transientImages.empty());
    EXPECT_TRUE(guard.resources.transientBuffers.empty());
    EXPECT_TRUE(guard.resources.transientImageViews.empty());
    EXPECT_TRUE(guard.resources.imageHeaps.empty());
    EXPECT_TRUE(guard.resources.bufferHeaps.empty());
    EXPECT_EQ(snapshot_vma(m_vma), before);

    m_allocator->deallocate(guard.resources);
    EXPECT_EQ(snapshot_vma(m_vma), before);
}

TEST_F(GraphAllocation, RepeatedAllocateDeallocateCyclesDoNotLeakOrDrift) {
    auto const baseline = snapshot_vma(m_vma);

    GraphIR ir{};
    detail::ImageTrackingTable imgTrack;
    detail::BufferTrackingTable bufTrack;

    ir.transientImages.push_back(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 256u, 1u}, 2u, 1u));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 0u},
                     make_image_tracking(vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled));
    push_image_view_request(ir, 0u, vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                            vk::ImageAspectFlagBits::eColor, 2u, 1u);

    ir.transientImages.push_back(make_image_desc(vk::Format::eD32Sfloat, vk::Extent3D{256u, 256u, 1u}));
    imgTrack.emplace(ImageID{.isTransient = 1, .index = 1u},
                     make_image_tracking(vk::ImageUsageFlagBits::eDepthStencilAttachment, vk::ImageAspectFlagBits::eDepth));
    push_image_view_request(ir, 1u, vk::ImageViewType::e2D, vk::Format::eD32Sfloat, vk::ImageAspectFlagBits::eDepth);

    ir.transientBuffers.push_back(make_buffer_desc(256u * 1024u));
    bufTrack.emplace(BufferID{.isTransient = 1, .index = 0u},
                     make_buffer_tracking(vk::BufferUsageFlagBits::eStorageBuffer));

    constexpr uint32_t iterations = 64u;
    VmaSnapshot expectedMid{};
    uint32_t warmedBlockCount = 0u;

    for (uint32_t iter = 0; iter < iterations; ++iter) {
        auto allocated = m_allocator->allocate(ir, imgTrack, bufTrack);
        ASSERT_TRUE(allocated.has_value()) << "Failed at iteration " << iter << ": " << vk::to_string(allocated.error());
        ScopedGraphResources guard{&*m_allocator, std::move(*allocated)};

        auto const mid = snapshot_vma(m_vma);
        if (iter == 0u) {
            expectedMid = mid;
        } else {
            EXPECT_EQ(mid, expectedMid) << "Active allocation drift at iteration " << iter;
        }

        if (iter == 1u) {
            VmaTotalStatistics warmedStats{};
            vmaCalculateStatistics(m_vma, &warmedStats);
            warmedBlockCount = warmedStats.total.statistics.blockCount;
        }

        guard.release();
        EXPECT_EQ(snapshot_vma(m_vma), baseline) << "Leak after iteration " << iter;
    }

    VmaTotalStatistics finalStats{};
    vmaCalculateStatistics(m_vma, &finalStats);
    EXPECT_EQ(finalStats.total.statistics.allocationCount, 0u);
    EXPECT_EQ(finalStats.total.statistics.allocationBytes, 0u);
    EXPECT_LE(finalStats.total.statistics.blockCount, warmedBlockCount);
}