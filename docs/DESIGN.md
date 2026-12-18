# DESIGN.md — yummer hub

Visual system for the hub. Everything drawn on screen goes through two channels only.

| Channel | What it is | Written by |
|---|---|---|
| `clr->*` | `ImColor` palette that custom widgets paint with | `c_theme::apply()` |
| `var->style` | `colors[style_col_*]` table + geometry scalars | `c_theme::apply()` |

If a widget needs a color, it picks a ramp rung. If it invents its own fill, the panel starts looking pasted together — that is the number-one visual bug here.

---

## 1. Ramps

### Surfaces (dark / light)

`c_theme::surface_dark(level)` / `surface_light(level)`  
Levels 0-5, dark to light. Use: 0 base, 1 panel, 2 input/bg, 3 control, 4 hover, 5 active.

Rule of thumb:
- `surface_dark(0-1)` = window/panel background
- `surface_dark(2)` = input/child background
- `surface_dark(3-4)` = control/hover
- `surface_light(...)` = text/borders on dark surfaces (per theme)

### Accent ramp

`c_theme::accent(t)` where `t` is 0..1 (soft -> strong).  
Used for active states, sliders, check marks, focus, selection.

---

## 2. Palette (`clr->`)

Core tokens (names as in code): `accent`, `accent_soft`, `bg`, `panel`, `panel_alt`, `input`, `stroke`, `stroke_soft`, `text`, `text_muted`, plus widget-specific tokens (button, slider, checkbox, scrollbar, notify, picker, etc.).

Guideline: pick the closest existing token before adding a new one. New token only when a widget truly needs a distinct semantic color.

---

## 3. Geometry (`var->style`)

Single source of truth for rounding/padding/borders/sizes (`window_padding`, `frame_padding`, `item_spacing`, `window_rounding`, `frame_rounding`, `grab_rounding`, `scrollbar_size`, `frame_border_size`, etc.). Widgets read these instead of hardcoding sizes.

---

## 4. Custom widgets

Located under `framework/widgets/`. They draw with ImGui draw lists but take colors/metrics from the theme (`clr->`, `var->style`). Behavior/animation state lives in widget state (see `framework/settings/elements.h`), not in the theme.

Conventions:
- Hover/active come from the same ramp (no random one-off colors).
- Text uses `clr->text` / `clr->text_muted`.
- Borders use `clr->stroke` / `clr->stroke_soft`.
- Accent-driven controls use `accent()` ramp.

---

## 5. Background / image

The optional background image is loaded from disk (stb_image), uploaded as a DX11 SRV, and drawn behind the UI. Settings: enabled, path, opacity, speed, gamma, brightness, tint, scrim.  
The file picker runs on its own thread (it used to be modal inside the render loop and would freeze the overlay while open).

**Persistence:** `bg_img_enabled`, `bg_img_path`, `bg_img_opacity`, `bg_img_speed`, `bg_img_gamma`, `bg_img_bright`, `bg_img_tint_x/y/z`, `bg_img_scrim` (saved with the UI config).

---

## 6. Rules (to keep the look consistent)

- No hardcoded ad-hoc RGBA in widgets when a palette/ramp token exists.
- New visual feature = pick token first, then add token if missing, then wire in `apply()`.
- Keep hover/active/disabled states consistent across widgets.
- Prefer readable contrast over decoration; the overlay sits on top of a game frame.