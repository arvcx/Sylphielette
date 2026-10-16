#pragma once

// A text rendering of a loaded world, for the headless mode.
//
// The graphical WorldView needs a GPU, a window and ImGui. In --headless there
// is none of that, so the world would simply be invisible and a bot joining a
// world would look like it had done nothing. This is the substitute: the same
// world, drawn as characters.
//
// It follows GTBot-JS's `game/minimap.js` closely enough that the two can be
// compared side by side, which is the point: a behaviour difference between the
// reference and this port should show up as a different glyph rather than as an
// argument about which is right.
//
// The glyph table is deliberately coarse. Item ids are thousands deep and there
// is no character per item, so tiles are mapped to a small set of marks by
// category — solid rock, soil, liquid, vegetation, a door, a sign. Anything
// unmapped falls back to a generic block. A renderer that pretended to more
// precision than it has would make a screenshot look authoritative when it is
// really a guess, and this one is used to check position and world identity.
//
// Locking: `render` takes one read guard for the whole frame and reads tiles
// through it. Taking a guard per tile would serialise the render against every
// tile update packet for the cost of a few hundred atomics.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "Game/Players/Player.hpp"
#include "Game/World/World.hpp"

namespace sylphie::game {

/// What a tile is drawn as. Derived from the item database where available and
/// from the foreground id alone otherwise, so the output degrades gracefully.
enum class TileMark : uint8_t {
    Air = 0,
    Soil,
    Rock,
    Bedrock,
    Liquid,
    Wood,
    Foliage,
    Metal,
    Cloth,
    Glass,
    Door,
    Sign,
    Lock,
    Seed,
    Generic,
};

/// The character a mark is drawn with.
[[nodiscard]] char glyphFor(TileMark mark) noexcept;
/// The name, for the legend and for tests.
[[nodiscard]] std::string_view nameOf(TileMark mark) noexcept;

/// Classifies a tile. `items` may be null, in which case only the ids that need
/// no catalogue (air, bedrock, water) are recognised and the rest is Generic.
[[nodiscard]] TileMark markFor(const Tile& tile, const ItemDatabase* items) noexcept;

/// Where the camera looks, and how much of the world to draw.
struct AsciiView {
    /// Tile the bot stands on, and the centre of the viewport.
    int32_t centerX = 0;
    int32_t centerY = 0;
    /// Odd numbers look better in a terminal; not required.
    int32_t columns = 79;
    int32_t rows = 25;
};

/// Everything one frame of the world plus the actors in it.
struct AsciiFrame {
    std::string world;
    /// One string per row, top row first.
    std::vector<std::string> rows;
    /// Same grid with the players overlaid, which is what a person actually
    /// reads. Kept separate so a caller can diff the terrain alone.
    std::vector<std::string> overlayRows;
    /// Names in view, with their tile coordinates.
    std::vector<std::pair<std::string, std::pair<int32_t, int32_t>>> players;
    int32_t localX = 0;
    int32_t localY = 0;
    /// Dropped items in view, as item id and count.
    std::vector<std::pair<uint16_t, uint8_t>> drops;
};

/// Renders the world into `frame`, replacing whatever was there.
///
/// `players` may be null. The local player is drawn as '@' and everyone else as
/// a lower case letter, which keeps the bot findable in a dense world; a legend
/// line names who is who.
void renderAsciiWorld(const World& world, const AsciiView& view, const ItemDatabase* items,
                      const PlayerManager* players, AsciiFrame& frame);

/// The one-line summary printed under the grid: world name, position, counts.
[[nodiscard]] std::string describeAsciiFrame(const AsciiFrame& frame, int32_t worldWidth,
                                             int32_t worldHeight);

} // namespace sylphie::game
