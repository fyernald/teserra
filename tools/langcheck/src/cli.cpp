#include "cli.hpp"

#include <teserra/core/result.hpp>
#include <teserra/core/types.hpp>
#include <teserra/scene/localization.hpp>
#include <teserra/scene/text_markup.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <ostream>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace teserra::langcheck {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kUsage = "usage: teserra_langcheck --reference <language> [--allow-missing "
                                    "<language>:<key>]... <table.tlang>...\n";

/// A key that a language may lack: (language, key).
using Allowance = std::pair<std::string, std::string>;

fs::path pathFromArgument(std::string_view argument) {
    return {std::u8string(reinterpret_cast<const char8_t*>(argument.data()), argument.size())};
}

std::string pathText(const fs::path& path) {
    const std::u8string text = path.u8string();
    return {reinterpret_cast<const char*>(text.data()), text.size()};
}

std::optional<std::string> readFile(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

/// "<language>:<key>" split at its first colon; nothing when either side is empty.
std::optional<Allowance> parseAllowance(std::string_view text) {
    const usize colon = text.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 == text.size()) {
        return std::nullopt;
    }
    return Allowance{std::string(text.substr(0, colon)), std::string(text.substr(colon + 1))};
}

struct Options {
    std::string_view reference;
    std::set<Allowance> allowed;
    std::vector<fs::path> files;
};

/// Reads the command line into `options`. Gives the exit code when the tool stops here (help, bad arguments).
std::optional<int> parseArguments(std::span<const std::string_view> args, std::ostream& out,
                                  std::ostream& err, Options& options) {
    for (usize i = 0; i < args.size(); ++i) {
        const std::string_view arg = args[i];
        if (arg == "-h" || arg == "--help") {
            out << kUsage;
            return kExitSuccess;
        }
        if (arg == "--reference" || arg == "--allow-missing") {
            if (i + 1 == args.size() || args[i + 1].empty()) {
                err << "teserra_langcheck: " << arg << " needs a value\n" << kUsage;
                return kExitUsageError;
            }
            const std::string_view value = args[++i];
            if (arg == "--reference") {
                options.reference = value;
                continue;
            }
            std::optional<Allowance> allowance = parseAllowance(value);
            if (!allowance) {
                err << "teserra_langcheck: --allow-missing needs <language>:<key>, not '" << value << "'\n";
                return kExitUsageError;
            }
            options.allowed.insert(std::move(*allowance));
        } else if (!arg.empty() && arg.front() != '-') {
            options.files.push_back(pathFromArgument(arg));
        } else {
            err << "teserra_langcheck: unexpected argument '" << arg << "'\n" << kUsage;
            return kExitUsageError;
        }
    }
    if (options.reference.empty() || options.files.empty()) {
        err << "teserra_langcheck: needs --reference <language> and at least one table\n" << kUsage;
        return kExitUsageError;
    }
    return std::nullopt;
}

/// The tables that read, and the file of each language.
struct Tables {
    scene::Localizer localizer;
    std::map<std::string, fs::path, std::less<>> fileOf;
    bool allRead = true; ///< no table failed to read or repeated a language
};

/// Reads every table, reporting one that does not read or repeats a language. Nothing when a file cannot be
/// opened at all, which is a usage error.
std::optional<Tables> readTables(std::span<const fs::path> files, std::ostream& err) {
    Tables tables;
    for (const fs::path& path : files) {
        const std::optional<std::string> json = readFile(path);
        if (!json) {
            err << pathText(path) << ": error: cannot read the table\n";
            return std::nullopt;
        }
        // Read alone first, to learn its language, so that a second table of the same language is reported
        // instead of silently replacing the first.
        scene::Localizer alone;
        if (const Result<void> read = alone.addLanguage(*json); !read) {
            err << pathText(path) << ": error: " << read.error().message << '\n';
            tables.allRead = false;
            continue;
        }
        const std::string language = alone.languages().front();
        if (const auto [first, inserted] = tables.fileOf.try_emplace(language, path); !inserted) {
            err << pathText(path) << ": error: '" << language << "' is also the language of "
                << pathText(first->second) << '\n';
            tables.allRead = false;
            continue;
        }
        (void)tables.localizer.addLanguage(*json); // read above
    }
    return tables;
}

/// Reports each key of the reference that a language lacks and `allowed` does not name, and takes the
/// allowances that applied out of `allowed`. Whether no key was reported.
bool reportMissingKeys(const Tables& tables, std::string_view reference, std::set<Allowance>& allowed,
                       std::ostream& err) {
    bool complete = true;
    for (const auto& [language, path] : tables.fileOf) {
        if (language == reference) {
            continue;
        }
        for (const std::string& key : tables.localizer.missingKeys(language, reference)) {
            if (allowed.erase(Allowance{language, key}) == 0) {
                err << pathText(path) << ": error: '" << language << "' lacks the key '" << key
                    << "' of the reference language '" << reference << "'\n";
                complete = false;
            }
        }
    }
    return complete;
}

/// The markup of a key's texts, its plural forms together.
struct Markup { // NOLINT(bugprone-exception-escape): the implicit move of the sets may allocate
    std::set<std::string_view> tags; ///< the opening ones, without their brackets
    std::set<std::string> invalid;   ///< as written
    bool leftOpen = false;           ///< a text ends inside a tag
};

Markup markupOf(const std::vector<std::string_view>& texts) {
    Markup markup;
    scene::MarkupResult parsed;
    std::vector<std::string_view> tags;
    for (const std::string_view text : texts) {
        scene::parseMarkup(text, parsed);
        for (const scene::MarkupError& error : parsed.errors) {
            markup.invalid.emplace(text.substr(error.begin, error.end - error.begin));
        }
        scene::markupTags(text, tags);
        usize depth = 0;
        for (const std::string_view tag : tags) {
            if (tag.starts_with('/')) {
                --depth; // a closing tag without its opening one is not valid
            } else {
                ++depth;
                markup.tags.insert(tag);
            }
        }
        markup.leftOpen = markup.leftOpen || depth > 0;
    }
    return markup;
}

/// Reports what is wrong with the markup of a translation, `found`, against that of the reference, `wanted`,
/// one line each. Whether nothing was.
bool reportMarkupOfKey(const Markup& wanted, const Markup& found, const std::string& where,
                       std::ostream& err) {
    for (const std::string& tag : found.invalid) {
        err << where << " has '" << tag << "', which is not a valid tag ('[[' shows a bracket)\n";
    }
    if (!found.invalid.empty()) {
        return false; // most likely one of the tags that would be reported as missing
    }
    bool same = true;
    for (const std::string_view tag : wanted.tags) {
        if (!found.tags.contains(tag)) {
            err << where << " lacks the tag '[" << tag << "]' of the reference language\n";
            same = false;
        }
    }
    for (const std::string_view tag : found.tags) {
        if (!wanted.tags.contains(tag)) {
            err << where << " has the tag '[" << tag << "]', which the reference language does not have\n";
            same = false;
        }
    }
    if (found.leftOpen && !wanted.leftOpen) {
        err << where << " does not close a tag\n";
        same = false;
    }
    return same;
}

/// Checks the texts whose reference has markup, in every language. Whether no problem was reported.
bool reportMarkup(const Tables& tables, std::string_view reference, std::ostream& err) {
    bool valid = true;
    for (const std::string& key : tables.localizer.keys(reference)) {
        const Markup wanted = markupOf(tables.localizer.texts(reference, key));
        if (wanted.tags.empty()) {
            continue;
        }
        for (const auto& [language, path] : tables.fileOf) {
            const std::vector<std::string_view> texts = tables.localizer.texts(language, key);
            if (texts.empty()) {
                continue; // a missing key, reported as one
            }
            const std::string where = std::format("{}: error: '{}' in '{}'", pathText(path), key, language);
            valid = reportMarkupOfKey(wanted, markupOf(texts), where, err) && valid;
        }
    }
    return valid;
}

} // namespace

int run(std::span<const std::string_view> args, std::ostream& out, std::ostream& err) {
    Options options;
    if (const std::optional<int> stop = parseArguments(args, out, err, options)) {
        return *stop;
    }
    const std::optional<Tables> tables = readTables(options.files, err);
    if (!tables) {
        return kExitUsageError;
    }
    if (!tables->fileOf.contains(options.reference)) {
        if (!tables->allRead) {
            return kExitIncomplete; // the reference may be the table that did not read
        }
        err << "teserra_langcheck: no table is the reference language '" << options.reference << "'\n";
        return kExitUsageError;
    }

    const bool complete = reportMissingKeys(*tables, options.reference, options.allowed, err);
    const bool markupValid = reportMarkup(*tables, options.reference, err);
    // What is left was allowed to be missing but is not, or names a language without a table. Only said when
    // every table read: a table that did not read lacks nothing yet.
    if (tables->allRead) {
        for (const auto& [language, key] : options.allowed) {
            err << "teserra_langcheck: warning: --allow-missing " << language << ':' << key
                << " no longer applies: remove it\n";
        }
    }
    return complete && markupValid && tables->allRead ? kExitSuccess : kExitIncomplete;
}

} // namespace teserra::langcheck
