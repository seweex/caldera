#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <detail/graph_compiler.hpp>
#include <caldera/caldera.hpp>

namespace {
namespace detail = caldera::detail;

using caldera::BufferDescription;
using caldera::BufferID;
using caldera::BufferUsage;
using caldera::BufferVersion;
using caldera::FamilyNumbers;
using caldera::FamilyType;
using caldera::GraphDeclarator;
using caldera::GraphIR;
using caldera::ImageDescription;
using caldera::ImageID;
using caldera::ImageUsage;
using caldera::ImageVersion;
using caldera::ImageViewDescription;
using caldera::ImageViewID;
using caldera::PassDeclarator;
using caldera::ResourceMap;

constexpr uint32_t chain_length = 6;

constexpr vk::PipelineStageFlags2 compute_stage = vk::PipelineStageFlagBits2::eComputeShader;
constexpr vk::PipelineStageFlags2 transfer_stage = vk::PipelineStageFlagBits2::eAllTransfer;
constexpr vk::PipelineStageFlags2 graphics_stages = vk::PipelineStageFlagBits2::eVertexShader |
                                                    vk::PipelineStageFlagBits2::eGeometryShader |
                                                    vk::PipelineStageFlagBits2::eFragmentShader;

struct Compilation {
    detail::GraphAdjacencyList adjacency;
    std::vector<uint32_t> order;
    detail::CompiledGraph graph;
};

struct ThreePassGraph {
    GraphIR ir;
    ImageID image;
    BufferID first;
    BufferID second;
    ImageViewID firstView;
    ImageViewID secondView;
};

[[nodiscard]] FamilyNumbers distinct_families() noexcept {
    return FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 2};
}

[[nodiscard]] FamilyNumbers shared_families() noexcept {
    return FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 0};
}

void add_pass(GraphDeclarator &declarator, std::string_view const name, FamilyType const family,
              std::function<void(PassDeclarator &)> const &setup) {
    declarator.add_pass(name, family, setup, [](vk::CommandBuffer, ResourceMap const &) {});
}

[[nodiscard]] Compilation compile_ir(GraphIR ir, FamilyNumbers const &families) {
    detail::sort_versions(ir.imageVersions, families);
    detail::sort_versions(ir.bufferVersions, families);

    auto adjacency = detail::GraphAdjacencyList{};
    adjacency.passChildren.resize(ir.passes.size());
    adjacency.passParents.resize(ir.passes.size());

    detail::append_adjacency_list(adjacency, families, ir.imageVersions);
    detail::append_adjacency_list(adjacency, families, ir.bufferVersions);
    detail::deduplicate_adjacency_list(adjacency);

    auto order = detail::topological_sort(adjacency, families, ir.passes);
    auto graph = detail::generate_compiled_graph(ir, families, adjacency, order);

    return Compilation{std::move(adjacency), std::move(order), std::move(graph)};
}

[[nodiscard]] Compilation compile(GraphDeclarator declarator, FamilyNumbers const &families) {
    return compile_ir(std::move(declarator).extract(), families);
}

template <class ElementTy>
[[nodiscard]] auto slice(std::vector<ElementTy> const &list, uint32_t const offset, uint32_t const size) {
    auto const first = list.begin() + static_cast<std::ptrdiff_t>(offset);
    return std::vector<ElementTy>(first, first + static_cast<std::ptrdiff_t>(size));
}

[[nodiscard]] std::vector<detail::ImageBarrier> pre_image_barriers(detail::CompiledGraph const &graph,
                                                                   uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.imageBarriers, pass.imagePreBarrierOffset, pass.imagePreBarrierSize);
}

[[nodiscard]] std::vector<detail::ImageBarrier> post_image_barriers(detail::CompiledGraph const &graph,
                                                                    uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.imageBarriers, pass.imagePostBarrierOffset, pass.imagePostBarrierSize);
}

[[nodiscard]] std::vector<detail::BufferBarrier> pre_buffer_barriers(detail::CompiledGraph const &graph,
                                                                     uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.bufferBarriers, pass.bufferPreBarrierOffset, pass.bufferPreBarrierSize);
}

[[nodiscard]] std::vector<detail::BufferBarrier> post_buffer_barriers(detail::CompiledGraph const &graph,
                                                                      uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.bufferBarriers, pass.bufferPostBarrierOffset, pass.bufferPostBarrierSize);
}

[[nodiscard]] std::vector<ImageID> allowed_images(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.allowedImages, pass.allowedImageOffset, pass.allowedImageSize);
}

[[nodiscard]] std::vector<BufferID> allowed_buffers(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.allowedBuffers, pass.allowedBufferOffset, pass.allowedBufferSize);
}

[[nodiscard]] std::vector<ImageViewID> allowed_views(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.allowedImageViews, pass.allowedImageViewOffset, pass.allowedImageViewSize);
}

[[nodiscard]] std::vector<ImageID> init_images(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.initImages, pass.initImageOffset, pass.initImageSize);
}

[[nodiscard]] std::vector<BufferID> init_buffers(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.initBuffers, pass.initBufferOffset, pass.initBufferSize);
}

[[nodiscard]] std::vector<caldera::PassDependency> dependencies_of(detail::CompiledGraph const &graph,
                                                                  uint32_t const execIdx) {
    auto const &pass = graph.compiledPasses[execIdx];
    return slice(graph.passDependencies, pass.passDependencyOffset, pass.passDependencySize);
}

[[nodiscard]] std::vector<uint32_t> dependency_targets(detail::CompiledGraph const &graph, uint32_t const execIdx) {
    auto targets = std::vector<uint32_t>{};

    for (auto const &dependency : dependencies_of(graph, execIdx)) {
        targets.push_back(dependency.otherPass);
    }

    return targets;
}

[[nodiscard]] std::vector<uint32_t> parent_passes(detail::GraphAdjacencyList const &adjacency, uint32_t const passIdx) {
    auto parents = std::vector<uint32_t>{};

    for (auto const &dependency : adjacency.passParents[passIdx]) {
        parents.push_back(dependency.otherPass);
    }

    return parents;
}

[[nodiscard]] std::vector<std::string> pass_names(detail::CompiledGraph const &graph) {
    auto names = std::vector<std::string>{};

    for (auto const &pass : graph.compiledPasses) {
        names.push_back(pass.name);
    }

    return names;
}

[[nodiscard]] bool image_ranges_are_contiguous(detail::CompiledGraph const &graph) noexcept {
    uint32_t expectedOffset = 0;

    for (auto const &pass : graph.compiledPasses) {
        if (pass.imagePreBarrierOffset != expectedOffset) {
            return false;
        }
        expectedOffset += pass.imagePreBarrierSize;

        if (pass.imagePostBarrierOffset != expectedOffset) {
            return false;
        }
        expectedOffset += pass.imagePostBarrierSize;
    }

    return expectedOffset == graph.imageBarriers.size();
}

[[nodiscard]] bool buffer_ranges_are_contiguous(detail::CompiledGraph const &graph) noexcept {
    uint32_t expectedOffset = 0;

    for (auto const &pass : graph.compiledPasses) {
        if (pass.bufferPreBarrierOffset != expectedOffset) {
            return false;
        }
        expectedOffset += pass.bufferPreBarrierSize;

        if (pass.bufferPostBarrierOffset != expectedOffset) {
            return false;
        }
        expectedOffset += pass.bufferPostBarrierSize;
    }

    return expectedOffset == graph.bufferBarriers.size();
}

[[nodiscard]] std::vector<uint32_t> summarize(detail::CompiledGraph const &graph) {
    auto summary = std::vector<uint32_t>{};

    for (auto const &pass : graph.compiledPasses) {
        summary.insert(summary.end(), {pass.familyIdx,
                                       pass.imagePreBarrierOffset,
                                       pass.imagePreBarrierSize,
                                       pass.bufferPreBarrierOffset,
                                       pass.bufferPreBarrierSize,
                                       pass.imagePostBarrierOffset,
                                       pass.imagePostBarrierSize,
                                       pass.bufferPostBarrierOffset,
                                       pass.bufferPostBarrierSize,
                                       pass.initImageOffset,
                                       pass.initImageSize,
                                       pass.initBufferOffset,
                                       pass.initBufferSize,
                                       pass.allowedImageOffset,
                                       pass.allowedImageSize,
                                       pass.allowedBufferOffset,
                                       pass.allowedBufferSize,
                                       pass.allowedImageViewOffset,
                                       pass.allowedImageViewSize,
                                       pass.passDependencyOffset,
                                       pass.passDependencySize});
    }

    summary.push_back(static_cast<uint32_t>(graph.imageBarriers.size()));
    summary.push_back(static_cast<uint32_t>(graph.bufferBarriers.size()));
    summary.push_back(static_cast<uint32_t>(graph.passDependencies.size()));
    summary.push_back(static_cast<uint32_t>(graph.trackedImages.size()));
    summary.push_back(static_cast<uint32_t>(graph.trackedBuffers.size()));

    return summary;
}

[[nodiscard]] ThreePassGraph declare_three_pass_graph() {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto const first = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const second = declarator.transient_buffer(BufferDescription{.size = 256});
    auto imageVersion = ImageVersion{image};
    auto firstVersion = BufferVersion{first};
    auto secondVersion = BufferVersion{second};
    auto firstView = ImageViewID{};
    auto secondView = ImageViewID{};

    add_pass(declarator, "producer", FamilyType::graphics, [&](PassDeclarator &pass) {
        imageVersion = pass.write(imageVersion, ImageUsage::color_attachment);
        firstVersion = pass.write(firstVersion, BufferUsage::storage);
        firstView = pass.request_image_view(image, ImageViewDescription{});
    });

    add_pass(declarator, "relay", FamilyType::graphics, [&](PassDeclarator &pass) {
        pass.read(firstVersion, BufferUsage::storage);
        secondVersion = pass.write(secondVersion, BufferUsage::storage);
    });

    add_pass(declarator, "consumer", FamilyType::graphics, [&](PassDeclarator &pass) {
        pass.read(secondVersion, BufferUsage::storage);
        pass.read(imageVersion, ImageUsage::sampled);
        secondView = pass.request_image_view(image, ImageViewDescription{});
    });

    return ThreePassGraph{std::move(declarator).extract(), image, first, second, firstView, secondView};
}
} // namespace

TEST(GraphCompilation, LinearChainIsExecutedInDeclarationOrder) {
    auto declarator = GraphDeclarator{};
    auto version = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "pass0", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });

    for (uint32_t i = 1; i < chain_length; ++i) {
        add_pass(declarator, "pass" + std::to_string(i), FamilyType::compute,
                 [&](PassDeclarator &pass) { version = pass.read_write(version, BufferUsage::storage); });
    }

    auto const result = compile(std::move(declarator), distinct_families());

    auto expectedNames = std::vector<std::string>{};
    auto expectedOrder = std::vector<uint32_t>{};
    for (uint32_t i = 0; i < chain_length; ++i) {
        expectedNames.push_back("pass" + std::to_string(i));
        expectedOrder.push_back(i);
    }

    EXPECT_EQ(pass_names(result.graph), expectedNames);
    EXPECT_EQ(result.order, expectedOrder);
}

TEST(GraphCompilation, LinearChainDependsOnlyOnThePreviousPass) {
    auto declarator = GraphDeclarator{};
    auto version = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "pass0", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });

    for (uint32_t i = 1; i < chain_length; ++i) {
        add_pass(declarator, "pass" + std::to_string(i), FamilyType::compute,
                 [&](PassDeclarator &pass) { version = pass.read_write(version, BufferUsage::storage); });
    }

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_TRUE(dependency_targets(result.graph, 0).empty());
    for (uint32_t i = 1; i < chain_length; ++i) {
        EXPECT_EQ(dependency_targets(result.graph, i), (std::vector<uint32_t>{i - 1}));
    }
}

TEST(GraphCompilation, DiamondGraphHasExpectedChildrenAndParents) {
    auto declarator = GraphDeclarator{};
    auto versionA = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionB = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionC = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "producer", FamilyType::compute,
             [&](PassDeclarator &pass) { versionA = pass.write(versionA, BufferUsage::storage); });
    add_pass(declarator, "left", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionA, BufferUsage::storage);
        versionB = pass.write(versionB, BufferUsage::storage);
    });
    add_pass(declarator, "right", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionA, BufferUsage::storage);
        versionC = pass.write(versionC, BufferUsage::storage);
    });
    add_pass(declarator, "merge", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionB, BufferUsage::storage);
        pass.read(versionC, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.adjacency.passChildren[0], (std::vector<uint32_t>{1, 2}));
    EXPECT_EQ(result.adjacency.passChildren[1], (std::vector<uint32_t>{3}));
    EXPECT_EQ(result.adjacency.passChildren[2], (std::vector<uint32_t>{3}));
    EXPECT_TRUE(result.adjacency.passChildren[3].empty());

    EXPECT_TRUE(parent_passes(result.adjacency, 0).empty());
    EXPECT_EQ(parent_passes(result.adjacency, 1), (std::vector<uint32_t>{0}));
    EXPECT_EQ(parent_passes(result.adjacency, 2), (std::vector<uint32_t>{0}));
    EXPECT_EQ(parent_passes(result.adjacency, 3), (std::vector<uint32_t>{1, 2}));
}

TEST(GraphCompilation, DiamondGraphHasExpectedPassDependencies) {
    auto declarator = GraphDeclarator{};
    auto versionA = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionB = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionC = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "producer", FamilyType::compute,
             [&](PassDeclarator &pass) { versionA = pass.write(versionA, BufferUsage::storage); });
    add_pass(declarator, "left", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionA, BufferUsage::storage);
        versionB = pass.write(versionB, BufferUsage::storage);
    });
    add_pass(declarator, "right", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionA, BufferUsage::storage);
        versionC = pass.write(versionC, BufferUsage::storage);
    });
    add_pass(declarator, "merge", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(versionB, BufferUsage::storage);
        pass.read(versionC, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.order, (std::vector<uint32_t>{0, 1, 2, 3}));
    EXPECT_TRUE(dependency_targets(result.graph, 0).empty());
    EXPECT_EQ(dependency_targets(result.graph, 1), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 2), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 3), (std::vector<uint32_t>{1, 2}));

    for (auto const &dependency : result.graph.passDependencies) {
        EXPECT_EQ(dependency.srcStages, compute_stage);
        EXPECT_EQ(dependency.dstStages, compute_stage);
    }
}

TEST(GraphCompilation, ReadersOfOneVersionDoNotDependOnEachOtherAndWriterWaitsForAll) {
    auto declarator = GraphDeclarator{};
    auto version = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "writer", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    for (uint32_t i = 0; i < 3; ++i) {
        add_pass(declarator, "reader" + std::to_string(i), FamilyType::compute,
                 [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });
    }
    add_pass(declarator, "overwriter", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.order, (std::vector<uint32_t>{0, 1, 2, 3, 4}));
    EXPECT_TRUE(dependency_targets(result.graph, 0).empty());
    EXPECT_EQ(dependency_targets(result.graph, 1), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 2), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 3), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 4), (std::vector<uint32_t>{1, 2, 3}));
}

TEST(GraphCompilation, ReadersOfOneVersionShareBarriersAndWriterGetsOneBarrierForAllOfThem) {
    auto declarator = GraphDeclarator{};
    auto version = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "writer", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    for (uint32_t i = 0; i < 3; ++i) {
        add_pass(declarator, "reader" + std::to_string(i), FamilyType::compute,
                 [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });
    }
    add_pass(declarator, "overwriter", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.bufferBarriers.size(), 3U);
    EXPECT_EQ(pre_buffer_barriers(graph, 0).size(), 1U);
    EXPECT_EQ(pre_buffer_barriers(graph, 1).size(), 1U);
    EXPECT_EQ(pre_buffer_barriers(graph, 2).size(), 0U);
    EXPECT_EQ(pre_buffer_barriers(graph, 3).size(), 0U);
    EXPECT_EQ(pre_buffer_barriers(graph, 4).size(), 1U);

    for (uint32_t i = 0; i < graph.compiledPasses.size(); ++i) {
        EXPECT_TRUE(post_buffer_barriers(graph, i).empty());
    }

    auto const readAfterWrite = pre_buffer_barriers(graph, 1)[0];
    EXPECT_EQ(readAfterWrite.srcAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageWrite});
    EXPECT_EQ(readAfterWrite.dstAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageRead});

    auto const writeAfterReads = pre_buffer_barriers(graph, 4)[0];
    EXPECT_EQ(writeAfterReads.srcStages, compute_stage);
    EXPECT_EQ(writeAfterReads.srcAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageRead});
    EXPECT_EQ(writeAfterReads.dstStages, compute_stage);
    EXPECT_EQ(writeAfterReads.dstAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageWrite});
}

TEST(GraphCompilation, BarrierRangesOfPassesAreContiguousAndDisjoint) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto imageVersion = ImageVersion{image};
    auto bufferVersion = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "producer", FamilyType::graphics, [&](PassDeclarator &pass) {
        imageVersion = pass.write(imageVersion, ImageUsage::color_attachment);
        bufferVersion = pass.write(bufferVersion, BufferUsage::storage);
    });
    add_pass(declarator, "consumer", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(imageVersion, ImageUsage::sampled);
        pass.read(bufferVersion, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_TRUE(image_ranges_are_contiguous(graph));
    EXPECT_TRUE(buffer_ranges_are_contiguous(graph));
    EXPECT_EQ(graph.imageBarriers.size(), 3U);
    EXPECT_EQ(graph.bufferBarriers.size(), 3U);
}

TEST(GraphCompilation, BarrierRangesPointToBarriersOfTheirPasses) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto imageVersion = ImageVersion{image};

    add_pass(declarator, "producer", FamilyType::graphics, [&](PassDeclarator &pass) {
        imageVersion = pass.write(imageVersion, ImageUsage::color_attachment);
    });
    add_pass(declarator, "consumer", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(imageVersion, ImageUsage::sampled); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    ASSERT_EQ(pre_image_barriers(graph, 0).size(), 1U);
    ASSERT_EQ(post_image_barriers(graph, 0).size(), 1U);
    ASSERT_EQ(pre_image_barriers(graph, 1).size(), 1U);
    EXPECT_TRUE(post_image_barriers(graph, 1).empty());

    auto const initial = pre_image_barriers(graph, 0)[0];
    EXPECT_EQ(initial.oldLayout, vk::ImageLayout::eUndefined);
    EXPECT_EQ(initial.newLayout, vk::ImageLayout::eColorAttachmentOptimal);

    auto const release = post_image_barriers(graph, 0)[0];
    EXPECT_EQ(release.dstStages, vk::PipelineStageFlags2{});
    EXPECT_EQ(release.dstAccess, vk::AccessFlags2{});
    EXPECT_EQ(release.srcFamilyIdx, 0U);
    EXPECT_EQ(release.dstFamilyIdx, 2U);

    auto const acquire = pre_image_barriers(graph, 1)[0];
    EXPECT_EQ(acquire.srcStages, vk::PipelineStageFlags2{});
    EXPECT_EQ(acquire.srcAccess, vk::AccessFlags2{});
    EXPECT_EQ(acquire.dstStages, compute_stage);
    EXPECT_EQ(acquire.oldLayout, vk::ImageLayout::eColorAttachmentOptimal);
    EXPECT_EQ(acquire.newLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
}

TEST(GraphCompilation, MixedGraphHasExpectedBarrierCountsPerPass) {
    auto const source = declare_three_pass_graph();

    auto const result = compile_ir(source.ir, distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.imageBarriers.size(), 2U);
    EXPECT_EQ(graph.bufferBarriers.size(), 4U);

    EXPECT_EQ(pre_image_barriers(graph, 0).size(), 1U);
    EXPECT_EQ(pre_image_barriers(graph, 1).size(), 0U);
    EXPECT_EQ(pre_image_barriers(graph, 2).size(), 1U);

    EXPECT_EQ(pre_buffer_barriers(graph, 0).size(), 1U);
    EXPECT_EQ(pre_buffer_barriers(graph, 1).size(), 2U);
    EXPECT_EQ(pre_buffer_barriers(graph, 2).size(), 1U);

    for (uint32_t i = 0; i < 3; ++i) {
        EXPECT_TRUE(post_image_barriers(graph, i).empty());
        EXPECT_TRUE(post_buffer_barriers(graph, i).empty());
    }

    EXPECT_TRUE(image_ranges_are_contiguous(graph));
    EXPECT_TRUE(buffer_ranges_are_contiguous(graph));
}

TEST(GraphCompilation, MixedGraphImageBarriersTransitionLayoutsInOrder) {
    auto const source = declare_three_pass_graph();

    auto const result = compile_ir(source.ir, distinct_families());
    auto const &graph = result.graph;

    auto const initial = pre_image_barriers(graph, 0)[0];
    EXPECT_EQ(initial.id, source.image);
    EXPECT_EQ(initial.oldLayout, vk::ImageLayout::eUndefined);
    EXPECT_EQ(initial.newLayout, vk::ImageLayout::eColorAttachmentOptimal);

    auto const sampled = pre_image_barriers(graph, 2)[0];
    EXPECT_EQ(sampled.id, source.image);
    EXPECT_EQ(sampled.oldLayout, vk::ImageLayout::eColorAttachmentOptimal);
    EXPECT_EQ(sampled.newLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
    EXPECT_EQ(sampled.srcAccess, vk::AccessFlags2{vk::AccessFlagBits2::eColorAttachmentWrite});
    EXPECT_EQ(sampled.dstAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderSampledRead});
}

TEST(GraphCompilation, RepeatedReadsInOnePassProduceSingleBarrierAndSingleDependency) {
    auto declarator = GraphDeclarator{};
    auto version = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "writer", FamilyType::compute,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    add_pass(declarator, "reader", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(version, BufferUsage::storage);
        pass.read(version, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.graph.bufferBarriers.size(), 2U);
    EXPECT_EQ(pre_buffer_barriers(result.graph, 1).size(), 1U);
    EXPECT_EQ(parent_passes(result.adjacency, 1), (std::vector<uint32_t>{0}));
    EXPECT_EQ(dependency_targets(result.graph, 1), (std::vector<uint32_t>{0}));
}

TEST(GraphCompilation, DependenciesOfOnePassPairAreMergedAcrossResources) {
    auto declarator = GraphDeclarator{};
    auto storageVersion = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto transferVersion = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "writer", FamilyType::compute, [&](PassDeclarator &pass) {
        storageVersion = pass.write(storageVersion, BufferUsage::storage);
        transferVersion = pass.write(transferVersion, BufferUsage::transfer);
    });
    add_pass(declarator, "reader", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(storageVersion, BufferUsage::storage);
        pass.read(transferVersion, BufferUsage::transfer);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const dependencies = dependencies_of(result.graph, 1);
    ASSERT_EQ(dependencies.size(), 1U);
    EXPECT_EQ(dependencies[0].otherPass, 0U);
    EXPECT_EQ(dependencies[0].srcStages, compute_stage | transfer_stage);
    EXPECT_EQ(dependencies[0].dstStages, compute_stage | transfer_stage);
    EXPECT_EQ(result.graph.bufferBarriers.size(), 4U);
}

TEST(GraphCompilation, AllowedResourcesOfEachPassContainOnlyItsOwnResources) {
    auto const source = declare_three_pass_graph();

    auto const result = compile_ir(source.ir, distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(allowed_images(graph, 0), (std::vector<ImageID>{source.image}));
    EXPECT_TRUE(allowed_images(graph, 1).empty());
    EXPECT_EQ(allowed_images(graph, 2), (std::vector<ImageID>{source.image}));

    EXPECT_EQ(allowed_buffers(graph, 0), (std::vector<BufferID>{source.first}));
    EXPECT_EQ(allowed_buffers(graph, 1), (std::vector<BufferID>{source.first, source.second}));
    EXPECT_EQ(allowed_buffers(graph, 2), (std::vector<BufferID>{source.second}));
}

TEST(GraphCompilation, AllowedImageViewsBelongToThePassesThatRequestedThem) {
    auto const source = declare_three_pass_graph();

    auto const result = compile_ir(source.ir, distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(allowed_views(graph, 0), (std::vector<ImageViewID>{source.firstView}));
    EXPECT_TRUE(allowed_views(graph, 1).empty());
    EXPECT_EQ(allowed_views(graph, 2), (std::vector<ImageViewID>{source.secondView}));
}

TEST(GraphCompilation, AllowedListsAreFollowedByExecutionOrderOfPasses) {
    auto declarator = GraphDeclarator{};
    auto const graphicsBuffer = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const computeBuffer = declarator.transient_buffer(BufferDescription{.size = 256});

    add_pass(declarator, "graphicsPass", FamilyType::graphics, [&](PassDeclarator &pass) {
        std::ignore = pass.write(BufferVersion{graphicsBuffer}, BufferUsage::storage);
    });
    add_pass(declarator, "computePass", FamilyType::compute, [&](PassDeclarator &pass) {
        std::ignore = pass.write(BufferVersion{computeBuffer}, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(pass_names(result.graph), (std::vector<std::string>{"graphicsPass", "computePass"}));
    EXPECT_EQ(allowed_buffers(result.graph, 0), (std::vector<BufferID>{graphicsBuffer}));
    EXPECT_EQ(allowed_buffers(result.graph, 1), (std::vector<BufferID>{computeBuffer}));
}

TEST(GraphCompilation, TrackedBuffersKeepFirstAndLastTouchingPass) {
    auto declarator = GraphDeclarator{};
    auto const bufferX = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const bufferA = declarator.transient_buffer(BufferDescription{.size = 256});
    auto versionX = BufferVersion{bufferX};
    auto versionA = BufferVersion{bufferA};

    add_pass(declarator, "writeX", FamilyType::compute,
             [&](PassDeclarator &pass) { versionX = pass.write(versionX, BufferUsage::storage); });
    add_pass(declarator, "writeA", FamilyType::compute,
             [&](PassDeclarator &pass) { versionA = pass.write(versionA, BufferUsage::storage); });
    add_pass(declarator, "readA0", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(versionA, BufferUsage::storage); });
    add_pass(declarator, "readA1", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(versionA, BufferUsage::storage); });
    add_pass(declarator, "readX", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(versionX, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const &trackedA = result.graph.trackedBuffers.at(bufferA);
    EXPECT_EQ(trackedA.firstTouch.passIdx, 1U);
    EXPECT_EQ(trackedA.firstTouch.access, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageWrite});
    EXPECT_EQ(trackedA.lastTouch.passIdx, 3U);
    EXPECT_EQ(trackedA.lastTouch.access, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageRead});

    auto const &trackedX = result.graph.trackedBuffers.at(bufferX);
    EXPECT_EQ(trackedX.firstTouch.passIdx, 0U);
    EXPECT_EQ(trackedX.lastTouch.passIdx, 4U);
}

TEST(GraphCompilation, TrackedImageWithSingleTouchHasEqualFirstAndLastTouch) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});

    add_pass(declarator, "idle", FamilyType::compute, [](PassDeclarator &) {});
    add_pass(declarator, "writer", FamilyType::graphics, [&](PassDeclarator &pass) {
        std::ignore = pass.write(ImageVersion{image}, ImageUsage::color_attachment);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const &tracked = result.graph.trackedImages.at(image);
    EXPECT_EQ(tracked.firstTouch.passIdx, 1U);
    EXPECT_EQ(tracked.lastTouch.passIdx, 1U);
}

TEST(GraphCompilation, ImageUsageFlagsAreMergedAcrossAllTouchingPasses) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto version = ImageVersion{image};

    add_pass(declarator, "writer", FamilyType::graphics, [&](PassDeclarator &pass) {
        version = pass.write(version, ImageUsage::color_attachment);
    });
    add_pass(declarator, "sampler", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::sampled); });
    add_pass(declarator, "copier", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::transfer); });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const &tracked = result.graph.trackedImages.at(image);
    EXPECT_EQ(tracked.usages, vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
                                  vk::ImageUsageFlagBits::eTransferSrc);
    EXPECT_EQ(tracked.aspect, vk::ImageAspectFlags{vk::ImageAspectFlagBits::eColor});
}

TEST(GraphCompilation, DepthImageAspectCoversDepthAndStencil) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto version = ImageVersion{image};

    add_pass(declarator, "depthWriter", FamilyType::graphics, [&](PassDeclarator &pass) {
        version = pass.write(version, ImageUsage::depth_stencil_attachment);
    });
    add_pass(declarator, "depthReader", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::depth_stencil_attachment); });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const &tracked = result.graph.trackedImages.at(image);
    EXPECT_EQ(tracked.usages, vk::ImageUsageFlags{vk::ImageUsageFlagBits::eDepthStencilAttachment});
    EXPECT_EQ(tracked.aspect, vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil);
}

TEST(GraphCompilation, BufferUsageFlagsAreMergedAcrossAllTouchingPasses) {
    auto declarator = GraphDeclarator{};
    auto const buffer = declarator.transient_buffer(BufferDescription{.size = 256});
    auto version = BufferVersion{buffer};

    add_pass(declarator, "writer", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::transfer); });
    add_pass(declarator, "storageReader", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });
    add_pass(declarator, "vertexReader", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, BufferUsage::vertices); });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.graph.trackedBuffers.at(buffer).usages,
              vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eStorageBuffer |
                  vk::BufferUsageFlagBits::eVertexBuffer);
}

TEST(GraphCompilation, PersistentBuffersAreInitializedInTheirFirstPassAndTransientOnesAreNot) {
    auto declarator = GraphDeclarator{};
    auto const transient = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const firstPersistent = BufferID{.isTransient = 0, .index = 0};
    auto const secondPersistent = BufferID{.isTransient = 0, .index = 1};
    auto transientVersion = BufferVersion{transient};

    add_pass(declarator, "transientWriter", FamilyType::compute, [&](PassDeclarator &pass) {
        transientVersion = pass.write(transientVersion, BufferUsage::storage);
    });
    add_pass(declarator, "firstReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(BufferVersion{secondPersistent}, BufferUsage::storage); });
    add_pass(declarator, "secondReader", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(BufferVersion{firstPersistent}, BufferUsage::storage);
        pass.read(BufferVersion{secondPersistent}, BufferUsage::storage);
        pass.read(transientVersion, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_TRUE(init_buffers(graph, 0).empty());
    EXPECT_EQ(init_buffers(graph, 1), (std::vector<BufferID>{secondPersistent}));
    EXPECT_EQ(init_buffers(graph, 2), (std::vector<BufferID>{firstPersistent}));
    EXPECT_EQ(graph.initBuffers.size(), 2U);
}

TEST(GraphCompilation, PersistentBuffersGetNoBarrierOnFirstTouchOrOnPlainReads) {
    auto declarator = GraphDeclarator{};
    auto const transient = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const persistent = BufferID{.isTransient = 0, .index = 0};
    auto transientVersion = BufferVersion{transient};

    add_pass(declarator, "transientWriter", FamilyType::compute, [&](PassDeclarator &pass) {
        transientVersion = pass.write(transientVersion, BufferUsage::storage);
    });
    add_pass(declarator, "firstReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(BufferVersion{persistent}, BufferUsage::storage); });
    add_pass(declarator, "secondReader", FamilyType::compute, [&](PassDeclarator &pass) {
        pass.read(BufferVersion{persistent}, BufferUsage::storage);
        pass.read(transientVersion, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.graph.bufferBarriers.size(), 2U);
    EXPECT_TRUE(std::ranges::all_of(result.graph.bufferBarriers,
                                    [&](detail::BufferBarrier const &barrier) { return barrier.id == transient; }));
}

TEST(GraphCompilation, WriteAfterReadOfPersistentBufferGetsBarrierButNotFirstRead) {
    auto declarator = GraphDeclarator{};
    auto const persistent = BufferID{.isTransient = 0, .index = 0};

    add_pass(declarator, "reader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(BufferVersion{persistent}, BufferUsage::storage); });
    add_pass(declarator, "writer", FamilyType::compute, [&](PassDeclarator &pass) {
        std::ignore = pass.write(BufferVersion{persistent}, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.graph.bufferBarriers.size(), 1U);
    EXPECT_TRUE(pre_buffer_barriers(result.graph, 0).empty());
    ASSERT_EQ(pre_buffer_barriers(result.graph, 1).size(), 1U);
    EXPECT_EQ(init_buffers(result.graph, 0), (std::vector<BufferID>{persistent}));
}

TEST(GraphCompilation, PersistentImagesAreInitializedAndTransientImagesStartFromUndefinedLayout) {
    auto declarator = GraphDeclarator{};
    auto const transient = declarator.transient_image(ImageDescription{});
    auto const persistent = ImageID{.isTransient = 0, .index = 0};
    auto transientVersion = ImageVersion{transient};

    add_pass(declarator, "persistentReader", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(ImageVersion{persistent}, ImageUsage::sampled); });
    add_pass(declarator, "transientWriter", FamilyType::graphics, [&](PassDeclarator &pass) {
        transientVersion = pass.write(transientVersion, ImageUsage::color_attachment);
    });
    add_pass(declarator, "transientReader", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(transientVersion, ImageUsage::sampled); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.initImages, (std::vector<ImageID>{persistent}));
    EXPECT_EQ(init_images(graph, 0), (std::vector<ImageID>{persistent}));

    ASSERT_EQ(graph.imageBarriers.size(), 2U);
    EXPECT_TRUE(std::ranges::all_of(graph.imageBarriers,
                                    [&](detail::ImageBarrier const &barrier) { return barrier.id == transient; }));
    EXPECT_EQ(graph.imageBarriers[0].oldLayout, vk::ImageLayout::eUndefined);
}

TEST(GraphCompilation, BufferOwnershipTransitionGivesReleaseAndAcquireInRightPasses) {
    auto declarator = GraphDeclarator{};
    auto const buffer = declarator.transient_buffer(BufferDescription{.size = 256});
    auto version = BufferVersion{buffer};

    add_pass(declarator, "graphicsWriter", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    add_pass(declarator, "computeReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.compiledPasses[0].familyIdx, 0U);
    EXPECT_EQ(graph.compiledPasses[1].familyIdx, 2U);
    EXPECT_EQ(graph.bufferBarriers.size(), 3U);

    ASSERT_EQ(post_buffer_barriers(graph, 0).size(), 1U);
    ASSERT_EQ(pre_buffer_barriers(graph, 1).size(), 1U);
    EXPECT_TRUE(post_buffer_barriers(graph, 1).empty());

    auto const release = post_buffer_barriers(graph, 0)[0];
    EXPECT_EQ(release.srcFamilyIdx, 0U);
    EXPECT_EQ(release.dstFamilyIdx, 2U);
    EXPECT_EQ(release.srcStages, graphics_stages);
    EXPECT_EQ(release.srcAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageWrite});
    EXPECT_EQ(release.dstStages, vk::PipelineStageFlags2{});
    EXPECT_EQ(release.dstAccess, vk::AccessFlags2{});

    auto const acquire = pre_buffer_barriers(graph, 1)[0];
    EXPECT_EQ(acquire.srcFamilyIdx, 0U);
    EXPECT_EQ(acquire.dstFamilyIdx, 2U);
    EXPECT_EQ(acquire.srcStages, vk::PipelineStageFlags2{});
    EXPECT_EQ(acquire.srcAccess, vk::AccessFlags2{});
    EXPECT_EQ(acquire.dstStages, compute_stage);
    EXPECT_EQ(acquire.dstAccess, vk::AccessFlags2{vk::AccessFlagBits2::eShaderStorageRead});
}

TEST(GraphCompilation, ImageOwnershipTransitionGivesReleaseAndAcquireWithSameLayoutChange) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto version = ImageVersion{image};

    add_pass(declarator, "graphicsWriter", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, ImageUsage::color_attachment); });
    add_pass(declarator, "computeReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::sampled); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.imageBarriers.size(), 3U);
    ASSERT_EQ(post_image_barriers(graph, 0).size(), 1U);
    ASSERT_EQ(pre_image_barriers(graph, 1).size(), 1U);

    auto const release = post_image_barriers(graph, 0)[0];
    auto const acquire = pre_image_barriers(graph, 1)[0];

    for (auto const &barrier : {release, acquire}) {
        EXPECT_EQ(barrier.id, image);
        EXPECT_EQ(barrier.srcFamilyIdx, 0U);
        EXPECT_EQ(barrier.dstFamilyIdx, 2U);
        EXPECT_EQ(barrier.oldLayout, vk::ImageLayout::eColorAttachmentOptimal);
        EXPECT_EQ(barrier.newLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
    }
}

TEST(GraphCompilation, OwnershipTransitionDependsOnTheReleasingPassByExecutionIndex) {
    auto declarator = GraphDeclarator{};
    auto const buffer = declarator.transient_buffer(BufferDescription{.size = 256});
    auto version = BufferVersion{buffer};

    add_pass(declarator, "graphicsWriter", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    add_pass(declarator, "computeReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());

    auto const dependencies = dependencies_of(result.graph, 1);
    ASSERT_EQ(dependencies.size(), 1U);
    EXPECT_EQ(dependencies[0].otherPass, 0U);
    EXPECT_EQ(dependencies[0].srcStages, graphics_stages);
    EXPECT_EQ(dependencies[0].dstStages, compute_stage);
}

TEST(GraphCompilation, FamilyTypesSharingOneFamilyIndexDoNotTransferOwnership) {
    auto declarator = GraphDeclarator{};
    auto const buffer = declarator.transient_buffer(BufferDescription{.size = 256});
    auto version = BufferVersion{buffer};

    add_pass(declarator, "graphicsWriter", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, BufferUsage::storage); });
    add_pass(declarator, "computeReader", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(version, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), shared_families());
    auto const &graph = result.graph;

    EXPECT_EQ(graph.compiledPasses[0].familyIdx, graph.compiledPasses[1].familyIdx);
    EXPECT_EQ(graph.bufferBarriers.size(), 2U);
    EXPECT_TRUE(post_buffer_barriers(graph, 0).empty());
    EXPECT_TRUE(post_buffer_barriers(graph, 1).empty());

    auto const barrier = pre_buffer_barriers(graph, 1)[0];
    EXPECT_EQ(barrier.srcFamilyIdx, vk::QueueFamilyIgnored);
    EXPECT_EQ(barrier.dstFamilyIdx, vk::QueueFamilyIgnored);
}

TEST(GraphCompilation, IndependentPassesOfOneQueueAreExecutedInARow) {
    auto declarator = GraphDeclarator{};
    auto versionA = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionB = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "graphicsProducer", FamilyType::graphics,
             [&](PassDeclarator &pass) { versionA = pass.write(versionA, BufferUsage::storage); });
    add_pass(declarator, "computeProducer", FamilyType::compute,
             [&](PassDeclarator &pass) { versionB = pass.write(versionB, BufferUsage::storage); });
    add_pass(declarator, "graphicsConsumer", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(versionA, BufferUsage::storage); });
    add_pass(declarator, "computeConsumer", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(versionB, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_EQ(result.order, (std::vector<uint32_t>{0, 2, 1, 3}));
    EXPECT_EQ(pass_names(result.graph), (std::vector<std::string>{"graphicsProducer", "graphicsConsumer",
                                                                  "computeProducer", "computeConsumer"}));
    EXPECT_EQ(result.graph.compiledPasses[0].familyIdx, 0U);
    EXPECT_EQ(result.graph.compiledPasses[1].familyIdx, 0U);
    EXPECT_EQ(result.graph.compiledPasses[2].familyIdx, 2U);
    EXPECT_EQ(result.graph.compiledPasses[3].familyIdx, 2U);
}

TEST(GraphCompilation, PassDependenciesUseExecutionIndicesInsteadOfDeclarationIndices) {
    auto declarator = GraphDeclarator{};
    auto versionA = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};
    auto versionB = BufferVersion{declarator.transient_buffer(BufferDescription{.size = 256})};

    add_pass(declarator, "graphicsProducer", FamilyType::graphics,
             [&](PassDeclarator &pass) { versionA = pass.write(versionA, BufferUsage::storage); });
    add_pass(declarator, "computeProducer", FamilyType::compute,
             [&](PassDeclarator &pass) { versionB = pass.write(versionB, BufferUsage::storage); });
    add_pass(declarator, "graphicsConsumer", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(versionA, BufferUsage::storage); });
    add_pass(declarator, "computeConsumer", FamilyType::compute,
             [&](PassDeclarator &pass) { pass.read(versionB, BufferUsage::storage); });

    auto const result = compile(std::move(declarator), distinct_families());

    EXPECT_TRUE(dependency_targets(result.graph, 0).empty());
    EXPECT_EQ(dependency_targets(result.graph, 1), (std::vector<uint32_t>{0}));
    EXPECT_TRUE(dependency_targets(result.graph, 2).empty());
    EXPECT_EQ(dependency_targets(result.graph, 3), (std::vector<uint32_t>{2}));
}

TEST(GraphCompilation, ReadersWithTheSameLayoutAreGroupedToSaveLayoutTransitions) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto version = ImageVersion{image};

    add_pass(declarator, "writer", FamilyType::graphics,
             [&](PassDeclarator &pass) { version = pass.write(version, ImageUsage::color_attachment); });
    add_pass(declarator, "sampledFirst", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::sampled); });
    add_pass(declarator, "transferRead", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::transfer); });
    add_pass(declarator, "sampledSecond", FamilyType::graphics,
             [&](PassDeclarator &pass) { pass.read(version, ImageUsage::sampled); });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_EQ(pass_names(graph),
              (std::vector<std::string>{"writer", "sampledFirst", "sampledSecond", "transferRead"}));
    EXPECT_EQ(dependency_targets(graph, 3), (std::vector<uint32_t>{1, 2}));

    EXPECT_EQ(graph.imageBarriers.size(), 3U);
    EXPECT_EQ(pre_image_barriers(graph, 0).size(), 1U);
    EXPECT_EQ(pre_image_barriers(graph, 1).size(), 1U);
    EXPECT_EQ(pre_image_barriers(graph, 2).size(), 0U);
    ASSERT_EQ(pre_image_barriers(graph, 3).size(), 1U);

    auto const layoutChange = pre_image_barriers(graph, 3)[0];
    EXPECT_EQ(layoutChange.oldLayout, vk::ImageLayout::eShaderReadOnlyOptimal);
    EXPECT_EQ(layoutChange.newLayout, vk::ImageLayout::eTransferSrcOptimal);
}

TEST(GraphCompilation, EmptyGraphCompilesToEmptyStructures) {
    auto const result = compile(GraphDeclarator{}, distinct_families());
    auto const &graph = result.graph;

    EXPECT_TRUE(result.order.empty());
    EXPECT_TRUE(graph.compiledPasses.empty());
    EXPECT_TRUE(graph.imageBarriers.empty());
    EXPECT_TRUE(graph.bufferBarriers.empty());
    EXPECT_TRUE(graph.initImages.empty());
    EXPECT_TRUE(graph.initBuffers.empty());
    EXPECT_TRUE(graph.allowedImages.empty());
    EXPECT_TRUE(graph.allowedBuffers.empty());
    EXPECT_TRUE(graph.allowedImageViews.empty());
    EXPECT_TRUE(graph.passDependencies.empty());
    EXPECT_TRUE(graph.trackedImages.empty());
    EXPECT_TRUE(graph.trackedBuffers.empty());
}

TEST(GraphCompilation, SinglePassWithoutResourcesCompilesToTrivialPass) {
    auto declarator = GraphDeclarator{};
    add_pass(declarator, "lonely", FamilyType::compute, [](PassDeclarator &) {});

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    ASSERT_EQ(graph.compiledPasses.size(), 1U);
    EXPECT_EQ(result.order, (std::vector<uint32_t>{0}));

    auto const &pass = graph.compiledPasses[0];
    EXPECT_EQ(pass.name, "lonely");
    EXPECT_EQ(pass.familyIdx, 2U);
    EXPECT_EQ(pass.imagePreBarrierSize, 0U);
    EXPECT_EQ(pass.bufferPreBarrierSize, 0U);
    EXPECT_EQ(pass.imagePostBarrierSize, 0U);
    EXPECT_EQ(pass.bufferPostBarrierSize, 0U);
    EXPECT_EQ(pass.initImageSize, 0U);
    EXPECT_EQ(pass.initBufferSize, 0U);
    EXPECT_EQ(pass.allowedImageSize, 0U);
    EXPECT_EQ(pass.allowedBufferSize, 0U);
    EXPECT_EQ(pass.allowedImageViewSize, 0U);
    EXPECT_EQ(pass.passDependencySize, 0U);
    EXPECT_TRUE(graph.passDependencies.empty());
}

TEST(GraphCompilation, DeclaredButUnusedResourcesAreNotTracked) {
    auto declarator = GraphDeclarator{};
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = declarator.transient_buffer(BufferDescription{.size = 256});
    auto const usedBuffer = declarator.transient_buffer(BufferDescription{.size = 256});

    add_pass(declarator, "writer", FamilyType::compute, [&](PassDeclarator &pass) {
        std::ignore = pass.write(BufferVersion{usedBuffer}, BufferUsage::storage);
    });

    auto const result = compile(std::move(declarator), distinct_families());
    auto const &graph = result.graph;

    EXPECT_TRUE(graph.trackedImages.empty());
    ASSERT_EQ(graph.trackedBuffers.size(), 1U);
    EXPECT_TRUE(graph.trackedBuffers.contains(usedBuffer));
    EXPECT_TRUE(graph.imageBarriers.empty());
    EXPECT_EQ(graph.bufferBarriers.size(), 1U);
    EXPECT_EQ(allowed_buffers(graph, 0), (std::vector<BufferID>{usedBuffer}));
}

TEST(GraphCompilation, SameIRIsCompiledDeterministically) {
    auto const source = declare_three_pass_graph();

    auto const first = compile_ir(source.ir, distinct_families());
    auto const second = compile_ir(source.ir, distinct_families());

    EXPECT_EQ(first.order, second.order);
    EXPECT_EQ(pass_names(first.graph), pass_names(second.graph));
    EXPECT_EQ(first.adjacency.passChildren, second.adjacency.passChildren);
    EXPECT_EQ(summarize(first.graph), summarize(second.graph));
}