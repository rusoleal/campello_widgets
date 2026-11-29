#pragma once

// Precision-touchpad scrolling through DirectManipulation (Windows host
// internals, not public API). See DirectManipulationPhases for why and how
// the gesture maps onto ScrollPhase.

#include <campello_widgets/ui/pointer_event.hpp>

#include <windows.h>

#include <functional>

struct IDirectManipulationManager;
struct IDirectManipulationUpdateManager;
struct IDirectManipulationViewport;

namespace systems::leal::campello_widgets::win32
{
    class DirectManipulationHandler;

    /**
     * @brief One DirectManipulation viewport covering a window's client area.
     *
     * Touchpad contacts are handed to it on DM_POINTERHITTEST (setContact());
     * from then on Windows sends that gesture here instead of as
     * WM_MOUSEWHEEL, and update() — called from a timer while a gesture is
     * running, as the viewport uses manual updates — delivers it through
     * `emit` as scroll events with phases. Mouse wheels keep arriving as
     * WM_MOUSEWHEEL.
     *
     * If DirectManipulation can't be set up, init() returns false and the
     * touchpad keeps arriving as WM_MOUSEWHEEL, as before.
     */
    class DirectManipulationScroll
    {
    public:
        /// dx, dy: physical pixels, added to the scroll offset.
        using Emit = std::function<void(float dx, float dy, ScrollPhase phase)>;

        DirectManipulationScroll() = default;
        ~DirectManipulationScroll();

        DirectManipulationScroll(const DirectManipulationScroll&)            = delete;
        DirectManipulationScroll& operator=(const DirectManipulationScroll&) = delete;

        bool init(HWND hwnd, Emit emit);
        void destroy();

        /// Client area resized (physical pixels).
        void resize(int width, int height);
        /// DM_POINTERHITTEST: start a gesture for this touchpad contact.
        void setContact(UINT pointer_id);
        /// WM_TIMER with timerId().
        void update();

        static constexpr UINT_PTR timerId() noexcept { return 0xC5D1; }

    private:
        friend class DirectManipulationHandler;
        void startTimer();
        void stopTimer();

        HWND                              hwnd_           = nullptr;
        Emit                              emit_;
        IDirectManipulationManager*       manager_        = nullptr;
        IDirectManipulationUpdateManager* update_manager_ = nullptr;
        IDirectManipulationViewport*      viewport_       = nullptr;
        DirectManipulationHandler*        handler_        = nullptr;
        DWORD                             handler_cookie_ = 0;
        bool                              com_init_       = false;
        bool                              timer_running_  = false;
    };

} // namespace systems::leal::campello_widgets::win32
