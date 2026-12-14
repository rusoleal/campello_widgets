#include <campello_widgets/widgets/directionality.hpp>
#include <campello_widgets/widgets/localizations.hpp>

#include <array>
#include <string_view>

namespace systems::leal::campello_widgets
{

    const TextDirection* Directionality::maybeOf(BuildContext& context)
    {
        const auto* widget = context.dependOnInheritedWidgetOfExactType<Directionality>();
        return widget ? &widget->text_direction : nullptr;
    }

    TextDirection Directionality::of(BuildContext& context)
    {
        if (const auto* d = maybeOf(context)) return *d;
        // As Flutter's WidgetsApp: the locale's direction when the app sets
        // one with Localizations but no Directionality.
        if (const auto* locale = Localizations::maybeLocaleOf(context)) return textDirectionOf(*locale);
        return TextDirection::ltr;
    }

    bool Directionality::updateShouldNotify(const InheritedWidget& old_widget) const
    {
        return static_cast<const Directionality&>(old_widget).text_direction != text_direction;
    }

    TextDirection textDirectionOf(const Locale& locale)
    {
        static constexpr std::array<std::string_view, 6> kRtlScripts{"Arab", "Hebr", "Syrc", "Thaa", "Nkoo", "Adlm"};
        if (!locale.script.empty())
        {
            for (auto s : kRtlScripts)
                if (locale.script == s) return TextDirection::rtl;
            return TextDirection::ltr;   // e.g. "ku-Latn", "pa-Guru", "az-Cyrl"
        }
        static constexpr std::array<std::string_view, 12> kRtlLanguages{
            "ar", "fa", "ur", "he", "iw", "yi", "ji", "ps", "sd", "ug", "dv", "ckb"};
        for (auto l : kRtlLanguages)
            if (locale.language == l) return TextDirection::rtl;
        return TextDirection::ltr;
    }

} // namespace systems::leal::campello_widgets
