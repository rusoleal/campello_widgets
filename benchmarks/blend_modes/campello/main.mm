// The blend-mode benchmark, campello_widgets side (see ../README.md). The
// same scene as ../flutter/lib/main.dart: a grid of colours, then LAYERS
// layers each composited with MODE, each a moving disc and bar. Every frame
// repaints. Prints one line of results after BENCH_SECONDS seconds and exits.
//
//   MODE=multiply LAYERS=16 BENCH_SECONDS=10 ./blend_modes_benchmark.app/Contents/MacOS/blend_modes_benchmark

#include <campello_widgets/campello_widgets.hpp>
#include <campello_widgets/macos/run_app.hpp>
#include <campello_widgets/ui/animation_controller.hpp>
#include <campello_widgets/ui/custom_painter.hpp>
#include <campello_widgets/ui/frame_timings.hpp>
#include <campello_widgets/widgets/raw_custom_paint.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace cw = systems::leal::campello_widgets;

namespace
{
    const char* env(const char* name, const char* fallback)
    {
        const char* v = std::getenv(name);
        return v && *v ? v : fallback;
    }

    const std::string kModeName = env("MODE", "multiply");
    const int kLayers = std::atoi(env("LAYERS", "16"));
    const int kSeconds = std::atoi(env("BENCH_SECONDS", "10"));
    constexpr int kWarmupSeconds = 2;

    cw::BlendMode modeNamed(const std::string& name)
    {
        static const char* names[] = {"clear", "src", "dst", "srcOver", "dstOver", "srcIn", "dstIn", "srcOut",
                                      "dstOut", "srcATop", "dstATop", "xor", "plus", "modulate", "screen",
                                      "overlay", "darken", "lighten", "colorDodge", "colorBurn", "hardLight",
                                      "softLight", "difference", "exclusion", "multiply", "hue", "saturation",
                                      "color", "luminosity"};
        for (int i = 0; i < 29; ++i)
            if (name == names[i]) return static_cast<cw::BlendMode>(i);
        std::fprintf(stderr, "unknown MODE %s\n", name.c_str());
        std::exit(2);
    }

    /// Flutter's HSVColor.fromAHSV(alpha, h * 360, 0.8, 0.9).
    cw::Color hue(double h, float alpha)
    {
        h = std::fmod(h, 1.0);
        if (h < 0) h += 1.0;
        const float s = 0.8f, v = 0.9f;
        const float hh = static_cast<float>(h * 6.0);
        const int i = static_cast<int>(hh) % 6;
        const float f = hh - std::floor(hh);
        const float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
        const float rgb[6][3] = {{v, t, p}, {q, v, p}, {p, v, t}, {p, q, v}, {t, p, v}, {v, p, q}};
        return cw::Color{rgb[i][0], rgb[i][1], rgb[i][2], alpha};
    }

    class ScenePainter final : public cw::CustomPainter
    {
    public:
        ScenePainter(double t, cw::BlendMode mode) : t_(t), mode_(mode) {}

        void paint(cw::Canvas& canvas, cw::Size size) override
        {
            constexpr int cols = 16, rows = 9;
            const float cwid = size.width / cols, ch = size.height / rows;
            for (int y = 0; y < rows; ++y)
                for (int x = 0; x < cols; ++x)
                    canvas.drawRect(cw::Rect::fromLTWH(x * cwid, y * ch, cwid, ch),
                                    cw::Paint::filled(hue(double(x + y * cols) / (cols * rows), 1.0f)));
            const cw::Rect whole = cw::Rect::fromLTWH(0, 0, size.width, size.height);
            for (int i = 0; i < kLayers; ++i)
            {
                cw::Paint layer;
                layer.blend_mode = mode_;
                canvas.saveLayer(whole, layer);
                const float cx = size.width / 2 + size.width * 0.3f * static_cast<float>(std::sin(t_ + i));
                const float cy = size.height / 2 + size.height * 0.3f * static_cast<float>(std::cos(1.3 * t_ + i));
                canvas.drawCircle({cx, cy}, size.height * 0.25f, cw::Paint::filled(hue(double(i) / kLayers, 0.8f)));
                const float bar = size.height * (0.5f + 0.45f * static_cast<float>(std::sin(0.7 * t_ + i)));
                canvas.drawRect(cw::Rect::fromLTWH(0, bar, size.width, size.height * 0.05f),
                                cw::Paint::filled(hue(double(i) / kLayers + 0.5, 0.6f)));
                canvas.restore();
            }
        }
        bool shouldRepaint(const cw::CustomPainter&) const override { return true; }

    private:
        double t_;
        cw::BlendMode mode_;
    };

    // Presents after the warm-up, from FrameTimings (any thread).
    std::mutex g_mutex;
    std::vector<uint64_t> g_presents;
    std::atomic<uint64_t> g_start_ns{0};

    class Bench;
    class BenchState : public cw::State<Bench>
    {
    public:
        void initState() override
        {
            mode_ = modeNamed(kModeName);
            g_start_ns = cw::FrameTimings::nowNs();
            cw::FrameTimings::setListener([](uint64_t, uint64_t present_ns, cw::FramePresentKind) {
                if (present_ns < g_start_ns + uint64_t(kWarmupSeconds) * 1'000'000'000ull) return;
                std::lock_guard lock(g_mutex);
                g_presents.push_back(present_ns);
            });
            // A long run, read as seconds since the start.
            clock_ = std::make_shared<cw::AnimationController>(1e9);
            clock_->addListener([this] {
                const double seconds = clock_->value() * 1e6;
                if (seconds >= kWarmupSeconds + kSeconds) finish();
                setState([this, seconds] { t_ = seconds; });
            });
            clock_->forward();
        }

        cw::WidgetRef build(cw::BuildContext&) override
        {
            return cw::RawCustomPaint::create(std::make_shared<ScenePainter>(t_, mode_));
        }

    private:
        void finish()
        {
            std::vector<uint64_t> presents;
            {
                std::lock_guard lock(g_mutex);
                presents = g_presents;
            }
            std::vector<double> gaps;
            for (size_t i = 1; i < presents.size(); ++i)
                gaps.push_back(double(presents[i] - presents[i - 1]) / 1e6);
            double avg = 0;
            for (double g : gaps) avg += g;
            avg = gaps.empty() ? 0 : avg / gaps.size();
            std::sort(gaps.begin(), gaps.end());
            const double p90 = gaps.empty() ? 0 : gaps[std::min(gaps.size() - 1, size_t(gaps.size() * 0.9))];
            std::printf("RESULT campello mode=%s layers=%d frames=%zu fps=%.1f frame_avg_ms=%.2f frame_p90_ms=%.2f\n",
                        kModeName.c_str(), kLayers, presents.size(), double(presents.size()) / kSeconds, avg, p90);
            std::fflush(stdout);
            std::_Exit(0);
        }

        std::shared_ptr<cw::AnimationController> clock_;
        double t_ = 0;
        cw::BlendMode mode_ = cw::BlendMode::srcOver;
    };

    class Bench final : public cw::StatefulWidget
    {
    public:
        std::unique_ptr<cw::StateBase> createState() const override { return std::make_unique<BenchState>(); }
    };
}

int main()
{
    return cw::runApp(std::make_shared<Bench>(), "blend modes benchmark", 1280.0f, 720.0f);
}
