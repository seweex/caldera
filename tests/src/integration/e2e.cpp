#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/caldera.hpp>
#include <caldera/command_buffer_distributor.hpp>
#include <caldera/graph_executor.hpp>
#include <caldera/render_graph.hpp>
#include <caldera/resource_map.hpp>
#include <caldera/resource_state_manager.hpp>
#include <caldera/user_context.hpp>

#include "gpu_fixture.hpp"

namespace {
using caldera::BufferID;
using caldera::BufferUsage;
using caldera::BufferVersion;
using caldera::CommandBufferDistributor;
using caldera::ExecutionMemory;
using caldera::FamilyType;
using caldera::GraphDeclarator;
using caldera::GraphExecutor;
using caldera::ImageID;
using caldera::ImageUsage;
using caldera::ImageVersion;
using caldera::ImageViewID;
using caldera::PassDeclarator;
using caldera::RenderGraph;
using caldera::ResourceMap;
using caldera::ResourceStateManager;
using caldera::SubmittableGraph;
using caldera::UserContext;

using caldera::test::GpuTestFixture;
using caldera::test::make_buffer_desc;
using caldera::test::make_image_desc;
using caldera::test::make_image_view_desc;

struct ScopedBuffer {
    VmaAllocator allocator = nullptr;
    vk::Buffer handle{};
    VmaAllocation allocation = nullptr;
    void *mapped = nullptr;
    vk::DeviceSize size = 0u;

    ScopedBuffer() = default;
    ScopedBuffer(ScopedBuffer const &) = delete;
    ScopedBuffer &operator=(ScopedBuffer const &) = delete;

    ScopedBuffer(ScopedBuffer &&other) noexcept
        : allocator(std::exchange(other.allocator, nullptr)),
          handle(std::exchange(other.handle, vk::Buffer{})),
          allocation(std::exchange(other.allocation, nullptr)),
          mapped(std::exchange(other.mapped, nullptr)),
          size(std::exchange(other.size, 0u)) {}

    ScopedBuffer &operator=(ScopedBuffer &&other) noexcept {
        if (this != &other) {
            destroy();
            allocator = std::exchange(other.allocator, nullptr);
            handle = std::exchange(other.handle, vk::Buffer{});
            allocation = std::exchange(other.allocation, nullptr);
            mapped = std::exchange(other.mapped, nullptr);
            size = std::exchange(other.size, 0u);
        }
        return *this;
    }

    ~ScopedBuffer() { destroy(); }

    void destroy() noexcept {
        if (allocator != nullptr && handle) {
            vmaDestroyBuffer(allocator, handle, allocation);
            allocator = nullptr;
            handle = vk::Buffer{};
            allocation = nullptr;
            mapped = nullptr;
            size = 0u;
        }
    }
};

struct ScopedImage {
    vk::Device device{};
    VmaAllocator allocator = nullptr;
    vk::Image handle{};
    VmaAllocation allocation = nullptr;
    vk::ImageView view{};

    ScopedImage() = default;
    ScopedImage(ScopedImage const &) = delete;
    ScopedImage &operator=(ScopedImage const &) = delete;

    ScopedImage(ScopedImage &&other) noexcept
        : device(std::exchange(other.device, vk::Device{})),
          allocator(std::exchange(other.allocator, nullptr)),
          handle(std::exchange(other.handle, vk::Image{})),
          allocation(std::exchange(other.allocation, nullptr)),
          view(std::exchange(other.view, vk::ImageView{})) {}

    ScopedImage &operator=(ScopedImage &&other) noexcept {
        if (this != &other) {
            destroy();
            device = std::exchange(other.device, vk::Device{});
            allocator = std::exchange(other.allocator, nullptr);
            handle = std::exchange(other.handle, vk::Image{});
            allocation = std::exchange(other.allocation, nullptr);
            view = std::exchange(other.view, vk::ImageView{});
        }
        return *this;
    }

    ~ScopedImage() { destroy(); }

    void destroy() noexcept {
        if (device && view) {
            device.destroyImageView(view);
            view = vk::ImageView{};
        }
        if (allocator != nullptr && handle) {
            vmaDestroyImage(allocator, handle, allocation);
            handle = vk::Image{};
            allocation = nullptr;
        }
        device = vk::Device{};
        allocator = nullptr;
    }
};

void clear_view_with_dynamic_rendering(vk::CommandBuffer const cmd, vk::ImageView const view, uint32_t const width,
                                       uint32_t const height, std::array<float, 4> const clearColor) {
    vk::RenderingAttachmentInfo colorAttachment{};
    colorAttachment.imageView = view;
    colorAttachment.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
    colorAttachment.loadOp = vk::AttachmentLoadOp::eClear;
    colorAttachment.storeOp = vk::AttachmentStoreOp::eStore;
    colorAttachment.clearValue = vk::ClearValue{vk::ClearColorValue{clearColor}};

    vk::RenderingInfo renderingInfo{};
    renderingInfo.renderArea = vk::Rect2D{vk::Offset2D{0, 0}, vk::Extent2D{width, height}};
    renderingInfo.layerCount = 1u;
    renderingInfo.colorAttachmentCount = 1u;
    renderingInfo.pColorAttachments = &colorAttachment;

    cmd.beginRendering(&renderingInfo);
    cmd.endRendering();
}

void copy_image_2d_to_buffer(vk::CommandBuffer const cmd, vk::Image const srcImage, vk::Buffer const dstBuffer,
                             uint32_t const width, uint32_t const height) {
    vk::BufferImageCopy region{};
    region.imageSubresource = vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0u, 0u, 1u};
    region.imageOffset = vk::Offset3D{0, 0, 0};
    region.imageExtent = vk::Extent3D{width, height, 1u};

    cmd.copyImageToBuffer(srcImage, vk::ImageLayout::eTransferSrcOptimal, dstBuffer, 1u, &region);
}

class EndToEndSmoke : public GpuTestFixture {
  protected:
    [[nodiscard]] ScopedBuffer create_host_readback_buffer(vk::DeviceSize const size,
                                                           vk::BufferUsageFlags const usages) {
        vk::BufferCreateInfo bufInfo{};
        bufInfo.size = size;
        bufInfo.usage = usages;
        bufInfo.sharingMode = vk::SharingMode::eExclusive;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;
        allocInfo.usage = VMA_MEMORY_USAGE_UNKNOWN;
        allocInfo.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;

        VkBuffer rawBuffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VmaAllocationInfo vmaInfo{};
        VkBufferCreateInfo const rawCreateInfo = static_cast<VkBufferCreateInfo>(bufInfo);

        EXPECT_EQ(vmaCreateBuffer(m_vma, &rawCreateInfo, &allocInfo, &rawBuffer, &allocation, &vmaInfo), VK_SUCCESS);

        ScopedBuffer result{};
        result.allocator = m_vma;
        result.handle = vk::Buffer{rawBuffer};
        result.allocation = allocation;
        result.mapped = vmaInfo.pMappedData;
        result.size = size;
        return result;
    }

    [[nodiscard]] ScopedBuffer create_device_buffer(vk::DeviceSize const size, vk::BufferUsageFlags const usages) {
        vk::BufferCreateInfo bufInfo{};
        bufInfo.size = size;
        bufInfo.usage = usages;
        bufInfo.sharingMode = vk::SharingMode::eExclusive;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_UNKNOWN;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

        VkBuffer rawBuffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkBufferCreateInfo const rawCreateInfo = static_cast<VkBufferCreateInfo>(bufInfo);

        EXPECT_EQ(vmaCreateBuffer(m_vma, &rawCreateInfo, &allocInfo, &rawBuffer, &allocation, nullptr), VK_SUCCESS);

        ScopedBuffer result{};
        result.allocator = m_vma;
        result.handle = vk::Buffer{rawBuffer};
        result.allocation = allocation;
        result.size = size;
        return result;
    }

    [[nodiscard]] ScopedImage create_device_color_image(uint32_t const width, uint32_t const height,
                                                        vk::Format const format, vk::ImageUsageFlags const usages) {
        vk::ImageCreateInfo imgInfo{};
        imgInfo.imageType = vk::ImageType::e2D;
        imgInfo.format = format;
        imgInfo.extent = vk::Extent3D{width, height, 1u};
        imgInfo.mipLevels = 1u;
        imgInfo.arrayLayers = 1u;
        imgInfo.samples = vk::SampleCountFlagBits::e1;
        imgInfo.tiling = vk::ImageTiling::eOptimal;
        imgInfo.usage = usages;
        imgInfo.sharingMode = vk::SharingMode::eExclusive;
        imgInfo.initialLayout = vk::ImageLayout::eUndefined;

        VmaAllocationCreateInfo allocInfo{};
        allocInfo.usage = VMA_MEMORY_USAGE_UNKNOWN;
        allocInfo.preferredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;

        VkImage rawImage = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkImageCreateInfo const rawCreateInfo = static_cast<VkImageCreateInfo>(imgInfo);

        EXPECT_EQ(vmaCreateImage(m_vma, &rawCreateInfo, &allocInfo, &rawImage, &allocation, nullptr), VK_SUCCESS);

        vk::ImageViewCreateInfo viewInfo{};
        viewInfo.image = vk::Image{rawImage};
        viewInfo.viewType = vk::ImageViewType::e2D;
        viewInfo.format = format;
        viewInfo.subresourceRange = vk::ImageSubresourceRange{vk::ImageAspectFlagBits::eColor, 0u, 1u, 0u, 1u};

        vk::ImageView view{};
        EXPECT_EQ(m_device.createImageView(&viewInfo, nullptr, &view), vk::Result::eSuccess);

        ScopedImage result{};
        result.device = m_device;
        result.allocator = m_vma;
        result.handle = vk::Image{rawImage};
        result.allocation = allocation;
        result.view = view;
        return result;
    }

    [[nodiscard]] std::vector<vk::CommandBuffer> allocate_graphics_cmds(uint32_t const count) {
        vk::CommandBufferAllocateInfo allocInfo{};
        allocInfo.commandPool = m_commandPool;
        allocInfo.level = vk::CommandBufferLevel::ePrimary;
        allocInfo.commandBufferCount = count;

        std::vector<vk::CommandBuffer> cmds(count);
        EXPECT_EQ(m_device.allocateCommandBuffers(&allocInfo, cmds.data()), vk::Result::eSuccess);
        return cmds;
    }

    void submit_graphics_graph(SubmittableGraph const &submittable) {
        std::vector<vk::CommandBuffer> cmds;
        cmds.reserve(submittable.passes.size());
        for (auto const &pass : submittable.passes) {
            ASSERT_EQ(pass.familyIdx, s_families.graphics);
            cmds.push_back(pass.commandBuffer);
        }

        vk::SubmitInfo submitInfo{};
        submitInfo.commandBufferCount = static_cast<uint32_t>(cmds.size());
        submitInfo.pCommandBuffers = cmds.data();
        ASSERT_EQ(m_graphicsQueue.submit(1u, &submitInfo, vk::Fence{}), vk::Result::eSuccess);
    }
};
} // namespace

TEST_F(EndToEndSmoke, FillTransientBufferAndCopyToHostBufferMatchesExpectedData) {
    constexpr uint32_t elementCount = 1024u;
    constexpr vk::DeviceSize byteSize = elementCount * sizeof(uint32_t);
    constexpr uint32_t expectedPattern = 0xDEADBEEFu;

    auto hostBuffer = create_host_readback_buffer(byteSize, vk::BufferUsageFlagBits::eTransferDst);
    ASSERT_NE(hostBuffer.mapped, nullptr);
    std::memset(hostBuffer.mapped, 0x11, byteSize);

    ResourceMap resourceMap{};
    ResourceStateManager stateManager{};
    CommandBufferDistributor cmdDistributor{};
    auto const hostBufferId = resourceMap.map(hostBuffer.handle);

    auto declarator = GraphDeclarator{};
    auto const transientBufferId = declarator.transient_buffer(make_buffer_desc(byteSize));
    auto transientVersion = BufferVersion{transientBufferId};
    auto hostVersion = BufferVersion{hostBufferId};

    declarator.add_pass(
        "fill_transient", FamilyType::graphics,
        [&](PassDeclarator &pass) { transientVersion = pass.write(transientVersion, BufferUsage::transfer); },
        [=](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            cmd.fillBuffer(resources.at(transientBufferId), 0u, byteSize, expectedPattern);
        });

    declarator.add_pass(
        "copy_to_host", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            pass.read(transientVersion, BufferUsage::transfer);
            hostVersion = pass.write(hostVersion, BufferUsage::transfer);
        },
        [=](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            vk::BufferCopy const region{0u, 0u, byteSize};
            cmd.copyBuffer(resources.at(transientBufferId), resources.at(hostBufferId), 1u, &region);
        });

    auto const ir = std::move(declarator).extract();
    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());
    RenderGraph graph = std::move(*created);

    auto const cmds = allocate_graphics_cmds(2u);
    cmdDistributor.feed(s_families.graphics, cmds);

    UserContext context{};
    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(cmdDistributor);

    GraphExecutor executor{};
    ExecutionMemory memory{};

    auto submittable = executor.execute(graph, context, memory);
    ASSERT_TRUE(submittable.has_value()) << vk::to_string(submittable.error());
    ASSERT_EQ(submittable->passes.size(), 2u);

    submit_graphics_graph(*submittable);
    ASSERT_EQ(vkQueueWaitIdle(m_graphicsQueue), VK_SUCCESS);

    auto const *actualData = static_cast<uint32_t const *>(hostBuffer.mapped);
    for (uint32_t i = 0; i < elementCount; ++i) {
        ASSERT_EQ(actualData[i], expectedPattern) << "Mismatch at element " << i;
    }

    graph.reset();
    EXPECT_EQ(s_validation.errorCount.load(), 0u);
}

TEST_F(EndToEndSmoke, ClearTransientImageThroughViewAndCopyToHostBufferMatchesPixels) {
    constexpr uint32_t width = 64u;
    constexpr uint32_t height = 64u;
    constexpr uint32_t pixelCount = width * height;
    constexpr vk::DeviceSize byteSize = pixelCount * 4u;
    constexpr std::array<float, 4> clearColor{1.0f, 51.0f / 255.0f, 153.0f / 255.0f, 1.0f};

    auto readbackBuffer = create_host_readback_buffer(byteSize, vk::BufferUsageFlagBits::eTransferDst);
    ASSERT_NE(readbackBuffer.mapped, nullptr);
    std::memset(readbackBuffer.mapped, 0x00, byteSize);

    ResourceMap resourceMap{};
    ResourceStateManager stateManager{};
    CommandBufferDistributor cmdDistributor{};
    auto const readbackId = resourceMap.map(readbackBuffer.handle);

    auto declarator = GraphDeclarator{};
    auto const colorImageId =
        declarator.transient_image(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{width, height, 1u}));
    auto colorVersion = ImageVersion{colorImageId};
    auto readbackVersion = BufferVersion{readbackId};
    ImageViewID colorViewId{};

    declarator.add_pass(
        "clear_via_view", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            colorVersion = pass.write(colorVersion, ImageUsage::color_attachment);
            colorViewId = pass.request_image_view(
                colorImageId, make_image_view_desc(vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                                                   vk::ImageAspectFlagBits::eColor));
        },
        [&colorViewId, clearColor](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            auto const view = resources.at(colorViewId);
            ASSERT_TRUE(static_cast<bool>(view));
            clear_view_with_dynamic_rendering(cmd, view, width, height, clearColor);
        });

    declarator.add_pass(
        "copy_image_to_buffer", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            pass.read(colorVersion, ImageUsage::transfer);
            readbackVersion = pass.write(readbackVersion, BufferUsage::transfer);
        },
        [=](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            copy_image_2d_to_buffer(cmd, resources.at(colorImageId), resources.at(readbackId), width, height);
        });

    auto const ir = std::move(declarator).extract();
    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());
    RenderGraph graph = std::move(*created);

    auto const cmds = allocate_graphics_cmds(2u);
    cmdDistributor.feed(s_families.graphics, cmds);

    UserContext context{};
    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(cmdDistributor);

    GraphExecutor executor{};
    ExecutionMemory memory{};

    auto submittable = executor.execute(graph, context, memory);
    ASSERT_TRUE(submittable.has_value()) << vk::to_string(submittable.error());
    ASSERT_EQ(submittable->passes.size(), 2u);

    submit_graphics_graph(*submittable);
    ASSERT_EQ(vkQueueWaitIdle(m_graphicsQueue), VK_SUCCESS);

    auto const *pixels = static_cast<uint8_t const *>(readbackBuffer.mapped);
    for (uint32_t i = 0; i < pixelCount; ++i) {
        auto const base = i * 4u;
        ASSERT_EQ(pixels[base + 0u], 255u) << "Red mismatch at pixel " << i;
        ASSERT_LE(std::abs(static_cast<int>(pixels[base + 1u]) - 51), 1) << "Green mismatch at pixel " << i;
        ASSERT_LE(std::abs(static_cast<int>(pixels[base + 2u]) - 153), 1) << "Blue mismatch at pixel " << i;
        ASSERT_EQ(pixels[base + 3u], 255u) << "Alpha mismatch at pixel " << i;
    }

    graph.reset();
    EXPECT_EQ(s_validation.errorCount.load(), 0u);
}

TEST_F(EndToEndSmoke, TwoConsecutiveExecutionsCarryOverPersistentResourceState) {
    constexpr uint32_t width = 32u;
    constexpr uint32_t height = 32u;
    constexpr uint32_t pixelCount = width * height;
    constexpr vk::DeviceSize imgByteSize = pixelCount * 4u;
    constexpr uint32_t bufElementCount = 512u;
    constexpr vk::DeviceSize bufByteSize = bufElementCount * sizeof(uint32_t);

    auto persistentImage = create_device_color_image(
        width, height, vk::Format::eR8G8B8A8Unorm,
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc);
    auto persistentBuffer =
        create_device_buffer(bufByteSize, vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc);

    auto imgReadback1 = create_host_readback_buffer(imgByteSize, vk::BufferUsageFlagBits::eTransferDst);
    auto imgReadback2 = create_host_readback_buffer(imgByteSize, vk::BufferUsageFlagBits::eTransferDst);
    auto bufReadback1 = create_host_readback_buffer(bufByteSize, vk::BufferUsageFlagBits::eTransferDst);
    auto bufReadback2 = create_host_readback_buffer(bufByteSize, vk::BufferUsageFlagBits::eTransferDst);

    std::memset(imgReadback1.mapped, 0x00, imgByteSize);
    std::memset(imgReadback2.mapped, 0x00, imgByteSize);
    std::memset(bufReadback1.mapped, 0x00, bufByteSize);
    std::memset(bufReadback2.mapped, 0x00, bufByteSize);

    ResourceMap resourceMap{};
    ResourceStateManager stateManager{};
    CommandBufferDistributor cmdDistributor{};

    auto const persistentImgId = resourceMap.map(persistentImage.handle);
    auto const persistentViewId = resourceMap.map(persistentImgId, persistentImage.view);
    auto const persistentBufId = resourceMap.map(persistentBuffer.handle);
    auto const imgReadbackId = resourceMap.map(imgReadback1.handle);
    auto const bufReadbackId = resourceMap.map(bufReadback1.handle);

    struct FrameParams {
        std::array<float, 4> clearColor;
        uint32_t fillValue;
    };
    FrameParams params{.clearColor = {1.0f, 0.0f, 0.0f, 1.0f}, .fillValue = 0xCAFEBABEu};

    auto declarator = GraphDeclarator{};
    auto imgVersion = ImageVersion{persistentImgId};
    auto bufVersion = BufferVersion{persistentBufId};

    declarator.add_pass(
        "write_persistent", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            imgVersion = pass.write(imgVersion, ImageUsage::color_attachment);
            bufVersion = pass.write(bufVersion, BufferUsage::transfer);
        },
        [&params, persistentViewId, persistentBufId](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            clear_view_with_dynamic_rendering(cmd, resources.at(persistentViewId), width, height, params.clearColor);
            cmd.fillBuffer(resources.at(persistentBufId), 0u, bufByteSize, params.fillValue);
        });

    declarator.add_pass(
        "readback_persistent", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            pass.read(imgVersion, ImageUsage::transfer);
            pass.read(bufVersion, BufferUsage::transfer);
            std::ignore = pass.write(BufferVersion{imgReadbackId}, BufferUsage::transfer);
            std::ignore = pass.write(BufferVersion{bufReadbackId}, BufferUsage::transfer);
        },
        [=](vk::CommandBuffer const cmd, ResourceMap const &resources) {
            copy_image_2d_to_buffer(cmd, resources.at(persistentImgId), resources.at(imgReadbackId), width, height);
            vk::BufferCopy const region{0u, 0u, bufByteSize};
            cmd.copyBuffer(resources.at(persistentBufId), resources.at(bufReadbackId), 1u, &region);
        });

    auto const ir = std::move(declarator).extract();
    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());
    RenderGraph graph = std::move(*created);

    auto const cmds = allocate_graphics_cmds(4u);
    cmdDistributor.feed(s_families.graphics, cmds);

    UserContext context{};
    context.assign<ResourceMap>(resourceMap);
    context.assign<ResourceStateManager>(stateManager);
    context.assign<CommandBufferDistributor>(cmdDistributor);

    GraphExecutor executor{};
    ExecutionMemory memory1{};
    ExecutionMemory memory2{};

    auto firstRun = executor.execute(graph, context, memory1);
    ASSERT_TRUE(firstRun.has_value()) << vk::to_string(firstRun.error());

    auto const imgStateAfterFirst = stateManager.get_last_state(persistentImage.handle);
    EXPECT_EQ(imgStateAfterFirst.layout, vk::ImageLayout::eTransferSrcOptimal);
    EXPECT_EQ(imgStateAfterFirst.familyIdx, s_families.graphics);

    auto const bufStateAfterFirst = stateManager.get_last_state(persistentBuffer.handle);
    EXPECT_TRUE(static_cast<bool>(bufStateAfterFirst.access & vk::AccessFlagBits2::eTransferRead));
    EXPECT_EQ(bufStateAfterFirst.familyIdx, s_families.graphics);

    submit_graphics_graph(*firstRun);

    resourceMap.map(imgReadbackId, imgReadback2.handle);
    resourceMap.map(bufReadbackId, bufReadback2.handle);
    params = FrameParams{.clearColor = {0.0f, 0.0f, 1.0f, 1.0f}, .fillValue = 0x12345678u};

    auto secondRun = executor.execute(graph, context, memory2);
    ASSERT_TRUE(secondRun.has_value()) << vk::to_string(secondRun.error());

    auto const imgStateAfterSecond = stateManager.get_last_state(persistentImage.handle);
    EXPECT_EQ(imgStateAfterSecond.layout, vk::ImageLayout::eTransferSrcOptimal);
    EXPECT_EQ(imgStateAfterSecond.familyIdx, s_families.graphics);

    submit_graphics_graph(*secondRun);
    ASSERT_EQ(vkQueueWaitIdle(m_graphicsQueue), VK_SUCCESS);

    auto const *pixels1 = static_cast<uint8_t const *>(imgReadback1.mapped);
    auto const *pixels2 = static_cast<uint8_t const *>(imgReadback2.mapped);
    for (uint32_t i = 0; i < pixelCount; ++i) {
        auto const base = i * 4u;
        ASSERT_EQ(pixels1[base + 0u], 255u) << "Run 1 red mismatch at pixel " << i;
        ASSERT_EQ(pixels1[base + 1u], 0u) << "Run 1 green mismatch at pixel " << i;
        ASSERT_EQ(pixels1[base + 2u], 0u) << "Run 1 blue mismatch at pixel " << i;
        ASSERT_EQ(pixels1[base + 3u], 255u) << "Run 1 alpha mismatch at pixel " << i;

        ASSERT_EQ(pixels2[base + 0u], 0u) << "Run 2 red mismatch at pixel " << i;
        ASSERT_EQ(pixels2[base + 1u], 0u) << "Run 2 green mismatch at pixel " << i;
        ASSERT_EQ(pixels2[base + 2u], 255u) << "Run 2 blue mismatch at pixel " << i;
        ASSERT_EQ(pixels2[base + 3u], 255u) << "Run 2 alpha mismatch at pixel " << i;
    }

    auto const *words1 = static_cast<uint32_t const *>(bufReadback1.mapped);
    auto const *words2 = static_cast<uint32_t const *>(bufReadback2.mapped);
    for (uint32_t i = 0; i < bufElementCount; ++i) {
        ASSERT_EQ(words1[i], 0xCAFEBABEu) << "Run 1 buffer mismatch at word " << i;
        ASSERT_EQ(words2[i], 0x12345678u) << "Run 2 buffer mismatch at word " << i;
    }

    graph.reset();
    EXPECT_EQ(s_validation.errorCount.load(), 0u);
}
