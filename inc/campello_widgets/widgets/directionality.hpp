#pragma once

#include <campello_widgets/ui/locale.hpp>
#include <campello_widgets/ui/text_direction.hpp>
#include <campello_widgets/widgets/build_context.hpp>
#include <campello_widgets/widgets/inherited_widget.hpp>

namespace systems::leal::campello_widgets
{
    /**
     * @brief Sets the text direction for the widgets below it (Flutter's
     * `Directionality`); a change relays them out.
     *
     * Every render object below gets the direction (`RenderObject::
     * textDirection()`), so rows, `Wrap`, grids, horizontal scrolling and
     * pages, stacks, text, text fields, sliders, switches, tables, trees and
     * the design systems' widgets follow it. With no Directionality above,
     * the direction is the nearest `Localizations` locale's, else left to
     * right.
     *
     * @code
     * auto locale = resolveLocale(Locale::systemLocales(), supported);
     * auto root   = std::make_shared<Localizations>(locale,
     *     std::make_shared<Directionality>(textDirectionOf(locale), app));
     * @endcode
     */
    class Directionality : public InheritedWidget
    {
    public:
        TextDirection text_direction = TextDirection::ltr;

        Directionality() = default;
        Directionality(TextDirection d, WidgetRef c)
            : text_direction(d)
        {
            child = std::move(c);
        }

        /** @brief The nearest Directionality's direction, or nullptr (registers a dependency). */
        static const TextDirection* maybeOf(BuildContext& context);

        /**
         * @brief The nearest Directionality's direction; without one, the
         *        nearest `Localizations` locale's (textDirectionOf()), as
         *        Flutter's WidgetsApp sets it; left to right without either.
         */
        static TextDirection of(BuildContext& context);

        bool updateShouldNotify(const InheritedWidget& old_widget) const override;
    };

    /**
     * @brief The direction a language is written in: right to left for
     * Arabic, Persian, Urdu, Hebrew (and its old code "iw"), Yiddish ("yi",
     * "ji"), Pashto, Sindhi, Uyghur, Dhivehi and Central Kurdish ("ckb"), and any
     * locale whose script is Arabic, Hebrew, Syriac,
     * Thaana, N'Ko or Adlam ("ku-Arab"); left to right otherwise,
     * whatever the language when the script is another ("pa-Guru").
     */
    TextDirection textDirectionOf(const Locale& locale);

} // namespace systems::leal::campello_widgets
