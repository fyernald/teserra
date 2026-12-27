#include <teserra/editor/play_session.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <string>
#include <utility>

namespace teserra::editor {

struct PlaySession::Copy {
    Copy(const std::function<void(scene::Scene&)>& setup, const scene::SceneSchema& schema,
         const DocumentOptions& options)
        : scene("Play"), document(prepared(scene, setup), schema, options) {}

    // The document empties the scene, which keeps its systems and resources.
    static scene::Scene& prepared(scene::Scene& scene, const std::function<void(scene::Scene&)>& setup) {
        if (setup) {
            setup(scene);
        }
        return scene;
    }

    scene::Scene scene;
    Document document;
    // Whether an update() came after the stop: it may have been in the same frame, so the next one lets go.
    bool updatedSinceStop = false;
};

PlaySession::PlaySession(Document& document, std::function<void(scene::Scene&)> setup)
    : m_document(document), m_setup(std::move(setup)) {
}

PlaySession::~PlaySession() {
    if (m_copy) {
        m_copy->document.clear(); // stops its sounds
    }
}

Result<void> PlaySession::play() {
    if (m_state != PlayState::Stopped) {
        m_state = PlayState::Playing;
        m_stepping = false;
        return {};
    }
    const Result<std::string> text = m_document.save();
    if (!text) {
        return Unexpected(text.error());
    }
    auto copy = std::make_unique<Copy>(m_setup, m_document.schema(), m_document.options());
    if (const Result<void> opened = copy->document.open(*text, {}); !opened) {
        return Unexpected(opened.error());
    }
    copy->document.select(m_document.selection());
    copy->scene.time().setTimeScale(m_speed);
    m_copy = std::move(copy);
    m_state = PlayState::Playing;
    return {};
}

void PlaySession::setSpeed(f32 speed) noexcept {
    m_speed = std::clamp(speed, kMinSpeed, kMaxSpeed);
    if (m_copy) {
        m_copy->scene.time().setTimeScale(m_speed);
    }
}

void PlaySession::pause() noexcept {
    if (m_state == PlayState::Playing) {
        m_state = PlayState::Paused;
    }
}

void PlaySession::step() noexcept {
    if (m_state == PlayState::Stopped) {
        return;
    }
    m_state = PlayState::Paused;
    m_stepping = true;
    m_stepFrame = m_copy->scene.time().frame();
}

void PlaySession::stop() {
    if (m_state == PlayState::Stopped) {
        return;
    }
    m_state = PlayState::Stopped;
    m_stepping = false;
    m_copy->document.clear();
    m_stopped.push_back(std::move(m_copy));
}

void PlaySession::update() {
    std::erase_if(m_stopped, [](const std::unique_ptr<Copy>& copy) {
        return std::exchange(copy->updatedSinceStop, true);
    });
    if (m_stepping && m_copy->scene.time().frame() != m_stepFrame) {
        m_stepping = false;
    }
}

Document& PlaySession::shown() noexcept {
    return m_copy ? m_copy->document : m_document;
}

namespace {

constexpr std::array kSpeeds{PlaySession::kMinSpeed, 0.25F, 0.5F, 1.0F, 2.0F, 3.0F, PlaySession::kMaxSpeed};

} // namespace

f32 fasterSpeed(f32 speed) noexcept {
    const auto next = std::ranges::upper_bound(kSpeeds, speed + 0.001F);
    return next != kSpeeds.end() ? *next : PlaySession::kMaxSpeed;
}

f32 slowerSpeed(f32 speed) noexcept {
    const auto next = std::ranges::lower_bound(kSpeeds, speed - 0.001F);
    return next != kSpeeds.begin() ? *(next - 1) : PlaySession::kMinSpeed;
}

std::string speedText(f32 speed) {
    return std::format("{:g}x", static_cast<f64>(std::round(speed * 100.0F) / 100.0F));
}

} // namespace teserra::editor
