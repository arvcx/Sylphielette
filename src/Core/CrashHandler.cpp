#include "Core/CrashHandler.hpp"

#include <atomic>
#include <exception>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

#include "Core/Logger.hpp"
#include "Core/Version.hpp"

#if !defined(_WIN32)
#include <execinfo.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace sylphie::core {

namespace {

constexpr const char* kSubsystem = "core.crash";
constexpr int kMaxFrames = 32;
constexpr size_t kStackTextLimit = 8192;
constexpr size_t kPathLimit = 512;

std::atomic<bool> g_installed{false};
/// Guards against a fault inside the fault handler, which would otherwise recurse
/// until the stack ran out and the report would be lost.
std::atomic_flag g_reporting = ATOMIC_FLAG_INIT;
std::string g_directory;


#if !defined(_WIN32)
/// Pre-rendered so the signal handler never calls backtrace() or snprintf().
char g_stackText[kStackTextLimit];
size_t g_stackTextLength = 0;
#endif
std::string g_reportPath;  // composed once, in install() on POSIX

#if !defined(_WIN32)
bool writeAll(int fd, const char* data, size_t length) {
    size_t written = 0;
    while (written < length) {
        const ssize_t chunk = ::write(fd, data + written, length - written);
        if (chunk <= 0) {
            return false;
        }
        written += static_cast<size_t>(chunk);
    }
    return true;
}
#endif

#if !defined(_WIN32)
const char* signalName(int number) noexcept {
    switch (number) {
    case SIGSEGV:
        return "SIGSEGV (invalid memory reference)";
#if defined(SIGBUS)
    case SIGBUS:
        return "SIGBUS (bus error)";
#endif
    case SIGFPE:
        return "SIGFPE (arithmetic fault)";
    case SIGILL:
        return "SIGILL (illegal instruction)";
    case SIGABRT:
        return "SIGABRT (abort)";
    default:
        return "unknown signal";
    }
}
#endif

#if !defined(_WIN32)

void renderSignalName(int number, char* buffer, size_t size) {
    const char* name = signalName(number);
    size_t i = 0;
    while (name[i] != '\0' && i + 1 < size) {
        buffer[i] = name[i];
        ++i;
    }
    buffer[i] = '\0';
}

void captureStackTrace() {
    void* frames[kMaxFrames];
    const int count = backtrace(frames, kMaxFrames);
    char** symbols = backtrace_symbols(frames, count);
    if (symbols == nullptr) {
        g_stackTextLength = 0;
        return;
    }

    size_t used = 0;
    for (int i = 0; i < count && used + 1 < kStackTextLimit; ++i) {
        const int written = std::snprintf(g_stackText + used, kStackTextLimit - used, "#%-2d %s\n", i,
                                          symbols[i] != nullptr ? symbols[i] : "?");
        if (written <= 0) {
            break;
        }
        used += static_cast<size_t>(written);
    }
    g_stackTextLength = used;
    // The strings were allocated before the fault; freeing them here is safe
    // because this runs before the handler is installed for the signal.
    std::free(symbols);
}

extern "C" void handleFatalSignal(int number) {
    if (g_reporting.test_and_set()) {
        // Already reporting: get out of the way and let the default action run.
        std::signal(number, SIG_DFL);
        std::raise(number);
        return;
    }

    captureStackTrace();

    int fd = ::open(g_reportPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) {
        // No report file: fall back to the standard streams, which are
        // async-signal-safe.
        static const char prefix[] = "sylphie: fatal signal\n";
        static_cast<void>(writeAll(2, prefix, sizeof(prefix) - 1));
        char rendered[64];
        renderSignalName(number, rendered, sizeof(rendered));
        static_cast<void>(writeAll(2, rendered, std::strlen(rendered)));
        static_cast<void>(writeAll(2, "\n", 1));
        if (g_stackTextLength > 0) {
            static_cast<void>(writeAll(2, g_stackText, g_stackTextLength));
        }
    } else {
        // Three substitutions: the display name, the version, the signal number.
        char header[256];
        const int written = std::snprintf(header, sizeof(header),
                                          "%s fatal signal\nversion %s\nsignal %d: ",
                                          SYLPHIE_DISPLAY_NAME, SYLPHIE_VERSION_STRING, number);
        if (written > 0) {
            static_cast<void>(writeAll(fd, header, static_cast<size_t>(written)));
        }
        char rendered[64];
        renderSignalName(number, rendered, sizeof(rendered));
        static_cast<void>(writeAll(fd, rendered, std::strlen(rendered)));
        // sizeof - 1, so the length can never drift from the literal again.
        static constexpr char kStackHeader[] = "\n\nstack:\n";
        static_assert(sizeof(kStackHeader) - 1 == 9, "stack header length changed");
        static_cast<void>(writeAll(fd, kStackHeader, sizeof(kStackHeader) - 1));
        if (g_stackTextLength > 0) {
            static_cast<void>(writeAll(fd, g_stackText, g_stackTextLength));
        }
        static_cast<void>(::close(fd));
    }

    // Re-raise with the default disposition so the exit status and any core dump
    // reflect the real fault rather than a silent exit.
    std::signal(number, SIG_DFL);
    std::raise(number);
}

#endif // !_WIN32

void handleTerminate() {
    // An escaping exception means a bug: report it in full, because the process
    // is about to die and this is the last chance to say why.
    std::string what = "unknown";
    try {
        std::rethrow_exception(std::current_exception());
    } catch (const std::exception& error) {
        what = error.what();
    } catch (...) {
        what = "non-standard exception";
    }
    LUM_FATAL(kSubsystem, "terminating: %s", what.c_str());
    // Logger::flush() is void; if the file sink fails the report on disk is
    // already gone, so fall back to stderr rather than exiting silently.
    Logger::instance().flush();
    static_cast<void>(std::fputs("sylphie: terminating after an unhandled exception\n",
                                 stderr));
    std::abort();
}

} // namespace

void CrashHandler::install(std::string reportDirectory) {
    if (g_installed.exchange(true)) {
        return;
    }
    g_directory = std::move(reportDirectory);

    std::set_terminate(&handleTerminate);

#if !defined(_WIN32)
    // Formatting happens up front: the signal handler may only use write(2).
    const std::string base = g_directory.empty() ? std::string(".") : g_directory;
    char path[kPathLimit];
    const int written = std::snprintf(path, sizeof(path), "%s/sylphie-crash-%d.txt", base.c_str(),
                                     static_cast<int>(::getpid()));
    if (written > 0 && static_cast<size_t>(written) < sizeof(path)) {
        g_reportPath.assign(path, static_cast<size_t>(written));
    } else {
        g_reportPath.clear();
    }

    // Warm the unwinder now: backtrace() initialises internal state on first
    // use, and doing that inside the handler is exactly the malloc call the
    // handler must not make.
    captureStackTrace();

    std::vector<int> signals{SIGSEGV, SIGFPE, SIGILL, SIGABRT};
#if defined(SIGBUS)
    signals.push_back(SIGBUS);
#endif
    for (const int number : signals) {
        std::signal(number, handleFatalSignal);
    }
    // A write to a closed socket must surface as an error return, not a signal
    // that would otherwise take the process down mid-write.
    std::signal(SIGPIPE, SIG_IGN);
#endif
}

void CrashHandler::uninstall() {
#if !defined(_WIN32)
    std::vector<int> signals{SIGSEGV, SIGFPE, SIGILL, SIGABRT};
#if defined(SIGBUS)
    signals.push_back(SIGBUS);
#endif
    for (const int number : signals) {
        std::signal(number, SIG_DFL);
    }
#endif
    std::set_terminate(nullptr);
    g_installed = false;
    // With no handler installed there is no report path to report.
    g_reportPath.clear();
    g_directory.clear();
}

std::string CrashHandler::lastReportPath() {
    // The report is only meaningful once a crash has happened; before that the
    // composed path is just a name that does not exist yet.
    return g_reportPath;
}

} // namespace sylphie::core
