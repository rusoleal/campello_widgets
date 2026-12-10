// The Vulkan backend's offscreen texture pool (vulkan_draw_backend.hpp):
// effects (filtered saveLayers, fragment-program passes, mask blurs) reuse
// their textures across frames instead of allocating new ones. Runs where
// the Vulkan backend is built (Linux on lavapipe in CI, Android).

#if defined(__linux__) || defined(__ANDROID__)

#include "gpu/vulkan/vulkan_draw_backend.hpp"

#include <campello_gpu/command_encoder.hpp>
#include <campello_gpu/device.hpp>
#include <gtest/gtest.h>

namespace cw  = systems::leal::campello_widgets;
namespace gpu = systems::leal::campello_gpu;

namespace
{
    std::unique_ptr<cw::VulkanDrawBackend> makeBackend(std::shared_ptr<gpu::Device>& device)
    {
        device = gpu::Device::createDefaultDevice(nullptr);
        if (!device) return nullptr;
        return std::make_unique<cw::VulkanDrawBackend>(device, cw::Color::fromRGBA(0, 0, 0, 0),
                                                       gpu::PixelFormat::rgba8unorm);
    }
} // namespace

TEST(VulkanOffscreenPool, EffectsStopAllocatingOnceTheyHaveSettled)
{
    std::shared_ptr<gpu::Device> device;
    auto backend = makeBackend(device);
    if (!backend) GTEST_SKIP() << "no Vulkan device";

    // A frame as a screen with a look and two glows draws it: a screen-sized
    // layer, a pass's target, and a blur of each glow.
    const auto frame = [&] {
        backend->setViewport(256.0f, 128.0f);
        auto layer = backend->createOffscreenTexture(256, 128);
        auto pass  = backend->createOffscreenTexture(256, 128);
        EXPECT_NE(layer, pass) << "each acquire in a frame gets its own texture";
        auto encoder = device->createCommandEncoder();
        auto glow1 = backend->blurTexture(layer, 4.0f, 4.0f, *encoder);
        auto glow2 = backend->blurTexture(pass, 4.0f, 4.0f, *encoder);
        EXPECT_NE(glow1, nullptr);
        EXPECT_NE(glow1, glow2) << "each blur gets its own targets";
        device->submit(encoder->finish());
    };

    for (int i = 0; i < 8; ++i) frame();  // every generation of the ring has its textures
    const uint64_t settled = backend->offscreenTexturesCreated();
    EXPECT_GT(settled, 0u);
    for (int i = 0; i < 60; ++i) frame();
    EXPECT_EQ(backend->offscreenTexturesCreated(), settled) << "a second of frames, no new textures";
    device->waitForIdle();
}

TEST(VulkanOffscreenPool, ATextureIsHandedOutAgainOnlyFramesLater)
{
    std::shared_ptr<gpu::Device> device;
    auto backend = makeBackend(device);
    if (!backend) GTEST_SKIP() << "no Vulkan device";

    std::vector<std::shared_ptr<gpu::Texture>> seen;
    for (int i = 0; i < 8; ++i)
    {
        backend->setViewport(64.0f, 64.0f);
        seen.push_back(backend->createOffscreenTexture(64, 64));
    }
    // The GPU may still read a texture for a few frames after it was used.
    for (int i = 1; i < 4; ++i) EXPECT_NE(seen[0], seen[i]) << "frame " << i;
    EXPECT_EQ(seen[0], seen[4]) << "back to the same one, four frames on";
}

TEST(VulkanOffscreenPool, DedicatedTexturesAreNeverPooled)
{
    std::shared_ptr<gpu::Device> device;
    auto backend = makeBackend(device);
    if (!backend) GTEST_SKIP() << "no Vulkan device";

    // A draw surface or a video keeps its texture across frames.
    std::vector<std::shared_ptr<gpu::Texture>> kept;
    for (int i = 0; i < 6; ++i)
    {
        backend->setViewport(64.0f, 64.0f);
        kept.push_back(backend->createDedicatedOffscreenTexture(64, 64));
    }
    for (size_t i = 1; i < kept.size(); ++i) EXPECT_NE(kept[0], kept[i]);
    EXPECT_EQ(backend->offscreenTexturesCreated(), 0u);
}

#endif
