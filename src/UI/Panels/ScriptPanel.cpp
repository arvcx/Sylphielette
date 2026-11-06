#include "UI/Panels/ScriptPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cctype>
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

namespace zephyr::ui {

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

const char* scriptStateLabel(scripting::ScriptState state) {
    switch (state) {
    case scripting::ScriptState::Running:
        return "running";
    case scripting::ScriptState::Error:
        return "error";
    case scripting::ScriptState::Stopped:
        return "stopped";
    default:
        return "loaded";
    }
}

StatusKind scriptStateKind(scripting::ScriptState state) {
    switch (state) {
    case scripting::ScriptState::Running:
        return StatusKind::Running;
    case scripting::ScriptState::Error:
        return StatusKind::Error;
    case scripting::ScriptState::Stopped:
        return StatusKind::Idle;
    default:
        // "loaded" used to come back as StatusKind::Neutral, which colorFor()
        // renders in the plain `text` colour -- the same brightness as every
        // label on the row. On a list where every script sits in this state
        // most of the time, the badge stopped reading as a status at all: it
        // was just a bright white pill repeated eight times, as loud as the
        // file name next to it. "loaded" is a passive state (ready, not doing
        // anything) exactly like "stopped", so it now shares Idle's muted
        // colour -- quiet by default, so the cyan "running" badge is the thing
        // that actually draws the eye when a script is doing something.
        return StatusKind::Idle;
    }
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

    // Toolbar: which script is open, what it is doing, and the file-level
    // verbs. Creation moved into the list column, where a new file belongs, and
    // the bot binding moved up here, always visible: it used to sit under the
    // editor, which the editor's own height pushed off the page.
    if (beginToolbarRow("executor_toolbar")) {
        if (app.scripts == nullptr) {
            coloredText("Scripting unavailable", StatusKind::Error);
        } else {
            ensureSelectedScript(context, app);
            scripting::LuaScript* current = app.scripts->find(context.selectedScript);
            const ImGuiStyle& style = ImGui::GetStyle();
            constexpr float kFilesWidth = 96.0f;
            constexpr float kScanWidth = 72.0f;
            const float botLabelWidth = ImGui::CalcTextSize("Bot").x;
            const float comboWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.16f,
                                                120.0f, 180.0f);
            const float controlsWidth = kFilesWidth + kScanWidth + botLabelWidth + comboWidth +
                                        style.ItemSpacing.x * 5.0f;

            if (ImGui::BeginTable("##executor_toolbar_layout", 2,
                                  ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("##script_identity", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("##script_controls", ImGuiTableColumnFlags_WidthFixed,
                                        controlsWidth);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::AlignTextToFramePadding();
                if (context.selectedScript.empty()) {
                    mutedText("No scripts");
                } else {
                    float adornmentWidth = 0.0f;
                    if (current != nullptr) {
                        adornmentWidth += ImGui::CalcTextSize(
                            scriptStateLabel(current->info().state)).x +
                            style.FramePadding.x * 2.0f + style.ItemSpacing.x;
                    }
                    if (editor_.dirty()) {
                        adornmentWidth +=
                            ImGui::CalcTextSize("Unsaved changes").x + style.ItemSpacing.x;
                    }
                    const float nameWidth =
                        std::max(40.0f, ImGui::GetContentRegionAvail().x - adornmentWidth);
                    textEllipsized(context.selectedScript, nameWidth);
                    if (current != nullptr) {
                        ImGui::SameLine(0.0f, style.ItemSpacing.x);
                        badge(scriptStateLabel(current->info().state),
                              scriptStateKind(current->info().state));
                    }
                    if (editor_.dirty()) {
                        ImGui::SameLine(0.0f, style.ItemSpacing.x);
                        coloredText("Unsaved changes", StatusKind::Warning);
                    }
                }

                ImGui::TableSetColumnIndex(1);
                if (ImGui::Button(showList_ ? "Hide files" : "Files",
                                  ImVec2(kFilesWidth, 0.0f))) {
                    showList_ = !showList_;
                }
                setTooltip("Show or hide the script list so the editor can use the whole width");
                ImGui::SameLine(0.0f, style.ItemSpacing.x);
                if (ImGui::Button("Scan", ImVec2(kScanWidth, 0.0f))) {
                    static_cast<void>(app.scripts->scanScriptsDirectory());
                }
                setTooltip("Re-read scripts/ from disk");
                ImGui::SameLine(0.0f, style.ItemSpacing.x);
                drawBotBinding(context, comboWidth);
                ImGui::EndTable();
            }
        }
    }
    endToolbarRow();

    // Reserve the action bar so the editor never runs under it.
    const float barHeight = actionBarHeight() + ImGui::GetStyle().ItemSpacing.y;
    const bool pageVisible = beginPanelPage("executor", ImVec2(0.0f, -barHeight));

    if (pageVisible) {
        if (app.scripts == nullptr) {
            emptyState("scripting is not available");
        } else {
            // One line under the toolbar, always present: the last action's
            // result, or a summary when there is nothing to report. It used to
            // appear only when the file list was shown and only after something
            // had happened, which moved the layout under the cursor.
            if (!status_.empty()) {
                // A failed save used to be painted in the same grey as "nothing
                // to report". These messages carry their own words, so classify
                // the word rather than inventing a second status field on every
                // assignment.
                std::string lowered = status_;
                std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const bool failed =
                    lowered.find("error") != std::string::npos ||
                    lowered.find("fail") != std::string::npos ||
                    lowered.find("cannot") != std::string::npos ||
                    lowered.find("could not") != std::string::npos ||
                    lowered.find("invalid") != std::string::npos ||
                    lowered.find("denied") != std::string::npos;
                coloredText(status_, failed ? StatusKind::Error : StatusKind::Idle);
            } else {
                const std::vector<scripting::ScriptInfo> infos = app.scripts->infos();
                int running = 0;
                for (const scripting::ScriptInfo& info : infos) {
                    running += info.state == scripting::ScriptState::Running ? 1 : 0;
                }
                std::string summary = countLabel(static_cast<uint64_t>(infos.size()), "script");
                if (running > 0) {
                    summary += ", " + std::to_string(running) + " running";
                }
                if (app.scripts->hotReloads() > 0) {
                    summary += ", " + countLabel(formatCount(app.scripts->hotReloads()),
                                              app.scripts->hotReloads(), "hot reload");
                }
                if (editor_.dirty()) {
                    summary += ", unsaved changes";
                    coloredText(summary, StatusKind::Warning);
                } else {
                    mutedText(summary);
                }
            }

            if (!showList_) {
                // Files hidden: the editor takes the full width. The toggle in
                // the toolbar brings the list back; this is the "writing, not
                // browsing" mode.
                drawEditor(context);
            } else {
                const bool splitVisible = ImGui::BeginTable(
                    "##scriptsplit", 2, ImGuiTableFlags_SizingStretchProp,
                    ImVec2(0.0f, ImGui::GetContentRegionAvail().y));
                if (splitVisible) {
                    ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed, 238.0f);
                    ImGui::TableSetupColumn("##editor", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableNextColumn();
                    drawList(context);
                    ImGui::TableNextColumn();
                    drawEditor(context);
                    // Only when BeginTable() returned true; see DataTable::begin().
                    ImGui::EndTable();
                }
            }
        }
    }
    endPanelPage();

    drawActions(context);
}

void ScriptPanel::createScript(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (app.scripts == nullptr || newScriptName_.empty()) {
        status_ = newScriptName_.empty() ? "Type a script name first" : "Scripting unavailable";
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
        status_ = saved.isOk() ? "Created " + newScriptName_
                               : "Created in memory, but saving failed: " + saved.error().toString();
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
    bool remove = false;
    bool viewError = false;
    bool showConsole = false;

    if (beginActionBar("executor_actions")) {
        const ImGuiStyle& style = ImGui::GetStyle();
        // Widths are computed once. actionButton's buttonCount divides the
        // width *left* at each call, which shrinks after every SameLine(), and
        // the row also ends in a checkbox no button count can account for; so
        // the width is computed once, with the checkbox's own width set aside.
        // Console is duplicated as a top-level page, so on a narrow window it is
        // the one button that can give way; four buttons plus the checkbox fit
        // 720x480, five do not.
        const bool includeConsole = ImGui::GetContentRegionAvail().x >= 640.0f;
        const int kButtonCount = includeConsole ? 5 : 4;
        const float hotReloadWidth =
            ImGui::GetFrameHeight() + style.ItemSpacing.x + ImGui::CalcTextSize("Hot reload").x;
        const float buttonWidth =
            std::max(70.0f, (ImGui::GetContentRegionAvail().x - hotReloadWidth -
                             style.ItemSpacing.x * static_cast<float>(kButtonCount)) /
                                static_cast<float>(kButtonCount));
        // Run is the action this page exists for, so it is wider than the
        // equal share as well as Primary; the rest split what is left.
        const float runWidth = buttonWidth * 1.4f;
        const float otherWidth =
            std::max(70.0f, (ImGui::GetContentRegionAvail().x - hotReloadWidth - runWidth -
                             style.ItemSpacing.x * static_cast<float>(kButtonCount)) /
                                static_cast<float>(kButtonCount - 1));

        // E-13: Run on an unsaved buffer would run the file, not what is on
        // screen, and the difference is invisible until the script misbehaves.
        // The button stays enabled but the tooltip says what will happen, rather
        // than being disabled — the user may well mean "run the file".
        std::string runTooltip = running ? "Stop the running script" : "Run the selected script";
        if (!running && editor_.dirty()) {
            runTooltip =
                "Unsaved changes: running now executes the file on disk, not this buffer. "
                "Save first.";
        }

        run = actionButton(running ? icon::Stop : icon::Run, running ? "Stop" : "Run",
                           script != nullptr, runTooltip.c_str(), 0, runWidth,
                           ButtonVariant::Primary);
        ImGui::SameLine();
        save = actionButton(icon::Save, "Save", script != nullptr,
                            "Write the buffer back to disk", 0, otherWidth,
                            ButtonVariant::Secondary);
        ImGui::SameLine();
        remove = actionButton(icon::Delete, confirmDelete_ ? "Sure?" : "Delete",
                              script != nullptr,
                              confirmDelete_ ? "Click again to confirm removing this script"
                                             : "Remove the script",
                              0, otherWidth, ButtonVariant::Destructive);
        ImGui::SameLine();
        viewError = actionButton(icon::ViewError, "Error", script != nullptr,
                                 "Last error reported by the script", 0, otherWidth,
                                 ButtonVariant::Secondary);
        if (includeConsole) {
            ImGui::SameLine();
            showConsole = actionButton(icon::Console, "Console", true,
                                       "Open the Console page", 0, otherWidth,
                                       ButtonVariant::Quiet);
        }

        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        // Off by default (PRD2 F-44): silently restarting a script the user is
        // watching is surprising, and a broken edit should stop the script
        // rather than restart it in a loop. The reload counter it used to show
        // as a property row lived inside this fixed-height bar and was clipped;
        // it is part of the summary line above the split now.
        bool hotReload = app.scripts->hotReload();
        if (toggleSwitch("executor_hot_reload", "Hot reload", hotReload,
                         toggleSwitchWidth("Hot reload"))) {
            app.scripts->setHotReload(hotReload);
            status_ = hotReload ? "Hot reload on: editing the file will restart it"
                                : "Hot reload off";
        }
        if (ImGui::IsItemHovered()) {
            setTooltip("Reloads a running script when its file changes on disk. "
                       "Off by default: a script you are watching will not restart itself.");
        }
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
            status_ = "Running " + name + " from disk (unsaved changes were not run)";
        } else {
            const core::Status result =
                running ? app.scripts->stop(name) : app.scripts->run(name);
            status_ = result.isOk() ? (running ? "Stopped " + name : "Running " + name)
                                    : result.error().toString();
        }
    }
    if (save) {
        const core::Status result = app.scripts->saveScript(name, editor_.source());
        if (result.isOk()) {
            editor_.markSaved();
            status_ = "Saved " + name;
        } else {
            status_ = result.error().toString();
        }
    }
    if (remove) {
        if (confirmDelete_) {
            const core::Status result = app.scripts->removeScript(name);
            status_ = result.isOk() ? "Deleted " + name : result.error().toString();
            confirmDelete_ = false;
            if (result.isOk()) {
                context.selectedScript.clear();
                loadedScript_.clear();
            }
        } else {
            confirmDelete_ = true;
            status_ = "Press Delete again to confirm removing " + name;
        }
    }
    if (viewError) {
        const std::string error = script != nullptr ? script->info().lastError : std::string();
        status_ = error.empty() ? "No error reported by " + name : error;
    }
    if (showConsole) {
        // Console is a page of its own now, so this asks for the nav to move
        // rather than flipping a local sub-tab.
        context.requestPage = static_cast<int>(Page::Console);
    }
}

void ScriptPanel::drawList(PanelContext& context) {
    core::AppContext& app = *context.app;
    const ImGuiStyle& style = ImGui::GetStyle();

    searchInput("script_filter", scriptFilter_, "Filter scripts");
    // The create row lives at the bottom of the list: a new file belongs with
    // the files, not between Run and Delete in the page's action bar.
    const float createHeight = ImGui::GetFrameHeight() + style.ItemSpacing.y;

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
    if (!scriptFilter_.empty()) {
        rows.erase(std::remove_if(rows.begin(), rows.end(),
                                  [&](const scripting::ScriptInfo& info) {
                                      return info.name.find(scriptFilter_) == std::string::npos;
                                  }),
                   rows.end());
    }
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

    if (table.begin(ImVec2(0.0f, std::max(80.0f, ImGui::GetContentRegionAvail().y -
                                                      createHeight)))) {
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
                badge(scriptStateLabel(info.state), scriptStateKind(info.state));
            }
            ImGui::PopID();
        }
    }
    table.end();

    // Create, at the foot of the list. E-5: the button is refused while the
    // typed name cannot be a file name, and the tooltip says which rule it
    // broke (PRD G-9: a disabled control explains itself).
    const core::Status nameCheck = newScriptName_.empty()
                                       ? core::Status::ok()
                                       : scripting::LuaManager::validateScriptName(newScriptName_);
    const bool canCreate = !newScriptName_.empty() && nameCheck.isOk();
    constexpr float kCreateWidth = 86.0f;
    const float fieldWidth =
        std::max(80.0f, ImGui::GetContentRegionAvail().x - kCreateWidth - style.ItemSpacing.x);
    textField("new_script_name", newScriptName_, "New script name", 0, fieldWidth);
    setTooltip("the name for the script Create makes");
    ImGui::SameLine();
    ImGui::BeginDisabled(!canCreate);
    if (ImGui::Button("Create", ImVec2(kCreateWidth, 0.0f))) {
        createScript(context);
    }
    ImGui::EndDisabled();
    // A disabled item is not hovered by default; this is the one that has to be.
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled |
                             ImGuiHoveredFlags_DelayShort)) {
        std::string createHint;
        if (newScriptName_.empty()) {
            createHint = "type a name for the new script";
        } else if (nameCheck.isOk()) {
            createHint = "create the script named in this field";
        } else {
            createHint = nameCheck.error().message();
        }
        ImGui::BeginTooltip();
        ImGui::TextUnformatted(createHint.c_str());
        ImGui::EndTooltip();
    }
}

void ScriptPanel::drawEditor(PanelContext& context) {
    core::AppContext& app = *context.app;
    scripting::LuaScript* script = app.scripts->find(context.selectedScript);
    if (script == nullptr) {
        mutedText("Select a script");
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
        // The decision comes FIRST. It used to be drawn under a full-height
        // editor, so the Discard/Save buttons were below the page and the only
        // visible thing was a disabled buffer. The editor stays below (disabled)
        // as context, but the choice is reachable without scrolling anything.
        coloredText("Unsaved changes in " + loadedScript_, StatusKind::Warning);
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
                status_ = "Saved " + loadedScript_;
            } else {
                status_ = saved.error().toString();
            }
            pendingSwitch_.clear();
            confirmSwitch_ = false;
        }
        ImGui::Separator();
        ImGui::BeginDisabled();
        editor_.draw(info.name, ScriptEditor::Callbacks{}, isRunning(context));
        ImGui::EndDisabled();
        return;
    }

    if (!info.lastError.empty()) {
        coloredText(info.lastError, StatusKind::Error, true);
    }

    editor_.draw(info.name, ScriptEditor::Callbacks{}, isRunning(context));
    // Ctrl+S inside the editor reports the intent; save here, where the
    // ScriptManager is reachable.
    if (editor_.consumeSaveRequest() && !loadedScript_.empty()) {
        const core::Status saved = app.scripts->saveScript(loadedScript_, editor_.source());
        if (saved.isOk()) {
            editor_.markSaved();
            status_ = "Saved " + loadedScript_;
        } else {
            status_ = saved.error().toString();
        }
    }
}

void ScriptPanel::drawBotBinding(PanelContext& context, float comboWidth) {
    core::AppContext& app = *context.app;
    scripting::LuaScript* script = app.scripts->find(context.selectedScript);
    if (script == nullptr) {
        return;
    }

    std::vector<std::string> names;
    std::vector<uint32_t> ids;
    if (app.bots != nullptr) {
        for (zephyr::bot::Bot* bot : app.bots->all()) {
            names.push_back(bot->name());
            ids.push_back(bot->id());
        }
    }
    std::string boundName = "None";
    for (size_t i = 0; i < ids.size(); ++i) {
        if (ids[i] == script->botId()) {
            boundName = names[i];
            break;
        }
    }

    // In the toolbar row, always visible: under the editor it was the first
    // thing the editor's height pushed off the page.
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Bot");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::max(120.0f, comboWidth));
    if (ImGui::BeginCombo("##bindbot", boundName.c_str())) {
        if (ImGui::Selectable("None", script->botId() == 0)) {
            static_cast<void>(app.scripts->bindBot(context.selectedScript, 0));
        }
        for (size_t i = 0; i < names.size(); ++i) {
            if (ImGui::Selectable(names[i].c_str(), ids[i] == script->botId())) {
                static_cast<void>(app.scripts->bindBot(context.selectedScript, ids[i]));
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) {
        setTooltip("The bot this script drives. None means it is not bound to one.");
    }
}

} // namespace zephyr::ui
