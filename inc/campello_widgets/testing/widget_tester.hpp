#pragma once

// WidgetTester: drives a widget tree without a window, for tests.
//
// Compiled into campello_widgets only with the CMake option
// CAMPELLO_WIDGETS_TESTER=ON (on by default when the library's own tests
// are built); CAMPELLO_WIDGETS_HAS_TESTER is then defined for consumers.

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/ui/key_event.hpp>
#include <campello_widgets/ui/offset.hpp>
#include <campello_widgets/ui/pointer_event.hpp>
#include <campello_widgets/ui/rect.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/widgets/element.hpp>
#include <campello_widgets/widgets/widget.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace systems::leal::campello_gpu { class Device; }

namespace systems::leal::campello_widgets
{
    class Key;
    class RenderBox;
    class RenderObject;
    class Renderer;
    class TickerScheduler;
    class View;
}

namespace systems::leal::campello_widgets::testing
{
    /// Pixels of a frame drawn by WidgetTester::renderToImage(): RGBA, 8 bits
    /// per channel, tightly packed, top row first.
    struct TestImage
    {
        uint32_t             width  = 0;  ///< Physical pixels.
        uint32_t             height = 0;
        std::vector<uint8_t> rgba;

        /// {r, g, b, a} at (x, y) in physical pixels.
        std::array<uint8_t, 4> at(uint32_t x, uint32_t y) const
        {
            const size_t i = (static_cast<size_t>(y) * width + x) * 4;
            return {rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]};
        }
    };

    /**
     * @brief Mounts a widget tree in a window-less View and drives it like a
     *        platform would: frames, a fake clock, pointer and key input,
     *        text entry. Finds elements and where they are on screen.
     *
     * Without a GPU it runs build, layout, paint recording, hit testing,
     * gestures, focus and state: everything but pixels. renderToImage()
     * draws the current frame with the real GPU backend.
     *
     * @code
     *   WidgetTester tester({400, 300});
     *   tester.pumpWidget(std::make_shared<CounterApp>());
     *   tester.tap(tester.findText("+"));
     *   tester.pump();
     *   EXPECT_NE(tester.findText("1"), nullptr);
     * @endcode
     *
     * While it exists it is the app: it installs its View as the primary
     * one, its own TickerScheduler and PlatformWindowing (posted tasks run
     * during pump(); new native windows are not supported), and a fake clock
     * behind currentMonotonicMs() that only pump() advances. One at a time,
     * on one thread. Input methods don't pump: call pump() to see their
     * effect, as in Flutter.
     */
    class WidgetTester
    {
    public:
        explicit WidgetTester(Size size = {800.0f, 600.0f}, float device_pixel_ratio = 1.0f);
        ~WidgetTester();

        WidgetTester(const WidgetTester&)            = delete;
        WidgetTester& operator=(const WidgetTester&) = delete;

        // ------------------------------------------------------------------
        // Frames
        // ------------------------------------------------------------------

        /// Mounts `root` (under a MediaQuery, as runApp() does), or updates
        /// the mounted tree with it; then pump().
        void pumpWidget(WidgetRef root);

        /// Advances the fake clock by `elapsed`, then runs one frame: pointer
        /// and ticker ticks (animations), posted tasks, rebuilds, layout,
        /// paint, post-frame callbacks.
        void pump(std::chrono::milliseconds elapsed = std::chrono::milliseconds{0});

        /// Pumps `step` at a time until nothing is left to do (no animation,
        /// no rebuild, no posted task) or `timeout` of fake time has passed.
        /// @return true if it settled.
        bool pumpAndSettle(std::chrono::milliseconds step    = std::chrono::milliseconds{16},
                           std::chrono::milliseconds timeout = std::chrono::seconds{10});

        /// The window's size, logical pixels. Takes effect at the next pump.
        void setSize(Size size);
        Size size() const noexcept { return size_; }
        float devicePixelRatio() const noexcept { return dpr_; }

        /// The fake clock, milliseconds (currentMonotonicMs()).
        uint64_t nowMs() const noexcept;

        View&    view() noexcept { return *view_; }
        Element* rootElement() const noexcept { return root_element_.get(); }

        // ------------------------------------------------------------------
        // Finding
        // ------------------------------------------------------------------

        /// The first element, depth first, whose widget satisfies `match`.
        Element* findWhere(const std::function<bool(const Element&)>& match) const;
        std::vector<Element*> findAllWhere(const std::function<bool(const Element&)>& match) const;

        /// The first element whose widget's key equals `key`.
        Element* findByKey(const Key& key) const;
        /// The first Text widget showing exactly `text`.
        Element* findText(std::string_view text) const;
        /// The first widget of type W.
        template<typename W>
        Element* findWidget() const
        {
            return findWhere([](const Element& e) { return isWidget<W>(e); });
        }

        /// The render box an element draws with: its own, or its first
        /// descendant's. nullptr if there is none.
        static RenderBox* renderBoxOf(const Element* element);

        /// Where `element` was painted in the last pump, logical pixels, or
        /// nullopt if it wasn't painted (or there is no such element).
        std::optional<Rect> rectOf(const Element* element) const;
        /// The centre of rectOf(); {-1, -1} if it wasn't painted.
        Offset centerOf(const Element* element) const;

        // ------------------------------------------------------------------
        // Input. Positions are logical pixels in the window.
        // ------------------------------------------------------------------

        /// The device the pointer methods use. Touch by default, as Flutter's
        /// tester; mouse has a smaller slop and hover.
        PointerDeviceKind pointer_kind = PointerDeviceKind::touch;

        /// Dispatches `event`, stamped with the fake clock if it has no time.
        void sendPointerEvent(PointerEvent event);

        void tap(Offset at);
        /// Taps the centre of `element`. @return false if it wasn't painted.
        bool tap(const Element* element);
        /// Down, kLongPressMs (+1) of pumped time, up.
        void longPress(Offset at);
        /// Down at `from`, `steps` moves of 16 ms (each pumped) to
        /// `from + delta`, up.
        void drag(Offset from, Offset delta, int steps = 5);
        bool drag(const Element* element, Offset delta, int steps = 5);
        /// A mouse moving to `at` with no button down.
        void hover(Offset at);
        /// A mouse wheel at `at`.
        void scroll(Offset at, Offset delta);
        /// A trackpad pinch at `at`: began, `steps` updates (each pumped)
        /// that together scale by `scale` and turn by `rotation` radians
        /// (clockwise), ended.
        void pinch(Offset at, float scale, float rotation = 0.0f, int steps = 4);

        /// A key press: down then up, through the focus chain.
        void sendKey(KeyCode key, uint32_t modifiers = KeyModifiers::none, uint32_t character = 0);
        void sendKeyEvent(const KeyEvent& event);
        /// Types `utf8` into the focused text field (as an input method
        /// would). @return false if no text field has focus.
        bool enterText(std::string_view utf8);

        // ------------------------------------------------------------------
        // Pixels (needs a GPU)
        // ------------------------------------------------------------------

        /// Draws the current tree with the platform's GPU backend and reads
        /// it back (size × device pixel ratio). nullopt without a GPU.
        std::optional<TestImage> renderToImage(Color background = Color::transparent());

        /// The GPU device renderToImage() uses. Default: created on first use.
        void setDevice(std::shared_ptr<campello_gpu::Device> device);

        /// The renderer renderToImage() last drew with, or nullptr before the
        /// first call (or without a GPU).
        const Renderer* renderer() const noexcept { return renderer_.get(); }

    private:
        template<typename W>
        static bool isWidget(const Element& e);

        class Windowing;

        void layoutAndPaint();
        void syncRoot();
        void runTasks();
        bool hasPendingWork() const;
        PointerEvent pointerEvent(PointerEventKind kind, Offset at) const;

        Size                                    size_;
        float                                   dpr_;
        std::unique_ptr<View>                   view_;
        std::unique_ptr<TickerScheduler>        ticker_;
        TickerScheduler*                        previous_ticker_ = nullptr;
        std::unique_ptr<Windowing>              windowing_;
        void*                                   previous_windowing_ = nullptr;
        std::shared_ptr<Element>                root_element_;
        std::shared_ptr<RenderBox>              root_box_;
        std::unordered_map<const RenderObject*, Rect> painted_;
        int32_t                                 next_pointer_ = 1;

        std::shared_ptr<campello_gpu::Device>   device_;
        std::shared_ptr<Renderer>               renderer_;
        RenderBox*                              renderer_root_ = nullptr;
        Color                                   renderer_background_;
    };

    template<typename W>
    bool WidgetTester::isWidget(const Element& e)
    {
        return dynamic_cast<const W*>(&e.widget()) != nullptr;
    }

} // namespace systems::leal::campello_widgets::testing
