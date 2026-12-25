#include <campello_widgets/widgets/modal_barrier.hpp>
#include <campello_widgets/widgets/gesture_detector.hpp>
#include <campello_widgets/widgets/colored_box.hpp>
#include <campello_widgets/widgets/sized_box.hpp>
#include <campello_widgets/widgets/navigator.hpp>

namespace systems::leal::campello_widgets
{

    WidgetRef ModalBarrier::build(BuildContext& context) const
    {
        // As Flutter's: fills the space it's given, and always takes the
        // pointer, so nothing below it can be touched; only a dismissible
        // one does anything with a tap.
        auto box = SizedBox::expand(color.a > 0.0f ? WidgetRef(std::make_shared<ColoredBox>(color)) : nullptr);

        auto gesture      = std::make_shared<GestureDetector>();
        gesture->behavior = HitTestBehavior::opaque;
        gesture->child    = box;
        if (dismissible)
        {
            NavigatorState* nav = Navigator::of(context);
            gesture->on_tap = [dismiss = on_dismiss, nav]() {
                if (dismiss)  dismiss();
                else if (nav) nav->maybePop();
            };
        }
        else
        {
            gesture->on_tap = [] {};  // taken, and nothing happens
        }
        return gesture;
    }

} // namespace systems::leal::campello_widgets
