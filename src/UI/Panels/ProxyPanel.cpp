#include "UI/Panels/ProxyPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "Bot/BotManager.hpp"
#include "Bot/GrowtopiaAuthenticator.hpp"
#include "Bot/ProxyGeo.hpp"
#include "Bot/ProxyPool.hpp"
#include "Core/Application.hpp"
#include "Core/Logger.hpp"
#include "Network/EnetSocket.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UINotify.hpp"

namespace zephyr::ui {

using zephyr::bot::ProxyEntry;
using zephyr::bot::ProxyMode;

namespace {

constexpr const char* kSubsystem = "ui.proxy";

std::string countryName(const std::string& code) {
    if (code.size() != 2) return code;
    std::wstring location = L"en-" + std::wstring(code.begin(), code.end());
    wchar_t wideName[128] = {};
    if (GetLocaleInfoEx(location.c_str(), LOCALE_SENGLISHCOUNTRYNAME, wideName, 128) <= 0) {
        return code;
    }
    char utf8Name[384] = {};
    if (WideCharToMultiByte(CP_UTF8, 0, wideName, -1, utf8Name, 384, nullptr, nullptr) <= 0) {
        return code;
    }
    return utf8Name;
}

/// A row's identity, and it has to include the user.
///
/// A pool routinely holds several accounts on one host and port -- that is what
/// a rotating proxy looks like -- so `host:port` collided for every entry from
/// the same provider. Every row's buttons then shared one ImGui ID, which makes
/// the second row's buttons unhoverable and prints "2 visible items with
/// conflicting ID!" over the page, and the row's probe state was read from
/// whichever entry wrote the cache first.
std::string keyOf(const ProxyEntry& entry) {
    return entry.host + ":" + std::to_string(entry.port) + ":" + entry.user;
}

/// A human "last check" value. Never a raw epoch: nobody reads 1.7e9.
std::string lastCheckText(const ProxyEntry& entry, int64_t nowUnix) {
    if (entry.lastCheckUnix == 0) {
        return "never";
    }
    const int64_t delta = nowUnix - entry.lastCheckUnix;
    if (delta < 0) {
        return "just now";
    }
    if (delta < 60) {
        return std::to_string(delta) + "s ago";
    }
    if (delta < 3600) {
        return std::to_string(delta / 60) + "m ago";
    }
    return std::to_string(delta / 3600) + "h ago";
}

/// A filled yellow circle in the warning colour: the GT column's "not
/// confirmed" mark. The red X (StatusKind::Error) read as a hard failure for
/// what is often just "not asked yet / did not answer this time", so the
/// column only ever uses green, yellow-circle and grey from here.
void warningCircle(const std::string& tooltip) {
    const Palette p = palette();
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float centreY = pos.y + ImGui::GetTextLineHeight() * 0.5f;
    constexpr float kRadius = 4.0f;
    ImGui::GetWindowDrawList()->AddCircleFilled(
        ImVec2(pos.x + kRadius + 1.0f, centreY), kRadius,
        ImGui::ColorConvertFloat4ToU32(ImVec4(p.warning[0], p.warning[1], p.warning[2], 1.0f)), 16);
    ImGui::Dummy(ImVec2(kRadius * 2.0f + 3.0f, ImGui::GetTextLineHeight()));
    if (!tooltip.empty()) {
        setTooltip(tooltip);
    }
}

int64_t unixSecondsNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

ProxyPanel::RowProbe* ProxyPanel::probeFor(const std::string& key) {
    const std::lock_guard lock(probeMutex_);
    for (RowProbe& row : probes_) {
        if (row.key == key) {
            return &row;
        }
    }
    probes_.push_back(RowProbe{key, false, false, false, {}});
    return &probes_.back();
}

void ProxyPanel::setProbe(const std::string& key, bool pending, bool done, bool reachable,
                          const std::string& detail) {
    const std::lock_guard lock(probeMutex_);
    for (RowProbe& row : probes_) {
        if (row.key == key) {
            row.pending = pending;
            row.done = done;
            row.reachable = reachable;
            row.detail = detail;
            return;
        }
    }
    probes_.push_back(RowProbe{key, pending, done, reachable, detail});
}

bool ProxyPanel::isTesting(const std::string& key) const {
    const std::lock_guard lock(probeMutex_);
    for (const RowProbe& row : probes_) {
        if (row.key == key) {
            return row.pending;
        }
    }
    return false;
}

size_t ProxyPanel::testingCount() const {
    const std::lock_guard lock(probeMutex_);
    size_t count = 0;
    for (const RowProbe& row : probes_) {
        if (row.pending) {
            ++count;
        }
    }
    return count;
}

void ProxyPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("proxy");

    if (app.bots == nullptr) {
        emptyState("proxy pool unavailable", "the bot manager did not start");
        endPanelPage();
        return;
    }

    importDroppedFiles(context);

    drawMode(app);
    ImGui::Separator();
    // Adding a proxy is the page's primary action and lives in a modal: inline,
    // the host/port/user/password row alone overflowed a 720px page and pushed
    // the pool table down. Import is the same form with its text area open.
    // One toolbar row: adding/importing/testing are the primary actions;
    // cleanup and geo lookup sit behind one labelled Maintenance menu so the
    // table keeps its height at the 1100x700 target.
    bool openAddPopup = false;
    if (beginToolbarRow("proxy_actions")) {
        if (actionButton(icon::Proxy, "Add proxy", true,
                         "Add one proxy by hand", 0, 0.0f, ButtonVariant::Primary)) {
            showImport_ = false;
            openAddPopup = true;
        }
        ImGui::SameLine();
        if (actionButton(icon::New, "Import list", true,
                         "Paste a host:port list", 0, 0.0f)) {
            showImport_ = true;
            openAddPopup = true;
        }
        ImGui::SameLine();
        if (actionButton(icon::New, "Import .txt", true,
                         "Import host:port lines from a .txt. A file dropped on "
                         "this page is imported the same way.",
                         0, 0.0f)) {
            importFileDialog(app);
        }
        ImGui::SameLine();
        const size_t testing = testingCount();
        if (actionButton(icon::Refresh, "Test all", testing == 0 && !app.bots->proxyPool().empty(),
                         "Run the game through every proxy in the pool (server_data, "
                         "UDP association, ServerHello). One press, the same check "
                         "as Test in every row.",
                         0, 0.0f)) {
            testAll(app);
        }
        if (testing > 0) {
            setTooltip("Testing " + countLabel(static_cast<uint64_t>(testing), "proxy") +
                       " — the Test buttons stay disabled until each one finishes.");
        }
        ImGui::SameLine();
        if (actionButton(icon::Wrench, "Maintenance", true,
                         "Pool cleanup and country lookup: remove dead or "
                         "shadowbanned proxies, or look up countries.",
                         0, 0.0f, ButtonVariant::Quiet)) {
            ImGui::OpenPopup("##proxy_maintenance");
        }
        setTooltip("Remove dead or shadowbanned proxies, or look up countries.");
        // BeginPopup must share the toolbar child's ID stack with OpenPopup.
        if (ImGui::BeginPopup("##proxy_maintenance")) {
            if (ImGui::MenuItem("Remove dead")) {
                removeMatching(app, false);
                ImGui::CloseCurrentPopup();
            }
            setTooltip("Remove checked proxies that are down (failed checks or a "
                       "failed SOCKS5 handshake). Unprobed entries are kept.");
            if (ImGui::MenuItem("Remove shadowbanned")) {
                removeMatching(app, true);
                ImGui::CloseCurrentPopup();
            }
            setTooltip("Remove checked proxies that carry HTTP but whose exit IP "
                       "Growtopia does not answer (GT unreachable). Unprobed "
                       "entries are kept.");
            ImGui::Separator();
            if (ImGui::MenuItem("Look up countries")) {
                lookupMissingCountries(app);
                ImGui::CloseCurrentPopup();
            }
            setTooltip("Ask api.country.is where each proxy's address is, once per "
                       "entry, and cache the answer. Entries that already have a "
                       "country are left alone.");
            ImGui::EndPopup();
        }
    }
    endToolbarRow();
    // OpenPopup and BeginPopupModal must share the same window ID stack.
    if (openAddPopup) ImGui::OpenPopup("Add proxy##proxy_add_modal");
    ImGui::SetNextWindowSizeConstraints(ImVec2(420.0f, 0.0f),
                                        ImVec2(640.0f, ImGui::GetIO().DisplaySize.y * 0.9f));
    if (ImGui::BeginPopupModal("Add proxy##proxy_add_modal", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        const float formHeight = std::min(showImport_ ? 340.0f : 250.0f,
                                          ImGui::GetIO().DisplaySize.y * 0.55f);
        if (ImGui::BeginChild("##proxy_add_form", ImVec2(0.0f, formHeight))) {
            drawAdd(app);
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (ImGui::Button("Close", ImVec2(-1.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    drawTable(app);
    ImGui::Separator();
    drawHealthSettings(app);

    endPanelPage();
}

void ProxyPanel::drawMode(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();

    sectionHeader("Proxy mode", "· How bots reach the network");
    ProxyMode mode = pool.routing();

    // One row at the 1100x700 target: the three modes inline with Save
    // right-aligned. The mode labels explain themselves, so the only
    // explanation kept is the actionable warning (Single with an empty pool).
    int selected = static_cast<int>(mode);
    const float choiceGap = space(4);
    if (ImGui::RadioButton("None (direct)", &selected, static_cast<int>(ProxyMode::None))) {
        pool.setRouting(ProxyMode::None);
    }
    ImGui::SameLine(0.0f, choiceGap);
    if (ImGui::RadioButton("Single", &selected, static_cast<int>(ProxyMode::Single))) {
        pool.setRouting(ProxyMode::Single);
    }
    ImGui::SameLine(0.0f, choiceGap);
    if (ImGui::RadioButton("One per bot", &selected, static_cast<int>(ProxyMode::PerBot))) {
        pool.setRouting(ProxyMode::PerBot);
    }
    setTooltip("None: every bot connects directly. Single: all bots share the "
               "first pool entry. One per bot: each bot draws its own entry.");
    const float saveWidth = 88.0f;
    const float rightEdge = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - saveWidth;
    if (rightEdge > ImGui::GetCursorPosX()) {
        ImGui::SetCursorPosX(rightEdge);
    }
    if (actionButton(icon::Save, "Save", true,
                     "Write the proxy mode and the pool to disk", 0, saveWidth)) {
        static_cast<void>(app.bots->saveProxyPool());
        static_cast<void>(app.saveAll());
        notify("Proxy settings saved");
    }
    if (pool.routing() == ProxyMode::Single && pool.empty()) {
        coloredText("No proxy is set, so bots cannot start. Add one below.",
                    StatusKind::Warning, true);
    }
}

void ProxyPanel::drawTable(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();
    const std::vector<ProxyEntry> entries = pool.entries();
    const std::vector<bot::BotSnapshot> bots = app.bots->snapshots();
    const int64_t nowUnix = unixSecondsNow();

    sectionHeader("Proxy pool",
                  "· " + std::to_string(entries.size()) + " entr" +
                      (entries.size() == 1 ? "y" : "ies"));

    if (!entries.empty()) {
        searchInput("proxy_filter", poolFilter_, "Filter host, user or country");
        ImGui::SameLine();
        static_cast<void>(toggleSwitch("proxy_show_passwords", "Show passwords", showPasswords_,
                                       toggleSwitchWidth("Show passwords")));
        setTooltip("Reveals the stored password column. Off by default: a screenshot should not "
                   "carry a credential.");
    }

    if (entries.empty()) {
        emptyState("no proxies configured",
                   "Add one below, drop a .txt list here, or switch the mode to None",
                   icon::Wrench);
        return;
    }

    // Country lookup: on demand, never on a timer. It is the only column whose
    // value comes from a third party, so the user starts it (maintenance row
    // above) and the answer is cached in the pool file -- one request per
    // entry, not one per interval.
    // Saved once, on the frame that notices the lookup finished, rather than from
    // the worker that produced it: the pool file is written by the frame thread.
    if (geoDirty_.exchange(false)) {
        static_cast<void>(app.bots->saveProxyPool());
        static_cast<void>(app.saveAll());
    }
    const int failed = geoFailed_.exchange(0);
    if (failed > 0) {
        geoMessage_ = countLabel(static_cast<uint64_t>(failed), "lookup") +
                      " got no answer; those cells stay empty rather than guessed.";
    }
    if (!geoMessage_.empty()) {
        mutedText(geoMessage_);
    }

    // The column set adapts to the width. The dots, the address and the country
    // are what the page is for; the credentials and the timings are dropped
    // first, because DataTable forbids horizontal scrolling on purpose (G-4: a
    // table wider than its page is a layout bug).
    //
    // The decision is a **fit check, not a magic threshold**. Two thresholds
    // (620/820) used to stand here and they were wrong at every width in
    // between: at 150% DPI the fixed columns plus a usable host column exceeded
    // the region, so the actions column was pushed past the table's right edge
    // -- where ImGui does not hover-test anything -- and both buttons in it were
    // dead while still being drawn. The indices come back from the same list that
    // builds the header, so a dropped column cannot shift a cell onto its
    // neighbour.
    const float available = ImGui::GetContentRegionAvail().x;
    const ImGuiStyle& style = ImGui::GetStyle();
    // Measured from the labels, not guessed: a column narrower than its own
    // buttons clips `Remove` behind the table's edge for the same reason.
    const float actionsWidth = ImGui::CalcTextSize("Test").x + ImGui::CalcTextSize("Remove").x +
                               4.0f * style.FramePadding.x + 2.0f * style.ItemSpacing.x + 6.0f;
    // Widths are sized to the labels, not padded out: at the 1100x700 target
    // the old widths pushed the credentials past the fit check, so the
    // username column vanished exactly where a user needs it. The status
    // columns only hold a dot plus a short header, so they are the first
    // place to reclaim space. Timings still give way first, credentials
    // second, and the host keeps its minimum either way.
    // Space reclaimed from the dot/count/country columns (dot plus a short
    // header only) goes to Port and Username, the two values a user reads and
    // that ellipsised at the 1100x700 target.
    constexpr float kPortWidth = 52.0f;
    constexpr float kCountryWidth = 60.0f;
    constexpr float kCountWidth = 40.0f;
    constexpr float kDotWidth = 52.0f + 44.0f + 32.0f + 30.0f;
    constexpr float kCredentialWidth = 112.0f + 72.0f;
    constexpr float kTimingWidth = 78.0f + 96.0f;
    /// A host column narrower than this is ellipsis with nothing to read, so the
    /// optional columns give way before it does.
    constexpr float kMinHostWidth = 120.0f;
    /// ImGui's own cell padding per column. The fit check used to ignore it, so
    /// at 1120px the credentials and timings both "fit" and the stretch host
    /// column was left twenty pixels wide: every imported proxy rendered with no
    /// address at all. The overhead is what makes the check honest.
    constexpr float kColumnOverhead = 11.0f;

    const float coreWidth =
        kPortWidth + kCountryWidth + kCountWidth + kDotWidth + actionsWidth;
    const auto cost = [&](bool credentials, bool timings) {
        float width = coreWidth + kMinHostWidth;
        // host, port, country, count, the four status dots, actions.
        int columns = 9;
        if (credentials) {
            width += kCredentialWidth;
            columns += 2;
        }
        if (timings) {
            width += kTimingWidth;
            columns += 2;
        }
        return width + static_cast<float>(columns) * kColumnOverhead;
    };
    const bool showCredentials = cost(true, false) <= available;
    const bool showTimings = cost(showCredentials, true) <= available;

    std::vector<TableColumn> columns;
    auto addCol = [&columns](const char* label, float width, bool stretch, bool sortable,
                             bool rightAlign, bool hiddenLabel, const char* tip) {
        columns.push_back(TableColumn{label, width, stretch, sortable, rightAlign, hiddenLabel, tip});
        return static_cast<int>(columns.size()) - 1;
    };

    const int cHost = addCol("IP Address", 0.0f, true, true, false, false, "Proxy address");
    const int cPort = addCol("Port", kPortWidth, false, true, true, false, "Proxy port");
    const int cUser = showCredentials
                          ? addCol("Username", 112.0f, false, true, false, false, "User, if any")
                          : -1;
    const int cPassword =
        showCredentials
            ? addCol("Password", 72.0f, false, false, false, false,
                     "The stored password, from the Windows credential store. Never written to "
                     "the pool file")
            : -1;
    const int cCountry = addCol("Country", kCountryWidth, false, true, false, false,
                                "Where the proxy's address is, from an on-demand lookup");
    const int cCount = addCol("Count", kCountWidth, false, true, true, false, "Bots using this proxy");
    const int cSocks5 = addCol("SOCKS5", 52.0f, false, false, false, false,
                               "SOCKS5 reachability: cyan when the handshake and auth succeed");
    const int cHttp = addCol("HTTP", 44.0f, false, false, false, false,
                             "HTTP(S) through the proxy: cyan when an HTTPS request returned");
    const int cUdp = addCol("UDP", 32.0f, false, false, false, false,
                            "UDP ASSOCIATE: cyan when the proxy can carry the game's UDP. "
                            "Without it the proxy cannot run a bot at all");
    const int cGt = addCol("GT", 30.0f, false, false, false, false,
                           "Growtopia accepts this exit IP: cyan when the server answers it");
    const int cLatency = showTimings ? addCol("Latency", 78.0f, false, true, true, false,
                                              "Round trip of the last check")
                                     : -1;
    const int cLastCheck = showTimings
                               ? addCol("Last check", 96.0f, false, true, false, false,
                                        "When it was last checked")
                               : -1;
    const int cActions = addCol("##actions", actionsWidth, false, false, false, true, "");

    std::string tableId = "##proxypool";
    tableId += showCredentials ? "_credentials" : "_compact";
    tableId += showTimings ? "_timings" : "_no_timings";
    DataTable table(tableId.c_str(), std::move(columns),
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);

    // Sorted before begin(); the header click happened last frame.
    std::vector<ProxyEntry> rows = entries;
    if (!poolFilter_.empty()) {
        std::string needle = poolFilter_;
        std::transform(needle.begin(), needle.end(), needle.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto lower = [](std::string text) {
            std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) {
                return static_cast<char>(std::tolower(c));
            });
            return text;
        };
        std::erase_if(rows, [&](const ProxyEntry& entry) {
            return lower(entry.host).find(needle) == std::string::npos &&
                   lower(entry.user).find(needle) == std::string::npos &&
                   lower(entry.country).find(needle) == std::string::npos;
        });
    }
    if (table.sortedColumn() >= 0) {
        const int column = table.sortedColumn();
        const bool asc = table.ascending();
        auto countFor = [&](const ProxyEntry& e) {
            const std::string key = keyOf(e);
            return std::count_if(bots.begin(), bots.end(),
                                 [&](const bot::BotSnapshot& s) { return s.proxy == key; });
        };
        std::stable_sort(rows.begin(), rows.end(),
                         [&](const ProxyEntry& a, const ProxyEntry& b) {
                             if (column == cHost) return asc ? a.host < b.host : a.host > b.host;
                             if (column == cPort) return asc ? a.port < b.port : a.port > b.port;
                             if (column == cUser)
                                 return asc ? a.user < b.user : a.user > b.user;
                             if (column == cCountry)
                                 return asc ? a.country < b.country : a.country > b.country;
                             if (column == cCount) {
                                 const auto ca = countFor(a);
                                 const auto cb = countFor(b);
                                 return asc ? ca < cb : ca > cb;
                             }
                             if (column == cLatency)
                                 return asc ? a.latencyMs < b.latencyMs : a.latencyMs > b.latencyMs;
                             if (column == cLastCheck)
                                 return asc ? a.lastCheckUnix < b.lastCheckUnix
                                            : a.lastCheckUnix > b.lastCheckUnix;
                             return false;
                         });
    }

    // Explicit height so the table's own ScrollY engages: a (0,0) table with
    // ScrollY sizes to its full content, so rows past the window are clipped
    // with no scrollbar. Reserve space for the down-entry warnings drawn
    // after table.end() (capped, so a long down list cannot eat the table),
    // and floor the height at a header plus a few rows so it never inverts.
    const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
    const size_t downCount = static_cast<size_t>(std::count_if(
        rows.begin(), rows.end(), [](const ProxyEntry& e) { return e.isDown(); }));
    constexpr size_t kMaxReservedWarningLines = 3;
    const float reservedHeight =
        static_cast<float>(std::min(downCount, kMaxReservedWarningLines)) * lineHeight;
    const float tableHeight = std::max(
        lineHeight * 4.0f, ImGui::GetContentRegionAvail().y - reservedHeight);

    if (table.begin(ImVec2(0.0f, tableHeight))) {
        for (const ProxyEntry& entry : rows) {
            if (!table.nextRow()) {
                continue;
            }
            const std::string key = keyOf(entry);

            table.textCell(cHost, entry.host);
            if (!showCredentials) {
                // The credentials columns are not on screen at this width, so the
                // row still says whose proxy it is on hover. The host itself is
                // in the text so a truncated address does not lose its full
                // value behind the user note.
                setTooltip(entry.host + (entry.user.empty() ? std::string("\nno authentication")
                                                            : "\nuser " + entry.user));
            }
            table.numberCell(cPort, std::to_string(entry.port));
            if (cUser >= 0) {
                if (entry.user.empty()) {
                    table.emptyCell(cUser, "none");
                } else {
                    table.textCell(cUser, entry.user);
                }
            }

            // Password: from SecureStorage, cached per credential key. Shown
            // because the reference table shows it and a pool of fifty entries is
            // unusable if the only way to check one is to log in and watch.
            if (cPassword >= 0) {
                if (entry.credentialKey.empty()) {
                    table.emptyCell(cPassword, "none");
                } else {
                    const std::string password = passwordFor(app, entry);
                    if (password.empty()) {
                        table.emptyCell(cPassword, "not stored");
                    } else {
                        table.textCell(cPassword, showPasswords_ ? password : "hidden");
                    }
                }
            }

            // Country: cached pool data from the on-demand lookup. An entry that
            // has not been looked up shows an empty cell, not a guess.
            if (!entry.country.empty()) {
                table.textCell(cCountry, entry.country);
                setTooltip(countryName(entry.country));
            } else if (geoInFlight(key)) {
                table.emptyCell(cCountry, "...");
            } else {
                table.emptyCell(cCountry, "-");
            }

            const auto assigned = std::count_if(bots.begin(), bots.end(),
                                                [&](const bot::BotSnapshot& s) {
                                                    return s.proxy == key;
                                                });
            if (assigned == 0) {
                table.emptyCell(cCount, "0");
            } else {
                table.numberCell(cCount, std::to_string(assigned));
            }

            // Socks5: alive? A dot -- cyan up, red down, grey unchecked.
            (void)table.nextColumn(cSocks5);
            if (!entry.probed) {
                statusDotSmall(StatusKind::Running, "not checked yet");
            } else if (entry.tcpOk) {
                statusDotSmall(StatusKind::Success, "SOCKS5 handshake OK");
            } else {
                statusDotSmall(StatusKind::Warning, "SOCKS5 handshake failed");
            }

            // HTTP: did an HTTPS request through the proxy actually return? Not a
            // statement about the HTTP proxy protocol -- Zephyr speaks SOCKS5
            // only -- but that the tunnel forwards application data.
            (void)table.nextColumn(cHttp);
            if (!entry.probed) {
                statusDotSmall(StatusKind::Running, "not checked yet");
            } else if (entry.httpOk) {
                statusDotSmall(StatusKind::Success, "carries HTTP(S)");
            } else {
                statusDotSmall(StatusKind::Warning, "HTTP(S) did not go through");
            }

            // UDP: can it carry the game?
            (void)table.nextColumn(cUdp);
            if (!entry.probed) {
                statusDotSmall(StatusKind::Running, "not checked yet");
            } else if (entry.udpCapable) {
                statusDotSmall(StatusKind::Success, "UDP ASSOCIATE granted");
            } else {
                statusDotSmall(StatusKind::Warning, "UDP round-trip not confirmed; use Test for GT");
            }

            // GT: Growtopia reachability. Green only when the server actually
            // answered this exit IP (server_data for the periodic check, a
            // ServerHello for the on-demand test); red when blocked or silent.
            {
                const std::lock_guard lock(probeMutex_);
                const RowProbe* probe = nullptr;
                for (const RowProbe& row : probes_) {
                    if (row.key == key) {
                        probe = &row;
                        break;
                    }
                }
                (void)table.nextColumn(cGt);
                if (probe != nullptr && probe->pending) {
                    statusDotSmall(StatusKind::Warning, "testing...");
                } else if (probe != nullptr && probe->done) {
                    if (probe->reachable) {
                        statusDotSmall(StatusKind::Success, probe->detail);
                    } else {
                        warningCircle(probe->detail.empty() ? "GT test did not confirm a response"
                                                            : probe->detail);
                    }
                } else if (!entry.probed) {
                    statusDotSmall(StatusKind::Running, "not checked yet");
                } else if (entry.gtReachableNow) {
                    statusDotSmall(StatusKind::Success, "Growtopia answered this exit IP");
                } else if (entry.httpOk) {
                    statusDotSmall(StatusKind::Warning,
                                   "HTTP works, but GT server_data was not confirmed. "
                                   "A timeout, host block, or proxy restriction can cause this; "
                                   "press Test for a detailed check.");
                } else {
                    warningCircle("not checked yet");
                }
            }

            if (cLatency >= 0) {
                if (!entry.probed || entry.latencyMs == 0) {
                    table.emptyCell(cLatency, "-");
                } else {
                    table.numberCell(cLatency, std::to_string(entry.latencyMs) + " ms");
                }
            }
            if (cLastCheck >= 0) {
                table.textCell(cLastCheck, lastCheckText(entry, nowUnix));
            }

            // Actions: Test, Remove. Test needs the password, which is in
            // SecureStorage, and it also fills in the country when the entry has
            // none: the two questions ("does this proxy work" and "where is it")
            // are asked in one press, so there is no second button whose only
            // state is disabled-because-already-known.
            (void)table.nextColumn(cActions);
            const bool testingNow = isTesting(key);
            ImGui::BeginDisabled(testingNow);
            // While testing the label is hidden: only the spinner arc below
            // shows, so the button reads as one clean loading mark.
            if (ImGui::SmallButton(testingNow ? ("##" + key).c_str()
                                              : ("Test##" + key).c_str())) {
                const std::string password =
                    entry.credentialKey.empty() ? std::string() : passwordFor(app, entry);
                setProbe(key, true, false, false, "testing");
                startGtProbe(app, entry, password);
                if (entry.country.empty()) {
                    startCountryLookup(app, entry);
                }
            }
            ImGui::EndDisabled();
            if (testingNow) {
                // A rotating arc over the button, the same shape LoginView's
                // busy button draws: a faint full track plus a phase-driven
                // arc. The button is disabled above, so the spin is the only
                // thing that moves while the probe runs.
                const ImVec2 itemMin = ImGui::GetItemRectMin();
                const ImVec2 itemMax = ImGui::GetItemRectMax();
                const ImVec2 center{ (itemMin.x + itemMax.x) * 0.5f, (itemMin.y + itemMax.y) * 0.5f };
                constexpr float kTwoPi = 6.2831855f;
                const float phase = std::fmod(static_cast<float>(ImGui::GetTime()) * 3.5f, kTwoPi);
                ImDrawList* draw = ImGui::GetWindowDrawList();
                const ImU32 track =
                    ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_Text));
                draw->PathArcTo(center, 6.0f, 0.0f, kTwoPi, 24);
                draw->PathStroke((track & 0x00FFFFFFu) | (0x40u << 24), 0, 1.5f);
                draw->PathArcTo(center, 6.0f, phase, phase + 2.8f, 16);
                draw->PathStroke(track, 0, 2.0f);
            }
            setTooltip("Run the game through this proxy (server_data, a UDP association, then "
                       "the server's own ServerHello) and look its country up if it is not "
                       "known yet.");
            ImGui::SameLine();
            if (ImGui::SmallButton(("Remove##" + key).c_str())) {
                // Asks first: a pool entry can be the only thing keeping a live
                // bot from leaving through this machine's own address.
                pendingRemoveHost_ = entry.host;
                pendingRemovePort_ = entry.port;
                pendingRemoveUser_ = entry.user;
                confirmRemoveOpen_ = true;
            }
        }
    }
    table.end();

    const std::string removeLabel = pendingRemoveHost_ + ":" +
                                    std::to_string(pendingRemovePort_) +
                                    (pendingRemoveUser_.empty()
                                         ? std::string()
                                         : " (" + pendingRemoveUser_ + ")");
    if (confirmAction("proxy_remove", confirmRemoveOpen_, "Remove this proxy?",
                      removeLabel + " will leave the pool, and every bot assigned to it "
                                    "will stop using it.",
                      "Remove")) {
        // Persist immediately, the same two writes the Save button makes.
        // Without this the removal only lived in memory: the pool reloads from
        // `proxy.pool` on the next start and the entry the user just deleted
        // came back.
        pool.remove(pendingRemoveHost_, pendingRemovePort_, pendingRemoveUser_);
        const core::Status saved = app.bots->saveProxyPool();
        static_cast<void>(app.saveAll());
        if (saved.isOk()) {
            notify(removeLabel + " removed", StatusKind::Success);
        } else {
            notify("Could not save the proxy pool: " + saved.error().toString(),
                   StatusKind::Error);
        }
        pendingRemoveHost_.clear();
        pendingRemoveUser_.clear();
    }

    // A down entry is the actionable error state (PRD G-8): say why, not just
    // that it is down.
    for (const ProxyEntry& entry : rows) {
        if (entry.isDown()) {
            coloredText(entry.describe() +
                            " has failed " + countLabel(static_cast<uint64_t>(entry.consecutiveFailures), "check") +
                            " in a row and will not be assigned.",
                        StatusKind::Warning);
        }
    }
}

void ProxyPanel::drawAdd(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();

    // Paste one proxy per line — the most common way to add a single proxy.
    mutedText("Paste proxy address", true);
    ImGui::SameLine();
    textField("proxy_quick_entry", quickEntry_, "host:port:user:password or socks5://...", 0,
              ImGui::GetContentRegionAvail().x);
    mutedText("host:port:user:password or socks5://user:password@host:port", true);
    ImGui::BeginDisabled(quickEntry_.empty());
    if (ImGui::Button("Add from line", ImVec2(-1.0f, 0.0f))) {
        if (importPoolText(app, quickEntry_, importMessage_)) quickEntry_.clear();
    }
    ImGui::EndDisabled();
    if (!importMessage_.empty()) mutedText(importMessage_, true);
    ImGui::SeparatorText("Or enter fields");

    // The modal's title is the section title; the form used to draw a second
    // one underneath it.
    // Two rows in the modal: address on the first, credentials on the second.
    // Four fields on one line came to ~584px and overflowed the 520px body.
    textField("new_proxy_host", newHost_, "host", 0, 180.0f);
    ImGui::SameLine();
    textField("new_proxy_port", newPort_, "port", 0, 80.0f);
    textField("new_proxy_user", newUser_, "user (optional)", 0, 170.0f);
    ImGui::SameLine();
    passwordField("new_proxy_pass", newPassword_, "password (optional)", 170.0f);

    const bool canAdd = !newHost_.empty() && !newPort_.empty();
    ImGui::BeginDisabled(!canAdd);
    if (ImGui::Button("Add", ImVec2(92.0f, 0.0f))) {
        const long port = std::strtol(newPort_.c_str(), nullptr, 10);
        if (port <= 0 || port > 65535) {
            coloredText("Port must be between 1 and 65535.", StatusKind::Error);
        } else {
            ProxyEntry entry;
            entry.host = newHost_;
            entry.port = static_cast<uint16_t>(port);
            entry.user = newUser_;
            entry.credentialKey = entry.user.empty()
                                      ? std::string()
                                      : ProxyEntry::makeCredentialKey(entry.host, entry.port,
                                                                      entry.user);
            if (pool.add(entry)) {
                if (!newPassword_.empty() && !entry.credentialKey.empty()) {
                    // The password goes to SecureStorage, never to the pool file
                    // (PRD2 F-4).
                    static_cast<void>(app.secrets.store(entry.credentialKey, newPassword_));
                }
                static_cast<void>(app.bots->saveProxyPool());
                static_cast<void>(app.saveAll());
                // A re-add with a new password must not show the cached old one.
                passwords_.erase(entry.credentialKey);
                newHost_.clear();
                newPort_.clear();
                newUser_.clear();
                newPassword_.clear();
                notify("Proxy added");
            } else {
                coloredText("That proxy is already in the pool.", StatusKind::Warning);
            }
        }
    }
    ImGui::EndDisabled();
    if (!canAdd) {
        ImGui::SameLine();
        setTooltip("Enter a host and a port to add a proxy.");
    }

    ImGui::SameLine();
    if (ImGui::Button(showImport_ ? "Hide import" : "Import...")) {
        showImport_ = !showImport_;
    }

    if (showImport_) {
        textArea("proxy_import", importText_, ImVec2(0.0f, 120.0f));
        mutedText("One per line: host:port, host:port:user, or host:port:user:password."
                  " Passwords are stored encrypted and never written to the pool file.", true);
        if (ImGui::Button("Import", ImVec2(104.0f, 0.0f))) {
            std::string message;
            if (importPoolText(app, importText_, message)) {
                importText_.clear();
            }
            importMessage_ = message;
        }
        if (!importMessage_.empty()) {
            mutedText(importMessage_);
        }
    }
}

bool ProxyPanel::importPoolText(core::AppContext& app, const std::string& text,
                                std::string& message) {
    bot::ProxyPool& pool = app.bots->proxyPool();
    std::vector<std::pair<std::string, std::string>> passwords;
    const auto added = pool.importText(text, &passwords);
    if (added.hasError()) {
        message = added.error().toString();
        return false;
    }
    for (const auto& [credentialKey, password] : passwords) {
        static_cast<void>(app.secrets.store(credentialKey, password));
    }
    static_cast<void>(app.bots->saveProxyPool());
    static_cast<void>(app.saveAll());
    // Same reason as the Add button: an imported entry may carry a password
    // that differs from the cached one.
    passwords_.clear();
    message = added.value() == 0
                  ? std::string("No new proxies; the pool already has them")
                  : "Imported " + countLabel(added.value(), "entry", "entries");
    return true;
}

void ProxyPanel::importDroppedFiles(PanelContext& context) {
    if (context.droppedFiles.empty() || context.app == nullptr || context.app->bots == nullptr) {
        return;
    }
    core::AppContext& app = *context.app;
    for (const std::string& path : context.droppedFiles) {
        std::string text;
        std::string error;
        if (!readTextFile(path, text, error)) {
            notify(error, StatusKind::Warning);
            continue;
        }
        std::string message;
        const bool imported = importPoolText(app, text, message);
        importMessage_ = message;
        notify(message, imported ? StatusKind::Success : StatusKind::Error);
    }
}

void ProxyPanel::importFileDialog(core::AppContext& app) {
    std::string path;
    if (!pickTextFile("Import proxies", path)) {
        return;
    }
    std::string text;
    std::string error;
    if (!readTextFile(path, text, error)) {
        notify(error, StatusKind::Warning);
        return;
    }
    std::string message;
    const bool imported = importPoolText(app, text, message);
    importMessage_ = message;
    notify(message, imported ? StatusKind::Success : StatusKind::Error);
}

void ProxyPanel::drawHealthSettings(core::AppContext& app) {
    sectionHeader("Health check", "· Periodic reachability probe");

    bool enabled = app.config.getBool("proxy.health_check_enabled", true);
    if (toggleSwitch("proxy_health_enabled", "Check proxies periodically", enabled)) {
        app.config.setBool("proxy.health_check_enabled", enabled);
        if (app.proxyHealth != nullptr) {
            app.proxyHealth->setEnabled(enabled);
        }
    }
    ImGui::SameLine();
    int interval = static_cast<int>(app.config.getInt("proxy.health_interval_seconds", 15));
    ImGui::SetNextItemWidth(140.0f);
    if (ImGui::InputInt("Interval (s)", &interval)) {
        // Floored at 5 s (PRD2 §7.6). A 0 would probe every frame.
        if (interval < 5) {
            interval = 5;
        }
        app.config.setInt("proxy.health_interval_seconds", interval);
        if (app.proxyHealth != nullptr) {
            app.proxyHealth->setIntervalSeconds(static_cast<uint32_t>(interval));
        }
    }
    const bool failover =
        app.config.getString("proxy.failover", "stop") == "failover";
    bool failoverChoice = failover;
    if (toggleSwitch("proxy_failover", "Fail over to a healthy proxy when one goes down",
                     failoverChoice)) {
        app.config.setString("proxy.failover", failoverChoice ? "failover" : "stop");
    }
    mutedText("Off: a down proxy stops the bot. On: it moves to a healthy one. "
              "Never falls back to direct.", true);

    if (app.proxyHealth == nullptr || !app.proxyHealth->enabled()) {
        mutedText("Health checking is off; the columns above show the last known state.");
    }
}

void ProxyPanel::startGtProbe(core::AppContext& app, const ProxyEntry& entry,
                              const std::string& password) {
    const std::string key = keyOf(entry);

    net::Socks5Options options;
    options.host = entry.host;
    options.port = entry.port;
    options.username = entry.user;
    options.password = password;
    // Fast on purpose: the whole GT test is this leg plus the ENet hello wait
    // below, so a slow-but-healthy proxy should still answer inside this. A
    // proxy that cannot answer SOCKS5 in 2.5 s cannot carry a login either --
    // the first handshake of start() would spend the same wait anyway.
    options.timeoutMs = 2500;

    const core::Status scheduled = app.tasks.submit([this, options, key, entry, password,
                                                    pool = &app.bots->proxyPool()] {
        // The Test button updates the same four health columns the periodic
        // checker updates. Otherwise SOCKS5/HTTP/UDP stay grey while GT alone
        // turns yellow, which looks like contradictory results.
        const bot::ProxyCheckOutcome health = bot::ProxyHealth::checkOne(entry, password);
        pool->recordCheck(health.host, health.port, health.user, health.tcpOk, health.udpOk,
                          health.latencyMs, unixSecondsNow(), health.httpOk, health.gtOk);
        // The periodic UDP check targets a public STUN service, which some
        // otherwise usable proxies block. A failed STUN round-trip must not
        // prevent the definitive Growtopia ENet test below.
        if (!health.tcpOk || !health.gtOk) {
            setProbe(key, false, true, false,
                     health.detail.empty() ? "Proxy path did not pass every check" : health.detail);
            return;
        }
        // The full path a bot takes, but stopping at the first server packet:
        // server_data through the proxy, ENet's SOCKS5 UDP transport to the
        // game host, then wait for the server's ServerHello. A
        // ServerHello is the server actually answering THIS proxy's exit IP --
        // which is what "can I log in through this proxy" really means. Merely
        // getting server_data back proves the IP reaches Growtopia's web tier; a
        // shadowbanned exit can still 403 the login later, so this goes further.
        // On demand only: doing it for a whole pool on a timer is the burst-login
        // pattern the login gate (5.11) exists to avoid.
        // checkOne already paid for server_data (gtServer/gtPort); reuse it
        // instead of fetching again (saves ~15-30 s). Fall back to a fresh
        // fetch only when checkOne did not carry a parsed server/port.
        std::string gtServer = health.gtServer;
        uint16_t gtPort = health.gtPort;
        if (gtServer.empty() || gtPort == 0) {
            zephyr::bot::GrowtopiaAuthenticator auth;
            auth.setProxy(options);
            const auto server = auth.fetchServerDataWithFallback();
            if (server.hasError()) {
                setProbe(key, false, true, false, "no server_data: " + server.error().toString());
                return;
            }
            if (!server.value().usable()) {
                setProbe(key, false, true, false, "server_data named no usable server");
                return;
            }
            gtServer = server.value().server;
            gtPort = server.value().port;
        }

        const net::Endpoint destination{gtServer, gtPort};
        net::EnetSocket game;
        game.setSocks5Proxy(options);
        net::SocketOptions socketOptions;
        // ServerHello arrives ~1-2 s after connect on a healthy exit; 3 s
        // connect + 4 s hello wait caps this leg at ~7 s.
        socketOptions.connectTimeoutMs = 3000;
        const core::Status connected = game.connect(destination, socketOptions);
        if (!connected.isOk()) {
            setProbe(key, false, true, false, "enet connect: " + connected.error().toString());
            return;
        }

        // Wait for the server's first packet. ENet's own connect/verify runs
        // inside service(); the ServerHello is the first application datagram.
        bool hello = false;
        std::array<uint8_t, 2048> buffer{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        while (std::chrono::steady_clock::now() < deadline) {
            game.service();
            for (;;) {
                const auto read = game.receive(buffer);
                if (read.hasError() || read.value() == 0) {
                    break;
                }
                // The outer frame is a bare u32 message type; 1 is ServerHello.
                if (read.value() >= 4 && buffer[0] == 1) {
                    hello = true;
                    break;
                }
            }
            if (hello) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }

        game.close();
        if (hello) {
            // A real ServerHello proves that UDP reached the game even when
            // the separate public STUN probe was filtered.
            pool->recordCheck(entry.host, entry.port, entry.user, true, true,
                              health.latencyMs, unixSecondsNow(), true, true);
            setProbe(key, false, true, true,
                     "server greeted the proxy (ServerHello from " + gtServer + ")");
        } else {
            setProbe(key, false, true, false,
                     "no ServerHello via " + gtServer +
                         " (UDP may be filtered, or the game server did not answer)");
        }
    });

    if (!scheduled.isOk()) {
        setProbe(key, false, true, false, "could not schedule the test: " +
                                              scheduled.error().toString());
    }
}

std::string ProxyPanel::passwordFor(core::AppContext& app, const bot::ProxyEntry& entry) {
    const auto cached = passwords_.find(entry.credentialKey);
    if (cached != passwords_.end()) {
        return cached->second;
    }
    std::string password;
    const auto stored = app.secrets.load(entry.credentialKey);
    if (stored.hasValue()) {
        password = stored.value();
    }
    passwords_.emplace(entry.credentialKey, password);
    return password;
}

bool ProxyPanel::geoInFlight(const std::string& key) const {
    const std::lock_guard lock(geoMutex_);
    return std::find(geoPending_.begin(), geoPending_.end(), key) != geoPending_.end();
}

void ProxyPanel::startCountryLookup(core::AppContext& app, const bot::ProxyEntry& entry) {
    const std::string key = keyOf(entry);
    {
        const std::lock_guard lock(geoMutex_);
        if (std::find(geoPending_.begin(), geoPending_.end(), key) != geoPending_.end()) {
            return;
        }
        geoPending_.push_back(key);
    }

    // The pool and `this` both outlive the worker: the pool belongs to the shared
    // BotManager, whose task pool is drained before anything is destroyed, and the
    // panel belongs to the UI manager. ProxyHealth captures them the same way for
    // the same reason.
    bot::ProxyPool* pool = &app.bots->proxyPool();
    const std::string host = entry.host;
    const uint16_t port = entry.port;
    const core::Status scheduled = app.tasks.submit([this, pool, host, port, key] {
        const core::Result<std::string> code = bot::lookupCountry(host);
        if (code.hasValue()) {
            pool->recordCountry(host, port, code.value());
            // Saved by the frame that notices, not from here: the pool file is
            // written on the frame thread.
            geoDirty_.store(true);
        } else {
            geoFailed_.fetch_add(1);
            LUM_DEBUG(kSubsystem, "country lookup for %s failed: %s", key.c_str(),
                      code.error().toString().c_str());
        }
        const std::lock_guard lock(geoMutex_);
        geoPending_.erase(std::remove(geoPending_.begin(), geoPending_.end(), key),
                          geoPending_.end());
    });
    if (!scheduled.isOk()) {
        const std::lock_guard lock(geoMutex_);
        geoPending_.erase(std::remove(geoPending_.begin(), geoPending_.end(), key),
                          geoPending_.end());
        geoMessage_ = "could not schedule the lookup: " + scheduled.error().toString();
    }
}

void ProxyPanel::lookupMissingCountries(core::AppContext& app) {
    for (const bot::ProxyEntry& entry : app.bots->proxyPool().entries()) {
        if (entry.country.empty()) {
            startCountryLookup(app, entry);
        }
    }
}

void ProxyPanel::testAll(core::AppContext& app) {
    const std::vector<bot::ProxyEntry> entries = app.bots->proxyPool().entries();
    size_t started = 0;
    for (const bot::ProxyEntry& entry : entries) {
        const std::string key = keyOf(entry);
        if (isTesting(key)) {
            continue; // already running from a row press; never double-schedule
        }
        const std::string password =
            entry.credentialKey.empty() ? std::string() : passwordFor(app, entry);
        setProbe(key, true, false, false, "testing");
        startGtProbe(app, entry, password);
        if (entry.country.empty()) {
            startCountryLookup(app, entry);
        }
        ++started;
    }
    if (started > 0) {
        notify("Testing " + countLabel(static_cast<uint64_t>(started), "proxy"), StatusKind::Success);
    }
}

void ProxyPanel::removeMatching(core::AppContext& app, bool shadowbanned) {
    bot::ProxyPool& pool = app.bots->proxyPool();
    const auto matches = [&](const ProxyEntry& entry) {
        if (entry.lastCheckUnix == 0) {
            return false; // ponytail: unprobed is unknown, not dead
        }
        if (shadowbanned) {
            // The GT column alone decides: not green there means Growtopia
            // does not reach this exit, whatever HTTP/UDP said. (The old rule
            // also required httpOk, which silently kept the shadowbanned
            // rows that fail HTTP too -- the exact proxies this button
            // exists to clear.)
            return entry.probed && !entry.gtReachableNow;
        }
        return entry.isDown() || (!entry.tcpOk && entry.probed);
    };
    std::vector<ProxyEntry> doomed;
    for (const ProxyEntry& entry : pool.entries()) {
        if (matches(entry)) {
            doomed.push_back(entry);
        }
    }
    for (const ProxyEntry& entry : doomed) {
        pool.remove(entry.host, entry.port, entry.user);
        passwords_.erase(entry.credentialKey);
    }
    if (!doomed.empty()) {
        static_cast<void>(app.bots->saveProxyPool());
        static_cast<void>(app.saveAll());
    }
    const std::string word = shadowbanned ? "shadowbanned" : "dead";
    if (doomed.empty()) {
        notify("No " + word + " proxies found");
    } else {
        notify("Removed " + std::to_string(doomed.size()) + " " + word + " proxies",
               StatusKind::Success);
    }
}

} // namespace zephyr::ui
