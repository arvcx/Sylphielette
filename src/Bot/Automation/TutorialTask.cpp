// See TutorialTask.hpp for the capture these facts come from.

#include "Bot/Automation/TutorialTask.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include "Bot/Bot.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"
#include "Game/Inventory/Inventory.hpp"
#include "Game/Players/Player.hpp"
#include "Game/World/World.hpp"

namespace sylphie::bot {

// The ids, verified two ways against the capture (2026-10-30): the values the
// retail client put in its own tile-change packets, and gtools/items.db (v27),
// which maps those ids to these names.
namespace {
constexpr uint16_t kDirt = 2;               ///< placed for "Build/Punch Dirt Blocks"
constexpr uint16_t kDirtSeed = 3;           ///< the dirt tree AND the planted seed
constexpr uint16_t kLava = 4;               ///< "Dig Down and Break Lava Blocks"
constexpr uint16_t kRock = 10;              ///< first splice half (capture L1664)
constexpr uint16_t kRockSeed = 11;          ///< second splice half's seed (L1701)
constexpr uint16_t kCaveBackground = 14;    ///< a BACKGROUND item: punched with fg 0 nearby
constexpr uint16_t kCaveBackgroundSeed = 15;///< spliced next (L1673) and granted free x2
constexpr uint16_t kWrenchItem = 32;        ///< the wrench click, val=32 (capture L2724)
constexpr uint16_t kFirstWorldLock = 9640;  ///< granted free on entry, item id in the lock_edit dialog

/// How long one stage may run before the task gives up on waiting for the
/// server's line and moves on. Long because a deep lava dig is legitimately
/// minutes of paced punches; the seen-title skip keeps a late line harmless.
constexpr uint64_t kStageTimeoutMs = 300000;

uint32_t countOf(const game::Inventory& inventory, uint16_t id) {
    for (const game::Inventory::Entry& entry : inventory.entries()) {
        if (entry.id == id) {
            return entry.count;
        }
    }
    return 0;
}

bool punchOut(Bot& bot, int32_t x, int32_t y, std::string& error) {
    const core::Status st = bot.punch(x, y);
    if (st.isOk()) {
        return true;
    }
    if (!pacedOut(st)) {
        error = st.error().toString();
    }
    return false;
}

bool placeOut(Bot& bot, int32_t x, int32_t y, uint16_t item, std::string& error) {
    const core::Status st = bot.place(x, y, item);
    if (st.isOk()) {
        return true;
    }
    if (!pacedOut(st)) {
        error = st.error().toString();
    }
    return false;
}
} // namespace

const std::array<const char*, TutorialTask::kStageCount> TutorialTask::kStageTitles = {
    "Lock the World",
    "Punch Dirt Trees",
    "Collect Dirt Block",
    "Build Dirt Blocks",
    "Punch Dirt Blocks",
    "Collect Dirt Seeds",
    "Plant Dirt Seeds",
    "Dig Down and Break Rock Blocks",
    "Break Rocks to Collect Rock Seeds",
    "Open Seed Diary",
    "Break Cave Background to Collect Cave Background Seeds",
    "Splice Rock and Cave Background Seeds",
    "Dig Down and Break Lava Blocks",
    "Discover 5 items!",
    "Set your World Lock as a Home",
};

const char* TutorialTask::stageTitle() const noexcept {
    return stage_ < kStageCount ? kStageTitles[stage_] : "done";
}

std::size_t TutorialTask::stageOfTitle(const std::string& title) {
    for (std::size_t i = 0; i < kStageCount; ++i) {
        if (title == kStageTitles[i]) {
            return i;
        }
    }
    return kStageCount;
}

std::string TutorialTask::seedDiaryReturnFields(uint32_t netId) {
    // Capture line 1386, byte for byte: the WrenchMenu embeds netID twice and
    // the answer echoes it twice, then the button's *label*, then the blank
    // final line the client leaves on every dialog answer.
    return "netID|" + std::to_string(netId) + "|\nnetID|" + std::to_string(netId) +
           "|\nbuttonClicked|seed_diary_customization\n\n";
}

std::string TutorialTask::lockHomeReturnFields(int32_t tileX, int32_t tileY) {
    // Capture line 2730: the lock's tile, the Set-as-home button, a blank line
    // (the double \n), then the defaults for every field on that dialog.
    return "tilex|" + std::to_string(tileX) + "|\ntiley|" + std::to_string(tileY) +
           "|\nbuttonClicked|set_as_home_world\n\ncheckbox_public|0\ncheckbox_disable_music|0\n"
           "tempo|100\ncheckbox_disable_music_render|0\nminimum_entry_level|1\n";
}

bool TutorialTask::completionTitleFrom(const std::string& rawLine, std::string& title) {
    static const std::string kTaskMark = "completed the task: ";
    if (const std::size_t mark = rawLine.find(kTaskMark); mark != std::string::npos) {
        std::size_t i = mark + kTaskMark.size();
        // Colour codes: one backtick plus one palette character, e.g. `o.
        while (i + 1 < rawLine.size() && rawLine[i] == '`') {
            i += 2;
        }
        const std::size_t end = rawLine.find('`', i);
        std::string body = rawLine.substr(i, end == std::string::npos ? std::string::npos
                                                                      : end - i);
        while (!body.empty() &&
               (body.back() == '.' || body.back() == '`' || body.back() == ' ')) {
            body.pop_back();
        }
        if (!body.empty()) {
            title = std::move(body);
            return true;
        }
    }
    // "You have completed Welcome to Growtopia questline!" (capture L1362).
    static const std::string kQuestMark = "You have completed ";
    static const std::string kQuestSuffix = " questline!";
    if (rawLine.rfind(kQuestMark, 0) == 0) {
        const std::size_t end = rawLine.find(kQuestSuffix, kQuestMark.size());
        if (end != std::string::npos) {
            title = rawLine.substr(kQuestMark.size(), end - kQuestMark.size()) + " questline";
            return true;
        }
    }
    return false;
}

bool TutorialTask::findNearestForeground(const game::World& world, int32_t px, int32_t py,
                                         int32_t radius, uint16_t fg, int32_t& outX, int32_t& outY) {
    int32_t best = std::numeric_limits<int32_t>::max();
    bool found = false;
    const int32_t minX = std::max(0, px - radius), maxX = std::min(world.width() - 1, px + radius);
    const int32_t minY = std::max(0, py - radius), maxY = std::min(world.height() - 1, py + radius);
    for (int32_t y = minY; y <= maxY; ++y) {
        for (int32_t x = minX; x <= maxX; ++x) {
            const game::Tile* tile = world.tile(x, y);
            if (tile == nullptr || tile->foreground != fg) {
                continue;
            }
            const int32_t d = std::abs(x - px) + std::abs(y - py);
            if (d < best) {
                best = d;
                outX = x;
                outY = y;
                found = true;
            }
        }
    }
    return found;
}

bool TutorialTask::findNearestBackground(const game::World& world, int32_t px, int32_t py,
                                         int32_t radius, uint16_t bg, int32_t& outX, int32_t& outY) {
    int32_t best = std::numeric_limits<int32_t>::max();
    bool found = false;
    const int32_t minX = std::max(0, px - radius), maxX = std::min(world.width() - 1, px + radius);
    const int32_t minY = std::max(0, py - radius), maxY = std::min(world.height() - 1, py + radius);
    for (int32_t y = minY; y <= maxY; ++y) {
        for (int32_t x = minX; x <= maxX; ++x) {
            const game::Tile* tile = world.tile(x, y);
            if (tile == nullptr || tile->background != bg) {
                continue;
            }
            const int32_t d = std::abs(x - px) + std::abs(y - py);
            if (d < best) {
                best = d;
                outX = x;
                outY = y;
                found = true;
            }
        }
    }
    return found;
}

bool TutorialTask::findNearestEmptyOverBackground(const game::World& world, int32_t px, int32_t py,
                                                  int32_t radius, int32_t& outX, int32_t& outY) {
    int32_t best = std::numeric_limits<int32_t>::max();
    bool found = false;
    const int32_t minX = std::max(0, px - radius), maxX = std::min(world.width() - 1, px + radius);
    const int32_t minY = std::max(0, py - radius), maxY = std::min(world.height() - 1, py + radius);
    for (int32_t y = minY; y <= maxY; ++y) {
        for (int32_t x = minX; x <= maxX; ++x) {
            const game::Tile* tile = world.tile(x, y);
            if (tile == nullptr || tile->foreground != 0 || tile->background == 0) {
                continue;
            }
            const int32_t d = std::abs(x - px) + std::abs(y - py);
            if (d < best) {
                best = d;
                outX = x;
                outY = y;
                found = true;
            }
        }
    }
    return found;
}

bool TutorialTask::findForeground(const game::World& world, uint16_t fg, int32_t& outX,
                                  int32_t& outY) {
    for (int32_t y = 0; y < world.height(); ++y) {
        for (int32_t x = 0; x < world.width(); ++x) {
            const game::Tile* tile = world.tile(x, y);
            if (tile != nullptr && tile->foreground == fg) {
                outX = x;
                outY = y;
                return true;
            }
        }
    }
    return false;
}

core::Status TutorialTask::start(Bot& bot) {
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "auto-tutorial needs the tutorial world loaded");
    }
    stageStartedAtMs_ = 0;
    bot.log(core::LogLevel::Info,
            "auto-tutorial: playing the Welcome-to-Growtopia questline (lock, dirt, dig, "
            "seed diary, splice, lava, set home)");
    return Status::ok();
}

TaskState TutorialTask::update(Bot& bot, uint64_t nowMs) {
    if (!bot.hasWorld()) {
        // Between the tutorial world and the menu there is a no-world gap.
        return TaskState::Waiting;
    }
    // The FTUE flag flips off when the server offers the world-select menu
    // (Bot's kOnRequestWorldSelectMenu branch) -- the tutorial ended.
    if (!bot.isFtueSession()) {
        return TaskState::Completed;
    }
    if (stageStartedAtMs_ == 0) {
        stageStartedAtMs_ = nowMs;
    }
    for (const std::string& title : bot.consumeTutorialCompletions()) {
        if (stageOfTitle(title) != kStageCount) {
            seenTitles_.insert(title);
        }
    }
    while (stage_ < kStageCount && seenTitles_.contains(kStageTitles[stage_])) {
        note(bot, "server confirmed '%s'", kStageTitles[stage_]);
        ++stage_;
        subStep_ = 0;
        stageStartedAtMs_ = nowMs;
    }
    if (stage_ >= kStageCount) {
        return TaskState::Completed;
    }
    const char* title = kStageTitles[stage_];
    if (nowMs - stageStartedAtMs_ > kStageTimeoutMs) {
        char message[128];
        std::snprintf(message, sizeof(message),
                      "stage '%s' saw no server confirmation in %llu s; moving on", title,
                      static_cast<unsigned long long>(kStageTimeoutMs / 1000));
        note(bot, "%s", message);
        ++stage_;
        subStep_ = 0;
        stageStartedAtMs_ = nowMs;
        if (stage_ >= kStageCount) {
            return TaskState::Completed;
        }
        title = kStageTitles[stage_];
    }

    bool acted = false;
    switch (stage_) {
    case 0: // Lock the World
        acted = actPlaceLock(bot);
        break;
    case 1: // Punch Dirt Trees
        acted = actPunchForeground(bot, kDirtSeed);
        break;
    case 2: // Collect Dirt Block
        acted = actCollectDrop(bot, kDirt);
        break;
    case 3: // Build Dirt Blocks
        acted = actPlaceItem(bot, kDirt);
        break;
    case 4: // Punch Dirt Blocks
        acted = actPunchForeground(bot, kDirt);
        break;
    case 5: // Collect Dirt Seeds
        acted = actCollectDrop(bot, kDirtSeed);
        break;
    case 6: // Plant Dirt Seeds
        acted = actPlaceItem(bot, kDirtSeed);
        break;
    case 7: // Dig Down and Break Rock Blocks
        acted = actDigDown(bot, kRock);
        break;
    case 8: // Break Rocks to Collect Rock Seeds
        acted = actCollectDrop(bot, kRockSeed);
        break;
    case 9: // Open Seed Diary
        acted = actSeedDiary(bot);
        break;
    case 10: // Break Cave Background to Collect Cave Background Seeds
        acted = actCollectDrop(bot, kCaveBackgroundSeed) || actPunchBackground(bot, kCaveBackground);
        break;
    case 11: // Splice Rock and Cave Background Seeds
        acted = actSplice(bot);
        break;
    case 12: // Dig Down and Break Lava Blocks
        acted = actDigDown(bot, kLava);
        break;
    case 13: // Discover 5 items!  (the remaining dig produces them)
        acted = actDigDown(bot, 0);
        break;
    case 14: // Set your World Lock as a Home
        acted = actSetHome(bot);
        break;
    default:
        return TaskState::Completed;
    }
    static_cast<void>(acted);  // one action per tick either way; the console line is the gate
    return TaskState::Waiting;
}

void TutorialTask::note(Bot& bot, const char* fmt, const char* arg) {
    char buffer[256];
    if (arg != nullptr) {
        std::snprintf(buffer, sizeof(buffer), fmt, arg);
    } else {
        std::snprintf(buffer, sizeof(buffer), "%s", fmt);
    }
    if (lastNoted_ == buffer) {
        return;
    }
    lastNoted_ = buffer;
    bot.log(core::LogLevel::Info, "auto-tutorial [%s]: %s", stageTitle(), buffer);
}

bool TutorialTask::actPlaceLock(Bot& bot) {
    if (countOf(bot.inventory(), kFirstWorldLock) == 0) {
        return false;  // already placed, or not granted -- the server line decides
    }
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    const game::World& world = bot.world().world();
    int32_t x = 0, y = 0;
    if (!findNearestEmptyOverBackground(world, player->x, player->y, 8, x, y)) {
        return false;
    }
    std::string error;
    const bool out = placeOut(bot, x, y, kFirstWorldLock, error);
    if (!out && !error.empty()) {
        note(bot, "placing the lock failed: %s", error.c_str());
    }
    return out;
}

bool TutorialTask::actPunchForeground(Bot& bot, uint16_t fg) {
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    int32_t x = 0, y = 0;
    if (!findNearestForeground(bot.world().world(), player->x, player->y, 8, fg, x, y)) {
        return false;
    }
    std::string error;
    const bool out = punchOut(bot, x, y, error);
    if (!out && !error.empty()) {
        note(bot, "punch failed: %s", error.c_str());
    }
    return out;
}

bool TutorialTask::actPunchBackground(Bot& bot, uint16_t bg) {
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    int32_t x = 0, y = 0;
    if (!findNearestBackground(bot.world().world(), player->x, player->y, 8, bg, x, y)) {
        return false;
    }
    std::string error;
    const bool out = punchOut(bot, x, y, error);
    if (!out && !error.empty()) {
        note(bot, "punch failed: %s", error.c_str());
    }
    return out;
}

bool TutorialTask::actCollectDrop(Bot& bot, uint16_t itemId) {
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    const std::vector<game::DroppedItem> drops = bot.world().world().droppedItems();
    const game::DroppedItem* best = nullptr;
    int32_t bestDist = std::numeric_limits<int32_t>::max();
    for (const game::DroppedItem& drop : drops) {
        if (drop.itemId != itemId) {
            continue;
        }
        const int32_t d = std::abs(drop.tileX() - player->x) + std::abs(drop.tileY() - player->y);
        if (d < bestDist) {
            bestDist = d;
            best = &drop;
        }
    }
    if (best == nullptr) {
        return false;
    }
    const core::Status st = bot.collectObject(best->x, best->y, best->uid);
    if (!st.isOk() && !pacedOut(st)) {
        note(bot, "collect failed: %s", st.error().toString().c_str());
    }
    return st.isOk();
}

bool TutorialTask::actPlaceItem(Bot& bot, uint16_t itemId) {
    if (countOf(bot.inventory(), itemId) == 0) {
        return actCollectDrop(bot, itemId);
    }
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    int32_t x = 0, y = 0;
    if (!findNearestEmptyOverBackground(bot.world().world(), player->x, player->y, 8, x, y)) {
        return false;
    }
    std::string error;
    const bool out = placeOut(bot, x, y, itemId, error);
    if (!out && !error.empty()) {
        note(bot, "place failed: %s", error.c_str());
    }
    return out;
}

bool TutorialTask::actDigDown(Bot& bot, uint16_t breakItem) {
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    const game::World& world = bot.world().world();
    int32_t x = 0, y = 0;
    if (breakItem != 0 &&
        findNearestForeground(world, player->x, player->y, 6, breakItem, x, y)) {
        std::string error;
        const bool out = punchOut(bot, x, y, error);
        if (!out && !error.empty()) {
            note(bot, "punch failed: %s", error.c_str());
        }
        return out;
    }
    // Nothing of the kind in reach: dig straight down, exactly what the retail
    // client did for these steps (the capture's punch list trends straight
    // from y 22 to y 56 through dirt, rock, cave background and lava).
    for (int32_t dy = 1; dy <= 4; ++dy) {
        const game::Tile* tile = world.tile(player->x, player->y + dy);
        if (tile == nullptr) {
            break;
        }
        if (tile->foreground == 0) {
            continue;
        }
        std::string error;
        const bool out = punchOut(bot, player->x, player->y + dy, error);
        if (!out && !error.empty()) {
            note(bot, "dig failed: %s", error.c_str());
        }
        return out;
    }
    return false;
}

bool TutorialTask::actSeedDiary(Bot& bot) {
    if (bot.consumeSeedDiaryShown() || seedDiaryPending_) {
        // The RML Seed Diary is on screen: exactly what `complete_seeddiary_tutorial`
        // answers (capture L1388 -> L1390 -> the "Open Seed Diary" line at L1398).
        const core::Status st = bot.sendTutorialVerb("action|complete_seeddiary_tutorial");
        seedDiaryPending_ = pacedOut(st) || !st.isOk();
        return !seedDiaryPending_;
    }
    const uint32_t netId = static_cast<uint32_t>(bot.localPlayerNetId());
    if (netId == 0) {
        return false;
    }
    if (bot.lastDialog().name == "popup") {
        // The wrench menu itself: click the Seed Diary button (capture L1386).
        const core::Status st = bot.dialogReturn("popup", seedDiaryReturnFields(netId));
        return !pacedOut(st) && st.isOk();
    }
    const core::Status st = bot.wrenchPlayer(netId);
    return !pacedOut(st) && st.isOk();
}

bool TutorialTask::actSplice(Bot& bot) {
    const game::Player* player = bot.localPlayer();
    if (player == nullptr) {
        return false;
    }
    game::Inventory& inventory = bot.inventory();
    const game::World& world = bot.world().world();
    std::string error;
    auto splicePlace = [&](uint16_t item, int32_t& tx, int32_t& ty) -> int {
        // 1 placed, 0 nothing sent (missing item or no tile or paced), -1 error
        if (countOf(inventory, item) == 0) {
            return 0;
        }
        if (tx < 0 &&
            !findNearestEmptyOverBackground(world, player->x, player->y, 8, tx, ty)) {
            return 0;
        }
        if (placeOut(bot, tx, ty, item, error)) {
            return 1;
        }
        return error.empty() ? 0 : -1;
    };
    // Capture ordering: rock (10) then cave-seed (15) on one tile, then rock seed
    // (11) then cave-seed (15) on a second tile (L1664/L1673, L1701/L1706), which
    // the server answers with "New Item Planted: Rock" and "Sign".
    switch (subStep_) {
    case 0: {
        if (spliceTX_ >= 0 && countOf(inventory, kCaveBackgroundSeed) == 0) {
            actCollectDrop(bot, kCaveBackground);
        }
        const int r = splicePlace(kRock, spliceTX_, spliceTY_);
        if (r == 1) {
            subStep_ = 1;
            return true;
        }
        if (countOf(inventory, kRock) == 0) {
            return actCollectDrop(bot, kRock);
        }
        return false;
    }
    case 1: {
        if (countOf(inventory, kCaveBackgroundSeed) == 0) {
            return actCollectDrop(bot, kCaveBackground);
        }
        const int r = splicePlace(kCaveBackgroundSeed, spliceTX_, spliceTY_);
        if (r == 1) {
            subStep_ = 2;
            return true;
        }
        return false;
    }
    case 2: {
        const int r = splicePlace(kRockSeed, spliceUX_, spliceUY_);
        if (r == 1) {
            subStep_ = 3;
            return true;
        }
        if (countOf(inventory, kRockSeed) == 0) {
            return actCollectDrop(bot, kRockSeed);
        }
        return false;
    }
    case 3: {
        if (countOf(inventory, kCaveBackgroundSeed) == 0) {
            return actCollectDrop(bot, kCaveBackground);
        }
        const int r = splicePlace(kCaveBackgroundSeed, spliceUX_, spliceUY_);
        if (r == 1) {
            subStep_ = 4;
            return true;
        }
        return false;
    }
    default:
        return false;
    }
}

bool TutorialTask::actSetHome(Bot& bot) {
    switch (subStep_) {
    case 0: {
        // The Set-Home questline only starts once the client reports the home-door
        // use (capture L2701 -> L2703). It is a one-time text frame per session.
        const core::Status st = bot.sendTutorialVerb("action|on_use_door_tutorial");
        if (pacedOut(st)) {
            return false;
        }
        subStep_ = 1;
        return true;
    }
    case 1: {
        // The door use teleported the player out of the lava band; the capture's
        // next frame is a respawn (L2707).
        const core::Status st = bot.respawn();
        if (pacedOut(st)) {
            return false;
        }
        subStep_ = 2;
        return true;
    }
    case 2: {
        const game::World& world = bot.world().world();
        if (lockTX_ < 0 && !findForeground(world, kFirstWorldLock, lockTX_, lockTY_)) {
            return false;
        }
        const game::Player* player = bot.localPlayer();
        if (player == nullptr) {
            return false;
        }
        // Walk adjacent first, mirroring Bot::wrench's own rule.
        if (!Pathfinder::isAdjacent(world, player->x, player->y, lockTX_, lockTY_)) {
            const core::Status st =
                bot.walkTo(lockTX_ + (lockTX_ >= player->x ? -1 : 1), lockTY_);
            return !pacedOut(st);
        }
        // The wrench click on the lock: item 32 with the PLACE flag (capture L2724).
        const core::Status st =
            bot.sendTileAction(player->x, player->y, lockTX_, lockTY_, kWrenchItem, false);
        if (pacedOut(st)) {
            return false;
        }
        subStep_ = 3;
        return true;
    }
    case 3: {
        const DialogRequest dialog = bot.lastDialog();
        if (dialog.name == "lock_edit") {
            const core::Status st =
                bot.dialogReturn("lock_edit", lockHomeReturnFields(lockTX_, lockTY_));
            if (pacedOut(st)) {
                return false;
            }
            subStep_ = 4;
            return true;
        }
        return false;  // the dialog is still on its way
    }
    default:
        return false;  // home set; the server line and the menu finish the task
    }
}

} // namespace sylphie::bot
