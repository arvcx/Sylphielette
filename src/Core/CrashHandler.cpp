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

#include <Windows.h>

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


std::string g_reportPath;  // composed once, in install() on POSIX




/// The Windows fault path. There is no signal() equivalent that covers an access
/// violation, so the report is written from an unhandled-exception filter, which
/// still runs C++-free formatted I/O: the process is not unwinding yet, but it
/// has no guarantees left either, so nothing here allocates, logs or throws.
///
/// The address is reported twice: absolute, and relative to the module base. The
/// relative form is what llvm-symbolizer wants for a Debug PDB, and it survives
/// the loader relocating the image.
LONG WINAPI handleUnhandledException(EXCEPTION_POINTERS* info) {
    if (g_reporting.test_and_set()) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const EXCEPTION_RECORD* record = info != nullptr ? info->ExceptionRecord : nullptr;
    if (record != nullptr) {
        const auto address = reinterpret_cast<uintptr_t>(record->ExceptionAddress);
        const auto base = reinterpret_cast<uintptr_t>(::GetModuleHandleW(nullptr));
        char path[kPathLimit];
        const int written =
            std::snprintf(path, sizeof(path), "%s\\sylphie-crash-%d.txt",
                          g_directory.empty() ? "." : g_directory.c_str(),
                          static_cast<int>(::GetCurrentProcessId()));
        if (written > 0 && static_cast<size_t>(written) < sizeof(path)) {
            if (std::FILE* file = std::fopen(path, "wb")) {
                std::fprintf(file,
                             "%s fatal exception\nversion %s\nexception 0x%08lX at 0x%llX "
                             "(module +0x%llX)\n",
                             SYLPHIE_DISPLAY_NAME, SYLPHIE_VERSION_STRING,
                             static_cast<unsigned long>(record->ExceptionCode),
                             static_cast<unsigned long long>(address),
                             static_cast<unsigned long long>(address - base));
                std::fclose(file);
            }
            g_reportPath = path;
        }
    }
    // Let the platform's own reporting run as well: it is what produces the
    // crash entry in the Windows event log and any local dump.
    return EXCEPTION_CONTINUE_SEARCH;
}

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

    ::SetUnhandledExceptionFilter(&handleUnhandledException);
}

void CrashHandler::uninstall() {
    std::set_terminate(nullptr);
    ::SetUnhandledExceptionFilter(nullptr);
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
