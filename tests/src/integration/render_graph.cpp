#include <algorithm>
#include <cstdint>
#include <functional>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/caldera.hpp>
#include <caldera/render_graph.hpp>

#include "gpu_fixture.hpp"

namespace {
using caldera::BufferDescription;
using caldera::BufferUsage;
using caldera::BufferVersion;
using caldera::FamilyType;
using caldera::GraphDeclarator;
using caldera::GraphIR;
using caldera::ImageDescription;
using caldera::ImageUsage;
using caldera::ImageVersion;
using caldera::PassDeclarator;
using caldera::RenderGraph;
using caldera::ResourceMap;

using caldera::test::GpuTestFixture;
using caldera::test::ScopedValidationSuppress;
using caldera::test::VmaSnapshot;
using caldera::test::make_buffer_desc;
using caldera::test::make_image_desc;
using caldera::test::make_image_view_desc;
using caldera::test::total_memory_bytes;

void add_pass(GraphDeclarator &declarator, std::string_view const name, FamilyType const family,
              std::function<void(PassDeclarator &)> const &setup) {
    declarator.add_pass(name, family, setup, [](vk::CommandBuffer, ResourceMap const &) {});
}

void expect_empty(RenderGraph const &graph) {
    EXPECT_FALSE(static_cast<bool>(graph));
    EXPECT_TRUE(!graph);
    EXPECT_TRUE(graph == nullptr);
    EXPECT_FALSE(graph != nullptr);
}

void expect_non_empty(RenderGraph const &graph) {
    EXPECT_TRUE(static_cast<bool>(graph));
    EXPECT_FALSE(!graph);
    EXPECT_FALSE(graph == nullptr);
    EXPECT_TRUE(graph != nullptr);
}

[[nodiscard]] GraphIR make_valid_ir(uint32_t const imageDim = 256u, vk::DeviceSize const bufferSize = 65536u) {
    auto declarator = GraphDeclarator{};

    auto const colorImg =
        declarator.transient_image(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{imageDim, imageDim, 1u}, 2u));
    auto const depthImg =
        declarator.transient_image(make_image_desc(vk::Format::eD32Sfloat, vk::Extent3D{imageDim, imageDim, 1u}));
    auto const storageBuf = declarator.transient_buffer(make_buffer_desc(bufferSize));
    auto const uniformBuf = declarator.transient_buffer(make_buffer_desc(4096u));

    auto colorVersion = ImageVersion{colorImg};
    auto depthVersion = ImageVersion{depthImg};
    auto storageVersion = BufferVersion{storageBuf};
    auto uniformVersion = BufferVersion{uniformBuf};

    add_pass(declarator, "geometry", FamilyType::graphics, [&](PassDeclarator &pass) {
        colorVersion = pass.write(colorVersion, ImageUsage::color_attachment);
        depthVersion = pass.write(depthVersion, ImageUsage::depth_stencil_attachment);
        uniformVersion = pass.write(uniformVersion, BufferUsage::transfer);
        std::ignore = pass.request_image_view(
            colorImg, make_image_view_desc(vk::ImageViewType::e2D, vk::Format::eR8G8B8A8Unorm,
                                           vk::ImageAspectFlagBits::eColor, 2u));
        std::ignore = pass.request_image_view(
            depthImg, make_image_view_desc(vk::ImageViewType::e2D, vk::Format::eD32Sfloat,
                                           vk::ImageAspectFlagBits::eDepth));
    });

    add_pass(declarator, "postprocess", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(colorVersion, ImageUsage::sampled);
        pass.read(uniformVersion, BufferUsage::uniform);
        storageVersion = pass.write(storageVersion, BufferUsage::storage);
    });

    add_pass(declarator, "readback", FamilyType::transfer, [&](PassDeclarator &pass) {
        pass.read(storageVersion, BufferUsage::transfer);
    });

    return std::move(declarator).extract();
}

class RenderGraphCreation : public GpuTestFixture {};
} // namespace

TEST_F(RenderGraphCreation, CreateSucceedsOnValidIRAndResetReleasesAllResources) {
    auto const baseline = current_vma_stats();
    auto const ir = make_valid_ir();

    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());

    RenderGraph graph = std::move(*created);
    expect_non_empty(graph);

    auto const active = current_vma_stats();
    EXPECT_GT(active.allocationCount, baseline.allocationCount);
    EXPECT_GT(active.allocationBytes, baseline.allocationBytes);

    graph.reset();
    expect_empty(graph);
    EXPECT_EQ(current_vma_stats(), baseline);

    graph.reset();
    expect_empty(graph);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, DefaultConstructedGraphIsEmpty) {
    RenderGraph graph{};
    expect_empty(graph);

    graph.reset();
    expect_empty(graph);
}

TEST_F(RenderGraphCreation, CreateOnOversizedBufferIRReturnsErrorAndLeavesGraphEmpty) {
    auto const baseline = current_vma_stats();
    auto const impossibleSize =
        std::max<vk::DeviceSize>(total_memory_bytes(s_physicalDevice) * 4u, vk::DeviceSize{1} << 40);

    auto declarator = GraphDeclarator{};
    auto const validImage =
        declarator.transient_image(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{256u, 256u, 1u}));
    auto const validBuffer = declarator.transient_buffer(make_buffer_desc(4096u));
    auto const brokenBuffer = declarator.transient_buffer(make_buffer_desc(impossibleSize));

    add_pass(declarator, "broken", FamilyType::graphics, [&](PassDeclarator &pass) {
        std::ignore = pass.write(ImageVersion{validImage}, ImageUsage::color_attachment);
        std::ignore = pass.write(BufferVersion{validBuffer}, BufferUsage::storage);
        std::ignore = pass.write(BufferVersion{brokenBuffer}, BufferUsage::storage);
    });

    auto const ir = std::move(declarator).extract();

    RenderGraph graph{};
    expect_empty(graph);

    {
        ScopedValidationSuppress const suppress{s_validation};
        auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
        if (created.has_value()) {
            graph = std::move(*created);
        }
        ASSERT_FALSE(created.has_value());
        EXPECT_LT(created.error(), vk::Result::eSuccess);
    }

    expect_empty(graph);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, DISABLED_CreateOnOversizedImageIRReturnsErrorAndLeavesGraphEmpty) {
    auto const baseline = current_vma_stats();
    auto const limits = s_physicalDevice.getProperties().limits;
    uint32_t const dim = std::min(limits.maxImageDimension2D, 8192u);
    uint32_t const layers = std::min(limits.maxImageArrayLayers, 1024u);

    auto declarator = GraphDeclarator{};
    auto const validImage =
        declarator.transient_image(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{128u, 128u, 1u}));
    auto const brokenImage =
        declarator.transient_image(make_image_desc(vk::Format::eR32G32B32A32Sfloat, vk::Extent3D{dim, dim, 1u}, 1u, layers));

    add_pass(declarator, "broken", FamilyType::graphics, [&](PassDeclarator &pass) {
        auto const v2 = pass.write(ImageVersion{validImage}, ImageUsage::color_attachment);
        pass.read(v2, ImageUsage::sampled);
    });

    auto const ir = std::move(declarator).extract();

    RenderGraph graph{};
    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    if (created.has_value()) {
        graph = std::move(*created);
    }

    ASSERT_FALSE(created.has_value());
    EXPECT_LT(created.error(), vk::Result::eSuccess);
    expect_empty(graph);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, DISABLED_CreateOnUnsupportedFormatIRReturnsErrorAndLeavesGraphEmpty) {
    auto const unsupportedFormat = find_unsupported_color_attachment_format();
    if (unsupportedFormat == vk::Format::eUndefined) {
        GTEST_SKIP() << "Could not find an unsupported color attachment format on this device";
    }

    auto const baseline = current_vma_stats();

    auto declarator = GraphDeclarator{};
    auto const validImage =
        declarator.transient_image(make_image_desc(vk::Format::eR8G8B8A8Unorm, vk::Extent3D{128u, 128u, 1u}));
    auto const brokenImage =
        declarator.transient_image(make_image_desc(unsupportedFormat, vk::Extent3D{128u, 128u, 1u}));

    add_pass(declarator, "broken", FamilyType::graphics, [&](PassDeclarator &pass) {
        std::ignore = pass.write(ImageVersion{validImage}, ImageUsage::color_attachment);
        std::ignore = pass.write(ImageVersion{brokenImage}, ImageUsage::color_attachment);
    });

    auto const ir = std::move(declarator).extract();

    RenderGraph graph{};
    {
        ScopedValidationSuppress const suppress{s_validation};
        auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
        if (created.has_value()) {
            graph = std::move(*created);
        }
        ASSERT_FALSE(created.has_value());
        EXPECT_LT(created.error(), vk::Result::eSuccess);
    }

    expect_empty(graph);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, RepeatedCreateAndDestroyCyclesDoNotLeak) {
    auto const baseline = current_vma_stats();
    auto const ir = make_valid_ir();

    constexpr uint32_t iterations = 64u;
    VmaSnapshot expectedActive{};
    uint32_t warmedBlockCount = 0u;

    for (uint32_t iter = 0; iter < iterations; ++iter) {
        {
            auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
            ASSERT_TRUE(created.has_value()) << "Failed at iteration " << iter << ": " << vk::to_string(created.error());

            RenderGraph graph = std::move(*created);
            expect_non_empty(graph);

            auto const active = current_vma_stats();
            if (iter == 0u) {
                expectedActive = active;
            } else {
                EXPECT_EQ(active, expectedActive) << "Active allocation drift at iteration " << iter;
            }

            if (iter == 1u) {
                VmaTotalStatistics warmedStats{};
                vmaCalculateStatistics(m_vma, &warmedStats);
                warmedBlockCount = warmedStats.total.statistics.blockCount;
            }

            if ((iter % 2u) == 0u) {
                graph.reset();
                expect_empty(graph);
            }
        }

        EXPECT_EQ(current_vma_stats(), baseline) << "Leak after iteration " << iter;
    }

    VmaTotalStatistics finalStats{};
    vmaCalculateStatistics(m_vma, &finalStats);
    EXPECT_EQ(finalStats.total.statistics.allocationCount, 0u);
    EXPECT_EQ(finalStats.total.statistics.allocationBytes, 0u);
    EXPECT_LE(finalStats.total.statistics.blockCount, warmedBlockCount);
}

TEST_F(RenderGraphCreation, MoveConstructorTransfersOwnershipWithoutDoubleFreeOrLeak) {
    auto const baseline = current_vma_stats();
    auto const ir = make_valid_ir();

    auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
    ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());

    RenderGraph source = std::move(*created);
    auto const allocatedStats = current_vma_stats();
    ASSERT_GT(allocatedStats.allocationCount, baseline.allocationCount);

    RenderGraph moved{std::move(source)};
    expect_empty(source);
    expect_non_empty(moved);
    EXPECT_EQ(current_vma_stats(), allocatedStats);

    source.reset();
    expect_empty(source);
    EXPECT_EQ(current_vma_stats(), allocatedStats);

    moved.reset();
    expect_empty(moved);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, MoveAssignmentIntoEmptyAndLiveGraphsReleasesPreviousResources) {
    auto const baseline = current_vma_stats();
    auto const smallIr = make_valid_ir(128u, 16384u);
    auto const largeIr = make_valid_ir(512u, 262144u);

    auto firstCreated = RenderGraph::create(m_device, m_vma, s_families, smallIr);
    ASSERT_TRUE(firstCreated.has_value()) << vk::to_string(firstCreated.error());

    RenderGraph destination{};
    expect_empty(destination);

    destination = std::move(*firstCreated);
    expect_empty(*firstCreated);
    expect_non_empty(destination);

    auto const smallStats = current_vma_stats();
    ASSERT_GT(smallStats.allocationBytes, baseline.allocationBytes);

    auto secondCreated = RenderGraph::create(m_device, m_vma, s_families, largeIr);
    ASSERT_TRUE(secondCreated.has_value()) << vk::to_string(secondCreated.error());
    RenderGraph replacement = std::move(*secondCreated);

    auto const combinedStats = current_vma_stats();
    VmaSnapshot const expectedLargeStats{
        .allocationCount = combinedStats.allocationCount - smallStats.allocationCount,
        .allocationBytes = combinedStats.allocationBytes - smallStats.allocationBytes,
    };

    destination = std::move(replacement);
    expect_empty(replacement);
    expect_non_empty(destination);
    EXPECT_EQ(current_vma_stats(), expectedLargeStats);

    RenderGraph &selfRef = destination;
    destination = std::move(selfRef);
    expect_non_empty(destination);
    EXPECT_EQ(current_vma_stats(), expectedLargeStats);

    destination.reset();
    expect_empty(destination);
    EXPECT_EQ(current_vma_stats(), baseline);
}

TEST_F(RenderGraphCreation, MovingGraphsInsideResizingVectorKeepsResourcesIntact) {
    auto const baseline = current_vma_stats();
    auto const ir = make_valid_ir();

    constexpr uint32_t graphCount = 4u;
    std::vector<RenderGraph> graphs;
    graphs.reserve(1u);

    VmaSnapshot singleStats{};
    for (uint32_t i = 0; i < graphCount; ++i) {
        auto created = RenderGraph::create(m_device, m_vma, s_families, ir);
        ASSERT_TRUE(created.has_value()) << vk::to_string(created.error());
        graphs.push_back(std::move(*created));

        if (i == 0u) {
            singleStats = current_vma_stats();
        }
    }

    for (auto const &graph : graphs) {
        expect_non_empty(graph);
    }

    auto const totalStats = current_vma_stats();
    EXPECT_EQ(totalStats.allocationCount, singleStats.allocationCount * graphCount);
    EXPECT_EQ(totalStats.allocationBytes, singleStats.allocationBytes * graphCount);

    graphs.clear();
    EXPECT_EQ(current_vma_stats(), baseline);
}