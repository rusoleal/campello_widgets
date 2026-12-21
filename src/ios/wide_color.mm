#include <campello_widgets/ui/wide_color.hpp>

#import <UIKit/UIKit.h>

namespace systems::leal::campello_widgets
{
    bool screenShowsDisplayP3() noexcept
    {
        return UIScreen.mainScreen.traitCollection.displayGamut == UIDisplayGamutP3;
    }
} // namespace systems::leal::campello_widgets
