#pragma once

// World viewer canvas.
//
// Draws the world the way the game does: one 32x32 sprite per tile, taken from
// the game's own atlases and addressed through the real items.dat, layered
// background, foreground, trees, dropped items, characters, then overlays.
//
// Sprites come from AtlasTextures, which decodes them off the render path; a
// tile whose atlas has not arrived yet is drawn as a flat block carrying its
// real item id, so the view is never blank and never invents a picture.
//
// Everything runs on the UI thread against a snapshot of the world taken under
// the world's read lock, because the network thread writes the same array.

#include <cstdint>
#include <string>
#include <vector>

#include "Bot/Bot.hpp"
#include "UI/Render/AtlasTextures.hpp"

namespace sylphie::ui {

struct WorldCanvasState {
    /// Zoom relative to the fit-to-world scale. 1.0 shows the whole world;
    /// the wheel changes this. The absolute tile size is derived every frame
    /// from the world size and the available area, so the whole world always
    /// fits without panning.
    float zoomFactor = 1.0f;
    /// Pan offset in screen pixels from the auto-fit centre. Zero means the
    /// world is centred as before; holding the left button and dragging moves
    /// it. Reset by the page's "centre" action or when the world changes.
    float panX = 0.0f;
    float panY = 0.0f;
    bool showGrid = true;
    bool showDrops = true;
    bool showPlayers = true;
    bool showWalkable = false;
    /// Draw the item id on tiles that have no sprite.
    bool showMissingIds = true;
    /// World-only "block" mode: ignore the sprite atlases entirely and draw each
    /// tile as a flat block whose colour is its item *category*. This is the
    /// layout for a machine with no Growtopia assets (an RDP box, a fresh
    /// install): the world is still readable, every block type has a stable
    /// colour, and no atlas, items.dat metadata beyond category, or cosmetics
    /// are required. Players are drawn as coloured markers keyed on identity so
    /// a multi-bot fleet is tellable apart at a glance.
    bool blocksOnly = false;
    int32_t selectedX = -1;
    int32_t selectedY = -1;
    int32_t hoverX = -1;
    int32_t hoverY = -1;
    /// Set by the canvas for one frame when the user left-clicked a walkable
    /// tile, so the page can path the bot there. -1 means no click.
    int32_t clickedX = -1;
    int32_t clickedY = -1;
    /// Set by the canvas while a direction key on the on-map pad is held or
    /// tapped: a single tile step in that direction. (0,0) is no movement.
    int32_t stepDx = 0;
    int32_t stepDy = 0;
    /// True while the currently reported step is a held repeat rather than the
    /// first tap, so the page can keep the pacer rather than treating it as a
    /// fresh command.
    bool stepHold = false;
};

class WorldCanvas {
public:
    /// Draws the canvas for one bot. `atlas` supplies the sprite textures.
    void draw(sylphie::bot::Bot& bot, WorldCanvasState& state, AtlasTextures& atlas);
    /// Same, but the load budget is not taken from the atlas cache default.
    /// `budget` is how many queued atlases may be decoded this frame.
    void draw(sylphie::bot::Bot& bot, WorldCanvasState& state, AtlasTextures& atlas,
              size_t budget);

    /// Draws an empty placeholder with a real explanation.
    void drawEmpty(const std::string& hint);

    /// Real names of the tile under the cursor, for the hover tooltip.
    [[nodiscard]] std::string tooltipFor(const sylphie::bot::Bot& bot, int32_t x, int32_t y) const;

    /// The flat colour used for an item in block mode: a fixed hue per
    /// `ItemCategory`, darkened a touch by the id so two same-category blocks
    /// are still countable. Pure function of the two inputs, so the renderer,
    /// the legend and a test all agree on it. 0xAABBGGRR, ready for ImGui.
    [[nodiscard]] static uint32_t blockColor(uint16_t itemId, uint8_t actionType);

    /// A stable colour for a remote player marker, derived from the player's
    /// name (and net id as a fallback), so each bot/avatar keeps one colour for
    /// the whole session and two players rarely collide. The local player is
    /// always `localColor`.
    [[nodiscard]] static uint32_t playerColor(const std::string& name, uint32_t netId, bool local);

private:
    void drawTileGrid(sylphie::bot::Bot& bot, const WorldCanvasState& state, AtlasTextures& atlas,
                      const ImVec2& origin, float tile, int32_t firstX, int32_t firstY, int32_t lastX,
                      int32_t lastY) const;
    void drawEntities(sylphie::bot::Bot& bot, const WorldCanvasState& state, AtlasTextures& atlas,
                      const ImVec2& origin, float tile, int32_t firstX, int32_t firstY, int32_t lastX,
                      int32_t lastY) const;
    void drawCharacter(sylphie::bot::Bot& bot, const sylphie::game::Player& player,
                       AtlasTextures& atlas, const ImVec2& origin, float tile, bool isLocal,
                       bool blocksOnly) const;

    /// Adds one sprite from an atlas to the draw list. `flipX` mirrors it.
    static void addSprite(ImDrawList* drawList, const AtlasRef& atlas, const game::SpriteRect& rect,
                          const ImVec2& topLeft, float size, ImU32 tint, bool flipX = false);
    /// Flat block carrying the real item id, used when a sprite is unavailable.
    static void addPlaceholder(ImDrawList* drawList, uint16_t itemId, const ImVec2& topLeft,
                               float size, bool showId);
    /// Block-mode tile: a category-coloured square, optionally labelled with the
    /// item id. `actionType` selects the category; 0 falls back to background.
    static void addCategoryBlock(ImDrawList* drawList, uint16_t itemId, uint8_t actionType,
                                 const ImVec2& topLeft, float size, bool showId);

    /// The on-map direction pad, bottom right. Returns the number of tile steps
    /// requested this frame (0, 1 for a tap, more while a key is held) and sets
    /// `outDx`/`outDy` to the direction. `held` reports whether the step repeats.
    int drawDpad(const ImVec2& origin, const ImVec2& size, int32_t& outDx, int32_t& outDy,
                 bool& held) const;

    /// Time a pad key has been held, for the tap-then-repeat behaviour. Mutable
    /// because the pad is drawn from a const method.
    mutable float holdAccumulator_ = 0.0f;
    /// Latched while the left button is held and the pointer has moved, so a
    /// release after a pan is not also read as a click-to-walk.
    bool dragging_ = false;
};

} // namespace sylphie::ui
