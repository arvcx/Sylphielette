#include "Bot/ProxyHealth.hpp"

#include <atomic>
#include <chrono>
#include <string>

#include "Core/Logger.hpp"
#include "Core/TaskManager.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "Network/HttpClient.hpp"
#include "Network/Socks5.hpp"
#include "Network/Socks5UdpRelay.hpp"

namespace zephyr::bot {

using core::TaskManager;

namespace {
constexpr const char* kSubsystem = "bot.proxyhealth";

/// The documented floor (PRD2 §7.6: "default 15 s, minimum 5 s"). A floor on
/// the setting as well as the panel, because a value of 0 would probe every
/// frame and a value of 1 would be a flood.
constexpr uint32_t kMinIntervalSeconds = 5;

/// A neutral HTTPS endpoint for the "does this proxy carry HTTP at all" check.
/// It must be a host Growtopia does not sit behind, so a 403 here means the
/// proxy is broken rather than the exit being blocked by Growtopia's edge.
constexpr const char* kHttpProbeUrl = "https://example.com/";

std::string keyFor(const ProxyEntry& entry) {
    return entry.host + ":" + std::to_string(entry.port) + ":" + entry.user;
}

int64_t unixSecondsNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

/// Runs the HTTP and Growtopia reachability probes through the proxy, filling
/// `outcome.httpOk`, `outcome.gtOk` and the detail line. Separate from the
/// SOCKS5/UDP probe because these are the slow part and a caller may want the
/// fast answer first.
void probeHttpAndGrowtopia(const net::Socks5Options& options, ProxyCheckOutcome& outcome) {
    net::HttpClient client;
    client.setProxy(options);

    // A longer per-request budget than the SOCKS5 handshake: two full HTTP
    // round trips through a slow proxy need room, and a 4 s timeout made a slow
    // but working proxy read as "http: no" which is the wrong verdict.
    //
    // The GT legs need the same headroom: measured 2026-11-05 through the
    // owner's AWS exit, growtopia2 answered a valid server body in 3.3 s on one
    // run and 10.4 s on the next -- a 10 s budget turns a reachable exit red on
    // the slow run, the same misjudgment the 4 s HTTP budget made above.
    constexpr uint32_t kHttpProbeTimeoutMs = 15000;

    // 1. Neutral host: proves the tunnel forwards HTTP(S), independent of
    //    anything Growtopia does with the exit IP.
    {
        net::HttpRequest request;
        request.method = net::HttpRequest::Method::Get;
        request.url = kHttpProbeUrl;
        request.timeoutMs = kHttpProbeTimeoutMs;
        const core::Result<net::HttpResponse> response = client.perform(request);
        outcome.httpOk = response.hasValue() && response.value().ok();
        if (response.hasError()) {
            outcome.detail = "http: " + response.error().toString();
        } else if (!outcome.httpOk) {
            outcome.detail = "http: status " + std::to_string(response.value().statusCode);
        }
    }

    // 2. Growtopia server_data. A usable exit answers the pipe-delimited server
    //    list; a shadowbanned one gets a 403 from the edge, which is exactly the
    //    case this check exists to expose -- so a 403 is named, not left as a
    //    bare status number.
    //
    //    BOTH hosts, in the same order `fetchServerDataWithFallback` uses. The
    //    edge block is per host *and* exit IP: measured 2026-10-27, growtopia1
    //    timed out from exit IPs that growtopia2 served with a complete body in
    //    the same minute. Probing the primary alone painted those proxies red
    //    with a verdict about the wrong thing, and a login would have used the
    //    fallback and succeeded.
    std::string growtopiaDetail;
    // Which Growtopia host answered last, process-wide. The edge block is per
    // host AND exit IP (2026-10-27c): many exit IPs reach growtopia2 while
    // growtopia1 blackholes them, and that blackhole burns the full budget on
    // every check before the fallback is even tried. Probing the host that
    // answered last first turns a ~30-40 s check into ~10 s for those exits,
    // and a failed preferred host falls back and flips the preference back --
    // the same shape as GrowtopiaAuthenticator::fetchServerDataWithFallback.
    static std::atomic<int> preferredGtHost{0};
    const int preferred = preferredGtHost.load(std::memory_order_relaxed);
    const int hostOrder[2] = {preferred, preferred == 0 ? 1 : 0};
    for (const int index : hostOrder) {
        const char* host = index == 0 ? "www.growtopia1.com" : "www.growtopia2.com";
        net::HttpRequest request;
        request.method = net::HttpRequest::Method::Post;
        request.url = std::string("https://") + host + "/growtopia/server_data.php";
        request.timeoutMs = kHttpProbeTimeoutMs;
        // The same agent the real handshake uses. Without it the edge answers
        // 403 to a request that is otherwise identical, which reads as "this
        // exit IP is blocked" -- a verdict about the proxy drawn from a missing
        // header. growtopia2 answered 200 to the identical request with this
        // agent and 403 without it, from the same exit, on 2026-10-27.
        request.userAgent = game::growtopiaConstants().servicesUserAgent;
        request.formFields = {{"platform", "0"},
                              {"protocol", std::to_string(game::growtopiaConstants().protocol)},
                              {"version", game::growtopiaConstants().gameVersion}};
        const core::Result<net::HttpResponse> response = client.perform(request);
        if (response.hasValue() && response.value().ok()) {
            const std::string& body = response.value().body;
            if (body.find("server|") != std::string::npos &&
                body.find("port|") != std::string::npos) {
                outcome.gtOk = true;
                preferredGtHost.store(index, std::memory_order_relaxed);
                growtopiaDetail.clear();
                break;
            }
            growtopiaDetail = std::string(host) + ": unexpected body";
        } else if (response.hasError()) {
            growtopiaDetail = std::string(host) + ": " + response.error().toString();
        } else if (response.value().statusCode == 403) {
            growtopiaDetail = std::string(host) + ": 403 - this exit IP is blocked";
        } else {
            growtopiaDetail = std::string(host) + ": status " +
                              std::to_string(response.value().statusCode);
        }
    }
    if (!outcome.gtOk && !growtopiaDetail.empty()) {
        outcome.detail = "growtopia " + growtopiaDetail;
    }
}
} // namespace

void ProxyHealth::setIntervalSeconds(uint32_t seconds) {
    intervalSeconds_ = seconds < kMinIntervalSeconds ? kMinIntervalSeconds : seconds;
}

bool ProxyHealth::inFlight(const ProxyEntry& entry) const {
    const std::string key = keyFor(entry);
    // Locked: noteStarted/noteFinished push and erase this from health workers,
    // and an unlocked scan during a reallocation is undefined behaviour.
    std::lock_guard lock(mutex_);
    for (const std::string& activeKey : inFlight_) {
        if (activeKey == key) {
            return true;
        }
    }
    return false;
}

void ProxyHealth::noteStarted(const ProxyEntry& entry) {
    std::lock_guard lock(mutex_);
    inFlight_.push_back(keyFor(entry));
}

void ProxyHealth::noteFinished(const ProxyEntry& entry) {
    std::lock_guard lock(mutex_);
    const std::string key = keyFor(entry);
    for (auto it = inFlight_.begin(); it != inFlight_.end(); ++it) {
        if (*it == key) {
            inFlight_.erase(it);
            return;
        }
    }
}

ProxyCheckOutcome ProxyHealth::checkOne(const ProxyEntry& entry, const std::string& password) {
    ProxyCheckOutcome outcome;
    outcome.host = entry.host;
    outcome.port = entry.port;
    outcome.user = entry.user;

    net::Socks5Options options;
    options.host = entry.host;
    options.port = entry.port;
    options.username = entry.user;
    options.password = password;
    // Bounded: a health check on an unreachable proxy must not hold a worker
    // for the default connect timeout, or a pool of dead entries starves the
    // scheduler. Bounded but not tiny: 4 s misjudged a slow-but-alive proxy.
    options.timeoutMs = 6000;

    const auto started = std::chrono::steady_clock::now();
    // The probe performs the TCP SOCKS5 handshake (so it also proves the proxy
    // is alive) and asks for a UDP ASSOCIATE. It reaches no further than
    // loopback, so it is harmless.
    const net::ProxyProbeResult probe = net::probeProxyUdp(options);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                             std::chrono::steady_clock::now() - started)
                             .count();
    outcome.latencyMs = static_cast<uint32_t>(elapsed < 0 ? 0 : elapsed);
    outcome.detail = probe.detail;

    switch (probe.capability) {
    case net::ProxyCapability::UdpCapable:
        // A granted association means the TCP handshake also succeeded.
        outcome.tcpOk = true;
        outcome.udpOk = true;
        break;
    case net::ProxyCapability::NoUdpAssociation:
    case net::ProxyCapability::UdpFiltered:
        // Alive but cannot carry the game. Capable=false, tcpOk=true: the
        // columns have to say "up but no confirmed UDP", not "down". A failed
        // public probe alone cannot prove Growtopia's own UDP port is blocked.
        outcome.tcpOk = true;
        outcome.udpOk = false;
        break;
    case net::ProxyCapability::AuthenticationFailed:
        // Down for our purposes. The socket answered, but a rejected credential
        // cannot carry one byte of a session: every login through it fails closed
        // with SOCKS5_FAILED. Reporting it as alive kept it in rotation (two
        // failures are what marks an entry down) while nothing could use it.
        outcome.tcpOk = false;
        outcome.udpOk = false;
        break;
    case net::ProxyCapability::Unreachable:
    case net::ProxyCapability::Unknown:
        outcome.tcpOk = false;
        outcome.udpOk = false;
        break;
    }

    // Only probe HTTP/Growtopia when the handshake got through: a dead proxy
    // cannot carry HTTP either, and probing would just add three timeouts to
    // every dead entry's check.
    if (outcome.tcpOk) {
        probeHttpAndGrowtopia(options, outcome);
    }
    return outcome;
}

void ProxyHealth::tick(ProxyPool& pool, TaskManager& tasks, uint64_t nowMs,
                       const PasswordLookup& passwords) {
    if (!enabled_) {
        return;
    }

    {
        std::lock_guard lock(mutex_);
        const uint64_t intervalMs = static_cast<uint64_t>(intervalSeconds_) * 1000ULL;
        if (lastSweepMs_ != 0 && nowMs >= lastSweepMs_ && nowMs - lastSweepMs_ < intervalMs) {
            return;
        }
    }

    // Snapshot outside the lock the check-in takes later; this is a copy of the
    // pool, so a concurrent import cannot invalidate it mid-loop.
    const std::vector<ProxyEntry> entries = pool.entries();

    uint32_t submitted = 0;
    for (const ProxyEntry& entry : entries) {
        {
            std::lock_guard lock(mutex_);
            if (inFlight_.size() >= maxConcurrent_) {
                break;
            }
        }
        if (inFlight(entry)) {
            continue;
        }

        const std::string password =
            entry.credentialKey.empty()
                ? std::string()
                : (passwords ? passwords(entry.credentialKey) : std::string());

        noteStarted(entry);
        const ProxyEntry captured = entry;
        // The pool pointer is captured by value (the object outlives the
        // worker: it is owned by the shared BotManager, which the task pool is
        // drained before destroying). `this` likewise: ProxyHealth lives on the
        // AppContext, which outlives the drain.
        ProxyPool* poolPtr = &pool;
        const core::Status scheduled = tasks.submit([this, poolPtr, captured, password] {
            const ProxyCheckOutcome outcome = checkOne(captured, password);
            poolPtr->recordCheck(outcome.host, outcome.port, outcome.user,
                                 outcome.tcpOk, outcome.udpOk,
                                 outcome.latencyMs, unixSecondsNow(), outcome.httpOk, outcome.gtOk);
            {
                std::lock_guard lock(mutex_);
                ++checksRun_;
            }
            noteFinished(captured);
        });
        if (!scheduled.isOk()) {
            noteFinished(entry);
            // The queue is saturated; try again next tick rather than spinning.
            LUM_WARN(kSubsystem, "could not schedule a proxy probe: %s",
                     scheduled.error().toString().c_str());
            break;
        }
        ++submitted;
    }

    {
        std::lock_guard lock(mutex_);
        // Only advance the sweep clock when at least one probe went out, so a
        // saturated queue retries next frame instead of waiting a whole
        // interval having checked nothing.
        if (submitted > 0) {
            lastSweepMs_ = nowMs;
            lastSweepUnix_ = unixSecondsNow();
        }
    }
}

} // namespace zephyr::bot
