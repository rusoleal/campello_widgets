#pragma once

#include <cstdint>
#include <functional>
#include <campello_widgets/ui/offset.hpp>

namespace systems::leal::campello_widgets
{

    /** @brief Bits of `PointerEvent::stylus_buttons` and `PencilEvent::button`. */
    struct StylusButtons
    {
        static constexpr uint32_t none      = 0;
        static constexpr uint32_t primary   = 1u << 0; ///< The barrel/side button (S Pen's button).
        static constexpr uint32_t secondary = 1u << 1; ///< A second barrel button, where there is one.
    };

    /** @brief What the pencil did, besides touching the glass. */
    enum class PencilEventKind : uint8_t
    {
        double_tap,      ///< Apple Pencil (2nd gen, Pro) double-tap on its side.
        squeeze_began,   ///< Apple Pencil Pro squeeze, iOS 17.5+.
        squeeze_ended,
        squeeze_cancelled,
        button_down,     ///< A stylus barrel button went down (in contact or hovering).
        button_up,
    };

    /**
     * @brief The user's system-wide preference for the pencil's double-tap
     * and squeeze, where the platform has one (iPadOS: Settings > Apple
     * Pencil). An app should do nothing on `ignore`; on the others it may
     * follow it or use its own binding (Apple suggests following it).
     */
    enum class PencilPreferredAction : uint8_t
    {
        unknown,           ///< No such setting on this platform.
        ignore,
        switch_eraser,
        switch_previous,
        show_color_palette,
        show_ink_attributes,
        show_contextual_palette,
        run_system_shortcut,
    };

    /** @brief A pencil event that isn't a pointer contact. */
    struct PencilEvent
    {
        PencilEventKind       kind   = PencilEventKind::double_tap;
        uint32_t              button = StylusButtons::none;     ///< button_down/up: which (StylusButtons)
        PencilPreferredAction preferred = PencilPreferredAction::unknown;
        bool                  has_hover_position = false;       ///< whether the pencil was over the view
        Offset                hover_position;                   ///< logical pixels from the surface origin
        uint64_t              timestamp_ns = 0;                 ///< steady_clock; 0 if not reported
    };

    /**
     * @brief The app's handler for pencil events: Apple Pencil double-tap
     * and squeeze (UIPencilInteraction), stylus barrel buttons (Android
     * BUTTON_STYLUS_PRIMARY/SECONDARY, whether touching or hovering).
     *
     * One process-wide handler, called on the UI thread, like
     * `FocusManager::setGlobalKeyHandler()`; pass nullptr to remove it.
     * Platforms without such input never call it. Button state during
     * contact is also on each `PointerEvent::stylus_buttons`.
     */
    class PencilInput
    {
    public:
        static void setHandler(std::function<void(const PencilEvent&)> handler);
        static std::function<void(const PencilEvent&)> handler();
        /** @brief Called by the platform adapters. */
        static void dispatch(const PencilEvent& event);
    };

} // namespace systems::leal::campello_widgets
