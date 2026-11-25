#pragma once

// Bot detail: overview, session, world, inventory, players, automation, logs.

#include "UI/PanelContext.hpp"
#include "UI/Panels/WorldPage.hpp"
#include "UI/UIWidgets.hpp"

#include "Bot/Bot.hpp"
#include "Bot/Automation/WorldSetupTask.hpp"

#include <array>
#include <optional>
#include <unordered_map>

namespace zephyr::ui {

struct WorldAutomationTeam {
    struct Participant {
        uint32_t botId;
        std::weak_ptr<bot::AutomationTask> task;
    };
    std::vector<uint32_t> helpers;
    std::vector<Participant> participants;
};

class BotDetailPanel {
public:
    void draw(PanelContext& context, bool embedded = false);

    /// Opens the Logs tab at `logTab` (0 All, 1 World, 2 System, 3 Packets).
    /// Called by the UI manager for the Bots table's Log action: the page and
    /// the selected bot are the manager's to set, the sub-tab is this panel's.
    void focusLogs(int logTab);

private:
    /// The default tab: the bot's facts and the controls that act on it —
    /// connect, leave, warp, the movement pad, and the two real preferences. It
    /// is the page a user watches a fleet from, so everything on it is either a
    /// live value or a button that does something.
    void drawOverview(zephyr::bot::Bot& bot, const zephyr::bot::BotSnapshot& snapshot,
                      PanelContext& context);
    /// State and traffic: what the bot is doing and what it is costing. Split out
    /// of the overview so that page is a place to *do* something to the bot
    /// rather than a second copy of its numbers.
    void drawConnectionDetails(zephyr::bot::Bot& bot, PanelContext& context);
    void drawWorld(zephyr::bot::Bot& bot, PanelContext& context);
    void drawWorldControls(zephyr::bot::Bot& bot, PanelContext& context);
    void drawAutomationStats(zephyr::bot::Bot& bot);
    void drawInventory(zephyr::bot::Bot& bot, PanelContext& context);
    void drawInventoryItemAction(zephyr::bot::Bot& bot);
    void drawPlayers(zephyr::bot::Bot& bot);
    /// Sub-tabs over the bot's automations: PnB (place and break, with the
    /// position grid first), AutoPlant, AutoFishing and the chat spammer.
    void drawAutomation(zephyr::bot::Bot& bot, PanelContext& context);
    void drawAutoGeiger(zephyr::bot::Bot& bot, PanelContext& context);
    /// The Automation sub-tabs. `farmTab` selects which of the two task cards
    /// draws: false = the place-and-break grid card (the Farm tab), true = the
    /// auto-farm card (the Auto Farm tab). They were one tab until
    /// 2026-11-05c and the farm card's "PnB Settings" title made its Enabled
    /// switch read as a place-and-break control.
    void drawFarm(zephyr::bot::Bot& bot, PanelContext& context);
    void drawDirtFarm(zephyr::bot::Bot& bot, PanelContext& context);
    void drawPlantHarvest(zephyr::bot::Bot& bot, PanelContext& context);
    void drawAutoFishing(zephyr::bot::Bot& bot, PanelContext& context);
    void drawRotation(zephyr::bot::Bot& bot, PanelContext& context);
    void drawFactory(zephyr::bot::Bot& bot, PanelContext& context);
    /// The chat spammer, its own sub-tab since 2026-10-30.
    void drawChatSpam(zephyr::bot::Bot& bot, PanelContext& context);
    /// The reach grid card: the 3x3 positions, the block to place, and the
    /// Start/Stop for the place-and-break task. `cardWidth` is 0 for a
    /// full-width card, or half a two-column row in the Farm tab.
    void drawReachGrids(zephyr::bot::Bot& bot, PanelContext& context, float cardWidth = 0.0f);
    /// The per-bot proxy editor under Main > Connection details. Applies through
    /// `BotManager::setProxy`, so the panel and any other caller cannot disagree
    /// about what a legal proxy is.
    void applyProxyEdit(zephyr::bot::Bot& bot, PanelContext& context);
    void drawLogs(zephyr::bot::Bot& bot, PanelContext& context);
    void drawSay(const char* id, zephyr::bot::Bot& bot);

    int tab_ = 0;
    int worldTab_ = 0;
    struct WorldHotbar {
        std::array<uint16_t, 2> blocks{};
        int activeSlot = 0;
    };
    std::unordered_map<uint32_t, WorldHotbar> worldHotbars_;
    uint32_t worldPreviewBotId_ = 0;
    uint64_t worldPreviewGeneration_ = 0;
    WorldCanvasState controlsCanvas_;
    WorldPage controlsWrench_;
    uint32_t worldControlBotId_ = 0;
    double breakHeldSince_ = -1.0;
    std::string manualWorld_;
    int32_t manualNetId_ = 0;
    double manualMoveAt_ = 0.0;
    float manualVerticalSpeed_ = 0.0f;
    bool manualJumpPending_ = false;
    std::string worldControlStatus_;
    /// Which automation sub-tab is showing: farming, planting, fishing.
    int automationTab_ = 0;
    /// Which log sub-tab is showing: 0 = all, 1 = the in-game stream
    /// (broadcasts/chat), 2 = the console stream (login steps, proxy, scripts),
    /// 3 = the wire (every frame read or sent).
    int logTab_ = 0;
    uint32_t packetCaptureBotId_ = 0;
    uint32_t cachedLogBotId_ = 0;
    int cachedLogTab_ = -1;
    uint64_t cachedLogRevision_ = 0;
    std::vector<zephyr::bot::BotLogRecord> cachedLogRecords_;
    std::string playerFilter_;
    /// Item id selected in the Inventory tab. 0 is "nothing selected", which is
    /// safe because the wire's empty sentinel is 0 and a real item id is never 0.
    uint16_t selectedItemId_ = 0;
    std::string logFilter_;
    int logSeverity_ = 0;
    bool logAutoScroll_ = true;
    /// The quick-say field. Kept so a half-typed message survives a frame.
    std::string sayText_;
    /// The last say outcome, shown next to the field.
    std::string sayStatus_;

    /// The outcome of the last Overview action (connect, leave, warp, a step).
    /// One slot rather than one per control: a user presses one thing at a time,
    /// and the last refusal is what matters.
    std::string actionStatus_;
    StatusKind actionStatusKind_ = StatusKind::Neutral;
    /// The warp field on the Overview tab, kept so a half-typed world name
    /// survives a frame. Warping asks for the name because a warp is a world
    /// *change* and a stale field would send the bot where nobody asked.
    std::string warpWorld_;
    std::string worldMenuName_;
    std::string worldMenuStatus_;

    /// The Move by Chat card on Overview. Seeded once per bot from
    /// bot.config().chatOwner (same rule as pnbItemText_): reseeding every
    /// frame would overwrite the owner while the user types it.
    std::string chatOwnerText_;
    uint32_t chatOwnerBotId_ = 0;
    std::string chatOwnerStatus_;
    StatusKind chatOwnerStatusKind_ = StatusKind::Neutral;

    /// The proxy edit under Main > Connection details. The fields are seeded from the selected
    /// bot's config once — on every frame they would overwrite whatever the user
    /// is typing — so `proxySyncedFor_` records which bot they describe.
    uint32_t proxySyncedFor_ = 0;
    bool proxyUse_ = false;
    std::string proxyHost_;
    std::string proxyPort_;
    std::string proxyUser_;
    std::string proxyPass_;
    /// What the last apply did, said in the present tense: the address a session
    /// leaves from only changes on reconnect, and claiming otherwise would be the
    /// kind of lie the fail-closed rule exists to prevent.
    std::string proxyStatus_;
    StatusKind proxyStatusKind_ = StatusKind::Neutral;

    /// The chat spammer task this panel started, if any. Held so Stop cancels
    /// *this* task rather than everything the bot runs — farming and spamming can
    /// run side by side, and `cancelAll()` would take the farm too. A task that
    /// finished or was cancelled by a warp keeps its handle; `stopRequested()`
    /// plus the task's own state is what the card reads.
    /// Which bot the handle and the fields describe. Switching bots must not
    /// reuse another bot's task for Stop, nor rewrite the text area mid-typing.
    uint32_t chatSpamBotId_ = 0;
    int chatSpamIntervalMs_ = 3000;
    bool chatSpamRandomInterval_ = false;
    /// The lines, one per row, as typed. Split on start; kept raw so the text
    /// area's own buffer sync is the only thing writing it.
    std::string chatSpamMessages_;
    std::string chatSpamStatus_;

    /// Seed selected in the Auto-plant tab. It is an id from the bot's own bag,
    /// 0 = nothing picked, which is why Plant starts disabled: the tab plants the
    /// seed the user chose and nothing else (ReplantTask refuses a non-seed).
    uint32_t rotationBotId_ = 0;
    int rotationTab_ = 0;
    std::string rotationFarms_;
    std::string rotationHome_;
    std::string rotationStorage_;
    int rotationBlockId_ = 0;
    int rotationSeedId_ = 0;
    int rotationFarmSeconds_ = 120;
    int rotationHomeSeconds_ = 30;
    int rotationSeedDropAmount_ = 100;
    int rotationSeedThreshold_ = 0;
    int rotationRestSeconds_ = 0;
    int rotationGemLimit_ = 0;
    std::string rotationStatus_;
    StatusKind rotationStatusKind_ = StatusKind::Neutral;
    /// The last Plant outcome on that tab.

    /// The AutoCollect quick-action card on the Overview tab. The filters and
    /// range are the bot's own persisted config, not panel state: the card only
    /// runs a collect with them and reports the queue outcome. Session state
    /// rather than config, the same rule as the chat spammer's.
    uint32_t collectBotId_ = 0;
    std::string collectBlacklistText_;

    /// The AutoFishing card. Bait choice lives in the bot's own config (it is a
    /// bag id, like the plant seed), so only the last queue outcome is session
    /// state here.
    std::string fishStatus_;
    StatusKind fishStatusKind_ = StatusKind::Neutral;

    /// The outcome of the last Wear / Drop / Trash on the Inventory tab. Session
    /// state: the wire answer is what it reports, not a value the panel keeps.
    std::string inventoryStatus_;
    StatusKind inventoryStatusKind_ = StatusKind::Neutral;
    struct InventoryItemAction {
        uint32_t botId;
        uint16_t itemId;
        int amount;
        bool trash;
    };
    std::optional<InventoryItemAction> inventoryItemAction_;

    /// The Place-and-break card on the Farm tab. The mask and the block id are
    /// the bot's own config; only the last Start/Stop outcome is session state.
    std::string pnbStatus_;
    std::unordered_map<uint32_t, std::array<char, 2048>> dirtFarmWebhookUrls_;
    struct DirtFarmWorldOptions {
        int length = 6;
        bool noNumbers = false;
        bot::WorldSetupPlan setup;
        WorldAutomationTeam team;
        std::string status;
        std::optional<uint64_t> failuresAtEnable;
    };
    std::unordered_map<uint32_t, DirtFarmWorldOptions> dirtFarmWorldOptions_;
    struct ClearWorldOptions {
        bot::WorldSetupPlan setup;
        WorldAutomationTeam team;
    };
    std::unordered_map<uint32_t, ClearWorldOptions> clearWorldSetup_;
    StatusKind pnbStatusKind_ = StatusKind::Neutral;
    /// The persistent action strip's warp target, seeded once per bot from its
    /// configured world (the same rule as every other editor on this page).
    /// The item id field's buffer. Seeded from the bot's config once per bot,
    /// the same rule the chat spammer and the proxy editor follow: seeding
    /// every frame would fight the cursor while the user types.
    std::string pnbItemText_;
    uint32_t pnbItemBotId_ = 0;
    /// Last frame's run state, so a loop that ends on its own (the bag ran out)
    /// can say so instead of leaving "running" on the card.
    bool pnbWasRunning_ = false;
    /// Start was pressed and the queued task has not been observed running yet.
    /// The manager runs start() on the next tick; if it refuses (no world, no
    /// bag, bad block), the entry disappears without the card ever seeing it
    /// run — which used to leave "started" on screen with nothing happening.
    bool pnbStartPending_ = false;
    double pnbStartAt_ = 0.0;
    /// `AutomationStats::started` at the press. A task that started and
    /// finished inside the grace window still counts as started because the
    /// counter moved; only a task the manager refused leaves it unmoved.
    uint64_t pnbStartsAtPress_ = 0;
};

} // namespace zephyr::ui
