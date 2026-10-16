#pragma once

// Icon glyphs, merged into the UI font from Font Awesome 6 Free Solid.
//
// The font is baked into the UI font atlas through MergeMode, so an icon is just
// a private-use codepoint rendered with the same face and weight as the label
// next to it. Every constant is the UTF-8 encoding of one codepoint, which means
// they can be concatenated into literals and handed straight to ImGui.

#include <imgui.h>

namespace sylphie::ui::icon {

inline constexpr char Bots[] = "\xEF\x95\x84";          // robot         U+F544
inline constexpr char User[] = "\xEF\x80\x87";         // user          U+F007
inline constexpr char UserGroup[] = "\xEF\x94\x80";     // user-group    U+F500
inline constexpr char List[] = "\xEF\x80\xBA";         // list          U+F03A
inline constexpr char ListCheck[] = "\xEF\x82\xAE";    // list-check    U+F0AE
inline constexpr char ListUl[] = "\xEF\x83\x8A";       // list-ul       U+F0CA
inline constexpr char Executor[] = "\xEF\x84\xA1";     // code          U+F121
inline constexpr char Proxy[] = "\xEF\x82\xAC";        // globe         U+F0AC
inline constexpr char Switch[] = "\xEF\x8D\xA3";       // repeat        U+F363
inline constexpr char Exchange[] = "\xEF\x8D\xA2";     // right-left    U+F362
inline constexpr char Database[] = "\xEF\x87\x80";     // database      U+F1C0
inline constexpr char World[] = "\xEF\x89\xB9";        // map           U+F279
inline constexpr char Settings[] = "\xEF\x80\x93";     // gear          U+F013
inline constexpr char Run[] = "\xEF\x81\x8B";          // play          U+F04B
inline constexpr char RunCircle[] = "\xEF\x85\x84";    // circle-play   U+F144
inline constexpr char Stop[] = "\xEF\x81\x8D";         // stop          U+F04D
inline constexpr char StopCircle[] = "\xEF\x8A\x8D";   // circle-stop   U+F28D
inline constexpr char Power[] = "\xEF\x80\x91";        // power-off     U+F011
inline constexpr char Save[] = "\xEF\x83\x87";         // floppy-disk   U+F0C7
inline constexpr char New[] = "\xEF\x85\x9B";          // file          U+F15B
inline constexpr char NewFile[] = "\xEF\x85\x9C";      // file-lines    U+F15C
inline constexpr char Delete[] = "\xEF\x87\xB8";       // trash         U+F1F8
inline constexpr char ViewError[] = "\xEF\x80\x82";    // magnifier     U+F002
inline constexpr char Console[] = "\xEF\x84\xA0";      // terminal      U+F120
inline constexpr char Warning[] = "\xEF\x81\xB1";      // exclamation   U+F071
inline constexpr char Info[] = "\xEF\x81\x9A";         // circle-info   U+F05A
inline constexpr char Error[] = "\xEF\x80\x8D";        // xmark         U+F00D
inline constexpr char Ok[] = "\xEF\x80\x8C";           // check         U+F00C
inline constexpr char Refresh[] = "\xEF\x80\xA1";      // rotate-right  U+F021
inline constexpr char Reload[] = "\xEF\x80\x9E";       // rotate-right  U+F01E
inline constexpr char Chart[] = "\xEF\x88\x81";        // chart-line    U+F201
inline constexpr char Wrench[] = "\xEF\x82\xAD";       // wrench        U+F0AD
inline constexpr char Chip[] = "\xEF\x8B\x9B";         // microchip     U+F2DB
inline constexpr char Folder[] = "\xEF\x81\xBB";       // folder        U+F07B
inline constexpr char Link[] = "\xEF\x83\x81";         // link          U+F0C1
inline constexpr char Clock[] = "\xEF\x80\x97";        // clock         U+F017
/// Sort arrows for the shared table header (PRD G-5). Both verified present in
/// assets/fonts/fa-solid-900.ttf by reading its cmap, not from memory.
inline constexpr char CaretDown[] = "\xEF\x83\x97";    // caret-down    U+F0D7
inline constexpr char CaretUp[] = "\xEF\x83\x98";      // caret-up      U+F0D8
inline constexpr char Question[] = "\xEF\x81\x99";     // circle-quest. U+F059
inline constexpr char Bolt[] = "\xEF\x83\xA7";         // bolt          U+F0E7
inline constexpr char Key[] = "\xEF\x82\x84";          // key           U+F084
inline constexpr char Shield[] = "\xEF\x84\xB2";       // shield        U+F132
inline constexpr char Copy[] = "\xEF\x83\x85";         // copy          U+F0C5
inline constexpr char SignOut[] = "\xEF\x82\x8B";      // sign-out      U+F08B
inline constexpr char WindowMinimize[] = "\xEF\x8B\x91"; // window-min    U+F2D1
inline constexpr char WindowMaximize[] = "\xEF\x8B\x90"; // window-max    U+F2D0
inline constexpr char WindowRestore[] = "\xEF\x8B\x92";  // window-restore U+F2D2

/// Glyph ranges every icon above needs, plus the tail of the private use area
/// so a codepoint that is not in the list above still has a slot.
const ImWchar* glyphRanges();

/// "icon + label" helper for menu entries and section titles. The result is
/// written into a per-call rotating buffer, so it is only valid until the next
/// eight calls (never store it).
const char* label(const char* glyph, const char* text);

/// Draws "icon + label" with a gap between them.
void text(const char* glyph, const char* text);

/// Same as text() but centres the pair on the current cursor line.
void textCentered(const char* glyph, const char* text);

/// Width the pair would occupy, for centring and equal-width layout.
ImVec2 labelSize(const char* glyph, const char* text);

} // namespace sylphie::ui::icon
