#include <cstdint>
#include <string_view>
#include <utility>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/pass_declarator.hpp>

template <> class caldera::detail::TestAccess<caldera::PassDeclarator> {
  public:
    [[nodiscard]] static PassDeclarator make(std::string_view const name, FamilyType const family, uint32_t const index,
                                             ImageVersionTable &imageTable, BufferVersionTable &bufferTable,
                                             ImageViewRequestList &requestList) {
        return PassDeclarator{name, family, index, imageTable, bufferTable, requestList};
    }
};

namespace {
namespace detail = caldera::detail;

using caldera::BufferID;
using caldera::BufferUsage;
using caldera::BufferVersion;
using caldera::FamilyType;
using caldera::ImageID;
using caldera::ImageUsage;
using caldera::ImageVersion;
using caldera::ImageViewDescription;
using caldera::PassDeclarator;

using Access = detail::TestAccess<PassDeclarator>;

struct Tables {
    detail::ImageVersionTable images;
    detail::BufferVersionTable buffers;
    detail::ImageViewRequestList requests;
};

[[nodiscard]] PassDeclarator make_pass(Tables &tables, FamilyType const family, uint32_t const index) {
    return Access::make("pass", family, index, tables.images, tables.buffers, tables.requests);
}

void declare_image(Tables &tables, ImageID const id) {
    tables.images[id].push_back(detail::ImageVersion{.writing = detail::undefined_image_touch, .readingList = {}});
}

void declare_buffer(Tables &tables, BufferID const id) {
    tables.buffers[id].push_back(detail::BufferVersion{.writing = detail::undefined_buffer_touch, .readingList = {}});
}

[[nodiscard]] ImageVersion produce_image(Tables &tables, ImageID const id) {
    declare_image(tables, id);
    auto producer = make_pass(tables, FamilyType::transfer, 0);
    return producer.write(ImageVersion{id}, ImageUsage::transfer);
}

[[nodiscard]] BufferVersion produce_buffer(Tables &tables, BufferID const id) {
    declare_buffer(tables, id);
    auto producer = make_pass(tables, FamilyType::transfer, 0);
    return producer.write(BufferVersion{id}, BufferUsage::transfer);
}
} // namespace

TEST(PassDeclarator, ReadingImageAddsTouchToVersionReadingList) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const version = produce_image(tables, image);
    auto consumer = make_pass(tables, FamilyType::compute, 1);

    consumer.read(version, ImageUsage::sampled);

    auto const &readingList = tables.images.at(image)[version.versionIdx].readingList;
    ASSERT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
    EXPECT_EQ(readingList[0].family, FamilyType::compute);
}

TEST(PassDeclarator, ReadingBufferAddsTouchToVersionReadingList) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const version = produce_buffer(tables, buffer);
    auto consumer = make_pass(tables, FamilyType::compute, 1);

    consumer.read(version, BufferUsage::uniform);

    auto const &readingList = tables.buffers.at(buffer)[version.versionIdx].readingList;
    ASSERT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
    EXPECT_EQ(readingList[0].family, FamilyType::compute);
}

TEST(PassDeclarator, ReadingDoesNotCreateNewImageVersion) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const version = produce_image(tables, image);
    auto const versionCount = tables.images.at(image).size();
    auto consumer = make_pass(tables, FamilyType::graphics, 1);

    consumer.read(version, ImageUsage::sampled);

    EXPECT_EQ(tables.images.at(image).size(), versionCount);
}

TEST(PassDeclarator, ReadingDoesNotCreateNewBufferVersion) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const version = produce_buffer(tables, buffer);
    auto const versionCount = tables.buffers.at(buffer).size();
    auto consumer = make_pass(tables, FamilyType::graphics, 1);

    consumer.read(version, BufferUsage::uniform);

    EXPECT_EQ(tables.buffers.at(buffer).size(), versionCount);
}

TEST(PassDeclarator, ImageReadingAddedToWritingList) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const version = produce_image(tables, image);
    auto consumer = make_pass(tables, FamilyType::graphics, 1);

    consumer.read(version, ImageUsage::sampled);

    auto const &readingList = tables.images.at(image)[version.versionIdx].readingList;
    EXPECT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
}

TEST(PassDeclarator, BufferReadingAddedToWritingList) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const version = produce_buffer(tables, buffer);
    auto consumer = make_pass(tables, FamilyType::graphics, 1);

    consumer.read(version, BufferUsage::storage);

    auto const &readingList = tables.buffers.at(buffer)[version.versionIdx].readingList;
    EXPECT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
}

TEST(PassDeclarator, WritingImageSetsWritingTouchOfNewVersion) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::compute, 2);

    auto const result = declarator.write(ImageVersion{image}, ImageUsage::storage);

    auto const &writing = tables.images.at(image)[result.versionIdx].writing;
    EXPECT_EQ(writing.passIdx, 2U);
    EXPECT_EQ(writing.family, FamilyType::compute);
}

TEST(PassDeclarator, WritingBufferSetsWritingTouchOfNewVersion) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    declare_buffer(tables, buffer);
    auto declarator = make_pass(tables, FamilyType::compute, 2);

    auto const result = declarator.write(BufferVersion{buffer}, BufferUsage::storage);

    auto const &writing = tables.buffers.at(buffer)[result.versionIdx].writing;
    EXPECT_EQ(writing.passIdx, 2U);
    EXPECT_EQ(writing.family, FamilyType::compute);
}

TEST(PassDeclarator, WritingImageIncreasesVersion) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto first = make_pass(tables, FamilyType::graphics, 0);
    auto second = make_pass(tables, FamilyType::graphics, 1);

    auto const firstResult = first.write(ImageVersion{image}, ImageUsage::color_attachment);
    auto const secondResult = second.write(firstResult, ImageUsage::color_attachment);

    EXPECT_EQ(firstResult.id, image);
    EXPECT_EQ(firstResult.versionIdx, 1U);
    EXPECT_EQ(secondResult.id, image);
    EXPECT_EQ(secondResult.versionIdx, 2U);
    EXPECT_EQ(tables.images.at(image).size(), 3U);
}

TEST(PassDeclarator, WritingBufferIncreasesVersion) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    declare_buffer(tables, buffer);
    auto first = make_pass(tables, FamilyType::compute, 0);
    auto second = make_pass(tables, FamilyType::compute, 1);

    auto const firstResult = first.write(BufferVersion{buffer}, BufferUsage::storage);
    auto const secondResult = second.write(firstResult, BufferUsage::storage);

    EXPECT_EQ(firstResult.id, buffer);
    EXPECT_EQ(firstResult.versionIdx, 1U);
    EXPECT_EQ(secondResult.id, buffer);
    EXPECT_EQ(secondResult.versionIdx, 2U);
    EXPECT_EQ(tables.buffers.at(buffer).size(), 3U);
}

TEST(PassDeclarator, ReadWriteImageAddsReadingAndWriting) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const version = produce_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::compute, 1);

    auto const result = declarator.read_write(version, ImageUsage::storage);

    auto const &readingList = tables.images.at(image)[version.versionIdx].readingList;
    ASSERT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
    EXPECT_EQ(readingList[0].family, FamilyType::compute);

    auto const &writing = tables.images.at(image)[result.versionIdx].writing;
    EXPECT_EQ(writing.passIdx, 1U);
    EXPECT_EQ(writing.family, FamilyType::compute);
}

TEST(PassDeclarator, ReadWriteBufferAddsReadingAndWriting) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const version = produce_buffer(tables, buffer);
    auto declarator = make_pass(tables, FamilyType::compute, 1);

    auto const result = declarator.read_write(version, BufferUsage::storage);

    auto const &readingList = tables.buffers.at(buffer)[version.versionIdx].readingList;
    ASSERT_EQ(readingList.size(), 1U);
    EXPECT_EQ(readingList[0].passIdx, 1U);
    EXPECT_EQ(readingList[0].family, FamilyType::compute);

    auto const &writing = tables.buffers.at(buffer)[result.versionIdx].writing;
    EXPECT_EQ(writing.passIdx, 1U);
    EXPECT_EQ(writing.family, FamilyType::compute);
}

TEST(PassDeclarator, ReadWriteImageIncreasesVersion) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const version = produce_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::compute, 1);

    auto const result = declarator.read_write(version, ImageUsage::storage);

    EXPECT_EQ(result.id, image);
    EXPECT_EQ(result.versionIdx, version.versionIdx + 1);
    EXPECT_EQ(tables.images.at(image).size(), 3U);
}

TEST(PassDeclarator, ReadWriteBufferIncreasesVersion) {
    auto tables = Tables{};
    auto const buffer = BufferID{.isTransient = 1, .index = 0};
    auto const version = produce_buffer(tables, buffer);
    auto declarator = make_pass(tables, FamilyType::compute, 1);

    auto const result = declarator.read_write(version, BufferUsage::storage);

    EXPECT_EQ(result.id, buffer);
    EXPECT_EQ(result.versionIdx, version.versionIdx + 1);
    EXPECT_EQ(tables.buffers.at(buffer).size(), 3U);
}

TEST(PassDeclarator, ImageViewRequestIsStoredWithPassIndex) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::graphics, 3);
    auto const description = ImageViewDescription{.type = vk::ImageViewType::e2D, .format = vk::Format::eR8G8B8A8Unorm};

    std::ignore = declarator.request_image_view(image, description);

    ASSERT_EQ(tables.requests.size(), 1U);
    EXPECT_EQ(tables.requests[0].image, image);
    EXPECT_EQ(tables.requests[0].passIdx, 3U);
    EXPECT_EQ(tables.requests[0].description.type, vk::ImageViewType::e2D);
    EXPECT_EQ(tables.requests[0].description.format, vk::Format::eR8G8B8A8Unorm);
}

TEST(PassDeclarator, ImageViewRequestReturnsIDOfRequestedImage) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::graphics, 0);

    auto const viewId = declarator.request_image_view(image, ImageViewDescription{});

    EXPECT_EQ(viewId.image, image);
}

TEST(PassDeclarator, ImageViewRequestsGetDistinctIDs) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto declarator = make_pass(tables, FamilyType::graphics, 0);
    auto const firstDescription = ImageViewDescription{.format = vk::Format::eR8G8B8A8Unorm};
    auto const secondDescription = ImageViewDescription{.format = vk::Format::eB8G8R8A8Unorm};

    auto const firstId = declarator.request_image_view(image, firstDescription);
    auto const secondId = declarator.request_image_view(image, secondDescription);

    EXPECT_NE(firstId, secondId);
    ASSERT_EQ(tables.requests.size(), 2U);
    EXPECT_EQ(tables.requests[0].description.format, vk::Format::eR8G8B8A8Unorm);
    EXPECT_EQ(tables.requests[1].description.format, vk::Format::eB8G8R8A8Unorm);
}

TEST(PassDeclarator, ImageViewRequestsOfDifferentPassesKeepTheirPassIndices) {
    auto tables = Tables{};
    auto const image = ImageID{.isTransient = 1, .index = 0};
    declare_image(tables, image);
    auto firstPass = make_pass(tables, FamilyType::graphics, 0);
    auto secondPass = make_pass(tables, FamilyType::graphics, 1);

    std::ignore = firstPass.request_image_view(image, ImageViewDescription{});
    std::ignore = secondPass.request_image_view(image, ImageViewDescription{});

    ASSERT_EQ(tables.requests.size(), 2U);
    EXPECT_EQ(tables.requests[0].passIdx, 0U);
    EXPECT_EQ(tables.requests[1].passIdx, 1U);
}