#include <teserra/debug_ui/audio_window.hpp>

#include <imgui.h>

#include <algorithm>
#include <format>
#include <string>

namespace teserra::debugui {

namespace {

constexpr std::array<audio::Bus, audio::kBusCount> kBuses = {audio::Bus::Master, audio::Bus::Music,
                                                             audio::Bus::Effects};

} // namespace

u32 voicesOnBus(const std::vector<audio::VoiceInfo>& voices, audio::Bus bus) noexcept {
    return static_cast<u32>(
        std::ranges::count_if(voices, [bus](const audio::VoiceInfo& voice) { return voice.bus == bus; }));
}

void AudioWindow::draw(audio::AudioEngine& engine) {
    m_voices = engine.voices();
    ImGui::Text("%s output, %u Hz, %u channels, %zu of %u voices",
                engine.output() == audio::Output::Device ? "Device" : "Offline", engine.sampleRate(),
                engine.channels(), m_voices.size(), engine.maxVoices());

    if (ImGui::BeginTable("buses", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Bus");
        ImGui::TableSetupColumn("Volume");
        ImGui::TableSetupColumn("Mute");
        ImGui::TableSetupColumn("Voices");
        ImGui::TableHeadersRow();
        for (const audio::Bus bus : kBuses) {
            ImGui::PushID(static_cast<int>(bus));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const std::string_view name = audio::busName(bus);
            ImGui::TextUnformatted(name.data(), name.data() + name.size());
            ImGui::TableNextColumn();
            f32 volume = engine.busVolume(bus);
            ImGui::SetNextItemWidth(-1.0F);
            if (ImGui::SliderFloat("##volume", &volume, 0.0F, 1.0F, "%.2f")) {
                engine.setBusVolume(bus, volume);
            }
            ImGui::TableNextColumn();
            bool muted = engine.isBusMuted(bus);
            if (ImGui::Checkbox("##mute", &muted)) {
                engine.setBusMuted(bus, muted);
            }
            ImGui::TableNextColumn();
            if (bus == audio::Bus::Master) {
                ImGui::Text("%zu", m_voices.size()); // everything passes through Master
            } else {
                ImGui::Text("%u", voicesOnBus(m_voices, bus));
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (m_voices.empty()) {
        ImGui::TextDisabled("No voice is playing.");
        return;
    }
    if (!ImGui::BeginTable("voices", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
        return;
    }
    ImGui::TableSetupColumn("Bus");
    ImGui::TableSetupColumn("Volume");
    ImGui::TableSetupColumn("Pitch");
    ImGui::TableSetupColumn("Priority");
    ImGui::TableSetupColumn("Flags");
    ImGui::TableSetupColumn("Played");
    ImGui::TableHeadersRow();
    for (const audio::VoiceInfo& voice : m_voices) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const std::string_view name = audio::busName(voice.bus);
        ImGui::TextUnformatted(name.data(), name.data() + name.size());
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", static_cast<double>(voice.volume));
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", static_cast<double>(voice.pitch));
        ImGui::TableNextColumn();
        ImGui::Text("%u", static_cast<unsigned>(voice.priority));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(voice.loop && voice.spatial ? "loop, 3D"
                               : voice.loop                ? "loop"
                               : voice.spatial             ? "3D"
                                                           : "");
        ImGui::TableNextColumn();
        if (voice.length > 0.0F) {
            ImGui::ProgressBar(std::clamp(voice.seconds / voice.length, 0.0F, 1.0F), {-1.0F, 0.0F},
                               std::format("{:.1f} / {:.1f} s", static_cast<double>(voice.seconds),
                                           static_cast<double>(voice.length))
                                   .c_str());
        } else {
            ImGui::Text("%.1f s", static_cast<double>(voice.seconds));
        }
    }
    ImGui::EndTable();
}

} // namespace teserra::debugui
