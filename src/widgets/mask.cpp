#include <campello_widgets/widgets/mask.hpp>

namespace systems::leal::campello_widgets
{

    std::shared_ptr<RenderObject> Mask::createRenderObject() const
    {
        auto r      = std::make_shared<RenderMask>();
        r->mode     = mode;
        r->inverted = inverted;
        return r;
    }

    void Mask::updateRenderObject(RenderObject& ro) const
    {
        auto& r = static_cast<RenderMask&>(ro);
        if (r.mode == mode && r.inverted == inverted) return;
        r.mode     = mode;
        r.inverted = inverted;
        r.markNeedsPaint();
    }

} // namespace systems::leal::campello_widgets
