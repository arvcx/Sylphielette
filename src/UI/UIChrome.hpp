#pragma once

// Application chrome: the single fixed window, the navigation rail, the page
// title row, the per-page sub-toolbar and the bottom action bar.
//
// Panels never open a window of their own any more. They call beginPanelPage()
// once and fill the space the page hands them, which is what keeps the layout
// looking like one tool instead of a stack of floating panels.

#include <cstddef>
#include <cstdint>
#include <string>

#include <imgui.h>

#include "UI/UIWidgets.hpp"

namespace zephyr::ui {

/// The nine top level pages, in navigation order. The value is the index into
/// kPages in UIChrome.cpp, so the two have to stay in the same order.
///
/// There is deliberately no Settings page (PRD v0.1 §5 and §12): every setting
/// lives where it is used, or in config.json. Console is its own page, split out
/// of Executor, so the script editor keeps the whole width.
enum class Page : uint8_t {
    Bots = 0,
    List,
    Executor,
    Console,
    World,
    Proxy,
    Switch,
    Database,
    GrowScan,
    Count,
};

struct PageDescriptor {
    Page page;
    const char* label;
    const char* glyph;
    const char* shortcut;
    /// One-line page purpose, drawn beside the shortcut on a wide window.
    const char* subtitle = "";
};

/// Everything the navigation rail's footer draws. Assembled from real state by
/// the UI manager; the rail only lays it out and reports clicks back.
struct NavFooter {
    /// "v0.1.0 · dev", the version row.
    std::string version;
    StatusKind channelKind = StatusKind::Neutral;
    /// Update indicator. An empty string hides the row entirely.
    std::string updateText;
    StatusKind updateKind = StatusKind::Neutral;
    /// True when clicking the update row should start a check (PRD V-2).
    bool updateClickable = false;
    /// License summary: a licensee/edition line, or the offline grace countdown.
    std::string licenseText;
    StatusKind licenseKind = StatusKind::Neutral;
    /// True when clicking the license line should open the license popup.
    bool licenseClickable = false;
    bool showSignOut = false;
};

/// What the rail reports back: the page the pointer chose, plus any footer
/// action the user took this frame.
struct NavResult {
    Page page = Page::Bots;
    bool signOut = false;
    bool openUpdate = false;
    bool openCommunity = false;
    bool openHub = false;
    bool openLicense = false;
};

/// The ping the game itself reported, and where it came from.
///
/// The header tweens the number towards `milliseconds` rather than printing it
/// cold, because a latency that changes by a millisecond every frame is
/// unreadable when it is re-laid out every frame. The value it settles on is
/// the measured one; the motion only covers the change.
///
/// A bot that has not exchanged a ping yet reports zero, which is
/// indistinguishable from a real zero, so an unmeasured bot is `valid() == false`
/// and nothing is shown at all.
struct PingReadout {
    uint32_t milliseconds = 0;
    /// The selected bot's name, or a description of the average's source.
    std::string label;
    bool valid() const { return milliseconds > 0; }
};

/// What the header's right-hand bot pill shows. Built by the UI manager from
/// the selected bot's snapshot; `valid` is false when nothing is selected.
struct HeaderBot {
    bool valid = false;
    std::string name;
    std::string state;
    std::string world;
    bool online = false;
    uint32_t pingMs = 0;
};

/// One-line bottom status for the workspace: the selected bot, the fleet and
/// the license. Assembled by the UI manager; empty fields are simply not drawn.
struct WorkspaceStatus {
    StatusKind botKind = StatusKind::Neutral;
    std::string botName;
    std::string botState;
    std::string world;
    std::string fleet;
    std::string proxy;
    std::string license;
    std::string version;
};

/// Sets the status bar the content region will draw at its foot. Call before
/// beginContentRegion().
void setWorkspaceStatus(const WorkspaceStatus& status);

const PageDescriptor& pageDescriptor(Page page);
Page pageFromIndex(int index);

/// How many pages there are. Derived from the enum so adding one cannot leave a
/// hard coded count behind in a log line.
constexpr int pageCount() {
    return static_cast<int>(Page::Count);
}

/// Opens the full-viewport host window. Always pair with endHost().
bool beginHost();
void endHost();

/// Slim page title row: the current page's name, the live status line and the
/// measured ping. The window title is the OS title bar, so the product name and
/// version are not repeated here.
void drawHeader(Page page, const std::string& status, const PingReadout& ping,
                const HeaderBot& bot = {}, bool* botClicked = nullptr);

/// Width of the navigation rail. `compact` is the icons-only form, which the
/// window falls back to when there is not enough width for the labels.
float navigationWidth(bool compact);

/// The rail. One row per page, with the selection sliding between rows rather
/// than jumping. Draws the footer from `footer` and reports the page the pointer
/// chose (defaulting to `current`) plus any footer action.
NavResult drawNavigation(Page current, bool compact, const NavFooter& footer);

/// The primary navigation for the wide workspace. Unlike the legacy rail this
/// keeps the page content full-width and makes the app read like one coherent
/// control surface. The account menu preserves the footer actions.
/// `logoTexture` is the product mark (invalid when it could not be loaded, in
/// which case the brand falls back to the glyph).
NavResult drawTopNavigation(Page current, const NavFooter& footer,
                            ImTextureID logoTexture = ImTextureID_Invalid,
                            ImVec2 logoSize = ImVec2(0.0f, 0.0f));

/// The page area to the right of the rail. Runs the page change transition: a
/// short fade and lift, so switching pages reads as movement rather than a
/// cut. Pair with endContentRegion().
bool beginContentRegion(Page page);
void endContentRegion();

/// A page-level toolbar row pinned under the page title. Pair with
/// endToolbarRow.
bool beginToolbarRow(const char* id);
void endToolbarRow();

/// A page-level action bar pinned to the bottom. Pair with endActionBarRow.
bool beginActionBar(const char* id);
void endActionBarRow();

/// The visual weight of an action. One Primary per view: the action the page
/// exists for. Destructive always goes through confirmAction() as well.
enum class ButtonVariant : uint8_t { Primary, Secondary, Destructive, Quiet };

/// Action button with an icon and a label. Returns true on click.
///
/// The width defaults to fitting the content, which is what a toolbar of a
/// different button count needs. Pass `buttonCount` to get equal columns
/// instead; the row is split into that many parts, so a caller that wants the
/// old fixed grid just passes the number of buttons it has.
///
/// `width` wins over both when a caller lays out its own row: `buttonCount`
/// divides the width that is *left* at each call, which shrinks after every
/// SameLine(), so a row that needs every button the same size computes it once
/// and passes it here.
bool actionButton(const char* glyph, const char* label, bool enabled = true,
                  const char* tooltip = nullptr, int buttonCount = 0, float width = 0.0f,
                  ButtonVariant variant = ButtonVariant::Secondary);

/// Opens the content region of the current page. Pair with endPanelPage().
///
/// The flags form exists for the few pages that lay their whole content out to
/// fit (the Bots tab): a scrolling page child of height 0 grows to its content
/// and pushes a scrollbar onto the tab, so such a page opens a fixed-size,
/// non-scrolling child instead and lets only its table scroll.
bool beginPanelPage(const char* id);
bool beginPanelPage(const char* id, const ImVec2& size);
bool beginPanelPage(const char* id, const ImVec2& size, ImGuiWindowFlags flags);
void endPanelPage();

/// Height of the bottom action bar, so a page can reserve the space.
float actionBarHeight();

/// Segmented selector for pages that host more than one existing panel. The
/// underline slides between the labels. Returns the index of the button
/// pressed this frame, or -1.
int sectionTabs(const char* id, int current, const char* const labels[], int count);

// ---------------------------------------------------------------------------
// Settings form helpers
//
// A two column layout: a fixed label column on the left, the widget filling the
// rest. Every one of these draws exactly one row, so a settings page is a flat
// list of calls with no manual SameLine bookkeeping.
// ---------------------------------------------------------------------------

/// Fraction of the row width taken by the label column.
constexpr float kLabelColumnFraction = 0.37f;

bool formCheckbox(const char* label, bool* value, const char* hint = nullptr);
bool formInputText(const char* label, char* buffer, size_t capacity,
                   const char* hint = nullptr);
bool formInputInt(const char* label, int* value, int step = 1, const char* hint = nullptr);
bool formSliderFloat(const char* label, float* value, float min, float max,
                     const char* format = "%.2f", const char* hint = nullptr);
bool formCombo(const char* label, int* current, const char* const items[], int count,
               const char* hint = nullptr);

/// Section title with a rule underneath; separates groups in a settings page.
void formSection(const char* title);
/// Read-only value row, tinted by status.
void formValue(const char* label, const std::string& value,
               StatusKind kind = StatusKind::Neutral);

} // namespace zephyr::ui
