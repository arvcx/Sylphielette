#include "UI/Components/WorldCanvas.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <imgui.h>

#include "Core/Logger.hpp"
#include "Game/Items/ItemDatabase.hpp"
#include "Game/Render/SpriteAtlas.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

namespace sylphie::ui {

namespace {

/// Tile size limits, in screen pixels.
constexpr float kMinTilePixels = 4.0f;
constexpr float kMaxTilePixels = 160.0f;
/// The direction pad's square footprint, in screen pixels.
constexpr float kPadSize = 108.0f;

ImU32 toU32(const float* color, float alpha) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], alpha));
}

/// FNV-1a over a byte span, for the stable player-marker hash.
uint32_t hashBytes(std::string_view text, uint32_t seed) {
    uint32_t h = seed;
    for (const char ch : text) {
        h ^= static_cast<uint8_t>(ch);
        h *= 16777619u;
    }
    return h;
}

/// HSV (h in [0,1)) to packed ImGui colour, at the given saturation/value.
ImU32 hsv(float h, float s, float v) {
    h -= std::floor(h);
    const float sector = h * 6.0f;
    const int index = static_cast<int>(sector);
    const float f = sector - static_cast<float>(index);
    const float p = v * (1.0f - s);
    const float q = v * (1.0f - s * f);
    const float t = v * (1.0f - s * (1.0f - f));
    float r = v;
    float g = t;
    float b = p;
    switch (index % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
    }
    return ImGui::ColorConvertFloat4ToU32(ImVec4(r, g, b, 1.0f));
}

} // namespace

uint32_t WorldCanvas::blockColor(uint16_t itemId, uint8_t actionType) {
    // One base hue per category, so a glance at the map tells terrain from a
    // seed from a door. The id then nudges value down in a few steps, which
    // keeps a wall of the same block uniform while letting two different blocks
    // in the same category be counted. Nothing here reads a sprite, an atlas or
    // the item's texture fields, so it works with no assets on disk at all.
    using game::ItemCategory;
    float hue = 0.0f;
    float sat = 0.45f;
    float val = 0.72f;
    switch (game::itemType::categoryOf(actionType)) {
    case ItemCategory::Block: hue = 0.56f; break;      // blue-grey terrain
    case ItemCategory::Tree: hue = 0.33f; break;       // green
    case ItemCategory::Seed: hue = 0.30f; break;       // green, a touch warmer
    case ItemCategory::Furniture: hue = 0.08f; break;  // orange
    case ItemCategory::Platform: hue = 0.14f; break;   // amber
    case ItemCategory::Ladder: hue = 0.12f; break;     // amber-yellow
    case ItemCategory::Door: hue = 0.02f; break;       // red-orange
    case ItemCategory::Sign: hue = 0.16f; break;       // yellow
    case ItemCategory::Chest: hue = 0.10f; break;      // brown-orange
    case ItemCategory::Lock: hue = 0.00f; break;       // red
    case ItemCategory::Clothing: hue = 0.80f; break;   // magenta
    case ItemCategory::Consumable: hue = 0.92f; break; // pink-red
    case ItemCategory::Tool: hue = 0.62f; break;       // indigo
    case ItemCategory::Trophy: hue = 0.15f; break;     // gold
    case ItemCategory::Geo: hue = 0.45f; break;        // teal
    case ItemCategory::Favourite: hue = 0.50f; break;  // cyan
    default: hue = 0.58f; sat = 0.10f; val = 0.65f; break; // unknown: grey
    }
    // A small, stable value wobble from the id: 8 levels, so a field of one
    // block type reads as one colour but adjacent different ids stay separable.
    const float step = static_cast<float>(((itemId * 2654435761u) >> 29) & 0x7u) / 7.0f;
    const float value = std::clamp(val * (0.82f + 0.32f * step), 0.0f, 1.0f);
    return hsv(hue, sat, value);
}

uint32_t WorldCanvas::playerColor(const std::string& name, uint32_t netId, bool local) {
    if (local) {
        // The local bot always reads as the accent colour, so "where am I" is
        // never a search.
        const Palette p = palette();
        return ImGui::ColorConvertFloat4ToU32(
            ImVec4(p.accent[0], p.accent[1], p.accent[2], 0.95f));
    }
    // Hash the name so a given character keeps the same colour across a rename
    // of a *different* character and across frames; fall back to the net id when
    // a name has not arrived yet. Golden-ratio hue spread keeps two nearby
    // hashes far apart on the wheel.
    const uint32_t h = name.empty() ? (netId * 2654435761u) : hashBytes(name, 2166136261u);
    const float hue = std::fmod(static_cast<float>(h) * 0.61803398875f, 1.0f);
    return hsv(hue, 0.70f, 0.95f);
}

void WorldCanvas::addCategoryBlock(ImDrawList* drawList, uint16_t itemId, uint8_t actionType,
                                   const ImVec2& topLeft, float size, bool showId) {
    const ImU32 fill = blockColor(itemId, actionType);
    drawList->AddRectFilled(topLeft, ImVec2(topLeft.x + size, topLeft.y + size), fill);
    // A faint outline so a run of same-colour blocks still reads as a grid of
    // tiles rather than one smear, even with the grid overlay off.
    drawList->AddRect(topLeft, ImVec2(topLeft.x + size, topLeft.y + size),
                      IM_COL32(0, 0, 0, 40));
    if (showId && size >= 16.0f) {
        char label[8];
        std::snprintf(label, sizeof(label), "%u", itemId);
        const ImVec2 textSize = ImGui::CalcTextSize(label);
        drawList->AddText(ImVec2(topLeft.x + (size - textSize.x) * 0.5f,
                                 topLeft.y + (size - textSize.y) * 0.5f),
                          IM_COL32(255, 255, 255, 210), label);
    }
}

int WorldCanvas::drawDpad(const ImVec2& origin, const ImVec2& size, int32_t& outDx, int32_t& outDy,
                          bool& held) const {
    // A cross of four buttons. Each tap is one tile; holding repeats after a
    // short delay so a long press walks, and the repeat is reported as `held`
    // so the caller does not treat every repeat as a fresh command.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float button = (size.x - style.ItemSpacing.x) * 0.5f;
    const float delay = 0.35f;   // before a hold starts repeating
    const float period = 0.12f;  // repeat interval

    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 bg = toU32(palette().surfaceRaised, 0.92f);

    outDx = 0;
    outDy = 0;
    held = false;
    int steps = 0;

    const ImVec2 saved = ImGui::GetCursorScreenPos();

    struct Key {
        const char* id;
        const char* glyph;
        int32_t dx;
        int32_t dy;
        ImVec2 pos;
    };
    const ImVec2 up(origin.x + button + style.ItemSpacing.x, origin.y);
    const ImVec2 left(origin.x, origin.y + button + style.ItemSpacing.y);
    const ImVec2 right(origin.x + size.x - button, origin.y + button + style.ItemSpacing.y);
    const ImVec2 down(origin.x + button + style.ItemSpacing.x, origin.y + size.y - button);
    const Key keys[4] = {
        {"##pad_up", "^", 0, -1, up},
        {"##pad_left", "<", -1, 0, left},
        {"##pad_right", ">", 1, 0, right},
        {"##pad_down", "v", 0, 1, down},
    };

    // Frame behind the pad so it reads as one control over the map.
    drawList->AddRectFilled(ImVec2(origin.x - 4.0f, origin.y - 4.0f),
                            ImVec2(origin.x + size.x + 4.0f, origin.y + size.y + 4.0f), bg, 6.0f);

    for (const Key& key : keys) {
        ImGui::SetCursorScreenPos(key.pos);
        ImGui::PushID(key.id);
        ImGui::Button(key.glyph, ImVec2(button, button));
        const bool active = ImGui::IsItemActive();
        const bool activated = ImGui::IsItemActivated();
        const bool deactivated = ImGui::IsItemDeactivated();
        ImGui::PopID();
        if (activated) {
            steps = 1;
            outDx = key.dx;
            outDy = key.dy;
            holdAccumulator_ = 0.0f;
        } else if (active) {
            holdAccumulator_ += ImGui::GetIO().DeltaTime;
            const float threshold = (holdAccumulator_ >= delay) ? period : delay;
            if (holdAccumulator_ >= threshold) {
                holdAccumulator_ = 0.0f;
                steps = 1;
                outDx = key.dx;
                outDy = key.dy;
                held = true;
            }
        } else if (deactivated) {
            holdAccumulator_ = 0.0f;
        }
    }

    ImGui::SetCursorScreenPos(saved);
    return steps;
}

void WorldCanvas::drawEmpty(const std::string& hint) {
    const ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::Dummy(ImVec2(0.0f, available.y * 0.25f));
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorPosX((width - ImGui::CalcTextSize(hint.c_str()).x) * 0.5f);
    coloredText(hint, StatusKind::Idle);
}

void WorldCanvas::addSprite(ImDrawList* drawList, const AtlasRef& atlas, const game::SpriteRect& rect,
                            const ImVec2& topLeft, float size, ImU32 tint, bool flipX) {
    if (!atlas.ready() || !rect.valid(atlas.width, atlas.height)) {
        return;
    }
    ImVec2 uvMin(static_cast<float>(rect.x) * atlas.invWidth,
                 static_cast<float>(rect.y) * atlas.invHeight);
    ImVec2 uvMax(static_cast<float>(rect.x + rect.size) * atlas.invWidth,
                 static_cast<float>(rect.y + rect.size) * atlas.invHeight);
    if (flipX) {
        // Mirroring by swapping the two X coordinates, rather than by uploading
        // a flipped copy of the atlas or clipping a double draw. The OpenGL3
        // backend passes UV straight through to the fragment shader
        // (`Frag_UV = UV` in imgui_impl_opengl3.cpp) and the rasteriser
        // interpolates linearly, so a rect whose uv_min.x is greater than its
        // uv_max.x samples the same texels in reverse order. That is a true
        // mirror in a single draw call, with no second texture and no scissor.
        // Verified against the backend source, see AGENTS.md 5.8.
        std::swap(uvMin.x, uvMax.x);
    }
    drawList->AddImage(ImTextureRef(atlas.texture), topLeft, ImVec2(topLeft.x + size, topLeft.y + size),
                       uvMin, uvMax, tint);
}

void WorldCanvas::addPlaceholder(ImDrawList* drawList, uint16_t itemId, const ImVec2& topLeft,
                                 float size, bool showId) {
    // A deterministic hue from the id, so the same block always looks the same
    // and two different ids are easy to tell apart.
    const uint32_t hash = static_cast<uint32_t>(itemId) * 2654435761u;
    const float hue = static_cast<float>((hash >> 8) & 0xFF) / 255.0f;
    // HSV with fixed saturation and value, converted inline so the block's
    // colour is a pure function of the item id.
    const float sector = hue * 6.0f;
    const int index = static_cast<int>(sector);
    const float fraction = sector - static_cast<float>(index);
    const float p1 = 0.55f * (1.0f - 0.35f);
    const float p2 = 0.55f * (1.0f - 0.35f * fraction);
    const float p3 = 0.55f * (1.0f - 0.35f * (1.0f - fraction));
    float rgb[3] = {0.55f, p1, 0.0f};
    switch (index % 6) {
    case 0: rgb[0] = 0.55f; rgb[1] = p3; rgb[2] = 0.0f; break;
    case 1: rgb[0] = p2; rgb[1] = 0.55f; rgb[2] = 0.0f; break;
    case 2: rgb[0] = 0.0f; rgb[1] = 0.55f; rgb[2] = p3; break;
    case 3: rgb[0] = 0.0f; rgb[1] = p2; rgb[2] = 0.55f; break;
    case 4: rgb[0] = p3; rgb[1] = 0.0f; rgb[2] = 0.55f; break;
    default: rgb[0] = 0.55f; rgb[1] = 0.0f; rgb[2] = p2; break;
    }
    const ImU32 fill = ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f));
    drawList->AddRectFilled(topLeft, ImVec2(topLeft.x + size, topLeft.y + size), fill);
    if (showId && size >= 14.0f) {
        char label[8];
        std::snprintf(label, sizeof(label), "%u", itemId);
        const ImVec2 textSize = ImGui::CalcTextSize(label);
        drawList->AddText(ImVec2(topLeft.x + (size - textSize.x) * 0.5f,
                                 topLeft.y + (size - textSize.y) * 0.5f),
                          ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, 0.9f)), label);
    }
}

void WorldCanvas::draw(sylphie::bot::Bot& bot, WorldCanvasState& state, AtlasTextures& atlas) {
    draw(bot, state, atlas, 2);
}

void WorldCanvas::draw(sylphie::bot::Bot& bot, WorldCanvasState& state, AtlasTextures& atlas,
                       size_t budget) {
    // Decode a couple of queued atlases before drawing, so a world fills in
    // over a handful of frames instead of all at once.
    atlas.pump(budget);

    if (!bot.hasWorld()) {
        drawEmpty("the selected bot is not in a world");
        return;
    }

    ImGui::BeginChild("##worldcanvas", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImDrawList* drawList = ImGui::GetWindowDrawList();

    const game::World& world = bot.world().world();
    const game::Player* local = bot.localPlayer();

    // Fit the whole world into the available area, every frame, so a resize or
    // a new world is always fully visible. The world is centred, then shifted by
    // the pan offset the user drags with the left button.
    const float worldW = static_cast<float>(std::max(1, world.width()));
    const float worldH = static_cast<float>(std::max(1, world.height()));
    const float fitTile = std::min(size.x / worldW, size.y / worldH);
    const float tile = std::clamp(fitTile * state.zoomFactor, kMinTilePixels, kMaxTilePixels);

    const float originX = origin.x + (size.x - worldW * tile) * 0.5f + state.panX;
    const float originY = origin.y + (size.y - worldH * tile) * 0.5f + state.panY;
    const ImVec2 worldOrigin(originX, originY);
    static_cast<void>(local);

    // Only the tiles that can land on screen are drawn.
    const int32_t firstX = std::max(0, static_cast<int32_t>((0.0f - originX) / tile) - 1);
    const int32_t firstY = std::max(0, static_cast<int32_t>((0.0f - originY) / tile) - 1);
    const int32_t lastX =
        std::min(world.width() - 1, static_cast<int32_t>((size.x - originX) / tile) + 1);
    const int32_t lastY =
        std::min(world.height() - 1, static_cast<int32_t>((size.y - originY) / tile) + 1);

    drawTileGrid(bot, state, atlas, worldOrigin, tile, firstX, firstY, lastX, lastY);

    if (state.showGrid && tile >= 8.0f) {
        const ImU32 gridColor = toU32(palette().border, 0.28f);
        for (int32_t x = firstX; x <= lastX + 1; ++x) {
            const float px = originX + static_cast<float>(x) * tile;
            drawList->AddLine(ImVec2(px, origin.y), ImVec2(px, origin.y + size.y), gridColor);
        }
        for (int32_t y = firstY; y <= lastY + 1; ++y) {
            const float py = originY + static_cast<float>(y) * tile;
            drawList->AddLine(ImVec2(origin.x, py), ImVec2(origin.x + size.x, py), gridColor);
        }
    }

    drawEntities(bot, state, atlas, worldOrigin, tile, firstX, firstY, lastX, lastY);

    if (state.selectedX >= 0) {
        const ImVec2 a(originX + static_cast<float>(state.selectedX) * tile,
                       originY + static_cast<float>(state.selectedY) * tile);
        drawList->AddRect(a, ImVec2(a.x + tile, a.y + tile), toU32(palette().accent, 1.0f), 0, 0, 1.5f);
    }

    // The direction pad owns its rectangle: a click on it must not also select
    // the tile under it, so it is drawn and read before the canvas click.
    state.stepDx = 0;
    state.stepDy = 0;
    state.stepHold = false;
    int32_t padDx = 0;
    int32_t padDy = 0;
    bool padHeld = false;
    const ImVec2 padOrigin(origin.x + size.x - kPadSize - 12.0f, origin.y + size.y - kPadSize - 12.0f);
    const int padSteps = drawDpad(padOrigin, ImVec2(kPadSize, kPadSize), padDx, padDy, padHeld);
    const ImVec2 mouse = ImGui::GetMousePos();
    const bool overPad = mouse.x >= padOrigin.x && mouse.x <= padOrigin.x + kPadSize &&
                         mouse.y >= padOrigin.y && mouse.y <= padOrigin.y + kPadSize;
    if (padSteps > 0) {
        // A tap is one step; holding keeps the same direction each frame and the
        // page re-issues it, so movement continues while the key is down. The
        // pace still applies on the bot side, so a held key cannot outrun it.
        state.stepDx = padDx;
        state.stepDy = padDy;
        state.stepHold = padHeld;
    }

    // Interaction: wheel zooms, holding the left button pans, and a left click
    // that did not drag selects a tile and asks to walk there. The drag is what
    // makes the map navigable when zoomed in; the click still paths the bot, so
    // the two do not fight: a press that moves becomes a pan, a press that does
    // not becomes a walk.
    state.clickedX = -1;
    state.clickedY = -1;
    ImGui::InvisibleButton("##canvas", size, ImGuiButtonFlags_MouseButtonLeft);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();

    // Track the pointer in world tiles whenever it is over the map or a drag is
    // in progress, so the release frame still knows what tile it is over.
    if (hovered || active) {
        state.hoverX = static_cast<int32_t>(std::floor((ImGui::GetMousePos().x - originX) / tile));
        state.hoverY = static_cast<int32_t>(std::floor((ImGui::GetMousePos().y - originY) / tile));
    }

    // Pan while the button is held and the pointer has moved. `dragging_` latches
    // so a release after a drag is not also read as a click.
    if (active) {
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f)) {
            dragging_ = true;
        }
        if (dragging_) {
            state.panX += delta.x;
            state.panY += delta.y;
        }
    }
    if (ImGui::IsItemDeactivated()) {
        // Released. A press that never dragged is a click: select and walk.
        if (!dragging_ && !overPad && world.inBounds(state.hoverX, state.hoverY)) {
            state.selectedX = state.hoverX;
            state.selectedY = state.hoverY;
            state.clickedX = state.hoverX;
            state.clickedY = state.hoverY;
        }
        dragging_ = false;
    }

    if (hovered && ImGui::GetIO().MouseWheel != 0.0f) {
        state.zoomFactor =
            std::clamp(state.zoomFactor * (1.0f + ImGui::GetIO().MouseWheel * 0.15f), 0.25f, 12.0f);
    }

    // Coordinates readout, bottom left of the map.
    const Palette p = palette();
    char readout[96];
    std::snprintf(readout, sizeof(readout), "x %d  y %d   tile %dpx   world %dx%d", state.hoverX,
                  state.hoverY, static_cast<int>(tile), world.width(), world.height());
    drawList->AddText(ImVec2(origin.x + 8.0f, origin.y + size.y - 22.0f), toU32(p.textMuted, 1.0f),
                      readout);

    // Hover tooltip, only while the pointer is actually over the map.
    if (hovered && world.inBounds(state.hoverX, state.hoverY)) {
        const std::string text = tooltipFor(bot, state.hoverX, state.hoverY);
        if (!text.empty()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 24.0f);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    ImGui::EndChild();
}

void WorldCanvas::drawTileGrid(sylphie::bot::Bot& bot, const WorldCanvasState& state,
                               AtlasTextures& atlas, const ImVec2& origin, float tile, int32_t firstX,
                               int32_t firstY, int32_t lastX, int32_t lastY) const {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    game::World& world = bot.world().world();
    const game::ItemDatabase* items = world.items();

    // One shared lock for the whole visible rectangle: the network thread can be
    // rewriting tiles underneath, and a per tile lock would cost more than the
    // draw calls do.
    const auto guard = world.readGuard();

    for (int32_t y = firstY; y <= lastY; ++y) {
        for (int32_t x = firstX; x <= lastX; ++x) {
            const game::Tile* worldTile = world.tile(x, y);
            if (worldTile == nullptr) {
                continue;
            }
            const ImVec2 topLeft(origin.x + static_cast<float>(x) * tile,
                                 origin.y + static_cast<float>(y) * tile);

            if (state.blocksOnly) {
                // World-only block mode. No atlas, no items.dat lookup beyond
                // the category, no trees, no cosmetics: the world is drawn as a
                // grid of category-coloured blocks, which is the whole point for
                // a machine with no game assets. The foreground wins when there
                // is one, otherwise the background carries the tile.
                const uint16_t id =
                    worldTile->foreground != 0 ? worldTile->foreground : worldTile->background;
                if (id == 0) {
                    continue;
                }
                uint8_t actionType = 0;
                if (items != nullptr) {
                    if (const game::ItemDefinition* def = items->find(id)) {
                        actionType = def->actionType;
                    }
                }
                addCategoryBlock(drawList, id, actionType, topLeft, tile, state.showMissingIds && tile >= 18.0f);
                if (worldTile->isSign() && !worldTile->signText.empty() && tile >= 20.0f) {
                    const ImVec2 inset(topLeft.x + tile * 0.12f, topLeft.y + tile * 0.30f);
                    drawList->AddText(inset, IM_COL32(20, 20, 20, 255), worldTile->signText.c_str());
                }
                continue;
            }

            if (worldTile->background != 0) {
                const game::SpriteRect rect = game::tileSpriteRect(world, x, y, true);
                AtlasTextures::EntryState status = AtlasTextures::EntryState::Missing;
                const game::ItemDefinition* item =
                    items != nullptr ? items->find(worldTile->background) : nullptr;
                AtlasRef ref;
                if (item != nullptr) {
                    ref = atlas.acquireSprite(*item, rect, status);
                }
                if (ref.ready()) {
                    addSprite(drawList, ref, rect, topLeft, tile, IM_COL32_WHITE,
                              worldTile->isFlippedX());
                } else if (state.showMissingIds) {
                    addPlaceholder(drawList, worldTile->background, topLeft, tile, tile >= 22.0f);
                }
            }

            if (worldTile->foreground == 0) {
                continue;
            }
            const game::ItemDefinition* item =
                items != nullptr ? items->find(worldTile->foreground) : nullptr;

            // A seed is drawn as its tree: a trunk with the leaves over it.
            game::SpriteRect trunk;
            game::SpriteRect leaves;
            const bool isTree = item != nullptr && item->isSeedItem() &&
                                game::treeSpriteRects(*item, trunk, leaves);
            if (isTree) {
                AtlasTextures::EntryState status = AtlasTextures::EntryState::Missing;
                const AtlasRef ref = atlas.acquireTree(*item, trunk, leaves, status);
                if (ref.ready()) {
                    addSprite(drawList, ref, game::SpriteRect{0, 0, game::kTilePixels}, topLeft, tile,
                              IM_COL32_WHITE, worldTile->isFlippedX());
                    continue;
                }
                // The tree has not been flattened yet, so the plain sprite is
                // still better than a blank block.
                const game::SpriteRect rect = game::tileSpriteRect(world, x, y, false);
                AtlasRef plain = atlas.acquireSprite(*item, rect, status);
                if (plain.ready()) {
                    addSprite(drawList, plain, rect, topLeft, tile, IM_COL32_WHITE,
                              worldTile->isFlippedX());
                    continue;
                }
            } else {
                const game::SpriteRect rect = game::tileSpriteRect(world, x, y, false);
                if (rect.x != 0 || rect.y != 0) {
                    AtlasTextures::EntryState status = AtlasTextures::EntryState::Missing;
                    const AtlasRef ref = atlas.acquireSprite(*item, rect, status);
                    if (ref.ready()) {
                        addSprite(drawList, ref, rect, topLeft, tile, IM_COL32_WHITE,
                                  worldTile->isFlippedX());
                        continue;
                    }
                }
            }
            if (state.showMissingIds) {
                addPlaceholder(drawList, worldTile->foreground, topLeft, tile, tile >= 22.0f);
            }

            // A sign is labelled on the tile when there is room for the text.
            if (worldTile->isSign() && !worldTile->signText.empty() && tile >= 20.0f) {
                const ImVec2 inset(topLeft.x + tile * 0.12f, topLeft.y + tile * 0.30f);
                drawList->AddText(inset, IM_COL32(20, 20, 20, 255), worldTile->signText.c_str());
            }
        }
    }
}

void WorldCanvas::drawEntities(sylphie::bot::Bot& bot, const WorldCanvasState& state,
                               AtlasTextures& atlas, const ImVec2& origin, float tile, int32_t firstX,
                               int32_t firstY, int32_t lastX, int32_t lastY) const {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    // The bounds are widened to float explicitly: a tile index is an int, and
    // the implicit conversion is a -Wconversion warning, which CI treats as an
    // error.
    const float minX = static_cast<float>(firstX) - 1.0f;
    const float maxX = static_cast<float>(lastX) + 1.0f;
    const float minY = static_cast<float>(firstY) - 1.0f;
    const float maxY = static_cast<float>(lastY) + 1.0f;
    auto inView = [&](float x, float y) { return x >= minX && x <= maxX && y >= minY && y <= maxY; };

    // Dropped items.
    if (state.showDrops && bot.hasWorld()) {
        for (const game::DroppedItem& drop : bot.world().world().droppedItems()) {
            if (drop.itemId == 0 || !inView(static_cast<float>(drop.tileX()),
                                            static_cast<float>(drop.tileY()))) {
                continue;
            }
            const ImVec2 topLeft(origin.x + static_cast<float>(drop.tileX()) * tile,
                                 origin.y + static_cast<float>(drop.tileY()) * tile);
            if (state.blocksOnly) {
                // Drops are always shown as a bright id block; a white outline
                // makes them stand out from the terrain blocks.
                addCategoryBlock(drawList, drop.itemId, 0, topLeft, tile, tile >= 18.0f);
                drawList->AddRect(topLeft, ImVec2(topLeft.x + tile, topLeft.y + tile),
                                  IM_COL32(255, 255, 255, 200), 0.0f, 0, 1.5f);
                continue;
            }
            AtlasTextures::EntryState status = AtlasTextures::EntryState::Missing;
            if (bot.items() == nullptr) {
                continue;
            }
            const AtlasRef ref = atlas.acquireSprite(*bot.items(), drop.itemId, status);
            if (ref.ready()) {
                const game::SpriteRect rect = game::itemSpriteRect(*bot.items(), drop.itemId);
                addSprite(drawList, ref, rect, topLeft, tile, IM_COL32_WHITE);
            } else {
                addPlaceholder(drawList, drop.itemId, topLeft, tile, tile >= 22.0f);
            }
        }
    }

    // Non player characters.
    if (bot.hasWorld()) {
        for (const game::Npc& npc : bot.world().world().npcs()) {
            const int32_t nx = static_cast<int32_t>(npc.x / 32.0f);
            const int32_t ny = static_cast<int32_t>(npc.y / 32.0f);
            if (!inView(static_cast<float>(nx), static_cast<float>(ny))) {
                continue;
            }
            const ImVec2 centre(origin.x + (static_cast<float>(nx) + 0.5f) * tile,
                                origin.y + (static_cast<float>(ny) + 0.5f) * tile);
            drawList->AddCircleFilled(centre, tile * 0.3f, toU32(palette().warning, 0.9f), 12);
            if (tile >= 14.0f) {
                char label[24];
                std::snprintf(label, sizeof(label), "npc %u", npc.id);
                drawList->AddText(ImVec2(centre.x + tile * 0.35f, centre.y - tile * 0.4f),
                                  toU32(palette().warning, 1.0f), label);
            }
        }
    }

    // Players, the local one last so it sits on top.
    if (state.showPlayers) {
        std::vector<const game::Player*> players = bot.players().snapshot();
        std::stable_partition(players.begin(), players.end(),
                              [](const game::Player* p) { return !p->isLocal; });
        for (const game::Player* player : players) {
            if (!inView(static_cast<float>(player->x), static_cast<float>(player->y))) {
                continue;
            }
            drawCharacter(bot, *player, atlas, origin, tile, player->isLocal, state.blocksOnly);
        }
    }
}

void WorldCanvas::drawCharacter(sylphie::bot::Bot& bot, const game::Player& player,
                                AtlasTextures& atlas, const ImVec2& origin, float tile,
                                bool isLocal, bool blocksOnly) const {
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImVec2 topLeft(origin.x + static_cast<float>(player.x) * tile,
                         origin.y + static_cast<float>(player.y) * tile);
    const game::ItemDatabase* items = bot.items();

    if (blocksOnly) {
        // No cosmetics in block mode: a player is a marker in their own stable
        // colour, so a fleet of bots on one world is tellable apart at a glance
        // and the local bot is still the accent colour. The name is always
        // drawn, since that is how a multi-bot operator identifies a bot.
        const uint32_t marker = playerColor(player.name, player.netId, isLocal);
        const ImVec2 centre(topLeft.x + tile * 0.5f, topLeft.y + tile * 0.5f);
        drawList->AddRectFilled(topLeft, ImVec2(topLeft.x + tile, topLeft.y + tile),
                                static_cast<ImU32>(marker & 0x00FFFFFFu) | 0x60000000u, 2.0f);
        drawList->AddCircleFilled(centre, std::max(2.0f, tile * 0.30f), marker, 12);
        if (isLocal) {
            drawList->AddCircle(centre, std::max(3.0f, tile * 0.40f), IM_COL32(255, 255, 255, 220), 12,
                                1.5f);
        }
        if (!player.name.empty() && (isLocal || tile >= 10.0f)) {
            const ImVec2 textPos(topLeft.x + tile * 0.05f, topLeft.y - ImGui::GetFontSize());
            drawList->AddText(textPos, marker, player.name.c_str());
        }
        return;
    }

    // The character is the sum of the items in each clothing slot, drawn back
    // to front.
    //
    // UNVERIFIED: which slot is drawn in front of which. The slot *numbering*
    // is verified from GTPS (see AGENTS.md 5.7), but the back-to-front order
    // below is a plausible guess, not a decoded fact: no reference in the tree
    // recovers it. If a character renders with the wrong layers overlapping,
    // this array is what to change, not the slot mapping. Do not "fix" it
    // without a screenshot of a real player to compare against.
    int drawn = 0;
    if (items != nullptr) {
        static constexpr size_t kDrawOrder[] = {
            game::clothingSlot::kBack,  game::clothingSlot::kAnces, game::clothingSlot::kFeet,
            game::clothingSlot::kPants, game::clothingSlot::kShirt, game::clothingSlot::kHand,
            game::clothingSlot::kFace,  game::clothingSlot::kHair,  game::clothingSlot::kMask,
            game::clothingSlot::kNecklace};
        for (const size_t slot : kDrawOrder) {
            const uint32_t itemId = player.clothing[slot];
            if (itemId == 0) {
                continue;
            }
            const game::ItemDefinition* item = items->find(itemId);
            if (item == nullptr || item->textureFile.empty()) {
                continue;
            }
            const game::SpriteRect rect = game::spriteRect(*item);
            AtlasTextures::EntryState status = AtlasTextures::EntryState::Missing;
            const AtlasRef ref = atlas.acquireSprite(*item, rect, status);
            if (ref.ready()) {
                addSprite(drawList, ref, rect, topLeft, tile, IM_COL32_WHITE);
                ++drawn;
            }
        }
    }

    if (drawn == 0) {
        // Nothing wearable resolved, so the character is a marker carrying its
        // real name rather than an invented sprite.
        const ImVec2 centre(topLeft.x + tile * 0.5f, topLeft.y + tile * 0.5f);
        drawList->AddCircleFilled(centre, tile * 0.28f,
                                  toU32(isLocal ? palette().accent : palette().info, 0.95f), 12);
    }

    if (isLocal || tile >= 10.0f) {
        const ImVec2 textPos(topLeft.x + tile * 0.05f, topLeft.y - ImGui::GetFontSize());
        drawList->AddText(textPos, toU32(isLocal ? palette().accent : palette().info, 1.0f),
                          player.name.c_str());
    }
}

std::string WorldCanvas::tooltipFor(const sylphie::bot::Bot& bot, int32_t x, int32_t y) const {
    const game::World& world = bot.world().world();
    const game::Tile* tile = world.tile(x, y);
    if (tile == nullptr) {
        return {};
    }
    const game::ItemDatabase* items = world.items();
    char buffer[192];
    std::snprintf(buffer, sizeof(buffer), "tile %d, %d\n", x, y);
    std::string text = buffer;

    auto append = [&](const char* label, uint16_t itemId) {
        if (itemId == 0) {
            return;
        }
        const std::string name = items != nullptr ? items->nameOf(itemId) : std::string();
        if (name.empty()) {
            std::snprintf(buffer, sizeof(buffer), "%s #%u\n", label, itemId);
        } else {
            std::snprintf(buffer, sizeof(buffer), "%s #%u %s\n", label, itemId, name.c_str());
        }
        text += buffer;
    };
    append("background", tile->background);
    append("foreground", tile->foreground);
    if (tile->hasExtra()) {
        std::snprintf(buffer, sizeof(buffer), "object: %s\n", tile->extraName());
        text += buffer;
        if (!tile->signText.empty()) {
            text += "\"" + tile->signText + "\"\n";
        }
    }

    const std::vector<game::DroppedItem> drops = world.droppedItems();
    for (const game::DroppedItem& drop : drops) {
        if (drop.tileX() == x && drop.tileY() == y) {
            const std::string name = items != nullptr ? items->nameOf(drop.itemId) : std::string();
            std::snprintf(buffer, sizeof(buffer), "dropped #%u x%u %s\n", drop.itemId, drop.count,
                          name.c_str());
            text += buffer;
        }
    }
    return text;
}

} // namespace sylphie::ui
