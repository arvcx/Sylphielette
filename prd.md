# Zephyr — UI/UX Refinement PRD

**Version:** 1.0  
**Project:** Zephyr Windows Desktop Application  
**Technology:** C++20, Dear ImGui, MSVC, Windows  
**Primary viewport:** 1100 × 700 px  
**Document type:** Product Requirements Document  
**Objective:** Production-ready UI/UX improvements without breaking existing functionality.

---

## 1. Project Overview

Zephyr is a Windows desktop application for managing Growtopia bots, network connections, Lua scripts, proxies, and game-related data.

The existing application already has an established dark visual identity. This project focuses on refining that interface rather than replacing it.

### Primary objectives

1. Improve visual consistency across all application pages.
2. Optimize information density for a 1100 × 700 window.
3. Improve text readability, spacing, and alignment.
4. Reduce unnecessary empty space and visual clutter.
5. Improve navigation and action discoverability.
6. Preserve existing functionality and workflows.
7. Maintain smooth ImGui rendering and low overhead.

### Non-goals

- Rewriting the application architecture.
- Replacing Dear ImGui.
- Redesigning the entire application from scratch.
- Modifying Growtopia networking protocols.
- Rewriting Lua execution logic.
- Changing bot authentication or persistence formats.
- Adding unnecessary animations or visual effects.

---

## 2. Global Design Requirements

### 2.1 Window and Layout

The primary target is a **1100 × 700 client viewport**.

Requirements:

- All essential controls must remain accessible at 1100 × 700.
- Support larger window sizes without awkward stretching.
- Use flexible layouts instead of excessive hardcoded coordinates.
- Preserve minimum usable widths for important controls.
- Use scrolling when content cannot fit vertically.
- Avoid horizontal overflow of primary navigation.
- Do not allow panels to overlap.
- Do not introduce unnecessary nested scrollbars.
- Keep the status bar visible.

For tables containing many columns, horizontal scrolling is acceptable when needed. Data must not be hidden silently.

The implementation must distinguish between Windows outer-window dimensions and the actual ImGui content viewport.

### 2.2 Design Tokens

Introduce or consolidate centralized design tokens.

Suggested starting values:

| Token | Value |
|---|---|
| Main background | #101014 |
| Panel background | #19191F |
| Elevated surface | #24242D |
| Border | #34343F |
| Primary text | #F0F0F4 |
| Secondary text | #B0B0BD |
| Accent | #7C91F7 |
| Success | #36C987 |
| Warning | #E4AE57 |
| Error | #EF6576 |
| Base font | 15 px |
| Compact font | 13 px |
| Standard spacing | 8 px |
| Section spacing | 12–16 px |
| Panel padding | 12 px |
| Standard corner radius | 6 px |

These values are starting recommendations, not mandatory replacements.

Preserve the existing Zephyr theme where it already works well.

Use consistent visual hierarchy and verify contrast.

### 2.3 Typography

- Establish consistent primary, secondary, and muted text styles.
- Avoid using very low-contrast text for important information.
- Keep headings distinguishable from ordinary labels.
- Prevent unnecessary text truncation.
- Provide tooltips for genuinely truncated values.
- Use appropriate monospaced typography in code and logs.
- Account for Windows DPI scaling.

### 2.4 Buttons and Inputs

Standardize:

- Button heights.
- Horizontal and vertical padding.
- Corner radius.
- Hover and active states.
- Disabled states.
- Input field heights.
- Dropdown sizing.
- Icon alignment.

Establish button variants:

**Primary:** Main action in the current context.

**Secondary:** Standard supporting action.

**Ghost:** Low-priority utility action.

**Destructive:** Delete or remove actions.

Do not use identical visual emphasis for every button.

### 2.5 Navigation

The current two-row navigation must be refined.

Requirements:

- Maintain access to all existing pages.
- Improve visual grouping.
- Make the active page immediately recognizable.
- Keep icons and text consistently aligned.
- Preserve navigation state.
- Avoid unnecessary navigation complexity.
- Do not automatically replace the header with a sidebar.

Evaluate improvements to the existing navigation before proposing structural changes.

### 2.6 Global Status Bar

The status bar should consistently display relevant information such as:

- Selected bot and state.
- Total bot count.
- Online bot count.
- Bots currently in worlds.

Avoid redundant status messages.

Use consistent alignment and spacing across every page.

---

## 3. Page-Specific Requirements

### 3.1 Bots — Priority P1

Current issues:

- Unbalanced information and movement panels.
- Weak grouping of Walk to, Join, and Say actions.
- Excessive unused space.
- Some explanatory text wraps awkwardly.

Requirements:

1. Preserve the bot list sidebar.
2. Maintain search, selection, add, delete, start, and stop operations.
3. Improve the balance of Bot Information and Movement panels.
4. Group movement and world actions logically.
5. Improve readability of bot status and metadata.
6. Keep controls accessible at 1100 × 700.
7. Maintain existing sub-tabs and their functionality.
8. Preserve disabled-state logic.

**Acceptance criteria:** Users can identify the selected bot, connection state, and primary available actions without scanning unrelated controls.

### 3.2 Overview — Priority P1

Current issues:

- Bot names are unnecessarily truncated.
- Maintenance actions compete with primary content.
- Table width allocation is suboptimal.

Requirements:

1. Prioritize the bot overview table.
2. Improve column sizing and resizing.
3. Preserve sorting and filtering behavior where implemented.
4. Group maintenance actions in a less visually dominant area.
5. Keep selected-bot details visible and readable.
6. Preserve existing status metrics.
7. Avoid introducing redundant controls.

**Acceptance criteria:** Important bot information remains readable, and maintenance actions do not dominate the page.

### 3.3 Executor — Priority P2

Current strengths:

- Good editor-to-sidebar proportions.
- Clear separation between script list and editor.

Requirements:

1. Preserve the current overall editor layout.
2. Improve script filename and state presentation.
3. Make Run the most discoverable execution action.
4. Differentiate Save, Delete, Error, and Console actions.
5. Preserve syntax highlighting and editor interactions.
6. Preserve hot reload behavior.
7. Maintain script selection and file operations.
8. Improve feedback for unsaved changes if existing state supports it.

**Acceptance criteria:** The code editor remains the dominant element, and all script operations remain accessible.

### 3.4 Console — Priority P2

Requirements:

1. Improve filter toolbar organization.
2. Clearly label maximum log-line configuration.
3. Preserve pause, clear, filtering, and source selection.
4. Maintain efficient rendering for large log volumes.
5. Improve empty states.
6. Preserve log coloring and severity distinctions where supported.
7. Do not introduce unnecessary per-frame allocations.

**Acceptance criteria:** Filters are understandable, and log viewing remains responsive.

### 3.5 Proxy — Priority P1

Current issues:

- Dense toolbar.
- Excessive table truncation.
- Weak distinction between maintenance and primary actions.
- Health-check section feels cramped.

Requirements:

1. Improve column-width distribution.
2. Enable resizing and horizontal scrolling where appropriate.
3. Preserve visibility of host, port, username, country, and status.
4. Show full truncated values through tooltips or another appropriate mechanism.
5. Keep credentials masked by default.
6. Group import, cleanup, testing, and configuration actions.
7. Improve health-check spacing and organization.
8. Preserve existing proxy validation and testing logic.
9. Avoid exposing passwords in logs or tooltips.

**Acceptance criteria:** Users can inspect and manage proxies without losing access to important values.

### 3.6 Switch — Priority P1

Requirements:

1. Fix truncated table headings.
2. Improve bot-name readability.
3. Clearly distinguish selected, connected, disconnected, and error states.
4. Do not use error-red for normal direct connections.
5. Preserve connect-all, disconnect-all, and per-bot actions.
6. Maintain efficient rendering with many bots.
7. Keep table column sizing consistent.

**Acceptance criteria:** Normal connection configurations cannot easily be mistaken for errors.

### 3.7 Database — Priority P1

Current issues:

- Large unused region on the right.
- Item metadata concentrated in a narrow area.
- Preview size is relatively small.

Requirements:

1. Improve master-detail layout.
2. Keep the item list searchable and scrollable.
3. Use available space more effectively.
4. Improve item preview presentation.
5. Organize item metadata into readable groups.
6. Preserve all item properties and existing filters.
7. Maintain efficient performance with large item datasets.
8. Preserve sprite loading and caching behavior.

**Acceptance criteria:** The selected item and its important properties are clearly visible without excessive unused space.

### 3.8 GrowScan — Priority P2

Requirements:

1. Preserve the current clean empty-state design.
2. Improve guidance when no bot is connected or in a world.
3. Offer contextual navigation to relevant functionality where feasible.
4. Preserve existing scan functionality.
5. Maintain consistent status and error messaging.

**Acceptance criteria:** Users understand why scanning is unavailable and what they can do next.

### 3.9 Other Pages

Inspect World, Players, and any remaining tabs or dialogs not represented in the screenshots.

Apply global standards without assuming these pages have the same problems.

---

## 4. Interaction and State Requirements

Every important component must have appropriate visual states:

- Default
- Hovered
- Active
- Selected
- Disabled
- Loading or busy, when supported
- Success
- Warning
- Error

Do not invent application states or simulate successful operations.

Dangerous or irreversible operations should use the application's existing confirmation conventions where appropriate.

Empty states must explain the situation accurately.

Status indicators must use color and readable text or icons, not color alone.

---

## 5. Technical Implementation Requirements

### Dear ImGui

- Prefer existing project abstractions and styling helpers.
- Centralize reusable UI constants.
- Avoid unnecessary new dependencies.
- Use ImGui tables appropriately.
- Support column resizing where beneficial.
- Ensure Begin/End and BeginTable/EndTable pairs are correct.
- Use proper ID scoping for repeated widgets.
- Avoid unnecessary allocations inside rendering loops.
- Avoid persistent UI state stored in inappropriate local variables.
- Preserve font and texture resource lifetimes.
- Respect the application's existing DPI handling.

### C++ and MSVC

- Preserve the existing C++ standard.
- Preserve Release and Debug build configurations.
- Do not introduce compiler warnings unnecessarily.
- Do not alter unrelated networking or threading code.
- Keep changes focused and reviewable.

### Performance

The UI refinement must not introduce:

- Noticeable rendering regressions.
- Excessive per-frame heap allocations.
- Blocking operations on the UI thread.
- Unnecessary resource recreation.
- Unbounded memory growth.
- Excessive CPU usage while idle.

---

## 6. Implementation Phases

### Phase 0 — Audit

- Inspect the existing UI architecture.
- Locate page renderers and styling definitions.
- Identify reusable components.
- Identify layout constraints.
- Document risks and dependencies.
- Establish a baseline build.

### Phase 1 — Global Design System

- Normalize spacing and typography.
- Improve color semantics.
- Standardize buttons and inputs.
- Refine navigation.
- Standardize status bar and panel styling.

### Phase 2 — High-Priority Pages

Refine in this order:

1. Bots
2. Proxy
3. Overview
4. Switch
5. Database

### Phase 3 — Secondary Pages

Refine:

1. Executor
2. Console
3. GrowScan
4. Remaining screens and dialogs

### Phase 4 — Verification

- Build Debug x64.
- Build Release x64 where available.
- Validate at 1100 × 700.
- Validate at a larger window size.
- Check clipping and overflow.
- Verify mouse interactions.
- Verify existing operations.
- Review visual consistency.
- Document remaining issues.

---

## 7. Definition of Done

The project is considered complete when:

- All targeted pages have been reviewed.
- No essential control is inaccessible at the target viewport.
- Important text is readable or accessible through appropriate disclosure.
- No unintended widget overlap exists.
- Navigation is consistent.
- Status colors have clear meanings.
- Core workflows remain functional.
- Existing saved data remains compatible.
- The project builds successfully.
- Visual regressions have been reviewed.
- All known unresolved issues are documented.

A successful build alone does not prove that UI behavior is correct.

---

## 8. Required Deliverables

The implementing agent must provide:

1. Summary of changes by phase.
2. List of modified files.
3. Explanation of major design decisions.
4. Build and verification results.
5. Screenshots or visual evidence when available.
6. Known limitations.
7. Remaining recommendations.

**Final principle:** Refine Zephyr into a polished, efficient desktop application without sacrificing its current identity, features, or runtime performance.
