#pragma once

// Script panel: the Executor page. Script picker in the sub-toolbar, editor in
// the middle, lifecycle actions in the bottom action bar.

#include "UI/Components/ScriptEditor.hpp"
#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class ScriptPanel {
public:
    void draw(PanelContext& context);

private:
    void drawActions(PanelContext& context);
    void drawList(PanelContext& context);
    /// The hot-reload toggle (PRD2 F-44).
    void drawHotReload(PanelContext& context);
    void drawEditor(PanelContext& context);
    void drawBotBinding(PanelContext& context);
    void createScript(PanelContext& context);

    [[nodiscard]] bool isRunning(PanelContext& context) const;

    ScriptEditor editor_;
    /// The script whose source is in the editor buffer. Compared against the
    /// selection to decide whether a reload would discard typing.
    std::string loadedScript_;
    /// The script the user is trying to switch to while the buffer is dirty, and
    /// whether that question is still on screen (PRD E-10). Kept as state because
    /// draw() cannot return a choice.
    std::string pendingSwitch_;
    bool confirmSwitch_ = false;
    std::string newScriptName_;
    std::string status_;

    /// Pending confirmation for the destructive action bar button.
    bool confirmDelete_ = false;

    /// Whether the script list column is shown. Toggled from the toolbar so the
    /// editor can take the whole width when the user is actually writing code
    /// rather than switching files; the list otherwise costs a fixed 250px that
    /// made the editor feel cramped.
    bool showList_ = true;
};

} // namespace sylphie::ui
