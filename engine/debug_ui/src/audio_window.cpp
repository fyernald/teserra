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

namespace {

// A switch and its slider on a line; true when either changed. `on` is the switch, `value` the slider.
bool switchedSlider(const char* label, bool& on, f32& value, f32 low, f32 high, const char* format,
                    bool logarithmic = false) {
    ImGui::PushID(label);
    bool changed = ImGui::Checkbox("##on", &on);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-130.0F);
    changed |= ImGui::SliderFloat("##value", &value, low, high, format,
                                  logarithmic ? ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None);
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    ImGui::PopID();
    return changed;
}

// A slider with its label after it, as the rows above.
bool labeledSlider(const char* label, f32& value, f32 low, f32 high, const char* format,
                   bool logarithmic = false) {
    ImGui::SetNextItemWidth(-130.0F);
    const bool changed =
        ImGui::SliderFloat((std::string("##") + label).c_str(), &value, low, high, format,
                           logarithmic ? ImGuiSliderFlags_Logarithmic : ImGuiSliderFlags_None);
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    return changed;
}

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

    for (const audio::Bus bus : {audio::Bus::Music, audio::Bus::Effects}) {
        drawEffects(engine, bus);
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

void AudioWindow::drawEffects(audio::AudioEngine& engine, audio::Bus bus) const {
    const std::string_view name = audio::busName(bus);
    const std::string title = std::format("Effects of {}", name);
    ImGui::PushID(static_cast<int>(bus));
    if (m_effectsOpen) {
        ImGui::SetNextItemOpen(true, ImGuiCond_Once);
    }
    if (ImGui::TreeNode(title.c_str())) {
        // Filters: a switch and a cutoff each.
        f32 lowPass = engine.busLowPass(bus);
        bool lowOn = lowPass > 0.0F;
        f32 lowHz = lowOn ? lowPass : 20'000.0F;
        if (switchedSlider("Low-pass Hz", lowOn, lowHz, 20.0F, 20'000.0F, "%.0f", true)) {
            engine.setBusLowPass(bus, lowOn ? lowHz : 0.0F);
        }
        f32 highPass = engine.busHighPass(bus);
        bool highOn = highPass > 0.0F;
        f32 highHz = highOn ? highPass : 200.0F;
        if (switchedSlider("High-pass Hz", highOn, highHz, 20.0F, 20'000.0F, "%.0f", true)) {
            engine.setBusHighPass(bus, highOn ? highHz : 0.0F);
        }

        // Echo: on while the delay is over 0.
        f32 delay = engine.busEchoDelay(bus);
        f32 decay = engine.busEchoDecay(bus);
        f32 echoWet = engine.busEchoWet(bus);
        bool echoOn = delay > 0.0F;
        f32 shownDelay = echoOn ? delay : 0.25F;
        bool echoChanged = switchedSlider("Echo delay s", echoOn, shownDelay, 0.001F, 2.0F, "%.3f", true);
        echoChanged |= labeledSlider("Echo decay", decay, 0.0F, 0.95F, "%.2f");
        echoChanged |= labeledSlider("Echo wet", echoWet, 0.0F, 1.0F, "%.2f");
        if (echoChanged) {
            engine.setBusEcho(bus, echoOn ? shownDelay : 0.0F, decay,
                              echoOn && echoWet <= 0.0F ? 0.5F : echoWet);
        }

        // Reverb: on while the wet share is over 0.
        f32 room = engine.busReverbRoomSize(bus);
        f32 damping = engine.busReverbDamping(bus);
        f32 reverbWet = engine.busReverbWet(bus);
        bool reverbChanged = labeledSlider("Reverb room", room, 0.0F, 1.0F, "%.2f");
        reverbChanged |= labeledSlider("Reverb damping", damping, 0.0F, 1.0F, "%.2f");
        reverbChanged |= labeledSlider("Reverb wet", reverbWet, 0.0F, 1.0F, "%.2f");
        if (reverbChanged) {
            engine.setBusReverb(bus, room, damping, reverbWet);
        }

        // Compressor: on while the ratio is over 1.
        audio::CompressorSettings compressor = engine.busCompressor(bus);
        bool compressorChanged = labeledSlider("Threshold dB", compressor.thresholdDb, -60.0F, 0.0F, "%.1f");
        compressorChanged |= labeledSlider("Ratio (1 is off)", compressor.ratio, 1.0F, 20.0F, "%.1f");
        compressorChanged |= labeledSlider("Attack s", compressor.attackSeconds, 0.0F, 1.0F, "%.3f");
        compressorChanged |=
            labeledSlider("Release s", compressor.releaseSeconds, 0.001F, 5.0F, "%.3f", true);
        compressorChanged |= labeledSlider("Makeup dB", compressor.makeupDb, -24.0F, 24.0F, "%.1f");
        if (compressorChanged) {
            engine.setBusCompressor(bus, compressor);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}

} // namespace teserra::debugui
