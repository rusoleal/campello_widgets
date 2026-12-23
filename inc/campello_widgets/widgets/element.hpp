#pragma once

#include <memory>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <campello_widgets/widgets/widget.hpp>
#include <campello_widgets/widgets/build_context.hpp>
#include <campello_widgets/diagnostics/diagnosticable.hpp>

namespace systems::leal::campello_widgets
{
    class View;

    class RenderObjectElement;
    class InheritedElement;
    class InheritedWidget;

    /**
     * @brief Mutable instantiation of a Widget in the live widget tree.
     *
     * While Widgets are immutable descriptions, Elements are the persistent,
     * mutable objects that the framework keeps alive across rebuilds. Each
     * Element:
     *  - Holds a reference to its current Widget configuration.
     *  - Implements BuildContext so it can be passed to `build()` calls.
     *  - Manages the lifecycle of its child Element(s).
     *  - Drives the reconciliation loop via `updateChild()`.
     *
     * Subclasses implement `performBuild()` to produce their child subtree.
     */
    class Element : public BuildContext, public Diagnosticable
    {
    public:
        explicit Element(WidgetRef widget);
        virtual ~Element();

        /** @brief Returns true if the Element object has not been destroyed. */
        static bool isAlive(const Element* obj) noexcept;

        // ------------------------------------------------------------------
        // BuildContext interface
        // ------------------------------------------------------------------

        const Widget& widget() const override;

        /**
         * @brief Looks up the nearest ancestor InheritedWidget of the given type,
         *        registers this element as a dependent, and returns it.
         *
         *        Called internally by BuildContext::dependOnInheritedWidgetOfExactType.
         */
        const InheritedWidget* getInheritedWidget(const std::type_info& type) override;

        // ------------------------------------------------------------------
        // Lifecycle
        // ------------------------------------------------------------------

        /**
         * @brief Inserts this element into the tree under `parent`.
         *
         * Sets the parent pointer, marks the element dirty, then calls `rebuild()`
         * synchronously. Subclasses that need extra initialisation (e.g. calling
         * `State::initState()`) should override this and call the base last.
         */
        virtual void mount(Element* parent);

        /**
         * @brief The View (window) this element belongs to, or nullptr.
         *
         * Inherited from the parent at mount(); a root element takes the
         * ambient View::current(). Prefer View::of(context), which also
         * checks the view is still alive.
         */
        View* view() const noexcept { return view_; }

        /**
         * @brief The view to make ambient while working on this element:
         *        its own if still alive, else the current ambient one.
         *
         * mount/rebuild/unmount run inside `View::Scope(scopeView())`, so
         * code there without a context of its own (createRenderObject(),
         * State lifecycle methods, render object constructors) resolves the
         * legacy accessors (FocusManager::activeManager(), ...) to this
         * element's window.
         */
        View* scopeView() const noexcept;

        /**
         * @brief The view this element's *children* belong to.
         *
         * Normally the element's own view. An element that hosts a subtree in
         * another window (the Window widget's element) returns that window's
         * View, so its descendants are owned by, and mounted in, the new
         * window even though they sit under it in the one shared element tree.
         */
        virtual View* childView() const noexcept { return view_; }

        /**
         * @brief Removes this element from the tree.
         *
         * Subclasses should clean up resources and call the base implementation.
         */
        virtual void unmount();

        /** @brief Returns true while the element is in the tree (between mount() and unmount()). */
        bool mounted() const noexcept { return mounted_; }

        /**
         * @brief Updates the widget configuration for an already-mounted element.
         *
         * Called when the parent rebuilds and produces a new widget of the same
         * type at this position. Stores the new widget and schedules a rebuild.
         */
        virtual void update(WidgetRef new_widget);

        // ------------------------------------------------------------------
        // Rebuild
        // ------------------------------------------------------------------

        /** @brief Marks this element as needing a rebuild on the next frame. */
        void markNeedsBuild();

        /**
         * @brief Synchronously rebuilds this element if it is dirty.
         *
         * Clears the dirty flag then delegates to `performBuild()`.
         */
        virtual void rebuild();

        /**
         * @brief Rebuilds all elements marked dirty since the last call.
         *
         * Called once per frame by Renderer::renderFrame() before layoutPass().
         * This batches rebuilds so that setState() during a callback (pointer,
         * animation, etc.) does not mutate the element tree while it is being
         * traversed by layout or paint.
         */
        static void buildScope();

        /// Whether some element is waiting to be rebuilt by the next buildScope().
        static bool hasDirtyElements() noexcept { return !dirty_elements_.empty(); }

        /**
         * @brief Holds back synchronous rebuilds while it lives.
         *
         * With no frame callback (a WidgetTester), markNeedsBuild() rebuilds
         * at once. Inside event delivery that destroys what is still running
         * on the call stack: the handler's own render object, the recognizers
         * it loops over, the closure being called. While a deferral is alive
         * those rebuilds wait; the outermost one runs them when it ends, so
         * a test still sees the tree rebuilt right after the event -- as a
         * real app's frame callback rebuilds after the event, never during.
         * PointerDispatcher holds one around every event and tick.
         */
        class SyncBuildDeferral
        {
        public:
            SyncBuildDeferral() noexcept;
            ~SyncBuildDeferral();
            SyncBuildDeferral(const SyncBuildDeferral&)            = delete;
            SyncBuildDeferral& operator=(const SyncBuildDeferral&) = delete;
        };

        // ------------------------------------------------------------------
        // Tree reconciliation
        // ------------------------------------------------------------------

        /**
         * @brief Reconciles a child element against a new widget configuration.
         *
         * - If `new_widget` is null and `child` exists → unmounts and returns nullptr.
         * - If types match → calls `child->update(new_widget)` and returns `child`.
         * - If types differ → unmounts `child`, creates a new element, mounts it.
         *
         * @param child      The existing child element (may be nullptr).
         * @param new_widget The new widget to reconcile against (may be nullptr).
         * @param parent     The parent element for newly mounted children.
         */
        static std::shared_ptr<Element> updateChild(
            std::shared_ptr<Element> child,
            WidgetRef                new_widget,
            Element*                 parent);

        // ------------------------------------------------------------------
        // Render object tree traversal
        // ------------------------------------------------------------------

        /**
         * @brief If this element IS a RenderObjectElement, returns `this`.
         *        Otherwise returns nullptr. Override in RenderObjectElement.
         */
        virtual RenderObjectElement* nearestRenderObjectElement() noexcept
        {
            return nullptr;
        }

        /**
         * @brief Returns this element's first direct child element, or nullptr.
         *
         * Override in element subclasses that hold a single child (StatelessElement,
         * StatefulElement, SingleChildRenderObjectElement) to enable tree traversal.
         */
        virtual Element* firstChildElement() const noexcept { return nullptr; }

        /**
         * @brief Visits all direct child elements.
         *
         * Override in subclasses that manage multiple children (e.g.
         * MultiChildRenderObjectElement) to enumerate all children.
         * The default implementation visits only `firstChildElement()`.
         */
        virtual void visitChildren(const std::function<void(Element*)>& visitor) const
        {
            if (auto* c = firstChildElement())
                visitor(c);
        }

        /**
         * @brief Walks down the element subtree to find the nearest RenderObjectElement.
         *
         * Returns the first RenderObjectElement reachable through `firstChildElement()`
         * chains. Used by SingleChildRenderObjectElement to wire child render objects.
         */
        RenderObjectElement* findDescendantRenderObjectElement() noexcept;

        /**
         * @brief Visits every descendant of `root` (not `root` itself),
         * recursively, via `visitChildren()` -- correctly walks across
         * multi-child boundaries since it's built entirely on that existing,
         * already-overridden-per-type virtual (MultiChildRenderObjectElement,
         * CustomScrollViewElement, NestedScrollViewElement, StackElement, ...
         * each already override it correctly; every single-child element
         * gets the base class's own default via firstChildElement()).
         *
         * Mirrors Flutter's real `context.visitChildElements()` walk (used
         * by e.g. Hero's own tag-matching mechanism) in excluding `root`
         * itself -- only descendants are visited.
         */
        static void visitAllDescendants(Element* root, const std::function<void(Element*)>& visitor);

        /**
         * @brief Called when a descendant element has replaced its child with a
         *        different widget type, potentially producing a new RenderObject.
         *
         * The default implementation propagates the notification upward to the
         * parent element. SingleChildRenderObjectElement overrides this to call
         * syncChildRenderObject() and stop propagation.
         *
         * This allows StatefulElement to notify ancestor render-object elements
         * to re-wire their child render objects when setState() causes the built
         * subtree to change structure (e.g., loading indicator → image widget).
         */
        virtual void onDescendantRenderObjectChanged();


    protected:
        /**
         * @brief Hook called after inherited_widgets_ is taken from the parent
         *        but before rebuild(). Override in InheritedElement to insert
         *        itself into the map so descendants can find it during the
         *        initial build.
         */
        virtual void onMountInheritance() {}

        /**
         * @brief Called by rebuild() just before performBuild(), on every
         *        build: on mount, after update() and when an inherited
         *        widget it depends on changes. RenderObjectElement passes the
         *        Directionality on to its render object here.
         */
        virtual void willPerformBuild() {}

        /** @brief Produce (or update) this element's child subtree. */
        virtual void performBuild() = 0;

        WidgetRef widget_;
        Element*  parent_   = nullptr;
        View*     view_     = nullptr;  ///< Owning window; see view().
        bool      dirty_    = true;
        bool      mounted_  = false;
        bool      building_ = false;
        /// Set when unmount() starts, before the subtree goes. A State's
        /// dispose() below may touch an ancestor that is itself being torn
        /// down (e.g. removing an OverlayEntry from an Overlay that is being
        /// unmounted); rebuilding that ancestor then would rewrite the child
        /// list its unmount() is iterating. markNeedsBuild() ignores it.
        bool      unmounting_ = false;

        static std::vector<Element*> dirty_elements_;
        static std::unordered_set<const Element*> s_alive_;
        static int sync_build_deferrals_;

        void debugFillProperties(DiagnosticsPropertyBuilder& properties) const override;
        std::vector<std::shared_ptr<DiagnosticsNode>> debugDescribeChildren() const override;
        std::string toStringShort() const override;

        /**
         * @brief Map from widget type to the nearest ancestor InheritedElement of
         *        that type; null when there are none. Shared with the parent
         *        (set in mount()), so never changed in place: InheritedElement
         *        replaces its own with a copy that has itself added.
         */
        using InheritedMap = std::unordered_map<std::type_index, InheritedElement*>;
        std::shared_ptr<const InheritedMap> inherited_widgets_;
    };

} // namespace systems::leal::campello_widgets
