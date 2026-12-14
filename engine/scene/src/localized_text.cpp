#include <teserra/scene/localized_text.hpp>

#include <teserra/core/profile.hpp>
#include <teserra/ecs/system_context.hpp>
#include <teserra/scene/text.hpp>

namespace teserra::scene {

void localizedTextSystem(ecs::SystemContext& context) {
    TESERRA_PROFILE_FUNCTION();
    const Localizer* localizer = context.resource<const LocalizationContext>().localizer;
    if (localizer == nullptr) {
        return;
    }
    const u32 revision = localizer->revision();
    for (auto [entity, localized, text] : context.view<LocalizedText, Text>()) {
        if (localized.shown && localized.revision == revision) {
            continue;
        }
        text.text = localized.count
                        ? localizer->translate(localized.key, *localized.count, localized.arguments)
                        : localizer->translate(localized.key, localized.arguments);
        localized.shown = true;
        localized.revision = revision;
    }
}

} // namespace teserra::scene
