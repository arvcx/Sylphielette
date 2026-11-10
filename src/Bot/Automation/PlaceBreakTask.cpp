#include "Bot/Automation/PlaceBreakTask.hpp"

#include <algorithm>
#include <string>

#include "Bot/Bot.hpp"
#include "Bot/BotActions.hpp"
#include "Core/Logger.hpp"
#include "Game/Items/ItemDatabase.hpp"

namespace zephyr::bot {

namespace {
constexpr const char* kSubsystem = "bot.pnb";

/// How long a sent placement waits for the server to echo the tile back before
/// the cell is tried again. The echo is a type 3 tile change and arrives within
/// a few hundred milliseconds on a live session; a retry inside that window
/// would send a second place onto a tile that already has our block.
constexpr uint64_t kPlaceConfirmMs = 1500;
/// A placement the server never acknowledged is retired after this many tries.
/// That covers a selected cell that cannot be built on (the bot's own tile, a
/// protected tile), which would otherwise be retried once per pass forever.
constexpr int32_t kMaxPlaceFailures = 3;
/// Upper bound on break-above-first punches before PnB carries on anyway. A
/// breakable block (stone, dirt) needs a handful; a lock would need dozens, and
/// the loop must not spend its whole life on it.
constexpr int32_t kMaxAbovePunches = 12;

/// A punch that never left the client must not eat punch budget: the pacer
/// refusal is handled by the caller, and these are the local pre-send refusals
/// (no world, no player, out of reach, not carried). Anything else either
/// succeeded or was handed to the socket, so it counts as a swing.
bool punchWasSent(const core::Status& status) {
    return status.isOk() ||
           (status.error().code() != ErrorCode::INVALID_ARGUMENT &&
            status.error().code() != ErrorCode::PLAYER_NOT_FOUND &&
            status.error().code() != ErrorCode::BOT_NO_WORLD &&
            status.error().code() != ErrorCode::ITEM_NOT_FOUND);
}
} // namespace

PlaceBreakTask::PlaceBreakTask(uint16_t blockItem, uint16_t mask, uint32_t punchDelayMs,
                               uint32_t placeDelayMs)
    : blockItem_(blockItem),
      mask_(static_cast<uint16_t>(mask & BotConfig::kPlaceBreakMaskBits)),
      punchDelayMs_(punchDelayMs == 0 ? 110 : punchDelayMs),
      placeDelayMs_(placeDelayMs == 0 ? 110 : placeDelayMs) {}

std::vector<PlaceBreakTask::CellOffset> PlaceBreakTask::cellsForMask(uint16_t mask) {
    std::vector<CellOffset> cells;
    const uint16_t bits = static_cast<uint16_t>(mask & BotConfig::kPlaceBreakMaskBits);
    for (int32_t row = 0; row < 3; ++row) {
        for (int32_t column = 0; column < 3; ++column) {
            if ((bits & (1u << (row * 3 + column))) == 0) {
                continue;
            }
            cells.push_back(CellOffset{column - 1, row - 1});
        }
    }
    return cells;
}

PlaceBreakTask::CellAction PlaceBreakTask::actionFor(uint16_t foreground, uint16_t blockItem,
                                                     bool haveBlock, int32_t punchesLeft) {
    if (foreground == 0) {
        // Nothing there: place our block, but only while we still carry one.
        return (blockItem != 0 && haveBlock) ? CellAction::Place : CellAction::Skip;
    }
    if (foreground == blockItem) {
        // Our block: break it. A spent budget means the server is not letting
        // this one go, and hammering it would be a packet on every pass forever.
        return punchesLeft > 0 ? CellAction::Punch : CellAction::Skip;
    }
    // A selected tile the user picked is theirs to build on: a seed or stone
    // sitting there (owner rule, same as break-above-first) is punched away
    // with its own budget, then the loop places. Without this a single
    // floating seed ended the whole run in one pass ("no selected tile is
    // free"). A budget spent means skip -- the end-state names it.
    return punchesLeft > 0 ? CellAction::Punch : CellAction::Skip;
}

core::Status PlaceBreakTask::start(Bot& bot) {
    cells_.clear();
    index_ = 0;
    placed_ = 0;
    punched_ = 0;
    cycles_ = 0;
    attempts_ = 0;
    lastAction_ = CellAction::Skip;
    lastTileX_ = 0;
    lastTileY_ = 0;
    nextActionAtMs_ = 0;
    anchorX_ = -1;
    anchorY_ = -1;
    abovePunchesLeft_ = -1;
    aboveSeenForeground_ = 0;
    aboveGiveUpLogged_ = false;

    if (blockItem_ == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT, "place and break needs a block item id");
    }
    if (mask_ == 0) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs at least one selected tile");
    }
    const game::ItemDatabase* items = bot.items();
    const game::ItemDefinition* definition = items != nullptr ? items->find(blockItem_) : nullptr;
    if (definition == nullptr) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break does not know item " + std::to_string(blockItem_))
            .with("item", std::to_string(blockItem_));
    }
    if (definition->actionType != game::itemType::kForegroundBlock) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "item " + std::to_string(blockItem_) + " is not a foreground block")
            .with("item", std::to_string(blockItem_));
    }
    if (!bot.hasWorld()) {
        return Error(ErrorCode::BOT_NO_WORLD, "place and break needs a loaded world");
    }
    if (bot.localPlayer() == nullptr) {
        return Error(ErrorCode::PLAYER_NOT_FOUND, "place and break needs a local player");
    }
    // The item id has to be in the bag: the loop consumes one block per
    // placement and the server will refuse a place it does not own. The card
    // checks the same thing before enabling Start, so this is the engine's own
    // half of the rule rather than a UI courtesy.
    if (!bot.inventory().has(blockItem_)) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "the bot has none of item " + std::to_string(blockItem_) + " in the bag")
            .with("item", std::to_string(blockItem_));
    }
    for (const CellOffset& offset : cellsForMask(mask_)) {
        Cell cell;
        cell.dx = offset.dx;
        cell.dy = offset.dy;
        cells_.push_back(cell);
    }
    if (cells_.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT,
                     "place and break needs at least one selected tile");
    }
    LUM_INFO(kSubsystem, "%s started place and break: block %u on %llu tile(s)",
             bot.name().c_str(), static_cast<unsigned>(blockItem_),
             static_cast<unsigned long long>(cells_.size()));
    return Status::ok();
}

TaskState PlaceBreakTask::update(Bot& bot, uint64_t now) {
    if (!bot.hasWorld() || bot.localPlayer() == nullptr) {
        return TaskState::Failed;
    }
    if (cells_.empty()) {
        return TaskState::Completed;
    }
    if (now < nextActionAtMs_) {
        return TaskState::Waiting;
    }

    const game::Player& player = *bot.localPlayer();
    const game::World& world = bot.world().world();
    if (anchorX_ != player.x || anchorY_ != player.y) {
        anchorX_ = player.x;
        anchorY_ = player.y;
        index_ = 0;
        aboveSeenForeground_ = 0;
        abovePunchesLeft_ = -1;
        aboveGiveUpLogged_ = false;
        for (auto& cell : cells_) {
            cell = Cell{cell.dx, cell.dy};
        }
    }
    // Break-above-first: any foreign block on the tile directly above the bot
    // must go before the place/punch cycle starts on the selected cells.
    // (Owner rule: "jika block di atasnya itu batu atau block lain, break
    // dulu block itu".) Our own block above is left to the normal cycle.
    {
        const int32_t ax = player.x;
        const int32_t ay = player.y - 1;
        const game::Tile* above = world.tile(ax, ay);
        if (above != nullptr && !above->isLock() && !above->isDoor() && !world.isBedrock(ax, ay)) {
            const uint16_t fg = above->foreground;
            if (fg != 0 && fg != blockItem_) {
                if (fg != aboveSeenForeground_) {
                    aboveSeenForeground_ = fg;
                    abovePunchesLeft_ = -1;
                    aboveGiveUpLogged_ = false;
                }
                if (abovePunchesLeft_ < 0) {
                    const int32_t health = std::max<int32_t>(4, world.tileHealth(ax, ay));
                    abovePunchesLeft_ = world.isDiggable(ax, ay) ? health
                                                              : std::min(health, kMaxAbovePunches);
                }
                if (abovePunchesLeft_ > 0) {
                    ++attempts_;
                    lastAction_ = CellAction::Punch;
                    lastTileX_ = ax;
                    lastTileY_ = ay;
                    const core::Status status = bot.punch(ax, ay);
                    if (pacedOut(status)) {
                        return TaskState::Waiting;
                    }
                    if (punchWasSent(status)) {
                        --abovePunchesLeft_;
                    } else {
                        abovePunchesLeft_ = 0;
                    }
                    if (status.isOk()) {
                        ++punched_;
                    } else {
                        LUM_DEBUG(kSubsystem, "%s punch on %d,%d failed: %s", bot.name().c_str(),
                                  ax, ay, status.error().toString().c_str());
                    }
                    nextActionAtMs_ = now + punchDelayMs_;
                    return TaskState::Waiting;
                }
                if (!aboveGiveUpLogged_) {
                    aboveGiveUpLogged_ = true;
                    LUM_INFO(kSubsystem,
                             "%s above tile %d,%d would not break (health %d), continuing with PnB",
                             bot.name().c_str(), ax, ay, world.tileHealth(ax, ay));
                }
            } else {
                aboveSeenForeground_ = fg;
                abovePunchesLeft_ = -1;
                aboveGiveUpLogged_ = false;
            }
        }
    }
    // The bag is re-read every pass: the loop's whole end condition is "the
    // block id the user typed is no longer in the bag", so a cached count would
    // keep placing after the last one was spent.
    const uint32_t stock = bot.inventory().countOf(blockItem_);
    const bool haveBlock = stock > 0;
    bool ourBlock = false;   // a selected tile still holds our block
    bool emptyTile = false;  // a selected tile is empty
    bool wouldNotBreak = false;  // a selected tile holds our block but its punch budget is spent

    for (size_t step = 0; step < cells_.size(); ++step) {
        const size_t cellIndex = (index_ + step) % cells_.size();
        Cell& cell = cells_[cellIndex];
        const int32_t x = player.x + cell.dx;
        const int32_t y = player.y + cell.dy;
        const game::Tile* tile = world.tile(x, y);
        if (tile == nullptr || tile->isLock() || tile->isDoor() || world.isBedrock(x, y)) {
            continue;
        }
        const uint16_t foreground = tile->foreground;
        if (foreground != cell.seenForeground) {
            const bool farmBlockBroke = foreground == 0 && cell.seenForeground == blockItem_;
            // A different tile than the one the bookkeeping described: a fresh
            // punch budget and a fresh placement count.
            cell.seenForeground = foreground;
            cell.punchesLeft = -1;
            cell.placeFailures = 0;
            cell.pendingUntilMs = 0;
            if (farmBlockBroke && cells_.size() > 1) {
                index_ = (cellIndex + 1) % cells_.size();
                return TaskState::Waiting;
            }
        }
        if (cell.pendingUntilMs != 0) {
            if (foreground == blockItem_) {
                cell.pendingUntilMs = 0; // confirmed: the punch comes next
            } else if (now < cell.pendingUntilMs) {
                return TaskState::Waiting;
            } else {
                // Sent, never echoed: the server refused it or the packet was
                // lost. Count it, and try again on a later pass.
                cell.pendingUntilMs = 0;
                if (++cell.placeFailures == kMaxPlaceFailures) {
                    LUM_INFO(kSubsystem,
                             "%s leaving tile %d,%d alone: %d placements were never confirmed",
                             bot.name().c_str(), x, y, kMaxPlaceFailures);
                }
            }
        }
        if (foreground == 0) {
            emptyTile = true;
        } else {
            // Use the full health budget for the farm block and for terrain
            // that pathfinding can dig. Limit attempts on other foregrounds.
            if (cell.punchesLeft < 0) {
                cell.punchesLeft =
                    foreground == blockItem_ || world.isDiggable(x, y)
                        ? std::max<int32_t>(4, world.tileHealth(x, y))
                        : std::min<int32_t>(std::max<int32_t>(4, world.tileHealth(x, y)),
                                            kMaxAbovePunches);
            } else if (cell.punchesLeft == 0) {
                wouldNotBreak = true;
            }
            if (foreground == blockItem_) {
                ourBlock = true;
            }
        }

        // One decision table for the loop, shared with the unit test: an empty
        // tile with a block in the bag is placed on, our own block is punched,
        // anything else is left alone.
        switch (actionFor(foreground, blockItem_, haveBlock, cell.punchesLeft)) {
        case CellAction::Skip:
            continue;
        case CellAction::Place: {
            if (cell.placeFailures >= kMaxPlaceFailures) {
                continue;
            }
            ++attempts_;
            lastAction_ = CellAction::Place;
            lastTileX_ = x;
            lastTileY_ = y;
            const core::Status status = bot.place(x, y, blockItem_);
            if (pacedOut(status)) {
                // Nothing was sent; the same cell is first next tick.
                return TaskState::Waiting;
            }
            if (status.isOk()) {
                ++placed_;
                cell.pendingUntilMs = now + kPlaceConfirmMs;
            } else {
                // A transport refusal (not connected) or a local one (the bag
                // ran out between the check and the call, the target is out of
                // reach, no local player). The first refusal per cell is INFO:
                // "nothing happened" with the reason only in a debug log is
                // unanswerable for the user watching the bot.
                ++cell.placeFailures;
                if (cell.placeFailures == 1) {
                    LUM_INFO(kSubsystem, "%s place on %d,%d failed: %s", bot.name().c_str(), x,
                             y, status.error().toString().c_str());
                } else {
                    LUM_DEBUG(kSubsystem, "%s place on %d,%d failed: %s", bot.name().c_str(), x,
                              y, status.error().toString().c_str());
                }
            }
            // Stay on this tile until the server confirms the placement.
            index_ = status.isOk() ? cellIndex : (cellIndex + 1) % cells_.size();
            nextActionAtMs_ = now + placeDelayMs_;
            return TaskState::Waiting;
        }
        case CellAction::Punch: {
            ++attempts_;
            lastAction_ = CellAction::Punch;
            lastTileX_ = x;
            lastTileY_ = y;
            const core::Status status = bot.punch(x, y);
            if (pacedOut(status)) {
                return TaskState::Waiting;
            }
            // The tile's own health is the server's answer: a punch that broke
            // the block shows up as an empty tile next pass, not as a budget
            // refund. The budget only stops a tile that will not break, and it
            // is only spent on a punch that was actually sent (never on a paced
            // refusal or a local pre-send refusal).
            if (!punchWasSent(status)) {
                cell.punchesLeft = 0;
            } else {
                --cell.punchesLeft;
                if (cell.punchesLeft == 0) {
                    LUM_INFO(kSubsystem,
                             "%s leaving tile %d,%d alone: its block would not break after "
                             "the punch budget ran out (health %d)",
                             bot.name().c_str(), x, y, world.tileHealth(x, y));
                }
            }
            if (status.isOk()) {
                ++punched_;
            } else {
                LUM_DEBUG(kSubsystem, "%s punch on %d,%d failed: %s", bot.name().c_str(), x, y,
                          status.error().toString().c_str());
            }
            // Follow the same block until it breaks, as the dig path does.
            index_ = status.isOk() ? cellIndex : (cellIndex + 1) % cells_.size();
            nextActionAtMs_ = now + punchDelayMs_;
            return TaskState::Waiting;
        }
        }
    }

    ++cycles_;
    index_ = 0;
    {
        // A whole pass with nothing this task may do. Name the reason: it is
        // the difference between "the blocks ran out" (the requested loop) and
        // "somebody else is standing on every selected tile".
        if (!haveBlock && !ourBlock) {
            LUM_INFO(kSubsystem, "%s place and break finished: no block %u left in the bag",
                     bot.name().c_str(), static_cast<unsigned>(blockItem_));
        } else if (!haveBlock) {
            LUM_INFO(kSubsystem,
                     "%s place and break finished: the bag is out and the remaining block(s) "
                     "would not break",
                     bot.name().c_str());
        } else if (wouldNotBreak && !emptyTile) {
            LUM_INFO(kSubsystem,
                     "%s place and break finished: every placed block would not break",
                     bot.name().c_str());
        } else if (!emptyTile) {
            bot.logGame("Farm stopped: select a free tile within reach where the bot can build.");
            LUM_INFO(kSubsystem,
                     "%s place and break finished: no selected tile is free to place on",
                     bot.name().c_str());
        } else {
            bot.logGame("Farm stopped: placement was not confirmed. Check build access and selected tiles.");
            LUM_INFO(kSubsystem,
                     "%s place and break finished: the server refused every selected tile",
                     bot.name().c_str());
        }
        return TaskState::Completed;
    }
}

core::JsonValue PlaceBreakTask::toJson() const {
    core::JsonValue value = core::JsonValue::object();
    value.set("kind", "place-break");
    value.set("item", static_cast<int64_t>(blockItem_));
    value.set("mask", static_cast<int64_t>(mask_));
    value.set("placed", static_cast<int64_t>(placed_));
    value.set("punched", static_cast<int64_t>(punched_));
    value.set("cycles", static_cast<int64_t>(cycles_));
    return value;
}

} // namespace zephyr::bot
