#pragma once

// Proxy panel: SOCKS5 outbound pool (PRD2 §7.6).
//
// This replaced the old listener/MITM/hosts tab entirely. The app does not run
// a local proxy any more; it *uses* upstream SOCKS5 proxies, one per bot, and
// this page is where that pool is managed, checked and assigned.
//
// What the page shows, and why each column exists:
//   * TCP  -- did the SOCKS5 handshake answer. "Is the proxy alive."
//   * UDP  -- did it grant a UDP ASSOCIATE. A proxy can pass TCP and fail this,
//             and a proxy that fails it cannot carry Growtopia at all, so it is
//             tagged "No UDP" and cannot be assigned.
//   * GT   -- on-demand ENet reachability to the game server through the relay.
//             Not periodic: doing this for a whole pool on the health interval
//             is the burst-login pattern the login gate exists to prevent.
//   * Latency, Assigned bots, Last check.

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "Bot/ProxyHealth.hpp"
#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class ProxyPanel {
public:
    void draw(PanelContext& context);

private:
    void drawMode(core::AppContext& app);
    void drawTable(core::AppContext& app);
    void drawAdd(core::AppContext& app);
    void drawHealthSettings(core::AppContext& app);

    /// Kicks off a per-row GT reachability probe on the task pool and stores the
    /// result in the row's slot. Async: the probe opens a game session, so it
    /// must not run on the frame thread.
    void startGtProbe(core::AppContext& app, const bot::ProxyEntry& entry, const std::string& password);

    // Add / import scratch state.
    std::string newHost_;
    std::string newPort_;
    std::string newUser_;
    std::string newPassword_;
    std::string importText_;
    bool showImport_ = false;
    std::string importMessage_;

    // Per-row probe state, keyed by host:port. A vector so the panel does not
    // grow a map it would have to prune; the pool is small.
    struct RowProbe {
        std::string key;
        bool pending = false;
        bool done = false;
        bool reachable = false;
        std::string detail;
    };
    std::vector<RowProbe> probes_;
    std::mutex probeMutex_;

    [[nodiscard]] RowProbe* probeFor(const std::string& key);
    void setProbe(const std::string& key, bool pending, bool done, bool reachable,
                  const std::string& detail);
};

} // namespace sylphie::ui
