#pragma once

#include <campello_widgets/widgets/stateless_widget.hpp>
#include <campello_widgets/diagnostics/debug_assert.hpp>

#include <functional>
#include <memory>

namespace systems::leal::campello_widgets
{

    /**
     * @brief Flutter's `Builder`: a widget whose build() is `builder`, run
     * with the Builder's own context, so whatever `builder` looks up
     * (Navigator::of, Theme, a ModalRoute) is found from here, and it
     * rebuilds on its own when what it depends on changes.
     */
    class Builder : public StatelessWidget
    {
    public:
        std::function<WidgetRef(BuildContext&)> builder;

        Builder() = default;
        explicit Builder(std::function<WidgetRef(BuildContext&)> b) : builder(std::move(b)) {}

        static std::shared_ptr<Builder> create(std::function<WidgetRef(BuildContext&)> b)
        {
            return std::make_shared<Builder>(std::move(b));
        }

        WidgetRef build(BuildContext& ctx) const override
        {
            CW_ASSERT_MSG(builder, "Builder.builder must be set");
            return builder ? builder(ctx) : nullptr;
        }
    };

} // namespace systems::leal::campello_widgets
