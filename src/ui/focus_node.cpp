#include <campello_widgets/ui/focus_node.hpp>
#include <campello_widgets/ui/focus_manager.hpp>
#include <campello_widgets/ui/render_object.hpp>

#include <algorithm>

namespace systems::leal::campello_widgets
{

    // A node owned by a render object belongs to that object's window
    // (Phase 17); an unowned node uses the ambient/process-wide manager.
    static FocusManager* managerFor(const RenderObject* owner) noexcept
    {
        if (owner && RenderObject::isAlive(owner)) return owner->focusManager();
        return FocusManager::activeManager();
    }

    int FocusNode::addListener(std::function<void(bool has_focus)> listener)
    {
        const int id = next_listener_id_++;
        listeners_.emplace_back(id, std::move(listener));
        return id;
    }

    void FocusNode::removeListener(int id)
    {
        std::erase_if(listeners_, [id](const auto& entry) { return entry.first == id; });
    }

    void FocusNode::setFocused(bool focused)
    {
        focused_ = focused;
        if (on_focus_changed) on_focus_changed(focused);
        // A copy: a listener may add or remove listeners, or (dropping its
        // last owner) end this node; each still registered is called.
        const auto listeners = listeners_;
        for (const auto& [id, listener] : listeners)
        {
            const bool still = std::any_of(listeners_.begin(), listeners_.end(),
                                           [id = id](const auto& entry) { return entry.first == id; });
            if (still && listener) listener(focused);
        }
    }

    void FocusNode::requestFocus()
    {
        if (auto* m = managerFor(owner_))
            m->requestFocus(this);
    }

    void FocusNode::unfocus()
    {
        if (auto* m = managerFor(owner_))
            m->unfocus(this);
    }

    FocusNode* FocusNode::parent() const noexcept
    {
        if (!owner_) return nullptr;
        for (RenderObject* p = owner_->parent(); p; p = p->parent())
        {
            if (auto* fn = p->ownedFocusNode())
                return fn;
        }
        return nullptr;
    }

} // namespace systems::leal::campello_widgets
