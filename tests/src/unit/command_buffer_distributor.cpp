#include <cstddef>
#include <cstdint>
#include <vector>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/caldera.hpp>

template <> class caldera::detail::TestAccess<caldera::CommandBufferDistributor> {
  public:
    [[nodiscard]] static vk::CommandBuffer take_buffer(CommandBufferDistributor &distributor, uint32_t const family) {
        return distributor.take_buffer(family);
    }
};

namespace {
using caldera::CommandBufferDistributor;
using Access = caldera::detail::TestAccess<CommandBufferDistributor>;

constexpr uint32_t first_family = 0;
constexpr uint32_t second_family = 1;
constexpr uint32_t sparse_family = 5;

[[nodiscard]] vk::CommandBuffer make_buffer(uint64_t const id) noexcept {
    return vk::CommandBuffer{reinterpret_cast<VkCommandBuffer>(static_cast<uintptr_t>(id))};
}

[[nodiscard]] std::vector<vk::CommandBuffer> make_buffers(uint64_t const firstId, size_t const count) {
    auto buffers = std::vector<vk::CommandBuffer>{};
    buffers.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        buffers.push_back(make_buffer(firstId + i));
    }
    return buffers;
}
} // namespace

// ---------------------------------------------------------------------------
// Feed & Take
// ---------------------------------------------------------------------------

TEST(CommandBufferDistributorTakingOrder, TakesBuffersInFeedOrder) {
    auto distributor = CommandBufferDistributor{};
    auto const buffers = make_buffers(1, 4);
    distributor.feed(first_family, buffers);

    for (auto const &expected : buffers) {
        EXPECT_EQ(Access::take_buffer(distributor, first_family), expected);
    }
}

TEST(CommandBufferDistributorTakingOrder, KeepsOrderAcrossSeveralFeeds) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBatch = make_buffers(1, 2);
    auto const secondBatch = make_buffers(10, 2);
    distributor.feed(first_family, firstBatch);
    distributor.feed(first_family, secondBatch);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[0]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[1]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), secondBatch[0]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), secondBatch[1]);
}

TEST(CommandBufferDistributor, FeedBetweenTakesContinuesTheSequence) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBatch = make_buffers(1, 2);
    auto const secondBatch = make_buffers(10, 1);
    distributor.feed(first_family, firstBatch);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[0]);

    distributor.feed(first_family, secondBatch);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[1]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), secondBatch[0]);
}

TEST(CommandBufferDistributor, FamiliesAreIndependent) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBuffers = make_buffers(1, 2);
    auto const secondBuffers = make_buffers(100, 2);
    distributor.feed(first_family, firstBuffers);
    distributor.feed(second_family, secondBuffers);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBuffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, second_family), secondBuffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBuffers[1]);
    EXPECT_EQ(Access::take_buffer(distributor, second_family), secondBuffers[1]);
}

TEST(CommandBufferDistributor, FeedsFamilyWithSparseIndex) {
    auto distributor = CommandBufferDistributor{};
    auto const buffers = make_buffers(1, 2);
    distributor.feed(sparse_family, buffers);

    EXPECT_EQ(Access::take_buffer(distributor, sparse_family), buffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, sparse_family), buffers[1]);
}

#ifndef NDEBUG
TEST(CommandBufferDistributorDeathTest, TakingFromExhaustedFamilyTerminates) {
    auto distributor = CommandBufferDistributor{};
    distributor.feed(first_family, make_buffers(1, 1));
    std::ignore = Access::take_buffer(distributor, first_family);

    EXPECT_DEATH(std::ignore = Access::take_buffer(distributor, first_family), "");
}

TEST(CommandBufferDistributorDeathTest, TakingFromUnfedFamilyTerminates) {
    auto distributor = CommandBufferDistributor{};

    EXPECT_DEATH(std::ignore = Access::take_buffer(distributor, first_family), "");
}
#endif

// ---------------------------------------------------------------------------
// Reset
// ---------------------------------------------------------------------------

TEST(CommandBufferDistributor, ResetRestartsTakingOrder) {
    auto distributor = CommandBufferDistributor{};
    auto const buffers = make_buffers(1, 3);
    distributor.feed(first_family, buffers);
    std::ignore = Access::take_buffer(distributor, first_family);
    std::ignore = Access::take_buffer(distributor, first_family);

    distributor.reset(first_family);

    for (auto const &expected : buffers) {
        EXPECT_EQ(Access::take_buffer(distributor, first_family), expected);
    }
}

TEST(CommandBufferDistributor, ResetOfFullyTakenFamily) {
    auto distributor = CommandBufferDistributor{};
    auto const buffers = make_buffers(1, 2);
    distributor.feed(first_family, buffers);
    std::ignore = Access::take_buffer(distributor, first_family);
    std::ignore = Access::take_buffer(distributor, first_family);

    distributor.reset(first_family);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), buffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), buffers[1]);
}

TEST(CommandBufferDistributor, ResetTouchesOnlyTheGivenFamily) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBuffers = make_buffers(1, 2);
    auto const secondBuffers = make_buffers(100, 2);
    distributor.feed(first_family, firstBuffers);
    distributor.feed(second_family, secondBuffers);
    std::ignore = Access::take_buffer(distributor, first_family);
    std::ignore = Access::take_buffer(distributor, second_family);

    distributor.reset(first_family);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBuffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, second_family), secondBuffers[1]);
}

TEST(CommandBufferDistributor, ResetAllRestartsEveryFamily) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBuffers = make_buffers(1, 2);
    auto const secondBuffers = make_buffers(100, 2);
    distributor.feed(first_family, firstBuffers);
    distributor.feed(second_family, secondBuffers);
    std::ignore = Access::take_buffer(distributor, first_family);
    std::ignore = Access::take_buffer(distributor, second_family);
    std::ignore = Access::take_buffer(distributor, second_family);

    distributor.reset_all();

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBuffers[0]);
    EXPECT_EQ(Access::take_buffer(distributor, second_family), secondBuffers[0]);
}

TEST(CommandBufferDistributor, ResetAllOnEmptyDistributorIsSafe) {
    auto distributor = CommandBufferDistributor{};

    distributor.reset_all();

    auto const buffers = make_buffers(1, 1);
    distributor.feed(first_family, buffers);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), buffers[0]);
}

TEST(CommandBufferDistributor, FeedAfterResetAppendsToTheSameSequence) {
    auto distributor = CommandBufferDistributor{};
    auto const firstBatch = make_buffers(1, 2);
    auto const secondBatch = make_buffers(10, 1);
    distributor.feed(first_family, firstBatch);
    std::ignore = Access::take_buffer(distributor, first_family);

    distributor.reset(first_family);
    distributor.feed(first_family, secondBatch);

    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[0]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), firstBatch[1]);
    EXPECT_EQ(Access::take_buffer(distributor, first_family), secondBatch[0]);
}