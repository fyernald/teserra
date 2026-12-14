#include <teserra/scene/localization.hpp>

#include <teserra/assets/json.hpp>
#include <teserra/core/log.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <span>

namespace teserra::scene {

using assets::JsonValue;

namespace {

constexpr std::array<std::string_view, 6> kCategoryNames{"zero", "one", "two", "few", "many", "other"};

// The part of a language code before a `-` or `_`, in lower case, without allocating: "pt-BR" is "pt". A code
// of more than three letters is none (empty).
struct LanguageCode {
    std::array<char, 3> letters{};
    usize size = 0;
    [[nodiscard]] std::string_view view() const noexcept { return {letters.data(), size}; }
};

LanguageCode primary(std::string_view language) noexcept {
    LanguageCode code;
    for (const char c : language) {
        if (c == '-' || c == '_') {
            break;
        }
        if (code.size == code.letters.size()) {
            return {};
        }
        code.letters[code.size++] = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return code;
}

bool oneOf(std::string_view code, std::initializer_list<std::string_view> codes) noexcept {
    return std::ranges::find(codes, code) != codes.end();
}

} // namespace

std::string_view pluralCategoryName(PluralCategory category) noexcept {
    return kCategoryNames[static_cast<usize>(category)];
}

PluralCategory pluralCategory(std::string_view language, i64 count) noexcept {
    const LanguageCode letters = primary(language);
    const std::string_view code = letters.view();
    const u64 n = count < 0
                      ? (count == std::numeric_limits<i64>::min() ? u64{1} << 63U : static_cast<u64>(-count))
                      : static_cast<u64>(count);
    const u64 mod10 = n % 10U;
    const u64 mod100 = n % 100U;
    if (oneOf(code, {"ja", "zh", "ko", "vi", "th", "id", "ms"})) {
        return PluralCategory::Other;
    }
    if (oneOf(code, {"fr", "pt"})) {
        return n <= 1U ? PluralCategory::One : PluralCategory::Other;
    }
    if (oneOf(code, {"ru", "uk", "be"})) {
        if (mod10 == 1U && mod100 != 11U) {
            return PluralCategory::One;
        }
        if (mod10 >= 2U && mod10 <= 4U && !(mod100 >= 12U && mod100 <= 14U)) {
            return PluralCategory::Few;
        }
        return PluralCategory::Many;
    }
    if (code == "pl") {
        if (n == 1U) {
            return PluralCategory::One;
        }
        if (mod10 >= 2U && mod10 <= 4U && !(mod100 >= 12U && mod100 <= 14U)) {
            return PluralCategory::Few;
        }
        return PluralCategory::Many;
    }
    if (oneOf(code, {"cs", "sk"})) {
        if (n == 1U) {
            return PluralCategory::One;
        }
        return n >= 2U && n <= 4U ? PluralCategory::Few : PluralCategory::Other;
    }
    if (code == "ar") {
        if (n == 0U) {
            return PluralCategory::Zero;
        }
        if (n == 1U) {
            return PluralCategory::One;
        }
        if (n == 2U) {
            return PluralCategory::Two;
        }
        if (mod100 >= 3U && mod100 <= 10U) {
            return PluralCategory::Few;
        }
        return mod100 >= 11U ? PluralCategory::Many : PluralCategory::Other;
    }
    return n == 1U ? PluralCategory::One : PluralCategory::Other; // English and the languages that follow it
}

Result<void> Localizer::addLanguage(std::string_view json) {
    Result<assets::JsonDocument> parsed = assets::JsonDocument::parse(std::as_bytes(std::span(json)));
    if (!parsed) {
        return fail(ErrorCode::InvalidData, Module::Scene, "A language file is JSON: {}",
                    parsed.error().message);
    }
    const JsonValue root = parsed->root();
    const std::optional<std::string_view> language = root["language"].asString();
    if (!root.isObject() || root["version"].asInt() != kLocalizationFileVersion || !language ||
        language->empty() || !root["strings"].isObject()) {
        return fail(ErrorCode::InvalidData, Module::Scene,
                    "A language file is an object with \"version\" {}, a \"language\" and its \"strings\"",
                    kLocalizationFileVersion);
    }
    Table table;
    std::optional<Error> failure;
    root["strings"].forEachMember([&](std::string_view key, const JsonValue& value) {
        if (failure) {
            return;
        }
        Entry entry;
        if (const std::optional<std::string_view> text = value.asString()) {
            entry.text = std::string(*text);
        } else if (value.isObject()) {
            entry.plural = true;
            value.forEachMember([&](std::string_view form, const JsonValue& formText) {
                const auto category = std::ranges::find(kCategoryNames, form);
                const std::optional<std::string_view> formValue = formText.asString();
                if (failure) {
                    return;
                }
                if (category == kCategoryNames.end() || !formValue) {
                    failure =
                        fail(ErrorCode::InvalidData, Module::Scene,
                             "'{}' has the plural form '{}' that is not text under zero, one, two, few, many "
                             "or other",
                             key, form)
                            .value();
                    return;
                }
                const usize index = static_cast<usize>(category - kCategoryNames.begin());
                entry.forms[index] = std::string(*formValue);
                entry.hasForm[index] = true;
            });
            if (!failure && !entry.hasForm[static_cast<usize>(PluralCategory::Other)]) {
                failure =
                    fail(ErrorCode::InvalidData, Module::Scene, "'{}' has plural forms but no \"other\"", key)
                        .value();
            }
        } else {
            failure =
                fail(ErrorCode::InvalidData, Module::Scene, "'{}' is text or an object of plural forms", key)
                    .value();
        }
        if (!failure) {
            table.entries.insert_or_assign(std::string(key), std::move(entry));
        }
    });
    if (failure) {
        return Unexpected(*failure);
    }
    m_tables.insert_or_assign(std::string(*language), std::move(table));
    ++m_revision;
    return {};
}

void Localizer::setLanguage(std::string_view code) {
    if (m_language != code) {
        m_language = std::string(code);
        ++m_revision;
    }
}

void Localizer::setFallback(std::string_view code) {
    if (m_fallback != code) {
        m_fallback = std::string(code);
        ++m_revision;
    }
}

std::vector<std::string> Localizer::languages() const {
    std::vector<std::string> codes;
    codes.reserve(m_tables.size());
    for (const auto& [code, table] : m_tables) {
        codes.push_back(code);
    }
    return codes;
}

bool Localizer::hasLanguage(std::string_view code) const {
    return m_tables.find(code) != m_tables.end();
}

const Localizer::Entry* Localizer::find(std::string_view language, std::string_view key) const {
    const auto table = m_tables.find(language);
    if (table == m_tables.end()) {
        return nullptr;
    }
    const auto entry = table->second.entries.find(key);
    return entry != table->second.entries.end() ? &entry->second : nullptr;
}

bool Localizer::has(std::string_view key) const {
    return find(m_language, key) != nullptr;
}

void Localizer::reportMissing(std::string_view language, std::string_view key) const {
    if (m_reported.insert(std::string(language) + '\n' + std::string(key)).second) {
        TESERRA_LOG_WARN(LogCategory::Scene, "The language '{}' has no text for '{}'", language, key);
    }
}

std::string Localizer::render(const Entry& entry, std::string_view language, const i64* count,
                              const Variables& arguments) const {
    const std::string* text = &entry.text;
    if (entry.plural) {
        const PluralCategory wanted =
            count != nullptr ? pluralCategory(language, *count) : PluralCategory::Other;
        const usize index = entry.hasForm[static_cast<usize>(wanted)]
                                ? static_cast<usize>(wanted)
                                : static_cast<usize>(PluralCategory::Other);
        text = &entry.forms[index];
    }
    if (count == nullptr) {
        return interpolate(*text, arguments);
    }
    Variables withCount = arguments;
    withCount.set("count", static_cast<i32>(std::clamp<i64>(*count, std::numeric_limits<i32>::min(),
                                                            std::numeric_limits<i32>::max())));
    return interpolate(*text, withCount);
}

std::string Localizer::translate(std::string_view key, const Variables& arguments) const {
    if (const Entry* entry = find(m_language, key)) {
        return render(*entry, m_language, nullptr, arguments);
    }
    reportMissing(m_language, key);
    if (!m_fallback.empty() && m_fallback != m_language) {
        if (const Entry* entry = find(m_fallback, key)) {
            return render(*entry, m_fallback, nullptr, arguments);
        }
    }
    return std::string(key);
}

std::string Localizer::translate(std::string_view key, i64 count, const Variables& arguments) const {
    if (const Entry* entry = find(m_language, key)) {
        return render(*entry, m_language, &count, arguments);
    }
    reportMissing(m_language, key);
    if (!m_fallback.empty() && m_fallback != m_language) {
        if (const Entry* entry = find(m_fallback, key)) {
            return render(*entry, m_fallback, &count, arguments);
        }
    }
    return std::string(key);
}

std::vector<std::string> Localizer::missingKeys(std::string_view language, std::string_view reference) const {
    std::vector<std::string> missing;
    const auto source = m_tables.find(reference);
    if (source == m_tables.end()) {
        return missing;
    }
    const auto target = m_tables.find(language);
    for (const auto& [key, entry] : source->second.entries) {
        if (target == m_tables.end() || target->second.entries.find(key) == target->second.entries.end()) {
            missing.push_back(key);
        }
    }
    return missing; // sorted, as the map is
}

} // namespace teserra::scene
