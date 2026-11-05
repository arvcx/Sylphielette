#include "Bot/Farming/FarmingEngine.hpp"

#include <algorithm>
#include <cctype>

#include "Bot/Automation/PlaceBreakTask.hpp"
#include "Bot/Automation/Presets.hpp"
#include "Bot/Bot.hpp"
#include "Core/Logger.hpp"

namespace zephyr::bot {

namespace {

constexpr const char* kSubsystem = "bot.farming";

/// Whether the catalogue says this id is a seed, which is the only thing worth
/// putting in the ground: a seed grows back into what is being farmed, while any
/// other id is a block, a piece of clothing or a tool that gets *placed* and then
/// never harvested. The rule itself lives in `ItemDefinition::isSeedItem()` (odd
/// id, `actionType == kSeed`) so there is one definition of "seed" in the tree.
///
/// This replaced a hand written eight id whitelist that held 16 (Grass, a
/// foreground block) and 130/138/144 (Hot Head, Cyclopean Visor, X-Ray Specs --
/// clothing) next to five real seeds. Auto-farm planted item 16, so it put Grass
/// blocks in the ground and farmed nothing.
bool isSeed(const game::ItemDatabase* items, uint16_t itemId) {
    const game::ItemDefinition* item = items != nullptr ? items->find(itemId) : nullptr;
    return item != nullptr && item->isSeedItem();
}

/// The first seed in the bot's bag, or 0 when it is carrying none. This is the
/// only source of a *real* item id for the farm: the built-in catalogue is a stub
/// whose ids disagree with the shipped items.dat (16 is Fist there and Grass
/// here), so a constant would be planting a guess.
uint16_t firstSeedInBag(const Bot& bot) {
    const game::ItemDatabase* catalogue = bot.items();
    if (catalogue == nullptr) {
        return 0;
    }
    for (const game::Inventory::Entry& entry : bot.inventory().entries()) {
        const game::ItemDefinition* definition = catalogue->find(entry.id);
        if (definition != nullptr && definition->isSeedItem()) {
            return entry.id;
        }
    }
    return 0;
}

/// How long an unknown seed is taken to grow. `ItemDefinition::growTime` comes
/// from items.dat and is real for a real seed; the built-in catalogue is a stub
/// that leaves it 0, so a minute stands in. It is a deliberate timeout, not a
/// measurement: long enough to skip a fresh seedling, short enough that a wrong
/// guess cannot stall a farm.
constexpr uint32_t kUnknownGrowSeconds = 60;

uint64_t growWindowMs(const game::ItemDatabase* items, uint16_t itemId) {
    const game::ItemDefinition* item = items != nullptr ? items->find(itemId) : nullptr;
    const uint32_t seconds =
        item != nullptr && item->growTime != 0 ? item->growTime : kUnknownGrowSeconds;
    return static_cast<uint64_t>(seconds) * 1000ULL;
}

uint32_t tileKey(int32_t x, int32_t y) {
    return (static_cast<uint32_t>(y) & 0xFFFFu) << 16 | (static_cast<uint32_t>(x) & 0xFFFFu);
}

} // namespace

bool GrowthClock::cropReady(const game::Tile& tile, const game::ItemDatabase* items, int32_t x,
                            int32_t y, uint64_t nowMs) {
    const uint32_t key = tileKey(x, y);
    const auto tracked = since_.find(key);
    if (tracked == since_.end()) {
        if (!tile.isSeedling()) {
            return true; // nothing on the tile says it is still growing
        }
        since_.emplace(key, nowMs);
        return false;
    }
    // The entry exists because the tile is a crop that started growing; the flag
    // may or may not have cleared since, and only the seed's own grow time ends
    // the wait.
    return nowMs >= tracked->second + growWindowMs(items, tile.foreground);
}

void GrowthClock::markPlanted(int32_t x, int32_t y, uint64_t nowMs) {
    since_[tileKey(x, y)] = nowMs;
}

core::JsonValue FarmProfile::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("name", name);
    root.set("world", world);
    root.set("target_item", static_cast<int64_t>(targetItem));
    root.set("plant_item", static_cast<int64_t>(plantItem));
    root.set("harvest_tool", static_cast<int64_t>(harvestTool));
    root.set("drop_item", static_cast<int64_t>(dropItem));
    root.set("search_radius", static_cast<int64_t>(searchRadius));
    root.set("max_targets", static_cast<int64_t>(maxTargetsPerCycle));
    root.set("action_delay_ms", static_cast<int64_t>(actionDelayMs));
    root.set("cycle_delay_ms", static_cast<int64_t>(cycleDelayMs));
    root.set("replant", replant);
    root.set("drop_collected", dropCollected);
    root.set("diagonal", followDiagonally);
    root.set("max_cycles", static_cast<int64_t>(maxCycles));
    root.set("stop_when_full", stopWhenFull);
    return root;
}

Result<FarmProfile> FarmProfile::fromJson(const core::JsonValue& value) {
    if (!value.isObject()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "farm profile must be a JSON object");
    }
    FarmProfile profile;
    profile.name = value.getString("name", "default");
    profile.world = value.getString("world", "FARM");
    profile.targetItem = static_cast<uint16_t>(value.getInt("target_item", 0));
    profile.plantItem = static_cast<uint16_t>(value.getInt("plant_item", 0));
    profile.harvestTool = static_cast<uint16_t>(value.getInt("harvest_tool", 0));
    profile.dropItem = static_cast<uint16_t>(value.getInt("drop_item", 0));
    profile.searchRadius = static_cast<int32_t>(value.getInt("search_radius", 12));
    profile.maxTargetsPerCycle = static_cast<int32_t>(value.getInt("max_targets", 4));
    profile.actionDelayMs = static_cast<uint32_t>(value.getInt("action_delay_ms", 110));
    profile.cycleDelayMs = static_cast<uint32_t>(value.getInt("cycle_delay_ms", 600));
    profile.replant = value.getBool("replant", true);
    profile.dropCollected = value.getBool("drop_collected", false);
    profile.followDiagonally = value.getBool("diagonal", true);
    profile.maxCycles = static_cast<uint32_t>(value.getInt("max_cycles", 0));
    profile.stopWhenFull = value.getBool("stop_when_full", true);
    return profile;
}

// ---------------------------------------------------------------------------
// FarmingTask
// ---------------------------------------------------------------------------

core::Status FarmingTask::start(Bot& bot) {
    // The seed is resolved once, here, before a single tile is looked at.
    //
    //  * an unset id (0) takes the first seed in the bag. Resolved at start
    //    rather than when the profile is built, so auto-farm can be queued before
    //    the bot has logged in and received its inventory.
    //  * an id that the catalogue does not call a seed is refused. The profile
    //    comes from config, and a block here would be placed on every empty tile
    //    in range and then never harvested: the farm would look like it worked
    //    while farming nothing. Refusing rather than substituting keeps a caller's
    //    explicit choice from being silently ignored.
    //  * nothing to plant is said out loud instead of farming air.
    if (profile_.replant) {
        if (profile_.plantItem == 0) {
            profile_.plantItem = firstSeedInBag(bot);
        }
        if (!isSeed(bot.items(), profile_.plantItem)) {
            return Error(ErrorCode::INVALID_ARGUMENT,
                         profile_.plantItem == 0
                             ? std::string("farming needs a seed in the bag")
                             : "farming replants seeds only; item " +
                                   std::to_string(profile_.plantItem) + " is not a seed")
                .with("item", std::to_string(profile_.plantItem));
        }
        if (profile_.targetItem == 0) {
            // A planted tile keeps the seed in `foreground` while it grows -- that
            // is what the world renderer draws the tree from -- so the thing to
            // harvest is the seed that was planted.
            profile_.targetItem = profile_.plantItem;
        }
    }
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "farming needs a loaded world");
    }
    if (!bot.world().name().empty() && !profile_.world.empty() &&
        bot.world().name() != profile_.world) {
        LUM_INFO(kSubsystem, "farming profile expects world '%s' but the bot is in '%s'",
                 profile_.world.c_str(), bot.world().name().c_str());
    }
    queue_.clear();
    currentPass_.clear();
    growth_.clear();
    passIndex_ = 0;
    stats_ = FarmStats{};
    planting_ = false;
    waiting_ = false;
    nextActionAtMs_ = 0;
    currentItem_ = profile_.targetItem;
    return Status::ok();
}

void FarmingTask::stop(Bot& bot) {
    static_cast<void>(bot);
    queue_.clear();
    currentPass_.clear();
    growth_.clear();
    passIndex_ = 0;
}

TaskState FarmingTask::update(Bot& bot, uint64_t now) {
    if (!bot.hasWorld()) {
        return TaskState::Waiting;
    }
    if (profile_.stopWhenFull && bot.inventory().isFull()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }

    if (currentPass_.empty() || passIndex_ >= currentPass_.size()) {
        // Build a new pass: collect everything worth harvesting, then replant.
        currentPass_.clear();
        const game::Player* player = bot.localPlayer();
        if (player == nullptr) {
            return TaskState::Waiting;
        }
        const game::World& world = bot.world().world();
        // Whether a seed is available to plant at all, asked once per pass rather
        // than once per tile in it.
        const bool canPlant = isSeed(bot.items(), profile_.plantItem);
        for (int32_t dy = -profile_.searchRadius; dy <= profile_.searchRadius; ++dy) {
            for (int32_t dx = -profile_.searchRadius; dx <= profile_.searchRadius; ++dx) {
                if (!profile_.followDiagonally && dx != 0 && dy != 0) {
                    continue;
                }
                const int32_t x = player->x + dx;
                const int32_t y = player->y + dy;
                const game::Tile* tile = world.tile(x, y);
                if (tile == nullptr) {
                    continue;
                }
                const bool isTarget =
                    profile_.targetItem != 0 && tile->foreground == profile_.targetItem &&
                    growth_.cropReady(*tile, bot.items(), x, y, now);
                const bool needsPlant = profile_.replant && tile->foreground == 0 &&
                                        canPlant && tile->background != 0;
                if (isTarget || needsPlant) {
                    currentPass_.push_back(Target{x, y});
                }
                if (currentPass_.size() >= static_cast<size_t>(profile_.maxTargetsPerCycle) * 2) {
                    break;
                }
            }
        }
        passIndex_ = 0;
        ++stats_.cycles;
        if (currentPass_.empty()) {
            nextActionAtMs_ = now + profile_.cycleDelayMs;
            if (profile_.maxCycles != 0 && stats_.cycles >= profile_.maxCycles) {
                return TaskState::Completed;
            }
            return TaskState::Waiting;
        }
    }

    const Target target = currentPass_[passIndex_];
    const game::Tile* tile = bot.world().world().tile(target.x, target.y);
    if (tile == nullptr) {
        ++passIndex_;
        return TaskState::Waiting;
    }

    planting_ = tile->foreground == 0;
    currentItem_ = planting_ ? profile_.plantItem : profile_.targetItem;

    // The pass was built from the map, and the map moves: another player can
    // break or replace the crop before this tile's turn arrives. Acting on what
    // the pass *remembered* punches a tile that no longer holds the target, so
    // the live tile decides (auto_break re-reads the block before every action
    // for the same reason).
    if (!planting_ && profile_.targetItem != 0 && tile->foreground != profile_.targetItem) {
        ++passIndex_;
        return TaskState::Waiting;
    }

    const TaskState state = planting_ ? plant(bot, target, now) : collectOrHarvest(bot, target, now);
    if (isTerminal(state)) {
        ++passIndex_;
    }
    // Completing one tile is a step in a farm, not the end of the task. A
    // terminal result only ends the farm when there are no seeds or the bag is
    // full; otherwise the next tick advances to the next target.
    if (state == TaskState::Completed &&
        !(planting_ && !bot.inventory().has(profile_.plantItem)) &&
        !bot.inventory().isFull()) {
        return TaskState::Waiting;
    }
    return state;
}

TaskState FarmingTask::collectOrHarvest(Bot& bot, const Target& target, uint64_t now) {
    static_cast<void>(now);
    if (bot.inventory().isFull()) {
        if (!profile_.dropCollected || profile_.dropItem == 0) {
            return TaskState::Completed;
        }
        if (bot.localPlayer() != nullptr) {
            // `pacedOut` is true for a refusal, so the old `!pacedOut(...)` test
            // counted a *successful* drop as a failure and never counted a
            // refused one -- the two cases were exactly inverted.
            const core::Status dropped = bot.drop(profile_.dropItem);
            if (!pacedOut(dropped) && !dropped.isOk()) {
                ++stats_.failed;
            }
        }
    }

    // A crop is a foreground tile. Walking onto it neither harvests nor
    // collects it; punch through the normal tile pacer and reach checks.
    bot.setActivity(ActivityState::Farming);
    core::Status status = bot.punch(target.x, target.y);
    if (pacedOut(status)) {
        // The pacer refused: nothing was sent and the target is still valid.
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        ++stats_.failed;
        LUM_DEBUG(kSubsystem, "punch at %d,%d failed: %s", target.x, target.y,
                  status.error().toString().c_str());
        return TaskState::Failed;
    }
    ++stats_.collected;
    nextActionAtMs_ = now + profile_.actionDelayMs;
    return TaskState::Completed;
}

TaskState FarmingTask::plant(Bot& bot, const Target& target, uint64_t now) {
    if (!bot.inventory().has(profile_.plantItem)) {
        return TaskState::Completed; // nothing to plant with: end the pass
    }
    if (!bot.world().isWalkable(target.x, target.y)) {
        ++passIndex_;
        return TaskState::Waiting;
    }

    bot.setActivity(ActivityState::Replanting);
    core::Status status = bot.place(target.x, target.y, profile_.plantItem);
    if (pacedOut(status)) {
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        ++stats_.failed;
        return TaskState::Failed;
    }
    ++stats_.planted;
    growth_.markPlanted(target.x, target.y, now);
    nextActionAtMs_ = now + profile_.actionDelayMs;
    return TaskState::Completed;
}

core::JsonValue FarmingTask::toJson() const {
    core::JsonValue root = profile_.toJson();
    root.set("cycles", static_cast<int64_t>(stats_.cycles));
    root.set("collected", static_cast<int64_t>(stats_.collected));
    root.set("planted", static_cast<int64_t>(stats_.planted));
    root.set("failed", static_cast<int64_t>(stats_.failed));
    root.set("current_item", static_cast<int64_t>(currentItem_));
    root.set("pass", static_cast<int64_t>(currentPass_.size()));
    root.set("index", static_cast<int64_t>(passIndex_));
    return root;
}

// ---------------------------------------------------------------------------
// WorldRotationTask
// ---------------------------------------------------------------------------

WorldRotationTask::WorldRotationTask(std::vector<std::string> worlds, uint32_t dwellMs)
    : worlds_(std::move(worlds)), dwellMs_(dwellMs == 0 ? 30000 : dwellMs) {}

core::Status WorldRotationTask::start(Bot& bot) {
    if (worlds_.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "world rotation has no worlds");
    }
    // The index is positioned on the world the bot is already heading to, and
    // nothing is sent.
    //
    // The old code sent a join for worlds_[0] unconditionally. That was wrong
    // in two ways: the bot has just launched and is already joining its
    // configured world, so this asked for a second world load on top of the
    // first; and if that configured world *was* worlds_[0] the request was a
    // no-op the server would answer with a full world load anyway.
    //
    // Positioning instead of sending means the first rotation happens one dwell
    // after the bot settles, which is what "rotate every 30s" means.
    index_ = 0;
    const std::string current = bot.world().name();
    if (!current.empty()) {
        for (size_t i = 0; i < worlds_.size(); ++i) {
            if (worlds_[i] == current) {
                index_ = i;
                break;
            }
        }
    }
    joinedAtMs_ = 0;
    return Status::ok();
}

TaskState WorldRotationTask::update(Bot& bot, uint64_t now) {
    if (joinedAtMs_ == 0) {
        joinedAtMs_ = now;
        return TaskState::Waiting;
    }
    if (now - joinedAtMs_ < dwellMs_) {
        return TaskState::Waiting;
    }

    const size_t next = (index_ + 1) % worlds_.size();
    // Through warp(), not joinWorld(): a rotation is a stream of world changes
    // and has to ride the Warp pacer clock. dwellMs_ is the *intended* spacing,
    // and dwellMs_ shorter than the pacer allows would otherwise turn into a
    // join every single tick.
    //
    // remember = false: the rotation owns this list, and writing the target into
    // the bot's saved config would make a later reconnect land on whichever
    // world happened to be visited last.
    const core::Status status = bot.warpForAutomation(worlds_[next]);

    // A paced-out warp is not a failure and the index must not move: nothing was
    // sent and the bot is still where it was, so the next tick asks for the same
    // world. Advancing here is what the old code did, and it silently skipped
    // every world that was refused.
    if (pacedOut(status)) {
        return TaskState::Waiting;
    }
    if (!status.isOk()) {
        return TaskState::Failed;
    }
    // Only now, after the request is known to be out.
    index_ = next;
    joinedAtMs_ = 0;
    return TaskState::Waiting;
}

// ---------------------------------------------------------------------------
// FarmRotationTask
// ---------------------------------------------------------------------------

RotationPlan rotationPlanFromConfig(const BotConfig& config) {
    RotationPlan plan;
    plan.farms = config.rotationWorlds;
    plan.homeWorld = config.rotationHomeWorld;
    plan.seedStorageWorld = config.rotationSeedStorageWorld;
    plan.blockId = config.rotationBlockId;
    plan.seedId = config.rotationSeedId;
    plan.farmSeconds = config.rotationFarmSeconds;
    plan.homeSeconds = config.rotationHomeSeconds;
    plan.seedDropAmount = config.rotationSeedDropAmount;
    return plan;
}

namespace {
std::string worldPart(std::string_view name) {
    const size_t door = name.find(':');
    std::string world(name.substr(0, door));
    std::transform(world.begin(), world.end(), world.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return world;
}
} // namespace

core::Status FarmRotationTask::start(Bot& bot) {
    if (plan_.farms.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "rotation needs at least one farm world");
    }
    for (const std::string& world : plan_.farms) {
        if (worldPart(world).empty()) {
            return Error(ErrorCode::INVALID_ARGUMENT, "rotation contains an empty farm world");
        }
    }
    const game::ItemDefinition* seed = bot.items() != nullptr ? bot.items()->find(plan_.seedId) : nullptr;
    if (seed == nullptr || !seed->isSeedItem()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "rotation needs a valid seed item ID");
    }
    plan_.farmSeconds = std::clamp(plan_.farmSeconds, 30u, 3600u);
    plan_.homeSeconds = std::clamp(plan_.homeSeconds, 10u, 3600u);
    plan_.seedDropAmount = std::clamp(plan_.seedDropAmount, 1u, 200u);
    farmIndex_ = 0;
    enter(Phase::Farm, 0);
    LUM_INFO(kSubsystem, "%s started farm rotation across %llu world(s)", bot.name().c_str(),
             static_cast<unsigned long long>(plan_.farms.size()));
    return Status::ok();
}

void FarmRotationTask::enter(Phase phase, uint64_t) {
    phase_ = phase;
    phaseAtMs_ = 0;
    warpRequestedAtMs_ = 0;
    warpFailed_ = false;
    dropRequested_ = false;
    worker_.reset();
    collector_.reset();
}

void FarmRotationTask::nextFarm(uint64_t now) {
    farmIndex_ = (farmIndex_ + 1) % plan_.farms.size();
    enter(Phase::Farm, now);
}

uint32_t FarmRotationTask::seedCount(const Bot& bot) const {
    for (const game::Inventory::Entry& entry : bot.inventory().entries()) {
        if (entry.id == plan_.seedId) return entry.count;
    }
    return 0;
}

bool FarmRotationTask::worldReady(Bot& bot, std::string_view target, uint64_t now) {
    if (bot.hasWorld() && worldPart(bot.world().name()) == worldPart(target)) {
        warpRequestedAtMs_ = 0;
        return true;
    }
    if (warpRequestedAtMs_ != 0) {
        if (now - warpRequestedAtMs_ > 45000) warpFailed_ = true;
        return false;
    }
    if (bot.state() == BotState::EnteringWorld) return false;
    const core::Status sent = bot.warpForAutomation(target);
    if (pacedOut(sent)) return false;
    if (!sent.isOk()) {
        LUM_WARN(kSubsystem, "rotation warp to %s failed: %s", std::string(target).c_str(),
                 sent.error().toString().c_str());
        warpFailed_ = true;
        return false;
    }
    warpRequestedAtMs_ = now;
    return false;
}

TaskState FarmRotationTask::update(Bot& bot, uint64_t now) {
    if (!isOnline(bot.state())) return TaskState::Waiting;
    const std::string& target = phase_ == Phase::Farm ? plan_.farms[farmIndex_]
        : phase_ == Phase::Home ? plan_.homeWorld : plan_.seedStorageWorld;
    if (!worldReady(bot, target, now)) {
        return warpFailed_ ? TaskState::Failed : TaskState::Waiting;
    }
    if (phaseAtMs_ == 0) phaseAtMs_ = now;

    if (phase_ == Phase::SeedStorage) {
        const uint32_t count = seedCount(bot);
        if (count <= plan_.seedDropAmount ||
            (dropRequested_ && (count < seedsBeforeDrop_ || now - phaseAtMs_ > 10000))) {
            if (!plan_.homeWorld.empty() && plan_.blockId != 0 &&
                bot.inventory().has(plan_.blockId)) enter(Phase::Home, now);
            else nextFarm(now);
            return TaskState::Waiting;
        }
        if (!dropRequested_) {
            // Keep a reserve for planting in the next farm world.
            const core::Status dropped = bot.drop(plan_.seedId, count - plan_.seedDropAmount);
            if (pacedOut(dropped)) return TaskState::Waiting;
            if (!dropped.isOk()) return TaskState::Failed;
            seedsBeforeDrop_ = count;
            dropRequested_ = true;
        }
        return TaskState::Waiting;
    }

    if (worker_ == nullptr) {
        if (phase_ == Phase::Farm) {
            FarmProfile profile;
            profile.name = "rotation";
            profile.world = worldPart(target);
            profile.targetItem = plan_.seedId;
            profile.plantItem = plan_.seedId;
            profile.stopWhenFull = true;
            worker_ = std::make_unique<FarmingTask>(std::move(profile));
            if (bot.config().autoFarm.autoCollect) {
                CollectProfile collect;
                collect.range = bot.config().collectRangeTiles;
                collect.collectGems = !bot.config().autoFarm.ignoreGems;
                collect.collectEssences = !bot.config().autoFarm.ignoreEssences;
                collector_ = std::make_unique<AutoCollectTask>(std::move(collect));
                if (!collector_->start(bot).isOk()) collector_.reset();
            }
        } else {
            const uint16_t mask = bot.config().placeBreakMask != 0 ? bot.config().placeBreakMask : 0x07;
            worker_ = std::make_unique<PlaceBreakTask>(plan_.blockId, mask);
        }
        const core::Status started = worker_->start(bot);
        if (!started.isOk()) {
            LUM_WARN(kSubsystem, "rotation phase could not start: %s", started.error().toString().c_str());
            return TaskState::Failed;
        }
    }

    const TaskState step = worker_->update(bot, now);
    if (collector_ != nullptr) static_cast<void>(collector_->update(bot, now));
    if (step == TaskState::Failed) return TaskState::Failed;
    const uint64_t duration = static_cast<uint64_t>(phase_ == Phase::Farm
        ? plan_.farmSeconds : plan_.homeSeconds) * 1000u;
    if (step != TaskState::Completed && now - phaseAtMs_ < duration) return TaskState::Waiting;

    worker_->stop(bot);
    if (collector_ != nullptr) collector_->stop(bot);
    if (phase_ == Phase::Home) {
        nextFarm(now);
    } else if (!plan_.seedStorageWorld.empty() && seedCount(bot) >= plan_.seedDropAmount) {
        enter(Phase::SeedStorage, now);
    } else if (!plan_.homeWorld.empty() && plan_.blockId != 0 &&
               bot.inventory().has(plan_.blockId)) {
        enter(Phase::Home, now);
    } else {
        nextFarm(now);
    }
    return TaskState::Waiting;
}

void FarmRotationTask::stop(Bot& bot) {
    if (worker_ != nullptr) worker_->stop(bot);
    if (collector_ != nullptr) collector_->stop(bot);
    worker_.reset();
    collector_.reset();
}

core::JsonValue FarmRotationTask::toJson() const {
    core::JsonValue state = core::JsonValue::object();
    state.set("phase", phase_ == Phase::Farm ? "farm" : phase_ == Phase::Home ? "home" : "storage");
    state.set("farm_index", static_cast<int64_t>(farmIndex_));
    state.set("farm_count", static_cast<int64_t>(plan_.farms.size()));
    return state;
}

// ---------------------------------------------------------------------------
// ReplantTask
// ---------------------------------------------------------------------------

ReplantTask::ReplantTask(uint16_t plantItem, int32_t radius, uint32_t actionDelayMs)
    : plantItem_(plantItem),
      // Radius 1 is a 3x3 square around the bot and is the ceiling on purpose:
      // the loop below is a *square* (-r..+r), so radius 2 is already 5x5 and
      // radius 6 (what the panel used to pass) was a 13x13 sweep. A bot that
      // sweeps that far replants tiles it is not standing on and burns actions
      // the pacer then refuses. Clamping here rather than at the call site means
      // no caller can reintroduce the wide sweep.
      radius_(std::clamp(radius, 0, 1)),
      actionDelayMs_(actionDelayMs == 0 ? 110 : actionDelayMs) {}

core::Status ReplantTask::start(Bot& bot) {
    tiles_.clear();
    index_ = 0;
    planted_ = 0;
    // A tile is planted, not built: the seed goes into the ground and grows back
    // into what is being farmed. A block id here would be placed once and never
    // harvested, so the task would look like it worked while farming nothing --
    // which is exactly what the panel used to do with item 16 (Grass).
    if (!isSeed(bot.items(), plantItem_)) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "replant plants seeds only; item " + std::to_string(plantItem_) +
                         " is not a seed")
            .with("item", std::to_string(plantItem_));
    }
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "replant needs a loaded world");
    }
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "replant needs a local player");
    }
    const game::World& world = bot.world().world();
    for (int32_t dy = -radius_; dy <= radius_; ++dy) {
        for (int32_t dx = -radius_; dx <= radius_; ++dx) {
            const int32_t x = player->x + dx;
            const int32_t y = player->y + dy;
            const game::Tile* tile = world.tile(x, y);
            if (tile != nullptr && tile->foreground == 0 && tile->background != 0 &&
                world.isWalkable(x, y)) {
                tiles_.emplace_back(x, y);
            }
        }
    }
    return Status::ok();
}

TaskState ReplantTask::update(Bot& bot, uint64_t now) {
    if (index_ >= tiles_.size()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }
    if (!bot.inventory().has(plantItem_)) {
        return TaskState::Completed;
    }
    // index_ only advances once the action actually went out. A paced-out place
    // leaves the tile in front of the cursor so the next tick retries the same
    // tile instead of silently skipping it.
    const auto [x, y] = tiles_[index_];
    // Somebody filled this tile since start(): placing now would replace their
    // block, which is the case auto_break refuses before every place.
    if (const game::Tile* live = bot.world().world().tile(x, y);
        live == nullptr || live->foreground != 0) {
        ++index_;
        return TaskState::Waiting;
    }
    bot.setActivity(ActivityState::Replanting);
    const core::Status status = bot.place(x, y, plantItem_);
    if (pacedOut(status)) {
        nextActionAtMs_ = now + actionDelayMs_;
        return TaskState::Waiting;
    }
    ++index_;
    if (!status.isOk()) {
        return TaskState::Failed;
    }
    ++planted_;
    nextActionAtMs_ = now + actionDelayMs_;
    return TaskState::Waiting;
}

// ---------------------------------------------------------------------------
// WaitTask
// ---------------------------------------------------------------------------

core::Status WaitTask::start(Bot& bot) {
    static_cast<void>(bot);
    startedAtMs_ = 0;
    return Status::ok();
}

TaskState WaitTask::update(Bot& bot, uint64_t now) {
    static_cast<void>(bot);
    if (startedAtMs_ == 0) {
        startedAtMs_ = now;
        return TaskState::Waiting;
    }
    return (now - startedAtMs_ >= durationMs_) ? TaskState::Completed : TaskState::Waiting;
}

} // namespace zephyr::bot
