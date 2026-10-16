#pragma once

// A bot instance.
//
// One Bot owns exactly one network session, one world, one local player, one
// inventory, one action queue and one automation manager. It is a plain C++
// object: the UI creates and controls it through BotManager, and Lua talks to
// it through the binding layer (never directly).

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "Bot/ActionPacer.hpp"
#include "Bot/BotActions.hpp"
#include "Bot/BotConnection.hpp"
#include "Bot/BotState.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"
#include "Bot/World/BotWorld.hpp"
#include "Core/Config.hpp"
#include "Core/Error.hpp"
#include "Core/EventBus.hpp"
#include "Core/Features.hpp"
#include "Core/Logger.hpp"
#include "Core/Storage.hpp"
#include "Game/Inventory/Inventory.hpp"
#include "Game/Items/ItemDatabase.hpp"
#include "Game/Players/Player.hpp"
#include "Protocol/PacketTypes.hpp"
#include "Protocol/VariantList.hpp"

namespace sylphie::bot {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

class AutomationManager;
class FleetState;
class FleetModule;
using FleetHandle = std::shared_ptr<FleetState>;

struct BotConfig {
    std::string name;
    std::string username;
    std::string password;         ///< may be empty when SecureStorage holds it
    std::string credentialKey;    ///< key used with SecureStorage
    std::string world = "FARM";
    std::string scriptName;
    std::string serverOverride;
    bool autoReconnect = true;
    bool startPaused = false;
    uint32_t tickRateMs = 50;
    uint32_t maxBots = 16;

    /// Per-bot upstream proxy. Empty host means direct.
    ///
    /// Per bot rather than global on purpose: the point of running many bots is
    /// that each presents a different address, and a shared proxy collapses them
    /// back into one. Both the game socket and the four web login steps go
    /// through it, so "one bot, one proxy" is true of the whole session rather
    /// than of the ENet half only (PRD2 F-20, F-21a).
    std::string proxyHost;
    uint16_t proxyPort = 0;
    std::string proxyUser;
    std::string proxyPassword;

    /// SecureStorage key under which this bot's browser-obtained ltoken lives,
    /// when the account was signed in through the Google flow. Empty means the
    /// bot uses the username/password web handshake. The token is never stored
    /// in bots.json, for the same reason the password is not: it is a live
    /// credential, and it expires.
    std::string ltokenKey;

    /// Pacing applied to this bot's server actions (PRD2 F-34). Per bot so a
    /// user can slow one bot down without touching the rest of the fleet.
    ActionPacer::Settings pacing;

    [[nodiscard]] bool hasProxy() const noexcept { return !proxyHost.empty() && proxyPort != 0; }
};

/// Per bot view used by the UI (avoids locking the Bot while drawing).
struct BotSnapshot {
    uint32_t id = 0;
    std::string name;
    std::string username;
    BotState state = BotState::Created;
    ActivityState activity = ActivityState::Idle;
    DisconnectReason disconnectReason = DisconnectReason::None;
    std::string worldName;
    int32_t worldWidth = 0;
    int32_t worldHeight = 0;
    int32_t x = 0;
    int32_t y = 0;
    uint32_t pingMs = 0;
    std::string scriptName;
    std::string taskName;
    TaskState taskState = TaskState::Pending;
    uint64_t uptimeMs = 0;
    uint64_t packetsSent = 0;
    uint64_t packetsReceived = 0;
    uint64_t actionsCompleted = 0;
    uint64_t actionsFailed = 0;
    std::string lastError;
    size_t playersInWorld = 0;
    size_t inventoryUsed = 0;
    /// The upstream proxy this bot uses, host:port or empty. Shown so a user can
    /// confirm at a glance that two bots really do have different addresses,
    /// which is the whole reason the setting exists.
    std::string proxy;

    /// The path this bot's *session* actually uses, read from its live
    /// ConnectionSettings rather than its configuration. Configuration and
    /// reality are set together today, but they are separate facts: this is what
    /// "proxied" means for the Switch column, and a UI that read the config
    /// would claim a proxy a bot is not actually using.
    bool socks5 = false;
    /// host:port of the proxy on the live connection, or empty when direct.
    std::string activeProxy;

    /// The last login hold, so the UI can say "banned", "2FA", "rate limited"
    /// rather than a bare "error". `loginHoldKind` is a stable token
    /// (rate_limited/two_factor/maintenance/server_overload/too_many_logins/
    /// banned/wrong_credentials/update_required/proxy/network), empty when the
    /// bot is not held. `loginHoldUntilMs` is the wall clock the hold ends at
    /// (0 when open-ended, e.g. a ban or a wrong password).
    std::string loginHoldKind;
    std::string loginHoldReason;
    uint64_t loginHoldUntilMs = 0;
};

/// One line of a bot's own log. A bot keeps a bounded copy of every message it
/// emits so the UI can show one bot's progress on its own, without the noise of
/// a fleet sharing the global console. The message text is the same string the
/// global logger receives, so the two views never disagree.
struct BotLogRecord {
    core::LogLevel level = core::LogLevel::Info;
    std::string message;
    std::chrono::system_clock::time_point time{};
};

class Bot {
public:
    Bot(uint32_t id, BotConfig config, core::EventBus* bus, const game::ItemDatabase* items);
    ~Bot();

    Bot(const Bot&) = delete;
    Bot& operator=(const Bot&) = delete;

    // -- lifecycle ----------------------------------------------------------
    core::Status start();                 ///< connect and enter the world
    core::Status stop(DisconnectReason reason = DisconnectReason::UserRequest);
    core::Status reconnect();
    void setState(BotState state);
    void setActivity(ActivityState activity);

    [[nodiscard]] BotState state() const noexcept { return state_.load(); }
    [[nodiscard]] ActivityState activity() const noexcept { return activity_.load(); }
    [[nodiscard]] uint32_t id() const noexcept { return id_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    void setName(std::string value);
    [[nodiscard]] const BotConfig& config() const noexcept { return config_; }
    void updateConfig(BotConfig config);

    // -- state accessors ----------------------------------------------------
    [[nodiscard]] BotWorld& world() { return world_; }
    [[nodiscard]] const BotWorld& world() const { return world_; }
    [[nodiscard]] bool hasWorld() const { return world_.loaded(); }

    [[nodiscard]] game::PlayerManager& players() { return players_; }
    [[nodiscard]] const game::PlayerManager& players() const { return players_; }
    [[nodiscard]] const game::Player* localPlayer() const { return players_.local(); }
    [[nodiscard]] int32_t localPlayerNetId() const { return players_.localNetId(); }

    /// Coins and gems as last reported by the server's OnSetBux. Zero until it
    /// reports, so a caller cannot tell "broke" from "not told yet" without
    /// checking whether a bux call has arrived; `hasBalance()` answers that.
    [[nodiscard]] uint64_t coins() const noexcept { return coins_.load(); }
    [[nodiscard]] uint64_t gems() const noexcept { return gems_.load(); }
    [[nodiscard]] bool hasBalance() const noexcept { return balanceKnown_.load(); }

    [[nodiscard]] game::Inventory& inventory() { return inventory_; }
    [[nodiscard]] const game::Inventory& inventory() const { return inventory_; }

    [[nodiscard]] BotConnection& connection() { return connection_; }
    [[nodiscard]] const BotConnection& connection() const { return connection_; }
    [[nodiscard]] ActionQueue& actions() { return actions_; }
    /// Per-action pacing (PRD2 F-34). Shared with the automation tick so the
    /// delay it waits on and the deadline the gate enforces are one number.
    [[nodiscard]] ActionPacer& pacer() { return pacer_; }
    [[nodiscard]] const ActionPacer& pacer() const { return pacer_; }
    [[nodiscard]] AutomationManager* automation() { return automation_.get(); }
    [[nodiscard]] const game::ItemDatabase* items() const noexcept { return items_; }

    /// Hands this bot the shared fleet registry and publishes its own view.
    void setFleet(FleetHandle fleet);
    [[nodiscard]] const FleetHandle& fleet() const noexcept { return fleet_; }
    /// Attaches a native, fleet-aware automation module. The module runs each
    /// tick only while the fleet's AutomationConfig enables it for this bot.
    void addFleetModule(std::unique_ptr<FleetModule> module);
    /// The fleet modules attached to this bot, for the UI to list.
    [[nodiscard]] std::vector<std::string> fleetModuleNames() const;
    [[nodiscard]] core::EventBus* eventBus() const noexcept { return bus_; }

    void setEventBus(core::EventBus* bus) { bus_ = bus; }
    void setSecureStorage(core::SecureStorage* storage) { secureStorage_ = storage; }
    void setFeatures(const core::FeatureFlags* features) { features_ = features; }

    // -- per bot log --------------------------------------------------------
    /// Records one message: into this bot's bounded log and, when the global
    /// level admits it, into the shared logger. One message, two views, so the
    /// per-bot log and the console can never disagree about what happened.
    void log(core::LogLevel level, const char* fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 3, 4)))
#endif
        ;
    /// A copy of the bot's log, oldest first, safe to read from the UI thread.
    [[nodiscard]] std::vector<BotLogRecord> logRecords() const;
    void clearLog();

    // -- actions ------------------------------------------------------------
    /// Validates and executes an action immediately (used by ActionQueue and by
    /// the synchronous Lua API).
    core::Status executeAction(const ActionRequest& request, ActionResult& result);
    core::Status moveTo(int32_t x, int32_t y);
    core::Status walkTo(int32_t x, int32_t y, uint16_t avoidItem = 0);
    /// Mori-style walk, used by the click-to-walk map: a 4-direction A* where
    /// every step is allowed only in the direction it is taken, and the path is
    /// recomputed from the bot's actual position after each step. `walkTo` (the
    /// 8-direction search the automation uses) is deliberately left alone.
    core::Status walkPath(int32_t x, int32_t y);
    core::Status punch(int32_t x, int32_t y);
    /// Sends the two packets a tile action needs: the TileChangeRequest and the
    /// State packet that carries PUNCH/PLACE. `fromX/Y` is the player's tile.
    core::Status sendTileAction(int32_t fromX, int32_t fromY, int32_t tileX, int32_t tileY,
                                int32_t itemId, bool punch);
    core::Status place(int32_t x, int32_t y, uint16_t itemId);
    core::Status drop(uint16_t itemId);
    /// Picks up one dropped item. `objectX/Y` is the item's own world pixel
    /// position and `uid` its object id, both as the server sent them. This is
    /// an ItemActivateObjectRequest: the packet points at the object, not at the
    /// player (Mori core.rs::collect).
    core::Status collectObject(float objectX, float objectY, uint32_t uid);
    core::Status wear(uint16_t itemId, size_t slot);
    /// Removes a worn item. Growtopia has no `action|unequip`; it is the same
    /// ItemActivateRequest the wear path sends, which toggles the slot
    /// (Mori core.rs::unwear).
    core::Status unwear(uint16_t itemId);
    /// Deletes items from the bag. `action|trash\n|itemID|<id>\n` (Mori
    /// core.rs::trash_item).
    core::Status trash(uint16_t itemId);
    /// Wrenches the tile at absolute (x, y). A wrench is a place of item 32 with
    /// the punch flag unset (Mori core.rs::wrench, wrench_at).
    core::Status wrench(int32_t x, int32_t y);
    /// Wrenches a player by net id: `action|wrench\n|netid|<id>\n`.
    core::Status wrenchPlayer(uint32_t netId);
    /// Respawns the local player: `action|respawn\n` (Mori core.rs::respawn).
    core::Status respawn();
    /// Buy a store item by its pack id: `action|buy\nitem|<item>\n`
    /// (Mori core.rs::buy).
    core::Status buy(std::string_view item);
    /// Activates a tile (door, switch, …): a TileActivateRequest carrying the
    /// player's pixel position and the target tile (Mori core.rs::active_tile).
    core::Status activateTile(int32_t x, int32_t y);
    /// Sends a State packet that only flips the facing direction
    /// (Mori core.rs::set_direction). No movement.
    core::Status setDirection(bool facingLeft);

    core::Status say(std::string_view message);
    core::Status joinWorld(std::string_view worldName);
    core::Status leaveWorld();

    /// Warps to another world: the user-facing form of joinWorld.
    ///
    /// joinWorld is the wire primitive and is what the login flow calls, because
    /// a join there is not an action the server rate limits the same way — the
    /// login gate is already pacing that. warp is what a running bot calls, and
    /// it differs in four ways that all matter:
    ///
    ///  * it refuses unless the bot is actually online. A warp sent from a
    ///    disconnected bot would "succeed" at the socket level and then sit
    ///    there, which reads as a hang rather than a refusal;
    ///  * it refuses a warp to the world the bot is already in, because the
    ///    server would answer with a full world load for nothing;
    ///  * it goes through the Warp pacer clock, so a rotation loop cannot ask
    ///    for a new world twice a second;
    ///  * it cancels running automation, because every task caches tile lists
    ///    and player positions that belong to the world being left.
    ///
    /// `remember` writes the new world into the bot's configuration, so a
    /// reconnect comes back here rather than in the world it started in. A
    /// rotation passes false: it owns the list and must not have its rotation
    /// index rewritten under it.
    ///
    /// A paced-out warp returns BOT_ACTION_RATE_LIMITED carrying
    /// retry_after_ms and sends nothing — see pacedOut(), which is how a caller
    /// tells that apart from a real failure.
    core::Status warp(std::string_view worldName, bool remember = true);

    /// Everything warp would refuse, and nothing else. Sends no packets, takes
    /// no pacing slot and cancels nothing, so it is safe to call from a draw
    /// path to decide whether the button should be enabled and what its tooltip
    /// should say (PRD G-9).
    ///
    /// This exists because the alternative — calling warp() and seeing whether
    /// it worked — is a UI that warps the bot while merely looking at it.
    [[nodiscard]] core::Status canWarp(std::string_view worldName) const;
    /// World names offered in the UI: the ones this bot has visited, its
    /// configured world, and a few common ones. Never invented from server data.
    [[nodiscard]] std::vector<std::string> warpSuggestions() const;

    // -- world helpers ------------------------------------------------------
    /// Parses a world blob and moves the bot into the in world state.
    core::Status loadWorldData(std::span<const uint8_t> data);
    void handleTileUpdate(int32_t x, int32_t y, const game::Tile& tile);

    /// Feeds a server packet into the bot as if the connection had received it.
    /// Public so a test (or a replay) can drive the state machine without a
    /// server. It takes a real GameUpdatePacket rather than a name plus a
    /// variant list, because that combined shape is something the game does not
    /// send: a CallFunction is one packet with its own header.
    void dispatchPacket(const protocol::GameUpdatePacket& update);
    /// Answers the server's logon acceptance with `action|enter_game` and moves
    /// to EnteringWorld. Public because it is the whole content of one
    /// CallFunction and a test needs to reach it without a socket.
    void acceptLogon();
    /// Same, for the binary game update packets the connection decodes.
    void dispatchGameUpdate(const protocol::GameUpdatePacket& update);

    /// Called from the manager on a fixed cadence. Never blocks.
    void tick(uint64_t nowMs);

    [[nodiscard]] BotSnapshot snapshot() const;
    [[nodiscard]] core::JsonValue toJson() const;
    [[nodiscard]] uint64_t uptimeMs() const;

private:
    core::Status resolveCredentials(BotCredentials& out) const;
    /// Records the UI hold shown while a login is refused (banned, 2FA, rate
    /// limited, …). Held under its own mutex because the login thread writes it
    /// and the UI reads it.
    void setLoginHold(std::string kind, std::string reason, uint64_t untilWallMs);
    void clearLoginHold();
    /// The one pacing gate every rate-limited verb calls before sending
    /// anything. Returns BOT_ACTION_RATE_LIMITED with `retry_after_ms` when the
    /// action is too early, having sent nothing.
    core::Status gate(ActionKind kind);
    void applyTileUpdatePayload(const protocol::GameUpdatePacket& update);
    void applyTileUpdatesMultiple(const protocol::GameUpdatePacket& update);
    void applyItemChangeObject(const protocol::GameUpdatePacket& update);
    void applyNpcPacket(const protocol::GameUpdatePacket& update);
    void applyCallFunction(const protocol::GameUpdatePacket& update);
    void answerPingRequest(const protocol::GameUpdatePacket& update);
    void updateLocalPosition(float x, float y);
    /// Decodes the `avatar` pipe map of an OnSpawn into clothing slots.
    void parseAvatar(const std::string& avatar, game::Player& player) const;
    /// Applies NotifyInventory / ItemUpdate / InventoryItemUpdate.
    /// Decodes a SendInventoryState blob: u8 pad, u32 size, u16 count, then
    /// (u16 id, u8 amount, u8 flag) per item. Not a variant list.
    void applyInventoryState(std::span<const uint8_t> data);
    /// A single inventory change (ModifyItemInventory). Distinct from the full
    /// state because it is a normal packet field layout, not a blob.
    void applyModifyItemInventory(const protocol::GameUpdatePacket& update);
    void applyConfiguration();
    void publishState(BotState from, BotState to);

    uint32_t id_ = 0;
    BotConfig config_;
    std::string name_;
    core::EventBus* bus_ = nullptr;
    const game::ItemDatabase* items_ = nullptr;
    core::SecureStorage* secureStorage_ = nullptr;
    const core::FeatureFlags* features_ = nullptr;

    /// The bounded per-bot log. Declared before connection_ on purpose: members
    /// are destroyed in reverse, and the connection's teardown must not be able
    /// to append to a log that has already been destroyed. Guarded by its own
    /// mutex, not mutex_, because the network thread, the tick thread and the UI
    /// all read and write it and a log line must never be blocked behind a world
    /// parse.
    static constexpr size_t kMaxLogRecords = 2000;
    mutable std::mutex logMutex_;
    std::deque<BotLogRecord> logRecords_;

    /// Coins and gems as last reported by OnSetBux.
    std::atomic<uint64_t> coins_{0};
    std::atomic<uint64_t> gems_{0};
    /// Distinguishes a real zero balance from one the server has not sent yet.
    std::atomic<bool> balanceKnown_{false};
    std::atomic<BotState> state_{BotState::Created};
    std::atomic<ActivityState> activity_{ActivityState::Idle};
    std::atomic<DisconnectReason> disconnectReason_{DisconnectReason::None};
    std::string lastError_;
    std::atomic<uint64_t> startedAtMs_{0};
    /// Set once acceptLogon has answered the server during connect(), so the
    /// post-connect join in start() does not send a duplicate. A redirected
    /// session answers the logon on the second host inside connect(), and the
    /// duplicate join it used to send was answered with a world load that was
    /// then discarded.
    std::atomic<bool> logonHandled_{false};
    /// How many times the world join has been re-sent while waiting for the map
    /// data. Reset whenever the bot enters a world or starts a fresh session.
    uint32_t worldRetryCount_ = 0;
    /// Login-attempt backoff. A failed login sets `startCooldownUntilMs_`; start()
    /// refuses inside the window. The window grows with `startFailures_` and is
    /// cleared by a successful login, so a soft-limit cannot be hammered away.
    static constexpr uint64_t kStartCooldownBaseMs = 5000;
    static constexpr uint64_t kStartCooldownMaxMs = 120000;
    std::atomic<uint32_t> startFailures_{0};
    std::atomic<uint64_t> startCooldownUntilMs_{0};
    /// Set when the server refused the login permanently (wrong password, or an
    /// update required). start() refuses until the user explicitly clears it by
    /// reconfiguring the bot, because retrying either locks the account or does
    /// nothing at all.
    std::atomic<bool> startStopped_{false};
    /// The hold shown in the UI: a stable kind token, a reason, and the wall
    /// clock it ends at. Written on every failed start, cleared on success.
    mutable std::mutex holdMutex_;
    std::string loginHoldKind_;
    std::string loginHoldReason_;
    uint64_t loginHoldUntilMs_ = 0;
    /// Timestamp when the bot entered the current state. Used to timeout
    /// EnteringWorld if the server never sends the world data.
    std::atomic<uint64_t> stateEnteredAtMs_{0};

    BotConnection connection_;
    BotWorld world_;
    game::PlayerManager players_;
    game::Inventory inventory_;
    ActionQueue actions_;
    ActionPacer pacer_;
    std::unique_ptr<AutomationManager> automation_;

    /// The shared fleet registry, so this bot can see and be seen by the others.
    /// Null when the bot runs standalone (a test), in which case fleet modules
    /// are simply not run.
    FleetHandle fleet_;
    /// Native, fleet-aware automation modules. Each is gated per tick by the
    /// AutomationConfig the FleetState carries, so it can be toggled live.
    std::vector<std::unique_ptr<FleetModule>> fleetModules_;

    mutable std::mutex mutex_;
};

using BotPtr = std::shared_ptr<Bot>;

} // namespace sylphie::bot
