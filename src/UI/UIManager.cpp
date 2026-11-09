#include "UI/UIManager.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

// windows.h is unavoidable — shellapi.h needs its types and will not compile
// standalone. The macros are the hazard, not the header: WIN32_LEAN_AND_MEAN
// drops the Winsock/GDI/directx declarations this file has no use for, and
// NOMIN_MAX is required because windows.h otherwise defines min/max as macros,
// which breaks every std::max/std::min in the file including the ones this
// translation unit already used before the include existed.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
// The renderer is D3D11 through DXGI. Both are system DLLs on Windows 10 and
// Server 2016+ -- nothing here is redistributed with the app.
#include <d3d11.h>
#include <dxgi.h>
// GLFW supplies only the window and the input now, so the native handle has to
// be exposed to create the swap chain for it.
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_glfw.h>

#include "Commands/CommandRegistry.hpp"
#include "Bot/BotManager.hpp"
#include "Bot/BotProxyStatus.hpp"
#include "Core/Application.hpp"
#include "Core/DiscordConstants.hpp"
#include "Core/LicenseEndpoint.hpp"
#include "Core/Logger.hpp"
#include "Core/SecurityIntegrity.hpp"
#include "Core/Update.hpp"
#include "Core/Version.hpp"
#include "UI/Panels/BotDetailPanel.hpp"
#include "UI/Panels/BotsPanel.hpp"
#include "UI/Panels/FleetPanel.hpp"
#include "UI/Panels/ConsolePanel.hpp"
#include "UI/Panels/ItemPanel.hpp"
#include "UI/Panels/PlayerPanel.hpp"
#include "UI/Panels/ProxyPanel.hpp"
#include "UI/Panels/ScriptPanel.hpp"
#include "UI/Panels/SwitchPanel.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/Panels/GrowScanPanel.hpp"
#include "UI/Panels/WorldPage.hpp"
#include "UI/LicenseDialog.hpp"
#include "UI/Login/WebView2Runtime.hpp"
#include "UI/UIAnim.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UINotify.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

using zephyr::core::Error;
using zephyr::core::ErrorCode;
using zephyr::core::Status;

namespace zephyr::ui {

namespace {

constexpr const char* kSubsystem = "ui";

/// Theme token as an ImVec4, so the title bar's hand-drawn fills read like the
/// rest of the theme code instead of raw float4 indices.
ImVec4 rgba(const float* color, float alpha = 1.0f) {
    return ImVec4(color[0], color[1], color[2], alpha);
}

/// The window opens at this size in logical points, and is centred in the
/// monitor's work area.
///
/// 1120x720 is the size at which every page still fits its content: the bot
/// table, the world map plus inspector, and the settings form all read without
/// a horizontal scrollbar. Before this the window was 80% of the whole screen,
/// which on a 1080p monitor is full height plus a taskbar — the application
/// looked like it was taking the machine rather than running on it.
constexpr int kDefaultWindowWidth = 1120;
constexpr int kDefaultWindowHeight = 720;

/// Never larger than this fraction of the work area, so the desktop is always
/// visible behind the window.
constexpr float kMaxWorkAreaFraction = 0.78f;
/// Below these the layouts stop working: a two column split and a table with
/// seven fixed columns need somewhere to put them.
constexpr int kMinWindowWidth = 720;
constexpr int kMinWindowHeight = 480;
/// The gate is a small fixed dialog: one card, centred, with no resize grips.
/// Sized to the card (400x250 logical) plus the title bar, the padding and the
/// server line under the form.
constexpr int kGateWindowWidth = 460;
constexpr int kGateWindowHeight = 360;
/// The navigation rail falls back to icons on its own below this width, so a
/// narrow window keeps its page area rather than losing it to the rail.
// Below either bound the rail collapses to icons instead of shrinking its rows
// to an unusable 20px. 900x600 is the point where nine labelled rows, the brand
// block and the footer stop fitting comfortably.
constexpr float kCompactNavigationWidth = 900.0f;
constexpr float kCompactNavigationHeight = 600.0f;

/// How long an unfocused window waits for input between frames. Ten frames a
/// second is enough to keep the UI truthful while nobody is looking at it, and it
/// is the difference between a VPS running one core flat and running a fraction
/// of one. Input wakes the wait immediately, so this is a ceiling on idle work,
/// not a floor on responsiveness.
constexpr double kIdleFrameSeconds = 0.1;
constexpr double kRemoteFrameSeconds = 1.0 / 30.0;

/// Where the license server lives when nothing is configured. Overridable with
/// license.activation_url; a released build should point that at a host the
/// user can actually reach, since the loopback default only works next to a
/// server running on the same machine. The literal is obfuscated in
/// Core/LicenseEndpoint.cpp so it does not appear in `strings`.

/// Builds the header's ping readout from real samples only.
///
/// `BotSnapshot::pingMs` comes from the game's own exchange: the server sends
/// packetType 0x16 with its own elapsed counter and the client answers with its
/// own, and the difference is the estimate. It is not a round trip measurement,
/// because the two counters start independently, and it reads 0 on a very fast
/// link. A bot that has not exchanged a ping yet reports 0, which is
/// indistinguishable from a genuine 0, so a bot only counts once it is online
/// and has reported a non-zero sample.
StatusKind statusKindFor(const bot::BotState state) {
    // Mirrors botStateKind (Panels/BotStatusText.hpp): one mapping for a state
    // wherever it is drawn. A connected/in-world bot is live (Running/cyan),
    // a bot mid-login is a wait (Warning), and Success/green stays reserved
    // for completed outcomes rather than for being online.
    if (state == bot::BotState::InWorld || state == bot::BotState::Connected) {
        return StatusKind::Running;
    }
    if (state == bot::BotState::Error || state == bot::BotState::Banned) {
        return StatusKind::Error;
    }
    switch (state) {
    case bot::BotState::Connecting:
    case bot::BotState::GettingServerAddress:
    case bot::BotState::ConnectingGameServer:
    case bot::BotState::ChangingSubserver:
    case bot::BotState::Authenticating:
    case bot::BotState::JoiningServer:
    case bot::BotState::EnteringWorld:
    case bot::BotState::Reconnecting:
        return StatusKind::Warning;
    default:
        return StatusKind::Idle;
    }
}

WorkspaceStatus workspaceStatusFor(const PanelContext& context) {
    WorkspaceStatus status;
    if (context.app != nullptr && context.app->bots != nullptr) {
        const bot::BotManager& bots = *context.app->bots;
        size_t online = 0;
        size_t inWorld = 0;
        size_t banned = 0;
        size_t proxied = 0;
        size_t direct = 0;
        size_t proxyDown = 0;
        for (const bot::Bot* each : bots.all()) {
            const bot::BotSnapshot snapshot = each->snapshot();
            if (bot::isOnline(snapshot.state)) {
                ++online;
            }
            if (snapshot.state == bot::BotState::InWorld) {
                ++inWorld;
            }
            if (snapshot.state == bot::BotState::Banned) {
                ++banned;
            }
            // Live proxy state, via the same resolver the Switch table uses.
            // The old segment read proxy.pool.routing from config, so a bot
            // with routing=single but no pool entry reported "proxy single"
            // while actually connecting direct.
            const bot::BotProxyStatus proxy = bot::resolveProxyStatus(snapshot, bots.proxyPool());
            if (proxy.state == bot::ProxyLinkState::Proxied) {
                ++proxied;
            } else if (proxy.state == bot::ProxyLinkState::Direct) {
                ++direct;
            } else if (proxy.state == bot::ProxyLinkState::ProxyDown) {
                ++proxyDown;
            }
        }
        if (proxyDown > 0) {
            status.proxy = "proxy down: " + std::to_string(proxyDown);
        } else if (proxied > 0) {
            status.proxy = "proxy: " + std::to_string(proxied) + " proxied";
            if (direct > 0) {
                status.proxy += " · " + std::to_string(direct) + " direct";
            }
        } else if (direct > 0) {
            status.proxy = "proxy: " + std::to_string(direct) + " direct";
        }
        // Nothing connected and nothing down: no segment. A stopped fleet
        // with no proxy is idle, not a proxy fault, so it stays blank.
        // "1 bot(s)" is the kind of jagged text that makes a status bar read as
        // debug output; the count is the first number a user looks at, so it
        // gets the right plural.
        const std::string botCount = bots.count() == 1
                                         ? "1 bot"
                                         : std::to_string(bots.count()) + " bots";
        const size_t total = bots.count();
        const double banRate = total > 0 ? static_cast<double>(banned) * 100.0 /
                                              static_cast<double>(total)
                                         : 0.0;
        char banRateText[16] = {};
        std::snprintf(banRateText, sizeof(banRateText), "%.2f", banRate);
        status.fleet = botCount + " · " + std::to_string(online) + " online · " +
                       std::to_string(inWorld) + " in world · Local online: " +
                       std::to_string(online) + " · Ban rate: " + banRateText + "%";
        if (const bot::Bot* selected = bots.find(context.selectedBotId); selected != nullptr) {
            const bot::BotSnapshot snapshot = selected->snapshot();
            status.botKind = statusKindFor(snapshot.state);
            status.botName = botDisplayName(snapshot);
            status.botState = bot::toString(snapshot.state);
            status.world = snapshot.worldName;
        }
    }

    // The footer popup owns build/channel details. Repeating the full version,
    // channel and license allowance along the bottom consumed the workspace and
    // looked like diagnostic output rather than useful live status.
    status.version.clear();
    return status;
}

} // namespace

void PanelContext::runCommand(const std::string& line) {
    if (commands == nullptr) {
        return;
    }
    const commands::CommandResult result = commands->execute(line);
    if (!result.ok) {
        notify(result.output, StatusKind::Error);
    } else if (!result.output.empty()) {
        notify(result.output, StatusKind::Neutral);
    }
}

UIManager::UIManager() = default;

UIManager::~UIManager() { shutdown(); }

Status UIManager::initialize(core::Application& application) {
    application_ = &application;
    context_.app = &application.context();
    context_.application = &application;

    if (!glfwInit()) {
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "GLFW could not be initialised");
    }
    // No graphics API for GLFW: it is asked for a window and an input queue and
    // nothing else. This is also what stops GLFW initialising WGL, the only thing
    // in the process that would load opengl32.dll at runtime
    // (third_party/glfw/src/win32_window.c:1502 guards it on the client API).
    // The renderer is D3D11; see createRenderer().
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_VISIBLE, GLFW_TRUE);
    // The OS title bar is dropped: the app paints its own, so the window buttons
    // and the drag strip match the theme instead of the desktop's. The window is
    // still resizable, through the grips handleWindowResize() implements.
    glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);

    buildTitle();
    // The working size: placed and sized from the monitor's *work area*, not its
    // size. A taskbar or a dock is part of the screen but not of the space an
    // application may use, and taking 80% of the screen meant 80% plus a
    // taskbar. Centring in the work area also means the window is in the same
    // place on every launch, which is most of what "feels like an application"
    // is.
    int workingWidth = kDefaultWindowWidth;
    int workingHeight = kDefaultWindowHeight;
    // The gate is scaled with the display, like the card it holds, so the dialog
    // does not arrive too small on a HiDPI screen.
    float gateScale = 1.0f;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
        int workX = 0;
        int workY = 0;
        int workWidth = 0;
        int workHeight = 0;
        glfwGetMonitorWorkarea(monitor, &workX, &workY, &workWidth, &workHeight);
        if (workWidth > 0 && workHeight > 0) {
            const int maxWidth = static_cast<int>(static_cast<float>(workWidth) * kMaxWorkAreaFraction);
            const int maxHeight =
                static_cast<int>(static_cast<float>(workHeight) * kMaxWorkAreaFraction);
            workingWidth = std::clamp(std::min(kDefaultWindowWidth, maxWidth), kMinWindowWidth,
                                      1920);
            workingHeight = std::clamp(std::min(kDefaultWindowHeight, maxHeight),
                                       kMinWindowHeight, 1200);
        }
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        glfwGetMonitorContentScale(monitor, &scaleX, &scaleY);
        if (scaleX > 0.0f) {
            gateScale = scaleX;
        }
    }
    workingWidth_ = workingWidth;
    workingHeight_ = workingHeight;

    // The app refuses to show anything until a license verifies, and the gate is
    // a small dialog. The window opens at the size its first screen needs.
    const bool initiallySignedIn =
        context_.app != nullptr && context_.app->license.isActive();
    gatedLayout_ = !initiallySignedIn;

    const int gateWidth = static_cast<int>(static_cast<float>(kGateWindowWidth) * gateScale);
    const int gateHeight = static_cast<int>(static_cast<float>(kGateWindowHeight) * gateScale);
    const int initialWidth = gatedLayout_ ? gateWidth : workingWidth_;
    const int initialHeight = gatedLayout_ ? gateHeight : workingHeight_;
    int windowX = 0;
    int windowY = 0;
    centerOnWorkArea(initialWidth, initialHeight, windowX, windowY);

    window_ = glfwCreateWindow(initialWidth, initialHeight, title_.c_str(), nullptr, nullptr);
    if (window_ == nullptr) {
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "cannot create the application window");
    }
    glfwSetWindowPos(window_, windowX, windowY);

    // File drops from Explorer. The ImGui GLFW backend deliberately avoids the
    // window user pointer (its own source says so: "this is a single and shared
    // resource"), so it is free for the app. GLFW runs this on the pollEvents
    // thread, which is this one, so the list needs no lock.
    glfwSetWindowUserPointer(window_, this);
    glfwSetDropCallback(window_, [](GLFWwindow* window, int count, const char** paths) {
        auto* self = static_cast<UIManager*>(glfwGetWindowUserPointer(window));
        if (self == nullptr || paths == nullptr) {
            return;
        }
        for (int i = 0; i < count; ++i) {
            if (paths[i] != nullptr && paths[i][0] != '\0') {
                self->droppedFiles_.emplace_back(paths[i]);
            }
        }
    });

    if (gatedLayout_) {
        // A fixed dialog: min == max == the gate size, so there is nothing to
        // drag and no resize grips while signing in.
        glfwSetWindowSizeLimits(window_, gateWidth, gateHeight, gateWidth, gateHeight);
    } else {
        glfwSetWindowSizeLimits(window_, kMinWindowWidth, kMinWindowHeight, GLFW_DONT_CARE,
                                GLFW_DONT_CARE);
    }

    // The renderer presents into the window, so it cannot exist before it.
    const Status renderer = createRenderer();
    if (!renderer.isOk()) {
        return renderer;
    }
    // The product mark is uploaded into the freshly created device. A missing or
    // undecodable logo is not fatal: the brand falls back to the glyph.
    brandLogo_.init(d3dDevice_, L"LOGO_ZEPHYR_PNG");

    IMGUI_CHECKVERSION();
    imguiContext_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(imguiContext_);
    ImGuiIO& io = ImGui::GetIO();
    // A single fixed window replaces docking: the host owns the viewport, so
    // there is nothing to dock or undock and no floating panel can escape.
    io.ConfigFlags &= ~ImGuiConfigFlags_DockingEnable;
    io.ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    ImGui_ImplGlfw_InitForOther(window_, true);
    ImGui_ImplDX11_Init(d3dDevice_, d3dContext_);

    updateDpi();
    if (context_.app != nullptr) {
        addFontSearchRoot(context_.app->storage.root() + "/assets/fonts");
    }
    refreshTheme();

    bots_ = std::make_unique<BotsPanel>();
    fleet_ = std::make_unique<FleetPanel>();
    botDetail_ = std::make_unique<BotDetailPanel>();
    proxy_ = std::make_unique<ProxyPanel>();
    world_ = std::make_unique<WorldPage>();
    players_ = std::make_unique<PlayerPanel>();
    items_ = std::make_unique<ItemPanel>();
    scripts_ = std::make_unique<ScriptPanel>();
    switcher_ = std::make_unique<SwitchPanel>();
    console_ = std::make_unique<ConsolePanel>();
    growscan_ = std::make_unique<GrowScanPanel>();
    licenseDialog_ = std::make_unique<LicenseDialog>();
    // The sprite cache uploads through the same device the renderer draws with,
    // and it is emptied before that device is released.
    atlas_.setDevice(d3dDevice_);
    context_.atlas = &atlas_;
    syncAssetRoot();

    licenseService_ = std::make_shared<net::LicenseService>(
        context_.app->license, context_.app->secrets, context_.app->http,
        core::defaultLicenseServer());
    syncLicenseServer();

    // The login controller owns the async exchange; the view reads the state it
    // writes. The controller is bound to the state before the server URL is
    // pushed so the footer and the error details see it.
    loginController_.initialize(licenseService_, &context_.app->tasks);
    loginController_.bindState(loginState_);
    loginController_.setServerUrl(licenseServerUrl());

    // Application::startup already verified whatever envelope was in the store,
    // so the gate only reads the state the rest of the app sees. It does not
    // restore anything itself: two code paths restoring independently is how a
    // headless run and a windowed run end up disagreeing.
    signedIn_ = context_.app->license.isActive();
    if (signedIn_) {
        const net::LicenseState active = licenseService_->describeActive();
        loginState_.phase = login::LoginPhase::Success;
        loginState_.signedIn = true;
        loginState_.server = login::ServerStatus::Online;
        loginState_.licensee = active.licensee;
        loginState_.edition = active.edition;
        loginState_.maxBots = active.maxBots;
        loginState_.nextHeartbeatSeconds = active.nextHeartbeatSeconds;
        loginState_.offlineGrace = active.offlineGrace;
    } else {
        // A code is on this PC but nothing is active: the license lapsed (or was
        // revoked). The gate offers "Extend with a key" next to Activate, because
        // a returning user almost always needs to add days, not re-enter a code.
        loginState_.expiredPrior = licenseService_->hasLapsedStoredCode();
    }

    LUM_INFO(kSubsystem, "UI initialised (%d pages, fonts from %s)", pageCount(),
             resolvedFontDirectory().empty() ? "engine default" : resolvedFontDirectory().c_str());
    // A capability, not a preference: the Google sign-in pane needs a WebView2
    // Runtime, and a rented Windows Server is exactly the machine that does not
    // have one. Reported here so the state is visible before anyone presses the
    // button, and so a support report says which of the two it is without a
    // screenshot of the failure.
    const std::string webView2 = webView2RuntimeVersion();
    LUM_INFO(kSubsystem, "WebView2 runtime: %s",
             webView2.empty() ? "not installed (Google sign-in will offer to install it)"
                              : webView2.c_str());
    return Status::ok();
}

void UIManager::syncLicenseServer() {
    if (context_.app == nullptr) {
        return;
    }
    const std::string configured =
        context_.app->config.getString("license.activation_url", core::defaultLicenseServer());
    licenseService_->setBaseUrl(configured.empty() ? core::defaultLicenseServer() : configured);
    loginController_.setServerUrl(licenseServerUrl());
}

std::string UIManager::licenseServerUrl() const {
    if (licenseService_ == nullptr) {
        return core::defaultLicenseServer();
    }
    return licenseService_->baseUrl();
}

void UIManager::syncAssetRoot() {
    if (context_.app == nullptr) {
        return;
    }
    const game::AssetProbe& assets = context_.app->assets;
    // An unusable root still gets set, so the cache reports the same failing
    // path the World tab does instead of quietly looking somewhere else.
    atlas_.setAssetRoot(assets.root);
    // 512 entries is several screens of unique sprites. The old default of 24
    // was smaller than one screen, so the LRU evicted sprites the very next
    // frame -- each evicted sprite re-queued, drew as a placeholder while it
    // decoded, then vanished again: the world visibly blinked.
    const int64_t capacity = context_.app->config.getInt("assets.atlas_cache_size", 512);
    atlas_.setCapacity(capacity < 4 ? 4 : static_cast<size_t>(capacity));
    if (assets.root.empty()) {
        LUM_WARN(kSubsystem, "renderer has no asset root; every tile falls back to an id block");
    } else {
        LUM_INFO(kSubsystem, "renderer asset root: %s (%zu atlas file(s) discovered)",
                 assets.root.c_str(), assets.atlasCount);
    }
}

void UIManager::buildTitle() {
#ifdef NDEBUG
    // Release builds carry the real version number; the owner bumps it at each
    // release (0.1.0, 1.0.1, 1.0.2, …) and ships only this build.
    title_ = std::string(ZEPHYR_DISPLAY_NAME) + " by Arvy v " ZEPHYR_VERSION_STRING;
#else
    // Debug builds are never distributed; they label themselves as debug so a
    // debug window can never be mistaken for a release artifact.
    title_ = std::string(ZEPHYR_DISPLAY_NAME) + " by Arvy DEBUG VERSION";
#endif
}

void UIManager::centerOnWorkArea(int width, int height, int& x, int& y) const {
    x = 0;
    y = 0;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
        int workX = 0;
        int workY = 0;
        int workWidth = 0;
        int workHeight = 0;
        glfwGetMonitorWorkarea(monitor, &workX, &workY, &workWidth, &workHeight);
        if (workWidth > 0 && workHeight > 0) {
            x = workX + (workWidth - width) / 2;
            y = workY + (workHeight - height) / 2;
        }
    }
}

void UIManager::setGatedLayout(bool gated) {
    if (window_ == nullptr || gated == gatedLayout_) {
        return;
    }
    gatedLayout_ = gated;
    const float scale = dpiScale_ > 0.0f ? dpiScale_ : 1.0f;
    int width = 0;
    int height = 0;
    if (gated) {
        width = static_cast<int>(static_cast<float>(kGateWindowWidth) * scale);
        height = static_cast<int>(static_cast<float>(kGateWindowHeight) * scale);
        // A fixed dialog: the min and max agree, so there are no OS grips and
        // the window cannot be stretched away from the card.
        glfwSetWindowSizeLimits(window_, width, height, width, height);
    } else {
        width = workingWidth_;
        height = workingHeight_;
        glfwSetWindowSizeLimits(window_, kMinWindowWidth, kMinWindowHeight, GLFW_DONT_CARE,
                                GLFW_DONT_CARE);
    }
    int x = 0;
    int y = 0;
    centerOnWorkArea(width, height, x, y);
    glfwSetWindowSize(window_, width, height);
    glfwSetWindowPos(window_, x, y);
}

void UIManager::fitGateToCard() {
    if (window_ == nullptr || !gatedLayout_) {
        return;
    }
    const int required = static_cast<int>(std::ceil(loginView_.requiredHeight()));
    if (required <= 0) {
        return;
    }
    int width = 0;
    int height = 0;
    glfwGetWindowSize(window_, &width, &height);
    if (required <= height) {
        return;
    }
    int target = required;
    if (GLFWmonitor* monitor = glfwGetPrimaryMonitor(); monitor != nullptr) {
        int workX = 0;
        int workY = 0;
        int workWidth = 0;
        int workHeight = 0;
        glfwGetMonitorWorkarea(monitor, &workX, &workY, &workWidth, &workHeight);
        if (workHeight > 0) {
            // The work area already excludes the taskbar; leaving a tenth of it
            // keeps the gate reading as a dialog rather than a full-height pane.
            target = std::min(target, static_cast<int>(static_cast<float>(workHeight) * 0.9f));
        }
    }
    if (target <= height) {
        return;
    }
    int x = 0;
    int y = 0;
    centerOnWorkArea(width, target, x, y);
    // Limits first: the old min == max would otherwise clamp the new size back.
    glfwSetWindowSizeLimits(window_, width, target, width, target);
    glfwSetWindowSize(window_, width, target);
    glfwSetWindowPos(window_, x, y);
}

void UIManager::toggleMaximize() {
    if (window_ == nullptr || gatedLayout_) {
        return;
    }
    if (glfwGetWindowAttrib(window_, GLFW_MAXIMIZED) == GLFW_TRUE) {
        glfwRestoreWindow(window_);
    } else {
        glfwMaximizeWindow(window_);
    }
}

void UIManager::handleWindowResize() {
    // The gate is fixed and the maximised window is the monitor's, so neither
    // has anything to drag.
    if (window_ == nullptr || gatedLayout_) {
        return;
    }
    if (glfwGetWindowAttrib(window_, GLFW_MAXIMIZED) == GLFW_TRUE) {
        resizeEdge_ = -1;
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 size = io.DisplaySize;
    const ImVec2 pos = io.MousePos;
    const float margin = 5.0f;

    // The edge under the pointer, or -1. Gear order matches the bit values
    // documented on resizeEdge_: sides first, then corners.
    int edge = -1;
    if (pos.x >= 0.0f && pos.y >= 0.0f && pos.x <= size.x && pos.y <= size.y) {
        const bool left = pos.x <= margin;
        const bool right = pos.x >= size.x - margin;
        const bool top = pos.y <= margin;
        const bool bottom = pos.y >= size.y - margin;
        if (top && left) {
            edge = 4;
        } else if (top && right) {
            edge = 5;
        } else if (bottom && left) {
            edge = 6;
        } else if (bottom && right) {
            edge = 7;
        } else if (left) {
            edge = 0;
        } else if (right) {
            edge = 1;
        } else if (top) {
            edge = 2;
        } else if (bottom) {
            edge = 3;
        }
    }

    switch (edge) {
    case 0:
    case 1:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        break;
    case 2:
    case 3:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
        break;
    case 4:
    case 7:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNWSE);
        break;
    case 5:
    case 6:
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNESW);
        break;
    default:
        break;
    }

    if (resizeEdge_ < 0) {
        if (edge >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            resizeEdge_ = edge;
            double cursorX = 0.0;
            double cursorY = 0.0;
            glfwGetCursorPos(window_, &cursorX, &cursorY);
            int windowX = 0;
            int windowY = 0;
            glfwGetWindowPos(window_, &windowX, &windowY);
            // Absolute cursor position, which is what stays put as the window
            // itself moves under it.
            resizeStartX_ = static_cast<double>(windowX) + cursorX;
            resizeStartY_ = static_cast<double>(windowY) + cursorY;
            glfwGetWindowSize(window_, &resizeStartWindowWidth_, &resizeStartWindowHeight_);
            glfwGetWindowPos(window_, &resizeStartWindowX_, &resizeStartWindowY_);
        }
        return;
    }

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        resizeEdge_ = -1;
        return;
    }

    double cursorX = 0.0;
    double cursorY = 0.0;
    glfwGetCursorPos(window_, &cursorX, &cursorY);
    int windowX = 0;
    int windowY = 0;
    glfwGetWindowPos(window_, &windowX, &windowY);
    const double deltaX = (static_cast<double>(windowX) + cursorX) - resizeStartX_;
    const double deltaY = (static_cast<double>(windowY) + cursorY) - resizeStartY_;

    int width = resizeStartWindowWidth_;
    int height = resizeStartWindowHeight_;
    int x = resizeStartWindowX_;
    int y = resizeStartWindowY_;
    const bool left = resizeEdge_ == 0 || resizeEdge_ == 4 || resizeEdge_ == 6;
    const bool right = resizeEdge_ == 1 || resizeEdge_ == 5 || resizeEdge_ == 7;
    const bool top = resizeEdge_ == 2 || resizeEdge_ == 4 || resizeEdge_ == 5;
    const bool bottom = resizeEdge_ == 3 || resizeEdge_ == 6 || resizeEdge_ == 7;
    if (left) {
        width = resizeStartWindowWidth_ - static_cast<int>(deltaX);
        x = resizeStartWindowX_ + static_cast<int>(deltaX);
    } else if (right) {
        width = resizeStartWindowWidth_ + static_cast<int>(deltaX);
    }
    if (top) {
        height = resizeStartWindowHeight_ - static_cast<int>(deltaY);
        y = resizeStartWindowY_ + static_cast<int>(deltaY);
    } else if (bottom) {
        height = resizeStartWindowHeight_ + static_cast<int>(deltaY);
    }

    // Clamp against the minimum by holding the edge that is not moving, so the
    // window shrinks to the floor rather than jumping once it hits it.
    if (width < kMinWindowWidth) {
        if (left) {
            x -= kMinWindowWidth - width;
        }
        width = kMinWindowWidth;
    }
    if (height < kMinWindowHeight) {
        if (top) {
            y -= kMinWindowHeight - height;
        }
        height = kMinWindowHeight;
    }

    glfwSetWindowSize(window_, width, height);
    glfwSetWindowPos(window_, x, y);
}

void UIManager::drawTitleBar() {
    if (window_ == nullptr) {
        return;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const Palette p = palette();
    const float height = style.FontSizeBase + style.FramePadding.y * 2.0f;
    const bool maximized = glfwGetWindowAttrib(window_, GLFW_MAXIMIZED) == GLFW_TRUE;

    ImGui::PushID("titlebar");
    ImGui::BeginChild("##titlebar", ImVec2(0.0f, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    const ImVec2 barPos = ImGui::GetWindowPos();
    const ImVec2 barSize = ImGui::GetWindowSize();
    const float buttonWidth = barSize.y;
    const int buttonCount = gatedLayout_ ? 2 : 3;
    // The same right inset the page header uses, so the window controls and the
    // header's bot pill sit on one vertical line on every tab.
    const float rightInset = space(2);
    const float buttonsWidth =
        buttonWidth * static_cast<float>(buttonCount) + rightInset;
    ImDrawList* draw = ImGui::GetWindowDrawList();

    // The drag strip covers everything to the left of the buttons. It carries
    // the window, and a double click toggles maximise, which is what the OS
    // title bar used to do before it was dropped.
    ImGui::SetCursorScreenPos(barPos);
    ImGui::InvisibleButton("##drag", ImVec2(std::max(1.0f, barSize.x - buttonsWidth), barSize.y));
    if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
        // Move by the cursor's movement in *screen* space. ImGui's MouseDelta is
        // content-area-relative, so once glfwSetWindowPos moves the window under
        // a stationary cursor that delta flips sign and the window snaps back:
        // it jitters instead of tracking. Rebuilding the absolute cursor position
        // from the window origin every frame cancels the self-motion out, so only
        // real hand movement moves the window.
        double cursorX = 0.0;
        double cursorY = 0.0;
        glfwGetCursorPos(window_, &cursorX, &cursorY);
        int windowX = 0;
        int windowY = 0;
        glfwGetWindowPos(window_, &windowX, &windowY);
        const double screenX = static_cast<double>(windowX) + cursorX;
        const double screenY = static_cast<double>(windowY) + cursorY;
        if (dragAnchorValid_) {
            const int moveX = static_cast<int>(std::lround(screenX - dragAnchorScreenX_));
            const int moveY = static_cast<int>(std::lround(screenY - dragAnchorScreenY_));
            if (moveX != 0 || moveY != 0) {
                glfwSetWindowPos(window_, windowX + moveX, windowY + moveY);
            }
        }
        dragAnchorScreenX_ = screenX;
        dragAnchorScreenY_ = screenY;
        dragAnchorValid_ = true;
    } else {
        dragAnchorValid_ = false;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        toggleMaximize();
    }

    // The product name, centred in the title bar. On the gate the card already
    // carries the brand, so the bar just drags and stays clean.
    if (!gatedLayout_) {
        const float textSize = ImGui::GetFontSize();
        const float textY = barPos.y + (barSize.y - textSize) * 0.5f;
        const float textWidth = ImGui::CalcTextSize(title_.c_str()).x;
        const float titleAreaWidth = std::max(1.0f, barSize.x - buttonsWidth);
        const float textX = barPos.x + (titleAreaWidth - textWidth) * 0.5f;
        draw->AddText(ImVec2(textX, textY),
                      ImGui::ColorConvertFloat4ToU32(ImVec4(p.text[0], p.text[1], p.text[2], 0.92f)),
                      title_.c_str());
    }

    float x = barPos.x + barSize.x - buttonsWidth;


    // Minimise.
    {
        ImGui::SetCursorScreenPos(ImVec2(x, barPos.y));
        ImGui::InvisibleButton("##minimize", ImVec2(buttonWidth, barSize.y));
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) {
            draw->AddRectFilled(ImVec2(x, barPos.y), ImVec2(x + buttonWidth, barPos.y + barSize.y),
                                ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceHover)));
        }
        const ImVec2 glyphSize = ImGui::CalcTextSize(icon::WindowMinimize);
        draw->AddText(ImVec2(x + (buttonWidth - glyphSize.x) * 0.5f,
                             barPos.y + (barSize.y - glyphSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.text) : rgba(p.textMuted)),
                      icon::WindowMinimize);
        if (ImGui::IsItemClicked()) {
            glfwIconifyWindow(window_);
        }
        x += buttonWidth;
    }

    // Maximise / restore. Absent on the gate, which is a fixed dialog.
    if (!gatedLayout_) {
        ImGui::SetCursorScreenPos(ImVec2(x, barPos.y));
        ImGui::InvisibleButton("##maximize", ImVec2(buttonWidth, barSize.y));
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) {
            draw->AddRectFilled(ImVec2(x, barPos.y), ImVec2(x + buttonWidth, barPos.y + barSize.y),
                                ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceHover)));
        }
        const char* glyph = maximized ? icon::WindowRestore : icon::WindowMaximize;
        const ImVec2 glyphSize = ImGui::CalcTextSize(glyph);
        draw->AddText(ImVec2(x + (buttonWidth - glyphSize.x) * 0.5f,
                             barPos.y + (barSize.y - glyphSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.text) : rgba(p.textMuted)),
                      glyph);
        if (ImGui::IsItemClicked()) {
            toggleMaximize();
        }
        x += buttonWidth;
    }

    // Close. Its hover is the danger colour, so the one destructive button is
    // the only red thing on the bar.
    {
        ImGui::SetCursorScreenPos(ImVec2(x, barPos.y));
        ImGui::InvisibleButton("##close", ImVec2(buttonWidth, barSize.y));
        const bool hovered = ImGui::IsItemHovered();
        if (hovered) {
            draw->AddRectFilled(ImVec2(x, barPos.y), ImVec2(x + buttonWidth, barPos.y + barSize.y),
                                ImGui::ColorConvertFloat4ToU32(rgba(p.error)));
        }
        const ImVec2 glyphSize = ImGui::CalcTextSize(icon::Error);
        draw->AddText(ImVec2(x + (buttonWidth - glyphSize.x) * 0.5f,
                             barPos.y + (barSize.y - glyphSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(hovered ? ImVec4(1, 1, 1, 1) : rgba(p.textMuted)),
                      icon::Error);
        if (ImGui::IsItemClicked()) {
            windowShouldClose_ = true;
            glfwSetWindowShouldClose(window_, GLFW_TRUE);
        }
    }

    ImGui::EndChild();
    ImGui::PopID();
}
bool UIManager::animationEnabled() const {
    return context_.app == nullptr || context_.app->config.getBool("appearance.animate", true);
}

void UIManager::updateDpi() {
    if (window_ == nullptr) {
        return;
    }
    float windowScale = 1.0f;
    float framebufferScale = 1.0f;
    glfwGetWindowContentScale(window_, &windowScale, &framebufferScale);
    const float scale = windowScale > 0.0f ? windowScale : 1.0f;
    if (std::fabs(scale - dpiScale_) > 0.01f) {
        dpiScale_ = scale;
        refreshTheme();
    }
}

void UIManager::refreshTheme() {
    if (imguiContext_ == nullptr) {
        return;
    }
    ImGui::SetCurrentContext(imguiContext_);
    Theme theme = activeTheme();
    const core::Config* config = context_.app != nullptr ? &context_.app->config : nullptr;
    if (config != nullptr) {
        const float uiScale = static_cast<float>(config->getDouble("appearance.ui_scale", 1.0));
        theme.fontScale = static_cast<float>(config->getDouble("appearance.font_scale", 1.0)) * uiScale;
        theme.windowPadding *= uiScale;
        theme.itemSpacing *= uiScale;
        theme.framePadding *= uiScale;
        theme.scrollbarSize *= uiScale;
        theme.rounding = static_cast<float>(config->getDouble("appearance.rounding", 8.0));
        theme.compactRows = config->getBool("appearance.compact_rows", false);
        colorFromHex(config->getString("appearance.accent", "#D4D4DA"), theme.accent);
    }
    theme.dpiScale = dpiScale_;

    // A font size change needs a new atlas; a DPI change only rescales the style.
    if (std::fabs(theme.fontScale - fontScale_) > 0.001f) {
        fontScale_ = theme.fontScale;
        std::vector<std::string> roots;
        if (context_.app != nullptr) {
            roots.push_back(context_.app->storage.root() + "/assets/fonts");
        }
        const bool loaded = loadFonts(roots, fontScale_);
        if (!loaded) {
            LUM_WARN(kSubsystem, "no bundled fonts found, using the engine default face");
        }
    }

    applyTheme(theme);
    if (window_ != nullptr) {
        buildTitle();
        glfwSetWindowTitle(window_, title_.c_str());
    }
}

Status UIManager::createCommandRegistry() {
    commands_ = std::make_unique<commands::CommandRegistry>(context_.app);
    commands_->registerBuiltins();
    context_.commands = commands_.get();
    return Status::ok();
}

Status UIManager::createRenderer() {
    // Hardware first, then WARP explicitly, because this is not a "nice to have"
    // fallback: the machine it has to work on is a VPS with no GPU at all, where
    // a hardware request fails rather than degrading. WARP is Microsoft's software
    // rasterizer and ships with Windows 8 and Server 2012 and later, so it is
    // present exactly where a GPU is not. The documentation forbids asking for
    // WARP when hardware exists, which is why it is the second attempt.
    //
    // No D3D11_CREATE_DEVICE_DEBUG: that flag needs the optional Graphics Tools
    // feature, and without it device creation fails outright -- a Debug build that
    // only runs on machines with the SDK debug layer would be worse than no
    // debug layer at all.
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                        D3D_FEATURE_LEVEL_10_0};
    constexpr UINT kLevelCount = static_cast<UINT>(std::size(levels));

    const auto attempt = [this](D3D_DRIVER_TYPE driver, const D3D_FEATURE_LEVEL* list,
                                UINT count) {
        D3D_FEATURE_LEVEL reached = {};
        return D3D11CreateDevice(nullptr, driver, nullptr, 0, list, count, D3D11_SDK_VERSION,
                                 &d3dDevice_, &reached, &d3dContext_);
    };

    HRESULT result = attempt(D3D_DRIVER_TYPE_HARDWARE, levels, kLevelCount);
    if (result == E_INVALIDARG) {
        // A pre-11.1 runtime does not understand D3D_FEATURE_LEVEL_11_1 and refuses
        // the whole array rather than skipping the one entry.
        result = attempt(D3D_DRIVER_TYPE_HARDWARE, levels + 1, kLevelCount - 1);
    }
    if (FAILED(result)) {
        releaseRenderer();
        LUM_INFO(kSubsystem, "no hardware D3D11 device (0x%08lX); falling back to WARP",
                 static_cast<unsigned long>(result));
        result = attempt(D3D_DRIVER_TYPE_WARP, levels, kLevelCount);
        if (result == E_INVALIDARG) {
            result = attempt(D3D_DRIVER_TYPE_WARP, levels + 1, kLevelCount - 1);
        }
    }
    if (FAILED(result) || d3dDevice_ == nullptr || d3dContext_ == nullptr) {
        releaseRenderer();
        return Error(ErrorCode::SOCKET_CREATE_FAILED,
                     "no D3D11 device could be created, hardware or WARP");
    }

    const HWND handle = glfwGetWin32Window(window_);
    if (handle == nullptr) {
        releaseRenderer();
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "the window has no native handle");
    }

    // The swap chain is made by the factory the device came from, so the two
    // cannot end up on different adapters.
    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory* factory = nullptr;
    if (FAILED(d3dDevice_->QueryInterface(IID_PPV_ARGS(&dxgiDevice))) || dxgiDevice == nullptr ||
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
        releaseRenderer();
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "the DXGI factory could not be reached");
    }

    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(window_, &width, &height);

    DXGI_SWAP_CHAIN_DESC description = {};
    description.BufferCount = 2;
    description.BufferDesc.Width = static_cast<UINT>(std::max(1, width));
    description.BufferDesc.Height = static_cast<UINT>(std::max(1, height));
    description.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    description.OutputWindow = handle;
    description.SampleDesc.Count = 1;
    description.Windowed = TRUE;
    description.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const HRESULT created = factory->CreateSwapChain(d3dDevice_, &description, &swapChain_);
    factory->Release();
    adapter->Release();
    dxgiDevice->Release();
    if (FAILED(created) || swapChain_ == nullptr) {
        releaseRenderer();
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "the swap chain could not be created");
    }

    if (!resizeBackBuffer()) {
        releaseRenderer();
        return Error(ErrorCode::SOCKET_CREATE_FAILED, "the render target could not be created");
    }
    LUM_INFO(kSubsystem, "renderer ready (D3D11, %dx%d)", static_cast<int>(backBufferWidth_),
             static_cast<int>(backBufferHeight_));
    return Status::ok();
}

bool UIManager::resizeBackBuffer() {
    if (swapChain_ == nullptr || d3dDevice_ == nullptr) {
        return false;
    }
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(window_, &width, &height);
    // A minimised window has no client area, and ResizeBuffers refuses a zero
    // dimension. Returning false also skips the present, which is correct: there
    // is nothing to present to.
    if (width <= 0 || height <= 0) {
        return false;
    }
    if (renderTarget_ != nullptr && backBufferWidth_ == static_cast<unsigned>(width) &&
        backBufferHeight_ == static_cast<unsigned>(height)) {
        return true;
    }

    if (renderTarget_ != nullptr) {
        // Every reference to the back buffer has to be gone before it can be
        // resized, and the render target is the only one we hold.
        renderTarget_->Release();
        renderTarget_ = nullptr;
        if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(width),
                                             static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
            return false;
        }
        // Logged because a failed resize is invisible from outside: the frame is
        // simply dropped, so the window would freeze while the app still reports
        // itself healthy. This is the line that tells the two apart on a VPS.
        LUM_INFO(kSubsystem, "back buffer resized to %dx%d", width, height);
    }

    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) || backBuffer == nullptr) {
        return false;
    }
    const HRESULT created = d3dDevice_->CreateRenderTargetView(backBuffer, nullptr, &renderTarget_);
    backBuffer->Release();
    if (FAILED(created) || renderTarget_ == nullptr) {
        renderTarget_ = nullptr;
        return false;
    }
    backBufferWidth_ = static_cast<unsigned>(width);
    backBufferHeight_ = static_cast<unsigned>(height);
    return true;
}

void UIManager::releaseRenderer() {
    // Reverse of creation, and only ever after the atlas cache has handed its
    // views back. The brand mark is released here too, before the device.
    brandLogo_.release();
    atlas_.clear();
    context_.atlas = nullptr;
    if (renderTarget_ != nullptr) {
        renderTarget_->Release();
        renderTarget_ = nullptr;
    }
    if (swapChain_ != nullptr) {
        swapChain_->Release();
        swapChain_ = nullptr;
    }
    if (d3dContext_ != nullptr) {
        d3dContext_->Release();
        d3dContext_ = nullptr;
    }
    if (d3dDevice_ != nullptr) {
        d3dDevice_->Release();
        d3dDevice_ = nullptr;
    }
    backBufferWidth_ = 0;
    backBufferHeight_ = 0;
}

void UIManager::presentFrame(float red, float green, float blue) {
    if (d3dContext_ == nullptr || !resizeBackBuffer()) {
        return;
    }
    const float clear[4] = {red, green, blue, 1.0f};
    d3dContext_->OMSetRenderTargets(1, &renderTarget_, nullptr);
    d3dContext_->ClearRenderTargetView(renderTarget_, clear);
    // Sets its own viewport and saves and restores the device state around the
    // draw (imgui_impl_dx11.cpp:120, :344), so nothing here has to.
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    // Sync interval 1 is vsync where there is a display, which is what paces the
    // loop on a desktop exactly as glfwSwapInterval(1) did. On a VPS there is
    // nothing to sync to and the unfocused wait in processInput() is what bounds
    // the rate.
    static_cast<void>(swapChain_->Present(1, 0));
}

void UIManager::shutdown() {
    // The cache owns shader resource views, so it has to give them back before the
    // renderer backend and the device go down. The same ordering rule the OpenGL
    // build had, for the same reason.
    atlas_.clear();
    context_.atlas = nullptr;
    if (imguiContext_ == nullptr) {
        releaseRenderer();
        return;
    }
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    imguiContext_ = nullptr;
    if (window_ != nullptr) {
        // After the back end, before the window: the swap chain holds the window.
        releaseRenderer();
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    glfwTerminate();
    LUM_INFO(kSubsystem, "UI shut down");
}

const char* UIManager::windowTitle() const {
    if (title_.empty()) {
        return ZEPHYR_DISPLAY_NAME;
    }
    return title_.c_str();
}

void UIManager::focusPage(Page page) {
    if (page < Page::Count) {
        page_ = page;
    }
}

NavFooter UIManager::buildNavFooter() const {
    NavFooter footer;
    // The version row always reads from the compiled constants, so it is right
    // before any config has been read and cannot drift from the binary.
    footer.version = std::string("v") + ZEPHYR_VERSION_STRING + " · " + ZEPHYR_CHANNEL;
    footer.channelKind = std::string_view(ZEPHYR_CHANNEL) == "development"
                             ? StatusKind::Warning
                             : StatusKind::Success;

    // Update indicator. An empty manifest is a legitimate configuration, not a
    // failure, so it says "off" rather than showing an error the user cannot
    // clear without editing a file.
    if (context_.app != nullptr) {
        const core::UpdateChecker& updates = context_.app->updates;
        switch (updates.state()) {
        case core::UpdateState::Checking:
            footer.updateText = "Checking for updates...";
            footer.updateKind = StatusKind::Neutral;
            break;
        case core::UpdateState::UpToDate:
            footer.updateText = "Up to date";
            footer.updateKind = StatusKind::Success;
            break;
        case core::UpdateState::Available: {
            const std::optional<core::ReleaseInfo> release = updates.release();
            footer.updateText = release.has_value() && !release->version.empty()
                                    ? "Update " + release->version
                                    : "Update available";
            footer.updateKind = StatusKind::Warning;
            break;
        }
        case core::UpdateState::Failed:
            footer.updateText = "Update check failed";
            footer.updateKind = StatusKind::Error;
            footer.updateClickable = true;
            break;
        case core::UpdateState::Disabled:
            footer.updateText = "Updates off";
            footer.updateKind = StatusKind::Neutral;
            break;
        case core::UpdateState::Idle:
        default:
            footer.updateText = "Check for updates";
            footer.updateKind = StatusKind::Neutral;
            footer.updateClickable = true;
            break;
        }
    }

    // License summary (PRD L-2, L-3). The licensee name is the useful part, so it
    // leads; the days left follow because that is the number a user checks, and
    // the bot cap after that.
    if (licenseService_ != nullptr) {
        const net::LicenseState active = licenseService_->describeActive();
        if (active.active) {
            std::string line = active.licensee.empty() ? active.edition : active.licensee;
            if (line.empty()) {
                line = "licensed";
            }
            if (active.expiresAt > 0) {
                if (active.daysRemaining < 0) {
                    line += " · expired";
                    footer.licenseKind = StatusKind::Error;
                } else {
                    line += " · " + std::to_string(active.daysRemaining) +
                            (active.daysRemaining == 1 ? " day left" : " days left");
                    // A week or less is where a user needs to act, so the line
                    // turns amber before it turns red.
                    footer.licenseKind = active.daysRemaining <= 7 ? StatusKind::Warning
                                                                    : StatusKind::Success;
                }
            } else if (active.maxBots > 0) {
                line += " · " + std::to_string(active.maxBots) +
                        (active.maxBots == 1 ? " bot" : " bots");
            }
            // The offline case still wins the colour: a license that cannot be
            // confirmed is a different warning from one that is running out.
            if (active.offlineGrace) {
                footer.licenseKind = StatusKind::Warning;
            }
            footer.licenseText = line;
            footer.licenseClickable = true;
            footer.showSignOut = true;
        }
    }
    return footer;
}

void UIManager::openExternalUrl(const char* url) const {
    if (url == nullptr || *url == '\0') {
        return;
    }
    // The app runs elevated (PRD v0.2 ADM-1/ADM-2), and a plain ShellExecute
    // hands the URL to a browser that then inherits this process's elevated
    // token (UIPI): the browser runs as administrator for the whole session,
    // with the elevated user's profile and its own attack surface. ADM-7 asks
    // for `explorer.exe <url>` instead -- explorer is the shell broker, already
    // running unelevated, and it opens the link in a normal-privilege browser.
    // Explorer is the only launcher used here: it is at a fixed path under the
    // Windows directory, so no PATH lookup can redirect it, and it is already
    // running at medium integrity so the child is not elevated.
    char explorerPath[MAX_PATH] = {};
    const UINT len = GetWindowsDirectoryA(explorerPath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        notify("Could not open the browser.", StatusKind::Error);
        return;
    }
    std::string launcher(explorerPath);
    launcher.append("\\explorer.exe");
    const intptr_t result = reinterpret_cast<intptr_t>(
        ShellExecuteA(nullptr, "open", launcher.c_str(), url, nullptr, SW_SHOWNORMAL));
    if (result <= 32) {
        notify("Could not open the browser.", StatusKind::Error);
    }
}

void UIManager::requestUpdateCheck() {
    if (context_.app == nullptr) {
        return;
    }
    core::UpdateChecker& updates = context_.app->updates;
    if (updates.manifestUrl().empty()) {
        notify("Update checks are off: no manifest URL is configured.", StatusKind::Neutral);
        return;
    }
    // checkNow enforces the minimum interval itself, so a double click is not a
    // request storm. "Already running" and "disabled" are not failures and say
    // nothing; only a real failure is worth a toast.
    const Status checked = updates.checkNow();
    if (!checked && checked.error().code() == ErrorCode::UPDATE_CHECK_FAILED) {
        notify(checked.error().toString(), StatusKind::Error);
    }
}

bool UIManager::processInput() {
    if (window_ == nullptr) {
        return false;
    }
    // The frame throttle, and deliberately not a skipped frame: every frame still
    // draws, so no panel loses a poll or a piece of state -- the loop simply runs
    // slower when nobody is looking at it. D3D11 has no vsync to pace a VPS
    // (there is no display to sync to), so without this the loop would spin at
    // full speed on the same CPU that runs the bots. Waiting on events also means
    // the process sleeps instead of burning a core, and input still wakes it
    // immediately, so a click to focus the window costs nothing.
    if (glfwGetWindowAttrib(window_, GLFW_FOCUSED) == GLFW_TRUE) {
        if (GetSystemMetrics(SM_REMOTESESSION) != 0) {
            // On RDP, Present may not wait for a display refresh. Bound focused
            // rendering too; GLFW still processes clicks while waiting.
            double elapsed = std::chrono::duration<double>(
                std::chrono::steady_clock::now().time_since_epoch()).count() - lastFrameTime_;
            while (elapsed < kRemoteFrameSeconds && !glfwWindowShouldClose(window_)) {
                glfwWaitEventsTimeout(kRemoteFrameSeconds - elapsed);
                elapsed = std::chrono::duration<double>(
                    std::chrono::steady_clock::now().time_since_epoch()).count() - lastFrameTime_;
            }
            glfwPollEvents();
        } else {
            glfwPollEvents();
        }
    } else {
        glfwWaitEventsTimeout(kIdleFrameSeconds);
    }
    if (glfwWindowShouldClose(window_)) {
        windowShouldClose_ = true;
        return false;
    }
    updateDpi();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        closeCommandPalette();
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Slash, false)) {
        if (showCommandPalette_) {
            closeCommandPalette();
        } else {
            showCommandPalette_ = true;
            commandPaletteQuery_.clear();
        }
    }
    if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_B, false)) {
        // An explicit choice stops being recomputed from the width, which is
        // the only way to get the wide rail back on a small window.
        navigationCompact_ = navigationIsCompact() ? 0 : 1;
    }
    return true;
}

bool UIManager::navigationIsCompact() const {
    // An explicit Ctrl+B wins, except that a window too narrow (or too short)
    // for the labels falls back to the icons regardless: the rail is chrome, and
    // chrome should be the thing that gives way.
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    const bool tooSmall =
        size.x < kCompactNavigationWidth || size.y < kCompactNavigationHeight;
    if (navigationCompact_ >= 0) {
        return navigationCompact_ == 1 || tooSmall;
    }
    return tooSmall;
}

bool UIManager::renderFrame() {
    if (window_ == nullptr || imguiContext_ == nullptr) {
        return false;
    }
    if (!processInput()) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    const double nowSeconds = std::chrono::duration<double>(now.time_since_epoch()).count();
    deltaSeconds_ = nowSeconds - lastFrameTime_;
    lastFrameTime_ = nowSeconds;

    // One clock for every tween in the interface, advanced before anything
    // draws so a widget cannot see a different delta from its neighbour.
    anim::beginFrame(static_cast<float>(deltaSeconds_));
    anim::setEnabled(animationEnabled());

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // An undecorated window has no OS grips, so the edges are tested against the
    // raw pointer here, before anything draws and can claim the click.
    handleWindowResize();

    // A finished sign in has to be taken before anything draws, so the gate and
    // the host agree on which one is showing for this frame.
    loginController_.poll();
    // The license manager is the source of truth, not the gate's own flag. A
    // redeem or a sign out done from the footer popup never goes through the
    // login controller, so reading only loginState_.signedIn would leave the
    // gate on screen after a successful redeem, or let a signed out app keep
    // running. The refusal clamp below still runs after this, which is what
    // makes a revoked license win over both.
    signedIn_ = loginState_.signedIn ||
                (context_.app != nullptr && context_.app->license.isActive());
    if (loginController_.takeJustSignedIn()) {
        const int bots = loginState_.maxBots;
        notify(bots > 0 ? "License accepted: " + std::to_string(bots) +
                              (bots == 1 ? " bot." : " bots.")
                        : "License accepted.",
               StatusKind::Success);
        if (loginState_.firstActivation) {
            notify("This license is now bound to this PC.", StatusKind::Neutral);
        }
    }
    // A license the server refused takes the gate back, and the gate shows the
    // server's own reason. Without this the app would keep running bots on a
    // license that was revoked ten seconds ago, which is the one thing the
    // heartbeat exists to prevent.
    if (licenseRefusedByServer()) {
        signedIn_ = false;
        const std::string refusal = licenseRefusalText();
        const size_t colon = refusal.find(core::AppContext::kRefusalSeparator);
        const std::string reason =
            colon == std::string::npos ? "revoked" : refusal.substr(0, colon);
        const std::string message =
            colon == std::string::npos
                ? refusal
                : refusal.substr(colon + core::AppContext::kRefusalSeparator.size());
        loginController_.applyRefusal(reason, message);
    }
    // Grows the window out of the gate once, on the frame the state flips. The
    // gate is a small dialog and the working layout is not, so this is where the
    // app stops looking like a login box.
    // DEV: a Debug build can skip the license gate with ZEPHYR_DEV_BYPASS_GATE
    // so the working layout can be inspected without a live license. Release is
    // unaffected -- the flag is compiled out and the gate always runs there.
#ifndef NDEBUG
    static const bool kDevBypassGate = std::getenv("ZEPHYR_DEV_BYPASS_GATE") != nullptr;
#else
    static const bool kDevBypassGate = false;
#endif
    // A tampered process is unlicensed by policy, the same as a missing license:
    // a run that failed the integrity check is gated even if the license cache
    // is intact. This is the second place the same fact is enforced, so a patch
    // that only flips the UI's signedIn_ does not open the app.
    const bool gated = (core::SecurityIntegrity::tampered() || !signedIn_) && !kDevBypassGate;

    setGatedLayout(gated);
    if (gated) {
        loginView_.setScale(dpiScale_);
        drawLicenseGate();
        ImGui::Render();
        const Palette gateColors = ::zephyr::ui::palette();
        presentFrame(gateColors.background[0], gateColors.background[1],
                     gateColors.background[2]);
        // After present, never inside the ImGui frame: a resize delivered
        // mid-frame would move io.DisplaySize under the layout that was just
        // built. The next frame starts at the new size.
        fitGateToCard();
        // A drop on the gate has no importer; do not keep it for a page that
        // happened to be open behind the gate.
        droppedFiles_.clear();
        return !windowShouldClose_;
    }

    beginHost();
    drawTitleBar();
    // Global navigation chooses the workspace; page-local tabs start directly
    // underneath it, without a second page-title strip.
    const NavFooter footer = buildNavFooter();
    const NavResult nav = drawTopNavigation(page_, footer, brandLogo_.texture(),
                                            brandLogo_.size());
    page_ = nav.page;
    // The status line ("zephyr | bots 0/1 | proxy stopped | ...") is deliberately
    // not shown. Repeating the product name, the bot count and the proxy state on
    // every page is noise: the count lives on the Bots page and the proxy state
    // on the Proxy page, where they can actually be acted on.
    if (nav.openCommunity) {
        openExternalUrl(core::discord::kInviteUrl);
    }
    if (nav.openHub) {
        openExternalUrl(core::kHubUrl);
    }
    if (nav.openUpdate) {
        requestUpdateCheck();
    }
    if (nav.openLicense && licenseDialog_ != nullptr) {
        licenseDialog_->open();
    }
    if (nav.signOut) {
        // Signing out is a gate action, not a page: the license is dropped and
        // the gate takes the viewport back on the next frame's early-out.
        // signedIn_ is not forced here on purpose — it is re-derived from the
        // license manager every frame, and this is what changed it.
        if (licenseService_ != nullptr) {
            licenseService_->signOut();
        }
        loginState_.signedIn = false;
        loginState_.phase = login::LoginPhase::Idle;
        loginState_.error.reset();
        page_ = Page::Bots;
    }
    setWorkspaceStatus(workspaceStatusFor(context_));
    // A .txt dropped on the window belongs to the page that knows how to read
    // it. Anywhere else it is a mistake worth naming rather than a file that
    // silently goes nowhere.
    if (!droppedFiles_.empty()) {
        if (page_ == Page::Proxy || page_ == Page::Switch) {
            context_.droppedFiles = std::move(droppedFiles_);
            droppedFiles_.clear();
        } else {
            notify("Drop .txt files on the Proxy or Switch page", StatusKind::Warning);
            droppedFiles_.clear();
        }
    }
    if (beginContentRegion(page_)) {
        drawPage(page_);
        context_.droppedFiles.clear();
        // A panel asked for the World page this frame; the switch happens after
        // it has drawn so the click that caused it is not swallowed.
        if (context_.requestWorldPage) {
            context_.requestWorldPage = false;
            page_ = Page::World;
        }
        // A panel asked for a different page this frame; like the World request
        // above, the switch happens after it has drawn so the click that caused
        // it is not swallowed by the page it was drawn on.
        if (context_.requestPage >= 0) {
            page_ = pageFromIndex(context_.requestPage);
            context_.requestPage = -1;
        }
        if (context_.openConsoleForBot != 0) {
            // PRD C-4. The filter is applied before the page switch so the
            // Console's first drawn frame is already the right one — switching
            // first would show every bot's lines for a frame.
            const uint32_t botId = context_.openConsoleForBot;
            const std::string botName = context_.consoleBotName;
            context_.openConsoleForBot = 0;
            context_.consoleBotName.clear();
            if (console_ != nullptr) {
                console_->focusBot(botId, botName);
            }
            page_ = Page::Console;
        }
        if (context_.openBotLogsFor != 0) {
            // The Bots table's Log action: the bot's own Logs tab, not the
            // fleet-wide Console. Selection and section are set here because a
            // panel may not move the page it does not own; the sub-tab is handed
            // to the detail panel so its next frame opens where the row said.
            const uint32_t botId = context_.openBotLogsFor;
            const int logTab = context_.openBotLogsTab;
            context_.openBotLogsFor = 0;
            context_.openBotLogsTab = 1;
            context_.selectedBotId = botId;
            context_.botsSection = 0;
            page_ = Page::Bots;
            if (botDetail_ != nullptr) {
                botDetail_->focusLogs(logTab);
            }
        }
        if (context_.requestAssetReload) {
            // The panel only edits the setting. Re-probing the install and
            // repointing the GL cache both belong here, because the cache is
            // owned by this class and has to be emptied while the context is
            // still current.
            context_.requestAssetReload = false;
            context_.app->refreshGameAssets();
            atlas_.clear();
            syncAssetRoot();
        }
    }
    endContentRegion();
    endHost();

    drawCommandPalette();
    drawNotifications();
    // The license popup is drawn last so it sits above the palette and the
    // toasts; it is a dialog, and a dialog should never be behind one.
    if (licenseDialog_ != nullptr && licenseService_ != nullptr) {
        licenseDialog_->draw(licenseService_, context_.app->tasks);
    }

    ImGui::Render();
    const Palette colors = ::zephyr::ui::palette();
    presentFrame(colors.background[0], colors.background[1], colors.background[2]);
    return !windowShouldClose_;
}

bool UIManager::licenseRefusedByServer() const {
    if (context_.app == nullptr) {
        return false;
    }
    return context_.app->licenseRefused();
}

std::string UIManager::licenseRefusalText() const {
    if (context_.app == nullptr) {
        return {};
    }
    return context_.app->licenseRefusalReason();
}

void UIManager::drawLicenseGate() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const Palette colors = palette();

    // The gate owns the whole viewport: there is nothing to dock it into, and
    // the app behind it does not exist yet.
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(colors.background[0], colors.background[1],
                                                    colors.background[2], colors.background[3]));
    // Zero window padding so the title bar reaches the top-right corner and the
    // card centres against the full window width, not an inset region.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::Begin("##license_gate", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                     ImGuiWindowFlags_NoSavedSettings);

    // The gate carries the same custom title bar as the working layout, so the
    // window can still be moved and minimised while no license is in place. The
    // maximise button is absent: the dialog is fixed.
    drawTitleBar();

    // The window and its chrome stay here; the card is entirely the view's
    // business. Geometry, content, the error banner and the footer all come from
    // the design tokens over the LoginState.
    loginView_.render(loginState_, loginController_);

    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void UIManager::drawPage(Page page) {
    switch (page) {
    case Page::Bots: {
        const char* sections[] = {"Bots", "Players"};
        const int pressed = sectionTabs("bots_sections", context_.botsSection, sections, 2);
        if (pressed >= 0) {
            context_.botsSection = pressed;
        }
        if (context_.botsSection == 0) {
            if (bots_ != nullptr) {
                bots_->draw(context_, botDetail_.get());
            }
        } else if (players_ != nullptr) {
            // Players moved here when List became the fleet table: this is the
            // page a user opens when they care about who is in a world, and it
            // keeps them one click from the bot that is in it.
            players_->draw(context_);
        }
        break;
    }
    case Page::List: {
        // The List page is the fleet table. Players used to live here; they now
        // sit on a sub-tab of the Bots page, because that is the page a user
        // opens when they care about who is in a world.
        if (fleet_ != nullptr) {
            fleet_->draw(context_);
        }
        break;
    }
    case Page::World:
        if (world_ != nullptr) {
            world_->draw(context_);
        }
        break;
    case Page::Executor:
        // Scripts only. Console used to share this page as a second tab, which
        // gave the log half the width and hid it behind a switch; it is a page of
        // its own now (PRD v0.1 §5).
        if (scripts_ != nullptr) {
            scripts_->draw(context_);
        }
        break;
    case Page::Console:
        if (console_ != nullptr) {
            console_->draw(context_);
        }
        break;
    case Page::Proxy:
        if (proxy_ != nullptr) {
            proxy_->draw(context_);
        }
        break;
    case Page::Switch:
        if (switcher_ != nullptr) {
            switcher_->draw(context_);
        }
        break;
    case Page::Database:
        if (items_ != nullptr) {
            items_->draw(context_);
        }
        break;
    case Page::GrowScan:
        if (growscan_ != nullptr) {
            growscan_->draw(context_);
        }
        break;
    case Page::Count:
        break;
    }
}

void UIManager::closeCommandPalette() {
    // Not hidden outright: the flag drops and the open amount eases back down,
    // so the palette leaves the same way it arrived.
    showCommandPalette_ = false;
}

void UIManager::drawCommandPalette() {
    if (imguiContext_ == nullptr) {
        return;
    }
    // The palette is the only overlay in the application, so it is also the only
    // place worth spending motion on: it slides down a few pixels and fades in,
    // and the reverse on the way out. It keeps drawing for the length of the
    // fade, which is why the closing check is on the eased value and not on the
    // flag.
    const float target = showCommandPalette_ ? 1.0f : 0.0f;
    paletteOpen_ = anim::approach(paletteOpen_, target, 16.0f);
    if (paletteOpen_ < 0.01f && !showCommandPalette_) {
        return;
    }
    const float eased = anim::ease(paletteOpen_);
    const bool opening = showCommandPalette_;

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float width = std::clamp(viewport->Size.x * 0.42f, 280.0f, 520.0f);
    const ImVec2 pos(viewport->Pos.x + (viewport->Size.x - width) * 0.5f,
                     viewport->Pos.y + viewport->Size.y * 0.16f - 6.0f * (1.0f - eased));
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
    if (opening) {
        ImGui::SetNextWindowFocus();
    }
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, eased);
    // NoInputs while leaving, so a palette on its way out cannot swallow a
    // click meant for the page underneath.
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoScrollWithMouse;
    if (!opening) {
        flags |= ImGuiWindowFlags_NoInputs;
    }
    const bool visible = ImGui::Begin("##command_palette", nullptr, flags);
    if (visible) {
        const Palette p = palette();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(p.textDim[0], p.textDim[1], p.textDim[2], 1.0f));
        ImGui::TextUnformatted(icon::label(icon::Console, "Command"));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        mutedText("Type to filter, Enter to run, Esc to close");

        char buffer[256] = "";
        std::strncpy(buffer, commandPaletteQuery_.c_str(), sizeof(buffer) - 1);
        ImGui::SetNextItemWidth(-1.0f);
        const bool submitted = ImGui::InputText("##command", buffer, sizeof(buffer),
                                                ImGuiInputTextFlags_EnterReturnsTrue);
        // Assigned every frame, not only on Enter: the match loop below reads
        // this, so assigning it on submit alone meant typing narrowed nothing
        // and the hint ("type to filter") was false. Same pattern as searchInput.
        commandPaletteQuery_ = buffer;
        if (submitted) {
            if (context_.commands != nullptr) {
                context_.runCommand(commandPaletteQuery_);
            }
            closeCommandPalette();
        }
        if (opening) {
            ImGui::SetKeyboardFocusHere(-1);
        }

        ImGui::Separator();
        if (context_.commands != nullptr) {
            const std::vector<std::string> matches = context_.commands->search(commandPaletteQuery_);
            for (const std::string& name : matches) {
                if (ImGui::Selectable(name.c_str(), false)) {
                    commandPaletteQuery_ = name;
                    context_.runCommand(name);
                    closeCommandPalette();
                }
            }
            if (matches.empty()) {
                mutedText(commandPaletteQuery_.empty() ? "type a command"
                                                       : "no command matches that");
            }
        } else {
            mutedText("The command registry is not running");
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

} // namespace zephyr::ui
