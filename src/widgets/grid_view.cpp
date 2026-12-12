#include <functional>
#include <algorithm>
#include <unordered_map>
#include <vector>
#include <campello_widgets/widgets/grid_view.hpp>
#include <campello_widgets/ui/render_grid_view.hpp>
#include <campello_widgets/widgets/render_object_element.hpp>

namespace systems::leal::campello_widgets
{

    // =========================================================================
    // GridViewElement — builds only items in the current visible row range
    // =========================================================================

    class GridViewElement : public RenderObjectElement
    {
    public:
        explicit GridViewElement(std::shared_ptr<const GridView> widget)
            : RenderObjectElement(std::move(widget))
        {}

        void mount(Element* parent) override
        {
            RenderObjectElement::mount(parent);
            wireCallback();
        }

        void unmount() override
        {
            for (auto& [idx, elem] : item_elements_)
                if (elem) elem->unmount();
            item_elements_.clear();

            renderGridView().on_visible_range_changed = nullptr;
            RenderObjectElement::unmount();
        }

        void update(WidgetRef new_widget) override
        {
            RenderObjectElement::update(std::move(new_widget));
            wireCallback();
        }

        // The mounted items, so walks over the tree (Element::visitDescendants,
        // a WidgetTester's find*, Hero) reach them.
        void visitChildren(const std::function<void(Element*)>& visitor) const override
        {
            for (const auto& [idx, elem] : item_elements_)
                if (elem) visitor(elem.get());
        }

    protected:
        void performBuild() override
        {
            const auto& w  = static_cast<const GridView&>(*widget_);
            auto&       rv = renderGridView();

            if (!w.builder || w.item_count <= 0 || w.item_extent <= 0.0f)
            {
                // Nothing to show now: what was mounted goes.
                for (auto& [idx, elem] : item_elements_)
                {
                    if (elem) elem->unmount();
                    rv.removeItemBox(idx);
                }
                item_elements_.clear();
                return;
            }

            // (Indices past a smaller item_count are outside [first, last].)
            const int first = std::max(0, rv.firstVisibleIndex() - w.cross_axis_count);
            const int last  = std::min(w.item_count - 1,
                rv.lastVisibleIndex() + w.cross_axis_count);

            // Unmount items that scrolled out of view.
            std::vector<int> to_remove;
            for (auto& [idx, elem] : item_elements_)
            {
                if (idx < first || idx > last)
                {
                    if (elem) elem->unmount();
                    rv.removeItemBox(idx);
                    to_remove.push_back(idx);
                }
            }
            for (int idx : to_remove) item_elements_.erase(idx);

            // Mount items newly in view, and refresh the ones already
            // mounted with this build's builder() output (as ListView does,
            // 37a0739): a rebuild that changes an index's content -- a
            // selection, a thumbnail that arrived, items removed so the
            // others move up -- must show it, not the first widget that
            // index ever had. updateChild() reuses the element when the
            // widget's type and key match and recreates it when not.
            for (int i = first; i <= last; ++i)
            {
                WidgetRef item_widget = w.builder(*this, i);
                auto it = item_elements_.find(i);
                auto existing = (it != item_elements_.end()) ? it->second : nullptr;
                auto elem = updateChild(existing, item_widget, this);
                if (elem)
                {
                    auto* roe = elem->findDescendantRenderObjectElement();
                    if (roe)
                    {
                        auto box = std::dynamic_pointer_cast<RenderBox>(
                            roe->sharedRenderObject());
                        if (box) rv.setItemBox(i, std::move(box));
                    }
                    item_elements_[i] = std::move(elem);
                }
                else if (it != item_elements_.end())
                {
                    rv.removeItemBox(i);
                    item_elements_.erase(it);
                }
            }
        }

    private:
        RenderGridView& renderGridView() const
        {
            return static_cast<RenderGridView&>(*render_object_);
        }

        void wireCallback()
        {
            renderGridView().on_visible_range_changed = [this]()
            {
                markNeedsBuild();
            };
        }

        std::unordered_map<int, std::shared_ptr<Element>> item_elements_;
    };

    // =========================================================================
    // GridView widget
    // =========================================================================

    std::shared_ptr<Element> GridView::createElement() const
    {
        return std::make_shared<GridViewElement>(
            std::static_pointer_cast<const GridView>(shared_from_this()));
    }

    std::shared_ptr<RenderObject> GridView::createRenderObject() const
    {
        auto render = std::make_shared<RenderGridView>();
        render->item_count       = item_count;
        render->item_extent      = item_extent;
        render->cross_axis_count = cross_axis_count;
        render->setController(controller);
        render->setPhysics(physics);
        return render;
    }

    void GridView::updateRenderObject(RenderObject& render_object) const
    {
        auto& rv = static_cast<RenderGridView&>(render_object);
        if (rv.item_count != item_count || rv.item_extent != item_extent ||
            rv.cross_axis_count != cross_axis_count)
        {
            rv.item_count       = item_count;
            rv.item_extent      = item_extent;
            rv.cross_axis_count = cross_axis_count;
            rv.markNeedsLayout();
        }
        rv.setController(controller);
        rv.setPhysics(physics);
    }

} // namespace systems::leal::campello_widgets
