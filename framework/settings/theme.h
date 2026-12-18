#pragma once
#include "../headers/includes.h"

/*
 *  theme.h — design token layer for the yummer hub
 *
 *  One skin is one complete visual system: surface ramp, stroke ramp, type
 *  ramp, accent ramp, semantic states, geometry. Every framework widget paints
 *  from exactly two sources — clr->* (the ImColor palette) and var->style
 *  (the colour table plus geometry scalars). c_theme::apply() rewrites both in
 *  one pass, so a whole-hub reskin costs one call and touches zero widgets.
 *
 *  Surface ramp is ordered back-to-front, never by role:
 *      root < panel < inset < raised < hover < active
 *  Anything drawn on top of something else must sit higher in the ramp. A
 *  widget that invents its own fill instead of picking a rung is the source of
 *  every "why does this panel look pasted on" bug — pick a rung.
 */

struct ui_skin_tokens
{
	// surfaces, back to front
	c_col surface_root;      // app background, behind everything
	c_col surface_panel;     // group / section body
	c_col surface_inset;     // wells: text fields, logs, list bodies
	c_col surface_raised;    // resting widget frame
	c_col surface_hover;     // widget frame under cursor
	c_col surface_active;    // widget frame while held / toggled
	c_col surface_overlay;   // popup, dropdown, tooltip

	// strokes
	c_col border_soft;       // 1px separators, panel outlines
	c_col border_strong;     // focus rings, table rules
	c_col shadow;            // window drop shadow (0 alpha kills it)

	// type ramp — three tiers only, plus a disabled state
	c_col text_high;         // headings, values, active labels
	c_col text_mid;          // body copy, descriptions
	c_col text_low;          // captions, metadata, hints
	c_col text_disabled;     // unavailable rows

	// accent ramp
	c_col accent;            // primary action, selected state, slider fill
	c_col accent_hover;      // accent under cursor
	c_col accent_ink;        // text/glyph drawn on top of a solid accent
	c_col accent_glow;       // accent at low alpha: tints, selected row bg

	// semantic
	c_col ok;
	c_col warn;
	c_col err;
};

struct ui_skin_metrics
{
	float window_rounding;
	float panel_rounding;
	float control_rounding;
	float border_size;
	float row_gap;          // vertical spacing between rows
	float scrollbar_rounding;
	float shadow_size;
	float window_alpha;     // 0..1 on the root surface
	bool  glass_sidebar;
};

struct ui_skin
{
	const char* name;
	const char* blurb;
	ui_skin_tokens tok;
	ui_skin_metrics met;
};

class c_theme
{
public:
	int count() const;
	const ui_skin& at(int index) const;
	const ui_skin& current() const;

	// Writes the skin into clr->*, var->style and (when a context exists)
	// ImGui::GetStyle(). Safe to call at any point after ImGui::CreateContext.
	void apply(int index);

	int index_of(const char* name) const;
	std::vector<std::string> names() const;
};

inline std::unique_ptr<c_theme> theme = std::make_unique<c_theme>();
