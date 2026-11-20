// World-view diagnostic — a throwaway app that renders one Growtopia-style
// world with the *application's own* renderer.
//
// It exists to answer one question that the World page cannot answer from
// inside itself: when every tile comes out as a flat id block, is that because
// the atlas was not found, because the sprite lookup failed, or because the
// renderer is fine and something else was going on.
//
// So the world is drawn by `ui::WorldCanvas`, the exact class the World page
// uses, reading the same `ui::AtlasTextures` cache, the same `game::World` and
// the same real `items.dat`. Nothing here re-implements a sprite blit: if this
// app's pixels look right, the renderer works.
//
// The right hand side is the evidence panel. For every distinct `textureFile`
// the world's tiles reference it prints the path `AtlasTextures::resolvePath`
// actually returns, whether that file decoded (and at what size), or the reason
// it did not, and it separates "the file is on disk where the asset probe found
// it" from "the file is where the texture cache looks". A block tile then comes
// with a stated cause instead of a shrug.
//
// Assets: `%LOCALAPPDATA%\Zephyr` by default. Override with the
// `WORLDVIEW_ASSET_ROOT` environment variable to point at any other install.
// `items.dat` is read from beside the exe, else `%LOCALAPPDATA%\Growtopia\cache`.
// `WORLDVIEW_FORCE_WARP=1` skips the hardware device request: it is the only way
// to exercise the software path a GPU-less VPS takes while sitting at a desktop.
// The adapter that answered is printed on stdout.

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <GLFW/glfw3.h>
// glfwGetWin32Window() only exists when the platform is named before the include.
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#include <d3d11.h>
#include <dxgi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

#include "Bot/Bot.hpp"
#include "Core/EventBus.hpp"
#include "Game/Items/ItemDatabase.hpp"
#include "Game/Render/AssetLocator.hpp"
#include "Game/Render/SpriteAtlas.hpp"
#include "Game/World/World.hpp"
#include "Protocol/Serialization.hpp"
#include "UI/Components/WorldCanvas.hpp"
#include "UI/Render/AtlasTextures.hpp"
#include "UI/Render/EmbeddedAtlases.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UITheme.hpp"

namespace {

using zephyr::bot::Bot;
using zephyr::core::EventBus;
using zephyr::game::AssetProbe;
using zephyr::game::ItemDatabase;
using zephyr::game::ItemDefinition;
using zephyr::ui::AtlasRef;
using zephyr::ui::AtlasTextures;
using zephyr::ui::WorldCanvas;
using zephyr::ui::WorldCanvasState;

namespace fs = std::filesystem;

// Mutable only so WORLDVIEW_WORLD can resize the synthetic world; the diagnostic
// needs a world larger than the view to exercise the cut-off.
int32_t kWorldWidth = 30;
int32_t kWorldHeight = 20;
/// The grass line. Trees are planted in it, the stone and the platform sit on
/// the row above, and the dirt band runs below.
constexpr int32_t kGroundRow = 14;
/// How many queued atlases may be decoded per frame, matching the app's
/// `assets.atlas_load_budget` default.
constexpr size_t kAtlasBudget = 2;

void fatal(const char* message) {
    ::MessageBoxA(nullptr, message, "WorldViewTest", MB_ICONERROR | MB_OK);
}

std::string envOr(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return {};
    }
    return value;
}

/// First name in the list that the real items.dat knows, or null. Nothing here
/// invents an id: a name that does not exist resolves to nothing and is
/// reported as such.
const ItemDefinition* pick(const ItemDatabase& items, std::initializer_list<const char*> names) {
    for (const char* name : names) {
        const ItemDefinition* definition = items.find(name);
        if (definition != nullptr && definition->id != 0) {
            return definition;
        }
    }
    return nullptr;
}

std::string describeItem(const ItemDefinition* definition) {
    if (definition == nullptr) {
        return "<no item resolved>";
    }
    // The texture coordinates and the rect they produce. The atlas cell (0,0)
    // is a real cell -- Cave Dirt and Coral keep their art there -- so a
    // renderer that treats those coordinates as "no sprite" leaves a ghost
    // tile, and that is invisible without these two numbers side by side.
    const zephyr::game::SpriteRect rect = zephyr::game::spriteRect(*definition);
    char buffer[256];
    std::snprintf(buffer, sizeof(buffer), "#%u %s [%s] tex=%u,%u rect=%d,%d,%d valid1024=%d",
                  definition->id, definition->name.c_str(),
                  definition->textureFile.empty() ? "no texture" : definition->textureFile.c_str(),
                  static_cast<unsigned>(definition->textureX),
                  static_cast<unsigned>(definition->textureY), rect.x, rect.y, rect.size,
                  rect.valid(1024, 1024) ? 1 : 0);
    return buffer;
}

/// The item ids the drawn world is built from.
struct WorldIds {
    uint16_t floorBg = 0;
    uint16_t grassFg = 0;
    uint16_t stoneFg = 0;
    uint16_t seedFg = 0;
    uint16_t platformFg = 0;
    uint16_t dropId = 0;
};

WorldIds resolveIds(const ItemDatabase& items, std::vector<std::string>& notes) {
    WorldIds ids;
    const ItemDefinition* floor = pick(items, {"Dirt", "Grass", "Rock"});
    const ItemDefinition* grass = pick(items, {"Grass", "Grass Block", "Dirt"});
    const ItemDefinition* stone = pick(items, {"Stone", "Rock", "Bricks", "Wood Block", "Black Block"});
    const ItemDefinition* seed = pick(items, {"Dirt Seed", "Grass Seed", "Rock Seed", "Dirt"});
    const ItemDefinition* platform =
        pick(items, {"Wooden Platform", "Steel Platform", "Metal Platform", "Cave Platform", "Platform"});
    const ItemDefinition* drop = pick(items, {"Dirt Seed", "Grass Seed", "Dirt"});

    ids.floorBg = static_cast<uint16_t>(floor == nullptr ? 0 : floor->id);
    ids.grassFg = static_cast<uint16_t>(grass == nullptr ? 0 : grass->id);
    ids.stoneFg = static_cast<uint16_t>(stone == nullptr ? 0 : stone->id);
    ids.seedFg = static_cast<uint16_t>(seed == nullptr ? 0 : seed->id);
    ids.platformFg = static_cast<uint16_t>(platform == nullptr ? 0 : platform->id);
    ids.dropId = static_cast<uint16_t>(drop == nullptr ? 0 : drop->id);

    notes.push_back("floor background (whole world): " + describeItem(floor));
    notes.push_back("grass line (row " + std::to_string(kGroundRow) + "): " + describeItem(grass));
    notes.push_back("stone blocks (row " + std::to_string(kGroundRow - 1) + "): " + describeItem(stone));
    notes.push_back("trees (odd id, carries the tree sprites): " + describeItem(seed));
    notes.push_back("platform (row " + std::to_string(kGroundRow - 2) + "): " + describeItem(platform));
    notes.push_back("dropped items: " + describeItem(drop));
    return ids;
}

/// Builds a real world blob. `Game/World/World.cpp:parse` is the only thing that
/// can set a world's dimensions, so the world has to arrive as bytes.
std::vector<uint8_t> buildWorldBlob(const WorldIds& ids, std::vector<std::string>& notes) {
    zephyr::protocol::ByteWriter writer;
    writer.writeU16(0x19); // version, >= kMinMapVersion
    writer.writeU32(0);    // world flags

    const std::string name = "WORLDVIEW";
    writer.writeU16(static_cast<uint16_t>(name.size()));
    writer.writeBytes(name.data(), name.size());

    writer.writeU32(static_cast<uint32_t>(kWorldWidth));
    writer.writeU32(static_cast<uint32_t>(kWorldHeight));
    writer.writeU32(static_cast<uint32_t>(kWorldWidth) * static_cast<uint32_t>(kWorldHeight));
    for (int i = 0; i < 5; ++i) {
        writer.writeU8(0);
    }

    const auto foregroundAt = [&ids](int32_t x, int32_t y) -> uint16_t {
        if (y == kGroundRow) {
            if (x == 8 || x == 17 || x == 20) {
                return ids.seedFg; // a planted tree, or the seedling below
            }
            return ids.grassFg;
        }
        if (y > kGroundRow) {
            return ids.floorBg; // the dirt band under the grass
        }
        if (y == kGroundRow - 1 && ((x >= 4 && x <= 6) || x == 22)) {
            return ids.stoneFg;
        }
        if (y == kGroundRow - 2 && x >= 10 && x <= 14) {
            return ids.platformFg;
        }
        return 0;
    };

    // Every tile is a plain 8 byte record: flags = 0, so no parent, no extra
    // payload and no CBOR blob. That keeps the parse trivially in step.
    int32_t drawnLayers = 0;
    for (int32_t y = 0; y < kWorldHeight; ++y) {
        for (int32_t x = 0; x < kWorldWidth; ++x) {
            const uint16_t foreground = foregroundAt(x, y);
            writer.writeU16(foreground);
            writer.writeU16(ids.floorBg);
            writer.writeU16(0); // parent index
            writer.writeU16(x == 20 && y == kGroundRow ? zephyr::game::tileFlags::kIsSeedling : 0);
            if (foreground != 0) {
                ++drawnLayers;
            }
        }
    }
    notes.push_back("seedling: tile 20," + std::to_string(kGroundRow) +
                    " uses " + zephyr::game::kSeedAtlas + "; grown trees composite " + zephyr::game::kTreeAtlas);
    notes.push_back("world: WORLDVIEW " + std::to_string(kWorldWidth) + "x" +
                    std::to_string(kWorldHeight) + ", " +
                    std::to_string(kWorldWidth * kWorldHeight) + " tiles, " +
                    std::to_string(drawnLayers + kWorldWidth * kWorldHeight) +
                    " drawn layers (every tile has a background)");

    for (int i = 0; i < 12; ++i) {
        writer.writeU8(0);
    }

    // Two dropped items, at the pixel positions the server would send (the
    // renderer divides by 32 for the tile).
    const struct {
        int32_t x;
        int32_t y;
    } drops[2] = {{11, 13}, {20, 12}};
    writer.writeU32(2);
    writer.writeU32(2);
    for (uint32_t i = 0; i < 2; ++i) {
        writer.writeU16(ids.dropId);
        writer.writeF32(static_cast<float>(drops[i].x) * 32.0f + 16.0f + (i == 0 ? 8.0f : 0.0f));
        writer.writeF32(static_cast<float>(drops[i].y) * 32.0f + 16.0f + (i == 0 ? 0.0f : 8.0f));
        writer.writeU8(1); // count
        writer.writeU8(0); // flags
        writer.writeU32(i + 1);
    }

    writer.writeU16(0); // base weather
    writer.writeU8(0);
    writer.writeU8(0);
    writer.writeU16(0); // current weather
    return writer.take();
}

/// How many tile layers the canvas will attempt this frame, and how many of
/// them reach a real sprite. Mirrors `WorldCanvas::drawTileGrid` through the
/// same public API rather than modifying it.
struct LayerStats {
    int32_t sprite = 0;
    int32_t block = 0;
};

void countLayers(const Bot& bot, const ItemDatabase& items, AtlasTextures& atlas, LayerStats& out) {
    const zephyr::game::World& world = bot.world().world();
    for (int32_t y = 0; y < world.height(); ++y) {
        for (int32_t x = 0; x < world.width(); ++x) {
            const zephyr::game::Tile* tile = world.tile(x, y);
            if (tile == nullptr) {
                continue;
            }

            // Mirrors what `addSprite` does now: a cache entry holds the cropped
            // sprite itself, so a ready ref is a drawn tile. This used to also
            // demand `rect.valid(ref.width, ref.height)` -- the exact wrong test
            // the renderer made -- which is why this panel reported 787 blocks
            // while the world was drawing 787 sprites.
            const auto resolves = [](const AtlasRef& ref) { return ref.ready(); };
            AtlasTextures::EntryState state = AtlasTextures::EntryState::Missing;

            if (tile->background != 0) {
                const ItemDefinition* item = items.find(tile->background);
                const zephyr::game::SpriteRect rect = zephyr::game::tileSpriteRect(world, x, y, true);
                if (item != nullptr && resolves(atlas.acquireSprite(*item, rect, state))) {
                    ++out.sprite;
                } else {
                    ++out.block;
                }
            }

            if (tile->foreground == 0) {
                continue;
            }
            const ItemDefinition* item = items.find(tile->foreground);
            zephyr::game::SpriteRect trunk;
            zephyr::game::SpriteRect leaves;
            const bool isTree =
                item != nullptr && item->isSeedItem() && zephyr::game::treeSpriteRects(*item, trunk, leaves);
            if (isTree) {
                if (tile->isSeedling()) {
                    const zephyr::game::SeedSprite seed = zephyr::game::seedSprite(*item);
                    const zephyr::game::SpriteRect icon{seed.base.x, seed.base.y, seed.base.size};
                    if (resolves(atlas.acquireSprite(*item, icon, state))) {
                        ++out.sprite;
                    } else {
                        ++out.block;
                    }
                } else if (atlas.acquireTree(*item, trunk, leaves, state).ready()) {
                    ++out.sprite;
                    continue;
                }
                const zephyr::game::SpriteRect plain = zephyr::game::tileSpriteRect(world, x, y, false);
                if (resolves(atlas.acquireSprite(*item, plain, state))) {
                    ++out.sprite;
                } else {
                    ++out.block;
                }
                continue;
            }
            if (item != nullptr) {
                const zephyr::game::SpriteRect rect = zephyr::game::tileSpriteRect(world, x, y, false);
                // The rect is the test, not the coordinates: the atlas cell
                // (0,0) is a real cell, and a guard on `rect.x != 0 ||
                // rect.y != 0` left every block whose art sits there
                // undrawn.
                if (rect.hasSprite() && resolves(atlas.acquireSprite(*item, rect, state))) {
                    ++out.sprite;
                    continue;
                }
            }
            ++out.block;
        }
    }
}

/// One `textureFile` the world references, and what happened to it.
struct AtlasReport {
    std::string file;
    /// What `AtlasTextures` resolves for the render cache (the app's own rule).
    std::string resolvedPath;
    /// True when the file is on disk in the directory the asset probe picked.
    bool presentInProbeDir = false;
    /// Decoded size from the separate diagnostic cache, or 0.
    int decodedWidth = 0;
    int decodedHeight = 0;
    bool decodeFailed = false;
    std::string note;
};

std::vector<std::string> distinctTextureFiles(const ItemDatabase& items, const WorldIds& ids) {
    std::vector<std::string> files;
    const auto add = [&files](const std::string& file) {
        if (!file.empty() && std::find(files.begin(), files.end(), file) == files.end()) {
            files.push_back(file);
        }
    };
    for (const uint16_t id : {ids.floorBg, ids.grassFg, ids.stoneFg, ids.seedFg, ids.platformFg, ids.dropId}) {
        if (id == 0) {
            continue;
        }
        if (const ItemDefinition* item = items.find(id); item != nullptr) {
            add(item->textureFile);
        }
    }
    if (ids.seedFg != 0) {
        add(zephyr::game::kTreeAtlas);
        add(zephyr::game::kSeedAtlas);
    }
    return files;
}

/// Reads the size out of the *diagnostic* cache only. The render cache is left
/// exactly as the app leaves it, so this app cannot accidentally make the
/// renderer succeed where the World page fails.
std::vector<AtlasReport> reportAtlases(const std::vector<std::string>& files, AtlasTextures& renderAtlas,
                                       AtlasTextures& probeAtlas, const AssetProbe& assets) {
    std::vector<AtlasReport> reports;
    reports.reserve(files.size());

    for (const std::string& file : files) {
        AtlasTextures::EntryState state = AtlasTextures::EntryState::Missing;
        (void)probeAtlas.acquire(file, state);
    }
    // Bounded: the probe cache decodes whole atlases, a few per pass.
    for (int pass = 0; pass < 12 && probeAtlas.queuedCount() > 0; ++pass) {
        probeAtlas.pump(4);
    }

    for (const std::string& file : files) {
        AtlasReport report;
        report.file = file;
        report.resolvedPath = renderAtlas.resolvePath(file);
        if (!assets.atlasDir.empty()) {
            std::error_code error;
            report.presentInProbeDir =
                fs::is_regular_file(fs::path(assets.atlasDir) / file, error);
        }
        AtlasTextures::EntryState state = AtlasTextures::EntryState::Missing;
        const AtlasRef ref = probeAtlas.acquire(file, state);
        if (ref.ready()) {
            report.decodedWidth = ref.width;
            report.decodedHeight = ref.height;
        } else {
            const std::vector<std::string> failures = probeAtlas.failures();
            report.decodeFailed =
                std::find(failures.begin(), failures.end(), file) != failures.end();
        }
        reports.push_back(std::move(report));
    }
    return reports;
}

void drawDiagnostics(const std::string& itemsPath, const zephyr::core::Status& itemsStatus,
                     const ItemDatabase& items, const std::string& configuredRoot,
                     const AssetProbe& assets, const std::vector<std::string>& worldNotes,
                     const std::vector<AtlasReport>& atlasReports, const LayerStats& stats, size_t budget,
                     AtlasTextures& renderAtlas, const zephyr::core::Status& worldStatus,
                     std::string* textOut) {
    zephyr::ui::pushMono();
    ImGui::PushTextWrapPos(0.0f);

    // Every line goes to the panel and, when a sink is given, to the same text as
    // plain lines. That sink is what makes the numbers readable when the panel is
    // wider than the window the machine will actually give us.
    const auto line = [textOut](const char* format, ...) {
        char buffer[512];
        va_list args;
        va_start(args, format);
        std::vsnprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        ImGui::TextUnformatted(buffer);
        if (textOut != nullptr) {
            *textOut += buffer;
            *textOut += '\n';
        }
    };

    line("WORLD VIEW DIAGNOSTIC");
    ImGui::Separator();

    line("items.dat: %s", itemsPath.empty() ? "<none found>" : itemsPath.c_str());
    line("  %s  (%zu items, source %s)", itemsStatus.isOk() ? "loaded" : "FAILED",
         items.size(), items.source().c_str());
    if (!itemsStatus.isOk()) {
        line("  %s", itemsStatus.error().toString().c_str());
    }

    ImGui::Separator();
    line("asset root (requested): %s", configuredRoot.c_str());
    line("asset probe root:      %s", assets.root.empty() ? "<unusable>" : assets.root.c_str());
    line("asset probe atlas dir: %s", assets.atlasDir.empty() ? "<none>" : assets.atlasDir.c_str());
    line("  %zu .rttex file(s) where the probe looked", assets.atlasCount);
    line("  %zu atlas(es) embedded in this executable", zephyr::ui::embeddedAtlasCount());
    line("texture cache root:    %s",
         renderAtlas.assetRoot().empty() ? "<unset>" : renderAtlas.assetRoot().c_str());
    line("texture cache state:   %zu resident, %zu queued, %zu failed",
         renderAtlas.residentCount(), renderAtlas.queuedCount(), renderAtlas.failedCount());

    ImGui::Separator();
    line("world parse: %s", worldStatus.isOk() ? "ok" : worldStatus.error().toString().c_str());
    line("tile layers drawn: %d  ->  %d real sprite, %d flat block", stats.sprite + stats.block,
         stats.sprite, stats.block);
    line("atlas decode budget: %zu per frame", budget);

    ImGui::Separator();
    line("TEXTURE FILES THE WORLD REFERENCES");
    for (const AtlasReport& report : atlasReports) {
        line("%s", report.file.c_str());
        if (report.resolvedPath.empty()) {
            if (zephyr::ui::isEmbeddedAtlas(report.file)) {
                line("   resolvePath: NOT ON DISK (carried in the executable)");
            } else {
                line("   resolvePath: NOT FOUND (looked in cache/game/ and the root)");
            }
        } else {
            line("   resolvePath: %s", report.resolvedPath.c_str());
        }
        if (report.decodedWidth > 0) {
            line("   decoded: %dx%d", report.decodedWidth, report.decodedHeight);
        } else if (report.decodeFailed) {
            line("   decoded: FAILED (file missing or not a readable .rttex)");
        } else {
            line("   decoded: still queued");
        }
        if (report.resolvedPath.empty() && report.presentInProbeDir) {
            line("   >> the file IS at %s but the texture cache does not look there",
                 assets.atlasDir.c_str());
        }
    }

    ImGui::Separator();
    if (stats.sprite == 0 && stats.block > 0) {
        line("EVERY TILE IS A BLOCK. The first stated reason above is the cause.");
    }
    line("WORLD COMPOSITION");
    for (const std::string& note : worldNotes) {
        line("%s", note.c_str());
    }

    ImGui::PopTextWrapPos();
    zephyr::ui::popFont();
}

/// The window's D3D11 presenter.
///
/// This mirrors `UIManager::createRenderer`/`presentFrame` step for step -- same
/// feature levels, same hardware-then-WARP order, same swap chain description --
/// because the point of this tool is to draw through the *app's* renderer. If the
/// two ever disagree, a working diagnostic would no longer say anything about the
/// app.
struct Renderer {
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swapChain = nullptr;
    ID3D11RenderTargetView* target = nullptr;
    unsigned width = 0;
    unsigned height = 0;

    bool create(GLFWwindow* window, bool forceWarp, std::string& error) {
        // Hardware first, WARP second: this tool is run on the same machines the
        // app is, and a VPS with no GPU fails a hardware request rather than
        // degrading on its own. `forceWarp` exists because the software path is
        // the one that cannot be exercised by simply running this on a desktop.
        const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                            D3D_FEATURE_LEVEL_10_0};
        constexpr UINT kLevelCount = static_cast<UINT>(std::size(levels));
        const auto attempt = [this](D3D_DRIVER_TYPE driver, const D3D_FEATURE_LEVEL* list,
                                    UINT count) {
            D3D_FEATURE_LEVEL reached = {};
            return D3D11CreateDevice(nullptr, driver, nullptr, 0, list, count, D3D11_SDK_VERSION,
                                     &device, &reached, &context);
        };

        HRESULT result = E_FAIL;
        if (!forceWarp) {
            result = attempt(D3D_DRIVER_TYPE_HARDWARE, levels, kLevelCount);
            if (result == E_INVALIDARG) {
                // A pre-11.1 runtime rejects the whole array rather than skipping
                // the one entry it does not know.
                result = attempt(D3D_DRIVER_TYPE_HARDWARE, levels + 1, kLevelCount - 1);
            }
        }
        if (FAILED(result)) {
            result = attempt(D3D_DRIVER_TYPE_WARP, levels, kLevelCount);
            if (result == E_INVALIDARG) {
                result = attempt(D3D_DRIVER_TYPE_WARP, levels + 1, kLevelCount - 1);
            }
        }
        if (FAILED(result) || device == nullptr || context == nullptr) {
            release();
            error = "no D3D11 device could be created, hardware or WARP";
            return false;
        }

        const HWND handle = glfwGetWin32Window(window);
        if (handle == nullptr) {
            release();
            error = "the window has no native handle";
            return false;
        }

        // The swap chain has to come from the factory the device came from, so the
        // two cannot land on different adapters.
        IDXGIDevice* dxgiDevice = nullptr;
        IDXGIAdapter* adapter = nullptr;
        IDXGIFactory* factory = nullptr;
        if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || dxgiDevice == nullptr ||
            FAILED(dxgiDevice->GetAdapter(&adapter)) || adapter == nullptr ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(&factory))) || factory == nullptr) {
            if (factory != nullptr) {
                factory->Release();
            }
            if (adapter != nullptr) {
                adapter->Release();
            }
            if (dxgiDevice != nullptr) {
                dxgiDevice->Release();
            }
            release();
            error = "the DXGI factory could not be reached";
            return false;
        }

        // Which adapter answered is the fact that matters on a VPS: the software
        // rasterizer identifies itself as "Microsoft Basic Render Driver".
        DXGI_ADAPTER_DESC adapterInfo = {};
        if (SUCCEEDED(adapter->GetDesc(&adapterInfo))) {
            std::printf("D3D11 adapter: %ls (vendor 0x%04X)\n", adapterInfo.Description,
                        adapterInfo.VendorId);
            std::fflush(stdout);
        }

        int bufferWidth = 0;
        int bufferHeight = 0;
        glfwGetFramebufferSize(window, &bufferWidth, &bufferHeight);

        DXGI_SWAP_CHAIN_DESC description = {};
        description.BufferCount = 2;
        description.BufferDesc.Width = static_cast<UINT>(std::max(1, bufferWidth));
        description.BufferDesc.Height = static_cast<UINT>(std::max(1, bufferHeight));
        description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        description.OutputWindow = handle;
        description.SampleDesc.Count = 1;
        description.Windowed = TRUE;
        description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

        const HRESULT created = factory->CreateSwapChain(device, &description, &swapChain);
        factory->Release();
        adapter->Release();
        dxgiDevice->Release();
        if (FAILED(created) || swapChain == nullptr) {
            release();
            error = "the swap chain could not be created";
            return false;
        }
        if (!resize(window)) {
            release();
            error = "the render target could not be created";
            return false;
        }
        return true;
    }

    bool resize(GLFWwindow* window) {
        if (swapChain == nullptr || device == nullptr) {
            return false;
        }
        int bufferWidth = 0;
        int bufferHeight = 0;
        glfwGetFramebufferSize(window, &bufferWidth, &bufferHeight);
        // A minimised window has no client area and ResizeBuffers refuses a zero.
        if (bufferWidth <= 0 || bufferHeight <= 0) {
            return false;
        }
        if (target != nullptr && width == static_cast<unsigned>(bufferWidth) &&
            height == static_cast<unsigned>(bufferHeight)) {
            return true;
        }
        if (target != nullptr) {
            // Every reference to the back buffer must be gone before it can move.
            target->Release();
            target = nullptr;
            if (FAILED(swapChain->ResizeBuffers(0, static_cast<UINT>(bufferWidth),
                                                static_cast<UINT>(bufferHeight), DXGI_FORMAT_UNKNOWN,
                                                0))) {
                return false;
            }
        }
        ID3D11Texture2D* backBuffer = nullptr;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) || backBuffer == nullptr) {
            return false;
        }
        const HRESULT created = device->CreateRenderTargetView(backBuffer, nullptr, &target);
        backBuffer->Release();
        if (FAILED(created) || target == nullptr) {
            target = nullptr;
            return false;
        }
        width = static_cast<unsigned>(bufferWidth);
        height = static_cast<unsigned>(bufferHeight);
        return true;
    }

    void present(GLFWwindow* window, float red, float green, float blue) {
        if (context == nullptr || !resize(window)) {
            return;
        }
        const float clear[4] = {red, green, blue, 1.0f};
        context->OMSetRenderTargets(1, &target, nullptr);
        context->ClearRenderTargetView(target, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        static_cast<void>(swapChain->Present(1, 0));
    }

    void release() {
        if (target != nullptr) {
            target->Release();
            target = nullptr;
        }
        if (swapChain != nullptr) {
            swapChain->Release();
            swapChain = nullptr;
        }
        if (context != nullptr) {
            context->Release();
            context = nullptr;
        }
        if (device != nullptr) {
            device->Release();
            device = nullptr;
        }
        width = 0;
        height = 0;
    }
};

} // namespace

int main() {
    // -- items.dat -----------------------------------------------------------
    const std::string exeDir = zephyr::game::executableDirectory();
    std::string itemsPath;
    for (const std::string& candidate :
         {exeDir + "\\items.dat", envOr("LOCALAPPDATA") + "\\Growtopia\\cache\\items.dat"}) {
        std::error_code error;
        if (fs::is_regular_file(candidate, error)) {
            itemsPath = candidate;
            break;
        }
    }

    ItemDatabase items;
    zephyr::core::Status itemsStatus = zephyr::core::Error(
        zephyr::core::ErrorCode::ITEM_DATABASE_FAILED,
        "no items.dat found next to the exe or in the install");
    if (!itemsPath.empty()) {
        itemsStatus = items.loadFromFile(itemsPath);
    }
    if (!itemsStatus.isOk()) {
        items.loadBuiltIn();
    }

    // -- asset root, resolved exactly the way the app resolves it -------------
    std::string configuredRoot = envOr("WORLDVIEW_ASSET_ROOT");
    const bool explicitRoot = !configuredRoot.empty();
    if (!explicitRoot) {
        const std::string localAppData = envOr("LOCALAPPDATA");
        if (!localAppData.empty()) {
            configuredRoot = localAppData + "\\Zephyr";
        }
    }
    // What the app's World tab does: the probe's *root* is handed to the texture
    // cache, not its atlas directory. An explicitly set WORLDVIEW_ASSET_ROOT is
    // probed with no fallback -- the same rule `assets.game_asset_root` follows in
    // the app -- because otherwise an empty directory would silently fall through
    // to a real Growtopia install and the embedded-atlas path could never be
    // isolated.
    const AssetProbe assets = explicitRoot ? zephyr::game::probeAssetRoot(configuredRoot)
                                           : zephyr::game::resolveAssetRoot(configuredRoot);

    // -- window / D3D11 / ImGui ----------------------------------------------
    if (glfwInit() == 0) {
        fatal("GLFW could not be initialised");
        return 1;
    }
    // GLFW supplies the window and the input and nothing else: the app presents
    // through D3D11, and GLFW_NO_API is what stops it from initialising WGL and
    // loading opengl32.dll for a context nobody draws with.
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    // Size from the monitor's work area: Windows refuses a window larger than the
    // screen and silently clips it, which leaves ImGui believing it has more room
    // than it does and the diagnostic panel off the right edge.
    int windowWidth = 1600;
    int windowHeight = 900;
    if (const std::string wh = envOr("WORLDVIEW_SIZE"); !wh.empty()) {
        const size_t cross = wh.find('x');
        if (cross != std::string::npos) {
            windowWidth = std::max(320, std::atoi(wh.substr(0, cross).c_str()));
            windowHeight = std::max(240, std::atoi(wh.substr(cross + 1).c_str()));
        }
    }
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
        int workX = 0;
        int workY = 0;
        int workWidth = 0;
        int workHeight = 0;
        glfwGetMonitorWorkarea(monitor, &workX, &workY, &workWidth, &workHeight);
        if (workWidth > 400 && workHeight > 400) {
            windowWidth = std::min(windowWidth, workWidth - 40);
            windowHeight = std::min(windowHeight, workHeight - 40);
        }
    }
    GLFWwindow* window = glfwCreateWindow(windowWidth, windowHeight, "WorldViewTest", nullptr, nullptr);
    if (window == nullptr) {
        fatal("cannot create the window");
        glfwTerminate();
        return 1;
    }

    Renderer renderer;
    std::string rendererError;
    if (!renderer.create(window, !envOr("WORLDVIEW_FORCE_WARP").empty(), rendererError)) {
        fatal(rendererError.c_str());
        glfwDestroyWindow(window);
        glfwTerminate();
        return 1;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui_ImplGlfw_InitForOther(window, true);
    ImGui_ImplDX11_Init(renderer.device, renderer.context);

    zephyr::ui::loadFonts({}, 1.0f);
    zephyr::ui::applyTheme(zephyr::ui::activeTheme());

    // -- the two atlas caches ------------------------------------------------
    // The render cache gets exactly the app's root. The probe cache exists only
    // so the panel can say what a file decodes to without making the render
    // cache succeed.
    AtlasTextures renderAtlas;
    renderAtlas.setAssetRoot(assets.root);
    renderAtlas.setDevice(renderer.device);
    AtlasTextures probeAtlas;
    probeAtlas.setAssetRoot(assets.root);
    probeAtlas.setDevice(renderer.device);

    // -- a standalone bot holding a hand-built world -------------------------
    EventBus bus;
    zephyr::bot::BotConfig config;
    config.name = "worldview";
    Bot bot(1, config, &bus, &items);

    std::vector<std::string> worldNotes;
    if (const std::string wh = envOr("WORLDVIEW_WORLD"); !wh.empty()) {
        const size_t cross = wh.find('x');
        if (cross != std::string::npos) {
            kWorldWidth = std::max(4, std::atoi(wh.substr(0, cross).c_str()));
            kWorldHeight = std::max(4, std::atoi(wh.substr(cross + 1).c_str()));
        }
    }
    const WorldIds ids = resolveIds(items, worldNotes);
    const std::vector<uint8_t> blob = buildWorldBlob(ids, worldNotes);
    const zephyr::core::Status worldStatus = bot.loadWorldData(blob);

    {
        zephyr::game::Player local;
        local.netId = 1;
        local.name = "Zephyr (local)";
        local.x = 15;
        local.y = 12;
        local.worldX = 15.0f * 32.0f;
        local.worldY = 12.0f * 32.0f;
        bot.players().setLocalPlayer(1);
        bot.players().add(local);

        zephyr::game::Player guest;
        guest.netId = 2;
        guest.name = "Guest";
        guest.x = 18;
        guest.y = 13;
        guest.worldX = 18.0f * 32.0f;
        guest.worldY = 13.0f * 32.0f;
        bot.players().add(guest);
    }

    const std::vector<std::string> textureFiles = distinctTextureFiles(items, ids);

    WorldCanvas canvas;
    WorldCanvasState state;
    state.showMissingIds = true;
    // The flat-block mode is the flag we are trying to rule out: this tool
    // exists to prove the sprite path draws the world.
    state.flatBlocks = false;
    if (const std::string mt = envOr("WORLDVIEW_MIN_TILE"); !mt.empty()) {
        state.minTilePixels = static_cast<float>(std::atof(mt.c_str()));
    }

    /// Frames to warm up before the diagnostics are dumped. The render cache
    /// decodes two atlases a frame, so a few seconds is far more than the handful
    /// of distinct texture files this world references ever needs.
    constexpr int kDumpAtFrame = 240;
    int frameIndex = 0;
    bool dumpWritten = false;

    while (glfwWindowShouldClose(window) == 0) {
        glfwPollEvents();

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        const ImGuiIO& io = ImGui::GetIO();
        // Never ask for more room than the framebuffer actually has. GLFW's
        // DisplaySize and the real framebuffer disagree on a monitor smaller than
        // the requested window, and the difference is exactly the panel.
        int fbX = 0;
        int fbY = 0;
        glfwGetFramebufferSize(window, &fbX, &fbY);
        const float scaleX = io.DisplayFramebufferScale.x > 0.0f ? io.DisplayFramebufferScale.x : 1.0f;
        const float scaleY = io.DisplayFramebufferScale.y > 0.0f ? io.DisplayFramebufferScale.y : 1.0f;
        const ImVec2 hostSize(std::min(io.DisplaySize.x, static_cast<float>(fbX) / scaleX),
                              std::min(io.DisplaySize.y, static_cast<float>(fbY) / scaleY));
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(hostSize);
        ImGui::Begin("WorldViewTest", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus);

        LayerStats stats;
        const ImVec2 available = ImGui::GetContentRegionAvail();
        const float panelWidth = std::min(560.0f, available.x * 0.45f);

        // The app's canvas starts to the right of a 168 px nav rail and a page
        // inset. WORLDVIEW_INSET reproduces that: the range arithmetic is only
        // wrong by a few pixels when the view starts at x=0.
        const float insetW = std::max(0.0f, static_cast<float>(std::atof(envOr("WORLDVIEW_INSET").c_str())));
        if (insetW > 0.0f) {
            ImGui::Dummy(ImVec2(insetW, 0.0f));
            ImGui::SameLine();
        }
        ImGui::BeginChild("##canvas", ImVec2(available.x - panelWidth - insetW - 8.0f, available.y),
                          ImGuiChildFlags_Borders);
        if (worldStatus.isOk()) {
            canvas.draw(bot, state, renderAtlas, kAtlasBudget);
        } else {
            canvas.drawEmpty("the world blob did not parse");
        }
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("##diagnostics", ImVec2(0.0f, available.y), ImGuiChildFlags_Borders);
        if (worldStatus.isOk()) {
            countLayers(bot, items, renderAtlas, stats);
        }
        const std::vector<AtlasReport> reports =
            reportAtlases(textureFiles, renderAtlas, probeAtlas, assets);
        std::string diagText;
        drawDiagnostics(itemsPath, itemsStatus, items, configuredRoot, assets, worldNotes, reports,
                        stats, kAtlasBudget, renderAtlas, worldStatus, &diagText);
        ImGui::EndChild();

        ImGui::End();

        // Once, after the world has settled: the same lines the panel shows, as
        // plain text, so the numbers survive a window too narrow to show them.
        // `WORLDVIEW_DUMP` writes them to a file as well; stdout is redirected by
        // whoever launched us.
        if (!dumpWritten && frameIndex >= kDumpAtFrame) {
            dumpWritten = true;
            const std::string target = envOr("WORLDVIEW_DUMP");
            if (!target.empty()) {
                std::ofstream out(target, std::ios::binary | std::ios::trunc);
                out << diagText;
            }
            std::fputs(diagText.c_str(), stdout);
            std::fflush(stdout);
        }
        ++frameIndex;

        ImGui::Render();
        // The presenter clears and resizes the back buffer itself, exactly as the
        // app's presentFrame does; the clear colour is the app's near-black.
        renderer.present(window, 0.03f, 0.03f, 0.04f);
    }

    // The caches own shader resource views, so they have to give them back before
    // the device goes down -- the same ordering UIManager::shutdown uses.
    renderAtlas.clear();
    probeAtlas.clear();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    renderer.release();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
