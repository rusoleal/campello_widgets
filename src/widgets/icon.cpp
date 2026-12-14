#include <campello_widgets/widgets/icon.hpp>
#include <campello_widgets/widgets/raw_image.hpp>
#include <campello_widgets/ui/size.hpp>
#include <campello_widgets/ui/box_fit.hpp>
#include <campello_widgets/ui/alignment.hpp>
#include <campello_widgets/widgets/directionality.hpp>
#include <campello_widgets/widgets/transform.hpp>

namespace systems::leal::campello_widgets
{

    WidgetRef Icon::build(BuildContext& context) const
    {
        auto image = RawImage::create(
            texture,
            Size{size, size},
            BoxFit::contain,
            Alignment::center(),
            1.0f,
            color);
        if (match_text_direction && Directionality::of(context) == TextDirection::rtl)
            return std::make_shared<Transform>(Transform::scaling(-1.0f, 1.0f), Alignment::center(), image);
        return image;
    }

} // namespace systems::leal::campello_widgets
