// Sylphie — native all-in-one Growtopia automation and network tooling suite.
//
// This file is the process entry point. It boots the application, drives the GUI
// frame loop and shuts everything down in reverse order.
//
// There is deliberately no command line. PRD v0.2 §3 requires the app to always
// run elevated, which rules out a headless mode that a CI job could drive without
// a UAC prompt, and the owner removed the remaining automation flags rather than
// keep an exemption (ADM-4). Any argument is therefore a mistake and exits
// non-zero rather than being silently ignored: a typo that changed nothing is how
// a job ends up running with the wrong configuration.
//
// SYLPHIE_HOME is still honoured for the storage root, because it is an
// environment variable rather than a flag and is how a test run is pointed at a
// copy instead of the real profile.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

#include "Commands/CommandRegistry.hpp"
#include "Core/Application.hpp"
#include "Core/Error.hpp"
#include "Core/Logger.hpp"
#include "Core/Version.hpp"
#include "UI/UIManager.hpp"

namespace {

void printUsage() {
    std::printf("Usage: Sylphie\n");
    std::printf("\n");
    std::printf("Sylphie takes no arguments. It requires administrator rights and\n");
    std::printf("always opens its own window.\n");
    std::printf("\n");
    std::printf("To store data somewhere other than %%LOCALAPPDATA%%\\Sylphie, set the\n");
    std::printf("SYLPHIE_HOME environment variable before launching.\n");
}

#if defined(_WIN32) && defined(SYLPHIE_REQUIRE_ELEVATION)
// True when the process token carries administrator rights (ADM-2).
//
// Checked at startup rather than trusted from the manifest: the manifest is what
// makes Windows *ask*, and a user can decline it or launch through a path that
// does not elevate. Carrying on silently with limited rights is the failure this
// guards — a bot that cannot read its own storage would look like a licence bug.
bool isProcessElevated() {
    HANDLE token = nullptr;
    if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token) == 0) {
        return false;
    }
    TOKEN_ELEVATION elevation = {};
    DWORD returned = 0;
    const BOOL ok = ::GetTokenInformation(token, TokenElevation, &elevation,
                                          sizeof(elevation), &returned);
    ::CloseHandle(token);
    return ok != 0 && elevation.TokenIsElevated != 0;
}
#endif

} // namespace

int main(int argc, char** argv) {
    static_cast<void>(argv);

    if (argc > 1) {
        for (int i = 1; i < argc; ++i) {
            std::fprintf(stderr, "unknown argument: %s\n", argv[i]);
        }
        printUsage();
        return 2;
    }

#if defined(_WIN32)
#    if defined(SYLPHIE_REQUIRE_ELEVATION)
    if (!isProcessElevated()) {
        // No console is attached — the exe is built with the Windows subsystem —
        // so a stderr line would be invisible to exactly the person who needs to
        // read it. A message box is the only channel that reaches them.
        //
        // The manifest already makes Windows ask; this is the second half of
        // ADM-2, for the cases the manifest does not cover: a user who declines
        // the prompt, or a launch path that does not elevate. Carrying on
        // silently with limited rights would read as a licence or storage fault
        // rather than as the missing privilege it actually is.
        ::MessageBoxA(nullptr,
                      "Sylphie must run as administrator.\n\n"
                      "Right-click the Sylphie shortcut and choose\n"
                      "\"Run as administrator\".",
                      "Sylphie requires administrator rights",
                      MB_ICONERROR | MB_OK | MB_SETFOREGROUND);
        return 1;
    }
#    endif
#endif

    sylphie::core::Application application;
    sylphie::core::StartupOptions startup;
    // Set explicitly rather than inherited from the struct defaults. These used to
    // come from --no-bots / --no-proxy / --no-scripts, and startBots defaults to
    // false, so leaving them alone would silently skip the whole saved-bot path —
    // including the "loaded and NOT started" message that tells the user why
    // nothing connected.
    startup.startProxy = true;
    startup.startBots = true;
    startup.loadScripts = true;

    const sylphie::core::Status status = application.startup(startup);
    if (!status.isOk()) {
        std::fprintf(stderr, "startup failed: %s\n", status.error().toString().c_str());
        return 1;
    }

    sylphie::ui::UIManager ui;
    const sylphie::core::Status uiStatus = ui.initialize(application);
    if (!uiStatus.isOk()) {
        std::fprintf(stderr, "UI initialisation failed: %s\n", uiStatus.error().toString().c_str());
        static_cast<void>(application.shutdown());
        return 1;
    }
    const sylphie::core::Status commandStatus = ui.createCommandRegistry();
    if (!commandStatus.isOk()) {
        std::fprintf(stderr, "command registry failed: %s\n", commandStatus.error().toString().c_str());
        static_cast<void>(application.shutdown());
        return 1;
    }

    while (application.running() && !ui.shouldClose()) {
        if (!ui.renderFrame()) {
            break;
        }
        application.tick(ui.deltaSeconds());
    }

    ui.shutdown();
    const sylphie::core::ShutdownReport report = application.shutdown();
    if (!report.errors.empty()) {
        for (const std::string& error : report.errors) {
            std::fprintf(stderr, "shutdown: %s\n", error.c_str());
        }
    }
    return 0;
}
