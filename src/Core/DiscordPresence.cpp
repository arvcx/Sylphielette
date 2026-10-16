#include "Core/DiscordPresence.hpp"

#include "Core/Json.hpp"
#include "Core/Logger.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <random>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace sylphie::core {

namespace {

constexpr const char* kSubsystem = "discord";

/// Discord sends its own heartbeat interval in the handshake reply, but never
/// faster than this. A hostile or broken value below it would turn a cosmetic
/// feature into a busy loop.
constexpr int64_t kMinHeartbeatMs = 15000;

/// How long to wait before looking for Discord again after it was not there.
/// Discord is often started *after* the app, so this has to be patient enough to
/// pick it up without polling continuously.
constexpr auto kReconnectInterval = std::chrono::seconds(15);

/// How long a single frame read may block before we assume the pipe is dead.
/// Without this the worker could sit in a blocking read forever if Discord hangs
/// without closing the pipe.
constexpr auto kFrameReadTimeout = std::chrono::seconds(10);

/// Discord truncates and ignores overlong text, but sending the full string is
/// wasted bytes and makes the payload look wrong in logs.
constexpr size_t kMaxTextLength = 128;

std::string makeNonce() {
    static std::mt19937_64 engine(std::random_device{}());
    static std::atomic<uint64_t> counter{0};
    const uint64_t value = engine() ^ (counter.fetch_add(1) + 1);
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out(16, '0');
    uint64_t remaining = value;
    for (size_t i = 16; i > 0; --i) {
        out[i - 1] = kDigits[remaining & 0xF];
        remaining >>= 4;
    }
    return out;
}

std::string clampText(std::string value) {
    if (value.size() <= kMaxTextLength) {
        return value;
    }
    return value.substr(0, kMaxTextLength);
}

#if defined(_WIN32)

/// A framed connection to one of Discord's local pipes.
///
/// Windows pipes are not message-mode here, so a frame can be split across any
/// number of reads. Every read therefore loops until it has the exact byte count
/// it asked for, and every transfer uses overlapped I/O with a deadline so a
/// wedged Discord client cannot park the worker forever.
class IpcPipe {
public:
    IpcPipe() = default;
    ~IpcPipe() { close(); }
    IpcPipe(const IpcPipe&) = delete;
    IpcPipe& operator=(const IpcPipe&) = delete;

    /// Tries every pipe Discord is known to use. Discord normally publishes
    /// discord-ipc-0; the others are older versions, and probing all ten is what
    /// every client does because nothing advertises which one is live.
    bool open() {
        close();
        for (int i = 0; i < 10; ++i) {
            const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
            HANDLE handle = ::CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                          OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (handle != INVALID_HANDLE_VALUE) {
                handle_ = handle;
                return true;
            }
        }
        return false;
    }

    void close() {
        if (handle_ != INVALID_HANDLE_VALUE) {
            ::CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }

    [[nodiscard]] bool valid() const { return handle_ != INVALID_HANDLE_VALUE; }

    bool writeFrame(uint32_t opcode, const std::string& payload) {
        std::string frame;
        frame.resize(8);
        const auto length = static_cast<uint32_t>(payload.size());
        std::memcpy(frame.data(), &opcode, sizeof(opcode));
        std::memcpy(frame.data() + 4, &length, sizeof(length));
        frame.append(payload);
        return transfer(frame.data(), frame.size(), true);
    }

    /// Reads one frame. `deadline` is an absolute time budget, because two
    /// transfers share one budget and each would otherwise get a full timeout.
    bool readFrame(uint32_t& opcode, std::string& payload,
                   std::chrono::steady_clock::time_point deadline) {
        char header[8] = {};
        if (!transfer(header, sizeof(header), false, deadline)) {
            return false;
        }
        uint32_t receivedOpcode = 0;
        uint32_t length = 0;
        std::memcpy(&receivedOpcode, header, sizeof(receivedOpcode));
        std::memcpy(&length, header + 4, sizeof(length));

        // Discord has never sent a frame anywhere near this size. The check is
        // here so a corrupt or spoofed length cannot make us allocate wildly.
        constexpr uint32_t kMaxFrameBytes = 1024u * 1024u;
        if (length > kMaxFrameBytes) {
            return false;
        }

        payload.assign(length, '\0');
        if (length > 0 && !transfer(payload.data(), payload.size(), false, deadline)) {
            return false;
        }
        opcode = receivedOpcode;
        return true;
    }

private:
    /// One overlapped transfer, looping over short reads and writes.
    bool transfer(void* data, size_t count, bool writing,
                  std::chrono::steady_clock::time_point deadline =
                      std::chrono::steady_clock::time_point::max()) {
        auto* bytes = static_cast<char*>(data);
        size_t offset = 0;
        while (offset < count) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                return false;
            }
            const auto remainingMs =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();

            OVERLAPPED overlapped = {};
            overlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (overlapped.hEvent == nullptr) {
                return false;
            }

            DWORD moved = 0;
            const auto slice = static_cast<DWORD>(count - offset);
            const BOOL ok = writing
                                ? ::WriteFile(handle_, bytes + offset, slice, &moved, &overlapped)
                                : ::ReadFile(handle_, bytes + offset, slice, &moved, &overlapped);

            bool good = false;
            if (ok) {
                // Completed inline: for a pipe this means the whole slice moved.
                good = moved > 0;
            } else if (::GetLastError() == ERROR_IO_PENDING) {
                const DWORD wait = static_cast<DWORD>(std::min<int64_t>(remainingMs, 60000));
                if (::WaitForSingleObject(overlapped.hEvent, wait) == WAIT_OBJECT_0 &&
                    ::GetOverlappedResult(handle_, &overlapped, &moved, FALSE)) {
                    good = moved > 0;
                }
            }
            ::CloseHandle(overlapped.hEvent);

            if (!good) {
                return false;
            }
            offset += moved;
        }
        return true;
    }

    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

constexpr uint32_t kOpHandshake = 0;
constexpr uint32_t kOpFrame = 1;
constexpr uint32_t kOpClose = 2;
constexpr uint32_t kOpPing = 3;
constexpr uint32_t kOpPong = 4;

#endif // _WIN32

/// Builds the SET_ACTIVITY payload from an activity description.
///
/// Uses JsonValue rather than string concatenation: every one of these fields
/// comes from a bot name or a world name, which are user-controlled strings, and
/// hand-rolled JSON is how a quote in a world name becomes an invalid frame.
std::string buildActivityPayload(const PresenceActivity& activity, uint32_t pid) {
    JsonValue presence = JsonValue::object();
    if (!activity.largeImageKey.empty()) {
        presence.set("large_image", activity.largeImageKey);
    }
    if (!activity.largeImageText.empty()) {
        presence.set("large_text", clampText(activity.largeImageText));
    }
    if (!activity.details.empty()) {
        presence.set("details", clampText(activity.details));
    }
    if (!activity.state.empty()) {
        presence.set("state", clampText(activity.state));
    }
    // Discord ignores party size unless party_id is present.
    if (activity.partyMax > 0) {
        presence.set("party_id", "sylphie");
        presence.set("party_size", std::to_string(activity.partyCurrent) + "/" +
                                       std::to_string(activity.partyMax));
    }
    if (!activity.buttonLabel.empty() && !activity.buttonUrl.empty()) {
        JsonValue button = JsonValue::object();
        button.set("label", clampText(activity.buttonLabel));
        button.set("url", activity.buttonUrl);
        presence.set("buttons", JsonValue::array({button}));
    }

    JsonValue args = JsonValue::object();
    // pid is not cosmetic: Discord ties the presence to the process and clears
    // it when that process exits, which is our crash-safety story.
    args.set("pid", static_cast<int64_t>(pid));
    args.set("activity", presence);

    JsonValue root = JsonValue::object();
    root.set("cmd", "SET_ACTIVITY");
    root.set("args", args);
    root.set("nonce", makeNonce());
    return root.dump(0);
}

} // namespace

DiscordPresence::~DiscordPresence() { stop(); }

void DiscordPresence::start(std::string appId) {
    {
        std::lock_guard lock(mutex_);
        if (running_) {
            return;
        }
        if (appId.empty()) {
            // Not an error and not worth a warning: the id belongs to the owner's
            // Discord application, so most builds simply do not have one yet.
            LUM_INFO(kSubsystem, "no discord application id configured; rich presence is off");
            return;
        }
        running_ = true;
        stopRequested_ = false;
        dirty_ = false;
        hasSent_ = false;
    }
    worker_ = std::thread(&DiscordPresence::run, this, std::move(appId));
}

void DiscordPresence::stop() {
    {
        std::lock_guard lock(mutex_);
        if (!running_) {
            return;
        }
        stopRequested_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard lock(mutex_);
    running_ = false;
    connected_.store(false);
}

void DiscordPresence::setEnabled(bool enabled) {
    {
        std::lock_guard lock(mutex_);
        if (enabled_ == enabled) {
            return;
        }
        enabled_ = enabled;
        // Re-sending on the next tick is what makes disabling actually clear the
        // presence: an empty activity tells Discord to stop showing anything.
        dirty_ = true;
    }
    cv_.notify_all();
}

bool DiscordPresence::enabled() const {
    std::lock_guard lock(mutex_);
    return enabled_;
}

void DiscordPresence::setActivity(const PresenceActivity& activity) {
    {
        std::lock_guard lock(mutex_);
        if (!running_ || !enabled_) {
            return;
        }
        if (hasSent_ && activity == pending_) {
            return; // nothing changed, so send nothing
        }
        pending_ = activity;
        dirty_ = true;
    }
    cv_.notify_all();
}

bool DiscordPresence::connected() const { return connected_.load(); }

std::string DiscordPresence::lastError() const {
    std::lock_guard lock(mutex_);
    return lastError_;
}

void DiscordPresence::run(std::string appId) {
#if defined(_WIN32)
    const auto pid = static_cast<uint32_t>(::GetCurrentProcessId());
    IpcPipe pipe;
    auto heartbeat = std::chrono::milliseconds(kMinHeartbeatMs);
    auto nextPing = std::chrono::steady_clock::now();
    auto nextConnectAttempt = std::chrono::steady_clock::time_point::min();

    // Waits for either work to do or the moment the next frame read must start.
    const auto waitForWork = [&]() {
        std::unique_lock lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(500),
                     [&] { return stopRequested_ || dirty_; });
        return !stopRequested_;
    };

    while (true) {
        if (!waitForWork()) {
            break;
        }

        // Reconnect only when needed, and never in a tight loop: Discord simply
        // is not running for most launches, and that is normal, not an error.
        if (!pipe.valid()) {
            const auto now = std::chrono::steady_clock::now();
            if (now < nextConnectAttempt) {
                // Nothing can be sent while the pipe is down, so a pending
                // activity must not wake this loop: `dirty_` is set on every
                // frame by setActivity (the "nothing changed" early-out needs
                // hasSent_, which only a successful send sets), so it stays
                // true for the whole outage and waitForWork() would return
                // immediately. That is a spin at one full core, every launch,
                // for every user who does not run Discord. Sleep out the
                // back-off instead; a fresh activity is picked up by the
                // reconnected send path, which forces dirty_ at connect time.
                std::unique_lock lock(mutex_);
                cv_.wait_until(lock, nextConnectAttempt, [&] { return stopRequested_; });
                continue;
            }
            nextConnectAttempt = now + kReconnectInterval;
            if (!pipe.open()) {
                std::lock_guard lock(mutex_);
                if (lastError_ != "discord client not found") {
                    lastError_ = "discord client not found";
                }
                connected_.store(false);
                continue;
            }

            JsonValue handshake = JsonValue::object();
            handshake.set("v", static_cast<int64_t>(1));
            handshake.set("client_id", appId);
            if (!pipe.writeFrame(kOpHandshake, handshake.dump(0))) {
                pipe.close();
                continue;
            }

            uint32_t opcode = 0;
            std::string payload;
            if (!pipe.readFrame(opcode, payload, std::chrono::steady_clock::now() + kFrameReadTimeout) ||
                opcode != kOpFrame) {
                // Discord answers an unregistered application id with CLOSE
                // rather than READY, which lands here. That is a configuration
                // problem, not a crash, so it is reported once and retried.
                std::lock_guard lock(mutex_);
                lastError_ = opcode == kOpClose
                                 ? "discord refused the application id"
                                 : "discord did not answer the handshake";
                LUM_INFO(kSubsystem, "%s", lastError_.c_str());
                pipe.close();
                continue;
            }

            // Discord dictates the heartbeat cadence, so honour it â€” but never go
            // below our floor.
            int64_t interval = 0;
            if (const auto parsed = JsonValue::parse(payload); parsed.hasValue()) {
                interval = parsed.value().getInt("heartbeat_interval", 0);
            }
            heartbeat = std::chrono::milliseconds(std::max<int64_t>(interval, kMinHeartbeatMs));

            connected_.store(true);
            nextPing = std::chrono::steady_clock::now() + heartbeat;
            {
                std::lock_guard lock(mutex_);
                lastError_.clear();
                dirty_ = true; // send the activity as soon as we are up
            }
            LUM_DEBUG(kSubsystem, "connected to discord (heartbeat %lld ms)",
                      static_cast<long long>(interval));
        }

        // Anything queued by setActivity/setEnabled.
        PresenceActivity activity;
        bool send = false;
        {
            std::lock_guard lock(mutex_);
            if (dirty_ && enabled_) {
                activity = pending_;
                send = true;
                dirty_ = false;
                sent_ = pending_;
                hasSent_ = true;
            } else if (dirty_) {
                // Disabled: clear the presence rather than leave it frozen.
                activity = PresenceActivity{};
                send = true;
                dirty_ = false;
            }
        }

        const auto now = std::chrono::steady_clock::now();
        bool pinged = false;
        if (now >= nextPing) {
            nextPing = now + heartbeat;
            pinged = true;
        }
        // Nothing to say and nothing due: go back to waiting rather than spinning.
        if (!send && !pinged) {
            continue;
        }

        if (send) {
            // When presence was switched off, `activity` is empty on purpose:
            // an empty activity is how Discord is told to stop showing anything.
            const std::string payload = buildActivityPayload(activity, pid);
            if (!pipe.writeFrame(kOpFrame, payload)) {
                pipe.close();
                continue;
            }
            LUM_DEBUG(kSubsystem, "discord: activity sent");
        }
        if (pinged && !pipe.writeFrame(kOpPing, {})) {
            pipe.close();
            continue;
        }

        // After sending we must consume the reply. Leaving it in the pipe would
        // eventually fill the buffer and block Discord's own writes, which looks
        // like presence randomly dying much later.
        uint32_t opcode = 0;
        std::string payload;
        const auto budget = std::min(nextPing + std::chrono::seconds(2),
                                     std::chrono::steady_clock::now() + kFrameReadTimeout);
        if (!pipe.readFrame(opcode, payload, budget)) {
            pipe.close();
            continue;
        }
        if (opcode != kOpFrame) {
            continue;
        }
        const auto parsed = JsonValue::parse(payload);
        if (!parsed.hasValue()) {
            continue;
        }
        // Discord answers every command with an event. "ERROR" names a problem
        // worth surfacing (a missing asset key, a bad field); a null evt is
        // success.
        const std::string event = parsed.value().getString("evt", {});
        if (event == "ERROR") {
            const JsonValue& data = parsed.value()["data"];
            std::lock_guard lock(mutex_);
            lastError_ = data.getString("message", "discord rejected the activity");
            LUM_DEBUG(kSubsystem, "discord rejected the activity: %s", lastError_.c_str());
        }
    }

    // Best effort: tell Discord we are done. Closing the pipe clears the
    // presence regardless, so a failure here changes nothing.
    if (pipe.valid()) {
        static_cast<void>(pipe.writeFrame(kOpClose, {}));
        pipe.close();
    }
    connected_.store(false);
#else
    // Non-Windows builds carry the interface so callers need no #ifdef, but
    // Discord's IPC pipe is a Windows named pipe and has no equivalent here.
    // Wait on the stop flag only: there is nothing to send, so a pending
    // activity must not release this loop (see the comment in the Windows path).
    static_cast<void>(appId);
    std::unique_lock lock(mutex_);
    cv_.wait(lock, [&] { return stopRequested_; });
#endif
}

} // namespace sylphie::core

