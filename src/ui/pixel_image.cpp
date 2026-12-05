#include <campello_widgets/ui/pixel_image.hpp>
#include <campello_widgets/ui/image_provider.hpp>

#include <campello_gpu/device.hpp>
#include <campello_gpu/texture.hpp>

#include <algorithm>

namespace systems::leal::campello_widgets
{

    std::shared_ptr<const PixelImage> PixelImage::fromRgba(int width, int height, std::vector<uint8_t> rgba)
    {
        if (width <= 0 || height <= 0) return nullptr;
        if (rgba.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) return nullptr;
        return std::make_shared<const PixelImage>(width, height, std::move(rgba));
    }

    std::shared_ptr<const PixelImage> PixelImage::fromDecoded(const DecodedImage& decoded)
    {
        const int w = decoded.width;
        const int h = decoded.height;
        const int n = decoded.channels;
        if (w <= 0 || h <= 0 || n < 1 || n > 4) return nullptr;
        const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
        if (decoded.pixels.size() < count * static_cast<size_t>(n)) return nullptr;
        if (n == 4) return fromRgba(w, h, std::vector<uint8_t>(decoded.pixels.begin(), decoded.pixels.begin() + count * 4));

        std::vector<uint8_t> rgba(count * 4);
        for (size_t i = 0; i < count; ++i)
        {
            const uint8_t* p = decoded.pixels.data() + i * static_cast<size_t>(n);
            uint8_t*       q = rgba.data() + i * 4;
            if (n >= 3) { q[0] = p[0]; q[1] = p[1]; q[2] = p[2]; }
            else        { q[0] = q[1] = q[2] = p[0]; }               // grey
            q[3] = (n == 2) ? p[1] : 255;                             // grey + alpha
        }
        return fromRgba(w, h, std::move(rgba));
    }

    std::shared_ptr<campello_gpu::Texture> PixelImage::textureFor(const std::shared_ptr<campello_gpu::Device>& device) const
    {
        if (!device) return nullptr;
        std::erase_if(textures_, [](const auto& entry) { return entry.first.expired(); });
        for (const auto& [owner, texture] : textures_)
            if (owner.lock() == device) return texture;

        auto texture = device->createTexture(
            campello_gpu::TextureType::tt2d,
            campello_gpu::PixelFormat::rgba8unorm,
            static_cast<uint32_t>(width_), static_cast<uint32_t>(height_), 1, 1, 1,
            static_cast<campello_gpu::TextureUsage>(
                static_cast<int>(campello_gpu::TextureUsage::textureBinding) |
                static_cast<int>(campello_gpu::TextureUsage::copyDst)));
        if (!texture) return nullptr;
        // upload() only reads; it takes a non-const pointer.
        if (!texture->upload(0, rgba_.size(), const_cast<uint8_t*>(rgba_.data()))) return nullptr;
        textures_.emplace_back(device, texture);
        return texture;
    }

} // namespace systems::leal::campello_widgets
