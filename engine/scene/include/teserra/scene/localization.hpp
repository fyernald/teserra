#pragma once

// Localization (docs/architecture/ecs.md#localization, #688, part of #594): the text of a game in several
// languages, picked by key. A language is a JSON table, a Localizer holds the tables and the language in use,
// and translate() gives the text of a key with `{name}` placeholders filled from a Variables and the plural
// form that a count calls for.
//
//   {"version": 1, "language": "fr", "strings": {
//       "menu.play": "Jouer",
//       "greeting": "Bonjour, {name} !",
//       "items": {"one": "{count} objet", "other": "{count} objets"}}}
//
//   Localizer text;
//   text.addLanguage(englishJson);
//   text.addLanguage(frenchJson);
//   text.setFallback("en");
//   text.setLanguage("fr");
//   text.translate("menu.play");                                  // "Jouer"
//   text.translate("greeting", args);                              // "Bonjour, Ada !"
//   text.translate("items", 3);                                    // "3 objets"
//
// A key that the language lacks falls back to the fallback language, then to the key itself, and is reported
// once in the log. missingKeys() lists what a language lacks against a reference, for a test that fails on an
// untranslated key. Needs the assets module (JSON). Main thread.

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/variables.hpp>

#include <array>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace teserra::scene {

/// The "version" a language file must have.
inline constexpr i64 kLocalizationFileVersion = 1;

/// The plural forms of a language, which a count selects among (the categories of the Unicode CLDR).
enum class PluralCategory : u8 {
    Zero,
    One,
    Two,
    Few,
    Many,
    Other
};

/// The text of a category as a file writes it: "zero", "one", "two", "few", "many" or "other".
[[nodiscard]] std::string_view pluralCategoryName(PluralCategory category) noexcept;

/// The form that `count` takes in `language` (a code such as "en", "fr" or "pt-BR": only the part before a
/// `-` or `_` counts, in any case). English and most European languages have one and other; French and
/// Portuguese call 0 and 1 one; Russian, Ukrainian and Belarusian have one, few and many; Polish one, few and
/// many; Czech and Slovak one, few and other; Arabic all six; Japanese, Chinese, Korean, Vietnamese, Thai,
/// Indonesian and Malay only other. An unknown language follows the English rule. The sign of `count` does
/// not matter.
[[nodiscard]] PluralCategory pluralCategory(std::string_view language, i64 count) noexcept;

/// A whole number with the grouping of the language: 1,234,567 in English, 1.234.567 in German, 1 234 567 in
/// French (a narrow no-break space) and Russian (a no-break space). A code is read by its part before `-` or
/// `_`; an unknown language follows English.
[[nodiscard]] std::string formatInteger(std::string_view language, i64 value);
/// A number with `decimals` places (0 to 15) with the grouping and the decimal separator of the language:
/// 1,234.50 in English, 1.234,50 in German, 1 234,50 in French. Rounded to the places; NaN and infinity read
/// "NaN" and "inf".
[[nodiscard]] std::string formatNumber(std::string_view language, f64 value, int decimals);
/// A list as a sentence in the language: "a", "a and b", "a, b, and c" in English; "a, b und c" in German;
/// "a, b et c" in French; "a、b、c" in Japanese. No items give an empty string.
[[nodiscard]] std::string formatList(std::string_view language, std::span<const std::string> items);
/// A numeric date in the order and with the separators of the language: 12/14/2026 in English, 14.12.2026 in
/// German, 14/12/2026 in French, 2026/12/14 in Japanese.
[[nodiscard]] std::string formatDate(std::string_view language, i32 year, u32 month, u32 day);
/// A time of day: 3:05 PM in English, 15:05 in most other languages. `hour` is 0 to 23.
[[nodiscard]] std::string formatTime(std::string_view language, u32 hour, u32 minute);

/// The texts of a game in each language it has, with the language in use and the one a missing key falls back
/// to.
class Localizer { // NOLINT(bugprone-exception-escape): the implicit move of the maps may allocate
public:
    /// Reads a language table and adds it, replacing a table of the same language. Errors, naming the key:
    /// not a JSON object of version 1 with a "language" and "strings", a string that is not text or a plural
    /// object, a plural form that is not a category, a plural object without "other".
    [[nodiscard]] Result<void> addLanguage(std::string_view json);

    /// The language in use (any code, even one without a table: every key then falls back).
    void setLanguage(std::string_view code);
    /// The language a missing key is looked up in next.
    void setFallback(std::string_view code);
    /// The language in use.
    [[nodiscard]] const std::string& language() const noexcept { return m_language; }
    /// The language a missing key is looked up in next.
    [[nodiscard]] const std::string& fallback() const noexcept { return m_fallback; }
    /// The codes of the languages that have a table, sorted.
    [[nodiscard]] std::vector<std::string> languages() const;
    /// Whether the language has a table.
    [[nodiscard]] bool hasLanguage(std::string_view code) const;
    /// Changes whenever the language, the fallback or a table changes: things that show text refresh when it
    /// does.
    [[nodiscard]] u32 revision() const noexcept { return m_revision; }

    /// The text of `key` in the language in use, with the `{name}` of `arguments` put in. A key that the
    /// language lacks is looked up in the fallback and then is returned as it is.
    [[nodiscard]] std::string translate(std::string_view key, const Variables& arguments = {}) const;
    /// The same for a key with plural forms: the form that `count` takes in the language, with `{count}` set.
    /// A form that the entry lacks is its "other"; a key that is plain text ignores the count.
    [[nodiscard]] std::string translate(std::string_view key, i64 count,
                                        const Variables& arguments = {}) const;
    /// Whether the language in use has `key` (not counting the fallback).
    [[nodiscard]] bool has(std::string_view key) const;

    /// The formatting functions above, in the language in use.
    [[nodiscard]] std::string formatInteger(i64 value) const {
        return scene::formatInteger(m_language, value);
    }
    /// A number with `decimals` places, in the language in use.
    [[nodiscard]] std::string formatNumber(f64 value, int decimals) const {
        return scene::formatNumber(m_language, value, decimals);
    }
    /// A list as a sentence, in the language in use.
    [[nodiscard]] std::string formatList(std::span<const std::string> items) const {
        return scene::formatList(m_language, items);
    }
    /// A numeric date, in the language in use.
    [[nodiscard]] std::string formatDate(i32 year, u32 month, u32 day) const {
        return scene::formatDate(m_language, year, month, day);
    }
    /// A time of day, in the language in use.
    [[nodiscard]] std::string formatTime(u32 hour, u32 minute) const {
        return scene::formatTime(m_language, hour, minute);
    }

    /// The keys of `reference` that `language` lacks, sorted: empty when it is complete. Both must have a
    /// table; a language without one lacks every key.
    [[nodiscard]] std::vector<std::string> missingKeys(std::string_view language,
                                                       std::string_view reference) const;

    /// The keys of `language`, sorted: empty without a table. For tools that check a table.
    [[nodiscard]] std::vector<std::string> keys(std::string_view language) const;
    /// The texts of `key` in `language` as its table has them, without a fallback and with their
    /// placeholders: one, or each plural form there is. Empty when the language lacks the key. They stay
    /// valid until the table changes.
    [[nodiscard]] std::vector<std::string_view> texts(std::string_view language, std::string_view key) const;

private:
    struct Entry {
        std::string text;
        std::array<std::string, 6> forms;
        std::array<bool, 6> hasForm{};
        bool plural = false;
    };
    struct Table { // NOLINT(bugprone-exception-escape): the implicit move of the map may allocate
        std::map<std::string, Entry, std::less<>> entries;
    };

    [[nodiscard]] const Entry* find(std::string_view language, std::string_view key) const;
    [[nodiscard]] std::string render(const Entry& entry, std::string_view language, const i64* count,
                                     const Variables& arguments) const;
    void reportMissing(std::string_view language, std::string_view key) const;

    std::map<std::string, Table, std::less<>> m_tables;
    std::string m_language;
    std::string m_fallback;
    u32 m_revision = 0;
    mutable std::set<std::string> m_reported;
};

} // namespace teserra::scene
