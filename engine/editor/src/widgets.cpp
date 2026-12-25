#include "widgets.hpp"

namespace teserra::editor::detail {

bool inputText(const char* label, std::string& text, const char* hint, ImGuiInputTextFlags flags) {
    // ImGui writes into the string's buffer and asks for more room through the callback.
    const auto resize = [](ImGuiInputTextCallbackData* data) {
        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
            auto* edited = static_cast<std::string*>(data->UserData);
            edited->resize(static_cast<std::string::size_type>(data->BufTextLen));
            data->Buf = edited->data();
        }
        return 0;
    };
    flags |= ImGuiInputTextFlags_CallbackResize;
    const usize capacity = text.capacity() + 1;
    return hint != nullptr
               ? ImGui::InputTextWithHint(label, hint, text.data(), capacity, flags, resize, &text)
               : ImGui::InputText(label, text.data(), capacity, flags, resize, &text);
}

} // namespace teserra::editor::detail
