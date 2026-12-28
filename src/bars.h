#ifndef GILTUI_BARS_H
#define GILTUI_BARS_H

// The HUD's bars (health, blood, feeding, progress): which style they are drawn in, and how long and thick they are.
// The glass vials are UiCanvas::vial_bar; the other styles are drawn from plain shapes in bars.cpp.

#include "vial_housing.h"
#include <cstdint>

namespace giltui {

enum class BarStyle { Vial = 0, Modern, Blade, Line, Pointed, Gilded, Sword, Thorns, StainedGlass };
constexpr int kBarStyles = 9;

enum class BarKind { Health = 0, Blood, Feeding, Progress };
// Their standard colours (RRGGBB), as deep as the liquid in the vials. With one of these the vials look exactly as they
// were designed (ui_theme.h); any other colour is mixed into the same lights and shadows.
constexpr uint32_t kBarColors[4] = {0x294F88u, 0x7E1822u, 0x7E1822u, 0xA88242u};

struct BarLook {
    BarStyle style = BarStyle::Vial;
    float health_length = 1.0f; // 0.5 .. 2, times the standard size
    float blood_length = 1.0f;
    float other_length = 1.0f;  // feeding and progress
    float thickness = 1.0f;
    uint32_t color[4] = {kBarColors[0], kBarColors[1], kBarColors[2], kBarColors[3]}; // by BarKind
};

const BarLook& bar_look();
void set_bar_look(const BarLook& look);
bool parse_rgb(const char* s, uint32_t& rgb); // "4C94E8" or "#4c94e8"; false (rgb stays) for anything else
const char* bar_style_name(BarStyle style);  // "vials", "modern", ... as in giltui.ini
BarStyle parse_bar_style(const char* s);     // an unknown name: vials
bool bar_style_moves(BarStyle style);        // something in it moves while the level stays the same

// A bar's whole size in 1080p pixels, with its brass, hilt or thorns.
struct BarSize { float length = 0.0f, height = 0.0f; };
BarSize bar_size(const VialHousing& housing, const BarLook& look, float length_scale);

// Where the health and blood bars are: x from the left and y up from the bottom of the screen, 1080p pixels.
// They grow away from the screen edge they are at (dx, dy: how far the player has moved them).
struct VitalsPlace {
    BarSize health, blood;
    float health_x = 0.0f, blood_x = 0.0f;
    float health_cy = 0.0f, blood_cy = 0.0f;
    float left = 0.0f, right = 0.0f, top = 0.0f, bottom = 0.0f;
};
VitalsPlace vitals_place(const BarLook& look, bool flip_x, bool flip_y, float dx, float dy);

class UiCanvas;
struct VialBarSpec;
// Every style but the vials, from plain shapes. UiCanvas::vial_bar calls it.
void draw_plain_bar(UiCanvas& canvas, const char* prefix, const VialBarSpec& spec);

} // namespace giltui

#endif
