// Throwaway reproduction harness: drives the exact code path the Bot detail
// "Connect" button takes (Bot::start -> BotConnection::connect -> the four web
// login steps) without the GUI, so a crash in it is deterministic and lands at
// a symbolisable address.
//
// The credentials are a nonexistent account on purpose: steps 1 and 2 are
// account-agnostic, and step 3 can only ever be refused, so no real account is
// touched.
//
//   msbuild vs\CrashRepro.vcxproj /p:Configuration=Debug /p:Platform=x64
//   build-vs\x64\Debug\CrashRepro.exe
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#include "Bot/Bot.hpp"
#include "Core/CrashHandler.hpp"
#include "Core/Storage.hpp"

namespace {

uint64_t nowMs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
}

/// Self-check for the Windows fault handler: an access violation at a known
/// function, so the written address can be tokenised back to that name.
[[noreturn]] void deliberateNullDereference() {
    volatile int* nothing = nullptr;
    *nothing = 1;
    std::abort();
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    if (argc > 1 && std::string(argv[1]) == "--crash") {
        sylphie::core::CrashHandler::install(sylphie::core::Storage::defaultRoot());
        std::printf("installed; crashing on purpose\n");
        deliberateNullDereference();
    }

    // `--item <id>`: what the item catalogue says about one id. Used to check
    // what a given auto-plant target actually is.
    if (argc > 2 && std::string(argv[1]) == "--item") {
        sylphie::game::ItemDatabase database;
        const auto loaded = database.loadFromFile("items.dat");
        std::printf("load: %s\n", loaded.isOk() ? "ok" : loaded.error().toString().c_str());
        for (int i = 2; i < argc; ++i) {
            const auto id = static_cast<uint16_t>(std::atoi(argv[i]));
            const sylphie::game::ItemDefinition* item = database.find(id);
            if (item == nullptr) {
                std::printf("%u: not in the catalogue\n", id);
                continue;
            }
            std::printf("%u: '%s' actionType=0x%02X seed=%s\n", id, item->name.c_str(),
                        static_cast<unsigned>(item->actionType),
                        item->isSeedItem() ? "yes" : "no");
        }
        return 0;
    }

    sylphie::bot::BotConfig config;
    config.name = "crashrepro";
    config.username = "sylphie_crash_repro_no_such_account";
    config.password = "no-such-password";
    config.world.clear();
    config.autoReconnect = false;

    std::printf("constructing bot\n");
    sylphie::bot::Bot bot{1, config, nullptr, nullptr};
    std::printf("bot constructed; calling start()\n");

    // The app runs the manager's tick loop on its own thread while the UI thread
    // is inside start(). Reproduce that overlap: without it this harness is a
    // different program from the one that crashed.
    std::atomic<bool> ticking{true};
    std::thread ticker([&bot, &ticking] {
        while (ticking.load()) {
            bot.tick(nowMs());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    });

    const sylphie::core::Status status = bot.start();
    std::printf("start() returned: %s\n",
                status.isOk() ? "ok" : status.error().toString().c_str());

    ticking.store(false);
    ticker.join();
    bot.stop(sylphie::bot::DisconnectReason::UserRequest);
    std::printf("stopped: %s\n", sylphie::bot::toString(bot.state()));
    return 0;
}
