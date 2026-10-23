#pragma once

// Last-resort crash reporting.
//
// The rule this file exists to protect: a crash is never normal control flow.
// Everything that can fail returns a Status. This handler is the safety net for
// the cases that should not happen -- a genuine bug, a stack overflow, a bad
// allocation from a third party.
//
// Two layers:
//
//   * std::set_terminate catches an escaping C++ exception, which is a normal
//     place to run C++ code and to format a message.
//   * A POSIX signal handler for SIGSEGV, SIGBUS, SIGFPE, SIGILL and SIGABRT.
//     Inside a signal handler only async-signal-safe calls are legal, so it
//     writes the report with write(2) and pre-formatted stack traces captured
//     before the fault. It then restores the default disposition and re-raises,
//     so the process still dies from the right signal and a core dump is still
//     produced.
//   * On Windows, an unhandled-exception filter, which is where an access
//     violation arrives on that platform. It records the exception code and the
//     faulting address, then hands the fault to the platform's own reporting so
//     the event log and any local dump are still produced.
//
// The handler deliberately does not try to keep running, unwind, or repair
// state. After SIGSEGV the process has no guarantees left, and pretending
// otherwise is how a small bug becomes a corrupted install.

#include <string>

namespace sylphie::core {

class CrashHandler {
public:
    /// Installs the terminate hook and the POSIX signal handlers. Safe to call
    /// once per process; later calls are ignored.
    ///
    /// \param reportDirectory directory the crash report is written to. Must
    ///        already exist, and must be writable by the user.
    static void install(std::string reportDirectory);

    /// Restores the default dispositions. Used by tests, and by the report
    /// writer so it does not re-enter itself.
    static void uninstall();

    /// Path the crash report is written to, or an empty string when no
    /// directory was configured. The file only exists after a crash.
    [[nodiscard]] static std::string lastReportPath();
};

} // namespace sylphie::core
