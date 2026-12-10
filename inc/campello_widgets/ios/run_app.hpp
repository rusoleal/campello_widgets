#pragma once

#include <campello_widgets/ui/color.hpp>
#include <campello_widgets/widgets/widget.hpp>

namespace systems::leal::campello_widgets
{

    /**
     * @brief iOS entry point — mounts a widget tree and runs the UIKit event loop.
     *
     * Creates a UIWindow containing an MTKView backed by campello_gpu, initialises
     * the widget renderer with a Metal draw backend, mounts `root_widget` into the
     * element tree, and calls `UIApplicationMain()`.
     *
     * Touch events are translated to PointerEvents and routed through
     * PointerDispatcher with full multitouch support (each UITouch maps to a
     * unique pointer_id).
     *
     * Usage in `main.mm`:
     * @code
     * #include <campello_widgets/campello_widgets.hpp>
     * #include <campello_widgets/ios/run_app.hpp>
     *
     * class MyApp : public StatelessWidget {
     *     WidgetRef build(BuildContext&) const override {
     *         return Center::create(Text::create("Hello!"));
     *     }
     * };
     *
     * int main(int argc, char* argv[]) {
     *     return runApp(argc, argv, std::make_shared<MyApp>());
     * }
     * @endcode
     *
     * Windows (Phase 17): the app runs on the UIScene lifecycle. Declare
     * `UIApplicationSceneManifest` in Info.plist (the scene delegate is
     * configured in code). With `UIApplicationSupportsMultipleScenes` on
     * iPadOS, WindowController / the Window widget open more windows (each
     * a UIWindowScene), and WindowController::setPlatformWindowHandler()
     * receives windows the user opens from the dock and external displays.
     * See examples/ios_multi_window.
     *
     * @param argc         Forwarded to UIApplicationMain.
     * @param argv         Forwarded to UIApplicationMain.
     * @param root_widget  Root widget of the application.
     * @return UIApplicationMain exit code (typically 0).
     */
    int runApp(int       argc,
               char**    argv,
               WidgetRef root_widget);

    /**
     * @brief How the runApp() window draws and what system chrome it shows.
     *
     * The defaults are runApp()'s behaviour without options: the tree laid
     * out inside the safe area, white behind it, the status bar and the home
     * indicator as the system has them. Other windows (WindowController,
     * scenes the user opens) keep the defaults.
     */
    struct IosAppOptions
    {
        /// The colour the window clears to each frame: what shows wherever
        /// the tree doesn't paint (outside the safe area, unless
        /// edge_to_edge).
        Color background = Color::white();

        /// The tree gets the whole window, under the status bar, the
        /// rounded corners and the home indicator. The safe area is still
        /// MediaQuery's padding: wrap what must stay clear of them in a
        /// SafeArea. Off: the tree is laid out inside the safe area.
        bool edge_to_edge = false;

        /// No status bar while this window shows (prefersStatusBarHidden).
        /// Needs UIViewControllerBasedStatusBarAppearance left on (the
        /// default) in Info.plist.
        bool status_bar_hidden = false;

        /// The home indicator fades out after a few seconds without touches
        /// (prefersHomeIndicatorAutoHidden), for full-screen content.
        bool home_indicator_auto_hidden = false;

        /// The screen never dims or locks while the app is in front
        /// (UIApplication.idleTimerDisabled).
        bool keep_display_awake = false;
    };

    /// runApp() with options for its window (IosAppOptions).
    int runApp(int                  argc,
               char**               argv,
               WidgetRef            root_widget,
               const IosAppOptions& options);

} // namespace systems::leal::campello_widgets
