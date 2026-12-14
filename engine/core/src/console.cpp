#include <teserra/core/console.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace teserra {

namespace detail {

namespace {

template <class T>
bool parseNumber(std::string_view text, T& value) {
    T parsed{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return false;
    }
    value = parsed;
    return true;
}

} // namespace

bool parseConsoleArgument(std::string_view text, i32& value) {
    return parseNumber(text, value);
}

bool parseConsoleArgument(std::string_view text, u32& value) {
    return parseNumber(text, value);
}

bool parseConsoleArgument(std::string_view text, f32& value) {
    f32 parsed = 0.0F;
    if (!parseNumber(text, parsed) || !std::isfinite(parsed)) {
        return false;
    }
    value = parsed;
    return true;
}

bool parseConsoleArgument(std::string_view text, bool& value) {
    std::string lower(text);
    std::ranges::transform(lower, lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "1" || lower == "true" || lower == "on" || lower == "yes") {
        value = true;
        return true;
    }
    if (lower == "0" || lower == "false" || lower == "off" || lower == "no") {
        value = false;
        return true;
    }
    return false;
}

bool parseConsoleArgument(std::string_view text, std::string& value) {
    value = text;
    return true;
}

bool parseConsoleArgument(std::string_view text, std::string_view& value) {
    value = text;
    return true;
}

} // namespace detail

namespace {

bool isSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// Splits `line` into words. A line that is empty or a comment gives no words. Returns false with `error` for
// a quote that is never closed.
bool splitWords(std::string_view line, std::vector<std::string>& words, std::string& error) {
    usize at = 0;
    while (at < line.size() && isSpace(line[at])) {
        ++at;
    }
    if (at == line.size() || line[at] == '#' || line.substr(at, 2) == "//") {
        return true;
    }
    std::string word;
    bool inWord = false;
    bool quoted = false;
    for (; at < line.size(); ++at) {
        const char c = line[at];
        if (quoted) {
            if (c == '\\' && at + 1 < line.size() && (line[at + 1] == '"' || line[at + 1] == '\\')) {
                word += line[++at];
            } else if (c == '"') {
                quoted = false;
            } else {
                word += c;
            }
        } else if (c == '"') {
            quoted = true;
            inWord = true;
        } else if (isSpace(c)) {
            if (inWord) {
                words.push_back(std::move(word));
                word.clear();
                inWord = false;
            }
        } else {
            word += c;
            inWord = true;
        }
    }
    if (quoted) {
        error = "a quote is not closed";
        return false;
    }
    if (inWord) {
        words.push_back(std::move(word));
    }
    return true;
}

} // namespace

Console::Console() {
    addHandler("help", "explains a command or a variable", "usage: help [name]", {},
               [this](std::span<const std::string> words) -> ConsoleResult {
                   if (words.empty()) {
                       return {
                           .ok = true,
                           .output =
                               "Type 'list' to see every command and variable, 'help <name>' to learn one."};
                   }
                   if (words.size() > 1) {
                       return {.ok = false, .output = "usage: help [name]"};
                   }
                   const auto found = m_entries.find(words[0]);
                   if (found == m_entries.end()) {
                       return {.ok = false, .output = std::format("unknown command '{}'", words[0])};
                   }
                   const Entry& entry = found->second;
                   if (const auto* command = std::get_if<Command>(&entry.what)) {
                       return {.ok = true, .output = std::format("{} - {}", command->usage, entry.help)};
                   }
                   return {.ok = true,
                           .output = std::format("{} = {} - {}", words[0],
                                                 formatValue(std::get<Variable>(entry.what)), entry.help)};
               });
    addHandler("list", "lists the commands and variables", "usage: list [prefix]", {},
               [this](std::span<const std::string> words) -> ConsoleResult {
                   if (words.size() > 1) {
                       return {.ok = false, .output = "usage: list [prefix]"};
                   }
                   std::string output;
                   for (const std::string& name : complete(words.empty() ? std::string_view{} : words[0])) {
                       if (!output.empty()) {
                           output += '\n';
                       }
                       output += std::format("{} - {}", name, m_entries.find(name)->second.help);
                   }
                   return {.ok = true, .output = std::move(output)};
               });
    addHandler("set", "sets a variable", "usage: set <name> <value>", {},
               [this](std::span<const std::string> words) -> ConsoleResult {
                   if (words.size() != 2) {
                       return {.ok = false, .output = "usage: set <name> <value>"};
                   }
                   if (!isVariable(words[0])) {
                       return {.ok = false, .output = std::format("'{}' is not a variable", words[0])};
                   }
                   return invoke(words[0], words.subspan(1));
               });
    addHandler("get", "prints a variable", "usage: get <name>", {},
               [this](std::span<const std::string> words) -> ConsoleResult {
                   if (words.size() != 1) {
                       return {.ok = false, .output = "usage: get <name>"};
                   }
                   if (!isVariable(words[0])) {
                       return {.ok = false, .output = std::format("'{}' is not a variable", words[0])};
                   }
                   return invoke(words[0], {});
               });
}

void Console::addEntry(std::string name, Entry entry) {
    TESERRA_ASSERT(!name.empty() && std::ranges::none_of(name, isSpace),
                   "'{}' is not a name a console accepts", name);
    TESERRA_ASSERT(!has(name), "The console has '{}' already", name);
    m_entries.emplace(std::move(name), std::move(entry));
}

void Console::addHandler(std::string name, std::string help, std::string usage, ConsoleFlags flags,
                         Handler handler) {
    addEntry(std::move(name), {.help = std::move(help),
                               .flags = flags,
                               .what = Command{.handler = std::move(handler), .usage = std::move(usage)}});
}

void Console::addVariable(std::string name, std::string help, bool& value, ConsoleFlags flags) {
    addEntry(std::move(name), {.help = std::move(help), .flags = flags, .what = Variable{.value = &value}});
}

void Console::addVariable(std::string name, std::string help, std::string& value, ConsoleFlags flags) {
    addEntry(std::move(name), {.help = std::move(help), .flags = flags, .what = Variable{.value = &value}});
}

void Console::addVariable(std::string name, std::string help, i32& value, i32 min, i32 max,
                          ConsoleFlags flags) {
    TESERRA_ASSERT(min <= max, "The range of '{}' is empty", name);
    addEntry(std::move(name),
             {.help = std::move(help),
              .flags = flags,
              .what = Variable{.value = &value, .min = static_cast<f32>(min), .max = static_cast<f32>(max)}});
}

void Console::addVariable(std::string name, std::string help, f32& value, f32 min, f32 max,
                          ConsoleFlags flags) {
    TESERRA_ASSERT(min <= max, "The range of '{}' is empty", name);
    addEntry(
        std::move(name),
        {.help = std::move(help), .flags = flags, .what = Variable{.value = &value, .min = min, .max = max}});
}

std::string Console::formatValue(const Variable& variable) {
    return std::visit(
        [](auto* value) -> std::string {
            using T = std::remove_pointer_t<decltype(value)>;
            if constexpr (std::is_same_v<T, std::string>) {
                return *value;
            } else {
                return std::format("{}", *value);
            }
        },
        variable.value);
}

ConsoleResult Console::runVariable(const std::string& name, const Entry& entry, const Variable& variable,
                                   std::span<const std::string> words) const {
    if (words.empty()) {
        return {.ok = true, .output = std::format("{} = {}", name, formatValue(variable))};
    }
    if (words.size() > 1) {
        return {.ok = false, .output = std::format("usage: {} [value]", name)};
    }
    if (entry.flags.readOnly) {
        return {.ok = false, .output = std::format("'{}' is read-only", name)};
    }
    const std::string& text = words[0];
    const bool parsed = std::visit(
        [&](auto* value) {
            using T = std::remove_pointer_t<decltype(value)>;
            T next{};
            if (!detail::parseConsoleArgument(text, next)) {
                return false;
            }
            if constexpr (std::is_same_v<T, i32>) {
                next = std::clamp(next, static_cast<i32>(variable.min), static_cast<i32>(variable.max));
            } else if constexpr (std::is_same_v<T, f32>) {
                next = std::clamp(next, variable.min, variable.max);
            }
            *value = std::move(next);
            return true;
        },
        variable.value);
    if (!parsed) {
        return {.ok = false, .output = std::format("'{}' is not a value of '{}'", text, name)};
    }
    return {.ok = true, .output = std::format("{} = {}", name, formatValue(variable))};
}

ConsoleResult Console::invoke(const std::string& name, std::span<const std::string> arguments) {
    const auto found = m_entries.find(name);
    if (found == m_entries.end()) {
        return {.ok = false, .output = std::format("unknown command '{}'; type 'list' to see them", name)};
    }
    const Entry& entry = found->second;
    if (entry.flags.cheat && !m_cheats) {
        return {.ok = false, .output = std::format("'{}' is a cheat; cheats are off", name)};
    }
    if (const auto* command = std::get_if<Command>(&entry.what)) {
        return command->handler(arguments);
    }
    return runVariable(name, entry, std::get<Variable>(entry.what), arguments);
}

bool Console::isVariable(std::string_view name) const {
    const auto found = m_entries.find(name);
    return found != m_entries.end() && std::holds_alternative<Variable>(found->second.what);
}

ConsoleResult Console::execute(std::string_view line) {
    std::vector<std::string> words;
    std::string error;
    if (!splitWords(line, words, error)) {
        return {.ok = false, .output = std::move(error)};
    }
    if (words.empty()) {
        return {};
    }
    return invoke(words.front(), std::span<const std::string>(words).subspan(1));
}

ConsoleResult Console::executeScript(std::string_view text) {
    ConsoleResult result;
    usize lineNumber = 0;
    while (!text.empty()) {
        ++lineNumber;
        const usize end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ConsoleResult one = execute(line);
        if (!one.ok) {
            result.ok = false;
            one.output = std::format("line {}: {}", lineNumber, one.output);
        }
        if (!one.output.empty()) {
            if (!result.output.empty()) {
                result.output += '\n';
            }
            result.output += one.output;
        }
    }
    return result;
}

std::string Console::savedVariablesScript() const {
    std::string script;
    for (const auto& [name, entry] : m_entries) { // sorted, as the map is
        const Variable* variable = std::get_if<Variable>(&entry.what);
        if (variable == nullptr || !entry.flags.saved || entry.flags.cheat) {
            continue;
        }
        script += name;
        script += " \"";
        for (const char c : formatValue(*variable)) {
            if (c == '"' || c == '\\') {
                script += '\\';
            }
            script += c;
        }
        script += "\"\n";
    }
    return script;
}

std::vector<std::string> Console::undocumented() const {
    std::vector<std::string> names;
    for (const auto& [name, entry] : m_entries) {
        if (entry.help.empty()) {
            names.push_back(name);
        }
    }
    return names;
}

std::vector<std::string> Console::complete(std::string_view prefix) const {
    std::vector<std::string> names;
    for (auto it = m_entries.lower_bound(prefix); it != m_entries.end() && it->first.starts_with(prefix);
         ++it) {
        if (!it->second.flags.cheat || m_cheats) {
            names.push_back(it->first);
        }
    }
    return names;
}

void Console::setArgumentValues(std::string_view name, usize index, std::vector<std::string> values) {
    const auto found = m_entries.find(name);
    TESERRA_ASSERT(found != m_entries.end(),
                   "setArgumentValues() names '{}', which is not a command or variable", name);
    if (found == m_entries.end()) {
        return;
    }
    std::vector<std::vector<std::string>>& all = found->second.argumentValues;
    if (all.size() <= index) {
        all.resize(index + 1);
    }
    all[index] = std::move(values);
}

std::vector<std::string> Console::completeArguments(std::span<const std::string> words) const {
    std::vector<std::string> matches;
    if (words.size() < 2) {
        return matches;
    }
    const std::string& name = words.front();
    const usize index = words.size() - 2; // the argument being typed
    const std::string& prefix = words.back();
    const auto add = [&](const std::string& value) {
        if (value.starts_with(prefix)) {
            matches.push_back(value);
        }
    };
    const auto addNames = [&] {
        for (const std::string& entry : complete(prefix)) {
            matches.push_back(entry);
        }
    };
    const auto addBooleans = [&] {
        for (const char* value : {"false", "off", "on", "true"}) {
            add(value);
        }
    };
    if (name == "help" || name == "get") {
        if (index == 0) {
            addNames();
        }
    } else if (name == "set") {
        if (index == 0) {
            addNames();
        } else if (index == 1 && words.size() >= 3) {
            const auto variable = m_entries.find(words[1]);
            if (variable != m_entries.end() && std::holds_alternative<Variable>(variable->second.what) &&
                std::holds_alternative<bool*>(std::get<Variable>(variable->second.what).value)) {
                addBooleans();
            }
        }
    } else if (const auto found = m_entries.find(name);
               found != m_entries.end() && (!found->second.flags.cheat || m_cheats)) {
        const Entry& entry = found->second;
        if (index < entry.argumentValues.size()) {
            for (const std::string& value : entry.argumentValues[index]) {
                add(value);
            }
        }
        if (index == 0 && std::holds_alternative<Variable>(entry.what) &&
            std::holds_alternative<bool*>(std::get<Variable>(entry.what).value)) {
            addBooleans();
        }
    }
    std::ranges::sort(matches);
    matches.erase(std::unique(matches.begin(), matches.end()), matches.end());
    return matches;
}

std::string Console::commonPrefix(std::span<const std::string> names) {
    if (names.empty()) {
        return {};
    }
    std::string prefix = names.front();
    for (const std::string& name : names.subspan(1)) {
        usize length = 0;
        while (length < prefix.size() && length < name.size() && prefix[length] == name[length]) {
            ++length;
        }
        prefix.resize(length);
    }
    return prefix;
}

bool Console::has(std::string_view name) const {
    return m_entries.find(name) != m_entries.end();
}

std::string_view Console::help(std::string_view name) const {
    const auto found = m_entries.find(name);
    return found == m_entries.end() ? std::string_view{} : std::string_view{found->second.help};
}

std::string Console::valueOf(std::string_view name) const {
    const auto found = m_entries.find(name);
    if (found == m_entries.end()) {
        return {};
    }
    const auto* variable = std::get_if<Variable>(&found->second.what);
    return variable != nullptr ? formatValue(*variable) : std::string{};
}

} // namespace teserra
