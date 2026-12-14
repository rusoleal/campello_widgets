#include <campello_widgets/widgets/raw_text.hpp>
#include <campello_widgets/ui/render_text.hpp>

namespace systems::leal::campello_widgets
{

    std::shared_ptr<RenderObject> RawText::createRenderObject() const
    {
        auto ro = std::make_shared<RenderText>();
        ro->setTextSpan(span);
        ro->setTextAlign(text_align);
        return ro;
    }

    void RawText::updateRenderObject(RenderObject& render_object) const
    {
        auto& rt = static_cast<RenderText&>(render_object);
        rt.setTextSpan(span);
        rt.setTextAlign(text_align);
    }

} // namespace systems::leal::campello_widgets
