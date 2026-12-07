#include <cstdint>

#include <gtest/gtest.h>
#include <vk_mem_alloc.h>
#include <vulkan/vulkan.hpp>

#include <caldera/detail/graph_allocator.hpp>

namespace {
namespace detail = caldera::detail;

using caldera::FamilyNumbers;
using detail::GraphAllocator;

[[nodiscard]] vk::Device make_device(uint64_t const id) {
    return vk::Device{reinterpret_cast<VkDevice>(static_cast<uintptr_t>(id))};
}

[[nodiscard]] VmaAllocator make_allocator(uint64_t const id) {
    return reinterpret_cast<VmaAllocator>(static_cast<uintptr_t>(id));
}

[[nodiscard]] FamilyNumbers make_families() noexcept {
    return FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 2};
}

[[nodiscard]] GraphAllocator make_valid_allocator() {
    return GraphAllocator{make_device(1), make_allocator(1), make_families()};
}
} // namespace

TEST(GraphAllocator, ValidWithDeviceAndAllocator) {
    auto const allocator = make_valid_allocator();

    EXPECT_TRUE(allocator.is_valid());
}

TEST(GraphAllocator, NotValidWithoutDevice) {
    auto const allocator = GraphAllocator{vk::Device{}, make_allocator(1), make_families()};

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, NotValidWithoutVmaAllocator) {
    auto const allocator = GraphAllocator{make_device(1), nullptr, make_families()};

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, NotValidWithoutDeviceAndVmaAllocator) {
    auto const allocator = GraphAllocator{vk::Device{}, nullptr, make_families()};

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, ValidRegardlessOfFamilyNumbers) {
    auto const first = GraphAllocator{make_device(1), make_allocator(1), FamilyNumbers{0, 0, 0}};
    auto const second = GraphAllocator{make_device(1), make_allocator(1), FamilyNumbers{3, 5, 7}};

    EXPECT_TRUE(first.is_valid());
    EXPECT_TRUE(second.is_valid());
}

TEST(GraphAllocator, ResetMakesAllocatorNotValid) {
    auto allocator = make_valid_allocator();

    allocator.reset();

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, ResetOfNotValidAllocatorIsSafe) {
    auto allocator = GraphAllocator{vk::Device{}, nullptr, make_families()};

    allocator.reset();

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, ResetCanBeCalledTwice) {
    auto allocator = make_valid_allocator();

    allocator.reset();
    allocator.reset();

    EXPECT_FALSE(allocator.is_valid());
}

TEST(GraphAllocator, ResetOfCopyDoesNotAffectOriginal) {
    auto const original = make_valid_allocator();
    auto copy = original;

    copy.reset();

    EXPECT_TRUE(original.is_valid());
    EXPECT_FALSE(copy.is_valid());
}

TEST(GraphAllocator, ValidAgainAfterReassignmentFollowingReset) {
    auto allocator = make_valid_allocator();
    allocator.reset();

    allocator = make_valid_allocator();

    EXPECT_TRUE(allocator.is_valid());
}