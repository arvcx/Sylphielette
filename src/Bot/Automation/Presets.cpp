#include "Bot/Automation/Presets.hpp"

#include <algorithm>
#include <cmath>

#include "Bot/Bot.hpp"
#include "Bot/Farming/FarmingEngine.hpp"
#include "Bot/Farming/NoTileFarming.hpp"
#include "Core/Logger.hpp"
#include "Game/Inventory/Inventory.hpp"
#include "Game/World/World.hpp"

namespace sylphie::bot {

using core::Error;
using core::ErrorCode;
using core::Result;

constexpr const char* kSubsystem = "bot.presets";

namespace {

/// Gems and essences. Gems are a currency, so they are worth picking up even
/// with a full bag; essences are a prestige item with the same property.
constexpr uint16_t kGemItemId = 112;

bool isEssence(uint16_t itemId) {
    return itemId == 5024 || itemId == 5026 || itemId == 5028 || itemId == 5030;
}

/// Chebyshev distance in tiles: max(|dx|, |dy|). This is the metric the game's
/// own collect loop uses (Mori core.rs:2210 checks dx/dy absolutely, which is
/// max(|dx|,|dy|) in absolute-value form), so a drop on the ring the UI draws
/// is exactly the drop this accepts. A squared-Euclidean check (the old shape)
/// lit a round ring whose corners were outside, and that disagreement between
/// the picture and the behaviour is what this swap removes.
int32_t tileChebyshev(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
    const int64_t dx = std::abs(static_cast<int64_t>(ax) - bx);
    const int64_t dy = std::abs(static_cast<int64_t>(ay) - by);
    return static_cast<int32_t>(std::max(dx, dy));
}

/// The profile a bot's own settings imply for a collect pass. One place rather
/// than three (the two Collect buttons and the AutoFarm composite) so they
/// cannot disagree about what "the user's settings" means.
CollectProfile collectProfileFrom(const Bot& bot) {
    CollectProfile profile;
    profile.range = bot.collectRangeTiles();
    const BotConfig::AutoFarmSettings& autoFarm = bot.config().autoFarm;
    profile.collectGems = !autoFarm.ignoreGems;
    profile.collectEssences = !autoFarm.ignoreEssences;
    return profile;
}

} // namespace


// ---------------------------------------------------------------------------
// CollectProfile
// ---------------------------------------------------------------------------

core::JsonValue CollectProfile::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("name", name);
    root.set("world", world);
    root.set("range", static_cast<int64_t>(range));
    root.set("action_delay_ms", static_cast<int64_t>(actionDelayMs));
    root.set("max_per_tick", static_cast<int64_t>(maxPerTick));
    root.set("cycle_delay_ms", static_cast<int64_t>(cycleDelayMs));
    root.set("collect_gems", collectGems);
    root.set("collect_essences", collectEssences);
    root.set("stop_when_full", stopWhenFull);
    core::JsonValue items = core::JsonValue::array();
    for (const uint16_t id : blacklist) {
        items.push(static_cast<int64_t>(id));
    }
    root.set("blacklist", std::move(items));
    return root;
}

Result<CollectProfile> CollectProfile::fromJson(const core::JsonValue& value) {
    CollectProfile profile;
    profile.name = value.getString("name", profile.name);
    profile.world = value.getString("world", profile.world);
    // range is clamped, not trusted: it reaches the collect loop's tile
    // comparison, and a config file edited by hand is an untrusted input.
    const int64_t range = value.getInt("range", profile.range);
    profile.range = static_cast<int32_t>(std::clamp<int64_t>(range, 1, 5));
    profile.actionDelayMs =
        static_cast<uint32_t>(std::max<int64_t>(0, value.getInt("action_delay_ms", profile.actionDelayMs)));
    profile.maxPerTick =
        static_cast<uint32_t>(std::clamp<int64_t>(value.getInt("max_per_tick", profile.maxPerTick), 1, 64));
    profile.cycleDelayMs = static_cast<uint32_t>(
        std::max<int64_t>(0, value.getInt("cycle_delay_ms", profile.cycleDelayMs)));
    profile.collectGems = value.getBool("collect_gems", profile.collectGems);
    profile.collectEssences = value.getBool("collect_essences", profile.collectEssences);
    profile.stopWhenFull = value.getBool("stop_when_full", profile.stopWhenFull);
    profile.blacklist.clear();
    if (const core::JsonValue& items = value["blacklist"]; items.isArray()) {
        for (const core::JsonValue& entry : items.asArray()) {
            profile.blacklist.push_back(static_cast<uint16_t>(std::max<int64_t>(0, entry.asInt())));
        }
    }
    return profile;
}

// ---------------------------------------------------------------------------
// AutoCollectTask
// ---------------------------------------------------------------------------

core::Status AutoCollectTask::start(Bot& bot) {
    // No world means there is nothing to collect and no way to know what is in
    // range. Same rule as NoTileFarmingTask: say so rather than sit in the queue
    // reporting success.
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "auto-collect needs a world");
    }
    if (!profile_.world.empty() && bot.world().name() != profile_.world) {
        // Not an error: collecting what is under the bot is always correct, and
        // the profile's world is a preference rather than a requirement.
        LUM_DEBUG(kSubsystem, "auto-collect: bot is in %s, profile wants %s",
                  bot.world().name().c_str(), profile_.world.c_str());
    }
    sent_.clear();
    stats_ = CollectStats{};
    return Status::ok();
}

bool AutoCollectTask::filtered(const game::DroppedItem& item) const {
    if (item.uid == 0) {
        return true;
    }
    if (std::find(profile_.blacklist.begin(), profile_.blacklist.end(), item.itemId) !=
        profile_.blacklist.end()) {
        return true;
    }
    const bool currency = item.itemId == kGemItemId || isEssence(item.itemId);
    if (currency) {
        if (item.itemId == kGemItemId && !profile_.collectGems) {
            return true;
        }
        if (isEssence(item.itemId) && !profile_.collectEssences) {
            return true;
        }
        // A gem and an essence are always collectable; the bag's slot count does
        // not apply to a currency.
        return false;
    }
    return false;
}

bool AutoCollectTask::collect(Bot& bot, const game::DroppedItem& item, uint64_t now) {
    ++stats_.attempted;
    const core::Status status = bot.collectObject(item.x, item.y, item.uid);
    if (pacedOut(status)) {
        // Nothing was sent, so this object stays collectable on the next tick.
        --stats_.attempted;
        return false;
    }
    if (!status.isOk()) {
        LUM_DEBUG(kSubsystem, "auto-collect: %s (uid %u)", status.error().toString().c_str(),
                  item.uid);
        return true;
    }
    ++stats_.collected;
    sent_.push_back(item.uid);
    (void)now;
    return true;
}

TaskState AutoCollectTask::update(Bot& bot, uint64_t now) {
    if (!bot.hasWorld()) {
        return TaskState::Waiting;
    }
    ++stats_.ticks;

    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return TaskState::Waiting;
    }
    const int32_t range = profile_.range;
    // A bag with no free slot cannot take an ordinary item. Checked once per
    // tick rather than per object, because isFull() takes the inventory lock.
    const bool bagFull = bot.inventory().isFull();
    uint32_t sent = 0;
    uint32_t found = 0;
    for (const game::DroppedItem& item : bot.world().world().droppedItems()) {
        if (sent >= profile_.maxPerTick) {
            break;
        }
        // Already sent this pass: the server has not removed it from our world
        // yet, and collecting twice wastes a slot in the tile clock.
        if (std::find(sent_.begin(), sent_.end(), item.uid) != sent_.end()) {
            continue;
        }
        if (tileChebyshev(player->x, player->y, item.tileX(), item.tileY()) > range) {
            continue;
        }
        if (filtered(item)) {
            ++stats_.skipped;
            continue;
        }
        const bool currency = item.itemId == kGemItemId || isEssence(item.itemId);
        if (bagFull && !currency) {
            ++stats_.skipped;
            continue;
        }
        ++found;
        if (!collect(bot, item, now)) {
            // Paced out. Stop rather than burning the rest of the tick.
            nextActionAtMs_ = bot.pacer().readyAt(ActionKind::Tile);
            return TaskState::Waiting;
        }
        nextActionAtMs_ = bot.pacer().readyAt(ActionKind::Tile);
        ++sent;
    }

    if (found == 0) {
        ++stats_.passes;
        // The world has nothing in range, so keep the slate clean: an object we
        // collected must become collectable again if it reappears, and sent_
        // grows without bound otherwise.
        sent_.clear();
    }

    if (sent == 0) {
        nextActionAtMs_ = now + profile_.cycleDelayMs;
        // A full bag with nothing collectable left is the end of the task, not
        // an idle loop. Checked *after* the pass rather than before it, because a
        // gem on the ground is still worth collecting with a full bag: stopping
        // early here would leave money on the floor for as long as the bag stays
        // full, which for a farming bot is always.
        if (profile_.stopWhenFull && bagFull) {
            return TaskState::Completed;
        }
    }
    return TaskState::Waiting;
}

core::JsonValue AutoCollectTask::toJson() const {
    core::JsonValue root = profile_.toJson();
    root.set("ticks", static_cast<int64_t>(stats_.ticks));
    root.set("attempted", static_cast<int64_t>(stats_.attempted));
    root.set("collected", static_cast<int64_t>(stats_.collected));
    root.set("skipped", static_cast<int64_t>(stats_.skipped));
    root.set("passes", static_cast<int64_t>(stats_.passes));
    return root;
}

// ---------------------------------------------------------------------------
// AutoFarmTask
// ---------------------------------------------------------------------------

core::Status AutoFarmTask::start(Bot& bot) {
    const core::Status farmStatus = farm_.start(bot);
    if (!farmStatus.isOk()) {
        return farmStatus;
    }
    // The collector is installed in update() rather than only here: the queue
    // can be built before the bot has logged in, and a collector started
    // without a world refuses and sits dead. update() installs it on the first
    // tick that has a world; a refusal there is recorded once and reported
    // through collectionError() rather than retried every tick.
    return Status::ok();
}

TaskState AutoFarmTask::update(Bot& bot, uint64_t now) {
    // Live sync. The profile the collector runs with is rebuilt from the bot's
    // config every tick, not only at start: a switch flipped on the AutoFarm
    // tab while the farm is running takes effect on the next tick, which is the
    // whole point of the card saying "the filters apply to what is running".
    // range is the same number the ring edits, so the ring and the task never
    // disagree.
    if (bot.config().autoFarm.autoCollect && bot.hasWorld() && collector_ == nullptr &&
        collectionError_.empty()) {
        auto collector = std::make_shared<AutoCollectTask>(collectProfileFrom(bot));
        if (const core::Status status = collector->start(bot); !status.isOk()) {
            collectionError_ = status.error().toString();
        } else {
            collector_ = std::move(collector);
        }
    }

    // The farm runs first; its pacer refusal ends the tick and the collector
    // waits for its own tile slot next tick, so neither starves the other.
    const TaskState farmState = farm_.update(bot, now);
    // AutoCollect off means the collector is dropped, not paused, and the
    // install above is gated on the switch too, so the next tick with it back
    // on re-installs a fresh one. A collector left installed while the user
    // said "stop collecting" is the bug this avoids.
    if (!bot.config().autoFarm.autoCollect) {
        collector_.reset();
    } else if (collector_ != nullptr) {
        collector_->setProfile(collectProfileFrom(bot));
        // A completed collect (full bag, nothing left) is not the end of the
        // farm: the farm keeps running and the collector restarts its Waiting
        // loop on the next tick. Only start() is the collector's gate.
        (void)collector_->update(bot, now);
    }
    // The farm is the long pole and never completes on its own, so the
    // composite's state is the farm's. A farm that refused (paced out) is a
    // refusal too: the composite yields the tick and both children wait.
    return farmState;
}

void AutoFarmTask::stop(Bot& bot) {
    farm_.stop(bot);
    if (collector_ != nullptr) {
        collector_->stop(bot);
    }
}

core::JsonValue AutoFarmTask::toJson() const {
    core::JsonValue root = farm_.toJson();
    root.set("name", name());
    if (collector_ != nullptr) {
        root.set("collect", collector_->toJson());
    }
    if (!collectionError_.empty()) {
        root.set("collect_error", collectionError_);
    }
    return root;
}

// ---------------------------------------------------------------------------
// PresetLibrary
// ---------------------------------------------------------------------------

namespace {

Result<std::vector<TaskPtr>> buildAutoFarm(const Bot& bot) {
    // One composite task, not two queued ones: the manager runs a single task
    // at a time and a farm is a Waiting loop, so a queued collector would
    // never run behind it. The composite re-reads the bot's live settings every
    // tick, which is also why a later "Farm" button and this preset cannot
    // drift apart.
    FarmProfile profile;
    // No seed here: FarmingTask::start takes it from the bot's bag, because the
    // bag is the only place a real item id comes from (the built-in catalogue is
    // a stub whose ids disagree with the shipped items.dat) and because the queue
    // can be built before the bot has logged in.
    if (!bot.world().name().empty()) {
        profile.world = bot.world().name();
    }
    return std::vector<TaskPtr>{std::make_shared<AutoFarmTask>(profile)};
}

Result<std::vector<TaskPtr>> buildNoTileFarm(const Bot& bot) {
    NoTileProfile profile;
    if (!bot.world().name().empty()) {
        profile.world = bot.world().name();
    }
    return std::vector<TaskPtr>{std::make_shared<NoTileFarmingTask>(profile)};
}

Result<std::vector<TaskPtr>> buildAutoCollect(const Bot& bot) {
    // The user's own settings, not a default profile: a Collect queued from here
    // is the same collect the AutoFarm tab's card edits.
    return std::vector<TaskPtr>{std::make_shared<AutoCollectTask>(collectProfileFrom(bot))};
}

Result<std::vector<TaskPtr>> buildAutoWarpLoop(const Bot& bot) {
    // The user's own list, from the Automation tab. This preset used to add three
    // names compiled into it ("FARM", "BLAZE", "PENJORY"), so it warped bots into
    // worlds nobody had configured.
    std::vector<std::string> worlds = bot.config().rotationWorlds;
    const std::string& home = bot.config().world;
    if (!home.empty() && std::find(worlds.begin(), worlds.end(), home) == worlds.end()) {
        worlds.insert(worlds.begin(), home);
    }
    // Two worlds minimum. A rotation of one asks to join the world the bot is
    // already in, which `Bot::warp` refuses every turn, so the loop would fail on
    // its first warp instead of rotating.
    if (worlds.size() < 2) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "auto-warp-loop needs at least two worlds in this bot's rotation list")
            .with("worlds", std::to_string(worlds.size()));
    }
    return std::vector<TaskPtr>{std::make_shared<WorldRotationTask>(worlds)};
}

} // namespace

const std::vector<PresetLibrary::Preset>& PresetLibrary::all() {
    static const std::vector<Preset> presets{
        {"auto-farm", "plant, harvest and replant, then collect what is on the ground",
         buildAutoFarm},        {"no-tile-farm", "break blocks and collect, never placing anything", buildNoTileFarm},
        {"auto-collect", "pick up dropped items in range", buildAutoCollect},
        {"auto-warp-loop", "cycle through the configured worlds and keep farming",
         buildAutoWarpLoop},
    };
    return presets;
}

const PresetLibrary::Preset* PresetLibrary::find(std::string_view name) {
    for (const Preset& preset : all()) {
        if (preset.name == name) {
            return &preset;
        }
    }
    return nullptr;
}

Result<std::vector<TaskPtr>> PresetLibrary::build(std::string_view name, Bot& bot) {
    const Preset* preset = find(name);
    if (preset == nullptr) {
        std::string known;
        for (const std::string& candidate : names()) {
            if (!known.empty()) {
                known += ", ";
            }
            known += candidate;
        }
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown preset: " + std::string(name))
            .with("known", known);
    }
    return preset->build(bot);
}

std::vector<std::string> PresetLibrary::names() {
    std::vector<std::string> result;
    result.reserve(all().size());
    for (const Preset& preset : all()) {
        result.push_back(preset.name);
    }
    return result;
}

} // namespace sylphie::bot