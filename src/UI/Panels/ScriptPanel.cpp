#include "UI/Panels/ScriptPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <imgui.h>

#include "Core/Application.hpp"
#include "Scripting/LuaScript.hpp"
#include "Scripting/LuaManager.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Components/ScriptEditor.hpp"
#include "UI/UIIcons.hpp"

namespace sylphie::ui {

namespace {

/// Turns a Lua error string into editor diagnostics.
///
/// Lua reports a position as `<chunkname>:<line>: <message>`, where the chunk is
/// `=name` for a named chunk (chunks named with a leading `=` show the name
/// verbatim). The parse is deliberately loose: a message with no recognisable
/// position becomes a single position-less diagnostic so the text still reaches
/// the status line, and a message with several positions marks each line it
/// names. It does not try to be a compiler; the runtime already said where the
/// problem is, this only reads that back.
std::vector<ScriptEditor::Diagnostic> parseLuaDiagnostics(const std::string& error) {
    std::vector<ScriptEditor::Diagnostic> out;
    if (error.empty()) {
        return out;
    }

    size_t pos = 0;
    while (pos < error.size()) {
        // Find the next `:<digits>:` run, which is the line marker in every Lua
        // position string.
        const size_t colon = error.find(':', pos);
        if (colon == std::string::npos) {
            break;
        }
        size_t digits = colon + 1;
        while (digits < error.size() && error[digits] >= '0' && error[digits] <= '9') {
            ++digits;
        }
        if (digits == colon + 1 || digits >= error.size() || error[digits] != ':') {
            pos = colon + 1;
            continue;
        }
        const int line = std::atoi(error.substr(colon + 1, digits - colon - 1).c_str());
        // The rest of the string from after the marker is the message for this
        // position, up to the next `:` line marker or the end.
        size_t nextColon = error.find(':', digits + 1);
        // Skip forward past a token that is itself a position, so the message
        // does not get cut at a colon inside ordinary text.
        while (nextColon != std::string::npos) {
            size_t look = nextColon + 1;
            while (look < error.size() && error[look] >= '0' && error[look] <= '9') {
                ++look;
            }
            if (look > nextColon + 1 && look < error.size() && error[look] == ':') {
                break;
            }
            nextColon = error.find(':', nextColon + 1);
        }
        const std::string message =
            error.substr(digits + 1, (nextColon == std::string::npos ? error.size() : nextColon) -
                                         (digits + 1));
        ScriptEditor::Diagnostic diagnostic;
        // Lua lines are 1 based; the editor is 0 based. Negative guards a
        // nonsense position rather than marking line 0 by accident.
        diagnostic.line = line > 0 ? line - 1 : -1;
        diagnostic.message = message.empty() ? error : message;
        out.push_back(std::move(diagnostic));
        if (nextColon == std::string::npos) {
            break;
        }
        pos = nextColon;
    }

    if (out.empty()) {
        // No position anywhere: show the whole message as one diagnostic, which
        // the status line beneath the editor renders.
        out.push_back(ScriptEditor::Diagnostic{-1, error});
    }
    return out;
}

/// Keeps the selection valid. The file list is the only picker now (there used
/// to be a combo here that could disagree with it), so an empty selection would
/// leave the page with nothing to edit when the list is hidden.
void ensureSelectedScript(PanelContext& context, core::AppContext& app) {
    if (!context.selectedScript.empty()) {
        return;
    }
    const std::vector<scripting::ScriptInfo> infos = app.scripts->infos();
    if (!infos.empty()) {
        context.selectedScript = infos.front().name;
    }
}

std::string boundBotName(core::AppContext& app, uint32_t botId) {
    if (app.bots == nullptr || botId == 0) {
        return "none";
    }
    for (sylphie::bot::Bot* bot : app.bots->all()) {
        if (bot->id() == botId) {
            return bot->name();
        }
    }
    return "none";
}

} // namespace

bool ScriptPanel::isRunning(PanelContext& context) const {
    if (context.app == nullptr || context.app->scripts == nullptr) {
        return false;
    }
    scripting::LuaScript* script = context.app->scripts->find(context.selectedScript);
    return script != nullptr && script->info().state == scripting::ScriptState::Running;
}

void ScriptPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;

    if (beginToolbarRow("executor_toolbar")) {
        ImGui::AlignTextToFramePadding();
        if (app.scripts == nullptr) {
            coloredText("scripting unavailable", StatusKind::Error);
        } else {
            // Left: which script this page is editing. A label, not a combo: the
            // file list on the left is the picker, and a second control that
            // changes the same state is two things to keep in agreement.
            ensureSelectedScript(context, app);
            ImGui::AlignTextToFramePadding();
            if (context.selectedScript.empty()) {
                mutedText("no scripts");
            } else {
                ImGui::TextUnformatted(context.selectedScript.c_str());
                setTooltip("the file list picks the script; Files shows or hides it");
            }
            ImGui::SameLine();
            if (ImGui::Button(icon::label(icon::Refresh, "Scan"), ImVec2(80.0f, 0.0f))) {
                static_cast<void>(app.scripts->scanScriptsDirectory());
            }
            ImGui::SameLine();
            if (ImGui::Button(icon::label(icon::ListUl, showList_ ? "Hide files" : "Files"),
                              ImVec2(96.0f, 0.0f))) {
                showList_ = !showList_;
            }
            setTooltip("Show or hide the script list so the editor can use the whole width");

            // Then, left to right in reading order and with no computed offsets:
            // create a new script, and last which bot the selected script is bound
            // to. This row is a child of the page host and is reported much wider
            // than the area it is drawn into, so anything positioned against its
            // "centre" or its right edge lands past the window edge -- the Create
            // button used to sit there and could not be clicked at any window size.
            // Placing each item after the previous one keeps every control inside
            // the row; the least important item is last on purpose.
            ImGui::SameLine();
            textField("new_script_name", newScriptName_, {}, 0, 120.0f);
            setTooltip("the name for the script Create makes");
            ImGui::SameLine();
            if (ImGui::Button(icon::label(icon::New, "Create"), ImVec2(90.0f, 0.0f))) {
                createScript(context);
            }

            ImGui::SameLine();
            scripting::LuaScript* current = app.scripts->find(context.selectedScript);
            const std::string bound =
                current != nullptr ? boundBotName(app, current->botId()) : std::string("none");
            ImGui::TextUnformatted(icon::label(icon::Bots, bound.c_str()));
            setTooltip("the bot this script drives; none means it is not bound to one");
        }
    }
    endToolbarRow();

    // Reserve the action bar so the editor never runs under it.
    const float barHeight = actionBarHeight() + ImGui::GetStyle().ItemSpacing.y;
    const bool pageVisible = beginPanelPage("executor", ImVec2(0.0f, -barHeight));

    if (pageVisible) {
        if (app.scripts == nullptr) {
            emptyState("scripting is not available");
        } else if (!showList_) {
            // Files hidden: the editor takes the full width. The list toggle in
            // the toolbar brings it back; this is the "writing, not browsing"
            // mode and it is why the editor no longer feels cramped.
            drawEditor(context);
        } else {
            const bool splitVisible =
                ImGui::BeginTable("##scriptsplit", 2, ImGuiTableFlags_SizingStretchProp);
            if (splitVisible) {
                ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed, 250.0f);
                ImGui::TableSetupColumn("##editor", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableNextColumn();
                drawList(context);
                ImGui::TableNextColumn();
                drawEditor(context);
                // Only when BeginTable() returned true; see DataTable::begin().
                ImGui::EndTable();
            }
            if (!status_.empty()) {
                ImGui::Separator();
                coloredText(status_, StatusKind::Idle);
            }
        }
    }
    endPanelPage();

    drawActions(context);
}

void ScriptPanel::createScript(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (app.scripts == nullptr || newScriptName_.empty()) {
        status_ = newScriptName_.empty() ? "type a script name first" : "scripting unavailable";
        return;
    }
    const core::Result<scripting::LuaScriptPtr> created =
        app.scripts->registerScript(newScriptName_, "-- " + newScriptName_ + "\n");
    if (created.hasError()) {
        status_ = created.error().toString();
    } else {
        // Write the file to disk now. Registration only puts the script in the
        // in-memory map; without this the new script exists until the app closes
        // and never appears in scripts/ on disk, which is what a user means by
        // "create a script".
        const core::Status saved = app.scripts->saveScript(newScriptName_, created.value()->info().source);
        context.selectedScript = newScriptName_;
        loadedScript_.clear();
        status_ = saved.isOk() ? "created " + newScriptName_
                               : "created in memory, but saving failed: " + saved.error().toString();
    }
    newScriptName_.clear();
}

void ScriptPanel::drawActions(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (app.scripts == nullptr) {
        return;
    }
    scripting::LuaScript* script = app.scripts->find(context.selectedScript);
    const bool running = isRunning(context);
    const std::string name = context.selectedScript;

    bool run = false;
    bool save = false;
    bool create = false;
    bool remove = false;
    bool viewError = false;
    bool showConsole = false;

    if (beginActionBar("executor_actions")) {
        // Six equal columns across the whole bar, which is what the shared
        // helper used to assume; it now takes the count instead.
        constexpr int kActionCount = 6;

        // E-13: Run on an unsaved buffer would run the file, not what is on
        // screen, and the difference is invisible until the script misbehaves.
        // The button stays enabled but the tooltip says what will happen, rather
        // than being disabled — the user may well mean "save and run".
        std::string runTooltip = running ? "Stop the running script" : "Run the selected script";
        if (!running && editor_.dirty()) {
            runTooltip =
                "Unsaved changes: running now executes the file on disk, not this buffer. "
                "Save first.";
        }

        // E-5: New is refused while the typed name cannot be a file name, and the
        // tooltip says which rule it broke (PRD G-9: a disabled control explains
        // itself).
        const core::Status nameCheck = newScriptName_.empty()
                                           ? core::Status::ok()
                                           : scripting::LuaManager::validateScriptName(
                                                 newScriptName_);
        const bool canCreate = !newScriptName_.empty() && nameCheck.isOk();
        const std::string createTooltip =
            newScriptName_.empty()
                ? std::string("Type a script name in the toolbar first")
                : (nameCheck.isOk() ? std::string("Create the script named in the toolbar")
                                    : std::string(nameCheck.error().message()));

        run = actionButton(running ? icon::Stop : icon::Run, running ? "Stop" : "Run",
                           script != nullptr, runTooltip.c_str(), kActionCount);
        save = actionButton(icon::Save, "Save", script != nullptr,
                            "Write the buffer back to disk", kActionCount);
        create = actionButton(icon::New, "New", canCreate, createTooltip.c_str(), kActionCount);
        remove = actionButton(icon::Delete, "Delete", script != nullptr,
                              confirmDelete_ ? "Click again to confirm" : "Remove the script",
                              kActionCount);
        viewError = actionButton(icon::ViewError, "View Error", script != nullptr,
                                 "Last error reported by the script", kActionCount);
        showConsole = actionButton(icon::Console, "Console", true,
                                   "Open the Console page", kActionCount);
    }
    endActionBarRow();

    // E-10: the unsaved indicator. It sits next to the script name in the editor
    // header rather than only in the status line, because "which file am I editing
    // and is it saved" is a question asked at a glance.
    if (run) {
        if (!running && editor_.dirty()) {
            // Asked for, not assumed: the run goes ahead on the file on disk and
            // the status line says so, because silently saving would discard the
            // user's choice of what to run and silently refusing would be a lie
            // about what Run did.
            status_ = "running " + name + " from disk (unsaved changes were not run)";
        } else {
            const core::Status result =
                running ? app.scripts->stop(name) : app.scripts->run(name);
            status_ = result.isOk() ? (running ? "stopped " + name : "running " + name)
                                    : result.error().toString();
        }
    }
    if (save) {
        const core::Status result = app.scripts->saveScript(name, editor_.source());
        if (result.isOk()) {
            editor_.markSaved();
            status_ = "saved " + name;
        } else {
            status_ = result.error().toString();
        }
    }
    if (create) {
        createScript(context);
    }
    if (remove) {
        if (confirmDelete_) {
            const core::Status result = app.scripts->removeScript(name);
            status_ = result.isOk() ? "deleted " + name : result.error().toString();
            confirmDelete_ = false;
            if (result.isOk()) {
                context.selectedScript.clear();
                loadedScript_.clear();
            }
        } else {
            confirmDelete_ = true;
            status_ = "press Delete again to confirm removing " + name;
        }
    }
    if (viewError) {
        const std::string error = script != nullptr ? script->info().lastError : std::string();
        status_ = error.empty() ? "no error reported by " + name : error;
    }
    if (showConsole) {
        // Console is a page of its own now, so this asks for the nav to move
        // rather than flipping a local sub-tab.
        context.requestPage = static_cast<int>(Page::Console);
    }
    drawHotReload(context);
}

void ScriptPanel::drawHotReload(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (app.scripts == nullptr || context.selectedScript.empty()) {
        return;
    }
    // Off by default (PRD2 F-44): silently restarting a script the user is
    // watching is surprising, and a broken edit should stop the script rather
    // than restart it in a loop.
    bool hotReload = app.scripts->hotReload();
    if (ImGui::Checkbox("Hot reload on save##hot_reload", &hotReload)) {
        app.scripts->setHotReload(hotReload);
        status_ = hotReload ? "hot reload on: editing the file will restart it"
                            : "hot reload off";
    }
    if (ImGui::IsItemHovered()) {
        setTooltip("Reloads a running script when its file changes on disk. "
                   "Off by default: a script you are watching will not restart itself.");
    }
    if (app.scripts->hotReloads() > 0) {
        propertyRow("reloads", formatCount(app.scripts->hotReloads()));
    }
}

void ScriptPanel::drawList(PanelContext& context) {
    core::AppContext& app = *context.app;

    // E-2: Name and State are both fixed columns, and both are sortable.
    // Through the shared table so the fixed-column rules, the ellipsising and
    // the guarded EndTable are the same as every other list (G-4, G-6).
    DataTable table("##scriptlist",
                    {{"Name", 0.0f, true, true, false, false},
                     {"State", 92.0f, false, true, false, false}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit);

    // Sorted before begin(), so the click that changed the order last frame
    // takes effect on this frame's rows.
    std::vector<scripting::ScriptInfo> rows = app.scripts->infos();
    if (table.sortedColumn() >= 0) {
        const bool byState = table.sortedColumn() == 1;
        const bool ascending = table.ascending();
        std::stable_sort(rows.begin(), rows.end(),
                         [&](const scripting::ScriptInfo& a, const scripting::ScriptInfo& b) {
                             if (!byState) {
                                 const int c = _stricmp(a.name.c_str(), b.name.c_str());
                                 return ascending ? c < 0 : c > 0;
                             }
                             // State sorts by lifecycle, not alphabetically:
                             // a user sorting by state wants the broken ones
                             // together, and "Error" first ascending is that.
                             return ascending
                                        ? static_cast<int>(a.state) < static_cast<int>(b.state)
                                        : static_cast<int>(a.state) > static_cast<int>(b.state);
                         });
    }

    if (table.begin()) {
        for (const scripting::ScriptInfo& info : rows) {
            ImGui::PushID(info.name.c_str());
            if (table.nextRow()) {
                const float nameWidth = table.nextColumn(0);
                // E-8's counterpart for the list: a long script name is
                // ellipsised with the full name on hover rather than clipped.
                const std::string shown = ellipsize(info.name, nameWidth);
                if (ImGui::Selectable(shown.c_str(), info.name == context.selectedScript,
                                      ImGuiSelectableFlags_None, ImVec2(nameWidth, 0.0f))) {
                    context.selectedScript = info.name;
                    confirmDelete_ = false;
                }
                if (shown != info.name && ImGui::IsItemHovered()) {
                    setTooltip(info.name);
                }
                static_cast<void>(table.nextColumn(1));
                if (info.state == scripting::ScriptState::Running) {
                    badge("running", StatusKind::Running);
                } else if (info.state == scripting::ScriptState::Error) {
                    badge("error", StatusKind::Error);
                } else if (info.state == scripting::ScriptState::Stopped) {
                    badge("stopped", StatusKind::Idle);
                } else {
                    badge("loaded", StatusKind::Neutral);
                }
            }
            ImGui::PopID();
        }
    }
    table.end();
}

void ScriptPanel::drawEditor(PanelContext& context) {
    core::AppContext& app = *context.app;
    scripting::LuaScript* script = app.scripts->find(context.selectedScript);
    if (script == nullptr) {
        mutedText("select a script");
        return;
    }

    const scripting::ScriptInfo info = script->info();
    // Mark the error line(s) in the buffer (PRD2 §7.3: errors shown like an
    // IDE). Recomputed every frame from the runtime's own message, so the marks
    // can never disagree with what Run reported.
    editor_.setDiagnostics(parseLuaDiagnostics(info.lastError));
    // Load the file into the buffer only when the selected script actually
    // CHANGES. This used to run every frame (the guard compared the pending
    // name, which is empty while nothing is pending), so setSource reloaded the
    // file over the buffer on every keystroke: the cursor jumped to 0 and the
    // typed character was discarded the moment it was entered.
    if (pendingSwitch_ != info.name) {
        if (editor_.dirty() && !loadedScript_.empty() && loadedScript_ != info.name) {
            pendingSwitch_ = info.name;
            confirmSwitch_ = true;
        } else if (loadedScript_ != info.name) {
            loadedScript_ = info.name;
            editor_.setSource(info.source);
        }
    }
    if (confirmSwitch_) {
        // Drawn over the editor rather than as a modal: a modal for this would
        // block the whole page, and the choice is about one buffer.
        ImGui::BeginDisabled();
        editor_.draw(info.name, ScriptEditor::Callbacks{}, isRunning(context));
        ImGui::EndDisabled();
        ImGui::Separator();
        coloredText("unsaved changes in " + loadedScript_, StatusKind::Warning);
        ImGui::SameLine();
        if (ImGui::SmallButton("Discard")) {
            loadedScript_ = info.name;
            editor_.setSource(info.source);
            pendingSwitch_.clear();
            confirmSwitch_ = false;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Save and open")) {
            const core::Status saved = app.scripts->saveScript(loadedScript_, editor_.source());
            if (saved.isOk()) {
                editor_.markSaved();
                loadedScript_ = info.name;
                editor_.setSource(info.source);
                status_ = "saved " + loadedScript_;
            } else {
                status_ = saved.error().toString();
            }
            pendingSwitch_.clear();
            confirmSwitch_ = false;
        }
        drawBotBinding(context);
        return;
    }

    if (!info.lastError.empty()) {
        coloredText(info.lastError, StatusKind::Error);
    }

    // The unsaved marker gets its own status row above the editor. It used to
    // SameLine() into whatever item preceded it, which (with no error line) was
    // the toolbar, so it dragged the editor down and pushed the layout around.
    if (editor_.dirty()) {
        coloredText(loadedScript_ + "  *unsaved", StatusKind::Warning);
        setTooltip("The buffer differs from the file. Run would execute the file, Ctrl+S saves it.");
    } else if (!loadedScript_.empty()) {
        mutedText(loadedScript_);
    }

    editor_.draw(info.name, ScriptEditor::Callbacks{}, isRunning(context));
    // Ctrl+S inside the editor reports the intent; save here, where the
    // ScriptManager is reachable.
    if (editor_.consumeSaveRequest() && !loadedScript_.empty()) {
        const core::Status saved = app.scripts->saveScript(loadedScript_, editor_.source());
        if (saved.isOk()) {
            editor_.markSaved();
            status_ = "saved " + loadedScript_;
        } else {
            status_ = saved.error().toString();
        }
    }
    drawBotBinding(context);
}

void ScriptPanel::drawBotBinding(PanelContext& context) {
    core::AppContext& app = *context.app;
    scripting::LuaScript* script = app.scripts->find(context.selectedScript);
    if (script == nullptr) {
        return;
    }

    ImGui::Separator();
    sectionHeader("Bot binding");
    if (app.bots == nullptr || app.bots->count() == 0) {
        mutedText("no bots to bind to");
        return;
    }

    std::vector<std::string> names;
    std::vector<uint32_t> ids;
    for (sylphie::bot::Bot* bot : app.bots->all()) {
        names.push_back(bot->name());
        ids.push_back(bot->id());
    }
    std::string boundName;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == script->botId()) {
            boundName = names[i];
            break;
        }
    }
    const bool comboVisible =
        ImGui::BeginCombo("##bindbot", boundName.empty() ? "none" : boundName.c_str());
    if (comboVisible) {
        if (ImGui::Selectable("none", script->botId() == 0)) {
            static_cast<void>(app.scripts->bindBot(context.selectedScript, 0));
        }
        for (size_t i = 0; i < names.size(); ++i) {
            if (ImGui::Selectable(names[i].c_str(), ids[i] == script->botId())) {
                static_cast<void>(app.scripts->bindBot(context.selectedScript, ids[i]));
            }
        }
        ImGui::EndCombo();
    }
}

} // namespace sylphie::ui
