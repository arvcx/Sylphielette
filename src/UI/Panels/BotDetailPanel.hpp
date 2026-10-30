#pragma once

// Bot detail: overview, session, world, inventory, players, automation, logs.

#include "UI/PanelContext.hpp"
#include "UI/UIWidgets.hpp"

#include "Bot/Automation/ChatSpamTask.hpp"

namespace sylphie::ui {

class BotDetailPanel {
public:
    void draw(PanelContext& context);

private:
    /// The default tab: the bot's facts and the controls that act on it —
    /// connect, leave, warp, the movement pad, and the two real preferences. It
    /// is the page a user watches a fleet from, so everything on it is either a
    /// live value or a button that does something.
    void drawOverview(sylphie::bot::Bot& bot, PanelContext& context);
    /// State and traffic: what the bot is doing and what it is costing. Split out
    /// of the overview so that page is a place to *do* something to the bot
    /// rather than a second copy of its numbers.
    void drawSession(sylphie::bot::Bot& bot, PanelContext& context);
    void drawWorld(sylphie::bot::Bot& bot, PanelContext& context);
    void drawInventory(sylphie::bot::Bot& bot);
    void drawPlayers(sylphie::bot::Bot& bot);
    /// Sub-tabs over the three automations, the reach grid (auto-farm only) and
    /// the history the queue keeps for all of them.
    void drawAutomation(sylphie::bot::Bot& bot, PanelContext& context);
    void drawAutoFarming(sylphie::bot::Bot& bot, PanelContext& context);
    void drawAutoPlant(sylphie::bot::Bot& bot);
    void drawAutoFishing(sylphie::bot::Bot& bot, PanelContext& context);
    /// The reach grid, always visible in the automation tab.
    void drawReachGrids(sylphie::bot::Bot& bot);
    /// The per-bot proxy editor on the Session tab. Applies through
    /// `BotManager::setProxy`, so the panel and any other caller cannot disagree
    /// about what a legal proxy is.
    void applyProxyEdit(sylphie::bot::Bot& bot, PanelContext& context);
    void drawLogs(sylphie::bot::Bot& bot, PanelContext& context);

    int tab_ = 0;
    /// Which automation sub-tab is showing: farming, planting, fishing.
    int automationTab_ = 0;
    /// Which log sub-tab is showing: 0 = all, 1 = the in-game stream
    /// (broadcasts/chat), 2 = the console stream (login steps, proxy, scripts),
    /// 3 = the wire (every frame read or sent).
    int logTab_ = 0;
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
    StatusKind sayStatusKind_ = StatusKind::Neutral;

    /// The outcome of the last Overview action (connect, leave, warp, a step).
    /// One slot rather than one per control: a user presses one thing at a time,
    /// and the last refusal is what matters.
    std::string actionStatus_;
    StatusKind actionStatusKind_ = StatusKind::Neutral;
    /// The warp field on the Overview tab, kept so a half-typed world name
    /// survives a frame. Warping asks for the name because a warp is a world
    /// *change* and a stale field would send the bot where nobody asked.
    std::string warpWorld_;

    /// The proxy edit on the Session tab. The fields are seeded from the selected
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
    std::shared_ptr<sylphie::bot::ChatSpamTask> chatSpamTask_;
    /// Which bot the handle and the fields describe. Switching bots must not
    /// reuse another bot's task for Stop, nor rewrite the text area mid-typing.
    uint32_t chatSpamBotId_ = 0;
    int chatSpamIntervalMs_ = 3000;
    /// The lines, one per row, as typed. Split on start; kept raw so the text
    /// area's own buffer sync is the only thing writing it.
    std::string chatSpamMessages_;
    std::string chatSpamStatus_;
    StatusKind chatSpamStatusKind_ = StatusKind::Neutral;

    /// The auto-warp-loop world list, one world per row, and which bot it
    /// belongs to. Seeded once per bot for the same reason the chat lines are:
    /// rewriting the field every frame fights the cursor.
    uint32_t rotationBotId_ = 0;
    std::string rotationWorlds_;

    /// Seed selected in the Auto-plant tab. It is an id from the bot's own bag,
    /// 0 = nothing picked, which is why Plant starts disabled: the tab plants the
    /// seed the user chose and nothing else (ReplantTask refuses a non-seed).
    uint16_t plantSeedId_ = 0;
    /// The last Plant outcome on that tab.
    std::string plantStatus_;
    StatusKind plantStatusKind_ = StatusKind::Neutral;

    /// The AutoCollect quick-action card on the Overview tab. The filters and
    /// range are the bot's own persisted config, not panel state: the card only
    /// runs a collect with them and reports the queue outcome. Session state
    /// rather than config, the same rule as the chat spammer's.
    uint32_t collectBotId_ = 0;
    std::string collectStatus_;
    StatusKind collectStatusKind_ = StatusKind::Neutral;

    /// The AutoFarm Settings card on the AutoFarm tab. Enabled is run state
    /// (a task in the queue), not config; the last toggle/queue outcome is the
    /// one line of session text that is.
    std::string autoFarmStatus_;
    StatusKind autoFarmStatusKind_ = StatusKind::Neutral;

    /// The AutoFishing card. Bait choice lives in the bot's own config (it is a
    /// bag id, like the plant seed), so only the last queue outcome is session
    /// state here.
    std::string fishStatus_;
    StatusKind fishStatusKind_ = StatusKind::Neutral;
};

} // namespace sylphie::ui
