#include <teserra/editor/panels/timeline.hpp>

#include <teserra/assets/asset_registry.hpp>
#include <teserra/assets/mount_table.hpp>
#include <teserra/core/log.hpp>
#include <teserra/editor/document.hpp>
#include <teserra/editor/theme.hpp>
#include <teserra/editor/ui_builder.hpp>
#include <teserra/platform/input.hpp>
#include <teserra/scene/ease_names.hpp>
#include <teserra/scene/name.hpp>
#include <teserra/scene/scene.hpp>
#include <teserra/scene/ui.hpp>
#include <teserra/scene/ui_widgets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

namespace teserra::editor {

/// A field's value from before the preview, which the entity gets back.
struct TimelinePanel::Saved {
    scene::ClipField field{};
    std::array<f32, 4> value{};
};

namespace {

// The width of the names of the tracks, left of their keys.
constexpr f32 kLabelWidth = 180.0F;
// The size of a key's marker.
constexpr Vec2 kKeySize{10.0F, 14.0F};
// The gesture keys of key drags start here, apart from the other editors'.
constexpr u64 kDragKeys = u64{0x71AE} << 48U;

// The curves a key goes through, in the order of their names.
Ease nextCurve(Ease curve) noexcept {
    const auto& values = ecs::EnumValues<Ease>::kValues;
    const auto found = std::ranges::find_if(
        values, [&](const ecs::EnumValue& value) { return value.value == static_cast<i64>(curve); });
    const usize next =
        found == values.end() ? 0 : (static_cast<usize>(found - values.begin()) + 1) % values.size();
    return static_cast<Ease>(values[next].value);
}

f32 snapTime(f32 seconds) noexcept {
    return std::max(0.0F, std::round(seconds / TimelinePanel::kTimeStep) * TimelinePanel::kTimeStep);
}

} // namespace

TimelinePanel::TimelinePanel() = default;
TimelinePanel::~TimelinePanel() = default;

ecs::Entity TimelinePanel::lane(usize track) const noexcept {
    return m_def && track < m_def->tracks.size() && track < m_rowEntities.size() ? m_rowEntities[track].lane
                                                                                 : ecs::Entity{};
}

ecs::Entity TimelinePanel::keyMarker(usize track, usize key) const noexcept {
    if (!m_def || track >= m_def->tracks.size() || track >= m_rowEntities.size() ||
        key >= m_def->tracks[track].keys.size() || key >= m_rowEntities[track].keys.size()) {
        return {};
    }
    return m_rowEntities[track].keys[key];
}

void TimelinePanel::select(usize track, std::optional<usize> key) noexcept {
    m_track = track;
    m_key = key;
}

void TimelinePanel::build(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    scene::Scene& window = ui.scene();
    buildBar(context, root);
    const ecs::Entity list = ui.scrolling(root, styles::kPanel);
    m_rulerRow = ui.row(list, {0.0F, metrics.rowHeight}, styles::kPanel, 0.0F, metrics.padding);
    ui.text(m_rulerRow, "Time", styles::kTextMuted, {kLabelWidth, 0.0F});
    m_ruler = ui.box(m_rulerRow, Vec2{0.0F}, styles::kField, 1.0F);
    window.add<scene::UiButton>(m_ruler);
    m_rulerHead = ui.rect(m_ruler, scene::UiRect{}, styles::kMeter);
    m_rows = ui.column(list, Vec2{0.0F}, styles::kPanel);
    ecs::World& world = window.world();
    m_clickCursor = world.resource<ecs::Events<scene::UiClicked>>().latest();
    m_toggleCursor = world.resource<ecs::Events<scene::UiToggled>>().latest();
    m_lastFrame = std::chrono::steady_clock::now();
}

void TimelinePanel::buildBar(EditorContext& context, ecs::Entity root) {
    UiBuilder& ui = context.ui;
    const EditorMetrics& metrics = ui.metrics();
    const f32 padding = metrics.padding;
    scene::Scene& window = ui.scene();
    const ecs::Entity bar = ui.row(root, {0.0F, metrics.rowHeight + (2.0F * padding)}, styles::kPanel, 0.0F,
                                   padding, Vec4{padding, padding, padding, padding});
    const auto button = [&](std::string label, f32 width, std::string tip) {
        const ecs::Entity made = ui.button(bar, std::move(label), styles::kButton, {width, 0.0F});
        ui.tooltip(made, std::move(tip));
        return made;
    };
    m_play = button("Play", 64.0F, "Plays the clip on the entity, without playing the game");
    m_stop = button("Stop", 64.0F, "Stops, and gives the entity its values back");
    m_keyButton = button("Key", 56.0F, "Keys the field at the playhead with the entity's value now");
    m_delete = button("Delete", 64.0F, "Deletes the selected key");
    m_copy = button("Copy", 56.0F, "Copies the selected key");
    m_paste = button("Paste", 56.0F, "Pastes the copied key at the playhead");
    m_ease = button("Linear", 104.0F, "The easing to the next key: a click goes to the next curve");
    m_loop = ui.check(bar, false);
    ui.tooltip(m_loop, "Whether the clip starts over at its end");
    ui.text(bar, "Loop", styles::kTextMuted, {40.0F, 0.0F});
    m_target = button("No field", 180.0F, "The field a new track animates: a click goes to the next");
    m_addTrack = button("Add track", 84.0F, "Adds a track for the field, with a key at the playhead");
    m_newClip = button("New clip", 84.0F, "Makes a clip file for the selected entity and plays it");
    m_status = ui.text(bar, std::string(), styles::kTextMuted, {0.0F, 0.0F});
    window.add<scene::UiLayoutItem>(m_status, scene::UiLayoutItem{.grow = 1.0F});
}

std::optional<ecs::Entity> TimelinePanel::entity(Document& document) const {
    if (m_entity == 0) {
        return std::nullopt;
    }
    const ecs::Entity found = document.entity(m_entity);
    if (found.isNull() || !document.world().isAlive(found)) {
        return std::nullopt;
    }
    return found;
}

void TimelinePanel::follow(EditorContext& context) {
    Document& document = context.document;
    const std::vector<ecs::Entity> selected = document.selectedEntities();
    const u64 id = selected.empty() ? 0 : document.idOf(selected.front());
    if (id != m_entity) {
        endPreview(context.document, true);
        m_entity = id;
        m_path.clear();
        m_def.reset();
        m_clip.reset();
        m_track.reset();
        m_key.reset();
        m_time = 0.0F;
        m_playing = false;
        m_version = 0;
    }
    readClip(context.document);
    // The fields a new track may animate: those of the entity without a track yet.
    m_targets.clear();
    if (const std::optional<ecs::Entity> target = entity(context.document)) {
        for (std::string& each : scene::clipTargets(document.world(), document.schema(), *target)) {
            const bool tracked =
                m_def && std::ranges::any_of(m_def->tracks, [&](const scene::ClipTrackDef& track) {
                    return track.target == each;
                });
            if (!tracked) {
                m_targets.push_back(std::move(each));
            }
        }
    }
    if (m_targetIndex >= m_targets.size()) {
        m_targetIndex = 0;
    }
}

void TimelinePanel::readClip(Document& document) {
    const std::optional<ecs::Entity> target = entity(document);
    const auto* player = target ? document.world().tryGet<scene::AnimationPlayer>(*target) : nullptr;
    assets::AssetRegistry* registry = document.options().assets;
    if (player == nullptr || player->source.isNull() || registry == nullptr) {
        if (m_def) {
            endPreview(document, true);
        }
        m_path.clear();
        m_def.reset();
        m_clip.reset();
        m_error.clear();
        return;
    }
    const std::string path(registry->path(player->source.id()));
    if (path == m_path && player->source.version() == m_version && (m_def || !m_error.empty())) {
        return;
    }
    if (!player->source.isLoaded()) {
        m_error = std::format("The clip '{}' is not loaded.", path);
        return;
    }
    endPreview(document, true);
    m_path = path;
    m_version = player->source.version();
    Result<scene::PropertyClip> clip = scene::parsePropertyClip(player->source.get().json, document.schema());
    if (!clip) {
        m_error = std::format("The clip does not read: {}", clip.error().message);
        m_def.reset();
        m_clip.reset();
        return;
    }
    m_error.clear();
    m_def = scene::PropertyClipDef::of(*clip);
    m_clip = std::make_shared<const scene::PropertyClip>(std::move(*clip));
    if (m_track && *m_track >= m_def->tracks.size()) {
        m_track.reset();
        m_key.reset();
    }
    if (m_track && m_key && *m_key >= m_def->tracks[*m_track].keys.size()) {
        m_key.reset();
    }
}

void TimelinePanel::commit(Document& document, std::string label, u64 gesture) {
    if (!m_def) {
        return;
    }
    std::string text = scene::writePropertyClip(*m_def);
    endPreview(document, true);
    if (const Result<void> changed = document.changeFile(std::move(label), m_path, std::move(text), gesture);
        !changed) {
        TESERRA_LOG_WARN(LogCategory::App, "The clip '{}' cannot be changed: {}", m_path, changed.error());
    }
    m_seenRevision = document.revision();
    readClip(document);
}

f32 TimelinePanel::span() const noexcept {
    // The ruler shows the clip and a little after it, so a key can be dragged past the end.
    const f32 duration = m_def ? std::max(m_def->duration, m_def->lastTime()) : 1.0F;
    return std::max(duration, 0.1F) * 1.2F;
}

f32 TimelinePanel::timeAt(EditorContext& context, f32 x) const {
    const auto* ruler = context.ui.scene().world().tryGet<scene::UiResolved>(m_ruler);
    if (ruler == nullptr || ruler->rect.size.x < 1.0F) {
        return 0.0F;
    }
    return std::clamp((x - ruler->rect.position.x) / ruler->rect.size.x, 0.0F, 1.0F) * span();
}

void TimelinePanel::setTime(Document& document, f32 seconds) {
    m_time = std::max(seconds, 0.0F);
    preview(document);
}

void TimelinePanel::advance(Document& document, f32 seconds) {
    if (!m_playing || !m_def) {
        return;
    }
    const f32 duration = std::max(m_def->duration, 0.001F);
    f32 next = m_time + seconds;
    if (next >= duration) {
        if (m_def->loop) {
            next = std::fmod(next, duration);
        } else {
            next = duration;
            m_playing = false;
        }
    }
    setTime(document, next);
}

void TimelinePanel::preview(Document& document) {
    const std::optional<ecs::Entity> target = entity(document);
    if (!target || !m_clip || !m_def) {
        return;
    }
    const scene::PropertyClipDef& def = *m_def;
    // An edit of the entity since the preview began keeps what it set: the values from before are not given
    // back over it.
    if (m_previewing && document.revision() != m_seenRevision) {
        m_saved.clear();
        m_previewing = false;
    }
    if (!m_previewing) {
        m_saved.clear();
        for (const scene::ClipTrackDef& track : def.tracks) {
            if (const std::optional<scene::ClipField> field =
                    scene::findClipField(document.schema(), track.target)) {
                if (const auto value =
                        scene::readClipField(document.world(), document.schema(), *target, *field)) {
                    m_saved.push_back({.field = *field, .value = *value});
                }
            }
        }
        m_previewing = true;
        m_seenRevision = document.revision();
    }
    m_clip->apply(document.world(), document.schema(), *target, m_time);
}

void TimelinePanel::endPreview(Document& document, bool restore) {
    if (!m_previewing) {
        return;
    }
    const std::optional<ecs::Entity> target = entity(document);
    if (restore && target && document.revision() == m_seenRevision) {
        for (const Saved& saved : m_saved) {
            scene::writeClipField(document.world(), document.schema(), *target, saved.field, saved.value);
        }
    }
    m_saved.clear();
    m_previewing = false;
}

void TimelinePanel::keyHere(Document& document) {
    const std::optional<ecs::Entity> target = entity(document);
    if (!m_def || !m_track || *m_track >= m_def->tracks.size() || !target) {
        return;
    }
    // The value the entity shows now: the clip's at the playhead, or what the Inspector set since.
    scene::ClipTrackDef& track = m_def->tracks[*m_track];
    const std::optional<scene::ClipField> field = scene::findClipField(document.schema(), track.target);
    if (!field) {
        return;
    }
    const std::optional<std::array<f32, 4>> value =
        scene::readClipField(document.world(), document.schema(), *target, *field);
    if (!value) {
        return;
    }
    Ease ease = Ease::Linear;
    if (const auto same = std::ranges::find_if(track.keys,
                                               [&](const scene::PropertyKey& key) {
                                                   return std::abs(key.time - m_time) <= scene::kSameKeyTime;
                                               });
        same != track.keys.end()) {
        ease = same->ease;
    }
    m_key = scene::setKey(track, scene::PropertyKey{.time = m_time, .value = *value, .ease = ease});
    commit(document, "Key " + track.target);
}

void TimelinePanel::deleteKey(Document& document) {
    if (!m_def || !m_track || !m_key || *m_track >= m_def->tracks.size()) {
        return;
    }
    scene::ClipTrackDef& track = m_def->tracks[*m_track];
    if (*m_key >= track.keys.size()) {
        return;
    }
    const bool lastOfClip = track.keys.size() == 1 && m_def->tracks.size() == 1;
    if (lastOfClip) {
        return; // a clip file holds a key at least
    }
    track.keys.erase(track.keys.begin() + static_cast<std::ptrdiff_t>(*m_key));
    if (track.keys.empty()) {
        m_def->tracks.erase(m_def->tracks.begin() + static_cast<std::ptrdiff_t>(*m_track));
        m_track.reset();
    }
    m_key.reset();
    commit(document, "Delete key");
}

void TimelinePanel::copyKey() noexcept {
    if (!m_def || !m_track || !m_key || *m_track >= m_def->tracks.size() ||
        *m_key >= m_def->tracks[*m_track].keys.size()) {
        return;
    }
    const scene::ClipTrackDef& track = m_def->tracks[*m_track];
    m_clipboard =
        scene::ClipTrackDef{.target = track.target, .width = track.width, .keys = {track.keys[*m_key]}};
}

void TimelinePanel::pasteKey(Document& document) {
    if (!m_def || !m_track || !m_clipboard || *m_track >= m_def->tracks.size()) {
        return;
    }
    scene::ClipTrackDef& track = m_def->tracks[*m_track];
    if (track.width != m_clipboard->width) {
        return;
    }
    scene::PropertyKey key = m_clipboard->keys.front();
    key.time = m_time;
    m_key = scene::setKey(track, key);
    commit(document, "Paste key");
}

void TimelinePanel::moveKeyTo(Document& document, f32 seconds, u64 gesture) {
    if (!m_def || !m_track || !m_key || *m_track >= m_def->tracks.size()) {
        return;
    }
    const std::optional<usize> moved = scene::moveKey(m_def->tracks[*m_track], *m_key, snapTime(seconds));
    if (!moved) {
        return;
    }
    m_key = moved;
    commit(document, "Move key", gesture);
}

void TimelinePanel::nextEase(Document& document) {
    if (!m_def || !m_track || !m_key || *m_track >= m_def->tracks.size() ||
        *m_key >= m_def->tracks[*m_track].keys.size()) {
        return;
    }
    scene::PropertyKey& key = m_def->tracks[*m_track].keys[*m_key];
    key.ease = nextCurve(key.ease);
    commit(document, "Ease key");
}

void TimelinePanel::addTrack(Document& document, std::string_view target) {
    const std::optional<ecs::Entity> owner = entity(document);
    const std::optional<scene::ClipField> field = scene::findClipField(document.schema(), target);
    if (!m_def || !owner || !field || m_def->find(target) != nullptr) {
        return;
    }
    scene::PropertyClipDef& def = *m_def;
    endPreview(document, true);
    const std::optional<std::array<f32, 4>> value =
        scene::readClipField(document.world(), document.schema(), *owner, *field);
    if (!value) {
        return;
    }
    def.tracks.push_back(scene::ClipTrackDef{.target = std::string(target),
                                             .width = field->width,
                                             .keys = {scene::PropertyKey{.time = m_time, .value = *value}}});
    m_track = def.tracks.size() - 1;
    m_key = 0;
    commit(document, "Add track " + std::string(target));
}

void TimelinePanel::newClip(Document& document) {
    const std::optional<ecs::Entity> owner = entity(document);
    assets::AssetRegistry* registry = document.options().assets;
    const assets::MountTable* files = document.options().files;
    if (!owner || registry == nullptr || files == nullptr || m_def) {
        return;
    }
    const std::vector<std::string> targets = scene::clipTargets(document.world(), document.schema(), *owner);
    if (targets.empty()) {
        return;
    }
    const auto position = std::ranges::find(targets, "Transform.position");
    const std::string target = position != targets.end() ? *position : targets.front();
    const std::optional<scene::ClipField> field = scene::findClipField(document.schema(), target);
    const std::optional<std::array<f32, 4>> value =
        field ? scene::readClipField(document.world(), document.schema(), *owner, *field) : std::nullopt;
    if (!value) {
        return;
    }
    const auto* name = document.world().tryGet<scene::Name>(*owner);
    const std::string stem = name != nullptr && !name->value.empty() ? name->value : std::string("clip");
    std::string path = std::format("assets://{}.tclip", stem);
    for (u32 number = 2; files->stamp(path).has_value(); ++number) {
        path = std::format("assets://{} {}.tclip", stem, number);
    }
    const scene::PropertyClipDef def{
        .duration = 1.0F,
        .tracks = {scene::ClipTrackDef{
            .target = target, .width = field->width, .keys = {scene::PropertyKey{.value = *value}}}}};
    const std::string text = scene::writePropertyClip(def);
    if (const Result<void> written = files->writeFile(path, std::as_bytes(std::span(text))); !written) {
        TESERRA_LOG_WARN(LogCategory::App, "The clip '{}' cannot be made: {}", path, written.error());
        return;
    }
    assets::Asset<scene::ClipFile> source = registry->load<scene::ClipFile>(path);
    const std::array touched{*owner};
    const Result<void> changed = document.change("New clip", touched, [&](ecs::World& world) -> Result<void> {
        if (auto* player = world.tryGet<scene::AnimationPlayer>(*owner)) {
            player->source = std::move(source);
            player->clip.reset();
            player->sourceRead = false;
        } else {
            world.add<scene::AnimationPlayer>(*owner, scene::AnimationPlayer{.source = std::move(source)});
        }
        return {};
    });
    if (!changed) {
        TESERRA_LOG_WARN(LogCategory::App, "The clip '{}' cannot be played: {}", path, changed.error());
    }
    m_seenRevision = document.revision();
    m_track = 0;
    m_key = 0;
    readClip(document);
}

void TimelinePanel::handleClicks(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    world.resource<ecs::Events<scene::UiClicked>>().read(m_clickCursor, [&](const scene::UiClicked& click) {
        const ecs::Entity clicked = click.entity;
        if (clicked == m_play) {
            m_playing = !m_playing && m_def.has_value();
            if (m_playing && m_def && m_time >= m_def->duration && !m_def->loop) {
                m_time = 0.0F;
            }
            preview(context.document);
        } else if (clicked == m_stop) {
            m_playing = false;
            m_time = 0.0F;
            endPreview(context.document, true);
        } else if (clicked == m_keyButton) {
            keyHere(context.document);
        } else if (clicked == m_delete) {
            deleteKey(context.document);
        } else if (clicked == m_copy) {
            copyKey();
        } else if (clicked == m_paste) {
            pasteKey(context.document);
        } else if (clicked == m_ease) {
            nextEase(context.document);
        } else if (clicked == m_target) {
            m_targetIndex = m_targets.empty() ? 0 : (m_targetIndex + 1) % m_targets.size();
        } else if (clicked == m_addTrack && m_targetIndex < m_targets.size()) {
            addTrack(context.document, m_targets[m_targetIndex]);
        } else if (clicked == m_newClip) {
            newClip(context.document);
        }
    });
    world.resource<ecs::Events<scene::UiToggled>>().read(
        m_toggleCursor, [&](const scene::UiToggled& toggled) {
            if (toggled.entity == m_loop && m_def && m_def->loop != toggled.on) {
                m_def->loop = toggled.on;
                commit(context.document, toggled.on ? "Loop clip" : "Play clip once");
            }
        });
}

void TimelinePanel::handleMouse(EditorContext& context) {
    ecs::World& world = context.ui.scene().world();
    const scene::UiPointer& pointer = world.resource<scene::UiPointer>();
    const platform::Input& input = context.input;
    const bool down = input.isDown(platform::MouseButton::Left);
    if (m_dragging) {
        if (down) {
            moveKeyTo(context.document, timeAt(context, pointer.position.x), kDragKeys ^ m_drags);
        } else {
            m_dragging = false;
            context.document.closeGesture();
        }
        return;
    }
    if (m_scrubbing) {
        if (down) {
            setTime(context.document, timeAt(context, pointer.position.x));
        } else {
            m_scrubbing = false;
        }
        return;
    }
    if (!input.wasPressed(platform::MouseButton::Left) || !m_def) {
        return;
    }
    const scene::PropertyClipDef& def = *m_def;
    const ecs::Entity hovered = pointer.hovered;
    for (usize track = 0; track < def.tracks.size() && track < m_rowEntities.size(); ++track) {
        const Row& row = m_rowEntities[track];
        const usize keys = std::min(def.tracks[track].keys.size(), row.keys.size());
        for (usize key = 0; key < keys; ++key) {
            if (row.keys[key] == hovered) {
                select(track, key);
                m_time = def.tracks[track].keys[key].time;
                preview(context.document);
                m_dragging = true;
                ++m_drags;
                return;
            }
        }
        if (row.lane == hovered || row.label == hovered || row.row == hovered) {
            select(track, std::nullopt);
            m_scrubbing = row.lane == hovered;
            if (m_scrubbing) {
                setTime(context.document, timeAt(context, pointer.position.x));
            }
            return;
        }
    }
    if (hovered == m_ruler || hovered == m_rulerHead) {
        m_scrubbing = true;
        setTime(context.document, timeAt(context, pointer.position.x));
    }
}

void TimelinePanel::showRows(EditorContext& context) {
    UiBuilder& ui = context.ui;
    scene::Scene& window = ui.scene();
    ecs::World& world = window.world();
    const EditorMetrics& metrics = ui.metrics();
    const scene::PropertyClipDef* def = m_def ? &*m_def : nullptr;
    const usize tracks = def != nullptr ? std::min(def->tracks.size(), kMaxTracks) : 0;
    while (m_rowEntities.size() < tracks) {
        Row row;
        row.row = ui.row(m_rows, {0.0F, metrics.rowHeight}, styles::kRow, 0.0F, metrics.padding);
        window.add<scene::UiButton>(row.row);
        window.add<scene::UiToggle>(row.row);
        row.label = ui.text(row.row, std::string(), styles::kText, {kLabelWidth, 0.0F});
        row.lane = ui.box(row.row, Vec2{0.0F}, styles::kField, 1.0F);
        window.add<scene::UiButton>(row.lane);
        row.playhead = ui.rect(row.lane, scene::UiRect{}, styles::kMeter);
        m_rowEntities.push_back(std::move(row));
    }
    const f32 width = [&] {
        const auto* ruler = world.tryGet<scene::UiResolved>(m_ruler);
        return ruler != nullptr ? ruler->rect.size.x : 0.0F;
    }();
    const f32 at = span() > 0.0F ? m_time / span() * width : 0.0F;
    const auto playhead = [&](ecs::Entity line) {
        world.get<scene::UiRect>(line) = scene::UiRect{.anchorMin = {0.0F, 0.0F},
                                                       .anchorMax = {0.0F, 1.0F},
                                                       .pivot = {0.5F, 0.5F},
                                                       .position = {at, 0.0F},
                                                       .size = {2.0F, 0.0F}};
    };
    playhead(m_rulerHead);
    world.get<scene::UiRect>(m_rulerHead).visible = m_def.has_value();
    for (usize index = 0; index < m_rowEntities.size(); ++index) {
        Row& row = m_rowEntities[index];
        const bool shown = index < tracks;
        world.get<scene::UiRect>(row.row).visible = shown;
        if (!shown) {
            continue;
        }
        const scene::ClipTrackDef& track = def->tracks[index];
        ui.setText(row.label, track.target);
        world.get<scene::UiToggle>(row.row).on = m_track == index;
        playhead(row.playhead);
        const usize keys = std::min(track.keys.size(), kMaxKeys);
        while (row.keys.size() < keys) {
            const ecs::Entity marker = ui.box(row.lane, kKeySize, styles::kToolButton);
            window.add<scene::UiButton>(marker);
            window.add<scene::UiToggle>(marker);
            row.keys.push_back(marker);
        }
        for (usize key = 0; key < row.keys.size(); ++key) {
            const ecs::Entity marker = row.keys[key];
            const bool keyShown = key < keys;
            scene::UiRect& rect = world.get<scene::UiRect>(marker);
            rect.visible = keyShown;
            if (keyShown) {
                const f32 x = span() > 0.0F ? track.keys[key].time / span() * width : 0.0F;
                rect.anchorMin = {0.0F, 0.5F};
                rect.anchorMax = {0.0F, 0.5F};
                rect.pivot = {0.5F, 0.5F};
                rect.position = {x, 0.0F};
                rect.size = kKeySize;
                world.get<scene::UiToggle>(marker).on = m_track == index && m_key == key;
            }
        }
    }
}

void TimelinePanel::update(EditorContext& context) {
    follow(context);
    handleClicks(context);
    handleMouse(context);
    // A clip plays at the speed of the App's frames; a window without an App is stepped with advance().
    const auto now = std::chrono::steady_clock::now();
    const f32 elapsed = std::min(std::chrono::duration<f32>(now - m_lastFrame).count(), 0.1F);
    m_lastFrame = now;
    if (context.app != nullptr) {
        advance(context.document, elapsed);
    }

    UiBuilder& ui = context.ui;
    ecs::World& world = ui.scene().world();
    const bool hasEntity = entity(context.document).has_value();
    const bool hasKey = m_def && m_track && m_key && *m_track < m_def->tracks.size() &&
                        *m_key < m_def->tracks[*m_track].keys.size();
    ui.setText(m_play, m_playing ? "Pause" : "Play");
    world.get<scene::UiButton>(m_play).disabled = !m_def;
    world.get<scene::UiButton>(m_stop).disabled = !m_def;
    world.get<scene::UiButton>(m_keyButton).disabled = !m_def || !m_track;
    world.get<scene::UiButton>(m_delete).disabled =
        !hasKey || (m_def->tracks.size() == 1 && m_def->tracks.front().keys.size() == 1);
    world.get<scene::UiButton>(m_copy).disabled = !hasKey;
    world.get<scene::UiButton>(m_paste).disabled = !m_def || !m_track || !m_clipboard;
    world.get<scene::UiButton>(m_ease).disabled = !hasKey;
    ui.setText(m_ease, hasKey ? scene::easeName(m_def->tracks[*m_track].keys[*m_key].ease)
                              : std::string_view("Linear"));
    world.get<scene::UiToggle>(m_loop).on = m_def && m_def->loop;
    world.get<scene::UiButton>(m_loop).disabled = !m_def;
    ui.setText(m_target,
               m_targets.empty() ? std::string_view("No field") : std::string_view(m_targets[m_targetIndex]));
    world.get<scene::UiButton>(m_target).disabled = !m_def || m_targets.empty();
    world.get<scene::UiButton>(m_addTrack).disabled = !m_def || m_targets.empty();
    world.get<scene::UiButton>(m_newClip).disabled = !hasEntity || m_def.has_value() || !m_error.empty();
    if (!m_error.empty()) {
        ui.setText(m_status, m_error);
    } else if (m_def) {
        ui.setText(m_status, std::format("{:.2f} / {:.2f} s", m_time, m_def->duration));
    } else {
        ui.setText(m_status, hasEntity ? "This entity plays no clip: New clip makes one."
                                       : "Select an entity to see its clip.");
    }
    showRows(context);
}

} // namespace teserra::editor
