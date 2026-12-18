#include "theme.h"

/*
 *  theme.cpp — skin table + apply pass
 *
 *  Values are authored in 0-255 sRGB. The ramps are deliberately tight: a
 *  surface step is 6-12 points of luminance, never more, or panels start
 *  reading as separate windows instead of layers of one body. Text tiers keep
 *  a 3:1 minimum against their own surface so nothing goes muddy on a bad
 *  panel, and accent_glow stays under 20% alpha so it tints rather than fills.
 */

static const ui_skin g_skins[] =
{
	// 0 — Lumin: the house look. Cool graphite with the lavender accent.
	{
		"Lumin", "Graphite surfaces, lavender accent",
		{
			c_col(25, 25, 28),    c_col(28, 28, 33),    c_col(21, 21, 24),
			c_col(33, 33, 40),    c_col(41, 41, 50),    c_col(48, 48, 58),
			c_col(32, 32, 38),
			c_col(35, 35, 44),    c_col(56, 56, 70),    c_col(0, 0, 0, 120),
			c_col(236, 236, 244), c_col(112, 112, 130), c_col(84, 84, 100),
			c_col(68, 68, 84),
			c_col(176, 180, 255), c_col(198, 201, 255), c_col(22, 22, 30),
			c_col(176, 180, 255, 34),
			c_col(94, 222, 160),  c_col(255, 196, 102), c_col(255, 99, 110),
		},
		{ 12.f, 10.f, 7.f, 1.f, 4.f, 9.f, 18.f, 0.97f, false }
	},

	// 1 — Obsidian: Nothing-style OLED. True black body, red dot accent.
	{
		"Obsidian", "OLED black, Nothing red accent",
		{
			c_col(0, 0, 0),       c_col(8, 8, 8),        c_col(5, 5, 5),
			c_col(16, 16, 16),    c_col(25, 25, 25),     c_col(33, 33, 33),
			c_col(12, 12, 12),
			c_col(26, 26, 26),    c_col(44, 44, 44),     c_col(0, 0, 0, 190),
			c_col(255, 255, 255), c_col(138, 138, 138),  c_col(96, 96, 96),
			c_col(62, 62, 62),
			c_col(215, 25, 33),   c_col(240, 48, 56),    c_col(255, 255, 255),
			c_col(215, 25, 33, 32),
			c_col(76, 217, 100),  c_col(255, 176, 32),   c_col(255, 61, 61),
		},
		{ 6.f, 6.f, 4.f, 1.f, 4.f, 6.f, 14.f, 1.00f, false }
	},

	// 2 — Graphite: Vercel mono. Black on black, white accent, no colour.
	{
		"Graphite", "Monochrome, white accent",
		{
			c_col(0, 0, 0),       c_col(10, 10, 10),     c_col(6, 6, 6),
			c_col(18, 18, 18),    c_col(28, 28, 28),     c_col(36, 36, 36),
			c_col(12, 12, 12),
			c_col(30, 30, 30),    c_col(54, 54, 54),     c_col(0, 0, 0, 180),
			c_col(255, 255, 255), c_col(160, 160, 160),  c_col(112, 112, 112),
			c_col(76, 76, 76),
			c_col(255, 255, 255), c_col(218, 218, 218),  c_col(10, 10, 10),
			c_col(255, 255, 255, 22),
			c_col(255, 255, 255), c_col(210, 210, 210),  c_col(255, 90, 90),
		},
		{ 4.f, 4.f, 3.f, 1.f, 3.f, 4.f, 12.f, 1.00f, false }
	},

	// 3 — Aurora: violet glass. Translucent panel, the only skin with alpha body.
	{
		"Aurora", "Violet glass, translucent panels",
		{
			c_col(17, 14, 26),    c_col(23, 19, 35),     c_col(14, 11, 22),
			c_col(31, 26, 46),    c_col(41, 34, 60),     c_col(50, 41, 72),
			c_col(27, 22, 40),
			c_col(46, 38, 66),    c_col(66, 54, 94),     c_col(8, 4, 18, 150),
			c_col(244, 240, 255), c_col(172, 162, 202),  c_col(132, 122, 160),
			c_col(96, 88, 120),
			c_col(178, 130, 255), c_col(202, 162, 255),  c_col(24, 16, 40),
			c_col(178, 130, 255, 44),
			c_col(120, 230, 190), c_col(255, 200, 120),  c_col(255, 110, 140),
		},
		{ 14.f, 12.f, 8.f, 1.f, 5.f, 10.f, 22.f, 0.93f, true }
	},

	// 4 — Ember: warm dark. Amber accent, brown-black body, soft edges.
	{
		"Ember", "Warm brown-black, amber accent",
		{
			c_col(22, 17, 14),    c_col(28, 22, 18),     c_col(17, 13, 11),
			c_col(36, 29, 24),    c_col(46, 37, 30),     c_col(56, 45, 37),
			c_col(30, 24, 20),
			c_col(48, 38, 31),    c_col(70, 56, 45),     c_col(0, 0, 0, 140),
			c_col(250, 240, 230), c_col(176, 156, 140),  c_col(132, 114, 100),
			c_col(96, 82, 71),
			c_col(255, 163, 72),  c_col(255, 186, 112),  c_col(32, 20, 10),
			c_col(255, 163, 72, 40),
			c_col(140, 210, 140), c_col(255, 200, 110),  c_col(240, 96, 84),
		},
		{ 12.f, 10.f, 7.f, 1.f, 4.f, 8.f, 20.f, 0.97f, false }
	},

	// 5 — Frost: cool blue-grey, the calm one. Lowest contrast delta, easiest
	//     to read for hours, worst for screenshots.
	{
		"Frost", "Cool slate, soft blue accent",
		{
			c_col(16, 20, 24),    c_col(21, 26, 31),     c_col(12, 16, 19),
			c_col(28, 34, 41),    c_col(36, 44, 52),     c_col(45, 54, 64),
			c_col(25, 30, 36),
			c_col(38, 46, 55),    c_col(56, 68, 80),     c_col(0, 0, 0, 130),
			c_col(236, 244, 250), c_col(148, 166, 180),  c_col(110, 126, 140),
			c_col(82, 96, 110),
			c_col(136, 192, 208), c_col(160, 212, 226),  c_col(14, 18, 22),
			c_col(136, 192, 208, 38),
			c_col(120, 205, 160), c_col(230, 200, 130),  c_col(230, 110, 120),
		},
		{ 10.f, 9.f, 6.f, 1.f, 4.f, 8.f, 16.f, 0.97f, false }
	},

	// 6 — Terminal: green phosphor on near-black. Square corners, no shadow.
	{
		"Terminal", "Phosphor green, square corners",
		{
			c_col(4, 6, 4),       c_col(7, 11, 8),       c_col(3, 5, 3),
			c_col(12, 18, 13),    c_col(18, 26, 19),     c_col(24, 34, 25),
			c_col(9, 13, 10),
			c_col(22, 32, 22),    c_col(34, 50, 34),     c_col(0, 0, 0, 0),
			c_col(200, 255, 210), c_col(108, 160, 118),  c_col(78, 120, 86),
			c_col(54, 80, 58),
			c_col(51, 255, 102),  c_col(110, 255, 150),  c_col(2, 10, 4),
			c_col(51, 255, 102, 28),
			c_col(51, 255, 102),  c_col(255, 205, 60),   c_col(255, 70, 70),
		},
		{ 2.f, 2.f, 2.f, 1.f, 3.f, 2.f, 0.f, 1.00f, false }
	},
};

static const int g_skin_count = static_cast<int>(sizeof(g_skins) / sizeof(g_skins[0]));

int c_theme::count() const
{
	return g_skin_count;
}

const ui_skin& c_theme::at(int index) const
{
	if (index < 0 || index >= g_skin_count)
		index = 0;
	return g_skins[index];
}

const ui_skin& c_theme::current() const
{
	return at(var ? var->gui.theme_index : 0);
}

int c_theme::index_of(const char* name) const
{
	if (!name)
		return 0;
	for (int i = 0; i < g_skin_count; ++i)
	{
		const char* a = g_skins[i].name;
		const char* b = name;
		while (*a && *b && *a == *b) { ++a; ++b; }
		if (*a == 0 && *b == 0)
			return i;
	}
	return 0;
}

std::vector<std::string> c_theme::names() const
{
	std::vector<std::string> out;
	out.reserve(g_skin_count);
	for (int i = 0; i < g_skin_count; ++i)
		out.emplace_back(g_skins[i].name);
	return out;
}

void c_theme::apply(int index)
{
	if (index < 0 || index >= g_skin_count)
		index = 0;

	const ui_skin& skin = g_skins[index];
	const ui_skin_tokens& t = skin.tok;
	const ui_skin_metrics& m = skin.met;

	var->gui.theme_index = index;

	// ------------------------------------------------------------------
	// 1. palette every widget paints from
	// ------------------------------------------------------------------
	clr->layout = t.surface_root;
	clr->child  = t.surface_panel;
	clr->widget = t.surface_raised;
	clr->cirlce = t.surface_hover;
	clr->border = t.border_soft;
	clr->text   = t.text_mid;
	clr->accent = t.accent;
	clr->white  = t.text_high;
	clr->black  = t.surface_root;

	// ------------------------------------------------------------------
	// 2. geometry the custom window frame reads
	// ------------------------------------------------------------------
	var->gui.window_rounding = m.window_rounding;
	var->gui.sidebar_glass   = m.glass_sidebar;

	// ------------------------------------------------------------------
	// 3. colour + geometry table
	// ------------------------------------------------------------------
	gui_style& st = var->style;

	st.window_rounding    = m.window_rounding;
	st.child_rounding     = m.panel_rounding;
	st.frame_rounding     = m.control_rounding;
	st.popup_rounding     = m.window_rounding;
	st.tab_rounding       = m.control_rounding;
	st.scrollbar_rounding = m.scrollbar_rounding;
	st.grab_rounding      = m.scrollbar_rounding;

	st.window_border_size = m.border_size;
	st.child_border_size  = m.border_size;
	st.popup_border_size  = m.border_size;
	st.frame_border_size  = 0.f;
	st.tab_border_size    = 0.f;

	st.item_spacing        = ImVec2(8.f, m.row_gap);
	st.window_shadow_size  = m.shadow_size;
	st.window_shadow_offset = ImVec2(0.f, 6.f);

	// root/overlay surfaces need alpha; everything else is opaque so the ramp
	// stays readable when two rungs stack.
	auto tint = [](const c_col& col, float alpha) -> ImVec4
	{
		ImVec4 v = col.Value;
		v.w = alpha;
		return v;
	};

	auto set = [&](style_col idx, const ImVec4& value) { st.colors[idx] = value; };
	auto solid = [&](style_col idx, const c_col& col) { st.colors[idx] = col.Value; };
	auto clear = [&](style_col idx) { st.colors[idx] = ImVec4(0.f, 0.f, 0.f, 0.f); };

	set(style_col_window_bg, tint(t.surface_root, m.window_alpha));
	set(style_col_popup_bg,  tint(t.surface_overlay, 0.98f));
	clear(style_col_child_bg);          // panel fill comes from clr->child
	clear(style_col_border_shadow);

	solid(style_col_border, t.border_soft);

	solid(style_col_frame_bg,         t.surface_raised);
	solid(style_col_frame_bg_hovered, t.surface_hover);
	solid(style_col_frame_bg_active,  t.surface_active);

	solid(style_col_title_bg,           t.surface_panel);
	solid(style_col_title_bg_active,    t.surface_panel);
	solid(style_col_title_bg_collapsed, t.surface_panel);
	solid(style_col_menu_bar_bg,        t.surface_panel);

	clear(style_col_scrollbar_bg);
	solid(style_col_scrollbar_grab,         t.surface_hover);
	solid(style_col_scrollbar_grab_hovered, t.surface_active);
	solid(style_col_scrollbar_grab_active,  t.accent);

	solid(style_col_check_mark,       t.accent);
	solid(style_col_slider_grab,      t.accent);
	solid(style_col_slider_grab_active, t.accent_hover);

	solid(style_col_button,         t.surface_raised);
	solid(style_col_button_hovered, t.surface_hover);
	solid(style_col_button_active,  t.surface_active);

	set(style_col_header,         tint(t.accent, 0.16f));
	solid(style_col_header_hovered, t.surface_hover);
	solid(style_col_header_active,  t.surface_active);

	solid(style_col_separator,         t.border_soft);
	solid(style_col_separator_hovered, t.border_strong);
	solid(style_col_separator_active,  t.accent);

	solid(style_col_resize_grip,         t.border_strong);
	solid(style_col_resize_grip_hovered, t.surface_active);
	solid(style_col_resize_grip_active,  t.accent);

	// tabs: unselected is air, selected is accent — no filled blocks
	clear(style_col_tab);
	solid(style_col_tab_hovered, t.surface_hover);
	solid(style_col_tab_selected, t.accent);
	solid(style_col_tab_selected_overline, t.accent);
	clear(style_col_tab_dimmed);
	set(style_col_tab_dimmed_selected, tint(t.accent, 0.55f));
	solid(style_col_tab_dimmed_selected_overline, t.accent);

	solid(style_col_plot_lines, t.accent);
	solid(style_col_plot_lines_hovered, t.accent_hover);
	solid(style_col_plot_histogram, t.accent);
	solid(style_col_plot_histogram_hovered, t.accent_hover);

	solid(style_col_table_header_bg,     t.surface_panel);
	solid(style_col_table_border_strong, t.border_strong);
	solid(style_col_table_border_light,  t.border_soft);
	clear(style_col_table_row_bg);
	solid(style_col_table_row_bg_alt,    t.surface_inset);

	solid(style_col_text,          t.text_high);
	solid(style_col_text_disabled, t.text_disabled);
	solid(style_col_text_link,     t.accent);
	set(style_col_text_selected_bg, tint(t.accent, 0.28f));

	solid(style_col_drag_drop_target, t.accent);
	solid(style_col_nav_highlight,    t.accent);
	set(style_col_nav_windowing_highlight, tint(t.accent, 0.70f));
	set(style_col_nav_windowing_dim_bg,    tint(t.surface_root, 0.60f));
	set(style_col_modal_window_dim_bg,     tint(t.surface_root, 0.55f));

	set(style_col_window_shadow, tint(t.shadow, t.shadow.Value.w));

	// ------------------------------------------------------------------
	// 4. mirror into ImGui's own style so native paths (tooltips, resize
	//    grips, popup dimming) match instead of shipping stock imgui grey.
	// ------------------------------------------------------------------
	if (ImGui::GetCurrentContext())
	{
		ImGuiStyle& gs = ImGui::GetStyle();
		gs.WindowRounding    = m.window_rounding;
		gs.ChildRounding     = m.panel_rounding;
		gs.FrameRounding     = m.control_rounding;
		gs.PopupRounding     = m.window_rounding;
		gs.TabRounding       = m.control_rounding;
		gs.ScrollbarRounding = m.scrollbar_rounding;
		gs.GrabRounding      = m.scrollbar_rounding;

		gs.Colors[ImGuiCol_Text]             = t.text_high.Value;
		gs.Colors[ImGuiCol_TextDisabled]     = t.text_disabled.Value;
		gs.Colors[ImGuiCol_WindowBg]         = tint(t.surface_root, m.window_alpha);
		gs.Colors[ImGuiCol_ChildBg]          = t.surface_panel.Value;
		gs.Colors[ImGuiCol_PopupBg]          = tint(t.surface_overlay, 0.98f);
		gs.Colors[ImGuiCol_Border]           = t.border_soft.Value;
		gs.Colors[ImGuiCol_FrameBg]          = t.surface_raised.Value;
		gs.Colors[ImGuiCol_FrameBgHovered]   = t.surface_hover.Value;
		gs.Colors[ImGuiCol_FrameBgActive]    = t.surface_active.Value;
		gs.Colors[ImGuiCol_TitleBg]          = t.surface_panel.Value;
		gs.Colors[ImGuiCol_TitleBgActive]    = t.surface_panel.Value;
		gs.Colors[ImGuiCol_TitleBgCollapsed] = t.surface_panel.Value;
		gs.Colors[ImGuiCol_ScrollbarBg]      = ImVec4(0.f, 0.f, 0.f, 0.f);
		gs.Colors[ImGuiCol_ScrollbarGrab]    = t.surface_hover.Value;
		gs.Colors[ImGuiCol_ScrollbarGrabHovered] = t.surface_active.Value;
		gs.Colors[ImGuiCol_ScrollbarGrabActive]  = t.accent.Value;
		gs.Colors[ImGuiCol_CheckMark]        = t.accent.Value;
		gs.Colors[ImGuiCol_SliderGrab]       = t.accent.Value;
		gs.Colors[ImGuiCol_SliderGrabActive] = t.accent_hover.Value;
		gs.Colors[ImGuiCol_Button]           = t.surface_raised.Value;
		gs.Colors[ImGuiCol_ButtonHovered]    = t.surface_hover.Value;
		gs.Colors[ImGuiCol_ButtonActive]     = t.surface_active.Value;
		gs.Colors[ImGuiCol_Header]           = tint(t.accent, 0.16f);
		gs.Colors[ImGuiCol_HeaderHovered]    = t.surface_hover.Value;
		gs.Colors[ImGuiCol_HeaderActive]     = t.surface_active.Value;
		gs.Colors[ImGuiCol_Separator]        = t.border_soft.Value;
		gs.Colors[ImGuiCol_SeparatorHovered] = t.border_strong.Value;
		gs.Colors[ImGuiCol_SeparatorActive]  = t.accent.Value;
		gs.Colors[ImGuiCol_Tab]              = ImVec4(0.f, 0.f, 0.f, 0.f);
		gs.Colors[ImGuiCol_TabHovered]       = t.surface_hover.Value;
		gs.Colors[ImGuiCol_TabSelected]      = t.accent.Value;
		gs.Colors[ImGuiCol_PlotLines]        = t.accent.Value;
		gs.Colors[ImGuiCol_PlotHistogram]    = t.accent.Value;
		gs.Colors[ImGuiCol_TableHeaderBg]    = t.surface_panel.Value;
		gs.Colors[ImGuiCol_TableBorderStrong] = t.border_strong.Value;
		gs.Colors[ImGuiCol_TableBorderLight]  = t.border_soft.Value;
		gs.Colors[ImGuiCol_TableRowBg]       = ImVec4(0.f, 0.f, 0.f, 0.f);
		gs.Colors[ImGuiCol_TableRowBgAlt]    = t.surface_inset.Value;
		gs.Colors[ImGuiCol_TextLink]         = t.accent.Value;
		gs.Colors[ImGuiCol_TextSelectedBg]   = tint(t.accent, 0.28f);
		gs.Colors[ImGuiCol_NavHighlight]     = t.accent.Value;
		gs.Colors[ImGuiCol_ModalWindowDimBg] = tint(t.surface_root, 0.55f);
	}
}
