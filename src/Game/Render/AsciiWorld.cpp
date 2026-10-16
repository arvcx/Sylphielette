#include "Game/Render/AsciiWorld.hpp"

#include <algorithm>
#include <cstdio>

#include "Game/Items/ItemDatabase.hpp"

namespace sylphie::game {

namespace {

/// Ids that need no catalogue to be recognised, because the game itself gives
/// them a fixed meaning. These match GTBot-JS's glyph tables (src/game/minimap.js
/// fgGlyph/bgGlyph), so the two renderers agree without sharing a table.
constexpr uint16_t kBedrockId = 5;
constexpr uint16_t kWaterA = 10;
constexpr uint16_t kWaterB = 531;
constexpr uint16_t kLavaA = 11;
constexpr uint16_t kLavaB = 496;
constexpr uint16_t kLavaC = 550;

/// Letter used for the n-th other player. Beyond the alphabet it wraps, which
/// is visible as a duplicate but still distinguishes positions.
char otherPlayerGlyph(size_t index) noexcept {
    static constexpr char kLetters[] = "abcdefghijklmnopqrstuvwxyz";
    constexpr size_t count = sizeof(kLetters) - 1;
    return kLetters[index % count];
}

/// Out of bounds is drawn as a space rather than clipped: a row that is short
/// hides the fact that the world ended, which is exactly the thing being
/// checked.
constexpr char kOutOfBounds = ' ';

} // namespace

char glyphFor(TileMark mark) noexcept {
    switch (mark) {
    case TileMark::Air: return '.';
    case TileMark::Soil: return '"';
    case TileMark::Rock: return '#';
    case TileMark::Bedrock: return 'X';
    case TileMark::Liquid: return '~';
    case TileMark::Wood: return '|';
    case TileMark::Foliage: return '*';
    case TileMark::Metal: return '=';
    case TileMark::Cloth: return ':';
    case TileMark::Glass: return '-';
    case TileMark::Door: return '+';
    case TileMark::Sign: return 'S';
    case TileMark::Lock: return 'L';
    case TileMark::Seed: return 'o';
    case TileMark::Generic: return '+';
    }
    return ' ';
}

std::string_view nameOf(TileMark mark) noexcept {
    switch (mark) {
    case TileMark::Air: return "air";
    case TileMark::Soil: return "soil";
    case TileMark::Rock: return "rock";
    case TileMark::Bedrock: return "bedrock";
    case TileMark::Liquid: return "liquid";
    case TileMark::Wood: return "wood";
    case TileMark::Foliage: return "foliage";
    case TileMark::Metal: return "metal";
    case TileMark::Cloth: return "cloth";
    case TileMark::Glass: return "glass";
    case TileMark::Door: return "door";
    case TileMark::Sign: return "sign";
    case TileMark::Lock: return "lock";
    case TileMark::Seed: return "seed";
    case TileMark::Generic: return "block";
    }
    return "block";
}

TileMark markFor(const Tile& tile, const ItemDatabase* items) noexcept {
    const uint16_t id = tile.foreground;

    if (tile.extraKind == tileExtra::kDoor || tile.extraKind == tileExtra::kVipEntrance ||
        tile.extraKind == tileExtra::kFriendsEntrance) {
        return TileMark::Door;
    }
    if (tile.extraKind == tileExtra::kSign) {
        return TileMark::Sign;
    }
    if (tile.extraKind == tileExtra::kLock) {
        return TileMark::Lock;
    }
    if (tile.extraKind == tileExtra::kSeed) {
        return TileMark::Seed;
    }

    if (id == 0) {
        // Air is only air when nothing is behind it either. A background block
        // with air in front is still a wall to look at, and drawing it as empty
        // would hide exactly the structure a person is looking for.
        return tile.background == 0 ? TileMark::Air : TileMark::Generic;
    }
    if (id == kBedrockId) {
        return TileMark::Bedrock;
    }
    if (id == kWaterA || id == kWaterB || id == kLavaA || id == kLavaB || id == kLavaC) {
        return TileMark::Liquid;
    }

    if (items == nullptr) {
        return TileMark::Generic;
    }
    const ItemDefinition* definition = items->find(id);
    if (definition == nullptr) {
        return TileMark::Generic;
    }

    switch (definition->actionType) {
    case itemType::kWrench:
    case itemType::kSeed:
        return TileMark::Foliage;
    case itemType::kDoor:
    case itemType::kLock:
        // Reached only when the tile carries no extra data, which is how a
        // placed-but-unowned door arrives. The extra kind is checked first.
        return TileMark::Door;
    case itemType::kForegroundBlock:
    case itemType::kBackgroundBlock: {
        // Both are "a block"; which mark it gets comes from the material and the
        // collision type, which is what the catalogue actually tells us.
        if (definition->collisionType == 4) {
            // A platform: thin, walkable, and drawn differently so a route over
            // it is visible in the text.
            return TileMark::Cloth;
        }
        if (definition->material == 1 || definition->material == 3) {
            return TileMark::Wood;
        }
        if (definition->material == 8) {
            return TileMark::Metal;
        }
        if (definition->material == 10 || definition->material == 11) {
            return TileMark::Liquid;
        }
        if (definition->material == 7) {
            return TileMark::Glass;
        }
        if (definition->material == 2) {
            return TileMark::Soil;
        }
        return TileMark::Rock;
    }
    default:
        break;
    }

    if (definition->category == ItemCategory::Block) {
        return TileMark::Generic;
    }
    return TileMark::Generic;
}

void renderAsciiWorld(const World& world, const AsciiView& view, const ItemDatabase* items,
                      const PlayerManager* players, AsciiFrame& frame) {
    frame.rows.clear();
    frame.overlayRows.clear();
    frame.players.clear();
    frame.drops.clear();
    frame.world = world.name();

    if (!world.loaded()) {
        frame.rows.emplace_back();
        frame.overlayRows.emplace_back();
        return;
    }

    // One guard for the whole grid. Per tile would mean taking a shared lock a
    // few hundred times per frame and would interleave with tile updates, giving
    // a frame that is half old and half new.
    const auto guard = world.readGuard();

    const int32_t columns = std::max(1, view.columns);
    const int32_t rows = std::max(1, view.rows);
    const int32_t left = view.centerX - columns / 2;
    const int32_t top = view.centerY - rows / 2;

    frame.rows.reserve(static_cast<size_t>(rows));
    for (int32_t row = 0; row < rows; ++row) {
        std::string line;
        line.reserve(static_cast<size_t>(columns));
        for (int32_t column = 0; column < columns; ++column) {
            const int32_t x = left + column;
            const int32_t y = top + row;
            if (!world.inBounds(x, y)) {
                line.push_back(kOutOfBounds);
                continue;
            }
            const Tile* tile = world.tile(x, y);
            if (tile == nullptr) {
                line.push_back(kOutOfBounds);
                continue;
            }
            line.push_back(glyphFor(markFor(*tile, items)));
        }
        frame.rows.push_back(std::move(line));
    }

    // The actor pass. It starts from the terrain rather than from blanks so a
    // player standing on nothing is still visible.
    frame.overlayRows = frame.rows;

    const auto putAt = [&](int32_t x, int32_t y, char glyph) {
        const int32_t column = x - left;
        const int32_t row = y - top;
        if (column < 0 || row < 0 || column >= columns || row >= rows) {
            return;
        }
        if (row >= static_cast<int32_t>(frame.overlayRows.size())) {
            return;
        }
        frame.overlayRows[static_cast<size_t>(row)][static_cast<size_t>(column)] = glyph;
    };

    if (players != nullptr) {
        for (const Player* player : players->snapshot()) {
            if (player == nullptr) {
                continue;
            }
            // Only the local player's position is trusted as a tile coordinate;
            // everyone else's arrives in pixels and is converted by the caller.
            // Player::x/y are already whole tiles; the pixel fields are what
            // the wire carries and are kept separately.
            const int32_t x = player->x;
            const int32_t y = player->y;
            frame.localX = player->isLocal ? x : frame.localX;
            frame.localY = player->isLocal ? y : frame.localY;
            frame.players.emplace_back(player->name, std::pair{x, y});
            putAt(x, y, player->isLocal ? '@' : otherPlayerGlyph(frame.players.size() - 1));
        }
    }

    for (const DroppedItem& drop : world.droppedItems()) {
        const int32_t x = drop.tileX();
        const int32_t y = drop.tileY();
        if (!world.inBounds(x, y) || x < left || y < top || x >= left + columns ||
            y >= top + rows) {
            continue;
        }
        frame.drops.emplace_back(drop.itemId, drop.count);
        // A dropped item replaces the tile glyph. It is drawn last so a drop on
        // top of a player is visible, which is the case that matters for
        // auto-collect.
        putAt(x, y, '*');
    }
}

std::string describeAsciiFrame(const AsciiFrame& frame, int32_t worldWidth, int32_t worldHeight) {
    char buffer[512];
    int written = std::snprintf(buffer, sizeof(buffer),
                                "world=%s  pos=%d,%d  size=%dx%d  rows=%zu  players=%zu  drops=%zu",
                                frame.world.empty() ? "(none)" : frame.world.c_str(), frame.localX,
                                frame.localY, worldWidth, worldHeight, frame.rows.size(),
                                frame.players.size(), frame.drops.size());
    if (written < 0) {
        return {};
    }
    return std::string(buffer, static_cast<size_t>(std::min<int>(written,
                                                               static_cast<int>(sizeof(buffer)) - 1)));
}

} // namespace sylphie::game
