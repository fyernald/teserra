#include <teserra/debug_ui/console_window.hpp>

#include <imgui.h>

#include <algorithm>
#include <cstring>

namespace teserra::debugui {

void ConsoleHistory::push(std::string_view line) {
    stopWalking();
    if (line.empty() || (!m_lines.empty() && m_lines.back() == line)) {
        return;
    }
    m_lines.emplace_back(line);
    if (m_lines.size() > kCapacity) {
        m_lines.pop_front();
    }
}

std::optional<std::string> ConsoleHistory::previous(std::string_view current) {
    if (m_lines.empty()) {
        return std::nullopt;
    }
    if (!m_position) {
        m_draft = current;
        m_position = m_lines.size() - 1;
    } else if (*m_position > 0) {
        --*m_position;
    } else {
        return std::nullopt;
    }
    return m_lines[*m_position];
}

std::optional<std::string> ConsoleHistory::next() {
    if (!m_position) {
        return std::nullopt;
    }
    if (*m_position + 1 < m_lines.size()) {
        ++*m_position;
        return m_lines[*m_position];
    }
    m_position.reset();
    return m_draft;
}

void ConsoleHistory::stopWalking() noexcept {
    m_position.reset();
    m_draft.clear();
}

ConsoleCompletion completeConsoleInput(const Console& console, std::string_view input) {
    ConsoleCompletion completion{.text = std::string(input), .candidates = {}};
    if (input.find(' ') != std::string_view::npos) {
        // After the name: the word being typed completes to the values the console knows for that argument.
        std::vector<std::string> words;
        usize start = 0;
        while (start <= input.size()) {
            const usize end = input.find(' ', start);
            words.emplace_back(
                input.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
            if (end == std::string_view::npos) {
                break;
            }
            start = end + 1;
        }
        const std::string partial = words.back();
        std::vector<std::string> values = console.completeArguments(words);
        if (values.empty()) {
            return completion;
        }
        const std::string before(input.substr(0, input.size() - partial.size()));
        if (values.size() == 1) {
            completion.text = before + values.front() + ' ';
            return completion;
        }
        completion.text = before + Console::commonPrefix(values);
        completion.candidates = std::move(values);
        return completion;
    }
    std::vector<std::string> matches = console.complete(input);
    if (matches.empty()) {
        return completion;
    }
    if (matches.size() == 1) {
        completion.text = matches.front() + ' ';
        return completion;
    }
    completion.text = Console::commonPrefix(matches);
    completion.candidates = std::move(matches);
    return completion;
}

void ConsoleWindow::print(std::string_view text, bool ok) {
    while (!text.empty()) {
        const usize end = text.find('\n');
        m_lines.push_back({.text = std::string(text.substr(0, end)), .ok = ok});
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
    }
    while (m_lines.size() > kMaxLines) {
        m_lines.pop_front();
    }
    m_scrollToEnd = true;
}

ConsoleResult ConsoleWindow::run(Console& console, std::string_view line) {
    print("> " + std::string(line));
    ConsoleResult result = console.execute(line);
    if (!result.output.empty()) {
        print(result.output, result.ok);
    }
    m_history.push(line);
    return result;
}

namespace {

struct InputContext {
    ConsoleWindow* window;
    Console* console;
};

int onInputEvent(ImGuiInputTextCallbackData* data) {
    auto* context = static_cast<InputContext*>(data->UserData);
    const auto replaceText = [data](const std::string& text) {
        data->DeleteChars(0, data->BufTextLen);
        data->InsertChars(0, text.c_str());
    };
    if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
        const ConsoleCompletion completion = completeConsoleInput(
            *context->console, std::string_view(data->Buf, static_cast<usize>(data->BufTextLen)));
        if (!completion.candidates.empty()) {
            std::string names;
            for (const std::string& name : completion.candidates) {
                names += name + "  ";
            }
            context->window->print(names);
        }
        replaceText(completion.text);
    } else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory) {
        ConsoleHistory& history = context->window->history();
        const std::optional<std::string> line =
            data->EventKey == ImGuiKey_UpArrow
                ? history.previous(std::string_view(data->Buf, static_cast<usize>(data->BufTextLen)))
                : history.next();
        if (line) {
            replaceText(*line);
        }
    }
    return 0;
}

} // namespace

void ConsoleWindow::draw(Console& console) {
    const f32 footer = ImGui::GetStyle().ItemSpacing.y + ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginChild("console_scrollback", ImVec2(0.0F, -footer), ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar)) {
        for (const ConsoleLine& line : m_lines) {
            if (line.ok) {
                ImGui::TextUnformatted(line.text.c_str());
            } else {
                ImGui::TextColored(ImVec4(1.0F, 0.4F, 0.4F, 1.0F), "%s", line.text.c_str());
            }
        }
        if (m_scrollToEnd) {
            ImGui::SetScrollHereY(1.0F);
            m_scrollToEnd = false;
        }
    }
    ImGui::EndChild();
    ImGui::Separator();

    InputContext context{.window = this, .console = &console};
    constexpr ImGuiInputTextFlags kFlags = ImGuiInputTextFlags_EnterReturnsTrue |
                                           ImGuiInputTextFlags_CallbackCompletion |
                                           ImGuiInputTextFlags_CallbackHistory;
    ImGui::SetNextItemWidth(-1.0F);
    if (m_focusInput) {
        ImGui::SetKeyboardFocusHere();
        m_focusInput = false;
    }
    if (ImGui::InputText("##console_input", m_input.data(), m_input.size(), kFlags, &onInputEvent,
                         &context)) {
        const std::string line(m_input.data());
        m_input[0] = '\0';
        if (!line.empty()) {
            static_cast<void>(run(console, line));
        }
        m_focusInput = true;
    }
}

} // namespace teserra::debugui
