#pragma once

// Presets and automatic collection (PRD2 F-33).
//
// The three presets are compositions of tasks that already exist, plus one new
// task: AutoCollectTask, which picks up whatever is lying on the ground. That
// is the piece farming needs and could not do — FarmingTask harvests a tile and
// only collects by standing on it, which is why a farm leaves half its yield on
// the floor.
//
// Collection follows Mori (src/bot/core.rs::collect) because the packet is not
// guessable: an ItemActivateObjectRequest carries the dropped item's own pixel
// position and its uid, not the player's position. Sending the player's
// coordinates is the kind of mistake that looks like it works and collects
// nothing.

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

#include "Bot/Automation/AutomationManager.hpp"
#include "Core/Json.hpp"
#include "Game/World/World.hpp"

namespace sylphie::bot {

struct CollectProfile {
    std::string name = "auto-collect";
    std::string world;                  ///< empty = wherever the bot already is

    /// Tiles from the player. The server accepts a wider reach than walking is
    /// convenient for, but collecting from across the map is also how a bot ends
    /// up fighting for a drop somebody else is standing on.
    int32_t range = 3;
    /// The pacer owns the real interval; this is only the fallback used when the
    /// collection runs with pacing disabled.
    uint32_t actionDelayMs = 110;
    /// Cap per tick. Without one, a busy world makes the bot spend the whole
    /// tick on collection and starve the task that was actually farming.
    uint32_t maxPerTick = 8;
    uint32_t cycleDelayMs = 400;

    /// Gems (112) and essences always have room in a bag, so they are worth
    /// collecting even when `stopWhenFull` would otherwise idle the task.
    bool collectGems = true;
    bool collectEssences = true;
    /// Items never picked up: a sign or quest item left on the floor is usually
    /// worth keeping, and this is how a user says which.
    std::vector<uint16_t> blacklist;
    bool stopWhenFull = true;

    [[nodiscard]] core::JsonValue toJson() const;
    static Result<CollectProfile> fromJson(const core::JsonValue& value);
};

struct CollectStats {
    uint64_t ticks = 0;
    /// Objects the task decided were worth collecting and sent a request for.
    /// Greater than `collected` whenever the send failed, which is what makes
    /// the range and blacklist logic observable without a server.
    uint64_t attempted = 0;
    uint64_t collected = 0;
    uint64_t skipped = 0;      ///< filtered by the blacklist or a full bag
    uint64_t passes = 0;       ///< ticks that found nothing
};

/// Picks up dropped items within `range` tiles of the player.
class AutoCollectTask final : public AutomationTask {
public:
    explicit AutoCollectTask(CollectProfile profile) : profile_(std::move(profile)) {}

    const char* name() const override { return "auto-collect"; }
    core::Status start(Bot& bot) override;
    TaskState update(Bot& bot, uint64_t nowMs) override;
    core::JsonValue toJson() const override;

    [[nodiscard]] const CollectProfile& profile() const noexcept { return profile_; }
    void setProfile(CollectProfile profile) { profile_ = std::move(profile); }
    [[nodiscard]] const CollectStats& stats() const noexcept { return stats_; }

private:
    /// True when this item should be left on the ground.
    [[nodiscard]] bool filtered(const game::DroppedItem& item) const;
    /// One ItemActivateObjectRequest. Returns false when the pacer refused.
    [[nodiscard]] bool collect(Bot& bot, const game::DroppedItem& item, uint64_t now);

    CollectProfile profile_;
    CollectStats stats_{};
    /// Object uids already sent this pass, so a re-scan does not collect the
    /// same drop twice before the server removes it from our world.
    std::vector<uint32_t> sent_;
    uint64_t nextActionAtMs_ = 0;
};

/// The named presets (PRD2 F-33). One registry rather than three flags on
/// three panels: a preset is a list of tasks, and the moment it stops being a
/// list it stops being combinable.
class PresetLibrary {
public:
    struct Preset {
        std::string name;
        std::string description;
        /// Builds the task queue for a bot. Returns the tasks in order.
        std::function<Result<std::vector<TaskPtr>>(const Bot&)> build;
    };

    [[nodiscard]] static const std::vector<Preset>& all();
    [[nodiscard]] static const Preset* find(std::string_view name);
    /// Builds one preset for a bot, using the profile already stored on the bot
    /// where the preset has no settings of its own.
    [[nodiscard]] static Result<std::vector<TaskPtr>> build(std::string_view name, Bot& bot);
    [[nodiscard]] static std::vector<std::string> names();
};

} // namespace sylphie::bot