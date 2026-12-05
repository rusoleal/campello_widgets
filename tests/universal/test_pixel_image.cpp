// PixelImage (inc/campello_widgets/ui/pixel_image.hpp): device-free images
// for Canvas::drawPixelImage(). Drawing them on a GPU: tests/platform.

#include <gtest/gtest.h>
#include <campello_widgets/ui/canvas.hpp>
#include <campello_widgets/ui/image_provider.hpp>
#include <campello_widgets/ui/pixel_image.hpp>

#include <variant>

namespace cw = systems::leal::campello_widgets;

TEST(PixelImage, FromRgbaChecksItsSize)
{
    auto img = cw::PixelImage::fromRgba(2, 1, {255, 0, 0, 255, 0, 0, 255, 128});
    ASSERT_NE(img, nullptr);
    EXPECT_EQ(img->width(), 2);
    EXPECT_EQ(img->height(), 1);
    EXPECT_EQ(img->rgba()[7], 128);
    EXPECT_EQ(cw::PixelImage::fromRgba(2, 2, {1, 2, 3, 4}), nullptr);
    EXPECT_EQ(cw::PixelImage::fromRgba(0, 0, {}), nullptr);
}

TEST(PixelImage, FromDecodedExpandsToRgba)
{
    cw::DecodedImage rgb;
    rgb.width = 1; rgb.height = 2; rgb.channels = 3;
    rgb.pixels = {10, 20, 30, 40, 50, 60};
    auto a = cw::PixelImage::fromDecoded(rgb);
    ASSERT_NE(a, nullptr);
    EXPECT_EQ(a->rgba(), (std::vector<uint8_t>{10, 20, 30, 255, 40, 50, 60, 255}));

    cw::DecodedImage greyAlpha;
    greyAlpha.width = 1; greyAlpha.height = 1; greyAlpha.channels = 2;
    greyAlpha.pixels = {90, 7};
    EXPECT_EQ(cw::PixelImage::fromDecoded(greyAlpha)->rgba(), (std::vector<uint8_t>{90, 90, 90, 7}));

    cw::DecodedImage empty;
    EXPECT_EQ(cw::PixelImage::fromDecoded(empty), nullptr);
}

TEST(PixelImage, NoDeviceNoTexture)
{
    auto img = cw::PixelImage::fromRgba(1, 1, {1, 2, 3, 4});
    EXPECT_EQ(img->createTexture(nullptr), nullptr);
}

TEST(PixelImage, CanvasRecordsItWithoutATexture)
{
    auto img = cw::PixelImage::fromRgba(1, 1, {1, 2, 3, 4});
    cw::Canvas canvas(100.0f, 100.0f);
    canvas.drawPixelImage(img, cw::Rect::fromLTWH(0, 0, 1, 1), cw::Rect::fromLTWH(5, 6, 7, 8));
    canvas.drawPixelImage(nullptr, cw::Rect::fromLTWH(0, 0, 1, 1), cw::Rect::fromLTWH(0, 0, 1, 1));
    ASSERT_EQ(canvas.commands().size(), 1u) << "a null image draws nothing";
    const auto* cmd = std::get_if<cw::DrawImageCmd>(&canvas.commands()[0]);
    ASSERT_NE(cmd, nullptr);
    EXPECT_EQ(cmd->texture, nullptr);
    EXPECT_EQ(cmd->pixels, img);
    EXPECT_FLOAT_EQ(cmd->dst_rect.x, 5.0f);
}
