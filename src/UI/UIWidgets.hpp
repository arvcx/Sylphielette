#pragma once

// Shared widgets used by every panel.
//
// Keeping them here is what makes the panels look like one product instead of a
// dozen ImGui demos.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace sylphie::ui {

enum class StatusKind : uint8_t {
    Neutral = 0,
    Running,
    Success,
    Warning,
    Error,
    Idle,
};

/// Coloured dot plus optional label. Returns true on click.
bool statusDot(StatusKind kind, const std::string& label, bool interactive = false);

/// Small coloured dot only.
void statusDotSmall(StatusKind kind, const std::string& tooltip = {});

/// Dashboard stat tile: label, value, optional hint.
void statCard(const std::string& label, const std::string& value, const std::string& hint = {},
              StatusKind kind = StatusKind::Neutral);

/// Section title with a thin rule underneath.
void sectionHeader(const std::string& title, const std::string& hint = {});

/// Key/value row used in detail panels.
void keyValue(const std::string& key, const std::string& value, StatusKind kind = StatusKind::Neutral);

/// Left aligned label + right aligned value, like a properties table.
void propertyRow(const std::string& key, const std::string& value);

/// Badge / chip.
void badge(const std::string& text, StatusKind kind = StatusKind::Neutral);

/// Search input with a clear button. Returns true when the query changed.
bool searchInput(const std::string& id, std::string& query, const std::string& placeholder = "Search");

/// Single line text input bound to a std::string. Returns true when edited.
///
/// **Never call ImGui::InputText with a std::string's data() and capacity().**
/// ImGui writes into the buffer it is given and never updates the string's
/// size, so the text appears in the widget while `value.empty()` stays true and
/// whatever gates on the string — a disabled button, a validation check — sees
/// nothing was typed. Every panel that did that had a dead field, and it failed
/// silently: no error, no assertion, just a form that ignored you. This copies
/// in and out through a real buffer instead.
bool textField(const std::string& id, std::string& value,
               const std::string& placeholder = {},
               ImGuiInputTextFlags flags = 0,
               float width = -1.0f);

/// As textField, for a password: the same sync, rendered masked.
bool passwordField(const std::string& id, std::string& value,
                   const std::string& placeholder = "Password", float width = -1.0f);

/// Multi line text input bound to a std::string. Same sync, same reason.
bool textArea(const std::string& id, std::string& value, const ImVec2& size,
              ImGuiInputTextFlags flags = 0);

/// Filter combo over a string list.
bool combo(const std::string& id, std::string& selected, const std::vector<std::string>& options);

/// Text with a status colour.
void coloredText(const std::string& text, StatusKind kind);

/// Shortens `text` so it fits in `maxWidth`, ending in an ellipsis when it had
/// to cut (PRD G-6). Never returns more than `maxWidth` wide, and never returns
/// an empty string for non-empty input.
///
/// ImGui clips overflowing text at the widget edge with a hard cut, which loses
/// the part a user actually needs to tell two rows apart. Ellipsising instead
/// keeps the beginning, which is the part that identifies a name.
///
/// Measures with the current font, so callers must be inside a frame. `font` is
/// optional for callers that are drawing into a draw list rather than a widget.
std::string ellipsize(std::string_view text, float maxWidth, ImFont* font = nullptr);

/// Text drawn through ellipsize(), with the full text in a tooltip when it did
/// not fit. This is the default way to put a possibly-long value into a cell, a
/// list row or a label column.
void textEllipsized(std::string_view text, float maxWidth, StatusKind kind = StatusKind::Neutral);

/// TextEllipsized() across the space a widget actually has. Use inside an
/// InputText/Combo/Selectable whose content may be longer than the widget.
void textEllipsizedCurrent(std::string_view text, StatusKind kind = StatusKind::Neutral);

/// The colour coloredText() would use, for callers that draw their own text.
ImVec4 statusColor(StatusKind kind);

/// Muted helper text.
void mutedText(const std::string& text);

/// Monospace block (packet hex, script output).
void codeBlock(const std::string& text);

/// Monospace text, used by the console and the log views.
void monoText(const std::string& text);
void monoColoredText(const std::string& text, StatusKind kind);

/// A framed container with a title bar. endCard() must always be called.
bool beginCard(const std::string& id, const std::string& title = {}, ImVec2 size = ImVec2(0.0f, 0.0f));
void endCard();

/// Tooltip helper: call inside the if-block.
void setTooltip(const std::string& text);

/// Spinner + label for empty states. `glyph` defaults to the info icon and is
/// drawn centred above the title; pass a different one when the reason is more
/// specific (a warning triangle, a question mark).
void emptyState(const std::string& title, const std::string& hint = {},
                const char* glyph = nullptr);

/// Byte/second/number formatting helpers used across panels.
std::string formatBytes(uint64_t bytes);
std::string formatDuration(uint64_t milliseconds);
std::string formatCount(uint64_t value);

/// Opens the OS folder picker and returns the chosen directory, or an empty
/// string if the user cancelled. This exists because the app is elevated (PRD
/// v0.2 ADM-1/ADM-2) and Windows blocks drag-and-drop from a normal-integrity
/// Explorer onto an elevated window (UIPI), so dropping an install folder on
/// the window is not available and a picker is the only path (ADM-6).
///
/// Blocking: it runs its own modal message loop, so call it from a click
/// handler, never from a hot path.
std::string pickFolder();

} // namespace sylphie::ui
