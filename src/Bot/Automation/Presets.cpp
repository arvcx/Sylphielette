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

/// Distance in tiles, squared. Squared so the comparison has no sqrt and no
/// float equality at the boundary.
int64_t tileDistanceSquared(int32_t ax, int32_t ay, int32_t bx, int32_t by) {
    const int64_t dx = ax - bx;
    const int64_t dy = ay - by;
    return dx * dx + dy * dy;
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
    profile.range = static_cast<int32_t>(std::clamp<int64_t>(range, 1, 12));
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
    const int64_t rangeSquared = static_cast<int64_t>(profile_.range) * profile_.range;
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
        if (tileDistanceSquared(player->x, player->y, item.tileX(), item.tileY()) > rangeSquared) {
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
// PresetLibrary
// ---------------------------------------------------------------------------

namespace {

Result<std::vector<TaskPtr>> buildAutoFarm(const Bot& bot) {
    FarmProfile profile;
    if (!bot.world().name().empty()) {
        profile.world = bot.world().name();
    }
    return std::vector<TaskPtr>{std::make_shared<FarmingTask>(profile),
                                std::make_shared<AutoCollectTask>(CollectProfile{})};
}

Result<std::vector<TaskPtr>> buildNoTileFarm(const Bot& bot) {
    NoTileProfile profile;
    if (!bot.world().name().empty()) {
        profile.world = bot.world().name();
    }
    return std::vector<TaskPtr>{std::make_shared<NoTileFarmingTask>(profile)};
}

Result<std::vector<TaskPtr>> buildAutoCollect(const Bot&) {
    return std::vector<TaskPtr>{std::make_shared<AutoCollectTask>(CollectProfile{})};
}

Result<std::vector<TaskPtr>> buildAutoWarpLoop(const Bot& bot) {
    // The world list comes from the bot's own configured world plus the two
    // defaults the UI offers. Rotation is a task, and the loop is the task
    // restarting, which WorldRotationTask already does via restartable().
    std::vector<std::string> worlds;
    if (!bot.config().world.empty()) {
        worlds.push_back(bot.config().world);
    }
    for (const char* name : {"FARM", "BLAZE", "PENJORY"}) {
        if (worlds.size() >= 4) {
            break;
        }
        if (std::find(worlds.begin(), worlds.end(), name) == worlds.end()) {
            worlds.emplace_back(name);
        }
    }
    if (worlds.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "auto-warp-loop needs at least one world");
    }
    return std::vector<TaskPtr>{std::make_shared<WorldRotationTask>(worlds)};
}

} // namespace

const std::vector<PresetLibrary::Preset>& PresetLibrary::all() {
    static const std::vector<Preset> presets{
        {"auto-farm", "plant, harvest and replant, then collect what is on the ground",
         buildAutoFarm},
        {"no-tile-farm", "break blocks and collect, never placing anything", buildNoTileFarm},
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