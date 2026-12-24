#include "headers/includes.h"
#include "../roblox/features.hpp"
#include "../roblox/memory.hpp"
#include "../roblox/offsets.hpp"
#include "../roblox/dumper.hpp"
#include "../roblox/camera_tools.h"
#include "../roblox/sdk.hpp"
#include "background/background.h"
#include "audit/audit.h"
#include "imgui.h"

#include <Windows.h>
#include <d3d11.h>
#include <cstdio>
#include <algorithm>

static void sync_layout_preferences()
{
	elements->padding = var->gui.compact_layout ? c_vec2(8, 8) : c_vec2(10, 10);
	elements->window.rounding = var->gui.window_rounding;
}

static void copy_text_to_clipboard(const std::string& text)
{
	if (!::OpenClipboard(nullptr))
		return;
	::EmptyClipboard();
	HGLOBAL hmem = ::GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
	if (hmem)
	{
		void* ptr = ::GlobalLock(hmem);
		if (ptr)
		{
			std::memcpy(ptr, text.c_str(), text.size() + 1);
			::GlobalUnlock(hmem);
			::SetClipboardData(CF_TEXT, hmem);
		}
		else
		{
			::GlobalFree(hmem);
		}
	}
	::CloseClipboard();
}

static constexpr float visual_window_width = 900.f;
static constexpr float visual_window_height = 540.f;
static constexpr float visual_sidebar_width = 162.5f;
static constexpr float visual_outer_padding = 10.f;
static constexpr float visual_column_gap = 14.f;
static constexpr float visual_panel_scale = 1.0f;
static constexpr float visual_section_width_scale = 0.98f;
static constexpr float visual_panel_4_content_offset_x = -2.f;
static constexpr float visual_panel_5_content_offset_x = 2.f;
static constexpr float visual_feature_padding_x = 0.f;
static constexpr float visual_feature_padding_y = 0.f;

struct visual_panel_density_state
{
	float dpi;
	float font_scale;
};

static float unscale_visual(float value)
{
	return value / ImMax(var->gui.dpi, 0.01f);
}

static float visual_section_height(int section_count)
{
	const float content_height = unscale_visual(gui->content_avail().y);
	const float gaps = visual_column_gap * static_cast<float>(ImMax(section_count - 1, 0));
	return ImMax(220.f, (content_height - gaps) / static_cast<float>(ImMax(section_count, 1)));
}

extern c_vec4 g_pill_selected_rect;
extern c_vec4 g_sidebar_selected_rect;

static int g_panel_number = 0;

static char visual_search_lower(char value)
{
	return value >= 'A' && value <= 'Z' ? static_cast<char>(value - 'A' + 'a') : value;
}

static std::string visual_search_query()
{
	std::string query = var->gui.feature_search;
	size_t first = 0;
	while (first < query.size() && (query[first] == ' ' || query[first] == '\t'))
		first++;

	size_t last = query.size();
	while (last > first && (query[last - 1] == ' ' || query[last - 1] == '\t'))
		last--;

	return query.substr(first, last - first);
}

static bool visual_search_has_query()
{
	return !visual_search_query().empty();
}

static bool visual_contains_ci(std::string_view text, std::string_view query)
{
	if (query.empty())
		return true;
	if (query.size() > text.size())
		return false;

	for (size_t i = 0; i <= text.size() - query.size(); i++)
	{
		size_t j = 0;
		while (j < query.size() && visual_search_lower(text[i + j]) == visual_search_lower(query[j]))
			j++;
		if (j == query.size())
			return true;
	}
	return false;
}

static bool visual_search_matches(std::string_view name, std::string_view description = {})
{
	const std::string query = visual_search_query();
	if (query.empty())
		return true;
	return visual_contains_ci(name, query) || visual_contains_ci(description, query);
}

static bool visual_search_matches_any(std::string_view name, std::string_view description, const std::vector<std::string>& values)
{
	if (visual_search_matches(name, description))
		return true;
	const std::string query = visual_search_query();
	for (const std::string& value : values)
		if (visual_contains_ci(value, query))
			return true;
	return false;
}

struct visual_widget_filter
{
	bool checkbox(std::string name, std::string description, bool* callback, title_status_icon status = title_status_none) const
	{
		if (!visual_search_matches(name, description))
			return false;
		return ::widgets->checkbox(name, description, callback, status);
	}

	bool keybind(std::string name, std::string description, keybind_t* bind) const
	{
		if (!visual_search_matches(name, description))
			return false;
		return ::widgets->keybind(name, description, bind);
	}

	bool dropdown(std::string name, std::string description, int* callback, const std::vector<std::string>& variants) const
	{
		if (!visual_search_matches_any(name, description, variants))
			return false;
		return ::widgets->dropdown(name, description, callback, variants);
	}

	bool slider(std::string name, std::string description, float* callback, float vmin, float vmax, std::string format = "%.1f") const
	{
		if (!visual_search_matches(name, description))
			return false;
		return ::widgets->slider(name, description, callback, vmin, vmax, format);
	}

	bool color_picker(std::string name, c_vec4* color) const
	{
		if (!visual_search_matches(name, "color picker"))
			return false;
		return ::widgets->color_picker(name, color);
	}

	bool primary_button(std::string name, std::string icon = "") const
	{
		if (!visual_search_matches(name, icon))
			return false;
		return ::widgets->primary_button(name, icon);
	}

	bool action_button(std::string name, std::string icon = "") const
	{
		if (!visual_search_matches(name, icon))
			return false;
		return ::widgets->action_button(name, icon);
	}

	bool card_button(std::string name, std::string description, std::string button_text = "Run") const
	{
		if (!visual_search_matches(name, description))
			return false;
		return ::widgets->card_button(name, description, button_text);
	}

	bool text_field(std::string name, char* buf, int buf_size, bool password = false, std::string icon = "") const
	{
		if (!visual_search_matches(name, icon))
			return false;
		return ::widgets->text_field(name, buf, buf_size, password, icon);
	}
};

static void begin_visual_section(std::string_view name, float height)
{
	const int panel_number = g_panel_number + 1;
	const float section_width = elements->child_width * visual_section_width_scale;
	const float content_offset_x = panel_number == 4 ? visual_panel_4_content_offset_x : panel_number == 5 ? visual_panel_5_content_offset_x : 0.f;
	const float content_padding_x = ImMax(0.f, section_width * 0.05f + content_offset_x);
	gui->begin_content(name, c_vec2(section_width, s_(height)), c_vec2(content_padding_x, s_(5)), s_(0, 0), window_flags_no_move | window_flags_no_scrollbar, child_flags_none);
	c_window* window = gui->get_window();
	draw->rect_filled(window->DrawList, window->Rect().Min, window->Rect().Max, draw->get_clr(clr->child), s_(14));
	draw->text_clipped(window->DrawList, font->get(inter_semibold, 11),
		window->Rect().Min + s_(14, 6), window->Rect().Max - s_(14, 0),
		draw->get_clr(clr->accent, 0.9f), name.data(), name.data() + name.size(), 0, { 0.f, 0.f });
	gui->dummy(s_(0, 18));

	g_panel_number = panel_number;
}

static void end_visual_section()
{
	gui->end_content();
}

static void draw_info_row(std::string_view key, std::string_view value, c_vec4 val_col = clr->white.Value)
{
	if (!visual_search_matches(key, value))
		return;

	c_window* window = gui->get_window();
	const c_vec2 pos = window->DC.CursorPos;
	const float avail_w = gui->content_avail().x;
	const c_rect row_rect(pos, pos + c_vec2(avail_w, s_(22)));
	gui->dummy(c_vec2(avail_w, s_(23)));

	draw->rect_filled(window->DrawList, row_rect.Min, row_rect.Max, draw->get_clr(clr->widget, 0.55f), s_(6));
	draw->text_clipped(window->DrawList, font->get(inter_medium, 10),
		row_rect.Min + s_(8, 0), row_rect.Max - s_(8, 0),
		draw->get_clr(clr->text), key.data(), key.data() + key.size(), 0, { 0.f, 0.5f });
	draw->text_clipped(window->DrawList, font->get(inter_semibold, 10),
		row_rect.Min + s_(8, 0), row_rect.Max - s_(8, 0),
		draw->get_clr(val_col), value.data(), value.data() + value.size(), 0, { 1.f, 0.5f });
}

struct visual_details_anim
{
	float amount;
	float cached_height;
};

struct visual_details_frame
{
	bool* trigger;
	float start_y;
	bool clipped;
	bool sentinel;
};

static std::unordered_map<bool*, visual_details_anim> g_details_states;
static std::vector<visual_details_frame> g_details_stack;

static c_vec2 begin_visual_details(bool* trigger = nullptr)
{
	float amount = 1.f;
	float cached_height = 0.f;
	const bool search_active = visual_search_has_query();

	if (trigger)
	{
		visual_details_anim& s = g_details_states[trigger];
		if (search_active)
			s.amount = 1.f;
		else
			gui->easing(s.amount, *trigger ? 1.f : 0.f, 12.f, dynamic_easing);

		if (s.amount <= 0.001f)
			return c_vec2(-1.f, -1.f);

		amount = s.amount;
		cached_height = s.cached_height;
	}

	c_window* window = gui->get_window();
	const c_vec2 start_pos = window->DC.CursorPos;

	bool clipped = false;
	if (trigger && cached_height > 0.f && !search_active)
	{
		ImGui::PushClipRect(
			ImVec2(window->Rect().Min.x, start_pos.y),
			ImVec2(window->Rect().Max.x, start_pos.y + cached_height * amount),
			true);
		clipped = true;
	}

	g_details_stack.push_back({ trigger, start_pos.y, clipped, false });
	gui->push_var(style_var_alpha, amount);

	const float original_indent = window->DC.Indent.x;
	window->DC.Indent.x += s_(12);
	gui->set_screen_pos(start_pos + s_(12, 0), pos_all);
	return c_vec2(start_pos.x, original_indent);
}

static void end_visual_details(c_vec2 original_state)
{
	if (g_details_stack.empty()) return;

	visual_details_frame frame = g_details_stack.back();
	g_details_stack.pop_back();
	if (frame.sentinel) return;

	c_window* window = gui->get_window();
	window->DC.Indent.x = original_state.y;
	gui->pop_var();

	if (frame.clipped)
		ImGui::PopClipRect();

	const float actual_height = window->DC.CursorPos.y - frame.start_y;
	const bool search_active = visual_search_has_query();
	if (frame.trigger && actual_height > 0.f && !search_active)
		g_details_states[frame.trigger].cached_height = actual_height;

	float new_y;
	if (frame.trigger && search_active)
		new_y = actual_height > 0.f ? window->DC.CursorPos.y + s_(3) : frame.start_y;
	else if (frame.trigger)
	{
		const visual_details_anim& s = g_details_states[frame.trigger];
		new_y = frame.start_y + s.cached_height * s.amount + s_(3);
	}
	else
		new_y = window->DC.CursorPos.y + s_(3);

	gui->set_screen_pos(c_vec2(original_state.x, new_y), pos_all);
}

static visual_panel_density_state begin_visual_panel_density()
{
	c_window* window = gui->get_window();
	visual_panel_density_state state{ var->gui.dpi, window->FontWindowScale };
	var->gui.dpi = ImMax(0.01f, state.dpi * visual_panel_scale);
	ImGui::SetWindowFontScale(state.font_scale * visual_panel_scale);
	return state;
}

static void end_visual_panel_density(visual_panel_density_state state)
{
	ImGui::SetWindowFontScale(state.font_scale);
	var->gui.dpi = state.dpi;
}

static void draw_visual_sidebar_glass(const c_rect& rect)
{
	ImDrawList* draw_list = gui->get_window()->DrawList;
	draw->rect_filled(draw_list, rect.Min, rect.Max, draw->get_clr(clr->child), s_(14));
}

static void set_gui_scale_percent(float scale)
{
	const int next_dpi = static_cast<int>(ImClamp(scale, 100.f, 200.f) + 0.5f);
	if (next_dpi == var->gui.stored_dpi)
		return;
	var->gui.stored_dpi = next_dpi;
	var->gui.dpi_changed = true;
}

static void handle_gui_scale_wheel()
{
	ImGuiIO& io = ImGui::GetIO();
	if (!io.KeyCtrl || io.MouseWheel == 0.f)
		return;
	set_gui_scale_percent(static_cast<float>(var->gui.stored_dpi) + io.MouseWheel * 5.f);
}

void c_gui::render()
{
	gui->initialize();
	handle_gui_scale_wheel();
	sync_layout_preferences();

	// one snapshot per frame: preview, tabs and player list all read the same copy
	const rbx::WorldSnapshot snap = rbx::g_sdk.snapshot();

	// Apply custom hub colors (overrides the active skin palette when enabled)
	if (rbx::g_cfg.cust_enabled)
	{
		auto to_u8 = [](float v) { return static_cast<int>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
		auto to_col = [&](const ImVec4& v, int a = -1) -> c_col {
			return c_col(to_u8(v.x), to_u8(v.y), to_u8(v.z), a >= 0 ? a : to_u8(v.w));
		};

		const int panel_a = static_cast<int>(std::clamp(rbx::g_cfg.cust_panel_opacity, 0.f, 100.f) * 2.55f);
		const int window_a = static_cast<int>(std::clamp(rbx::g_cfg.cust_window.w, 0.f, 1.f) * 255.f + 0.5f);

		clr->accent = to_col(rbx::g_cfg.cust_accent, 255);
		clr->border = to_col(rbx::g_cfg.cust_line, 255);
		clr->widget = to_col(rbx::g_cfg.cust_btn, 255);
		clr->cirlce = to_col(rbx::g_cfg.cust_btn_hov, 255);
		clr->text   = to_col(rbx::g_cfg.cust_text, 255);
		clr->white  = to_col(rbx::g_cfg.cust_title, 255);
		clr->layout = to_col(rbx::g_cfg.cust_window, window_a);
		clr->child  = c_col(to_u8(rbx::g_cfg.cust_window.x), to_u8(rbx::g_cfg.cust_window.y), to_u8(rbx::g_cfg.cust_window.z), panel_a);
		clr->black  = clr->layout;

		// Keep ImGui/native style in sync so default ImGui widgets also reflect the custom colors.
		if (ImGui::GetCurrentContext())
		{
			auto set = [&](style_col idx, const c_col& col) { var->style.colors[idx] = col.Value; };
			auto setv = [&](style_col idx, const ImVec4& v) { var->style.colors[idx] = v; };
			set(style_col_window_bg, clr->layout);
			set(style_col_child_bg, clr->child);
			set(style_col_popup_bg, clr->layout);
			set(style_col_border, clr->border);
			set(style_col_frame_bg, clr->widget);
			set(style_col_frame_bg_hovered, clr->cirlce);
			set(style_col_frame_bg_active, clr->accent);
			set(style_col_button, clr->widget);
			set(style_col_button_hovered, clr->cirlce);
			set(style_col_button_active, clr->accent);
			set(style_col_check_mark, clr->accent);
			set(style_col_slider_grab, clr->accent);
			set(style_col_slider_grab_active, clr->accent);
			set(style_col_header, clr->widget);
			set(style_col_header_hovered, clr->cirlce);
			set(style_col_header_active, clr->accent);
			set(style_col_separator, clr->border);
			set(style_col_separator_hovered, clr->accent);
			set(style_col_separator_active, clr->accent);
			set(style_col_text, clr->white);
			set(style_col_text_disabled, clr->text);
			setv(style_col_text_selected_bg, ImVec4(clr->accent.Value.x, clr->accent.Value.y, clr->accent.Value.z, 0.35f));
			set(style_col_tab, clr->widget);
			set(style_col_tab_hovered, clr->cirlce);
			set(style_col_tab_selected, clr->accent);

			ImGuiStyle& gs = ImGui::GetStyle();
			gs.Colors[ImGuiCol_WindowBg] = clr->layout.Value;
			gs.Colors[ImGuiCol_ChildBg] = clr->child.Value;
			gs.Colors[ImGuiCol_PopupBg] = clr->layout.Value;
			gs.Colors[ImGuiCol_Border] = clr->border.Value;
			gs.Colors[ImGuiCol_FrameBg] = clr->widget.Value;
			gs.Colors[ImGuiCol_FrameBgHovered] = clr->cirlce.Value;
			gs.Colors[ImGuiCol_FrameBgActive] = clr->accent.Value;
			gs.Colors[ImGuiCol_Button] = clr->widget.Value;
			gs.Colors[ImGuiCol_ButtonHovered] = clr->cirlce.Value;
			gs.Colors[ImGuiCol_ButtonActive] = clr->accent.Value;
			gs.Colors[ImGuiCol_CheckMark] = clr->accent.Value;
			gs.Colors[ImGuiCol_SliderGrab] = clr->accent.Value;
			gs.Colors[ImGuiCol_SliderGrabActive] = clr->accent.Value;
			gs.Colors[ImGuiCol_Text] = clr->white.Value;
			gs.Colors[ImGuiCol_TextDisabled] = clr->text.Value;
			gs.Colors[ImGuiCol_Separator] = clr->border.Value;
			gs.Colors[ImGuiCol_Header] = clr->widget.Value;
			gs.Colors[ImGuiCol_HeaderHovered] = clr->cirlce.Value;
			gs.Colors[ImGuiCol_HeaderActive] = clr->accent.Value;
		}
	}

	gui->easing(var->gui.tab_alpha, var->gui.tab != var->gui.tab_stored ? 0.f : 1.f, 9.f, static_easing);
	if (var->gui.tab_alpha == 0)
		var->gui.tab = var->gui.tab_stored;

	c_vec2 size = c_vec2(s_(visual_window_width), s_(visual_window_height));
	gui->easing(elements->window.size.x, size.x, 24.f, dynamic_easing);
	gui->easing(elements->window.size.y, size.y, 24.f, dynamic_easing);

	if (!var->gui.menu_pos_initialized)
	{
		const ImVec2 disp = ImGui::GetIO().DisplaySize;
		var->gui.menu_pos.x = ImMax(20.f, (disp.x - elements->window.size.x) * 0.5f);
		var->gui.menu_pos.y = ImMax(20.f, (disp.y - elements->window.size.y) * 0.5f);
		var->gui.menu_pos_initialized = true;
	}

	gui->set_next_window_size(elements->window.size);
	gui->set_next_window_pos(var->gui.menu_pos, gui_cond_once);

	gui->begin(elements->window.name, nullptr,
		window_flags_no_scrollbar | window_flags_no_scroll_with_mouse | window_flags_no_background | window_flags_no_decoration);
	{
		// Fundo personalizado (imagem/GIF animado) dentro do hub.
		// A cor vem do proprio cfg: usar cust_window aqui era o que deixava o menu
		// inteiro preto quando o tema era escuro.
		if (rbx::g_cfg.bg_img_enabled)
		{
			if (ID3D11ShaderResourceView* bg_tex = bg_image::texture())
			{
				ImDrawList* bg_draw = gui->get_window()->DrawList;
				const ImVec2 pos = gui->window_pos();
				const ImVec2 size = elements->window.size;
				const ImVec2 p1 = ImVec2(pos.x + size.x, pos.y + size.y);
				const float rounding = s_(elements->window.rounding);

				const float alpha = std::clamp(rbx::g_cfg.bg_img_opacity, 0.f, 100.f) / 100.f;
				const float gamma = std::clamp(rbx::g_cfg.bg_img_gamma, 0.1f, 3.f);
				const float bright = std::clamp(rbx::g_cfg.bg_img_bright, 0.f, 3.f);

				auto channel = [&](float tint)
				{
					return std::clamp(std::pow(std::clamp(tint, 0.f, 1.f), 1.f / gamma) * bright, 0.f, 1.f);
				};

				const ImU32 col = IM_COL32(
					static_cast<int>(channel(rbx::g_cfg.bg_img_tint[0]) * 255.f),
					static_cast<int>(channel(rbx::g_cfg.bg_img_tint[1]) * 255.f),
					static_cast<int>(channel(rbx::g_cfg.bg_img_tint[2]) * 255.f),
					static_cast<int>(255.f * alpha));

				// cover: preserva a proporcao e corta o excesso em vez de esticar
				ImVec2 uv0(0.f, 0.f), uv1(1.f, 1.f);
				const float tw = static_cast<float>(bg_image::width());
				const float th = static_cast<float>(bg_image::height());
				if (tw > 0.f && th > 0.f && size.x > 0.f && size.y > 0.f)
				{
					const float scale = ImMax(size.x / tw, size.y / th);
					const float vis_w = ImMin(1.f, size.x / (tw * scale));
					const float vis_h = ImMin(1.f, size.y / (th * scale));
					uv0 = ImVec2((1.f - vis_w) * 0.5f, (1.f - vis_h) * 0.5f);
					uv1 = ImVec2(1.f - uv0.x, 1.f - uv0.y);
				}

				bg_draw->AddImageRounded((ImTextureID)bg_tex, pos, p1, uv0, uv1, col, rounding);

				const float scrim = std::clamp(rbx::g_cfg.bg_img_scrim, 0.f, 90.f) / 100.f;
				if (scrim > 0.f)
					bg_draw->AddRectFilled(pos, p1, IM_COL32(0, 0, 0, static_cast<int>(scrim * 255.f)), rounding);
			}
		}

		var->gui.menu_pos = gui->window_pos();
		gui->set_style();
		gui->draw_decorations();

		const float top_row_y = visual_outer_padding;
		const float top_row_height = 50.f;
		const float top_row_gap = 2.f;
		const float bottom_row_y = top_row_y + top_row_height + top_row_gap;
		const float bottom_row_height = visual_window_height - bottom_row_y - visual_outer_padding;
		const float sidebar_tabs_y = top_row_y + top_row_height;
		const float sidebar_tabs_height = visual_window_height - sidebar_tabs_y - visual_outer_padding;

		draw_visual_sidebar_glass(c_rect(
			c_vec2(s_(visual_outer_padding), s_(top_row_y)),
			c_vec2(s_(visual_outer_padding + visual_sidebar_width), s_(visual_window_height - visual_outer_padding))));

		// ---- sidebar brand + tabs ----
		gui->set_pos(c_vec2(s_(visual_outer_padding), s_(top_row_y)), pos_all);
		gui->begin_content("TopBrand", c_vec2(s_(visual_sidebar_width), s_(top_row_height)), s_(0, 0), s_(0, 0), window_flags_no_scrollbar | window_flags_no_background, child_flags_none);
		{
			const char* sub = rbx::g_memory.is_attached() ? "Roblox Attached" : (rbx::g_cfg.preview_simulation ? "Preview Mode" : "Waiting Roblox");
			widgets->brand_header(var->gui.profile_name[0] != '\0' ? var->gui.profile_name : "Yummer^^", sub);
		}
		gui->end_content();

		gui->set_pos(c_vec2(s_(visual_outer_padding), s_(sidebar_tabs_y)), pos_all);
		gui->begin_content("Tabs", c_vec2(s_(visual_sidebar_width), s_(sidebar_tabs_height)), s_(10, 10), s_(0, 4), window_flags_no_scrollbar | window_flags_no_background, child_flags_none);
		{
			var->gui.sidebar_glass = true;
			{
				c_window* tabs_inner_bg = gui->get_window();
				static c_vec4 sidebar_overlay = c_vec4(0, 0, 0, 0);
				gui->easing(sidebar_overlay, g_sidebar_selected_rect, 18.f, dynamic_easing);
				if (sidebar_overlay.z > sidebar_overlay.x + 1.f)
				{
					draw->rect_filled(tabs_inner_bg->DrawList,
						c_vec2(sidebar_overlay.x, sidebar_overlay.y), c_vec2(sidebar_overlay.z, sidebar_overlay.w),
						draw->get_clr(clr->widget), s_(9.1f));
				}
			}

			widgets->tab_button("Aimbot", "aim", 1);
			widgets->tab_button("Visuals", "visuals", 2);
			widgets->tab_button("Radar", "shapes", 3);
			widgets->tab_button("World", "world", 4);
			widgets->tab_button("Movement", "movement", 5);
			widgets->tab_button("Camera", "polish", 6);
			widgets->tab_button("Players", "player", 7);
			widgets->tab_button("Stealth", "hud", 8);
			widgets->tab_button("Offsets", "loot", 9);
			widgets->tab_button("Config", "combat", 10);
			widgets->tab_button("Customization", "brush", 11);

			{
				static c_vec4 sidebar_indicator = c_vec4(0, 0, 0, 0);
				gui->easing(sidebar_indicator, g_sidebar_selected_rect, 18.f, dynamic_easing);
				if (sidebar_indicator.w > sidebar_indicator.y + 1.f)
				{
					c_window* tabs_inner = gui->get_window();
					const float bar_w = s_(2);
					const float bar_inset_y = s_(6);
					const float bar_x = sidebar_indicator.x + s_(2);
					draw->rect_filled(tabs_inner->DrawList,
						c_vec2(bar_x, sidebar_indicator.y + bar_inset_y),
						c_vec2(bar_x + bar_w, sidebar_indicator.w - bar_inset_y),
						draw->get_clr(clr->accent), bar_w * 0.5f);
				}
			}

			gui->easing(elements->tab_window_width, gui->get_window()->Size.x, 24.f, dynamic_easing);
			var->gui.sidebar_glass = false;
		}
		gui->end_content();

		gui->push_var(style_var_alpha, var->gui.tab_alpha);

		const float feature_x = visual_outer_padding + visual_sidebar_width + visual_outer_padding;
		const float feature_width = visual_window_width - feature_x - visual_outer_padding;
		const float feature_header_height = top_row_height * 0.8f;
		const float feature_header_y = top_row_y;

		gui->set_pos(c_vec2(s_(feature_x), s_(feature_header_y) + s_(10) * (1.f - var->gui.tab_alpha)), pos_all);
		{
			const c_vec2 pill_pos = gui->get_window()->DC.CursorPos;
			draw->rect_filled(gui->get_window()->DrawList, pill_pos, pill_pos + c_vec2(s_(feature_width), s_(feature_header_height)), draw->get_clr(clr->child), s_(14));

			gui->begin_content("FeatureHeader", c_vec2(s_(feature_width), s_(feature_header_height)), s_(8, 4), s_(8, 0), window_flags_no_scrollbar | window_flags_no_background, child_flags_none);
			{
				c_window* hdr_win = gui->get_window();
				static c_vec4 pill_overlay = c_vec4(0, 0, 0, 0);
				gui->easing(pill_overlay, g_pill_selected_rect, 18.f, dynamic_easing);
				if (pill_overlay.z > pill_overlay.x + 1.f)
				{
					draw->rect_filled(hdr_win->DrawList,
						c_vec2(pill_overlay.x, pill_overlay.y), c_vec2(pill_overlay.z, pill_overlay.w),
						draw->get_clr(clr->widget), s_(9.1f));
				}

				const c_vec2 row_pos = hdr_win->DC.CursorPos;
				const float search_width = s_(188.f);
				widgets->search_field("Search", var->gui.feature_search, IM_ARRAYSIZE(var->gui.feature_search), c_vec2(search_width, s_(32.f)));

				ImFont* tab_font = font->get(inter_semibold, 11);
				const float tab_gap = s_(6.f);
				const float w1 = s_(46.f) + gui->text_size(tab_font, "Combat").x;
				const float w2 = s_(46.f) + gui->text_size(tab_font, "ESP").x;
				const float w3 = s_(46.f) + gui->text_size(tab_font, "World").x;
				const float w4 = s_(46.f) + gui->text_size(tab_font, "Players").x;
				const float w5 = s_(46.f) + gui->text_size(tab_font, "Stealth").x;

				gui->set_screen_pos(c_vec2(row_pos.x + search_width + s_(8.f), row_pos.y), pos_all);
				if (widgets->sub_tab_button("Combat", "match", 1, w1)) var->gui.tab_stored = 1;
				gui->sameline(0.f, tab_gap);
				if (widgets->sub_tab_button("ESP", "profile", 2, w2)) var->gui.tab_stored = 2;
				gui->sameline(0.f, tab_gap);
				if (widgets->sub_tab_button("World", "loadout", 3, w3)) var->gui.tab_stored = 4;
				gui->sameline(0.f, tab_gap);
				if (widgets->sub_tab_button("Players", "squad", 4, w4)) var->gui.tab_stored = 7;
				gui->sameline(0.f, tab_gap);
				if (widgets->sub_tab_button("Stealth", "stats", 5, w5)) var->gui.tab_stored = 8;
			}
			gui->end_content();
		}

		gui->set_pos(c_vec2(s_(feature_x), s_(bottom_row_y) + s_(10) * (1.f - var->gui.tab_alpha)), pos_all);
		gui->begin_content("Features", c_vec2(s_(feature_width), s_(bottom_row_height)), s_(visual_feature_padding_x, visual_feature_padding_y), c_vec2(s_(visual_column_gap), 0.f), window_flags_no_scrollbar);
		{
			const visual_panel_density_state density_state = begin_visual_panel_density();
			g_panel_number = 3;
			gui->easing(elements->child_width, (gui->content_avail().x - s_(visual_column_gap)) / 2, 24.f, dynamic_easing);
			const float full_h = visual_section_height(1);
			const visual_widget_filter visual_widgets;

#define widgets (&visual_widgets)

			// TAB 1: AIMBOT & COMBAT
			if (var->gui.tab == 1)
			{
				gui->begin_group();
				{
					begin_visual_section("Aimbot Engine", full_h);
					widgets->checkbox("Enable Aimbot", "External target lock & smoothing", &rbx::g_cfg.aim_enabled, title_status_warning);
					widgets->keybind("Aimbot Key", "Hold or toggle key to aim", &rbx::g_cfg.aim_key);
					widgets->dropdown("Aim Method", "Mouse SendInput moves cursor. Camera modes write Camera.Rotation CFrame in memory (silent: no cursor move, camera-driven). Shot-window writes only during the fire window.", &rbx::g_cfg.aim_mode, { "Mouse SendInput", "Silent Aim (Camera CFrame)", "Silent Aim (Shot Window)" });
					widgets->dropdown("Target Part", "Bone priority for lock-on", &rbx::g_cfg.aim_bone, { "Head", "UpperTorso", "HumanoidRootPart", "Closest Bone" });
					widgets->dropdown("Target Priority", "How targets are ranked", &rbx::g_cfg.aim_priority, { "Crosshair FOV", "3D Distance", "Lowest Health" });
					widgets->slider("FOV Radius", "Aimbot capture circle in pixels", &rbx::g_cfg.aim_fov, 20.f, 500.f, "%.0fpx");
					widgets->slider("Smoothness", "Higher = slower, more human curve", &rbx::g_cfg.aim_smooth, 1.f, 25.f, "%.1f");
					widgets->slider("Max Distance", "Ignore targets beyond range", &rbx::g_cfg.aim_max_distance, 50.f, 1500.f, "%.0fm");
					widgets->checkbox("Velocity Prediction", "Lead moving targets using AssemblyLinearVelocity", &rbx::g_cfg.aim_prediction);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.aim_prediction); d.x >= 0.f)
					{
						widgets->slider("Prediction Factor", "Lead time multiplier", &rbx::g_cfg.aim_prediction_scale, 0.01f, 0.45f, "%.2fs");
						end_visual_details(d);
					}
					widgets->checkbox("Sticky Lock", "Stay on target until release", &rbx::g_cfg.aim_sticky);
					widgets->checkbox("Team Check", "Skip players on your Team", &rbx::g_cfg.aim_team_check);
					widgets->checkbox("Alive Check", "Skip 0 HP characters", &rbx::g_cfg.aim_alive_check);
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Aim Assist, Visuals & Triggerbot", full_h);
					widgets->checkbox("Enable Aim Assist", "Gentle cursor pull toward the target (unbound key = always on)", &rbx::g_cfg.aim_assist_enabled, title_status_safe);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.aim_assist_enabled); d.x >= 0.f)
					{
						widgets->keybind("Aim Assist Key", "Unbound = always on; bind a key to toggle", &rbx::g_cfg.aim_assist_key);
						widgets->dropdown("Assist Part", "Bone the assist pulls toward", &rbx::g_cfg.aim_assist_bone, { "Head", "UpperTorso", "HumanoidRootPart", "Closest Bone" });
						widgets->slider("Assist FOV", "Assist capture circle in pixels", &rbx::g_cfg.aim_assist_fov, 20.f, 500.f, "%.0fpx");
						widgets->slider("Assist Strength", "Percent of remaining error corrected per tick", &rbx::g_cfg.aim_assist_strength, 0.5f, 20.f, "%.1f%%");
						widgets->slider("Assist Deadzone", "Stop pulling inside this radius", &rbx::g_cfg.aim_assist_deadzone, 0.f, 20.f, "%.0fpx");
						widgets->slider("Assist Max Distance", "Ignore targets beyond range", &rbx::g_cfg.aim_assist_max_distance, 50.f, 1500.f, "%.0fm");
						widgets->checkbox("Assist Team Check", "Skip players on your Team", &rbx::g_cfg.aim_assist_team_check);
						widgets->checkbox("Assist Alive Check", "Skip 0 HP characters", &rbx::g_cfg.aim_assist_alive_check);
						widgets->checkbox("Draw Assist Circle", "Render the assist capture ring", &rbx::g_cfg.aim_assist_draw_fov);
						end_visual_details(d);
					}

					widgets->checkbox("Draw FOV Circle", "Render capture ring at screen center", &rbx::g_cfg.aim_draw_fov);
					widgets->color_picker("FOV Circle Color", &rbx::g_cfg.aim_fov_color);
					widgets->checkbox("Draw Target Line", "Line to currently locked target", &rbx::g_cfg.aim_draw_target_line);

					widgets->checkbox("Enable Triggerbot", "Auto-click when crosshair is on enemy", &rbx::g_cfg.trigger_enabled, title_status_danger);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.trigger_enabled); d.x >= 0.f)
					{
						widgets->keybind("Trigger Key", "Activation keybind", &rbx::g_cfg.trigger_key);
						widgets->slider("Trigger Delay", "Reaction delay in milliseconds", &rbx::g_cfg.trigger_delay_ms, 0.f, 250.f, "%.0fms");
						end_visual_details(d);
					}

					widgets->checkbox("Custom Crosshair", "Overlay center crosshair", &rbx::g_cfg.crosshair_enabled, title_status_safe);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.crosshair_enabled); d.x >= 0.f)
					{
						widgets->slider("Crosshair Size", "Arm length", &rbx::g_cfg.crosshair_size, 2.f, 24.f, "%.1fpx");
						widgets->slider("Crosshair Gap", "Center spacing", &rbx::g_cfg.crosshair_gap, 0.f, 14.f, "%.1fpx");
						widgets->slider("Thickness", "Line width", &rbx::g_cfg.crosshair_thickness, 1.f, 4.f, "%.1fpx");
						widgets->checkbox("Center Dot", "Draw center pixel dot", &rbx::g_cfg.crosshair_dot);
						widgets->color_picker("Crosshair Color", &rbx::g_cfg.crosshair_color);
						end_visual_details(d);
					}
					draw_info_row("Locked Target", rbx::g_features.current_aim_target.empty() ? "None" : rbx::g_features.current_aim_target);
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 2: VISUALS / ESP
			if (var->gui.tab == 2)
			{
				gui->begin_group();
				{
					begin_visual_section("Boxes & Skeleton ESP", full_h);
					widgets->checkbox("Master ESP", "Enable all player visuals", &rbx::g_cfg.esp_enabled, title_status_safe);
					widgets->checkbox("Team Check", "Hide teammates", &rbx::g_cfg.esp_team_check);
					widgets->checkbox("Alive Check", "Hide dead characters", &rbx::g_cfg.esp_alive_check);
					widgets->slider("Max ESP Distance", "Distance cutoff", &rbx::g_cfg.esp_max_distance, 50.f, 2500.f, "%.0fm");

					if (widgets->action_button(rbx::g_cfg.preview_window ? "Close ESP Preview" : "Open ESP Preview", "active"))
						rbx::g_cfg.preview_window = !rbx::g_cfg.preview_window;

					widgets->checkbox("Box ESP", "2D, Corner, or 3D OBB bounding box", &rbx::g_cfg.esp_boxes);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.esp_boxes); d.x >= 0.f)
					{
						widgets->dropdown("Box Style", "Geometry style", &rbx::g_cfg.esp_box_style, { "Full 2D", "Corner Brackets", "3D OBB Box" });
						widgets->checkbox("Filled Box", "Translucent fill", &rbx::g_cfg.esp_box_filled);
						widgets->slider("Fill Opacity", "Box fill alpha", &rbx::g_cfg.esp_box_fill_alpha, 0.f, 80.f, "%.0f%%");
						widgets->checkbox("Box Outline", "Dark contrast border", &rbx::g_cfg.esp_box_outline);
						widgets->slider("Box Thickness", "Stroke width", &rbx::g_cfg.esp_box_thickness, 1.f, 4.f, "%.1fpx");
						widgets->color_picker("Enemy Color", &rbx::g_cfg.esp_box_color);
						widgets->color_picker("Team Color", &rbx::g_cfg.esp_team_color);
						widgets->color_picker("Friend Color", &rbx::g_cfg.esp_friend_color);
						widgets->color_picker("Priority Color", &rbx::g_cfg.esp_priority_color);
						end_visual_details(d);
					}

					widgets->checkbox("Skeleton ESP", "R15 / R6 bone hierarchy", &rbx::g_cfg.esp_skeleton);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.esp_skeleton); d.x >= 0.f)
					{
						widgets->checkbox("Head Circle", "Circle around head bone", &rbx::g_cfg.esp_head_circle);
						widgets->checkbox("Joint Dots", "Highlight bone joints", &rbx::g_cfg.esp_skeleton_joints);
						widgets->checkbox("Health Color Bones", "Gradient green-to-red by HP", &rbx::g_cfg.esp_skeleton_health_color);
						widgets->slider("Bone Thickness", "Skeleton line width", &rbx::g_cfg.esp_skeleton_thickness, 0.8f, 4.f, "%.1fpx");
						widgets->color_picker("Skeleton Color", &rbx::g_cfg.esp_skeleton_color);
						end_visual_details(d);
					}
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Player Labels & Snaplines", full_h);
					widgets->checkbox("Health Bar", "Vertical HP bar beside box", &rbx::g_cfg.esp_health_bar);
					widgets->checkbox("Numeric Health", "Show exact HP value", &rbx::g_cfg.esp_health_text);
					widgets->checkbox("Username", "Show Roblox Account Name", &rbx::g_cfg.esp_name);
					widgets->checkbox("Display Name", "Show DisplayName instead of Username", &rbx::g_cfg.esp_display_name);
					widgets->checkbox("UserId Badge", "Append [UserId] to label", &rbx::g_cfg.esp_user_id);
					widgets->checkbox("Team Tag", "Show Team name in BrickColor", &rbx::g_cfg.esp_team_tag);
					widgets->checkbox("Distance (m)", "Show distance in studs/meters", &rbx::g_cfg.esp_distance);
					widgets->checkbox("Held Tool / Weapon", "Scan character for equipped Tool", &rbx::g_cfg.esp_tool);
					widgets->checkbox("Velocity Readout", "Show movement speed in studs/s", &rbx::g_cfg.esp_velocity);

					widgets->checkbox("Snaplines", "Draw lines to players", &rbx::g_cfg.esp_snaplines);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.esp_snaplines); d.x >= 0.f)
					{
						widgets->dropdown("Line Origin", "Screen anchor point", &rbx::g_cfg.esp_snapline_origin, { "Bottom", "Center", "Top" });
						widgets->slider("Line Thickness", "Snapline stroke width", &rbx::g_cfg.esp_snapline_thickness, 0.5f, 4.f, "%.1fpx");
						widgets->color_picker("Snapline Color", &rbx::g_cfg.esp_snapline_color);
						end_visual_details(d);
					}
					draw_info_row("Visible ESP Targets", std::to_string(rbx::g_features.visible_esp_count));
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 3: RADAR & HUD
			if (var->gui.tab == 3)
			{
				gui->begin_group();
				{
					begin_visual_section("2D Radar Overlay", full_h);
					widgets->checkbox("Enable 2D Radar", "Top-down relative player radar", &rbx::g_cfg.radar_enabled, title_status_safe);
					widgets->dropdown("Radar Shape", "Circle or rounded square", &rbx::g_cfg.radar_shape, { "Circle", "Square" });
					widgets->checkbox("Rotate With Camera", "Align top of radar with look direction", &rbx::g_cfg.radar_rotate);
					widgets->checkbox("Camera FOV Cone", "Show view frustum cone on radar", &rbx::g_cfg.radar_fov_cone);
					widgets->checkbox("Radar Player Names", "Label dots with player names", &rbx::g_cfg.radar_names);
					widgets->slider("Radar X Pos", "Horizontal screen position", &rbx::g_cfg.radar_x, 0.f, 1600.f, "%.0fpx");
					widgets->slider("Radar Y Pos", "Vertical screen position", &rbx::g_cfg.radar_y, 0.f, 900.f, "%.0fpx");
					widgets->slider("Radar Radius", "Panel size", &rbx::g_cfg.radar_radius, 50.f, 220.f, "%.0fpx");
					widgets->slider("World Range", "Studs covered by radar radius", &rbx::g_cfg.radar_range, 40.f, 600.f, "%.0fm");
					widgets->slider("Dot Size", "Player dot radius", &rbx::g_cfg.radar_dot_size, 2.f, 10.f, "%.1fpx");
					widgets->slider("Radar Opacity", "Panel alpha", &rbx::g_cfg.radar_opacity, 15.f, 100.f, "%.0f%%");
					widgets->color_picker("Radar Background", &rbx::g_cfg.radar_bg_color);
					widgets->color_picker("Radar Border", &rbx::g_cfg.radar_border_color);
					widgets->color_picker("Enemy Dot Color", &rbx::g_cfg.radar_enemy_color);
					widgets->color_picker("Ally Dot Color", &rbx::g_cfg.radar_ally_color);
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("HUD & Telemetry Bar", full_h);
					widgets->checkbox("Watermark Bar", "Top-left Lumin RBX status bar", &rbx::g_cfg.show_watermark);
					widgets->checkbox("Local Stats Strip", "Pos, Velocity, FOV, Time, Players", &rbx::g_cfg.hud_local_stats);
					widgets->slider("HUD Opacity", "Watermark transparency", &rbx::g_cfg.hud_opacity, 20.f, 100.f, "%.0f%%");
					draw_info_row("Total Players", std::to_string(snap.players.size()));
					draw_info_row("Local Health", std::to_string(static_cast<int>(snap.local.health)) + " / " + std::to_string(static_cast<int>(snap.local.max_health)));
					char pos_buf[64];
					std::snprintf(pos_buf, sizeof(pos_buf), "%.1f, %.1f, %.1f", snap.local.root_pos.x, snap.local.root_pos.y, snap.local.root_pos.z);
					draw_info_row("Local Position", pos_buf);
					char vel_buf[32];
					std::snprintf(vel_buf, sizeof(vel_buf), "%.2f s/s", snap.local.velocity.length());
					draw_info_row("Local Speed", vel_buf);
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("HUD Customization", full_h);
					widgets->checkbox("Movable HUD", "Enable custom HUD position & scale", &rbx::g_cfg.show_watermark, title_status_safe);
					widgets->slider("HUD X Pos", "Horizontal screen position", &rbx::g_cfg.hud_x, 0.f, 1600.f, "%.0fpx");
					widgets->slider("HUD Y Pos", "Vertical screen position", &rbx::g_cfg.hud_y, 0.f, 900.f, "%.0fpx");
					widgets->slider("HUD Scale", "Text & panel size multiplier", &rbx::g_cfg.hud_scale, 50.f, 200.f, "%.0f%%");
					widgets->slider("HUD Opacity", "Panel transparency", &rbx::g_cfg.hud_opacity, 20.f, 100.f, "%.0f%%");
					widgets->color_picker("HUD Accent Color", &rbx::g_cfg.hud_color);
					widgets->checkbox("Local Stats Strip", "Pos, Velocity, FOV, Time, Players", &rbx::g_cfg.hud_local_stats);
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 4: WORLD (FULLBRIGHT, NO FOG, TIME SET WORLD)
			if (var->gui.tab == 4)
			{
				gui->begin_group();
				{
					begin_visual_section("Fullbright & Fog / PostFX", full_h);
					widgets->checkbox("Fullbright", "Max ambient & brightness, remove shadows", &rbx::g_cfg.world_fullbright, title_status_safe);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.world_fullbright); d.x >= 0.f)
					{
						widgets->slider("Brightness", "Lighting.Brightness", &rbx::g_cfg.world_brightness, 0.5f, 10.f, "%.1f");
						widgets->slider("Exposure", "Lighting.ExposureCompensation", &rbx::g_cfg.world_exposure, -2.f, 3.f, "%.2f");
						widgets->checkbox("Disable GlobalShadows", "Brighten shadowed corners", &rbx::g_cfg.world_no_shadows);
						end_visual_details(d);
					}

					widgets->checkbox("No Fog & Clear Atmosphere", "Sets FogEnd=100k & Atmosphere Density/Haze=0", &rbx::g_cfg.world_no_fog, title_status_safe);
					widgets->checkbox("Disable BlurEffect", "Removes motion/menu blur", &rbx::g_cfg.world_no_blur);
					widgets->checkbox("Disable DepthOfField", "Removes distance blur", &rbx::g_cfg.world_no_dof);
					widgets->checkbox("Disable BloomEffect", "Removes glare bloom", &rbx::g_cfg.world_no_bloom);
					widgets->checkbox("Disable ColorCorrection", "Removes dark tint filters", &rbx::g_cfg.world_no_cc);
					widgets->checkbox("Disable SunRaysEffect", "Removes sun ray glare", &rbx::g_cfg.world_no_sunrays);

					widgets->checkbox("Override World Gravity", "Modify Workspace.World.Gravity", &rbx::g_cfg.world_gravity_override, title_status_warning);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.world_gravity_override); d.x >= 0.f)
					{
						widgets->slider("Gravity", "Default Roblox is 196.2", &rbx::g_cfg.world_gravity, 0.f, 400.f, "%.1f");
						if (widgets->action_button("Zero-G (0)", "")) { rbx::g_cfg.world_gravity = 0.f; }
						if (widgets->action_button("Moon Gravity (35)", "")) { rbx::g_cfg.world_gravity = 35.f; }
						if (widgets->action_button("Normal Gravity (196.2)", "reset")) { rbx::g_cfg.world_gravity = 196.2f; }
						end_visual_details(d);
					}
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Time Set World & Sky", full_h);
					widgets->checkbox("Override ClockTime", "Lock Lighting.ClockTime", &rbx::g_cfg.world_time_override, title_status_safe);
					widgets->slider("ClockTime (Hours)", "00:00 Midnight - 12:00 Noon - 24:00", &rbx::g_cfg.world_clock_time, 0.f, 24.f, "%.2f h");
					ImGui::SameLine();
					ImGui::Text("offset: %s", rbx::g_offsets.clock_time_offset() != 0
						? (std::string("0x") + std::to_string(rbx::g_offsets.clock_time_offset())).c_str()
						: "live-resolve");
					if (widgets->action_button("Dawn (06:00)", "")) { rbx::g_cfg.world_time_override = true; rbx::g_cfg.world_clock_time = 6.f; }
					if (widgets->action_button("Noon (12:00)", "")) { rbx::g_cfg.world_time_override = true; rbx::g_cfg.world_clock_time = 12.f; }
					if (widgets->action_button("Sunset (18:30)", "")) { rbx::g_cfg.world_time_override = true; rbx::g_cfg.world_clock_time = 18.5f; }
					if (widgets->action_button("Midnight (00:00)", "")) { rbx::g_cfg.world_time_override = true; rbx::g_cfg.world_clock_time = 0.f; }

					widgets->checkbox("Auto Time Cycle", "Continuously advance day/night cycle", &rbx::g_cfg.world_time_cycle);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.world_time_cycle); d.x >= 0.f)
					{
						widgets->slider("Cycle Speed", "Hours per second", &rbx::g_cfg.world_time_cycle_speed, 0.2f, 12.f, "%.1f h/s");
						end_visual_details(d);
					}

					widgets->checkbox("Custom Lighting & Sky", "Override Ambient, FogColor, Stars", &rbx::g_cfg.world_custom_lighting);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.world_custom_lighting); d.x >= 0.f)
					{
						widgets->color_picker("Ambient Color", &rbx::g_cfg.world_ambient);
						widgets->color_picker("Outdoor Ambient", &rbx::g_cfg.world_outdoor_ambient);
						widgets->color_picker("Fog Color", &rbx::g_cfg.world_fog_color);
						widgets->slider("Sun Latitude", "GeographicLatitude", &rbx::g_cfg.world_geo_latitude, -90.f, 90.f, "%.1f");
						widgets->slider("Sky Star Count", "Night sky stars", &rbx::g_cfg.env_star_count, 0.f, 10000.f, "%.0f");
						end_visual_details(d);
					}
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 5: MOVEMENT (FLY, SPEED, NOCLIP, WAYPOINTS)
			if (var->gui.tab == 5)
			{
				gui->begin_group();
				{
					begin_visual_section("Fly & Character Exploits", full_h);
					widgets->checkbox("Enable Fly", "WASD + Space/Shift camera flight", &rbx::g_cfg.move_fly, title_status_danger);
					widgets->keybind("Fly Toggle Key", "Quick toggle fly", &rbx::g_cfg.move_fly_key);
					widgets->dropdown("Fly Mode", "Velocity is smoother; Position ignores gravity", &rbx::g_cfg.move_fly_mode, { "Velocity Fly", "Position (CFrame) Fly" });
					widgets->slider("Fly Speed", "Flight speed", &rbx::g_cfg.move_fly_speed, 10.f, 350.f, "%.0f");

					widgets->checkbox("Noclip", "Clear CanCollide flag on character parts", &rbx::g_cfg.move_noclip, title_status_danger);
					widgets->checkbox("Infinite Air Jump", "Press Space mid-air to boost up", &rbx::g_cfg.move_inf_jump, title_status_warning);
					widgets->checkbox("Bunny Hop", "Auto-jumps on a timer while Space is held (grounded)", &rbx::g_cfg.move_bunny_hop, title_status_warning);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.move_bunny_hop); d.x >= 0.f)
					{
						widgets->keybind("Bunny Hop Key", "Toggle/hold bunny hop", &rbx::g_cfg.move_bunny_hop_key);
						widgets->slider("Hop Interval", "Seconds between hops (0 = every grounded frame)", &rbx::g_cfg.move_bunny_hop_interval, 0.f, 1.0f, "%.2fs");
						end_visual_details(d);
					}
					widgets->checkbox("Spinbot", "Rotate HumanoidRootPart yaw continuously", &rbx::g_cfg.move_spinbot, title_status_warning);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.move_spinbot); d.x >= 0.f)
					{
						widgets->slider("Spin Speed", "Radians per second", &rbx::g_cfg.move_spin_speed, 1.f, 40.f, "%.1f");
						end_visual_details(d);
					}
					widgets->checkbox("Forward Teleport", "Keybind teleports 28 studs forward", &rbx::g_cfg.move_click_tp, title_status_warning);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.move_click_tp); d.x >= 0.f)
					{
						widgets->keybind("TP Forward Key", "Trigger teleport", &rbx::g_cfg.move_click_tp_key);
						end_visual_details(d);
					}

					widgets->checkbox("Anti-AFK", "Injects input after idle time so Roblox does not kick you", &rbx::g_cfg.anti_afk_enabled, title_status_safe);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.anti_afk_enabled); d.x >= 0.f)
					{
						widgets->slider("Idle Interval", "Seconds without input before the pulse fires", &rbx::g_cfg.anti_afk_interval, 5.f, 300.f, "%.0fs");
						widgets->dropdown("Pulse Mode", "Synthetic input sent on each pulse", &rbx::g_cfg.anti_afk_mode, { "Mouse Jiggle", "Key Tap", "Both" });
						widgets->keybind("Tap Key", "Key tapped in Key Tap / Both mode", &rbx::g_cfg.anti_afk_key);
						end_visual_details(d);
					}
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Speed, Jump & Waypoints", full_h);
					widgets->checkbox("Lock WalkSpeed", "Continuously write Humanoid.Walkspeed", &rbx::g_cfg.move_walkspeed_enabled, title_status_warning);
					widgets->slider("WalkSpeed", "Default is 16", &rbx::g_cfg.move_walkspeed, 4.f, 250.f, "%.0f");

					widgets->checkbox("Lock JumpPower", "Continuously write Humanoid.JumpPower", &rbx::g_cfg.move_jumppower_enabled, title_status_warning);
					widgets->slider("JumpPower", "Default is 50", &rbx::g_cfg.move_jumppower, 10.f, 300.f, "%.0f");

					static char wp_name[48] = "Base";
					widgets->text_field("Waypoint Name", wp_name, sizeof(wp_name), false, "");
					if (widgets->primary_button("Save Current Position", "active"))
					{
						rbx::g_features.add_waypoint(wp_name, snap.local.root_pos);
						notify->add_notify("Waypoint saved", wp_name, success);
					}

					for (size_t i = 0; i < rbx::g_features.waypoints.size(); ++i)
					{
						const auto& wp = rbx::g_features.waypoints[i];
						char desc[64];
						std::snprintf(desc, sizeof(desc), "%.1f, %.1f, %.1f", wp.pos.x, wp.pos.y, wp.pos.z);
						if (widgets->card_button(wp.name, desc, "Teleport"))
						{
							if (rbx::g_sdk.teleport_local_to(wp.pos))
								notify->add_notify("Teleported", wp.name, success);
							else
								notify->add_notify("Teleport unavailable", "Check R/W attachment", warning);
						}
					}
					if (!rbx::g_features.waypoints.empty() && widgets->action_button("Clear Waypoints", "reset"))
						rbx::g_features.waypoints.clear();

					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 6: CAMERA SETTINGS & FPS UNLOCKER
			if (var->gui.tab == 6)
			{
				gui->begin_group();
				{
					begin_visual_section("Camera Settings", full_h);
					widgets->checkbox("Override FOV", "Write Camera.FieldOfView", &rbx::g_cfg.cam_fov_enabled, title_status_safe);
					widgets->slider("Field of View", "Degrees (default 70)", &rbx::g_cfg.cam_fov, 30.f, 120.f, "%.0f deg");

					widgets->checkbox("Zoom Unlocker", "Unlock Player Min/MaxZoomDistance", &rbx::g_cfg.cam_zoom_unlock, title_status_safe);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.cam_zoom_unlock); d.x >= 0.f)
					{
						widgets->slider("Min Zoom", "Minimum camera distance", &rbx::g_cfg.cam_min_zoom, 0.f, 20.f, "%.1f");
						widgets->slider("Max Zoom", "Maximum camera zoom out", &rbx::g_cfg.cam_max_zoom, 20.f, 5000.f, "%.0f");
						end_visual_details(d);
					}

					// Camera takeover (CFrame 0xC0/Pos 0xE4 resolvidos no dump 70bb796)
					{
						const auto camst = rbx::camera_tools::status();
						const int own = static_cast<int>(camst.owner);
						const char* owner_name = (own == 1) ? "Aim" : (own == 2) ? "WallPeek" : (own == 3) ? "Freecam" : "Engine";
						draw_info_row("Camera Owner", owner_name, clr->accent.Value);
					}
					widgets->checkbox("Freecam", "Detach camera from character (WASD + Space/Ctrl, wheel = speed). CameraType forced to Scriptable while active.", &rbx::g_cfg.freecam_enabled);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.freecam_enabled); d.x >= 0.f)
					{
						widgets->slider("Freecam Speed", "Units per second", &rbx::g_cfg.freecam_speed, 5.f, 300.f, "%.0f");
						end_visual_details(d);
					}

					widgets->checkbox("Wall Peek", "Hold key to push camera forward through walls. Restores on release. Read-only to server.", &rbx::g_cfg.wallpeek_enabled);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.wallpeek_enabled); d.x >= 0.f)
					{
						widgets->keybind("Wall Peek Key", "Hold to push camera through walls", &rbx::g_cfg.wallpeek_key);
						widgets->slider("Peek Distance", "How far the eye pushes forward (studs)", &rbx::g_cfg.wallpeek_distance, 1.f, 30.f, "%.1f");
						widgets->slider("Peek NearPlaneZ", "Lower = see closer through geometry (0.005 is aggressive)", &rbx::g_cfg.wallpeek_near_plane, 0.001f, 0.1f, "%.3f");
						end_visual_details(d);
					}

					widgets->checkbox("Camera Offset", "Humanoid.CameraOffset (shoulder peek)", &rbx::g_cfg.cam_offset_enabled);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.cam_offset_enabled); d.x >= 0.f)
					{
						widgets->slider("Offset X", "Right/Left offset", &rbx::g_cfg.cam_offset_x, -10.f, 10.f, "%.1f");
						widgets->slider("Offset Y", "Up/Down offset", &rbx::g_cfg.cam_offset_y, -10.f, 10.f, "%.1f");
						widgets->slider("Offset Z", "Forward/Back offset", &rbx::g_cfg.cam_offset_z, -10.f, 10.f, "%.1f");
						end_visual_details(d);
					}

					widgets->checkbox("Override CameraMode", "Classic / FirstPerson / Orbital", &rbx::g_cfg.cam_mode_override);
					if (const c_vec2 d = begin_visual_details(&rbx::g_cfg.cam_mode_override); d.x >= 0.f)
					{
						widgets->dropdown("Camera Mode", "Player.CameraMode", &rbx::g_cfg.cam_mode, { "Classic", "LockFirstPerson", "Orbital" });
						end_visual_details(d);
					}

					if (widgets->action_button("Reset Spectate to Local", "reset"))
					{
						rbx::g_features.spectating_player_name.clear();
						if (rbx::g_sdk.set_camera_subject(snap.local.humanoid))
							notify->add_notify("Camera restored", "LocalPlayer Humanoid", success);
					}
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("FPS Unlocker & Engine Readout", full_h);
					widgets->checkbox("FPS Unlocker", "Write TaskScheduler.MaxFPS", &rbx::g_cfg.fps_unlock_enabled, title_status_safe);
					widgets->slider("Target Max FPS", "Frame rate cap", &rbx::g_cfg.fps_cap, 30.f, 999.f, "%.0f FPS");
					if (widgets->action_button("60 FPS", "")) { rbx::g_cfg.fps_unlock_enabled = true; rbx::g_cfg.fps_cap = 60.f; }
					if (widgets->action_button("144 FPS", "")) { rbx::g_cfg.fps_unlock_enabled = true; rbx::g_cfg.fps_cap = 144.f; }
					if (widgets->action_button("240 FPS", "")) { rbx::g_cfg.fps_unlock_enabled = true; rbx::g_cfg.fps_cap = 240.f; }
					if (widgets->action_button("999 FPS (Uncapped)", "")) { rbx::g_cfg.fps_unlock_enabled = true; rbx::g_cfg.fps_cap = 999.f; }

					draw_info_row("Live Camera FOV", std::to_string(static_cast<int>(snap.camera_fov + 0.5f)) + " deg");
					draw_info_row("Live TaskScheduler FPS", std::to_string(static_cast<int>(snap.max_fps + 0.5f)));
					draw_info_row("Live ClockTime", std::to_string(snap.clock_time).substr(0, 5) + " h");
					draw_info_row("Live Gravity", std::to_string(snap.gravity).substr(0, 6));
					end_visual_section();

					begin_visual_section("Environment / Sky / Terrain", -1.f);
					widgets->checkbox("Override Environment", "Write Lighting/Atmosphere/Sky/Terrain (restores on disable)", &rbx::g_cfg.env_enabled, title_status_safe);
					widgets->slider("Atmosphere Density", "Lower = clearer long range", &rbx::g_cfg.env_atmo_density, 0.f, 1.f, "%.2f");
					widgets->slider("Atmosphere Haze", "Fog/haze amount", &rbx::g_cfg.env_atmo_haze, 0.f, 10.f, "%.2f");
					widgets->slider("Atmosphere Glare", "Sun glare", &rbx::g_cfg.env_atmo_glare, 0.f, 10.f, "%.2f");
					widgets->slider("Atmosphere Offset", "Horizon offset", &rbx::g_cfg.env_atmo_start, 0.f, 1.f, "%.2f");
					widgets->slider("Sky Star Count", "Night stars", &rbx::g_cfg.env_star_count, 0.f, 10000.f, "%.0f");
					widgets->slider("Sun Angular Size", "Sun size (deg)", &rbx::g_cfg.env_sun_size, 0.f, 60.f, "%.1f");
					widgets->slider("Moon Angular Size", "Moon size (deg)", &rbx::g_cfg.env_moon_size, 0.f, 60.f, "%.1f");
					widgets->checkbox("Global Shadows", "Lighting.GlobalShadows", &rbx::g_cfg.env_global_shadows);
					widgets->slider("Water Transparency", "0 = opaque, 1 = invisible", &rbx::g_cfg.env_water_transparency, 0.f, 1.f, "%.2f");
					widgets->slider("Water Wave Size", "Wave amplitude", &rbx::g_cfg.env_water_wave_size, 0.f, 2.f, "%.2f");
					widgets->slider("Water Wave Speed", "Wave speed", &rbx::g_cfg.env_water_wave_speed, 0.f, 100.f, "%.1f");
					draw_info_row("Live Atmosphere", snap.atmosphere ? "present" : "none");
					draw_info_row("Live Sky", snap.sky ? "present" : "none");
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 7: INFO PLAYERS EXPLORER
			if (var->gui.tab == 7)
			{
				static int selected_idx = 0;
				static char player_filter[64] = "";

				std::vector<const rbx::PlayerData*> filtered;
				for (const auto& p : snap.players)
				{
					if (player_filter[0] == '\0' || visual_contains_ci(p.name, player_filter) || visual_contains_ci(p.display_name, player_filter))
						filtered.push_back(&p);
				}
				if (selected_idx >= static_cast<int>(filtered.size()))
					selected_idx = 0;

				gui->begin_group();
				{
					begin_visual_section("Server Players", full_h);
					widgets->text_field("Filter Players", player_filter, sizeof(player_filter), false, "");

					for (int i = 0; i < static_cast<int>(filtered.size()); ++i)
					{
						const rbx::PlayerData* p = filtered[i];
						char meta[96];
						std::snprintf(meta, sizeof(meta), "%s | HP %.0f | %.0fm%s",
							p->team_name.empty() ? "No Team" : p->team_name.c_str(),
							p->health,
							p->distance_to_local,
							p->is_local ? " [YOU]" : "");
						const char* btn = (i == selected_idx) ? "Selected" : "Inspect";
						if (widgets->card_button(p->name, meta, btn))
						{
							selected_idx = i;
							var->gui.preview_target = p->name;   // preview window follows the list
						}
					}
					if (filtered.empty())
						draw_info_row("Status", "No players found");
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Player Inspector", full_h);
					if (!filtered.empty())
					{
						const rbx::PlayerData* sel = filtered[selected_idx];

						draw_info_row("Username", sel->name);
						draw_info_row("DisplayName", sel->display_name);
						draw_info_row("UserId", std::to_string(sel->user_id));
						draw_info_row("AccountAge", std::to_string(sel->account_age) + " days");
						draw_info_row("Team", sel->team_name.empty() ? "None" : sel->team_name, sel->team_color);
						draw_info_row("Health", std::to_string(static_cast<int>(sel->health)) + " / " + std::to_string(static_cast<int>(sel->max_health)));
						draw_info_row("WalkSpeed / Jump", std::to_string(static_cast<int>(sel->walkspeed)) + " / " + std::to_string(static_cast<int>(sel->jump_power)));
						draw_info_row("Equipped Tool", sel->current_tool.empty() ? "None" : sel->current_tool);
						char pos_s[64];
						std::snprintf(pos_s, sizeof(pos_s), "%.1f, %.1f, %.1f", sel->root_pos.x, sel->root_pos.y, sel->root_pos.z);
						draw_info_row("Position", pos_s);
						char dist_s[32];
						std::snprintf(dist_s, sizeof(dist_s), "%.1f m (%.1f s/s)", sel->distance_to_local, sel->velocity.length());
						draw_info_row("Distance / Speed", dist_s);

						if (widgets->primary_button("Teleport To Player", "active"))
						{
							if (rbx::g_sdk.teleport_local_to(sel->root_pos + rbx::Vec3{ 0.f, 3.f, 0.f }))
								notify->add_notify("Teleported", sel->name, success);
							else
								notify->add_notify("Teleport blocked", "Need live R/W access", warning);
						}
						if (widgets->action_button("Spectate Player", ""))
						{
							rbx::g_features.spectating_player_name = sel->name;
							if (rbx::g_sdk.set_camera_subject(sel->humanoid))
								notify->add_notify("Spectating", sel->name, success);
							else
								notify->add_notify("Spectate failed", "Humanoid unavailable", warning);
						}
						if (widgets->action_button(rbx::g_features.is_whitelisted(sel->name) ? "Remove Whitelist" : "Whitelist (Friend)", ""))
						{
							rbx::g_features.toggle_whitelist(sel->name);
							notify->add_notify("Whitelist updated", sel->name, success);
						}
						if (widgets->action_button(rbx::g_features.is_priority(sel->name) ? "Clear Priority" : "Mark Priority Target", ""))
						{
							rbx::g_features.toggle_priority(sel->name);
							notify->add_notify("Priority updated", sel->name, warning);
						}
						if (widgets->action_button("Copy Player Info", "copy"))
						{
							char clip[256];
							std::snprintf(clip, sizeof(clip), "%s (%s) | UserId: %lld | Age: %d days | Pos: %.1f, %.1f, %.1f",
								sel->name.c_str(), sel->display_name.c_str(), static_cast<long long>(sel->user_id),
								sel->account_age, sel->root_pos.x, sel->root_pos.y, sel->root_pos.z);
							copy_text_to_clipboard(clip);
							notify->add_notify("Copied to clipboard", sel->name, success);
						}
					}
					else
					{
						draw_info_row("Inspector", "Select a player from the left list");
					}
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 8: STEALTH / STREAM SPOOFER
			if (var->gui.tab == 8)
			{
				gui->begin_group();
				{
					begin_visual_section("Stream Spoofer (OBS / Discord)", full_h);
					widgets->dropdown("Streamproof Mode", "Hide overlay + menu from OBS, Discord, Teams, Snipping Tool", &rbx::g_cfg.streamproof_mode,
						{ "Off (Visible in Capture)", "Exclude From Capture (Invisible)", "Blackout Monitor (WDA_MONITOR)" });
					widgets->checkbox("Hide From Taskbar", "Use WS_EX_TOOLWINDOW to hide from taskbar & Alt+Tab", &rbx::g_cfg.hide_from_taskbar, title_status_safe);
					widgets->checkbox("Match Roblox Window", "Auto-align overlay to Roblox client rect", &rbx::g_cfg.match_roblox_window);
					widgets->keybind("Menu Toggle Key", "Show/hide menu & toggle click-through", &rbx::g_cfg.menu_key);
					widgets->keybind("Panic Unload Key", "Immediately close overlay process", &rbx::g_cfg.panic_key);

					if (widgets->primary_button("Force Re-Apply Stream Spoofer", "active"))
					{
						rbx::g_features.last_affinity_mode = -1;
						notify->add_notify("Stream Spoofer Applied",
							rbx::g_cfg.streamproof_mode == 1 ? "WDA_EXCLUDEFROMCAPTURE" : (rbx::g_cfg.streamproof_mode == 2 ? "WDA_MONITOR" : "WDA_NONE"),
							success);
					}
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Overlay & Capture Diagnostics", full_h);
					draw_info_row("SetWindowDisplayAffinity", rbx::g_features.streamproof_ok ? std::string("ACTIVE (OK)") : ("Failed err " + std::to_string(rbx::g_features.streamproof_err)),
						rbx::g_features.streamproof_ok ? c_vec4(0.30f, 0.88f, 0.55f, 1.f) : c_vec4(1.f, 0.35f, 0.38f, 1.f));
					draw_info_row("OBS / Discord Capture", rbx::g_cfg.streamproof_mode == 1 ? "Hidden (Invisible)" : (rbx::g_cfg.streamproof_mode == 2 ? "Blackout" : "Visible"));
					draw_info_row("Click-Through State", rbx::g_cfg.menu_open ? "Interactive (Menu Open)" : "Pass-Through (Game Focus)");
					draw_info_row("Overlay Framerate", std::to_string(static_cast<int>(ImGui::GetIO().Framerate)) + " FPS");

					widgets->checkbox("Overlay VSync", "Sync overlay Present() with monitor refresh", &rbx::g_cfg.vsync);
					widgets->checkbox("Preview Simulation", "Show 3D simulated players when Roblox is closed", &rbx::g_cfg.preview_simulation);
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 9: OFFSETS & PROCESS ATTACHMENT
			if (var->gui.tab == 9)
			{
				gui->begin_group();
				{
					begin_visual_section("Roblox Process & Pointers", full_h);
					widgets->checkbox("Auto Attach", "Poll for RobloxPlayerBeta.exe automatically", &rbx::g_cfg.auto_attach);
					if (widgets->primary_button("Attach / Refresh Now", "active"))
					{
						if (rbx::g_memory.attach())
							notify->add_notify("Attached", rbx::g_memory.status_text(), success);
						else
							notify->add_notify("Attach Status", rbx::g_memory.status_text(), warning);
					}
					if (widgets->action_button("Detach Handle", "reset"))
					{
						rbx::g_memory.detach();
						notify->add_notify("Detached", "Process handle closed", warning);
					}

					draw_info_row("Status", rbx::g_memory.status_text());
					char hex_buf[32];
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(rbx::g_memory.base_address()));
					draw_info_row("Module Base", hex_buf);
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(snap.visual_engine));
					draw_info_row("VisualEngine", hex_buf);
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(snap.data_model));
					draw_info_row("DataModel", hex_buf);
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(snap.workspace));
					draw_info_row("Workspace", hex_buf);
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(snap.players_service));
					draw_info_row("Players", hex_buf);
					std::snprintf(hex_buf, sizeof(hex_buf), "0x%llX", static_cast<unsigned long long>(snap.lighting));
					draw_info_row("Lighting", hex_buf);
					draw_info_row("PlaceVersion", std::to_string(snap.place_version));
					draw_info_row("ServerIP", snap.server_ip.empty() ? "N/A" : snap.server_ip);
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Offsets JSON Manager", full_h);
					rbx::g_offsets.recompute_stats();
					draw_info_row("Target Version", rbx::g_offsets.version);
					draw_info_row("Updated At", rbx::g_offsets.updated_at);
					draw_info_row("Active Offsets", std::to_string(rbx::g_offsets.loaded_count) + " non-zero");
					draw_info_row("Zeroed Offsets", std::to_string(rbx::g_offsets.zero_count) + " zero (e.g. CamPos/Rot)");
					draw_info_row("Load Status", rbx::g_offsets.last_load_status);

					if (widgets->primary_button("Reload offsets.json", "active"))
					{
						if (rbx::g_offsets.load_from_json("offsets.json"))
							notify->add_notify("Offsets Reloaded", rbx::g_offsets.last_load_status, success);
						else
							notify->add_notify("Reload Failed", rbx::g_offsets.last_load_status, error);
					}
					ImGui::SameLine();
					static char json_path[512] = "offsets.json";
					ImGui::PushItemWidth(260.f);
					ImGui::InputText("##member_json", json_path, IM_ARRAYSIZE(json_path));
					ImGui::PopItemWidth();
					ImGui::SameLine();
					if (widgets->action_button("Load member json", "active"))
					{
						if (rbx::g_offsets.load_from_json(json_path))
							notify->add_notify("Member offsets loaded", rbx::g_offsets.last_load_status, success);
						else
							notify->add_notify("Member load failed", rbx::g_offsets.last_load_status, error);
					}

					if (widgets->primary_button("Load offsets.h (function RVAs)", "active"))
					{
						if (rbx::g_offsets.load_function_header("offsets.h"))
							notify->add_notify("Function RVAs loaded",
								std::to_string(rbx::fn::loaded_count()) + " entries", success);
						else
							notify->add_notify("RVA load failed", "could not parse offsets.h", error);
					}
					ImGui::SameLine();
					static char header_path[512] = "offsets.h";
					ImGui::PushItemWidth(260.f);
					ImGui::InputText("##function_header", header_path, IM_ARRAYSIZE(header_path));
					ImGui::PopItemWidth();
					ImGui::SameLine();
					if (widgets->action_button("Load header", "active"))
					{
						if (rbx::g_offsets.load_function_header(header_path))
							notify->add_notify("Function RVAs loaded",
								std::to_string(rbx::fn::loaded_count()) + " entries", success);
						else
							notify->add_notify("RVA load failed", "could not parse " + std::string(header_path), error);
					}

					if (widgets->action_button("Export offsets.json", "copy"))
					{
						if (rbx::g_offsets.save_to_json("offsets.json"))
							notify->add_notify("Exported", "Saved offsets.json next to exe", success);
						else
							notify->add_notify("Export Failed", "Could not write offsets.json", error);
					}
					draw_info_row("Member source", rbx::g_offsets.source_json.empty() ? "(built-in)" : rbx::g_offsets.source_json);
					draw_info_row("Function source", rbx::g_offsets.source_header.empty() ? "(none)" : rbx::g_offsets.source_header);
					draw_info_row("Function RVAs loaded", std::to_string(rbx::fn::loaded_count()));
					draw_info_row("Lighting.ClockTime offset", rbx::g_offsets.clock_time_offset() != 0
						? (std::string("0x") + std::to_string(rbx::g_offsets.clock_time_offset()))
						: "not dumped (live resolve)");

					if (widgets->primary_button("Auto-Detect From Memory", "active"))
					{
						const rbx::OffsetDumpResult dump = rbx::dump_offsets_from_memory(true);
						notify->add_notify(dump.ok ? "Offsets Dumped" : "Dump Empty",
							dump.status, dump.ok ? success : warning);
					}
					{
						const rbx::OffsetDumpResult last_dump = rbx::last_offset_dump();
						if (!last_dump.status.empty())
							draw_info_row("Last Dump", last_dump.status);
					}
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 10: CONFIG & THEME
			if (var->gui.tab == 10)
			{
				gui->begin_group();
				{
					begin_visual_section("Configuration & Layout", full_h);
					if (widgets->primary_button("Save Config (lumin_roblox.cfg)", "active"))
					{
						if (rbx::g_features.save_config("lumin_roblox.cfg"))
							notify->add_notify("Config Saved", "lumin_roblox.cfg", success);
					}
					if (widgets->action_button("Load Config (lumin_roblox.cfg)", "copy"))
					{
						if (rbx::g_features.load_config("lumin_roblox.cfg"))
							notify->add_notify("Config Loaded", "lumin_roblox.cfg", success);
						else
							notify->add_notify("Load Failed", "lumin_roblox.cfg not found", warning);
					}
					if (widgets->action_button("Reset All Cheat Settings", "reset"))
					{
						rbx::g_cfg = rbx::CheatConfig{};
						rbx::g_features.last_affinity_mode = -1;
						notify->add_notify("Reset", "All settings restored to defaults", warning);
					}

					widgets->text_field("Menu Title", var->gui.profile_name, sizeof(var->gui.profile_name), false, "");
					float gui_scale = static_cast<float>(var->gui.stored_dpi);
					if (widgets->slider("GUI Scale", "Menu DPI multiplier", &gui_scale, 100.f, 180.f, "%.0f%%"))
						set_gui_scale_percent(gui_scale);
					widgets->checkbox("Compact Layout", "Tighter menu spacing", &var->gui.compact_layout);
					widgets->slider("Window Rounding", "Corner radius", &var->gui.window_rounding, 4.f, 18.f, "%.0fpx");
					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Profile Manager", full_h);
					static char profile_name_buf[64] = "Default";
					widgets->text_field("Profile Name", profile_name_buf, sizeof(profile_name_buf), false, "");

					if (widgets->primary_button("Save as Profile", "active"))
					{
						if (rbx::g_features.save_profile(profile_name_buf))
							notify->add_notify("Profile Saved", profile_name_buf, success);
						else
							notify->add_notify("Save Failed", "Could not save profile", error);
					}

					if (widgets->action_button("Refresh List", "copy"))
					{
						rbx::g_features.refresh_profiles();
						notify->add_notify("Profiles", "List refreshed", success);
					}

					draw_info_row("Active Profile", rbx::g_features.active_profile);

					for (size_t i = 0; i < rbx::g_features.profile_names.size(); ++i)
					{
						const auto& pname = rbx::g_features.profile_names[i];
						bool is_active = (pname == rbx::g_features.active_profile);
						char btn_load[64], btn_del[64];
						std::snprintf(btn_load, sizeof(btn_load), "%s##load%zu", is_active ? "Active" : "Load", i);
						std::snprintf(btn_del, sizeof(btn_del), "X##del%zu", i);

						if (widgets->action_button(btn_load, ""))
						{
							if (rbx::g_features.load_profile(pname))
								notify->add_notify("Profile Loaded", pname, success);
							else
								notify->add_notify("Load Failed", pname, error);
						}
						gui->sameline();
						if (widgets->action_button(btn_del, "reset"))
						{
							if (rbx::g_features.delete_profile(pname))
								notify->add_notify("Profile Deleted", pname, success);
							else
								notify->add_notify("Delete Failed", pname, error);
						}
					}

					if (rbx::g_features.profile_names.empty())
						draw_info_row("Status", "No profiles saved yet");

					end_visual_section();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Appearance", full_h);

					const int skin_count = theme->count();
					std::vector<std::string> skin_names;
					skin_names.reserve(skin_count);
					for (int i = 0; i < skin_count; ++i)
						skin_names.emplace_back(theme->at(i).name);

					int skin_index = var->gui.theme_index;
					if (skin_index < 0 || skin_index >= skin_count)
						skin_index = 0;

					if (widgets->dropdown("UI Skin", theme->at(skin_index).blurb, &skin_index, skin_names))
					{
						theme->apply(skin_index);
						notify->add_notify("Skin Applied", theme->at(skin_index).name, success);
					}

					if (widgets->action_button("Reload Skin Defaults", "reset"))
					{
						theme->apply(var->gui.theme_index);
						notify->add_notify("Skin Reloaded", theme->at(var->gui.theme_index).name, success);
					}

					if (widgets->action_button(rbx::g_cfg.preview_window ? "Close Preview" : "Open Preview", "active"))
						rbx::g_cfg.preview_window = !rbx::g_cfg.preview_window;
					widgets->checkbox("Follow Selection", "Mirror the player picked in Players", &rbx::g_cfg.preview_follow);
					widgets->slider("Preview Health", "Sandbox HP when not following", &rbx::g_cfg.preview_health, 1.f, 100.f, "%.0f");
					widgets->slider("Preview Distance", "Sandbox distance label", &rbx::g_cfg.preview_distance, 5.f, 750.f, "%.0fm");

					widgets->color_picker("Accent Color", &clr->accent.Value);
					if (widgets->action_button("Lumin Lavender", "")) { clr->accent = c_col(176, 180, 255); }
					if (widgets->action_button("Crimson Ops", "")) { clr->accent = c_col(255, 88, 102); }
					if (widgets->action_button("Emerald Mint", "")) { clr->accent = c_col(75, 225, 145); }
					if (widgets->action_button("Cyber Cyan", "")) { clr->accent = c_col(85, 205, 255); }
					if (widgets->action_button("Sunset Amber", "")) { clr->accent = c_col(255, 185, 75); }
					end_visual_section();
				}
				gui->end_group();
			}

			// TAB 11: HUB CUSTOMIZATION
			if (var->gui.tab == 11)
			{
				gui->begin_group();
				{
					rbx::g_features.draw_customize_tab();
				}
				gui->end_group();

				gui->sameline();

				gui->begin_group();
				{
					begin_visual_section("Preview", full_h);
					draw_info_row("Accent", rbx::g_cfg.cust_enabled ? "Enabled" : "Disabled", rbx::g_cfg.cust_title);
					draw_info_row("Custom background", rbx::g_cfg.bg_img_enabled ? rbx::g_cfg.bg_img_path : "Disabled", rbx::g_cfg.cust_title);
					draw_info_row("Auto-Save", rbx::g_cfg.autosave_enabled ? std::string("On (") + std::to_string(static_cast<int>(rbx::g_cfg.autosave_every)) + "s)" : "Off", rbx::g_cfg.cust_title);
					end_visual_section();
				}
				gui->end_group();
			}

#undef widgets
			end_visual_panel_density(density_state);
		}
		gui->end_content();

		gui->pop_var();
	}
	gui->end();
}
