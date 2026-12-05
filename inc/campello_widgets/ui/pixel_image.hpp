#pragma once

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

namespace systems::leal::campello_gpu
{
    class Device;
    class Texture;
}

namespace systems::leal::campello_widgets
{
    struct DecodedImage;

    /**
     * @brief An image as pixels, not tied to a GPU device.
     *
     * `Canvas::drawPixelImage()` takes one anywhere a painter runs -- any window,
     * an `OffscreenWindow`, a `WidgetTester` -- without the painter knowing
     * which GPU device its canvas ends up on. Each renderer uploads the
     * pixels to its own device the first time it draws the image and keeps
     * that texture while both live; later draws on that device reuse it.
     *
     * Immutable once made: share it (`std::shared_ptr<const PixelImage>`)
     * between frames and threads. textureFor() runs on the UI thread.
     *
     * @code
     * auto img = PixelImage::fromRgba(w, h, std::move(rgba));
     * canvas.drawPixelImage(img, Rect::fromLTWH(0, 0, 1, 1), Rect::fromLTWH(0, 0, 200, 100));
     * @endcode
     */
    class PixelImage
    {
    public:
        /// From RGBA, 8 bits a channel, straight alpha, top row first:
        /// `width * height * 4` bytes. Null if the sizes don't match.
        static std::shared_ptr<const PixelImage> fromRgba(int width, int height, std::vector<uint8_t> rgba);

        /// From a decoder's output (ImageLoader, ImageProvider::load()):
        /// RGBA, or RGB / grey(+alpha) expanded to RGBA. Null if empty.
        static std::shared_ptr<const PixelImage> fromDecoded(const DecodedImage& decoded);

        int width() const noexcept { return width_; }
        int height() const noexcept { return height_; }
        const std::vector<uint8_t>& rgba() const noexcept { return rgba_; }

        /**
         * @brief This image's texture on `device`, uploaded the first time.
         *
         * Null if the device can't make it. Textures for devices that are
         * gone are dropped. UI thread only.
         */
        std::shared_ptr<campello_gpu::Texture> textureFor(const std::shared_ptr<campello_gpu::Device>& device) const;

        PixelImage(int width, int height, std::vector<uint8_t> rgba)
            : width_(width), height_(height), rgba_(std::move(rgba)) {}

    private:
        int                  width_  = 0;
        int                  height_ = 0;
        std::vector<uint8_t> rgba_;
        mutable std::vector<std::pair<std::weak_ptr<campello_gpu::Device>,
                                      std::shared_ptr<campello_gpu::Texture>>> textures_;
    };

} // namespace systems::leal::campello_widgets
