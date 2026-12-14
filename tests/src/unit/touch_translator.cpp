#include <array>
#include <cstdint>

#include <gtest/gtest.h>
#include <vulkan/vulkan.hpp>

#include <caldera/detail/touch_translator.hpp>
#include <caldera/structs.hpp>

namespace {
namespace detail = caldera::detail;

using caldera::BufferUsage;
using caldera::FamilyType;
using caldera::ImageUsage;
using detail::AccessKind;
using detail::BufferTouch;
using detail::ImageTouch;
using detail::TouchTranslator;

constexpr auto graphics_family = FamilyType::graphics;
constexpr auto transfer_family = FamilyType::transfer;
constexpr auto compute_family = FamilyType::compute;

constexpr auto write_bits =
    vk::AccessFlagBits2::eTransferWrite | vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eShaderStorageWrite |
    vk::AccessFlagBits2::eColorAttachmentWrite | vk::AccessFlagBits2::eDepthStencilAttachmentWrite |
    vk::AccessFlagBits2::eHostWrite | vk::AccessFlagBits2::eMemoryWrite;

constexpr auto shader_read_bits = vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderSampledRead |
                                  vk::AccessFlagBits2::eShaderStorageRead | vk::AccessFlagBits2::eUniformRead;

constexpr auto shader_write_bits = vk::AccessFlagBits2::eShaderWrite | vk::AccessFlagBits2::eShaderStorageWrite;

constexpr auto transfer_stage_bits = vk::PipelineStageFlagBits2::eAllTransfer | vk::PipelineStageFlagBits2::eCopy |
                                     vk::PipelineStageFlagBits2::eBlit | vk::PipelineStageFlagBits2::eClear |
                                     vk::PipelineStageFlagBits2::eResolve;

template <class FlagsTy, class MaskTy>
[[nodiscard]] bool has_all(FlagsTy const flags, MaskTy const mask) noexcept {
    return (flags & FlagsTy{mask}) == FlagsTy{mask};
}

template <class FlagsTy, class MaskTy>
[[nodiscard]] bool has_any(FlagsTy const flags, MaskTy const mask) noexcept {
    return static_cast<bool>(flags & FlagsTy{mask});
}

[[nodiscard]] ImageTouch translate_image(ImageUsage const usage, AccessKind const access,
                                         FamilyType const family = graphics_family, uint32_t const passIdx = 0) {
    return TouchTranslator{}.translate_touch(family, usage, access, passIdx);
}

[[nodiscard]] BufferTouch translate_buffer(BufferUsage const usage, AccessKind const access,
                                           FamilyType const family = graphics_family, uint32_t const passIdx = 0) {
    return TouchTranslator{}.translate_touch(family, usage, access, passIdx);
}

[[nodiscard]] vk::ImageUsageFlags image_usage_of(ImageUsage const usage, AccessKind const access) {
    auto const translator = TouchTranslator{};
    return translator.translate_to_usage_flags(translator.translate_touch(graphics_family, usage, access, 0));
}

[[nodiscard]] vk::BufferUsageFlags buffer_usage_of(BufferUsage const usage, AccessKind const access) {
    auto const translator = TouchTranslator{};
    return translator.translate_to_usage_flags(translator.translate_touch(graphics_family, usage, access, 0));
}

[[nodiscard]] vk::ImageAspectFlags aspect_of(ImageUsage const usage, AccessKind const access) {
    auto const translator = TouchTranslator{};
    return translator.translate_to_aspect_mask(translator.translate_touch(graphics_family, usage, access, 0));
}

[[nodiscard]] vk::ImageAspectFlags aspect_of(vk::Format const format) {
    return TouchTranslator{}.translate_to_aspect_mask(format);
}
} // namespace

TEST(TouchTranslator, TouchTranslationKeepsFamilyTypeOfImageTouch) {
    for (auto const family : {graphics_family, transfer_family, compute_family}) {
        EXPECT_EQ(translate_image(ImageUsage::transfer, AccessKind::read, family).family, family);
    }
}

TEST(TouchTranslator, TouchTranslationKeepsFamilyTypeOfBufferTouch) {
    for (auto const family : {graphics_family, transfer_family, compute_family}) {
        EXPECT_EQ(translate_buffer(BufferUsage::transfer, AccessKind::read, family).family, family);
    }
}

TEST(TouchTranslator, TouchTranslationKeepsPassIndex) {
    EXPECT_EQ(translate_image(ImageUsage::sampled, AccessKind::read, graphics_family, 0).passIdx, 0U);
    EXPECT_EQ(translate_image(ImageUsage::sampled, AccessKind::read, graphics_family, 7).passIdx, 7U);
    EXPECT_EQ(translate_buffer(BufferUsage::uniform, AccessKind::read, graphics_family, 0).passIdx, 0U);
    EXPECT_EQ(translate_buffer(BufferUsage::uniform, AccessKind::read, graphics_family, 7).passIdx, 7U);
}

TEST(TouchTranslator, TouchTranslationOfTransferImageRead) {
    auto const touch = translate_image(ImageUsage::transfer, AccessKind::read, transfer_family);

    EXPECT_TRUE(has_all(touch.access, vk::AccessFlagBits2::eTransferRead));
    EXPECT_FALSE(has_any(touch.access, write_bits));
    EXPECT_TRUE(has_any(touch.stages, transfer_stage_bits));
    EXPECT_EQ(touch.layout, vk::ImageLayout::eTransferSrcOptimal);
}

TEST(TouchTranslator, TouchTranslationOfTransferImageWrite) {
    auto const touch = translate_image(ImageUsage::transfer, AccessKind::write, transfer_family);

    EXPECT_TRUE(has_all(touch.access, vk::AccessFlagBits2::eTransferWrite));
    EXPECT_TRUE(has_any(touch.stages, transfer_stage_bits));
    EXPECT_EQ(touch.layout, vk::ImageLayout::eTransferDstOptimal);
}

TEST(TouchTranslator, TouchTranslationOfSampledImage) {
    auto const graphicsTouch = translate_image(ImageUsage::sampled, AccessKind::read, graphics_family);
    auto const computeTouch = translate_image(ImageUsage::sampled, AccessKind::read, compute_family);

    EXPECT_TRUE(has_any(graphicsTouch.access, shader_read_bits));
    EXPECT_FALSE(has_any(graphicsTouch.access, write_bits));
    EXPECT_EQ(graphicsTouch.layout, vk::ImageLayout::eShaderReadOnlyOptimal);
    EXPECT_TRUE(graphicsTouch.stages != vk::PipelineStageFlags2{});
    EXPECT_FALSE(has_any(graphicsTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
    EXPECT_TRUE(has_all(computeTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
}

TEST(TouchTranslator, TouchTranslationOfStorageImage) {
    auto const readTouch = translate_image(ImageUsage::storage, AccessKind::read, compute_family);
    auto const writeTouch = translate_image(ImageUsage::storage, AccessKind::write, compute_family);
    auto const readWriteTouch = translate_image(ImageUsage::storage, AccessKind::read_write, compute_family);

    EXPECT_TRUE(has_any(readTouch.access, shader_read_bits));
    EXPECT_FALSE(has_any(readTouch.access, write_bits));
    EXPECT_TRUE(has_any(writeTouch.access, shader_write_bits));
    EXPECT_TRUE(has_any(readWriteTouch.access, shader_read_bits));
    EXPECT_TRUE(has_any(readWriteTouch.access, shader_write_bits));
    EXPECT_TRUE(has_all(readTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
    EXPECT_EQ(readTouch.layout, vk::ImageLayout::eGeneral);
    EXPECT_EQ(writeTouch.layout, vk::ImageLayout::eGeneral);
    EXPECT_EQ(readWriteTouch.layout, vk::ImageLayout::eGeneral);
}

TEST(TouchTranslator, TouchTranslationOfColorAttachment) {
    auto const readTouch = translate_image(ImageUsage::color_attachment, AccessKind::read);
    auto const writeTouch = translate_image(ImageUsage::color_attachment, AccessKind::write);
    auto const readWriteTouch = translate_image(ImageUsage::color_attachment, AccessKind::read_write);

    EXPECT_TRUE(has_all(readTouch.access, vk::AccessFlagBits2::eColorAttachmentRead));
    EXPECT_FALSE(has_any(readTouch.access, write_bits));
    EXPECT_TRUE(has_all(writeTouch.access, vk::AccessFlagBits2::eColorAttachmentWrite));
    EXPECT_TRUE(has_all(readWriteTouch.access,
                        vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite));
    EXPECT_TRUE(has_all(readTouch.stages, vk::PipelineStageFlagBits2::eColorAttachmentOutput));
    EXPECT_TRUE(has_all(writeTouch.stages, vk::PipelineStageFlagBits2::eColorAttachmentOutput));
    EXPECT_EQ(writeTouch.layout, vk::ImageLayout::eColorAttachmentOptimal);
}

TEST(TouchTranslator, TouchTranslationOfDepthStencilAttachment) {
    auto const readTouch = translate_image(ImageUsage::depth_stencil_attachment, AccessKind::read);
    auto const writeTouch = translate_image(ImageUsage::depth_stencil_attachment, AccessKind::write);
    auto const readWriteTouch = translate_image(ImageUsage::depth_stencil_attachment, AccessKind::read_write);
    auto const fragmentTests =
        vk::PipelineStageFlagBits2::eEarlyFragmentTests | vk::PipelineStageFlagBits2::eLateFragmentTests;

    EXPECT_TRUE(has_all(readTouch.access, vk::AccessFlagBits2::eDepthStencilAttachmentRead));
    EXPECT_FALSE(has_any(readTouch.access, write_bits));
    EXPECT_TRUE(has_all(writeTouch.access, vk::AccessFlagBits2::eDepthStencilAttachmentWrite));
    EXPECT_TRUE(has_all(readWriteTouch.access, vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                                                   vk::AccessFlagBits2::eDepthStencilAttachmentWrite));
    EXPECT_TRUE(has_any(readTouch.stages, fragmentTests));
    EXPECT_TRUE(has_any(writeTouch.stages, fragmentTests));
    EXPECT_EQ(writeTouch.layout, vk::ImageLayout::eDepthStencilAttachmentOptimal);
    EXPECT_TRUE(readTouch.layout == vk::ImageLayout::eDepthStencilReadOnlyOptimal ||
                readTouch.layout == vk::ImageLayout::eDepthStencilAttachmentOptimal);
}

TEST(TouchTranslator, TouchTranslationOfInputAttachment) {
    auto const touch = translate_image(ImageUsage::input_attachment, AccessKind::read);

    EXPECT_TRUE(has_all(touch.access, vk::AccessFlagBits2::eInputAttachmentRead));
    EXPECT_FALSE(has_any(touch.access, write_bits));
    EXPECT_TRUE(has_all(touch.stages, vk::PipelineStageFlagBits2::eFragmentShader));
}

TEST(TouchTranslator, TouchTranslationOfResolveAttachment) {
    auto const touch = translate_image(ImageUsage::resolve_attachment, AccessKind::write);

    EXPECT_TRUE(has_any(touch.access, vk::AccessFlagBits2::eColorAttachmentWrite | vk::AccessFlagBits2::eTransferWrite));
}

TEST(TouchTranslator, TouchTranslationOfPresentImage) {
    auto const touch = translate_image(ImageUsage::present, AccessKind::read);

    EXPECT_EQ(touch.layout, vk::ImageLayout::ePresentSrcKHR);
}

TEST(TouchTranslator, TouchTranslationOfHostImage) {
    auto const readTouch = translate_image(ImageUsage::host, AccessKind::read, transfer_family);
    auto const writeTouch = translate_image(ImageUsage::host, AccessKind::write, transfer_family);

    EXPECT_TRUE(has_all(readTouch.access, vk::AccessFlagBits2::eHostRead));
    EXPECT_TRUE(has_all(writeTouch.access, vk::AccessFlagBits2::eHostWrite));
    EXPECT_TRUE(has_all(readTouch.stages, vk::PipelineStageFlagBits2::eHost));
    EXPECT_TRUE(has_all(writeTouch.stages, vk::PipelineStageFlagBits2::eHost));
    EXPECT_EQ(readTouch.layout, vk::ImageLayout::eGeneral);
}

TEST(TouchTranslator, TouchTranslationOfImageReadHasNoWriteAccess) {
    for (auto const usage : {ImageUsage::transfer, ImageUsage::sampled, ImageUsage::storage,
                             ImageUsage::color_attachment, ImageUsage::depth_stencil_attachment}) {
        EXPECT_FALSE(has_any(translate_image(usage, AccessKind::read).access, write_bits));
    }
}

TEST(TouchTranslator, TouchTranslationOfImageWriteHasWriteAccess) {
    for (auto const usage : {ImageUsage::transfer, ImageUsage::storage, ImageUsage::color_attachment,
                             ImageUsage::depth_stencil_attachment}) {
        EXPECT_TRUE(has_any(translate_image(usage, AccessKind::write).access, write_bits));
    }
}

TEST(TouchTranslator, TouchTranslationOfTransferBuffer) {
    auto const readTouch = translate_buffer(BufferUsage::transfer, AccessKind::read, transfer_family);
    auto const writeTouch = translate_buffer(BufferUsage::transfer, AccessKind::write, transfer_family);

    EXPECT_TRUE(has_all(readTouch.access, vk::AccessFlagBits2::eTransferRead));
    EXPECT_FALSE(has_any(readTouch.access, write_bits));
    EXPECT_TRUE(has_all(writeTouch.access, vk::AccessFlagBits2::eTransferWrite));
    EXPECT_TRUE(has_any(readTouch.stages, transfer_stage_bits));
    EXPECT_TRUE(has_any(writeTouch.stages, transfer_stage_bits));
}

TEST(TouchTranslator, TouchTranslationOfVertexBuffer) {
    auto const touch = translate_buffer(BufferUsage::vertices, AccessKind::read);

    EXPECT_TRUE(has_all(touch.access, vk::AccessFlagBits2::eVertexAttributeRead));
    EXPECT_FALSE(has_any(touch.access, write_bits));
    EXPECT_TRUE(has_any(touch.stages, vk::PipelineStageFlagBits2::eVertexInput |
                                          vk::PipelineStageFlagBits2::eVertexAttributeInput));
}

TEST(TouchTranslator, TouchTranslationOfIndexBuffer) {
    auto const touch = translate_buffer(BufferUsage::indices, AccessKind::read);

    EXPECT_TRUE(has_all(touch.access, vk::AccessFlagBits2::eIndexRead));
    EXPECT_FALSE(has_any(touch.access, write_bits));
    EXPECT_TRUE(
        has_any(touch.stages, vk::PipelineStageFlagBits2::eVertexInput | vk::PipelineStageFlagBits2::eIndexInput));
}

TEST(TouchTranslator, TouchTranslationOfUniformBuffer) {
    auto const graphicsTouch = translate_buffer(BufferUsage::uniform, AccessKind::read, graphics_family);
    auto const computeTouch = translate_buffer(BufferUsage::uniform, AccessKind::read, compute_family);

    EXPECT_TRUE(has_any(graphicsTouch.access, vk::AccessFlagBits2::eUniformRead | vk::AccessFlagBits2::eShaderRead));
    EXPECT_FALSE(has_any(graphicsTouch.access, write_bits));
    EXPECT_TRUE(graphicsTouch.stages != vk::PipelineStageFlags2{});
    EXPECT_FALSE(has_any(graphicsTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
    EXPECT_TRUE(has_all(computeTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
}

TEST(TouchTranslator, TouchTranslationOfStorageBuffer) {
    auto const readTouch = translate_buffer(BufferUsage::storage, AccessKind::read, compute_family);
    auto const writeTouch = translate_buffer(BufferUsage::storage, AccessKind::write, compute_family);
    auto const readWriteTouch = translate_buffer(BufferUsage::storage, AccessKind::read_write, compute_family);

    EXPECT_TRUE(has_any(readTouch.access, shader_read_bits));
    EXPECT_FALSE(has_any(readTouch.access, write_bits));
    EXPECT_TRUE(has_any(writeTouch.access, shader_write_bits));
    EXPECT_TRUE(has_any(readWriteTouch.access, shader_read_bits));
    EXPECT_TRUE(has_any(readWriteTouch.access, shader_write_bits));
    EXPECT_TRUE(has_all(readTouch.stages, vk::PipelineStageFlagBits2::eComputeShader));
}

TEST(TouchTranslator, TouchTranslationOfHostBuffer) {
    auto const readTouch = translate_buffer(BufferUsage::host, AccessKind::read, transfer_family);
    auto const writeTouch = translate_buffer(BufferUsage::host, AccessKind::write, transfer_family);

    EXPECT_TRUE(has_all(readTouch.access, vk::AccessFlagBits2::eHostRead));
    EXPECT_TRUE(has_all(writeTouch.access, vk::AccessFlagBits2::eHostWrite));
    EXPECT_TRUE(has_all(readTouch.stages, vk::PipelineStageFlagBits2::eHost));
    EXPECT_TRUE(has_all(writeTouch.stages, vk::PipelineStageFlagBits2::eHost));
}

TEST(TouchTranslator, FlagTranslationOfSampledImage) {
    EXPECT_EQ(image_usage_of(ImageUsage::sampled, AccessKind::read), vk::ImageUsageFlags{vk::ImageUsageFlagBits::eSampled});
}

TEST(TouchTranslator, FlagTranslationOfStorageImage) {
    EXPECT_EQ(image_usage_of(ImageUsage::storage, AccessKind::read_write),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eStorage});
}

TEST(TouchTranslator, FlagTranslationOfColorAttachment) {
    EXPECT_EQ(image_usage_of(ImageUsage::color_attachment, AccessKind::write),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eColorAttachment});
}

TEST(TouchTranslator, FlagTranslationOfDepthStencilAttachment) {
    EXPECT_EQ(image_usage_of(ImageUsage::depth_stencil_attachment, AccessKind::write),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eDepthStencilAttachment});
}

TEST(TouchTranslator, FlagTranslationOfInputAttachment) {
    EXPECT_EQ(image_usage_of(ImageUsage::input_attachment, AccessKind::read),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eInputAttachment});
}

TEST(TouchTranslator, FlagTranslationOfTransferImage) {
    EXPECT_EQ(image_usage_of(ImageUsage::transfer, AccessKind::read),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eTransferSrc});
    EXPECT_EQ(image_usage_of(ImageUsage::transfer, AccessKind::write),
              vk::ImageUsageFlags{vk::ImageUsageFlagBits::eTransferDst});
}

TEST(TouchTranslator, FlagTranslationOfTransferBuffer) {
    EXPECT_EQ(buffer_usage_of(BufferUsage::transfer, AccessKind::read),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eTransferSrc});
    EXPECT_EQ(buffer_usage_of(BufferUsage::transfer, AccessKind::write),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eTransferDst});
}

TEST(TouchTranslator, FlagTranslationOfVertexBuffer) {
    EXPECT_EQ(buffer_usage_of(BufferUsage::vertices, AccessKind::read),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eVertexBuffer});
}

TEST(TouchTranslator, FlagTranslationOfIndexBuffer) {
    EXPECT_EQ(buffer_usage_of(BufferUsage::indices, AccessKind::read),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eIndexBuffer});
}

TEST(TouchTranslator, FlagTranslationOfUniformBuffer) {
    EXPECT_EQ(buffer_usage_of(BufferUsage::uniform, AccessKind::read),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eUniformBuffer});
}

TEST(TouchTranslator, FlagTranslationOfStorageBuffer) {
    EXPECT_EQ(buffer_usage_of(BufferUsage::storage, AccessKind::read_write),
              vk::BufferUsageFlags{vk::BufferUsageFlagBits::eStorageBuffer});
}

TEST(TouchTranslator, AspectMaskTranslationOfColorAttachmentTouch) {
    EXPECT_EQ(aspect_of(ImageUsage::color_attachment, AccessKind::write),
              vk::ImageAspectFlags{vk::ImageAspectFlagBits::eColor});
}

TEST(TouchTranslator, AspectMaskTranslationOfDepthStencilAttachmentTouch) {
    auto const expected = vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;

    EXPECT_EQ(aspect_of(ImageUsage::depth_stencil_attachment, AccessKind::read), expected);
    EXPECT_EQ(aspect_of(ImageUsage::depth_stencil_attachment, AccessKind::write), expected);
}

TEST(TouchTranslator, AspectMaskTranslationOfColorFormats) {
    constexpr auto formats = std::array{vk::Format::eR8Unorm,          vk::Format::eR8G8B8A8Unorm,
                                        vk::Format::eB8G8R8A8Srgb,     vk::Format::eR16G16B16A16Sfloat,
                                        vk::Format::eR32Sfloat,        vk::Format::eR32G32B32A32Sfloat,
                                        vk::Format::eA2B10G10R10UnormPack32};

    for (auto const format : formats) {
        SCOPED_TRACE(vk::to_string(format));
        EXPECT_EQ(aspect_of(format), vk::ImageAspectFlags{vk::ImageAspectFlagBits::eColor});
    }
}

TEST(TouchTranslator, AspectMaskTranslationOfDepthOnlyFormats) {
    constexpr auto formats = std::array{vk::Format::eD16Unorm, vk::Format::eX8D24UnormPack32, vk::Format::eD32Sfloat};

    for (auto const format : formats) {
        SCOPED_TRACE(vk::to_string(format));
        EXPECT_EQ(aspect_of(format), vk::ImageAspectFlags{vk::ImageAspectFlagBits::eDepth});
    }
}

TEST(TouchTranslator, AspectMaskTranslationOfStencilOnlyFormat) {
    EXPECT_EQ(aspect_of(vk::Format::eS8Uint), vk::ImageAspectFlags{vk::ImageAspectFlagBits::eStencil});
}

TEST(TouchTranslator, AspectMaskTranslationOfDepthStencilFormats) {
    constexpr auto formats =
        std::array{vk::Format::eD16UnormS8Uint, vk::Format::eD24UnormS8Uint, vk::Format::eD32SfloatS8Uint};
    auto const expected = vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;

    for (auto const format : formats) {
        SCOPED_TRACE(vk::to_string(format));
        EXPECT_EQ(aspect_of(format), expected);
    }
}