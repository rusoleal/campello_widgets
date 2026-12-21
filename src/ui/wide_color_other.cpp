#include <campello_widgets/ui/wide_color.hpp>

// Apple's are in src/macos/wide_color.mm and src/ios/wide_color.mm.
#if !defined(__APPLE__)
namespace systems::leal::campello_widgets
{
    bool screenShowsDisplayP3() noexcept { return false; }
} // namespace systems::leal::campello_widgets
#endif
