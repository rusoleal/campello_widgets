// Precision-touchpad scrolling through DirectManipulation. See
// direct_manipulation.hpp and direct_manipulation_phases.hpp. Modelled on
// Flutter's Windows embedder (shell/platform/windows/direct_manipulation.cc).

#include "direct_manipulation.hpp"
#include "direct_manipulation_phases.hpp"

#include <directmanipulation.h>

#include <atomic>
#include <cstdio>

namespace systems::leal::campello_widgets::win32
{
    using Phases = detail::DirectManipulationPhases;

    namespace
    {
        bool readTranslation(IDirectManipulationContent* content, float& x, float& y)
        {
            // [scale x, skew, skew, scale y, translate x, translate y]
            float transform[6] = {};
            if (!content || FAILED(content->GetContentTransform(transform, ARRAYSIZE(transform))))
                return false;
            x = transform[4];
            y = transform[5];
            return true;
        }
    } // namespace

    // Receives the viewport callbacks (on the UI thread, from inside
    // IDirectManipulationUpdateManager::Update or the window's message
    // handling) and turns them into scroll events.
    class DirectManipulationHandler final : public IDirectManipulationViewportEventHandler
    {
    public:
        explicit DirectManipulationHandler(DirectManipulationScroll* owner) : owner_(owner) {}

        void detach() noexcept { owner_ = nullptr; }

        // IUnknown
        STDMETHODIMP QueryInterface(REFIID iid, void** ppv) override
        {
            if (!ppv) return E_POINTER;
            if (iid == __uuidof(IUnknown) || iid == __uuidof(IDirectManipulationViewportEventHandler))
            {
                *ppv = static_cast<IDirectManipulationViewportEventHandler*>(this);
                AddRef();
                return S_OK;
            }
            *ppv = nullptr;
            return E_NOINTERFACE;
        }
        STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
        STDMETHODIMP_(ULONG) Release() override
        {
            const ULONG n = --refs_;
            if (n == 0) delete this;
            return n;
        }

        // IDirectManipulationViewportEventHandler
        STDMETHODIMP OnViewportStatusChanged(IDirectManipulationViewport* viewport,
                                             DIRECTMANIPULATION_STATUS current,
                                             DIRECTMANIPULATION_STATUS previous) override
        {
            float x = 0.0f, y = 0.0f;
            if (static_cast<Phases::Status>(current) == Phases::Status::running)
            {
                IDirectManipulationContent* content = nullptr;
                if (SUCCEEDED(viewport->GetPrimaryContent(IID_PPV_ARGS(&content))))
                {
                    readTranslation(content, x, y);
                    content->Release();
                }
            }
            const bool reset = phases_.statusChanged(static_cast<Phases::Status>(current),
                                                     static_cast<Phases::Status>(previous),
                                                     x, y, [this](float dx, float dy, ScrollPhase p) { emitScroll(dx, dy, p); });
            if (reset)
            {
                // Back to the identity transform, ready for the next gesture.
                RECT rect = {};
                if (SUCCEEDED(viewport->GetViewportRect(&rect)))
                    viewport->ZoomToRect(static_cast<float>(rect.left), static_cast<float>(rect.top),
                                         static_cast<float>(rect.right), static_cast<float>(rect.bottom),
                                         FALSE);
            }
            if (current == DIRECTMANIPULATION_READY && owner_) owner_->stopTimer();
            return S_OK;
        }

        STDMETHODIMP OnViewportUpdated(IDirectManipulationViewport*) override { return S_OK; }

        STDMETHODIMP OnContentUpdated(IDirectManipulationViewport*,
                                      IDirectManipulationContent* content) override
        {
            float x = 0.0f, y = 0.0f;
            if (readTranslation(content, x, y)) phases_.contentUpdated(x, y, [this](float dx, float dy, ScrollPhase p) { emitScroll(dx, dy, p); });
            return S_OK;
        }

    private:
        ~DirectManipulationHandler() = default;

        void emitScroll(float dx, float dy, ScrollPhase phase)
        {
            if (owner_ && owner_->emit_) owner_->emit_(dx, dy, phase);
        }

        DirectManipulationScroll* owner_;
        Phases                    phases_;
        std::atomic<ULONG>        refs_{1};
    };

    // ----------------------------------------------------------------------

    DirectManipulationScroll::~DirectManipulationScroll()
    {
        destroy();
    }

    bool DirectManipulationScroll::init(HWND hwnd, Emit emit)
    {
        destroy();
        hwnd_ = hwnd;
        emit_ = std::move(emit);

        // DirectManipulation is apartment-threaded COM on the UI thread.
        const HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        com_init_ = SUCCEEDED(co);  // S_FALSE (already initialised) also needs the matching uninit

        auto fail = [this](const char* what) {
            std::fprintf(stderr, "[campello_widgets] DirectManipulation: %s failed; "
                                 "touchpad scrolling falls back to WM_MOUSEWHEEL\n", what);
            destroy();
            return false;
        };

        if (FAILED(CoCreateInstance(__uuidof(DirectManipulationManager), nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&manager_))))
            return fail("CoCreateInstance");
        if (FAILED(manager_->GetUpdateManager(IID_PPV_ARGS(&update_manager_))))
            return fail("GetUpdateManager");
        if (FAILED(manager_->CreateViewport(nullptr, hwnd_, IID_PPV_ARGS(&viewport_))))
            return fail("CreateViewport");

        // Panning only, with inertia: the inertia phase is how Windows
        // reports that the fingers lifted mid-motion (its content updates
        // are dropped, see DirectManipulationPhases). No scaling: pinches
        // keep arriving as Ctrl+WM_MOUSEWHEEL.
        const DIRECTMANIPULATION_CONFIGURATION config =
            DIRECTMANIPULATION_CONFIGURATION_INTERACTION |
            DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_X |
            DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_Y |
            DIRECTMANIPULATION_CONFIGURATION_TRANSLATION_INERTIA;
        if (FAILED(viewport_->ActivateConfiguration(config)))
            return fail("ActivateConfiguration");
        if (FAILED(viewport_->SetViewportOptions(DIRECTMANIPULATION_VIEWPORT_OPTIONS_MANUALUPDATE)))
            return fail("SetViewportOptions");

        handler_ = new DirectManipulationHandler(this);
        if (FAILED(viewport_->AddEventHandler(hwnd_, handler_, &handler_cookie_)))
            return fail("AddEventHandler");

        RECT rc = {};
        GetClientRect(hwnd_, &rc);
        resize(rc.right - rc.left, rc.bottom - rc.top);

        if (FAILED(manager_->Activate(hwnd_)))
            return fail("Activate");
        if (FAILED(viewport_->Enable()))
            return fail("Enable");
        update_manager_->Update(nullptr);
        return true;
    }

    void DirectManipulationScroll::destroy()
    {
        stopTimer();
        if (handler_) handler_->detach();
        if (viewport_)
        {
            viewport_->Disable();
            if (handler_cookie_) viewport_->RemoveEventHandler(handler_cookie_);
            viewport_->Abandon();
            viewport_->Release();
            viewport_ = nullptr;
        }
        handler_cookie_ = 0;
        if (handler_)
        {
            handler_->Release();
            handler_ = nullptr;
        }
        if (update_manager_)
        {
            update_manager_->Release();
            update_manager_ = nullptr;
        }
        if (manager_)
        {
            if (hwnd_) manager_->Deactivate(hwnd_);
            manager_->Release();
            manager_ = nullptr;
        }
        if (com_init_)
        {
            CoUninitialize();
            com_init_ = false;
        }
        emit_ = nullptr;
        hwnd_ = nullptr;
    }

    void DirectManipulationScroll::resize(int width, int height)
    {
        if (!viewport_ || width <= 0 || height <= 0) return;
        RECT rect = { 0, 0, width, height };
        viewport_->SetViewportRect(&rect);
    }

    void DirectManipulationScroll::setContact(UINT pointer_id)
    {
        if (!viewport_) return;
        POINTER_INPUT_TYPE type = PT_POINTER;
        if (!GetPointerType(pointer_id, &type) || type != PT_TOUCHPAD) return;
        if (SUCCEEDED(viewport_->SetContact(pointer_id))) startTimer();
    }

    void DirectManipulationScroll::update()
    {
        if (update_manager_) update_manager_->Update(nullptr);
    }

    void DirectManipulationScroll::startTimer()
    {
        if (timer_running_ || !hwnd_) return;
        // SetTimer rounds up to the system tick: 14 ms gives ~60 Hz updates
        // (16 would often fire every 32 ms). Same as Flutter's embedder.
        timer_running_ = SetTimer(hwnd_, timerId(), 14, nullptr) != 0;
    }

    void DirectManipulationScroll::stopTimer()
    {
        if (!timer_running_) return;
        if (hwnd_) KillTimer(hwnd_, timerId());
        timer_running_ = false;
    }

} // namespace systems::leal::campello_widgets::win32
