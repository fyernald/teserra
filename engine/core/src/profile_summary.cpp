// A frame of the engine profiler in a few named parts (#1030): the self time of the main thread's zones, by
// group.

#include <teserra/core/profile_summary.hpp>

#include <algorithm>
#include <array>

namespace teserra {

namespace {

// Zones nested deeper than this count as leaves: their children's time stays in them.
constexpr usize kSelfDepths = 64;

// The engine's zones, by part of the frame (the names of TESERRA_PROFILE_SCOPE, of systems and of passes).
constexpr std::array kWaiting{kVsyncWaitZoneName};
constexpr std::array<std::string_view, 1> kLights{"Lights"};
constexpr std::array<std::string_view, 1> kTilemaps{"Tilemaps"};
constexpr std::array<std::string_view, 2> kParticles{"Particles", "teserra.particles"};
constexpr std::array<std::string_view, 3> kPhysics{"Physics*", "teserra.physics*", "teserra.collision*"};
constexpr std::array<std::string_view, 3> kUi{"UI", "extractUi", "teserra.ui*"};
constexpr std::array<std::string_view, 1> kAudio{"Audio*"};
constexpr std::array<std::string_view, 9> kAnimation{
    "teserra.sprite_animation",   "teserra.animator", "teserra.skeleton*",
    "teserra.skeletal_animation", "teserra.skinning", "teserra.bone_attachment",
    "teserra.property_animation", "teserra.tween",    "teserra.state_machine*"};
constexpr std::array<std::string_view, 5> kSprites{"Sprites", "Sort sprites", "teserra.render_extraction",
                                                   "teserra.shape*", "Texts"};
constexpr std::array<std::string_view, 1> kAssets{"Assets*"};
constexpr std::array<std::string_view, 6> kRendering{"Render",       "Composite", "Output",
                                                     "Post process", "Present",   "Debug*"};
constexpr std::array<std::string_view, 13> kEngine{
    "teserra.*", "Startup",          "PreUpdate", "FixedUpdate", "Update",      "PostUpdate", "Extract",
    "Last",      "Parallel systems", "Commands",  "Events",      "Poll events", "Job"};
constexpr std::array<std::string_view, 1> kGame{"*"};

constexpr std::array kDefaultGroups{
    ProfileGroup{.name = "Waiting for the display", .zones = kWaiting},
    ProfileGroup{.name = "Lights", .zones = kLights},
    ProfileGroup{.name = "Tilemaps", .zones = kTilemaps},
    ProfileGroup{.name = "Particles", .zones = kParticles},
    ProfileGroup{.name = "Physics", .zones = kPhysics},
    ProfileGroup{.name = "UI", .zones = kUi},
    ProfileGroup{.name = "Audio", .zones = kAudio},
    ProfileGroup{.name = "Animation", .zones = kAnimation},
    ProfileGroup{.name = "Sprites", .zones = kSprites},
    ProfileGroup{.name = "Assets", .zones = kAssets},
    ProfileGroup{.name = "Rendering", .zones = kRendering},
    ProfileGroup{.name = "Engine", .zones = kEngine},
    ProfileGroup{.name = "Game", .zones = kGame},
};

// Largest first; the order of the groups among equal times.
void sortShares(std::vector<ProfileShare>& shares) {
    std::erase_if(shares, [](const ProfileShare& share) { return share.ns == 0; });
    std::ranges::stable_sort(shares,
                             [](const ProfileShare& a, const ProfileShare& b) { return a.ns > b.ns; });
}

} // namespace

bool profileZoneMatches(std::string_view pattern, std::string_view name) noexcept {
    if (!pattern.empty() && pattern.back() == '*') {
        return name.starts_with(pattern.substr(0, pattern.size() - 1));
    }
    return name == pattern;
}

std::span<const ProfileGroup> defaultProfileGroups() noexcept {
    return kDefaultGroups;
}

void summarizeFrame(const Profiler& profiler, const ProfileFrame& frame, std::span<const ProfileGroup> groups,
                    std::vector<ProfileShare>& shares) {
    shares.clear();
    for (const ProfileGroup& group : groups) {
        shares.push_back({.name = group.name});
    }
    shares.push_back({.name = kProfileOtherName});
    const usize other = groups.size();

    // A thread's zones come in the order they ended, so a zone's children come right before it: the time of
    // the zones that ended at each depth since their parent ended is what the parent gives up.
    std::array<u64, kSelfDepths> childNs{};
    u64 outermostNs = 0;
    for (const ProfileZone& zone : profiler.zones(frame)) {
        if (zone.thread != frame.mainThread) {
            continue;
        }
        const usize child = static_cast<usize>(zone.depth) + 1;
        u64 children = 0;
        if (child < kSelfDepths) {
            children = childNs[child];
            childNs[child] = 0;
        }
        if (zone.depth < kSelfDepths) {
            childNs[zone.depth] += zone.durationNs();
        }
        if (zone.depth == 0) {
            outermostNs += zone.durationNs();
        }
        const std::string_view name = profiler.name(zone.name);
        usize slot = other;
        for (usize group = 0; group < groups.size() && slot == other; ++group) {
            if (std::ranges::any_of(groups[group].zones, [&](std::string_view pattern) {
                    return profileZoneMatches(pattern, name);
                })) {
                slot = group;
            }
        }
        shares[slot].ns += zone.durationNs() - std::min(children, zone.durationNs());
    }
    const u64 duration = frame.durationNs();
    shares.push_back({.name = kProfileUnmeasuredName, .ns = duration - std::min(outermostNs, duration)});
    sortShares(shares);
}

void summarizeGpuFrame(const Profiler& profiler, const ProfileFrame& frame,
                       std::vector<ProfileShare>& shares) {
    shares.clear();
    for (const ProfileZone& zone : frame.gpuZones) {
        if (zone.depth != 0) {
            continue;
        }
        const std::string_view name = profiler.name(zone.name);
        const auto found = std::ranges::find(shares, name, &ProfileShare::name);
        if (found != shares.end()) {
            found->ns += zone.durationNs();
        } else {
            shares.push_back({.name = name, .ns = zone.durationNs()});
        }
    }
    sortShares(shares);
}

} // namespace teserra
