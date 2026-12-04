// Private: each platform's TextSystem (src/ui/text_system.cpp).
// Apple: src/apple/core_text.mm. Others: BackendTextSystem in text_system.cpp.
#pragma once

#include <campello_widgets/ui/text_system.hpp>

namespace systems::leal::campello_widgets::detail
{
    TextSystem& platformTextSystem();
}
