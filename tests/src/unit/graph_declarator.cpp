#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/graph_declarator.hpp>

#include "caldera/resource_map.hpp"

#include <caldera/pass_declarator.hpp>
#include <caldera/structs.hpp>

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
using caldera::ResourceMap;

struct TestUserData {
    int value = 7;
};

void add_empty_pass(GraphDeclarator &declarator) {
    declarator.add_pass(
        "pass", FamilyType::graphics, [](PassDeclarator &) {}, [](vk::CommandBuffer, ResourceMap const &) {});
}

void add_empty_user_data_pass(GraphDeclarator &declarator) {
    declarator.add_pass<TestUserData>(
        "pass", FamilyType::graphics, [](PassDeclarator &, TestUserData &) {},
        [](vk::CommandBuffer, ResourceMap const &, TestUserData &) {});
}
} // namespace

TEST(GraphDeclarator, TransientImagesGetDistinctIDs) {
    auto declarator = GraphDeclarator{};

    auto const first = declarator.transient_image(ImageDescription{});
    auto const second = declarator.transient_image(ImageDescription{});

    EXPECT_NE(first, second);
}

TEST(GraphDeclarator, TransientBuffersGetDistinctIDs) {
    auto declarator = GraphDeclarator{};

    auto const first = declarator.transient_buffer(BufferDescription{});
    auto const second = declarator.transient_buffer(BufferDescription{});

    EXPECT_NE(first, second);
}

TEST(GraphDeclarator, TransientResourcesAppearInExtractedGraph) {
    auto declarator = GraphDeclarator{};
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = declarator.transient_buffer(BufferDescription{});

    auto const ir = std::as_const(declarator).extract();

    EXPECT_EQ(ir.transientImages.size(), 2U);
    EXPECT_EQ(ir.transientBuffers.size(), 1U);
}

TEST(GraphDeclarator, ImageDescriptionIsStored) {
    auto declarator = GraphDeclarator{};
    auto const description = ImageDescription{.format = vk::Format::eR8G8B8A8Unorm, .mipLevels = 3};

    auto const id = declarator.transient_image(description);

    auto const ir = std::as_const(declarator).extract();
    EXPECT_EQ(ir.transientImages[id.index].format, vk::Format::eR8G8B8A8Unorm);
    EXPECT_EQ(ir.transientImages[id.index].mipLevels, 3U);
}

TEST(GraphDeclarator, BufferDescriptionIsStored) {
    auto declarator = GraphDeclarator{};
    auto const description = BufferDescription{.size = 256};

    auto const id = declarator.transient_buffer(description);

    auto const ir = std::as_const(declarator).extract();
    EXPECT_EQ(ir.transientBuffers[id.index].size, 256U);
}

TEST(GraphDeclarator, ImageIDHasTransientFlag) {
    auto declarator = GraphDeclarator{};
    auto const id = declarator.transient_image(ImageDescription{});

    EXPECT_EQ(static_cast<uint32_t>(id.isTransient), 1U);
}

TEST(GraphDeclarator, BufferIDHasTransientFlag) {
    auto declarator = GraphDeclarator{};
    auto const id = declarator.transient_buffer(BufferDescription{});

    EXPECT_EQ(static_cast<uint32_t>(id.isTransient), 1U);
}

TEST(GraphDeclarator, EveryDeclaredResourceHasTransientFlag) {
    auto declarator = GraphDeclarator{};

    for (auto i = 0; i < 4; ++i) {
        auto const image = declarator.transient_image(ImageDescription{});
        auto const buffer = declarator.transient_buffer(BufferDescription{});

        EXPECT_EQ(static_cast<uint32_t>(image.isTransient), 1U);
        EXPECT_EQ(static_cast<uint32_t>(buffer.isTransient), 1U);
    }
}

TEST(GraphDeclarator, StoresPass) {
    auto declarator = GraphDeclarator{};
    declarator.add_pass(
        "render", FamilyType::compute, [](PassDeclarator &) {}, [](vk::CommandBuffer, ResourceMap const &) {});

    EXPECT_EQ(std::as_const(declarator).extract().passes.size(), 1U);
    auto const ir = std::as_const(declarator).extract();

    EXPECT_EQ(ir.passes[0].name, "render");
    EXPECT_EQ(ir.passes[0].family, FamilyType::compute);
    EXPECT_TRUE(static_cast<bool>(ir.passes[0].callback));
}

TEST(GraphDeclarator, SetupRunsImmediately) {
    auto declarator = GraphDeclarator{};
    auto setupCalls = 0;

    declarator.add_pass(
        "pass", FamilyType::graphics, [&setupCalls](PassDeclarator &) { ++setupCalls; },
        [](vk::CommandBuffer, ResourceMap const &) {});

    EXPECT_EQ(setupCalls, 1);
}

TEST(GraphDeclarator, CallbackDoesNotRunImmediately) {
    auto declarator = GraphDeclarator{};
    auto callbackCalls = 0;

    declarator.add_pass(
        "pass", FamilyType::graphics, [](PassDeclarator &) {},
        [&callbackCalls](vk::CommandBuffer, ResourceMap const &) { ++callbackCalls; });

    EXPECT_EQ(callbackCalls, 0);
}

TEST(GraphDeclarator, SetupDeclaresResourceUsage) {
    auto declarator = GraphDeclarator{};
    auto const image = declarator.transient_image(ImageDescription{});
    auto const buffer = declarator.transient_buffer(BufferDescription{});

    declarator.add_pass(
        "pass", FamilyType::graphics,
        [&](PassDeclarator &pass) {
            std::ignore = pass.write(ImageVersion{image}, ImageUsage::color_attachment);
            std::ignore = pass.write(BufferVersion{buffer}, BufferUsage::storage);
        },
        [](vk::CommandBuffer, ResourceMap const &) {});

    auto const ir = std::as_const(declarator).extract();
    EXPECT_TRUE(ir.imageVersions.contains(image));
    EXPECT_TRUE(ir.bufferVersions.contains(buffer));
}

TEST(GraphDeclarator, UserDataPassStored) {
    auto declarator = GraphDeclarator{};
    auto receivedValue = 0;

    declarator.add_pass<TestUserData>(
        "pass", FamilyType::transfer, [&](PassDeclarator &, TestUserData const& data) { receivedValue = data.value; },
        [](vk::CommandBuffer, ResourceMap const &, TestUserData &) {});

    auto const ir = std::as_const(declarator).extract();
    EXPECT_EQ(receivedValue, 7);
    EXPECT_EQ(ir.passes[0].name, "pass");
    EXPECT_EQ(ir.passes[0].family, FamilyType::transfer);
    EXPECT_TRUE(static_cast<bool>(ir.passes[0].callback));
}

TEST(GraphDeclarator, UserDataStateIsKeptBetweenCallbackCalls) {
    auto declarator = GraphDeclarator{};
    auto observed = std::vector<int>{};

    declarator.add_pass<TestUserData>(
        "pass", FamilyType::graphics, [](PassDeclarator &, TestUserData &data) { data.value = 10; },
        [&observed](vk::CommandBuffer, ResourceMap const &, TestUserData &data) { observed.push_back(++data.value); });

    auto const ir = std::as_const(declarator).extract();
    auto const resourceMap = ResourceMap{};

    ir.passes[0].callback(vk::CommandBuffer{}, resourceMap);
    ir.passes[0].callback(vk::CommandBuffer{}, resourceMap);
    ir.passes[0].callback(vk::CommandBuffer{}, resourceMap);

    EXPECT_EQ(observed, (std::vector<int>{11, 12, 13}));
}

TEST(GraphDeclarator, UserDataSetupRunsImmediately) {
    auto declarator = GraphDeclarator{};
    auto setupCalls = 0;

    declarator.add_pass<TestUserData>(
        "pass", FamilyType::graphics, [&setupCalls](PassDeclarator &, TestUserData &) { ++setupCalls; },
        [](vk::CommandBuffer, ResourceMap const &, TestUserData &) {});

    EXPECT_EQ(setupCalls, 1);
}

TEST(GraphDeclarator, UserDataCallbackDoesNotRunImmediately) {
    auto declarator = GraphDeclarator{};
    auto callbackCalls = 0;

    declarator.add_pass<TestUserData>(
        "pass", FamilyType::graphics, [](PassDeclarator &, TestUserData &) {},
        [&callbackCalls](vk::CommandBuffer, ResourceMap const &, TestUserData &) { ++callbackCalls; });

    EXPECT_EQ(callbackCalls, 0);
}

TEST(GraphDeclarator, MixedPassAdding) {
    auto declarator = GraphDeclarator{};

    add_empty_pass(declarator);
    add_empty_user_data_pass(declarator);
    add_empty_pass(declarator);

    EXPECT_EQ(std::as_const(declarator).extract().passes.size(), 3U);
}

TEST(GraphDeclarator, EmptyDeclaratorGivesEmptyGraph) {
    auto const declarator = GraphDeclarator{};

    auto const ir = declarator.extract();

    EXPECT_TRUE(ir.passes.empty());
    EXPECT_TRUE(ir.transientImages.empty());
    EXPECT_TRUE(ir.transientBuffers.empty());
}

TEST(GraphDeclarator, ReturnsDescribedGraph) {
    auto declarator = GraphDeclarator{};
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = declarator.transient_buffer(BufferDescription{});
    add_empty_pass(declarator);
    add_empty_pass(declarator);

    auto const ir = std::as_const(declarator).extract();

    EXPECT_EQ(ir.passes.size(), 2U);
    EXPECT_EQ(ir.transientImages.size(), 1U);
    EXPECT_EQ(ir.transientBuffers.size(), 1U);
}

TEST(GraphDeclarator, ConstExtractionDoesNotChangeDeclarator) {
    auto declarator = GraphDeclarator{};
    std::ignore = declarator.transient_image(ImageDescription{});
    add_empty_pass(declarator);

    auto const first = std::as_const(declarator).extract();
    auto const second = std::as_const(declarator).extract();

    EXPECT_EQ(first.passes.size(), 1U);
    EXPECT_EQ(second.passes.size(), 1U);
    EXPECT_EQ(first.transientImages.size(), 1U);
    EXPECT_EQ(second.transientImages.size(), 1U);
}

TEST(GraphDeclarator, ExtractedGraphIsIndependentOfLaterChanges) {
    auto declarator = GraphDeclarator{};
    add_empty_pass(declarator);
    auto const ir = std::as_const(declarator).extract();

    add_empty_pass(declarator);
    std::ignore = declarator.transient_buffer(BufferDescription{});

    EXPECT_EQ(ir.passes.size(), 1U);
    EXPECT_EQ(ir.transientBuffers.size(), 0U);
    EXPECT_EQ(std::as_const(declarator).extract().passes.size(), 2U);
}

TEST(GraphDeclarator, MoveExtractionClearsDeclarator) {
    auto declarator = GraphDeclarator{};
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = declarator.transient_buffer(BufferDescription{});
    add_empty_pass(declarator);
    std::ignore = std::move(declarator).extract();

    auto const ir = std::as_const(declarator).extract();

    EXPECT_TRUE(ir.passes.empty());
    EXPECT_TRUE(ir.transientImages.empty());
    EXPECT_TRUE(ir.transientBuffers.empty());
}

TEST(GraphDeclarator, DeclaratorIsReusableAfterExtraction) {
    auto declarator = GraphDeclarator{};
    add_empty_pass(declarator);
    std::ignore = declarator.transient_image(ImageDescription{});
    std::ignore = std::move(declarator).extract();

    add_empty_pass(declarator);
    auto const id = declarator.transient_image(ImageDescription{});

    auto const ir = std::as_const(declarator).extract();
    EXPECT_EQ(ir.passes.size(), 1U);
    EXPECT_EQ(ir.transientImages.size(), 1U);
    EXPECT_EQ(static_cast<uint32_t>(id.index), 0U);
}