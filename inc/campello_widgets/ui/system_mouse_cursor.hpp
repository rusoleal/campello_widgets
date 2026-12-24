#pragma once

#include <functional>

namespace systems::leal::campello_widgets
{

    /**
     * @brief System cursor shapes for use with MouseRegion.
     */
    enum class SystemMouseCursor
    {
        arrow,      ///< Default arrow cursor.
        pointer,    ///< Pointing hand — use for clickable widgets.
        text,       ///< I-beam — use for editable text.
        forbidden,  ///< No-entry / not-allowed.
        resize_ns,  ///< North-south resize (vertical edges).
        resize_ew,  ///< East-west resize (horizontal edges).
        none,       ///< Hidden (e.g. over a full-screen output or a video).
        resize_nwse, ///< Diagonal resize, top-left to bottom-right (those corners).
        resize_nesw, ///< Diagonal resize, top-right to bottom-left (those corners).
        grab,        ///< Open hand: something can be dragged.
        grabbing,    ///< Closed hand: something is being dragged.
        crosshair,   ///< Precise picking (e.g. a colour picker, a drawing tool).
        move,        ///< Four-way move.
    };

    using CursorSetFn = std::function<void(SystemMouseCursor)>;

    /**
     * @brief Registers the platform cursor-change implementation.
     *
     * Called once at application startup by the platform runner (e.g. run_app.mm).
     */
    void registerCursorHandler(CursorSetFn fn);

    /** @brief Changes the system cursor to the given shape. */
    void setSystemCursor(SystemMouseCursor cursor);

    /** @brief Resets the system cursor to the default arrow. */
    void resetSystemCursor();

} // namespace systems::leal::campello_widgets
