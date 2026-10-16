#include "UI/Panels/ProxyPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Bot/GrowtopiaAuthenticator.hpp"
#include "Bot/ProxyPool.hpp"
#include "Core/Application.hpp"
#include "Network/EnetSocket.hpp"
#include "Network/Socks5UdpRelay.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UINotify.hpp"

namespace sylphie::ui {

using sylphie::bot::ProxyEntry;
using sylphie::bot::ProxyMode;

namespace {

constexpr const char* kSubsystem = "ui.proxy";

std::string keyOf(const ProxyEntry& entry) {
    return entry.host + ":" + std::to_string(entry.port);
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

void ProxyPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("proxy");

    if (app.bots == nullptr) {
        emptyState("proxy pool unavailable", "the bot manager did not start");
        endPanelPage();
        return;
    }

    drawMode(app);
    ImGui::Separator();
    drawTable(app);
    ImGui::Separator();
    drawAdd(app);
    ImGui::Separator();
    drawHealthSettings(app);

    endPanelPage();
}

void ProxyPanel::drawMode(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();

    sectionHeader("Proxy mode", "how bots reach the network");
    ProxyMode mode = pool.routing();

    int selected = static_cast<int>(mode);
    if (ImGui::RadioButton("None (direct)", &selected, static_cast<int>(ProxyMode::None))) {
        pool.setRouting(ProxyMode::None);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("Single proxy for all bots", &selected, static_cast<int>(ProxyMode::Single))) {
        pool.setRouting(ProxyMode::Single);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("One proxy per bot", &selected, static_cast<int>(ProxyMode::PerBot))) {
        pool.setRouting(ProxyMode::PerBot);
    }

    if (pool.routing() == ProxyMode::None) {
        mutedText("Every bot connects from this machine's own address.");
    } else if (pool.routing() == ProxyMode::Single) {
        if (pool.empty()) {
            coloredText("No proxy is set, so bots cannot start. Add one below.", StatusKind::Warning);
        } else {
            const ProxyEntry first = pool.entries().front();
            mutedText("All bots share " + first.describe() + ".");
        }
    } else {
        mutedText("Each bot draws its own entry from the pool below.");
    }

    ImGui::SameLine();
    if (ImGui::Button("Save")) {
        static_cast<void>(app.bots->saveProxyPool());
        static_cast<void>(app.saveAll());
        notify("Proxy settings saved.");
    }
}

void ProxyPanel::drawTable(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();
    const std::vector<ProxyEntry> entries = pool.entries();
    const std::vector<bot::BotSnapshot> bots = app.bots->snapshots();
    const int64_t nowUnix = unixSecondsNow();

    sectionHeader("Proxy pool",
                  std::to_string(entries.size()) + " entr" + (entries.size() == 1 ? "y" : "ies"));

    if (entries.empty()) {
        emptyState("no proxies configured", "add one below, or switch the mode to None",
                   icon::Wrench);
        return;
    }

    // Per row: host, port, auth, then four status dots (TCP, HTTP, UDP, GT),
    // then latency, assigned bots, last check, actions. The dot columns are not
    // sortable (a dot has no order) but carry a tooltip so the header explains
    // what each one is.
    DataTable table("##proxypool",
                    {{"Host", 0.0f, true, true, false, false, "Proxy address"},
                     {"Port", 60.0f, false, true, true, false, "Proxy port"},
                     {"Auth", 50.0f, false, true, false, false, "User, if the proxy needs one"},
                     {"TCP", 44.0f, false, false, false, false,
                      "SOCKS5 reachability: cyan when the handshake and auth succeed"},
                     {"HTTP", 48.0f, false, false, false, false,
                      "HTTP(S) through the proxy: cyan when a request actually goes through"},
                     {"UDP", 52.0f, false, false, false, false,
                      "UDP ASSOCIATE: cyan when the proxy can carry the game's UDP"},
                     {"GT login", 74.0f, false, false, false, false,
                      "Growtopia accepts this exit IP: cyan when the server answers it "
                      "(server_data, or a ServerHello from the Test button)"},
                     {"Latency", 74.0f, false, true, true, false, "Round trip of the last check"},
                     {"Assigned", 74.0f, false, true, true, false, "Bots currently using this proxy"},
                     {"Last check", 90.0f, false, true, false, false, "When it was last checked"},
                     {"##actions", 150.0f, false, false, false, true, ""}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);

    // Sorted before begin(); the header click happened last frame.
    std::vector<ProxyEntry> rows = entries;
    if (table.sortedColumn() >= 0) {
        const int column = table.sortedColumn();
        const bool asc = table.ascending();
        std::stable_sort(rows.begin(), rows.end(),
                         [&](const ProxyEntry& a, const ProxyEntry& b) {
                             switch (column) {
                             case 0: return asc ? a.host < b.host : a.host > b.host;
                             case 1: return asc ? a.port < b.port : a.port > b.port;
                             case 2: return asc ? a.user < b.user : a.user > b.user;
                             case 8: return asc ? a.latencyMs < b.latencyMs : a.latencyMs > b.latencyMs;
                             case 9: {
                                 auto countFor = [&](const ProxyEntry& e) {
                                     const std::string key = keyOf(e);
                                     return std::count_if(bots.begin(), bots.end(),
                                                          [&](const bot::BotSnapshot& s) {
                                                              return s.proxy == key;
                                                          });
                                 };
                                 const auto ca = countFor(a);
                                 const auto cb = countFor(b);
                                 return asc ? ca < cb : ca > cb;
                             }
                             case 10: return asc ? a.lastCheckUnix < b.lastCheckUnix
                                                 : a.lastCheckUnix > b.lastCheckUnix;
                             default: return false;
                             }
                         });
    }

    if (table.begin()) {
        for (const ProxyEntry& entry : rows) {
            if (!table.nextRow()) {
                continue;
            }
            const std::string key = keyOf(entry);

            table.textCell(0, entry.host);
            table.numberCell(1, std::to_string(entry.port));
            if (entry.user.empty()) {
                table.emptyCell(2, "none");
            } else {
                table.textCell(2, entry.user);
            }

            // TCP: alive? A dot -- cyan up, red down, grey unchecked.
            if (!entry.probed) {
                table.nextColumn(3);
                statusDotSmall(StatusKind::Idle, "not checked yet");
            } else if (entry.tcpOk) {
                table.nextColumn(3);
                statusDotSmall(StatusKind::Success, "SOCKS5 handshake OK");
            } else {
                table.nextColumn(3);
                statusDotSmall(StatusKind::Error, "SOCKS5 handshake failed");
            }

            // HTTP: did a neutral HTTPS request go through?
            if (!entry.probed) {
                table.nextColumn(4);
                statusDotSmall(StatusKind::Idle, "not checked yet");
            } else if (entry.httpOk) {
                table.nextColumn(4);
                statusDotSmall(StatusKind::Success, "carries HTTP(S)");
            } else {
                table.nextColumn(4);
                statusDotSmall(StatusKind::Error, "HTTP(S) did not go through");
            }

            // UDP: can it carry the game?
            if (!entry.probed) {
                table.nextColumn(5);
                statusDotSmall(StatusKind::Idle, "not checked yet");
            } else if (entry.udpCapable) {
                table.nextColumn(5);
                statusDotSmall(StatusKind::Success, "UDP ASSOCIATE granted");
            } else {
                table.nextColumn(5);
                statusDotSmall(StatusKind::Warning, "up, but no UDP association");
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
                table.nextColumn(6);
                if (probe != nullptr && probe->pending) {
                    statusDotSmall(StatusKind::Running, "testing...");
                } else if (probe != nullptr && probe->done) {
                    statusDotSmall(probe->reachable ? StatusKind::Success : StatusKind::Error,
                                   probe->reachable
                                       ? "server greeted the proxy (ServerHello)"
                                       : "no ServerHello -- the game rejected this exit IP");
                } else if (!entry.probed) {
                    statusDotSmall(StatusKind::Idle, "not checked yet");
                } else if (entry.gtReachableNow) {
                    statusDotSmall(StatusKind::Success, "Growtopia answered this exit IP");
                } else if (entry.httpOk) {
                    statusDotSmall(StatusKind::Error,
                                   "HTTP works but Growtopia blocked this exit IP (shadowban)");
                } else {
                    statusDotSmall(StatusKind::Idle, "not checked yet");
                }
            }

            if (!entry.probed || entry.latencyMs == 0) {
                table.emptyCell(7, "-");
            } else {
                table.numberCell(7, std::to_string(entry.latencyMs) + " ms");
            }

            const auto assigned = std::count_if(bots.begin(), bots.end(),
                                                [&](const bot::BotSnapshot& s) {
                                                    return s.proxy == key;
                                                });
            if (assigned == 0) {
                table.emptyCell(8, "0");
            } else {
                table.numberCell(8, std::to_string(assigned));
            }

            table.textCell(9, lastCheckText(entry, nowUnix));

            // Actions: Test (GT), Remove. Test needs the password, which is in
            // SecureStorage.
            (void)table.nextColumn(10);
            if (ImGui::SmallButton(("Test##" + key).c_str())) {
                std::string password;
                if (!entry.credentialKey.empty()) {
                    const auto stored = app.secrets.load(entry.credentialKey);
                    if (stored.hasValue()) {
                        password = stored.value();
                    }
                }
                setProbe(key, true, false, false, "testing");
                startGtProbe(app, entry, password);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(("Remove##" + key).c_str())) {
                pool.remove(entry.host, entry.port, entry.user);
                // Persist immediately, the same two writes the Save button makes.
                // Without this the removal only lived in memory: the pool reloads
                // from `proxy.pool` on the next start and the entry the user just
                // deleted came back.
                const core::Status saved = app.bots->saveProxyPool();
                static_cast<void>(app.saveAll());
                if (!saved.isOk()) {
                    notify("could not save the proxy pool: " + saved.error().toString(),
                           StatusKind::Error);
                }
            }
        }
    }
    table.end();

    // A down entry is the actionable error state (PRD G-8): say why, not just
    // that it is down.
    for (const ProxyEntry& entry : rows) {
        if (entry.isDown()) {
            coloredText(entry.describe() +
                            " has failed " + std::to_string(entry.consecutiveFailures) +
                            " check(s) in a row and will not be assigned.",
                        StatusKind::Warning);
        }
    }
}

void ProxyPanel::drawAdd(core::AppContext& app) {
    bot::ProxyPool& pool = app.bots->proxyPool();

    sectionHeader("Add a proxy", "host:port, with optional user and password");

    textField("new_proxy_host", newHost_, "host", 0, 180.0f);
    ImGui::SameLine();
    textField("new_proxy_port", newPort_, "port", 0, 80.0f);
    ImGui::SameLine();
    textField("new_proxy_user", newUser_, "user (optional)", 0, 150.0f);
    ImGui::SameLine();
    passwordField("new_proxy_pass", newPassword_, "password (optional)", 150.0f);
    ImGui::SameLine();

    const bool canAdd = !newHost_.empty() && !newPort_.empty();
    ImGui::BeginDisabled(!canAdd);
    if (ImGui::Button("Add", ImVec2(80.0f, 0.0f))) {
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
                newHost_.clear();
                newPort_.clear();
                newUser_.clear();
                newPassword_.clear();
                notify("Proxy added.");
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
                  " Passwords are stored encrypted and never written to the pool file.");
        if (ImGui::Button("Import", ImVec2(90.0f, 0.0f))) {
            std::vector<std::pair<std::string, std::string>> passwords;
            const auto added = pool.importText(importText_, &passwords);
            if (added.hasError()) {
                importMessage_ = added.error().toString();
            } else {
                for (const auto& [credentialKey, password] : passwords) {
                    static_cast<void>(app.secrets.store(credentialKey, password));
                }
                importMessage_ = "Imported " + std::to_string(added.value()) + " entr" +
                                 (added.value() == 1 ? "y." : "ies.");
                importText_.clear();
                static_cast<void>(app.bots->saveProxyPool());
                static_cast<void>(app.saveAll());
            }
        }
        if (!importMessage_.empty()) {
            mutedText(importMessage_);
        }
    }
}

void ProxyPanel::drawHealthSettings(core::AppContext& app) {
    sectionHeader("Health check", "periodic reachability probe");

    bool enabled = app.config.getBool("proxy.health_check_enabled", true);
    if (ImGui::Checkbox("Check proxies periodically", &enabled)) {
        app.config.setBool("proxy.health_check_enabled", enabled);
        if (app.proxyHealth != nullptr) {
            app.proxyHealth->setEnabled(enabled);
        }
    }

    int interval = static_cast<int>(app.config.getInt("proxy.health_interval_seconds", 15));
    if (ImGui::InputInt("Interval (seconds)", &interval)) {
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
    if (ImGui::Checkbox("Failover to a healthy proxy when one goes down", &failoverChoice)) {
        app.config.setString("proxy.failover", failoverChoice ? "failover" : "stop");
    }
    mutedText("Off: a bot whose proxy goes down stops with a 'proxy down' status."
              " On: it moves to another healthy entry. Proxy traffic never falls"
              " back to a direct connection.");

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
    options.timeoutMs = 8000;

    const core::Status scheduled = app.tasks.submit([this, options, key] {
        // The full path a bot takes, but stopping at the first server packet:
        // server_data through the proxy, a SOCKS5 UDP relay to the game host, an
        // ENet connection through it, then wait for the server's ServerHello. A
        // ServerHello is the server actually answering THIS proxy's exit IP --
        // which is what "can I log in through this proxy" really means. Merely
        // getting server_data back proves the IP reaches Growtopia's web tier; a
        // shadowbanned exit can still 403 the login later, so this goes further.
        // On demand only: doing it for a whole pool on a timer is the burst-login
        // pattern the login gate (5.11) exists to avoid.
        sylphie::bot::GrowtopiaAuthenticator auth;
        auth.setProxy(options);
        const auto server = auth.fetchServerData(false);
        if (server.hasError()) {
            setProbe(key, false, true, false, "no server_data: " + server.error().toString());
            return;
        }
        if (!server.value().usable()) {
            setProbe(key, false, true, false, "server_data named no usable server");
            return;
        }

        net::Socks5UdpRelay relay;
        const net::Endpoint destination{server.value().server, server.value().port};
        if (!relay.start(options, destination)) {
            setProbe(key, false, true, false, relay.lastError());
            return;
        }

        net::EnetSocket game;
        net::SocketOptions socketOptions;
        socketOptions.connectTimeoutMs = 10000;
        const core::Status connected = game.connect(relay.localEndpoint(), socketOptions);
        if (!connected.isOk()) {
            relay.stop();
            setProbe(key, false, true, false, "enet connect: " + connected.error().toString());
            return;
        }

        // Wait for the server's first packet. ENet's own connect/verify runs
        // inside service(); the ServerHello is the first application datagram.
        bool hello = false;
        std::array<uint8_t, 2048> buffer{};
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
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

        relay.stop();
        game.close();
        if (hello) {
            setProbe(key, false, true, true,
                     "server greeted the proxy (ServerHello from " + server.value().server + ")");
        } else {
            setProbe(key, false, true, false,
                     "no ServerHello via " + server.value().server +
                         " (proxy carries UDP but the server did not answer)");
        }
    });

    if (!scheduled.isOk()) {
        setProbe(key, false, true, false, "could not schedule the test: " +
                                              scheduled.error().toString());
    }
}

} // namespace sylphie::ui
