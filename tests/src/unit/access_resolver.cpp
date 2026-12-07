#include <cstdint>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/detail/access_resolver.hpp>
#include <caldera/structs.hpp>

namespace {
namespace detail = caldera::detail;

using caldera::BufferID;
using caldera::BufferState;
using caldera::FamilyNumbers;
using caldera::FamilyType;
using caldera::ImageID;
using caldera::ImageState;
using detail::AccessResolver;
using detail::BufferTouch;
using detail::HazardType;
using detail::ImageTouch;

constexpr auto write_access = vk::AccessFlagBits2::eShaderWrite;
constexpr auto read_access = vk::AccessFlagBits2::eShaderRead;
constexpr auto src_stages = vk::PipelineStageFlagBits2::eComputeShader;
constexpr auto dst_stages = vk::PipelineStageFlagBits2::eFragmentShader;
constexpr auto general_layout = vk::ImageLayout::eGeneral;
constexpr auto read_only_layout = vk::ImageLayout::eShaderReadOnlyOptimal;
constexpr auto transfer_src_layout = vk::ImageLayout::eTransferSrcOptimal;

[[nodiscard]] FamilyNumbers make_families() noexcept {
    return FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 2};
}

[[nodiscard]] ImageTouch make_image_touch(vk::AccessFlags2 const access, vk::ImageLayout const layout,
                                          FamilyType const family = FamilyType::graphics,
                                          vk::PipelineStageFlags2 const stages = vk::PipelineStageFlagBits2::eAllCommands) {
    return ImageTouch{.stages = stages, .access = access, .layout = layout, .family = family, .passIdx = 0};
}

[[nodiscard]] BufferTouch make_buffer_touch(vk::AccessFlags2 const access,
                                            FamilyType const family = FamilyType::graphics,
                                            vk::PipelineStageFlags2 const stages = vk::PipelineStageFlagBits2::eAllCommands) {
    return BufferTouch{.stages = stages, .access = access, .family = family, .passIdx = 0};
}

[[nodiscard]] ImageState make_image_state(vk::AccessFlags2 const access, vk::ImageLayout const layout,
                                          uint32_t const familyIdx = 0) {
    return ImageState{.stages = vk::PipelineStageFlagBits2::eAllCommands,
                      .access = access,
                      .layout = layout,
                      .familyIdx = familyIdx};
}

[[nodiscard]] BufferState make_buffer_state(vk::AccessFlags2 const access, uint32_t const familyIdx = 0) {
    return BufferState{
        .stages = vk::PipelineStageFlagBits2::eAllCommands, .access = access, .familyIdx = familyIdx};
}

[[nodiscard]] detail::ImageTrackedInfo make_image_tracked_info() {
    return detail::ImageTrackedInfo{.firstTouch = detail::undefined_image_touch,
                                    .lastTouch = detail::undefined_image_touch,
                                    .usages = {},
                                    .aspect = vk::ImageAspectFlagBits::eColor};
}

[[nodiscard]] detail::BufferTrackedInfo make_buffer_tracked_info() {
    return detail::BufferTrackedInfo{.firstTouch = detail::undefined_buffer_touch,
                                     .lastTouch = detail::undefined_buffer_touch,
                                     .usages = {},
                                     .mappedAccessPercentage = 0,
                                     .hasRandomMappedAccess = false,
                                     .hasMappedReading = false};
}
} // namespace

TEST(AccessResolver, WawAccessHazardBetweenImageTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(write_access, general_layout);
    auto const dst = make_image_touch(write_access, general_layout);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, WawAccessHazardBetweenBufferTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_buffer_touch(write_access);
    auto const dst = make_buffer_touch(write_access);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, WawAccessHazardBetweenStates) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(write_access, general_layout),
                                   make_image_state(write_access, general_layout)),
              HazardType::access);
    EXPECT_EQ(resolver.has_hazards(make_buffer_state(write_access), make_buffer_state(write_access)),
              HazardType::access);
}

TEST(AccessResolver, WarAccessHazardBetweenImageTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(read_access, general_layout);
    auto const dst = make_image_touch(write_access, general_layout);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, WarAccessHazardBetweenBufferTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_buffer_touch(read_access);
    auto const dst = make_buffer_touch(write_access);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, WarAccessHazardBetweenStates) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(read_access, general_layout),
                                   make_image_state(write_access, general_layout)),
              HazardType::access);
    EXPECT_EQ(resolver.has_hazards(make_buffer_state(read_access), make_buffer_state(write_access)),
              HazardType::access);
}

TEST(AccessResolver, RawAccessHazardBetweenImageTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(write_access, general_layout);
    auto const dst = make_image_touch(read_access, general_layout);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, RawAccessHazardBetweenBufferTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_buffer_touch(write_access);
    auto const dst = make_buffer_touch(read_access);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, RawAccessHazardBetweenStates) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(write_access, general_layout),
                                   make_image_state(read_access, general_layout)),
              HazardType::access);
    EXPECT_EQ(resolver.has_hazards(make_buffer_state(write_access), make_buffer_state(read_access)),
              HazardType::access);
}

TEST(AccessResolver, RarNoHazardBetweenImageTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(read_access, read_only_layout);
    auto const dst = make_image_touch(read_access, read_only_layout);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::none);
}

TEST(AccessResolver, RarNoHazardBetweenBufferTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_buffer_touch(read_access);
    auto const dst = make_buffer_touch(read_access);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::none);
}

TEST(AccessResolver, RarNoHazardBetweenStates) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(read_access, read_only_layout),
                                   make_image_state(read_access, read_only_layout)),
              HazardType::none);
    EXPECT_EQ(resolver.has_hazards(make_buffer_state(read_access), make_buffer_state(read_access)),
              HazardType::none);
}

TEST(AccessResolver, RarLayoutAccessHazardBetweenImageTouches) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(read_access, read_only_layout);
    auto const dst = make_image_touch(read_access, transfer_src_layout);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::access);
}

TEST(AccessResolver, RarLayoutAccessHazardBetweenImageStates) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(read_access, read_only_layout),
                                   make_image_state(read_access, transfer_src_layout)),
              HazardType::access);
}

TEST(AccessResolver, OwnershipHazardBetweenImageTouchesOfDifferentFamilies) {
    auto const resolver = AccessResolver{};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics);
    auto const dst = make_image_touch(read_access, general_layout, FamilyType::compute);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::ownership);
}

TEST(AccessResolver, OwnershipHazardBetweenBufferTouchesOfDifferentFamilies) {
    auto const resolver = AccessResolver{};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics);
    auto const dst = make_buffer_touch(read_access, FamilyType::transfer);

    EXPECT_EQ(resolver.has_hazards(make_families(), src, dst), HazardType::ownership);
}

TEST(AccessResolver, OwnershipHazardBetweenStatesOfDifferentFamilies) {
    auto const resolver = AccessResolver{};

    EXPECT_EQ(resolver.has_hazards(make_image_state(write_access, general_layout, 0),
                                   make_image_state(read_access, general_layout, 2)),
              HazardType::ownership);
    EXPECT_EQ(resolver.has_hazards(make_buffer_state(write_access, 0), make_buffer_state(read_access, 2)),
              HazardType::ownership);
}

TEST(AccessResolver, OwnershipHazardTakesPriorityOverAccessHazard) {
    auto const resolver = AccessResolver{};
    auto const writeSrc = make_image_touch(write_access, general_layout, FamilyType::graphics);
    auto const writeDst = make_image_touch(write_access, general_layout, FamilyType::compute);
    auto const readSrc = make_buffer_touch(read_access, FamilyType::graphics);
    auto const readDst = make_buffer_touch(read_access, FamilyType::compute);

    EXPECT_EQ(resolver.has_hazards(make_families(), writeSrc, writeDst), HazardType::ownership);
    EXPECT_EQ(resolver.has_hazards(make_families(), readSrc, readDst), HazardType::ownership);
}

TEST(AccessResolver, DifferentFamilyTypesWithSameIndexAreNotOwnershipHazard) {
    auto const resolver = AccessResolver{};
    auto const families = FamilyNumbers{.graphics = 0, .transfer = 1, .compute = 0};
    auto const imageSrc = make_image_touch(write_access, general_layout, FamilyType::graphics);
    auto const imageDst = make_image_touch(read_access, general_layout, FamilyType::compute);
    auto const bufferSrc = make_buffer_touch(write_access, FamilyType::graphics);
    auto const bufferDst = make_buffer_touch(read_access, FamilyType::compute);

    EXPECT_EQ(resolver.has_hazards(families, imageSrc, imageDst), HazardType::access);
    EXPECT_EQ(resolver.has_hazards(families, bufferSrc, bufferDst), HazardType::access);
}

TEST(AccessResolver, AccessBarrierCarriesStagesAccessAndLayoutsOfImageTouches) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(read_access, read_only_layout, FamilyType::graphics, dst_stages);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barrier.srcAccess, vk::AccessFlags2{write_access});
    EXPECT_EQ(barrier.dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barrier.dstAccess, vk::AccessFlags2{read_access});
    EXPECT_EQ(barrier.oldLayout, general_layout);
    EXPECT_EQ(barrier.newLayout, read_only_layout);
}

TEST(AccessResolver, AccessBarrierCarriesStagesAndAccessOfWriteAfterWriteOnImage) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(write_access, general_layout, FamilyType::graphics, dst_stages);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barrier.srcAccess, vk::AccessFlags2{write_access});
    EXPECT_EQ(barrier.dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barrier.dstAccess, vk::AccessFlags2{write_access});
}

TEST(AccessResolver, AccessBarrierRefersToTheImage) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 3};
    auto const src = make_image_touch(write_access, general_layout);
    auto const dst = make_image_touch(read_access, general_layout);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.id, image);
}

TEST(AccessResolver, AccessBarrierDoesNotTransferImageOwnership) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout);
    auto const dst = make_image_touch(read_access, general_layout);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.srcFamilyIdx, barrier.dstFamilyIdx);
}

TEST(AccessResolver, AccessBarrierUsesAspectOfTrackedImage) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout);
    auto const dst = make_image_touch(read_access, general_layout);
    auto trackedInfo = make_image_tracked_info();
    trackedInfo.aspect = vk::ImageAspectFlagBits::eDepth;

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, trackedInfo);

    EXPECT_EQ(barrier.subresourceRange.aspectMask, vk::ImageAspectFlags{vk::ImageAspectFlagBits::eDepth});
}

TEST(AccessResolver, AccessBarrierCarriesStagesAndAccessOfBufferTouches) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics, src_stages);
    auto const dst = make_buffer_touch(read_access, FamilyType::graphics, dst_stages);

    auto const barrier = resolver.resolve_access_hazard(buffer, src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barrier.srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barrier.srcAccess, vk::AccessFlags2{write_access});
    EXPECT_EQ(barrier.dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barrier.dstAccess, vk::AccessFlags2{read_access});
}

TEST(AccessResolver, AccessBarrierRefersToTheBuffer) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 3};
    auto const src = make_buffer_touch(write_access);
    auto const dst = make_buffer_touch(read_access);

    auto const barrier = resolver.resolve_access_hazard(buffer, src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barrier.id, buffer);
}

TEST(AccessResolver, AccessBarrierDoesNotTransferBufferOwnership) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access);
    auto const dst = make_buffer_touch(read_access);

    auto const barrier = resolver.resolve_access_hazard(buffer, src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barrier.srcFamilyIdx, barrier.dstFamilyIdx);
}

TEST(AccessResolver, AccessBarrierCoversWholeBuffer) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access);
    auto const dst = make_buffer_touch(read_access);

    auto const barrier = resolver.resolve_access_hazard(buffer, src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barrier.offset, 0U);
    EXPECT_EQ(barrier.size, VK_WHOLE_SIZE);
}

TEST(AccessResolver, WriteAfterReadingsAccessBarrierIsExecutionOnlyForImage) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(read_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(write_access, general_layout, FamilyType::graphics, dst_stages);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barrier.srcAccess, vk::AccessFlags2{read_access});
    EXPECT_EQ(barrier.dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barrier.dstAccess, vk::AccessFlags2{write_access});
}

TEST(AccessResolver, WriteAfterReadingsAccessBarrierIsExecutionOnlyForBuffer) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(read_access, FamilyType::graphics, src_stages);
    auto const dst = make_buffer_touch(write_access, FamilyType::graphics, dst_stages);

    auto const barrier = resolver.resolve_access_hazard(buffer, src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barrier.srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barrier.srcAccess, vk::AccessFlags2{read_access});
    EXPECT_EQ(barrier.dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barrier.dstAccess, vk::AccessFlags2{write_access});
}

TEST(AccessResolver, WriteAfterReadingsAccessBarrierKeepsImageLayouts) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(read_access, read_only_layout);
    auto const dst = make_image_touch(write_access, general_layout);

    auto const barrier = resolver.resolve_access_hazard(image, src, dst, make_image_tracked_info());

    EXPECT_EQ(barrier.oldLayout, read_only_layout);
    EXPECT_EQ(barrier.newLayout, general_layout);
}

TEST(AccessResolver, OwnershipBarriersOfImageTransferBetweenResolvedFamilies) {
    auto const resolver = AccessResolver{};
    auto const families = make_families();
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(read_access, read_only_layout, FamilyType::compute, dst_stages);

    auto const barriers = resolver.resolve_ownership_hazard(image, families, src, dst, make_image_tracked_info());

    for (auto const& barrier : barriers) {
        EXPECT_EQ(barrier.srcFamilyIdx, families.get(FamilyType::graphics));
        EXPECT_EQ(barrier.dstFamilyIdx, families.get(FamilyType::compute));
    }
}

TEST(AccessResolver, OwnershipReleaseBarrierOfImageCarriesSourceScope) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(read_access, read_only_layout, FamilyType::compute, dst_stages);

    auto const barriers = resolver.resolve_ownership_hazard(image, make_families(), src, dst, make_image_tracked_info());

    EXPECT_EQ(barriers[0].srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barriers[0].srcAccess, vk::AccessFlags2{write_access});
}

TEST(AccessResolver, OwnershipAcquireBarrierOfImageCarriesDestinationScope) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics, src_stages);
    auto const dst = make_image_touch(read_access, read_only_layout, FamilyType::compute, dst_stages);

    auto const barriers = resolver.resolve_ownership_hazard(image, make_families(), src, dst, make_image_tracked_info());

    EXPECT_EQ(barriers[1].dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barriers[1].dstAccess, vk::AccessFlags2{read_access});
}

TEST(AccessResolver, OwnershipBarriersOfImageCarryTheSameLayoutTransition) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics);
    auto const dst = make_image_touch(read_access, read_only_layout, FamilyType::compute);

    auto const barriers = resolver.resolve_ownership_hazard(image, make_families(), src, dst, make_image_tracked_info());

    for (auto const &barrier : barriers) {
        EXPECT_EQ(barrier.oldLayout, general_layout);
        EXPECT_EQ(barrier.newLayout, read_only_layout);
    }
}

TEST(AccessResolver, OwnershipBarriersOfImageReferToTheImageAndItsAspect) {
    auto const resolver = AccessResolver{};
    auto const image = ImageID{.isTransient = 1, .index = 2};
    auto const src = make_image_touch(write_access, general_layout, FamilyType::graphics);
    auto const dst = make_image_touch(read_access, general_layout, FamilyType::compute);
    auto trackedInfo = make_image_tracked_info();
    trackedInfo.aspect = vk::ImageAspectFlagBits::eDepth;

    auto const barriers = resolver.resolve_ownership_hazard(image, make_families(), src, dst, trackedInfo);

    for (auto const &barrier : barriers) {
        EXPECT_EQ(barrier.id, image);
        EXPECT_EQ(barrier.subresourceRange.aspectMask, vk::ImageAspectFlags{vk::ImageAspectFlagBits::eDepth});
    }
}

TEST(AccessResolver, OwnershipBarriersOfBufferTransferBetweenResolvedFamilies) {
    auto const resolver = AccessResolver{};
    auto const families = make_families();
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics, src_stages);
    auto const dst = make_buffer_touch(read_access, FamilyType::transfer, dst_stages);

    ASSERT_EQ(resolver.has_hazards(families, src, dst), HazardType::ownership);
    auto const barriers = resolver.resolve_ownership_hazard(buffer, families, src, dst, make_buffer_tracked_info());

    for (auto const& barrier : barriers) {
        EXPECT_EQ(barrier.srcFamilyIdx, families.get(FamilyType::graphics));
        EXPECT_EQ(barrier.dstFamilyIdx, families.get(FamilyType::transfer));
    }
}

TEST(AccessResolver, OwnershipReleaseBarrierOfBufferCarriesSourceScope) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics, src_stages);
    auto const dst = make_buffer_touch(read_access, FamilyType::transfer, dst_stages);

    auto const barriers = resolver.resolve_ownership_hazard(buffer, make_families(), src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barriers[0].srcStages, vk::PipelineStageFlags2{src_stages});
    EXPECT_EQ(barriers[0].srcAccess, vk::AccessFlags2{write_access});
}

TEST(AccessResolver, OwnershipAcquireBarrierOfBufferCarriesDestinationScope) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics, src_stages);
    auto const dst = make_buffer_touch(read_access, FamilyType::transfer, dst_stages);

    auto const barriers = resolver.resolve_ownership_hazard(buffer, make_families(), src, dst, make_buffer_tracked_info());

    EXPECT_EQ(barriers[1].dstStages, vk::PipelineStageFlags2{dst_stages});
    EXPECT_EQ(barriers[1].dstAccess, vk::AccessFlags2{read_access});
}

TEST(AccessResolver, OwnershipBarriersOfBufferReferToTheBuffer) {
    auto const resolver = AccessResolver{};
    auto const buffer = BufferID{.isTransient = 1, .index = 2};
    auto const src = make_buffer_touch(write_access, FamilyType::graphics);
    auto const dst = make_buffer_touch(read_access, FamilyType::transfer);

    auto const barriers = resolver.resolve_ownership_hazard(buffer, make_families(), src, dst, make_buffer_tracked_info());

    for (auto const &barrier : barriers) {
        EXPECT_EQ(barrier.id, buffer);
    }
}