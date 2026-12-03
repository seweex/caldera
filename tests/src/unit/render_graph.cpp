#include <cstddef>
#include <cstdint>
#include <utility>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/render_graph.hpp>

template <> class caldera::detail::TestAccess<caldera::RenderGraph> {
  public:
    [[nodiscard]] static RenderGraph make(FamilyNumbers const &families, GraphAllocator const &allocator,
                                          CompiledGraph &&compiled, GraphResources &&resources) {
        return RenderGraph{families, allocator, std::move(compiled), std::move(resources)};
    }

    [[nodiscard]] static CompiledGraph const &compiled(RenderGraph const &graph) noexcept { return graph.m_compiled; }
    [[nodiscard]] static GraphResources const &resources(RenderGraph const &graph) noexcept {
        return graph.m_resources;
    }
}; // namespace caldera::detail

namespace {
namespace detail = caldera::detail;

using caldera::FamilyNumbers;
using caldera::RenderGraph;

using Access = detail::TestAccess<RenderGraph>;

[[nodiscard]] RenderGraph make_graph(size_t const passCount = 0) {
    auto const families = FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 2};
    auto const device = vk::Device{reinterpret_cast<VkDevice>(static_cast<uintptr_t>(1))};
    auto const allocator = reinterpret_cast<VmaAllocator>(static_cast<uintptr_t>(1));

    auto compiled = detail::CompiledGraph{};
    compiled.compiledPasses.resize(passCount);

    return Access::make(families, detail::GraphAllocator{device, allocator, families}, std::move(compiled),
                        detail::GraphResources{});
}
} // namespace

TEST(RenderGraph, DefaultConstructedGraphIsEmpty) {
    auto const graph = RenderGraph{};

    EXPECT_FALSE(static_cast<bool>(graph));
    EXPECT_TRUE(!graph);
}

TEST(RenderGraph, DefaultConstructedGraphComparesEqualToNullptr) {
    auto const graph = RenderGraph{};

    EXPECT_TRUE(graph == nullptr);
    EXPECT_FALSE(graph != nullptr);
}

TEST(RenderGraph, CreatedGraphIsNotEmpty) {
    auto const graph = make_graph();

    EXPECT_TRUE(static_cast<bool>(graph));
    EXPECT_FALSE(!graph);
}

TEST(RenderGraph, CreatedGraphComparesNotEqualToNullptr) {
    auto const graph = make_graph();

    EXPECT_FALSE(graph == nullptr);
    EXPECT_TRUE(graph != nullptr);
}

TEST(RenderGraph, NullChecksAreConsistentWithEachOther) {
    auto const emptyGraph = RenderGraph{};
    auto const createdGraph = make_graph();

    EXPECT_EQ(static_cast<bool>(emptyGraph), !(emptyGraph == nullptr));
    EXPECT_EQ(!emptyGraph, emptyGraph == nullptr);
    EXPECT_EQ(static_cast<bool>(createdGraph), !(createdGraph == nullptr));
    EXPECT_EQ(!createdGraph, createdGraph == nullptr);
}

TEST(RenderGraph, ResetOfEmptyGraphIsSafe) {
    auto graph = RenderGraph{};

    graph.reset();

    EXPECT_FALSE(static_cast<bool>(graph));
}

TEST(RenderGraph, ResetCanBeCalledTwice) {
    auto graph = make_graph();

    graph.reset();
    graph.reset();

    EXPECT_FALSE(static_cast<bool>(graph));
}

TEST(RenderGraph, GraphCanBeReassignedAfterReset) {
    auto graph = make_graph();
    graph.reset();

    graph = make_graph();

    EXPECT_TRUE(static_cast<bool>(graph));
}