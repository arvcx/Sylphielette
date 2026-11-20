#include "Bot/Automation/Presets.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>

#include "Bot/Bot.hpp"
#include "Bot/Automation/AutoBuyWlTask.hpp"
#include "Bot/Automation/PlaceBreakTask.hpp"
#include "Bot/Automation/DirtFarmTask.hpp"
#include "Bot/Farming/FarmingEngine.hpp"
#include "Bot/Farming/NoTileFarming.hpp"
#include "Core/Logger.hpp"
#include "Game/Inventory/Inventory.hpp"
#include "Game/World/World.hpp"

namespace zephyr::bot {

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
    const auto autoFarm = bot.autoFarmSettings();
    profile.collectGems = !autoFarm.ignoreGems;
    profile.collectEssences = !autoFarm.ignoreEssences;
    profile.blacklist = autoFarm.itemBlacklist;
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
    profile.range = static_cast<int32_t>(std::clamp<int64_t>(range, 1, BotConfig::kMaxCollectRangeTiles));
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
    walkingUid_ = 0;
    stats_ = CollectStats{};
    return Status::ok();
}

bool AutoCollectTask::filtered(const game::DroppedItem& item) const {
    if (item.uid == 0) {
        return true;
    }
    if (!allowedItems_.empty() && std::find(allowedItems_.begin(), allowedItems_.end(),
                                           item.itemId) == allowedItems_.end()) {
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
    if (followBotSettings_) profile_ = collectProfileFrom(bot);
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
        if (filtered(item)) {
            if (item.uid == walkingUid_) {
                walkingUid_ = 0;
                bot.stopWalk();
            }
            ++stats_.skipped;
            continue;
        }
        if (walkingUid_ != 0 && item.uid != walkingUid_) continue;
        const bool currency = item.itemId == kGemItemId || isEssence(item.itemId);
        if (bagFull && !currency) {
            ++stats_.skipped;
            continue;
        }
        ++found;
        if (tileChebyshev(player->x, player->y, item.tileX(), item.tileY()) > range) {
            // Selection range and pickup reach are different settings: walk to
            // every eligible drop, then collect it on arrival.
            walkingUid_ = item.uid;
            // walkPath retains its destination: a paced step or another
            // substep pumps that same walk, and the selected uid never changes.
            const core::Status walked = bot.walkPath(item.tileX(), item.tileY());
            if (pacedOut(walked)) {
                return TaskState::Waiting;
            }
            if (!walked.isOk()) {
                LUM_DEBUG(kSubsystem, "auto-collect: %s (uid %u)",
                          walked.error().toString().c_str(), item.uid);
                walkingUid_ = 0;
                ++stats_.skipped;
            }
            return TaskState::Waiting;
        }
        walkingUid_ = 0;
        if (!collect(bot, item, now)) {
            // Paced out. Stop rather than burning the rest of the tick.
            nextActionAtMs_ = bot.pacer().readyAt(ActionKind::Tile);
            return TaskState::Waiting;
        }
        nextActionAtMs_ = bot.pacer().readyAt(ActionKind::Tile);
        ++sent;
    }

    if (found == 0) {
        walkingUid_ = 0;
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
        auto collector = std::make_shared<AutoCollectTask>(collectProfileFrom(bot), std::vector<uint16_t>{}, true);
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
// AutoFishTask
// ---------------------------------------------------------------------------

namespace {

/// gtools `auto_fish.py` sleeps 0.315..0.519 s after the bite before reeling and
/// 0.261..0.400 s after the reel before throwing again. Both are floors here and
/// the per-bot jitter on the Tile pacer is what spreads a fleet out; a second
/// random source would be two clocks for one action.
constexpr uint64_t kReelDelayMs = 320;
constexpr uint64_t kRecastDelayMs = 280;
/// No bite in this long means the cast missed (the water tile is no longer
/// water, or the bobber was never placed), so throw again rather than wait.
constexpr uint64_t kCastTimeoutMs = 30000;

} // namespace

core::Status AutoFishTask::start(Bot& bot) {
    if (!settings_.configured()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "auto-fish needs a bait item and a water tile")
            .with("bait", std::to_string(settings_.baitItem))
            .with("tile", std::to_string(settings_.tileX) + "," + std::to_string(settings_.tileY));
    }
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "auto-fish needs the bot to be in a world");
    }
    // The bait is a real item and the bag is the only place a real item id comes
    // from, so this is checked here rather than when the queue was built (the
    // preset can be built before the bot has logged in).
    if (!bot.inventory().has(settings_.baitItem)) {
        return Error(ErrorCode::ITEM_NOT_FOUND, "the bot does not carry the fishing bait")
            .with("item", std::to_string(settings_.baitItem));
    }
    phase_ = Phase::Cast;
    nextActionAtMs_ = 0;
    castAtMs_ = 0;
    seenParticleAtMs_ = 0;
    casts_ = 0;
    reels_ = 0;
    failed_ = 0;
    return Status::ok();
}

bool AutoFishTask::isBite(const Bot::ParticleHit& hit, uint64_t castAtMs, int32_t tileX,
                          int32_t tileY) {
    return hit.x == tileX && hit.y == tileY && hit.atMs > castAtMs;
}

TaskState AutoFishTask::update(Bot& bot, uint64_t now) {
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }

    switch (phase_) {
    case Phase::Cast:
    case Phase::Reel: {
        const bool reeling = phase_ == Phase::Reel;
        bot.setActivity(reeling ? ActivityState::Idle : ActivityState::Placing);
        // The cast and the reel are the same packet: the client sends one
        // TileChangeRequest with the bait as `value` and the water tile as the
        // target for each click (gtools `click_packet`, used by both
        // `send_throw_packet` and `send_reel_packet`).
        const core::Status status = bot.place(settings_.tileX, settings_.tileY, settings_.baitItem);
        bot.setActivity(ActivityState::Idle);
        if (pacedOut(status)) {
            // Nothing was sent and the tile is still the target, so the next
            // tick retries the same phase.
            nextActionAtMs_ = now + 50;
            return TaskState::Waiting;
        }
        if (!status.isOk()) {
            ++failed_;
            return TaskState::Failed;
        }
        if (reeling) {
            ++reels_;
            // The catch is in the bag; throw again.
            phase_ = Phase::Cast;
            nextActionAtMs_ = now + kRecastDelayMs;
            return TaskState::Waiting;
        }
        ++casts_;
        castAtMs_ = now;
        // A particle that arrived before this cast belongs to the previous
        // cycle; only a later one is this bobber's bite.
        seenParticleAtMs_ = now;
        phase_ = Phase::WaitForBite;
        return TaskState::Waiting;
    }
    case Phase::WaitForBite: {
        const Bot::ParticleHit hit = bot.lastParticle();
        if (isBite(hit, seenParticleAtMs_, settings_.tileX, settings_.tileY)) {
            seenParticleAtMs_ = hit.atMs;
            phase_ = Phase::Reel;
            nextActionAtMs_ = now + kReelDelayMs;
            return TaskState::Waiting;
        }
        if (now - castAtMs_ >= kCastTimeoutMs) {
            ++failed_;
            phase_ = Phase::Cast;
        }
        return TaskState::Waiting;
    }
    }
    return TaskState::Waiting;
}

void AutoFishTask::stop(Bot& bot) {
    static_cast<void>(bot);
    phase_ = Phase::Cast;
}

core::JsonValue AutoFishTask::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("name", name());
    root.set("bait", static_cast<int64_t>(settings_.baitItem));
    root.set("tile_x", static_cast<int64_t>(settings_.tileX));
    root.set("tile_y", static_cast<int64_t>(settings_.tileY));
    root.set("phase", phase_ == Phase::WaitForBite ? "waiting"
                        : phase_ == Phase::Reel        ? "reeling"
                                                       : "casting");
    root.set("casts", static_cast<int64_t>(casts_));
    root.set("reels", static_cast<int64_t>(reels_));
    root.set("failed", static_cast<int64_t>(failed_));
    return root;
}

// ---------------------------------------------------------------------------
// PresetLibrary
// ---------------------------------------------------------------------------

core::Status MaladyTask::start(Bot& bot) {
    if (settings_.target < 0 || settings_.target >= kAvailableMaladyTargets) {
        return Error(ErrorCode::INVALID_ARGUMENT, "this malady has no verified activity yet");
    }
    const auto active = bot.activeMalady();
    if (!active.empty()) {
        if (active == kMaladyTargets[settings_.target]) return Status::ok();
        return Error(ErrorCode::BOT_INVALID_STATE, "malady already active: " + active);
    }
    const std::string& world = bot.world().name();
    // The two names have to be the same length before they are compared.
    // std::equal() over the world's own range would compare only as many
    // characters as the world name has, so a preset configured for "STARTX"
    // would have matched a bot standing in "START" -- and the task would then
    // have run its cure routine in the wrong world.
    const bool sameWorld =
        bot.hasWorld() && !settings_.world.empty() &&
        world.size() == settings_.world.size() &&
        std::equal(world.begin(), world.end(), settings_.world.begin(),
                   [](unsigned char a, unsigned char b) {
                       return std::toupper(a) == std::toupper(b);
                   });
    if (!sameWorld) {
        return Error(ErrorCode::BOT_NO_WORLD, "enter the world in the malady preset");
    }
    activeWorld_ = world;
    if (settings_.target == 4) {
        fishing_ = std::make_unique<AutoFishTask>(bot.configSnapshot().autoFish);
        return fishing_->start(bot);
    }
    if (settings_.target == 3) {
        if (settings_.chat.empty() || settings_.chat.find_first_of("\r\n|") != std::string::npos) {
            return Error(ErrorCode::INVALID_ARGUMENT, "enter a single-line chat message");
        }
        return Status::ok();
    }
    const auto lock = bot.world().world().readGuard();
    const auto* first = bot.world().world().tile(settings_.x, settings_.y);
    if (first == nullptr ||
        (settings_.target == 0 && (!bot.world().world().isWalkable(settings_.x, settings_.y) ||
                                   !bot.world().world().isWalkable(settings_.otherX, settings_.otherY) ||
                                   (settings_.x == settings_.otherX && settings_.y == settings_.otherY))) ||
        (settings_.target == 1 && !bot.world().world().isDiggable(settings_.x, settings_.y))) {
        return Error(ErrorCode::INVALID_ARGUMENT, "malady preset has an invalid target tile");
    }
    return Status::ok();
}

TaskState MaladyTask::update(Bot& bot, uint64_t now) {
    const auto active = bot.activeMalady();
    if (active == kMaladyTargets[settings_.target]) {
        bot.logGame("Auto Malady complete: " + active);
        stop(bot);
        return TaskState::Completed;
    }
    if (startedAt_ == 0) startedAt_ = now;
    const std::string& worldName = bot.world().name();
    const bool inPresetWorld =
        bot.hasWorld() && worldName.size() == activeWorld_.size() &&
        std::equal(worldName.begin(), worldName.end(), activeWorld_.begin(),
                   [](unsigned char a, unsigned char b) { return std::toupper(a) == std::toupper(b); });
    if (!active.empty() || now - startedAt_ >= 300000 || !inPresetWorld) {
        bot.logGame(active.empty() ? "Auto Malady paused: target not confirmed"
                                   : "Auto Malady paused: " + active);
        stop(bot);
        return TaskState::Failed;
    }
    if (now < nextActionAt_) return TaskState::Waiting;
    const auto* player = bot.localPlayer();
    if (player == nullptr) return TaskState::Waiting;
    core::Status status = Status::ok();
    switch (settings_.target) {
    case 0: {
        int32_t x = secondPoint_ ? settings_.otherX : settings_.x;
        int32_t y = secondPoint_ ? settings_.otherY : settings_.y;
        if (player->x == x && player->y == y) {
            secondPoint_ = !secondPoint_;
            return TaskState::Waiting;
        }
        if (bot.walking()) return TaskState::Waiting;
        status = bot.walkPath(x, y);
        break;
    }
    case 1: {
        {
            const auto lock = bot.world().world().readGuard();
            if (!bot.world().world().isDiggable(settings_.x, settings_.y)) {
                bot.logGame("Auto Malady paused: punch target is gone");
                return TaskState::Failed;
            }
        }
        status = bot.punch(settings_.x, settings_.y);
        break;
    }
    case 2:
        for (const auto& item : bot.world().world().droppedItems()) {
            if (item.itemId != kGemItemId ||
                tileChebyshev(item.tileX(), item.tileY(), settings_.x, settings_.y) > 2) continue;
            if (tileChebyshev(item.tileX(), item.tileY(), player->x, player->y) <= 2) {
                status = bot.collectObject(item.x, item.y, item.uid);
            } else if (!bot.walking()) {
                status = bot.walkPath(item.tileX(), item.tileY());
            }
            break;
        }
        break;
    case 3:
        status = bot.say(settings_.chat);
        if (status.isOk()) nextActionAt_ = now + 15000;
        break;
    case 4: {
        if (!fishing_) return TaskState::Failed;
        // Fishing has no completion of its own: it casts and reels until it is
        // stopped. A terminal state here means the cast packet failed, and
        // reporting that as Completed would claim the malady was acquired.
        const TaskState state = fishing_->update(bot, now);
        if (state == TaskState::Completed || state == TaskState::Failed) {
            bot.logGame("Auto Malady paused: fishing stopped");
            stop(bot);
            return TaskState::Failed;
        }
        return state;
    }
    default:
        return TaskState::Failed;
    }
    if (status.isOk() || pacedOut(status)) return TaskState::Waiting;
    bot.logGame("Auto Malady paused: " + status.error().toString());
    stop(bot);
    return TaskState::Failed;
}

void MaladyTask::stop(Bot& bot) {
    if (fishing_) {
        fishing_->stop(bot);
    }
    bot.stopWalk();
}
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
    return std::vector<TaskPtr>{std::make_shared<AutoCollectTask>(collectProfileFrom(bot), std::vector<uint16_t>{}, true)};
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

Result<std::vector<TaskPtr>> buildAutoFish(const Bot& bot) {
    // The user's own bait and water tile, refusing here as well as at start()
    // so the button can say why before a queue slot is spent.
    const BotConfig::AutoFishSettings& settings = bot.config().autoFish;
    if (!settings.configured()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "auto-fish needs a bait item and a water tile in this bot's settings")
            .with("bait", std::to_string(settings.baitItem))
            .with("tile", std::to_string(settings.tileX) + "," + std::to_string(settings.tileY));
    }
    return std::vector<TaskPtr>{std::make_shared<AutoFishTask>(settings)};
}

Result<std::vector<TaskPtr>> buildAutoBuyWl(const Bot& bot) {
    // The user's own switch and vending world, refusing here as well as at
    // start() so the button can say what is missing before a queue slot is
    // spent (the place-break shape).
    const BotConfig& config = bot.config();
    if (!config.autoBuyWl) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "auto-buy-wl needs auto_buy_wl enabled in this bot's settings")
            .with("enabled", "0");
    }
    if (config.autoBuyWlVendingWorld.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "auto-buy-wl needs a vending world in this bot's settings")
            .with("vending_world", "");
    }
    return std::vector<TaskPtr>{std::make_shared<AutoBuyWlTask>()};
}

Result<std::vector<TaskPtr>> buildPlaceBreak(const Bot& bot) {
    // The user's own mask and block, refusing here as well as at start() so the
    // card can say what is missing before a queue slot is spent.
    const BotConfig& config = bot.config();
    if (config.placeBreakItem == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs a block chosen from the bag")
            .with("item", "0");
    }
    if ((config.placeBreakMask & BotConfig::kPlaceBreakMaskBits) == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs at least one selected tile")
            .with("mask", "0");
    }
    return std::vector<TaskPtr>{std::make_shared<PlaceBreakTask>(
        config.placeBreakItem, config.placeBreakMask, 0, 0)};
}

} // namespace

const std::vector<PresetLibrary::Preset>& PresetLibrary::all() {
    static const std::vector<Preset> presets{
        {"auto-farm", "plant, harvest and replant, then collect what is on the ground",
         buildAutoFarm},        {"no-tile-farm", "break blocks and collect, never placing anything", buildNoTileFarm},
        {"auto-collect", "pick up dropped items in range", buildAutoCollect},
        {"auto-warp-loop", "cycle through the configured worlds and keep farming",
         buildAutoWarpLoop},
        {"auto-fish", "throw bait at the configured water tile and reel when a fish bites",
         buildAutoFish},
        {"place-break", "place the chosen block on the selected tiles and break it again",
         buildPlaceBreak},
        {"dirt-farm", "dig and plant below the White Door, harvest Dirt, and build above",
         [](const Bot&) -> Result<std::vector<TaskPtr>> {
             return std::vector<TaskPtr>{std::make_shared<DirtFarmTask>(DirtFarmTask::Completion{}, true)};
         }},
        {"auto-buy-wl", "buy a world lock from the vending world and drop it", buildAutoBuyWl},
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

} // namespace zephyr::bot
