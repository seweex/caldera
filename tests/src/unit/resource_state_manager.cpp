#include <cstdint>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/resource_state_manager.hpp>
#include <caldera/structs.hpp>

namespace {
using caldera::BufferState;
using caldera::ImageState;
using caldera::ResourceStateManager;

constexpr uint32_t handle_count = 512;

template <class HandleTy>
[[nodiscard]] auto make_handle(uint64_t const id) {
    return HandleTy{reinterpret_cast<typename HandleTy::CType>(static_cast<uintptr_t>(id))};
}

[[nodiscard]] ImageState make_image_state(uint32_t const familyIdx,
                                          vk::ImageLayout const layout = vk::ImageLayout::eGeneral) {
    return ImageState{.stages = vk::PipelineStageFlagBits2::eFragmentShader,
                      .access = vk::AccessFlagBits2::eShaderRead,
                      .layout = layout,
                      .familyIdx = familyIdx};
}

[[nodiscard]] BufferState make_buffer_state(uint32_t const familyIdx) {
    return BufferState{.stages = vk::PipelineStageFlagBits2::eComputeShader,
                       .access = vk::AccessFlagBits2::eShaderWrite,
                       .familyIdx = familyIdx};
}

void expect_equal(ImageState const &actual, ImageState const &expected) {
    EXPECT_EQ(actual.stages, expected.stages);
    EXPECT_EQ(actual.access, expected.access);
    EXPECT_EQ(actual.layout, expected.layout);
    EXPECT_EQ(actual.familyIdx, expected.familyIdx);
}

void expect_equal(BufferState const &actual, BufferState const &expected) {
    EXPECT_EQ(actual.stages, expected.stages);
    EXPECT_EQ(actual.access, expected.access);
    EXPECT_EQ(actual.familyIdx, expected.familyIdx);
}

[[nodiscard]] uint64_t scattered_handle(uint32_t const i) noexcept {
    return (static_cast<uint64_t>(i) * 7919U) % 1024U + 1U;
}
} // namespace

TEST(ResourceStateManager, StoresImageState) {
    auto manager = ResourceStateManager{};
    auto const image = make_handle<vk::Image>(1);
    auto const state = make_image_state(3, vk::ImageLayout::eShaderReadOnlyOptimal);

    manager.dump(image, state);

    expect_equal(manager.get_last_state(image), state);
}

TEST(ResourceStateManager, StoresBufferState) {
    auto manager = ResourceStateManager{};
    auto const buffer = make_handle<vk::Buffer>(1);
    auto const state = make_buffer_state(3);

    manager.dump(buffer, state);

    expect_equal(manager.get_last_state(buffer), state);
}

TEST(ResourceStateManager, StoresStatesOfDifferentImagesIndependently) {
    auto manager = ResourceStateManager{};
    auto const firstImage = make_handle<vk::Image>(1);
    auto const secondImage = make_handle<vk::Image>(2);
    auto const firstState = make_image_state(1, vk::ImageLayout::eTransferDstOptimal);
    auto const secondState = make_image_state(2, vk::ImageLayout::eColorAttachmentOptimal);

    manager.dump(firstImage, firstState);
    manager.dump(secondImage, secondState);

    expect_equal(manager.get_last_state(firstImage), firstState);
    expect_equal(manager.get_last_state(secondImage), secondState);
}

TEST(ResourceStateManager, StoresStatesOfDifferentBuffersIndependently) {
    auto manager = ResourceStateManager{};
    auto const firstBuffer = make_handle<vk::Buffer>(1);
    auto const secondBuffer = make_handle<vk::Buffer>(2);
    auto const firstState = make_buffer_state(1);
    auto const secondState = make_buffer_state(2);

    manager.dump(firstBuffer, firstState);
    manager.dump(secondBuffer, secondState);

    expect_equal(manager.get_last_state(firstBuffer), firstState);
    expect_equal(manager.get_last_state(secondBuffer), secondState);
}

TEST(ResourceStateManager, ImageAndBufferWithSameHandleValueAreIndependent) {
    auto manager = ResourceStateManager{};
    auto const image = make_handle<vk::Image>(1);
    auto const buffer = make_handle<vk::Buffer>(1);
    auto const imageState = make_image_state(1);
    auto const bufferState = make_buffer_state(2);

    manager.dump(image, imageState);
    manager.dump(buffer, bufferState);

    expect_equal(manager.get_last_state(image), imageState);
    expect_equal(manager.get_last_state(buffer), bufferState);
}

TEST(ResourceStateManager, DumpOverwritesImageState) {
    auto manager = ResourceStateManager{};
    auto const image = make_handle<vk::Image>(1);
    auto const updated = make_image_state(2, vk::ImageLayout::eColorAttachmentOptimal);
    manager.dump(image, make_image_state(1, vk::ImageLayout::eTransferDstOptimal));

    manager.dump(image, updated);

    expect_equal(manager.get_last_state(image), updated);
}

TEST(ResourceStateManager, DumpOverwritesBufferState) {
    auto manager = ResourceStateManager{};
    auto const buffer = make_handle<vk::Buffer>(1);
    auto const updated = make_buffer_state(2);
    manager.dump(buffer, make_buffer_state(1));

    manager.dump(buffer, updated);

    expect_equal(manager.get_last_state(buffer), updated);
}

TEST(ResourceStateManager, RepeatedUpdatesKeepTheLastImageState) {
    auto manager = ResourceStateManager{};
    auto const image = make_handle<vk::Image>(1);

    for (uint32_t i = 0; i < 10; ++i) {
        manager.dump(image, make_image_state(i));
    }

    expect_equal(manager.get_last_state(image), make_image_state(9));
}

TEST(ResourceStateManager, RepeatedUpdatesKeepTheLastBufferState) {
    auto manager = ResourceStateManager{};
    auto const buffer = make_handle<vk::Buffer>(1);

    for (uint32_t i = 0; i < 10; ++i) {
        manager.dump(buffer, make_buffer_state(i));
    }

    expect_equal(manager.get_last_state(buffer), make_buffer_state(9));
}

TEST(ResourceStateManager, UpdatingOneImageKeepsOthers) {
    auto manager = ResourceStateManager{};
    auto const firstImage = make_handle<vk::Image>(1);
    auto const secondImage = make_handle<vk::Image>(2);
    auto const secondState = make_image_state(2);
    manager.dump(firstImage, make_image_state(1));
    manager.dump(secondImage, secondState);

    manager.dump(firstImage, make_image_state(3));

    expect_equal(manager.get_last_state(secondImage), secondState);
}

TEST(ResourceStateManager, UpdatingOneBufferKeepsOthers) {
    auto manager = ResourceStateManager{};
    auto const firstBuffer = make_handle<vk::Buffer>(1);
    auto const secondBuffer = make_handle<vk::Buffer>(2);
    auto const secondState = make_buffer_state(2);
    manager.dump(firstBuffer, make_buffer_state(1));
    manager.dump(secondBuffer, secondState);

    manager.dump(firstBuffer, make_buffer_state(3));

    expect_equal(manager.get_last_state(secondBuffer), secondState);
}

TEST(ResourceStateManager, UnknownImageHasUndefinedState) {
    auto const manager = ResourceStateManager{};

    auto const state = manager.get_last_state(make_handle<vk::Image>(1));

    EXPECT_EQ(state.layout, vk::ImageLayout::eUndefined);
    EXPECT_EQ(state.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(state.access, vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite);
}

TEST(ResourceStateManager, UnknownBufferHasUndefinedState) {
    auto const manager = ResourceStateManager{};

    auto const state = manager.get_last_state(make_handle<vk::Buffer>(1));

    EXPECT_EQ(state.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(state.access, vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite);
}

TEST(ResourceStateManager, UnknownImageStaysUndefinedAfterOtherImagesAreDumped) {
    auto manager = ResourceStateManager{};
    manager.dump(make_handle<vk::Image>(1), make_image_state(1, vk::ImageLayout::eGeneral));
    manager.dump(make_handle<vk::Image>(3), make_image_state(3, vk::ImageLayout::eGeneral));

    auto const state = manager.get_last_state(make_handle<vk::Image>(2));

    EXPECT_EQ(state.layout, vk::ImageLayout::eUndefined);
    EXPECT_EQ(state.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(state.access, vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite);
}

TEST(ResourceStateManager, UnknownBufferStaysUndefinedAfterOtherBuffersAreDumped) {
    auto manager = ResourceStateManager{};
    manager.dump(make_handle<vk::Buffer>(1), make_buffer_state(1));
    manager.dump(make_handle<vk::Buffer>(3), make_buffer_state(3));

    auto const state = manager.get_last_state(make_handle<vk::Buffer>(2));

    EXPECT_EQ(state.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(state.access, vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite);
}

TEST(ResourceStateManager, ImageDumpDoesNotAffectBufferWithSameHandleValue) {
    auto manager = ResourceStateManager{};
    manager.dump(make_handle<vk::Image>(1), make_image_state(1));

    auto const state = manager.get_last_state(make_handle<vk::Buffer>(1));

    EXPECT_EQ(state.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(state.access, vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite);
}

TEST(ResourceStateManager, ImagesKeepStatesWhenInsertedInAscendingOrder) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Image>(i)).familyIdx, i);
    }
}

TEST(ResourceStateManager, ImagesKeepStatesWhenInsertedInDescendingOrder) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = handle_count; i >= 1; --i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Image>(i)).familyIdx, i);
    }
}

TEST(ResourceStateManager, ImagesKeepStatesWhenInsertedInScatteredOrder) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = 0; i < handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(scattered_handle(i)), make_image_state(i));
    }

    for (uint32_t i = 0; i < handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Image>(scattered_handle(i))).familyIdx, i);
    }
}

TEST(ResourceStateManager, BuffersKeepStatesWhenInsertedInAscendingOrder) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Buffer>(i), make_buffer_state(i));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Buffer>(i)).familyIdx, i);
    }
}

TEST(ResourceStateManager, BuffersKeepStatesWhenInsertedInScatteredOrder) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = 0; i < handle_count; ++i) {
        manager.dump(make_handle<vk::Buffer>(scattered_handle(i)), make_buffer_state(i));
    }

    for (uint32_t i = 0; i < handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Buffer>(scattered_handle(i))).familyIdx, i);
    }
}

TEST(ResourceStateManager, FirstDumpedImageSurvivesLaterInsertions) {
    auto manager = ResourceStateManager{};
    auto const firstImage = make_handle<vk::Image>(handle_count + 1);
    auto const firstState = make_image_state(1000, vk::ImageLayout::eTransferSrcOptimal);
    manager.dump(firstImage, firstState);

    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
    }

    expect_equal(manager.get_last_state(firstImage), firstState);
}

TEST(ResourceStateManager, UpdatesAfterReallocationHitTheRightImages) {
    auto manager = ResourceStateManager{};
    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
    }

    for (uint32_t i = 2; i <= handle_count; i += 2) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i + 10000));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        auto const expected = i % 2 == 0 ? i + 10000 : i;
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Image>(i)).familyIdx, expected);
    }
}

TEST(ResourceStateManager, UpdatesAfterReallocationHitTheRightBuffers) {
    auto manager = ResourceStateManager{};
    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Buffer>(i), make_buffer_state(i));
    }

    for (uint32_t i = 2; i <= handle_count; i += 2) {
        manager.dump(make_handle<vk::Buffer>(i), make_buffer_state(i + 10000));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        auto const expected = i % 2 == 0 ? i + 10000 : i;
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Buffer>(i)).familyIdx, expected);
    }
}

TEST(ResourceStateManager, ImagesAndBuffersDoNotCorruptEachOtherDuringGrowth) {
    auto manager = ResourceStateManager{};

    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
        manager.dump(make_handle<vk::Buffer>(i), make_buffer_state(i + 20000));
    }

    for (uint32_t i = 1; i <= handle_count; ++i) {
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Image>(i)).familyIdx, i);
        EXPECT_EQ(manager.get_last_state(make_handle<vk::Buffer>(i)).familyIdx, i + 20000);
    }
}

TEST(ResourceStateManager, UnknownHandlesStayUndefinedAfterGrowth) {
    auto manager = ResourceStateManager{};
    for (uint32_t i = 1; i <= handle_count; ++i) {
        manager.dump(make_handle<vk::Image>(i), make_image_state(i));
        manager.dump(make_handle<vk::Buffer>(i), make_buffer_state(i));
    }

    auto const imageState = manager.get_last_state(make_handle<vk::Image>(handle_count + 100));
    auto const bufferState = manager.get_last_state(make_handle<vk::Buffer>(handle_count + 100));

    EXPECT_EQ(imageState.layout, vk::ImageLayout::eUndefined);
    EXPECT_EQ(imageState.stages, vk::PipelineStageFlagBits2::eAllCommands);
    EXPECT_EQ(bufferState.stages, vk::PipelineStageFlagBits2::eAllCommands);
}