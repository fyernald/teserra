#include <teserra/platform/services.hpp>

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <utility>

namespace teserra::platform {

namespace {

std::string statText(const StatValue& value) {
    return std::visit([](auto number) { return std::format("{}", number); }, value);
}

} // namespace

FakeServices::FakeServices(std::string name)
    : m_name(std::move(name)) {
}

void FakeServices::record(std::string call) {
    m_calls.push_back(std::move(call));
}

void FakeServices::update() {
    if (m_status == ServiceStatus::Connected) {
        record("update");
    }
}

void FakeServices::pollEvents(std::vector<ServiceEvent>& events) {
    events.insert(events.end(), m_pending.begin(), m_pending.end());
    m_pending.clear();
}

bool FakeServices::showTextInput(const TextInputRequest& request) {
    if (m_status != ServiceStatus::Connected) {
        return false;
    }
    record(std::format("showTextInput {} {} {} {}{}", request.x, request.y, request.width, request.height,
                       request.multiline ? " multiline" : ""));
    return m_showsTextInput;
}

std::string FakeServices::glyphPath(const ActionSource& source) const {
    const auto found = std::ranges::find(m_glyphs, source, &std::pair<ActionSource, std::string>::first);
    return found != m_glyphs.end() ? found->second : std::string{};
}

void FakeServices::setGlyphPath(const ActionSource& source, std::string path) {
    std::erase_if(m_glyphs, [&source](const std::pair<ActionSource, std::string>& entry) {
        return entry.first == source;
    });
    if (!path.empty()) {
        m_glyphs.emplace_back(source, std::move(path));
    }
}

void FakeServices::unlockAchievement(std::string_view id) {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record(std::format("unlockAchievement {}", id));
    m_unlocked.emplace(id);
}

void FakeServices::clearAchievement(std::string_view id) {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record(std::format("clearAchievement {}", id));
    if (const auto found = m_unlocked.find(id); found != m_unlocked.end()) {
        m_unlocked.erase(found);
    }
}

std::optional<bool> FakeServices::isAchievementUnlocked(std::string_view id) const {
    return m_unlocked.contains(id);
}

void FakeServices::setStat(std::string_view id, StatValue value) {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record(std::format("setStat {} {}", id, statText(value)));
    if (const auto found = m_stats.find(id); found != m_stats.end()) {
        found->second = value;
    } else {
        m_stats.emplace(std::string{id}, value);
    }
}

std::optional<StatValue> FakeServices::stat(std::string_view id) const {
    if (const auto found = m_stats.find(id); found != m_stats.end()) {
        return found->second;
    }
    return std::nullopt;
}

void FakeServices::storeStats() {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record("storeStats");
    ++m_storeCount;
}

void FakeServices::setPresence(const Presence& presence) {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record(std::format("setPresence {}", presence.state));
    m_presence = presence;
}

void FakeServices::clearPresence() {
    if (m_status != ServiceStatus::Connected) {
        return;
    }
    record("clearPresence");
    m_presence.reset();
}

void FakeServices::setStatus(ServiceStatus status) {
    if (status == m_status) {
        return;
    }
    m_status = status;
    m_pending.emplace_back(ServiceStatusChanged{.service = m_name, .status = status});
}

void FakeServices::setOverlayActive(bool active) {
    if (active == m_overlayActive) {
        return;
    }
    m_overlayActive = active;
    m_pending.emplace_back(OverlayChanged{.active = active});
}

namespace {

// The first answer of `query` over `services` that is not empty.
template <typename Query>
auto firstAnswer(std::span<const std::unique_ptr<Services>> services, Query query)
    -> decltype(query(*services.front())) {
    for (const std::unique_ptr<Services>& service : services) {
        if (auto answer = query(*service)) {
            return answer;
        }
    }
    return std::nullopt;
}

// Makes `call` on every service, in order.
template <typename Call>
void forEach(std::span<const std::unique_ptr<Services>> services, Call call) {
    for (const std::unique_ptr<Services>& service : services) {
        call(*service);
    }
}

} // namespace

void ServiceSet::add(std::unique_ptr<Services> service) {
    if (service != nullptr) {
        m_services.push_back(std::move(service));
    }
}

Services* ServiceSet::find(std::string_view serviceName) const noexcept {
    const auto found =
        std::ranges::find_if(m_services, [serviceName](const std::unique_ptr<Services>& service) {
            return service->name() == serviceName;
        });
    return found != m_services.end() ? found->get() : nullptr;
}

ServiceStatus ServiceSet::status() const {
    const bool connected = std::ranges::any_of(m_services, [](const std::unique_ptr<Services>& service) {
        return service->status() == ServiceStatus::Connected;
    });
    return connected ? ServiceStatus::Connected : ServiceStatus::Offline;
}

void ServiceSet::update() {
    forEach(m_services, [](Services& service) { service.update(); });
}

void ServiceSet::pollEvents(std::vector<ServiceEvent>& events) {
    forEach(m_services, [&events](Services& service) { service.pollEvents(events); });
}

std::optional<ServiceUser> ServiceSet::user() const {
    return firstAnswer(m_services, [](const Services& service) { return service.user(); });
}

DeviceKind ServiceSet::deviceKind() const {
    for (const std::unique_ptr<Services>& service : m_services) {
        if (const DeviceKind kind = service->deviceKind(); kind != DeviceKind::Desktop) {
            return kind;
        }
    }
    return DeviceKind::Desktop;
}

bool ServiceSet::isOverlayActive() const {
    return std::ranges::any_of(
        m_services, [](const std::unique_ptr<Services>& service) { return service->isOverlayActive(); });
}

bool ServiceSet::showTextInput(const TextInputRequest& request) {
    return std::ranges::any_of(m_services, [&request](const std::unique_ptr<Services>& service) {
        return service->showTextInput(request);
    });
}

std::string ServiceSet::glyphPath(const ActionSource& source) const {
    for (const std::unique_ptr<Services>& service : m_services) {
        if (std::string path = service->glyphPath(source); !path.empty()) {
            return path;
        }
    }
    return {};
}

void ServiceSet::unlockAchievement(std::string_view id) {
    forEach(m_services, [id](Services& service) { service.unlockAchievement(id); });
}

void ServiceSet::clearAchievement(std::string_view id) {
    forEach(m_services, [id](Services& service) { service.clearAchievement(id); });
}

std::optional<bool> ServiceSet::isAchievementUnlocked(std::string_view id) const {
    return firstAnswer(m_services,
                       [id](const Services& service) { return service.isAchievementUnlocked(id); });
}

void ServiceSet::setStat(std::string_view id, StatValue value) {
    forEach(m_services, [id, value](Services& service) { service.setStat(id, value); });
}

std::optional<StatValue> ServiceSet::stat(std::string_view id) const {
    return firstAnswer(m_services, [id](const Services& service) { return service.stat(id); });
}

void ServiceSet::storeStats() {
    forEach(m_services, [](Services& service) { service.storeStats(); });
}

void ServiceSet::setPresence(const Presence& presence) {
    forEach(m_services, [&presence](Services& service) { service.setPresence(presence); });
}

void ServiceSet::clearPresence() {
    forEach(m_services, [](Services& service) { service.clearPresence(); });
}

std::string promptGlyph(const InputActions& actions, ActionId id, const Services& services) {
    if (actions.lastDevice() != InputDevice::Gamepad) {
        return {};
    }
    const std::optional<ActionSource> source = actions.sourceFor(id, InputDevice::Gamepad);
    return source ? services.glyphPath(*source) : std::string{};
}

void PresenceValues::set(std::string_view name, std::string_view value) {
    const auto found = m_values.find(name);
    if (found == m_values.end()) {
        m_values.emplace(std::string(name), std::string(value));
    } else if (found->second != value) {
        found->second = value;
    } else {
        return;
    }
    ++m_revision;
}

void PresenceValues::set(std::string_view name, i64 value) {
    set(name, std::string_view(std::to_string(value)));
}

void PresenceValues::erase(std::string_view name) {
    const auto found = m_values.find(name);
    if (found != m_values.end()) {
        m_values.erase(found);
        ++m_revision;
    }
}

const std::string* PresenceValues::find(std::string_view name) const noexcept {
    const auto found = m_values.find(name);
    return found != m_values.end() ? &found->second : nullptr;
}

std::string fillPresenceText(std::string_view text, const PresenceValues& values) {
    std::string filled;
    filled.reserve(text.size());
    usize at = 0;
    while (at < text.size()) {
        const char c = text[at];
        if ((c == '{' || c == '}') && at + 1 < text.size() && text[at + 1] == c) {
            filled += c; // "{{" and "}}"
            at += 2;
            continue;
        }
        const usize close = c == '{' ? text.find('}', at + 1) : std::string_view::npos;
        if (close == std::string_view::npos) {
            filled += c;
            ++at;
            continue;
        }
        if (const std::string* value = values.find(text.substr(at + 1, close - at - 1))) {
            filled += *value;
        }
        at = close + 1;
    }
    return filled;
}

} // namespace teserra::platform
