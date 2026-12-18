#pragma once

#include "../headers/includes.h"

// ---------------------------------------------------------------------------
// esp_model — 3D skinned-character ESP preview
// ---------------------------------------------------------------------------
//
// The preview is a real render: a glTF avatar (Mio) baked into mio.blob, parsed
// at first use, skinned on the CPU, drawn with the overlay's own D3D11 device
// through an ImGui draw callback, and then bracketed by the exact ESP geometry
// configured in rbx::g_cfg. What you tune in Visuals is what the figure shows.
//
// Call draw() from inside any ImGui window; it renders into the rect you pass.

namespace esp_model
{
	struct target
	{
		const char* name = "Mio";
		float health = 100.f;
		float max_health = 100.f;
		float distance = 42.f;
		bool live = false;        // true = values came from a real player
		bool priority = false;    // pulses the box with esp_priority_color
		bool whitelisted = false; // swaps the box to esp_friend_color
	};

	// True once the blob is parsed and the D3D resources are alive.
	bool ready();

	// Figure + ESP overlay inside [p0, p1]. fade 0..1.
	void draw(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, const target& t, float fade = 1.f);

	// Standalone draggable/resizable preview window, gated by
	// rbx::g_cfg.preview_window. Call once per frame while the hub is up.
	void draw_window();
}
