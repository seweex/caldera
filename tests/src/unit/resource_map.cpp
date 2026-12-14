#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/resource_map.hpp>
#include <caldera/structs.hpp>

template <> class caldera::detail::TestAccess<caldera::ResourceMap> {
  public:
    static void bind_resources(ResourceMap &map, GraphResources const &resources) noexcept {
        map.bind_resources(resources);
    }

    static void bind_resource_filters(ResourceMap &map, std::span<ImageID const> const images,
                                      std::span<BufferID const> const buffers,
                                      std::span<ImageViewID const> const imageViews) noexcept {
        map.bind_resource_filters(images, buffers, imageViews);
    }
};

namespace {
namespace detail = caldera::detail;

using caldera::BufferID;
using caldera::ImageID;
using caldera::ImageViewID;
using caldera::ResourceMap;

using Access = detail::TestAccess<ResourceMap>;

template <class HandleTy> [[nodiscard]] auto make_handle(uint64_t const id) {
    return HandleTy{reinterpret_cast<typename HandleTy::CType>(static_cast<uintptr_t>(id))};
}

void bind_execution(ResourceMap &map, detail::GraphResources const &resources, std::span<ImageID const> const images,
                    std::span<BufferID const> const buffers, std::span<ImageViewID const> const imageViews) {
    Access::bind_resources(map, resources);
    Access::bind_resource_filters(map, images, buffers, imageViews);
}
} // namespace

TEST(ResourceMap, MapNewImageReturnsDistinctIDs) {
    auto map = ResourceMap{};

    auto const first = map.map(make_handle<vk::Image>(1));
    auto const second = map.map(make_handle<vk::Image>(2));

    EXPECT_NE(first, second);
}

TEST(ResourceMap, MapNewBufferReturnsDistinctIDs) {
    auto map = ResourceMap{};

    auto const first = map.map(make_handle<vk::Buffer>(1));
    auto const second = map.map(make_handle<vk::Buffer>(2));

    EXPECT_NE(first, second);
}

TEST(ResourceMap, MapNewImageViewReturnsDistinctIDs) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));

    auto const first = map.map(image, make_handle<vk::ImageView>(1));
    auto const second = map.map(image, make_handle<vk::ImageView>(2));

    EXPECT_NE(first, second);
}

TEST(ResourceMap, MapNewImageViewReferencesGivenImage) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));

    auto const viewId = map.map(image, make_handle<vk::ImageView>(1));

    EXPECT_EQ(viewId.image, image);
}

TEST(ResourceMap, MapNewIndicesFollowMappingOrder) {
    auto map = ResourceMap{};

    auto const firstImage = map.map(make_handle<vk::Image>(1));
    auto const secondImage = map.map(make_handle<vk::Image>(2));
    auto const firstBuffer = map.map(make_handle<vk::Buffer>(1));
    auto const secondBuffer = map.map(make_handle<vk::Buffer>(2));

    EXPECT_EQ(static_cast<uint32_t>(firstImage.index), 0U);
    EXPECT_EQ(static_cast<uint32_t>(secondImage.index), 1U);
    EXPECT_EQ(static_cast<uint32_t>(firstBuffer.index), 0U);
    EXPECT_EQ(static_cast<uint32_t>(secondBuffer.index), 1U);
}

TEST(ResourceMap, NewlyMappedImageHasPersistentFlag) {
    auto map = ResourceMap{};

    auto const id = map.map(make_handle<vk::Image>(1));

    EXPECT_EQ(static_cast<uint32_t>(id.isTransient), 0U);
}

TEST(ResourceMap, NewlyMappedBufferHasPersistentFlag) {
    auto map = ResourceMap{};

    auto const id = map.map(make_handle<vk::Buffer>(1));

    EXPECT_EQ(static_cast<uint32_t>(id.isTransient), 0U);
}

TEST(ResourceMap, NewlyMappedNullHandlesHavePersistentFlag) {
    auto map = ResourceMap{};

    auto const image = map.map(vk::Image{});
    auto const buffer = map.map(vk::Buffer{});

    EXPECT_EQ(static_cast<uint32_t>(image.isTransient), 0U);
    EXPECT_EQ(static_cast<uint32_t>(buffer.isTransient), 0U);
}

TEST(ResourceMap, MapExistingImageReplacesHandle) {
    auto map = ResourceMap{};
    auto const id = map.map(make_handle<vk::Image>(1));
    auto const replacement = make_handle<vk::Image>(2);

    map.map(id, replacement);

    EXPECT_EQ(map.at(id), replacement);
}

TEST(ResourceMap, MapExistingBufferReplacesHandle) {
    auto map = ResourceMap{};
    auto const id = map.map(make_handle<vk::Buffer>(1));
    auto const replacement = make_handle<vk::Buffer>(2);

    map.map(id, replacement);

    EXPECT_EQ(map.at(id), replacement);
}

TEST(ResourceMap, MapExistingImageViewReplacesHandle) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));
    auto const viewId = map.map(image, make_handle<vk::ImageView>(1));
    auto const replacement = make_handle<vk::ImageView>(2);

    map.map(viewId, replacement);

    EXPECT_EQ(map.at(viewId), replacement);
}

TEST(ResourceMap, MapExistingDoesNotCreateNewID) {
    auto map = ResourceMap{};
    auto const first = map.map(make_handle<vk::Image>(1));

    map.map(first, make_handle<vk::Image>(2));
    auto const second = map.map(make_handle<vk::Image>(3));

    EXPECT_EQ(static_cast<uint32_t>(second.index), 1U);
}

TEST(ResourceMap, MapExistingKeepsOtherMappings) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Image>(1);
    auto const secondHandle = make_handle<vk::Image>(2);
    auto const first = map.map(firstHandle);
    auto const second = map.map(secondHandle);

    map.map(first, make_handle<vk::Image>(3));

    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, MapExistingAcceptsNullHandle) {
    auto map = ResourceMap{};
    auto const id = map.map(make_handle<vk::Image>(1));

    map.map(id, vk::Image{});

    EXPECT_EQ(map.at(id), vk::Image{});
}

TEST(ResourceMap, GetReturnsMappedImages) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Image>(1);
    auto const secondHandle = make_handle<vk::Image>(2);

    auto const first = map.map(firstHandle);
    auto const second = map.map(secondHandle);

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, GetReturnsMappedBuffers) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Buffer>(1);
    auto const secondHandle = make_handle<vk::Buffer>(2);

    auto const first = map.map(firstHandle);
    auto const second = map.map(secondHandle);

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, GetReturnsMappedImageViews) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));
    auto const firstHandle = make_handle<vk::ImageView>(1);
    auto const secondHandle = make_handle<vk::ImageView>(2);

    auto const first = map.map(image, firstHandle);
    auto const second = map.map(image, secondHandle);

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, GetReturnsNullHandleForNullMapping) {
    auto map = ResourceMap{};

    auto const image = map.map(vk::Image{});
    auto const buffer = map.map(vk::Buffer{});
    auto const viewId = map.map(image, vk::ImageView{});

    EXPECT_EQ(map.at(image), vk::Image{});
    EXPECT_EQ(map.at(buffer), vk::Buffer{});
    EXPECT_EQ(map.at(viewId), vk::ImageView{});
}

TEST(ResourceMap, ImagesAndBuffersWithSameIndexAreIndependent) {
    auto map = ResourceMap{};
    auto const imageHandle = make_handle<vk::Image>(1);
    auto const bufferHandle = make_handle<vk::Buffer>(2);

    auto const image = map.map(imageHandle);
    auto const buffer = map.map(bufferHandle);

    ASSERT_EQ(static_cast<uint32_t>(image.index), static_cast<uint32_t>(buffer.index));
    EXPECT_EQ(map.at(image), imageHandle);
    EXPECT_EQ(map.at(buffer), bufferHandle);
}

TEST(ResourceMap, FilteredGetReturnsAllowedImage) {
    auto map = ResourceMap{};
    auto const handle = make_handle<vk::Image>(1);
    auto const image = map.map(handle);
    auto const resources = detail::GraphResources{};
    auto const allowedImages = std::vector<ImageID>{image};

    bind_execution(map, resources, allowedImages, {}, {});

    EXPECT_EQ(map.at(image), handle);
}

TEST(ResourceMap, FilteredGetReturnsAllowedBuffer) {
    auto map = ResourceMap{};
    auto const handle = make_handle<vk::Buffer>(1);
    auto const buffer = map.map(handle);
    auto const resources = detail::GraphResources{};
    auto const allowedBuffers = std::vector<BufferID>{buffer};

    bind_execution(map, resources, {}, allowedBuffers, {});

    EXPECT_EQ(map.at(buffer), handle);
}

TEST(ResourceMap, FilteredGetReturnsAllowedImageView) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));
    auto const handle = make_handle<vk::ImageView>(1);
    auto const viewId = map.map(image, handle);
    auto const resources = detail::GraphResources{};
    auto const allowedViews = std::vector<ImageViewID>{viewId};

    bind_execution(map, resources, {}, {}, allowedViews);

    EXPECT_EQ(map.at(viewId), handle);
}

TEST(ResourceMap, FilteredGetReturnsEveryAllowedResource) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Image>(1);
    auto const secondHandle = make_handle<vk::Image>(2);
    auto const first = map.map(firstHandle);
    auto const second = map.map(secondHandle);
    auto const resources = detail::GraphResources{};
    auto const allowedImages = std::vector<ImageID>{first, second};

    bind_execution(map, resources, allowedImages, {}, {});

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

#ifndef NDEBUG
TEST(ResourceMap, FilteredGetOfNotAllowedImageTerminates) {
    auto map = ResourceMap{};
    auto const allowed = map.map(make_handle<vk::Image>(1));
    auto const forbidden = map.map(make_handle<vk::Image>(2));
    auto const resources = detail::GraphResources{};
    auto const allowedImages = std::vector<ImageID>{allowed};
    bind_execution(map, resources, allowedImages, {}, {});

    EXPECT_DEATH(std::ignore = map.at(forbidden), "");
}

TEST(ResourceMap, FilteredGetOfNotAllowedBufferTerminates) {
    auto map = ResourceMap{};
    auto const allowed = map.map(make_handle<vk::Buffer>(1));
    auto const forbidden = map.map(make_handle<vk::Buffer>(2));
    auto const resources = detail::GraphResources{};
    auto const allowedBuffers = std::vector<BufferID>{allowed};
    bind_execution(map, resources, {}, allowedBuffers, {});

    EXPECT_DEATH(std::ignore = map.at(forbidden), "");
}

TEST(ResourceMap, FilteredGetOfNotAllowedImageViewTerminates) {
    auto map = ResourceMap{};
    auto const image = map.map(make_handle<vk::Image>(1));
    auto const allowed = map.map(image, make_handle<vk::ImageView>(1));
    auto const forbidden = map.map(image, make_handle<vk::ImageView>(2));
    auto const resources = detail::GraphResources{};
    auto const allowedViews = std::vector<ImageViewID>{allowed};
    bind_execution(map, resources, {}, {}, allowedViews);

    EXPECT_DEATH(std::ignore = map.at(forbidden), "");
}
#endif

TEST(ResourceMap, TransientGetReturnsImageOfBoundResources) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Image>(1);
    auto const secondHandle = make_handle<vk::Image>(2);
    auto resources = detail::GraphResources{};
    resources.transientImages.push_back({.handle = firstHandle, .heapIdx = 0});
    resources.transientImages.push_back({.handle = secondHandle, .heapIdx = 0});
    auto const first = ImageID{.isTransient = 1, .index = 0};
    auto const second = ImageID{.isTransient = 1, .index = 1};
    auto const allowedImages = std::vector<ImageID>{first, second};

    bind_execution(map, resources, allowedImages, {}, {});

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, TransientGetReturnsBufferOfBoundResources) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::Buffer>(1);
    auto const secondHandle = make_handle<vk::Buffer>(2);
    auto resources = detail::GraphResources{};
    resources.transientBuffers.push_back({.handle = firstHandle, .heapIdx = 0});
    resources.transientBuffers.push_back({.handle = secondHandle, .heapIdx = 0});
    auto const first = BufferID{.isTransient = 1, .index = 0};
    auto const second = BufferID{.isTransient = 1, .index = 1};
    auto const allowedBuffers = std::vector<BufferID>{first, second};

    bind_execution(map, resources, {}, allowedBuffers, {});

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, TransientGetReturnsImageViewOfBoundResources) {
    auto map = ResourceMap{};
    auto const firstHandle = make_handle<vk::ImageView>(1);
    auto const secondHandle = make_handle<vk::ImageView>(2);
    auto resources = detail::GraphResources{};
    resources.transientImageViews.push_back({.handle = firstHandle});
    resources.transientImageViews.push_back({.handle = secondHandle});
    auto const image = ImageID{.isTransient = 1, .index = 0};
    auto const first = ImageViewID{.image = image, .index = 0};
    auto const second = ImageViewID{.image = image, .index = 1};
    auto const allowedImages = std::vector<ImageID>{image};
    auto const allowedViews = std::vector<ImageViewID>{first, second};

    bind_execution(map, resources, allowedImages, {}, allowedViews);

    EXPECT_EQ(map.at(first), firstHandle);
    EXPECT_EQ(map.at(second), secondHandle);
}

TEST(ResourceMap, TransientAndPersistentResourcesWithSameIndexAreIndependent) {
    auto map = ResourceMap{};
    auto const persistentHandle = make_handle<vk::Image>(1);
    auto const transientHandle = make_handle<vk::Image>(2);
    auto const persistent = map.map(persistentHandle);
    auto resources = detail::GraphResources{};
    resources.transientImages.push_back({.handle = transientHandle, .heapIdx = 0});
    auto const transient = ImageID{.isTransient = 1, .index = 0};
    auto const allowedImages = std::vector<ImageID>{persistent, transient};

    bind_execution(map, resources, allowedImages, {}, {});

    ASSERT_EQ(static_cast<uint32_t>(persistent.index), static_cast<uint32_t>(transient.index));
    EXPECT_EQ(map.at(persistent), persistentHandle);
    EXPECT_EQ(map.at(transient), transientHandle);
}