#include "Network/Reactor.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#endif

namespace sylphie::net {

namespace {

#if defined(_WIN32)
constexpr int kPollUnavailable = -1;
constexpr short kPollReadable = POLLRDNORM;
constexpr short kPollWritable = POLLWRNORM;
constexpr short kPollHangup = 0;
constexpr short kPollInvalid = 0;
#else
constexpr short kPollReadable = POLLIN;
constexpr short kPollWritable = POLLOUT;
constexpr short kPollHangup = POLLHUP;
constexpr short kPollInvalid = POLLNVAL;
#endif

constexpr uint32_t kDefaultMaxEvents = 256;

} // namespace

Reactor::Reactor() {
#if defined(_WIN32)
    initializeNetworking();
    wakeEvent_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
#else
    if (::pipe(wakePipe_) != 0) {
        wakePipe_[0] = -1;
        wakePipe_[1] = -1;
    } else {
        int flags = ::fcntl(wakePipe_[0], F_GETFL, 0);
        ::fcntl(wakePipe_[0], F_SETFL, flags | O_NONBLOCK);
        flags = ::fcntl(wakePipe_[1], F_GETFL, 0);
        ::fcntl(wakePipe_[1], F_SETFL, flags | O_NONBLOCK);
    }
#endif
}

Reactor::~Reactor() {
#if defined(_WIN32)
    if (wakeEvent_ != nullptr) {
        ::CloseHandle(static_cast<HANDLE>(wakeEvent_));
    }
#else
    for (int& descriptor : wakePipe_) {
        if (descriptor >= 0) {
            ::close(descriptor);
            descriptor = -1;
        }
    }
#endif
}

Reactor::WatchId Reactor::watch(Socket* socket, IoCallback onReadable, IoCallback onWritable) {
    Watch entry;
    entry.id = nextWatchId_++;
    entry.socket = socket;
    entry.onReadable = std::move(onReadable);
    entry.onWritable = std::move(onWritable);
    const WatchId id = entry.id;
    {
        std::lock_guard lock(mutex_);
        watches_.push_back(std::move(entry));
    }
    return id;
}

void Reactor::update(WatchId id, IoCallback onReadable, IoCallback onWritable) {
    std::lock_guard lock(mutex_);
    for (auto& entry : watches_) {
        if (entry.id == id && !entry.cancelled) {
            entry.onReadable = std::move(onReadable);
            entry.onWritable = std::move(onWritable);
            return;
        }
    }
}

void Reactor::cancel(WatchId id) {
    {
        std::lock_guard lock(mutex_);
        for (auto& entry : watches_) {
            if (entry.id == id) {
                entry.cancelled = true;
                break;
            }
        }
        watches_.erase(std::remove_if(watches_.begin(), watches_.end(),
                                      [](const Watch& entry) { return entry.cancelled; }),
                      watches_.end());
    }
    wake();
}

void Reactor::cancelAll() {
    {
        std::lock_guard lock(mutex_);
        watches_.clear();
    }
    wake();
}

Reactor::TimerId Reactor::addTimer(uint32_t delayMs, uint32_t intervalMs, TimerCallback callback) {
    Timer entry;
    entry.id = nextTimerId_++;
    entry.intervalMs = intervalMs;
    entry.nextRun = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
    entry.callback = std::move(callback);
    const TimerId id = entry.id;
    {
        std::lock_guard lock(mutex_);
        timers_.push_back(std::move(entry));
    }
    wake();
    return id;
}

Reactor::TimerId Reactor::addNamedTimer(std::string_view name, uint32_t delayMs, uint32_t intervalMs,
                                        TimerCallback callback) {
    Timer entry;
    entry.id = nextTimerId_++;
    entry.name = std::string(name);
    entry.intervalMs = intervalMs;
    entry.nextRun = std::chrono::steady_clock::now() + std::chrono::milliseconds(delayMs);
    entry.callback = std::move(callback);
    const TimerId id = entry.id;
    {
        std::lock_guard lock(mutex_);
        timers_.push_back(std::move(entry));
    }
    wake();
    return id;
}

void Reactor::cancelTimer(TimerId id) {
    {
        std::lock_guard lock(mutex_);
        for (auto& entry : timers_) {
            if (entry.id == id) {
                entry.cancelled = true;
                break;
            }
        }
        timers_.erase(std::remove_if(timers_.begin(), timers_.end(),
                                     [](const Timer& entry) { return entry.cancelled; }),
                      timers_.end());
    }
    wake();
}

void Reactor::cancelTimersWithPrefix(std::string_view prefix) {
    {
        std::lock_guard lock(mutex_);
        timers_.erase(std::remove_if(timers_.begin(), timers_.end(),
                                     [prefix](const Timer& entry) {
                                         return entry.name.rfind(prefix, 0) == 0;
                                     }),
                      timers_.end());
    }
    wake();
}

void Reactor::wake() {
#if defined(_WIN32)
    if (wakeEvent_ != nullptr) {
        ::SetEvent(static_cast<HANDLE>(wakeEvent_));
    }
#else
    if (wakePipe_[1] >= 0) {
        const char token = 'w';
        const auto ignored = ::write(wakePipe_[1], &token, 1);
        static_cast<void>(ignored);
    }
#endif
}

void Reactor::fireTimers() {
    std::vector<TimerCallback> due;
    {
        std::lock_guard lock(mutex_);
        const auto now = std::chrono::steady_clock::now();
        for (auto& entry : timers_) {
            if (entry.nextRun > now) {
                continue;
            }
            if (entry.intervalMs > 0) {
                entry.nextRun = now + std::chrono::milliseconds(entry.intervalMs);
            } else {
                entry.cancelled = true;
            }
            due.push_back(entry.callback);
        }
        timers_.erase(std::remove_if(timers_.begin(), timers_.end(),
                                     [](const Timer& entry) { return entry.cancelled; }),
                      timers_.end());
    }
    for (auto& callback : due) {
        if (!callback) {
            continue;
        }
        try {
            callback();
        } catch (const std::exception&) {
            // A throwing timer must never take the reactor down.
        } catch (...) {
        }
    }
}

bool Reactor::wakePipeReadPending() {
#if defined(_WIN32)
    if (wakeEvent_ == nullptr) {
        return false;
    }
    return ::WaitForSingleObject(static_cast<HANDLE>(wakeEvent_), 0) == WAIT_OBJECT_0;
#else
    if (wakePipe_[0] < 0) {
        return false;
    }
    char probe = 0;
    const ssize_t result = ::read(wakePipe_[0], &probe, 1);
    return result > 0;
#endif
}

void Reactor::drainWake() {
#if defined(_WIN32)
    if (wakeEvent_ != nullptr) {
        ::ResetEvent(static_cast<HANDLE>(wakeEvent_));
    }
#else
    if (wakePipe_[0] < 0) {
        return;
    }
    char scratch[64] = {};
    while (::read(wakePipe_[0], scratch, sizeof(scratch)) > 0) {
    }
#endif
}

bool Reactor::poll(uint32_t timeoutMs) {
    if (stopping_.load()) {
        return false;
    }

    // Snapshot the watch table so handlers may add or cancel watches safely.
    std::vector<Watch> snapshot;
    {
        std::lock_guard lock(mutex_);
        snapshot = watches_;
    }
    if (snapshot.size() > kDefaultMaxEvents) {
        snapshot.resize(kDefaultMaxEvents);
    }

#if defined(_WIN32)
    std::vector<WSAPOLLFD> descriptors;
    descriptors.reserve(snapshot.size() + 1);
    for (const auto& entry : snapshot) {
        WSAPOLLFD descriptor{};
        descriptor.fd = static_cast<SOCKET>(entry.socket->nativeHandle());
        descriptor.events = 0;
        if (entry.onReadable) {
            descriptor.events |= POLLRDNORM;
        }
        if (entry.onWritable) {
            descriptor.events |= POLLWRNORM;
        }
        descriptors.push_back(descriptor);
    }
    int ready = 0;
    if (descriptors.empty()) {
        if (wakeEvent_ != nullptr) {
            const DWORD wait = ::WaitForSingleObject(static_cast<HANDLE>(wakeEvent_), timeoutMs);
            if (wait == WAIT_OBJECT_0) {
                ::ResetEvent(static_cast<HANDLE>(wakeEvent_));
            }
        } else {
            ::Sleep(timeoutMs);
        }
    } else {
        ready = ::WSAPoll(descriptors.data(), static_cast<ULONG>(descriptors.size()),
                          wakeEvent_ == nullptr ? static_cast<int>(timeoutMs) : 10);
    }
    if (ready == kPollUnavailable) {
        return !stopping_.load();
    }
    if (ready > 0) {
        const size_t watchCount = snapshot.size();
        for (size_t i = 0; i < watchCount && i < descriptors.size(); ++i) {
            const short revents = descriptors[i].revents;
            if (revents == 0) {
                continue;
            }
            const Watch& entry = snapshot[i];
            // Revalidate: the handler may have cancelled itself.
            {
                std::lock_guard lock(mutex_);
                const bool stillWatched = std::any_of(watches_.begin(), watches_.end(),
                                                      [&entry](const Watch& candidate) {
                                                          return candidate.id == entry.id &&
                                                                 !candidate.cancelled;
                                                      });
                if (!stillWatched) {
                    continue;
                }
            }
            if ((revents & (POLLERR | POLLHUP | POLLNVAL)) != 0) {
                if (entry.onWritable) {
                    entry.onWritable(*entry.socket);
                }
                continue;
            }
            if ((revents & kPollWritable) != 0 && entry.onWritable) {
                entry.onWritable(*entry.socket);
            }
            if ((revents & kPollReadable) != 0 && entry.onReadable) {
                entry.onReadable(*entry.socket);
            }
        }
    }
    if (wakeEvent_ != nullptr &&
        ::WaitForSingleObject(static_cast<HANDLE>(wakeEvent_), 0) == WAIT_OBJECT_0) {
        ::ResetEvent(static_cast<HANDLE>(wakeEvent_));
    }
#else
    std::vector<pollfd> descriptors;
    descriptors.reserve(snapshot.size() + 1);
    for (const auto& entry : snapshot) {
        pollfd descriptor{};
        descriptor.fd = entry.socket->nativeHandle();
        descriptor.events = 0;
        if (entry.onReadable) {
            descriptor.events |= POLLIN;
        }
        if (entry.onWritable) {
            descriptor.events |= POLLOUT;
        }
        descriptors.push_back(descriptor);
    }
    pollfd wakeDescriptor{};
    if (wakePipe_[0] >= 0) {
        wakeDescriptor.fd = wakePipe_[0];
        wakeDescriptor.events = POLLIN;
        descriptors.push_back(wakeDescriptor);
    }

    const int ready = ::poll(descriptors.data(), static_cast<nfds_t>(descriptors.size()),
                             static_cast<int>(timeoutMs));
    if (ready < 0) {
        if (errno == EINTR) {
            fireTimers();
            iterations_.fetch_add(1);
            return !stopping_.load();
        }
        return !stopping_.load();
    }
    if (ready > 0) {
        const size_t watchCount = snapshot.size();
        for (size_t i = 0; i < watchCount && i < descriptors.size(); ++i) {
            const short revents = descriptors[i].revents;
            if (revents == 0) {
                continue;
            }
            const Watch& entry = snapshot[i];
            {
                std::lock_guard lock(mutex_);
                const bool stillWatched = std::any_of(watches_.begin(), watches_.end(),
                                                      [&entry](const Watch& candidate) {
                                                          return candidate.id == entry.id &&
                                                                 !candidate.cancelled;
                                                      });
                if (!stillWatched) {
                    continue;
                }
            }
        if ((revents & kPollWritable) != 0 && entry.onWritable) {
                entry.onWritable(*entry.socket);
            }
        if ((revents & (kPollReadable | kPollHangup | POLLERR | kPollInvalid)) != 0 && entry.onReadable) {
                entry.onReadable(*entry.socket);
            }
        }
    }
#endif

    if (wakePipeReadPending()) {
        drainWake();
    }
    fireTimers();
    iterations_.fetch_add(1);
    return !stopping_.load();
}

void Reactor::run() {
    if (running_.exchange(true)) {
        return;
    }
    threadId_ = std::this_thread::get_id();

    // A stop() that lands between the owner spawning this thread and the first
    // loop iteration must not be lost. Clearing the flag here unconditionally
    // used to leave the loop spinning forever, which deadlocked the join() in
    // the caller's stop().
    const uint64_t myGeneration = startGeneration_.fetch_add(1) + 1;
    if (stopGeneration_.load() > myGeneration) {
        stopping_.store(true);
    }

    while (!stopping_.load()) {
        if (!poll(50)) {
            break;
        }
    }
    running_.store(false);
    // Consume the pending stop so a later run() starts from a clean state.
    stopGeneration_.store(myGeneration);
    std::lock_guard lock(mutex_);
    watches_.clear();
    timers_.clear();
}

void Reactor::stop() {
    stopGeneration_.fetch_add(1);
    stopping_.store(true);
    wake();
}

size_t Reactor::watchCount() const {
    std::lock_guard lock(mutex_);
    return watches_.size();
}

size_t Reactor::timerCount() const {
    std::lock_guard lock(mutex_);
    return timers_.size();
}

} // namespace sylphie::net
