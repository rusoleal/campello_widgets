// Elements share their parent's map of inherited widgets; only an
// InheritedElement has its own. What one adds must reach its descendants and
// nobody else.

#include <gtest/gtest.h>
#include <campello_widgets/widgets/column.hpp>
#include <campello_widgets/widgets/element.hpp>
#include <campello_widgets/widgets/inherited_widget.hpp>
#include <campello_widgets/widgets/sized_box.hpp>
#include <campello_widgets/widgets/stateless_widget.hpp>

namespace cw = systems::leal::campello_widgets;

namespace
{
    template <int Tag>
    class LookupValue : public cw::InheritedWidget
    {
    public:
        int value = 0;
        LookupValue(int v, cw::WidgetRef c) : value(v) { child = std::move(c); }
        bool updateShouldNotify(const cw::InheritedWidget& old) const override
        {
            return static_cast<const LookupValue&>(old).value != value;
        }
    };
    using LookupA = LookupValue<0>;
    using LookupB = LookupValue<1>;

    struct Seen { int a = -1, b = -1; };   // -1: not found

    class LookupProbe : public cw::StatelessWidget
    {
    public:
        Seen*         seen;
        cw::WidgetRef below;
        explicit LookupProbe(Seen* s, cw::WidgetRef c = nullptr) : seen(s), below(std::move(c)) {}
        cw::WidgetRef build(cw::BuildContext& context) const override
        {
            const auto* a = context.dependOnInheritedWidgetOfExactType<LookupA>();
            const auto* b = context.dependOnInheritedWidgetOfExactType<LookupB>();
            *seen = {a ? a->value : -1, b ? b->value : -1};
            return below ? below : std::make_shared<cw::SizedBox>(1.0f, 1.0f);
        }
    };

    cw::WidgetRef probe(Seen* s, cw::WidgetRef c = nullptr) { return std::make_shared<LookupProbe>(s, std::move(c)); }
}

TEST(InheritedLookup, NoneAboveFindsNothing)
{
    Seen seen{7, 7};
    auto root = probe(&seen)->createElement();
    root->mount(nullptr);
    EXPECT_EQ(seen.a, -1);
    EXPECT_EQ(seen.b, -1);
    root->unmount();
}

TEST(InheritedLookup, WhatABranchAddsStaysInIt)
{
    Seen above, first, second, last;
    auto column = std::make_shared<cw::Column>();
    column->children = {
        std::make_shared<LookupA>(2, std::make_shared<LookupB>(3, probe(&first))),
        std::make_shared<LookupB>(4, probe(&second)),
        probe(&last),
    };
    auto root = std::make_shared<LookupA>(1, probe(&above, column))->createElement();
    root->mount(nullptr);

    EXPECT_EQ(above.a, 1);
    EXPECT_EQ(above.b, -1);
    EXPECT_EQ(first.a, 2);    // the nearest one
    EXPECT_EQ(first.b, 3);
    EXPECT_EQ(second.a, 1);   // not its sibling's
    EXPECT_EQ(second.b, 4);
    EXPECT_EQ(last.a, 1);
    EXPECT_EQ(last.b, -1);
    root->unmount();
}

TEST(InheritedLookup, AnUpdateReachesWhatDependsOnIt)
{
    Seen seen;
    auto below = probe(&seen);
    auto root = std::make_shared<LookupA>(1, below)->createElement();
    root->mount(nullptr);
    ASSERT_EQ(seen.a, 1);

    root->update(std::make_shared<LookupA>(5, below));
    cw::Element::buildScope();
    EXPECT_EQ(seen.a, 5);
    root->unmount();
}
