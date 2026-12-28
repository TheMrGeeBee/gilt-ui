#include "bars.h"
#include "ui_primitives.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>

namespace giltui {
namespace {

BarLook g_bar_look;

struct StyleInfo { const char* name; float height; float gap; };
// height: everything the style draws, at thickness 1; gap: between the health and the blood bar.
constexpr StyleInfo kStyles[kBarStyles] = {
    {"vials", 25.0f, 11.0f}, {"modern", 12.0f, 9.0f}, {"blade", 13.0f, 9.0f}, {"line", 4.0f, 13.0f}, {"pointed", 15.0f, 8.0f},
    {"gilded", 18.0f, 8.0f}, {"sword", 26.0f, 7.0f}, {"thorns", 21.0f, 7.0f}, {"stained_glass", 17.0f, 7.0f},
};

float limit(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

// A fixed 0..1 number for i: the same thorn or pane always looks the same.
float fixed_random(int i, int salt) {
    uint32_t h = static_cast<uint32_t>(i) * 0x9E3779B1u ^ (static_cast<uint32_t>(salt) + 0x7F4A7C15u);
    h ^= h >> 15; h *= 0x2C1B3C6Du;
    h ^= h >> 12; h *= 0x297A2D39u;
    h ^= h >> 15;
    return static_cast<float>(h & 0xFFFFFFu) / 16777215.0f;
}

struct Pt { float x, y; };

// Draws in the bar's own pixels: x from its start (its right end when flipped) and y down from its top.
class BarPen {
public:
    BarPen(UiCanvas& canvas, const char* prefix, const VialBarSpec& s)
        : c_(canvas), prefix_(prefix), s_(s), sx_(canvas.viewport().rx(1.0f)), sy_(canvas.viewport().ry(1.0f)),
          top_(s.cy - s.h * 0.5f), len(s.w / sx_), high(s.h / sy_),
          val(limit(s.value, 0.0f, 1.0f)), trl(limit(s.trail, val, 1.0f)),
          px(1.0f / (sx_ * static_cast<float>(std::max(1, canvas.viewport().width)))) {
        lo = s.pulse > 0.01f ? lerp_color(s.plain_lo, 0x8A101AFFu, s.pulse * 0.55f) : s.plain_lo;
        hi = s.pulse > 0.01f ? lerp_color(s.plain_hi, 0xD8382EFFu, s.pulse * 0.55f) : s.plain_hi;
        light = lerp_color(hi, 0xFFFFFFFFu, 0.50f);
    }

private:
    UiCanvas& c_;
    const char* prefix_;
    const VialBarSpec& s_;
    float sx_, sy_, top_;
    char id_[64];

public:
    float len, high, val, trl, px; // px: one pixel of the screen
    uint32_t lo, hi, light;

    float at_x(float x) const { return s_.flip_x ? s_.x + s_.w - x * sx_ : s_.x + x * sx_; }
    float at_y(float y) const { return top_ + y * sy_; }
    const char* id(const char* name, int n = -1) {
        if (n < 0) std::snprintf(id_, sizeof(id_), "%s.%s", prefix_, name);
        else std::snprintf(id_, sizeof(id_), "%s.%s%d", prefix_, name, n);
        return id_;
    }
    uint32_t mix(float t) const { return lerp_color(lo, hi, limit(t, 0.0f, 1.0f)); }

    void box(const char* bid, float x, float y, float w, float h, uint32_t col, int z, float radius = 0.0f, uint32_t border = 0,
             uint32_t col2 = 0, int dir = BLSE_GRADIENT_NONE, float clip_from = 0.0f, float clip_to = -1.0f) {
        if (w < px || h <= 0.0f) return;
        ClipRect clip;
        if (clip_to >= 0.0f) {
            if (clip_to - clip_from < px) return;
            const float a = std::min(at_x(clip_from), at_x(clip_to));
            clip = ClipRect{true, a, top_ - sy_ * 2.0f, (clip_to - clip_from) * sx_, s_.h + sy_ * 14.0f};
        }
        if (dir == BLSE_GRADIENT_HORIZONTAL && s_.flip_x) std::swap(col, col2);
        c_.box(bid, std::min(at_x(x), at_x(x + w)), at_y(y), w * sx_, h * sy_, mul_alpha(col, s_.alpha), border ? mul_alpha(border, s_.alpha) : 0u,
               s_.z_base + z, radius * sy_, dir == BLSE_GRADIENT_NONE ? 0u : mul_alpha(col2, s_.alpha), dir, false, clip);
    }
    void circle(const char* bid, float x, float y, float r, uint32_t col, int z, uint32_t border = 0) {
        c_.circle(bid, at_x(x), at_y(y), r * sy_, mul_alpha(col, s_.alpha), border ? mul_alpha(border, s_.alpha) : 0u, s_.z_base + z);
    }
    void diamond(const char* bid, float x, float y, float r, uint32_t col, int z, uint32_t border = 0) {
        c_.diamond(bid, at_x(x), at_y(y), r * sy_, mul_alpha(col, s_.alpha), border ? mul_alpha(border, s_.alpha) : 0u, s_.z_base + z);
    }
    void glow(const char* bid, float x, float y, float size, float strength, int z, uint32_t col) {
        const float gh = size * sy_, gw = size * sx_;
        c_.sprite(bid, theme::kMedallionGlowPath, at_x(x) - gw * 0.5f, at_y(y) - gh * 0.5f, gw, gh, mul_alpha(with_alpha(col, 0x70), s_.alpha * strength), s_.z_base + z);
    }
    // A convex shape, or the part of it between two places along the bar.
    void shape(const char* bid, const Pt* p, int n, uint32_t col, int z, uint32_t border = 0, float from = -1e6f, float to = 1e6f) {
        Pt a[16], b[16];
        int na = std::min(n, 12), nb = 0;
        std::copy(p, p + na, a);
        const auto cut = [&](float at, bool keep_right) {
            nb = 0;
            for (int i = 0; i < na; ++i) {
                const Pt& u = a[i];
                const Pt& v = a[(i + 1) % na];
                const bool iu = keep_right ? u.x >= at : u.x <= at, iv = keep_right ? v.x >= at : v.x <= at;
                if (iu) b[nb++] = u;
                if (iu != iv) { const float t = (at - u.x) / (v.x - u.x); b[nb++] = {at, u.y + (v.y - u.y) * t}; }
            }
            na = nb;
            std::copy(b, b + nb, a);
        };
        cut(from, true);
        cut(to, false);
        if (na < 3) return;
        float x0 = a[0].x, x1 = a[0].x, xy[32];
        for (int i = 0; i < na; ++i) { x0 = std::min(x0, a[i].x); x1 = std::max(x1, a[i].x); }
        if (x1 - x0 < px * 0.7f) return;
        for (int i = 0; i < na; ++i) { // the same way round when flipped
            const Pt& q = a[s_.flip_x ? na - 1 - i : i];
            xy[i * 2] = at_x(q.x);
            xy[i * 2 + 1] = at_y(q.y);
        }
        c_.polygon(bid, xy, static_cast<size_t>(na), mul_alpha(col, s_.alpha), border ? mul_alpha(border, s_.alpha) : 0u, false, s_.z_base + z);
    }
    // A stroke along points (up to 60), as wide everywhere.
    void stroke(const char* bid, const Pt* p, int n, float width, uint32_t col, int z) {
        if (n < 2) return;
        n = std::min(n, 60);
        float xy[60 * 4];
        for (int i = 0; i < n; ++i) {
            const Pt& a = p[std::max(0, i - 1)];
            const Pt& b = p[std::min(n - 1, i + 1)];
            const auto normal = [](const Pt& u, const Pt& v) {
                const float dx = v.x - u.x, dy = v.y - u.y, l = std::max(1e-4f, std::sqrt(dx * dx + dy * dy));
                return Pt{-dy / l, dx / l};
            };
            const Pt n0 = i > 0 ? normal(a, p[i]) : normal(p[i], b), n1 = i < n - 1 ? normal(p[i], b) : n0;
            Pt m{n0.x + n1.x, n0.y + n1.y};
            const float l = std::max(1e-4f, std::sqrt(m.x * m.x + m.y * m.y));
            m = {m.x / l, m.y / l};
            const float reach = width * 0.5f * std::min(1.9f, 1.0f / std::max(0.2f, m.x * n0.x + m.y * n0.y));
            const int up = s_.flip_x ? 2 : 0;
            xy[i * 4 + up] = at_x(p[i].x - m.x * reach);
            xy[i * 4 + up + 1] = at_y(p[i].y - m.y * reach);
            xy[i * 4 + 2 - up] = at_x(p[i].x + m.x * reach);
            xy[i * 4 + 3 - up] = at_y(p[i].y + m.y * reach);
        }
        c_.polygon(bid, xy, static_cast<size_t>(n) * 2, mul_alpha(col, s_.alpha), 0, true, s_.z_base + z);
    }
    uint32_t trail() const { return s_.plain_trail; }
};

constexpr uint32_t kGold = 0xC9A35CFFu;

// A rounded pill with a glossy filling that ends in a glowing edge.
void modern(BarPen& b) {
    const float inset = std::max(1.5f, b.high * 0.13f), ih = b.high - 2.0f * inset, L = b.len;
    const float tip = L * b.val;
    b.box(b.id("bg"), 0.0f, 0.0f, L, b.high, 0x15121AD0u, 1, b.high * 0.5f, 0xFFFFFF2Cu, 0x08070AD8u, BLSE_GRADIENT_VERTICAL);
    if (b.trl > b.val + 0.004f)
        b.box(b.id("tr"), inset, inset, L - 2.0f * inset, ih, b.trail(), 2, ih * 0.5f, 0, 0, BLSE_GRADIENT_NONE, tip, L * b.trl);
    if (b.val <= 0.002f) return;
    b.box(b.id("fl"), inset, inset, L - 2.0f * inset, ih, b.mix(0.95f), 3, ih * 0.5f, 0, b.lo, BLSE_GRADIENT_VERTICAL, 0.0f, tip);
    b.box(b.id("hl"), inset + ih * 0.3f, inset + ih * 0.10f, L - 2.0f * inset - ih * 0.6f, ih * 0.22f, with_alpha(b.light, 0x78), 4, ih * 0.11f, 0, 0, BLSE_GRADIENT_NONE, 0.0f, tip);
    if (b.val < 0.985f && b.val > 0.02f) {
        b.glow(b.id("gw"), tip, b.high * 0.5f, b.high * 3.4f, 0.7f, 5, b.hi);
        const float tw = std::max(1.8f, 1.5f * b.px);
        b.box(b.id("tp"), tip - tw, inset, tw, ih, b.light, 6);
    }
}

// A slanted bar in two facets, the upper one catching the light.
void blade(BarPen& b) {
    const float lean = b.high * 0.62f, H = b.high;
    const auto slab = [&](const char* id, float xa, float xb, float ya, float yb, uint32_t col, uint32_t border, int z) {
        if (xb - xa < b.px) return;
        const float la = lean * (0.5f - ya / H), lb = lean * (0.5f - yb / H);
        const Pt p[4] = {{xa + la, ya}, {xb + la, ya}, {xb + lb, yb}, {xa + lb, yb}};
        b.shape(id, p, 4, col, z, border);
    };
    const float in = std::max(2.0f, H * 0.16f), ax = in * 1.1f, aw = b.len - 2.0f * ax, ym = in + (H - 2.0f * in) * 0.46f;
    slab(b.id("sh"), 1.5f, b.len + 1.5f, 1.5f, H + 1.5f, 0x00000070u, 0, 0);
    slab(b.id("bg"), 0.0f, b.len, 0.0f, H, 0x100C0EDCu, 0xC9A35CB0u, 1);
    const float tip = ax + aw * b.val;
    if (b.trl > b.val + 0.004f) slab(b.id("tr"), tip, ax + aw * b.trl, in, H - in, b.trail(), 0, 2);
    if (b.val <= 0.002f) return;
    slab(b.id("fl"), ax, tip, in, H - in, b.mix(0.35f), 0, 3);
    slab(b.id("hl"), ax, tip, in, ym, b.mix(0.92f), 0, 4);
    if (b.val < 0.985f && b.val > 0.02f) slab(b.id("tp"), tip - std::max(2.2f, 1.5f * b.px), tip, in, H - in, b.light, 0, 6);
}

// A hairline with a bright stroke on it and a small diamond where the filling ends.
void line(BarPen& b) {
    const float hair = std::max(1.0f, b.px), mid = b.high * 0.5f, L = b.len, tip = L * b.val;
    b.box(b.id("sh"), 0.0f, 0.0f, L, b.high, 0x00000078u, 0, mid);
    b.box(b.id("bg"), 0.0f, mid - hair * 0.5f, L, hair, 0xE8DCC890u, 1);
    b.box(b.id("en"), L - hair, -3.0f, hair, b.high + 6.0f, 0xE8DCC890u, 1);
    if (b.trl > b.val + 0.004f) b.box(b.id("tr"), tip, 0.0f, L * (b.trl - b.val), b.high, b.trail(), 2);
    if (b.val > 0.002f) b.box(b.id("fl"), 0.0f, 0.0f, tip, b.high, b.lo, 3, 0.0f, 0, b.hi, BLSE_GRADIENT_HORIZONTAL);
    if (b.val > 0.004f && b.val < 0.996f) b.glow(b.id("gw"), tip, mid, b.high * 3.0f + 16.0f, 0.9f, 5, b.hi);
    b.diamond(b.id("tp"), tip, mid, mid + 3.2f, b.light, 6, 0x0B0709D0u);
}

// A bar that runs out into a point at both ends. The filling ends in a straight edge, and takes the shape of the frame
// where it reaches the points: full, it fills them to their very ends.
void pointed(BarPen& b, bool gilded) {
    const float u = b.high / (gilded ? 18.0f : 15.0f), L = b.len, mid = b.high * 0.5f;
    constexpr float kSlope = 1.0f; // how long a point is, for each pixel of half its height
    // Everything between two points on the middle line, half as high as h, or the part of it from ca to cb.
    const auto hexagon = [&](const char* id, float xa, float xb, float h, uint32_t col, int z, float dy = 0.0f, float ca = -1e6f, float cb = 1e6f) {
        const float cap = h * kSlope;
        const Pt p[6] = {{xa, mid + dy}, {xa + cap, mid - h + dy}, {xb - cap, mid - h + dy}, {xb, mid + dy}, {xb - cap, mid + h + dy}, {xa + cap, mid + h + dy}};
        b.shape(id, p, 6, col, z, 0, ca, cb);
    };
    // The same in thin layers, each with its own shade: round like a rod.
    const auto rod = [&](const char* name, float xa, float xb, float h, int layers, int z, float to, const auto& shade) {
        const float cap = h * kSlope;
        for (int i = 0; i < layers; ++i) {
            const float t0 = -1.0f + 2.0f * static_cast<float>(i) / static_cast<float>(layers), t1 = t0 + 2.0f / static_cast<float>(layers);
            const float ca = cap * std::fabs(t0), cb = cap * std::fabs(t1);
            const Pt p[4] = {{xa + ca, mid + h * t0}, {xb - ca, mid + h * t0}, {xb - cb, mid + h * t1}, {xa + cb, mid + h * t1}};
            b.shape(b.id(name, i), p, 4, shade((t0 + t1) * 0.5f), z, 0, -1e6f, to);
        }
    };
    const float skew = std::sqrt(1.0f + kSlope * kSlope); // an even rim: the points sit further in than the sides
    float half = mid, from = 0.0f;
    const auto inset = [&](float d) { half -= d; from += d * skew; };
    hexagon(b.id("sh"), -1.5f * u, L + 1.5f * u, half + 1.3f * u, 0x00000058u, 0, 0.8f * u);
    if (gilded) {
        inset(1.0f * u); // room for the studs
        hexagon(b.id("go"), from, L - from, half, 0x1A1008FFu, 1);
        inset(0.6f * u);
        rod("g", from, L - from, half, 6, 1, 1e6f, [](float t) { return t < 0.0f ? lerp_color(0xE6C684FFu, 0xB08A4AFFu, 1.0f + t) : lerp_color(0x8E6C38FFu, 0x5E4522FFu, t); });
        inset(1.5f * u);
    }
    hexagon(b.id("bg"), from, L - from, half, 0x060405F0u, 2);
    inset(gilded ? 1.2f * u : 2.8f * u);
    hexagon(b.id("in"), from, L - from, half, 0x171216F0u, 2);
    const float W = L - 2.0f * from, tip = from + W * b.val;
    if (b.trl > b.val + 0.004f) hexagon(b.id("tr"), from, L - from, half, b.trail(), 3, 0.0f, tip, from + W * b.trl);
    if (b.val > 0.002f) {
        const int layers = std::clamp(static_cast<int>(half * 2.0f / std::max(1.3f, b.px)), 4, 10) & ~1; // even: the tip of the frame is between two
        rod("f", from, L - from, half, layers, 4, tip, [&](float t) { // light from above, a soft sheen a little over the middle
            const float sheen = std::max(0.0f, 1.0f - std::fabs(t + 0.42f) * 2.2f);
            return lerp_color(b.mix(0.88f - 0.72f * std::max(0.0f, t + 0.35f)), b.light, 0.30f * sheen);
        });
        if (b.val < 0.985f && b.val > 0.02f) {
            hexagon(b.id("tp"), from, L - from, half, with_alpha(b.light, 0xD0), 5, 0.0f, tip - std::max(1.4f * u, 1.4f * b.px), tip);
            b.glow(b.id("gw"), tip, mid, b.high * 2.2f, 0.6f, 5, b.hi);
        }
    }
    if (!gilded) return;
    for (int i = 0; i < 2; ++i) {
        const float x = i ? L - 2.2f * u : 2.2f * u;
        b.diamond(b.id("d", i), x, mid, 4.4f * u, kGold, 7, 0x1A1008FFu);
        b.diamond(b.id("k", i), x, mid, 1.7f * u, 0xF4DCA4FFu, 8);
    }
}

// A longsword: the blade fills from the guard to the point.
void sword(BarPen& b) {
    const float u = b.high / 26.0f, mid = 13.0f * u, L = b.len;
    const float from = 38.0f * u, half = 6.4f * u, taper = std::min(30.0f * u, (L - from) * 0.4f);
    // Pommel, grip with its wire, guard
    b.circle(b.id("pm"), 5.0f * u, mid, 4.6f * u, kGold, 5, 0x1A1008FFu);
    b.circle(b.id("pg"), 5.0f * u, mid, 2.0f * u, b.mix(0.6f), 6, 0x1A1008C0u);
    b.box(b.id("gr"), 9.0f * u, mid - 2.9f * u, 22.0f * u, 5.8f * u, 0x4A3024FFu, 4, 1.4f * u, 0x120A06FFu, 0x1C100AFFu, BLSE_GRADIENT_VERTICAL);
    for (int i = 0; i < 4; ++i) {
        const float x = (12.0f + 5.0f * static_cast<float>(i)) * u;
        const Pt w[4] = {{x + 1.4f * u, mid - 2.9f * u}, {x + 2.6f * u, mid - 2.9f * u}, {x + 0.6f * u, mid + 2.9f * u}, {x - 0.6f * u, mid + 2.9f * u}};
        b.shape(b.id("w", i), w, 4, 0xC9A35CD0u, 5);
    }
    const Pt g1[5] = {{31.0f * u, mid - 3.4f * u}, {33.6f * u, 0.4f * u}, {37.4f * u, 0.0f}, {37.0f * u, mid}, {31.0f * u, mid}};
    const Pt g2[5] = {{31.0f * u, mid}, {37.0f * u, mid}, {37.4f * u, 26.0f * u}, {33.6f * u, 25.6f * u}, {31.0f * u, mid + 3.4f * u}};
    b.shape(b.id("g1"), g1, 5, 0xE0BC74FFu, 7, 0x1A1008E0u);
    b.shape(b.id("g2"), g2, 5, 0x94703AFFu, 7, 0x1A1008E0u);
    b.diamond(b.id("gd"), 34.2f * u, mid, 3.4f * u, b.mix(0.9f), 8, 0x1A1008FFu);
    // The blade in two ground faces
    const Pt up[4] = {{from - u, mid - half}, {L - taper, mid - half * 0.92f}, {L, mid}, {from - u, mid}};
    const Pt dn[4] = {{from - u, mid}, {L, mid}, {L - taper, mid + half * 0.92f}, {from - u, mid + half}};
    const Pt all[5] = {up[0], up[1], up[2], dn[2], dn[3]};
    b.shape(b.id("bs"), all, 5, 0x00000000u, 4, 0xB8B0A4A0u);
    b.shape(b.id("b1"), up, 4, 0x3A3840E8u, 1);
    b.shape(b.id("b2"), dn, 4, 0x1D1B21E8u, 1);
    const float tip = from + (L - from) * b.val;
    if (b.trl > b.val + 0.004f) b.shape(b.id("tr"), all, 5, b.trail(), 2, 0, tip, from + (L - from) * b.trl);
    if (b.val <= 0.002f) return;
    b.shape(b.id("f1"), up, 4, b.mix(1.0f), 3, 0, 0.0f, tip);
    b.shape(b.id("f2"), dn, 4, b.mix(0.28f), 3, 0, 0.0f, tip);
    b.box(b.id("fu"), from + 3.0f * u, mid - 2.3f * u, std::max(0.0f, std::min(tip, L - taper) - from - 3.0f * u), 1.3f * u, with_alpha(b.light, 0xB0), 5);
    if (b.val < 0.985f && b.val > 0.02f) {
        b.glow(b.id("gw"), tip, mid, 34.0f * u, 0.9f, 5, b.hi);
        b.shape(b.id("tp"), all, 5, b.light, 6, 0, tip - std::max(1.8f * u, 1.5f * b.px), tip);
    }
}

// A rose stem with thorns; the flower at its start.
void thorns(BarPen& b) {
    const float u = b.high / 21.0f, mid = 10.5f * u, L = b.len, from = 14.0f * u;
    const auto stem_y = [&](float x) { return mid + 1.9f * u * std::sin(x / (17.0f * u)); };
    const float tip = from + (L - from) * b.val;
    const auto stem = [&](const char* id, float xa, float xb, float width, uint32_t col, int z, float dy) {
        if (xb - xa < b.px) return;
        Pt p[60];
        const int n = std::clamp(static_cast<int>((xb - xa) / (7.0f * u)) + 2, 2, 60);
        for (int i = 0; i < n; ++i) { const float x = xa + (xb - xa) * static_cast<float>(i) / static_cast<float>(n - 1); p[i] = {x, stem_y(x) + dy}; }
        b.stroke(id, p, n, width, col, z);
    };
    stem(b.id("sh"), from, L, 6.4f * u, 0x00000090u, 0, 0.8f * u);
    stem(b.id("bg"), from, L, 4.0f * u, 0x4A403AF0u, 1, 0.0f);
    if (b.trl > b.val + 0.004f) stem(b.id("tr"), tip, from + (L - from) * b.trl, 4.0f * u, b.trail(), 2, 0.0f);
    if (b.val > 0.002f) {
        stem(b.id("fl"), from, tip, 4.4f * u, b.mix(0.55f), 4, 0.0f);
        stem(b.id("hl"), from, tip, 1.4f * u, b.mix(1.0f), 5, -0.9f * u);
    }
    const int n = std::clamp(static_cast<int>((L - from - 14.0f * u) / (15.0f * u)), 3, 34);
    for (int i = 0; i < n; ++i) {
        const float x = from + 12.0f * u + (L - from - 22.0f * u) * (static_cast<float>(i) + 0.30f * fixed_random(i, 3)) / static_cast<float>(n);
        const float side = (i & 1) ? 1.0f : -1.0f, y = stem_y(x), high = (6.6f + 2.2f * fixed_random(i, 5)) * u;
        const Pt t[4] = {{x - 3.8f * u, y}, {x + 3.6f * u, y + side * high * 0.92f}, {x + 4.6f * u, y + side * high}, {x + 3.4f * u, y}};
        if (tip < x + 4.4f * u) b.shape(b.id("t", i), t, 4, 0x4A403AF0u, 1, 0x00000070u);
        b.shape(b.id("f", i), t, 4, b.mix(side < 0.0f ? 0.95f : 0.45f), 3, 0, 0.0f, tip);
    }
    // The rose: two rings of petals around its heart
    const float rx = 9.0f * u, ry = mid;
    const float lit = b.val > 0.002f ? 1.0f : 0.25f;
    const auto petal = [&](float t) { return lerp_color(0x2A2426FFu, b.mix(t), lit); };
    b.circle(b.id("r"), rx, ry + 0.8f * u, 9.4f * u, 0x00000080u, 5);
    for (int i = 0; i < 5; ++i) {
        const float an = 1.2566f * static_cast<float>(i) - 1.35f;
        b.circle(b.id("ro", i), rx + 4.6f * u * std::cos(an), ry + 4.6f * u * std::sin(an), 4.5f * u, petal((i & 1) ? 0.18f : 0.34f), 6, 0x12060890u);
    }
    for (int i = 0; i < 3; ++i) {
        const float an = 2.0944f * static_cast<float>(i) + 0.5f;
        b.circle(b.id("ri", i), rx + 2.1f * u * std::cos(an), ry + 2.1f * u * std::sin(an), 3.3f * u, petal(0.55f + 0.12f * static_cast<float>(i)), 7, 0x12060890u);
    }
    b.circle(b.id("rh"), rx, ry, 1.9f * u, petal(1.0f), 8, 0x12060890u);
    if (b.val < 0.985f && b.val > 0.02f) {
        b.glow(b.id("gw"), tip, stem_y(tip), 26.0f * u, 0.9f, 5, b.hi);
        b.circle(b.id("tp"), tip, stem_y(tip), 2.7f * u, b.light, 6);
    }
}

// Leaded panes in a gilt frame, lit from behind as far as the bar is full.
void stained_glass(BarPen& b) {
    const float u = b.high / 17.0f, L = b.len, in = 2.2f * u, H = b.high, W = L - 2.0f * in, tip = in + W * b.val;
    b.box(b.id("bg"), 0.0f, 0.0f, L, H, 0x0A0709F0u, 1, 2.0f * u, 0xC9A35CE0u);
    const int n = std::clamp(static_cast<int>(std::lround(W / (21.0f * u))), 3, 30);
    const float cell = W / static_cast<float>(n), y0 = in, y1 = H - in, lead = 0.75f * u;
    const auto edge = [&](int k, bool top) {
        if (k <= 0) return in;
        if (k >= n) return in + W;
        const float lean = (fixed_random(k, 21) - 0.5f) * cell * 0.95f;
        return in + cell * static_cast<float>(k) + (top ? lean : -lean);
    };
    int pane = 0;
    const auto put = [&](std::initializer_list<Pt> pts) {
        Pt p[6];
        int m = 0;
        Pt mid{0.0f, 0.0f};
        for (const Pt& q : pts) { p[m++] = q; mid.x += q.x; mid.y += q.y; }
        mid = {mid.x / static_cast<float>(m), mid.y / static_cast<float>(m)};
        float left = 1e6f, right = -1e6f;
        for (int k = 0; k < m; ++k) { // room for the lead around it
            const float dx = mid.x - p[k].x, dy = mid.y - p[k].y, l = std::max(1.0f, std::sqrt(dx * dx + dy * dy));
            p[k] = {p[k].x + dx / l * lead * 1.5f, p[k].y + dy / l * lead * 1.5f};
            left = std::min(left, p[k].x);
            right = std::max(right, p[k].x);
        }
        const float shade = fixed_random(pane, 22);
        const uint32_t col = shade > 0.84f ? lerp_color(b.hi, 0xFFFFFFFFu, 0.24f) : b.mix(0.08f + 1.05f * shade);
        if (tip < right) b.shape(b.id("p", pane), p, m, lerp_color(0x141018FFu, b.mix(0.4f), 0.10f + 0.10f * shade), 2);
        if (b.trl > b.val + 0.004f && tip < right && in + W * b.trl > left) b.shape(b.id("t", pane), p, m, b.trail(), 3, 0, tip, in + W * b.trl);
        if (b.val > 0.002f) b.shape(b.id("f", pane), p, m, col, 4, 0, 0.0f, tip);
        ++pane;
    };
    for (int i = 0; i < n; ++i) {
        const Pt a{edge(i, true), y0}, c{edge(i + 1, true), y0}, d{edge(i + 1, false), y1}, e{edge(i, false), y1};
        const float cut = fixed_random(i, 23);
        const auto between = [](const Pt& p, const Pt& q, float t) { return Pt{p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t}; };
        if (cut < 0.30f) { put({a, c, e}); put({c, d, e}); }
        else if (cut < 0.60f) { put({a, c, d}); put({a, d, e}); }
        else {
            const Pt l = between(a, e, 0.30f + 0.4f * fixed_random(i, 24)), r = between(c, d, 0.30f + 0.4f * fixed_random(i, 25));
            put({a, c, r, l});
            put({l, r, d, e});
        }
    }
    if (b.val < 0.985f && b.val > 0.02f) b.glow(b.id("gw"), tip, H * 0.5f, 34.0f * u, 0.85f, 6, b.hi);
    b.box(b.id("hl"), in, in, W, 3.0f * u, 0xFFFFFF26u, 7, 0.0f, 0, 0xFFFFFF00u, BLSE_GRADIENT_VERTICAL);
    b.diamond(b.id("c0"), 0.0f, H * 0.5f, 4.2f * u, kGold, 8, 0x1A1008FFu);
    b.diamond(b.id("c1"), L, H * 0.5f, 4.2f * u, kGold, 8, 0x1A1008FFu);
}

} // namespace

const BarLook& bar_look() { return g_bar_look; }
void set_bar_look(const BarLook& look) {
    g_bar_look = look;
    for (float* v : {&g_bar_look.health_length, &g_bar_look.blood_length, &g_bar_look.other_length, &g_bar_look.thickness})
        *v = limit(*v, 0.5f, 2.0f);
    for (uint32_t& c : g_bar_look.color) c &= 0xFFFFFFu;
}

bool parse_rgb(const char* s, uint32_t& rgb) {
    if (!s) return false;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '#') ++s;
    uint32_t v = 0;
    int n = 0;
    for (; *s; ++s, ++n) {
        const char c = *s;
        if (c >= '0' && c <= '9') v = v * 16 + static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v = v * 16 + static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v = v * 16 + static_cast<uint32_t>(c - 'A' + 10);
        else break;
    }
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') ++s;
    if (*s || n != 6) return false;
    rgb = v;
    return true;
}

const char* bar_style_name(BarStyle style) { return kStyles[std::clamp(static_cast<int>(style), 0, kBarStyles - 1)].name; }
BarStyle parse_bar_style(const char* s) {
    for (int i = 0; s && i < kBarStyles; ++i) if (_stricmp(s, kStyles[i].name) == 0) return static_cast<BarStyle>(i);
    return BarStyle::Vial;
}
bool bar_style_moves(BarStyle style) { return style == BarStyle::Vial; }

BarSize bar_size(const VialHousing& hz, const BarLook& look, float length_scale) {
    const float t = look.thickness;
    if (look.style == BarStyle::Vial) {
        // The brass ends keep their shape: only the glass between them gets longer.
        const float ends = (hz.length - (hz.window_x1 - hz.window_x0)) * t;
        return {std::max(hz.length * length_scale, ends + 3.0f * hz.window_h * t), hz.height * t};
    }
    const float h = kStyles[static_cast<int>(look.style)].height * t;
    return {std::max(std::floor(hz.length * 0.90f) * length_scale, 4.5f * h), h};
}

VitalsPlace vitals_place(const BarLook& look, bool flip_x, bool flip_y, float dx, float dy) {
    constexpr float kLeft = 46.0f, kStandardLength = 380.0f; // where the bars have always been
    constexpr float kBottom = 45.5f, kStandardTop = 106.5f;
    VitalsPlace p;
    p.health = bar_size(kHealthHousing, look, look.health_length);
    p.blood = bar_size(kBloodHousing, look, look.blood_length);
    const float gap = kStyles[static_cast<int>(look.style)].gap;
    const float w = std::max(p.health.length, p.blood.length);
    const float h = p.health.height + gap + p.blood.height;

    p.left = dx > 700.0f ? kLeft + kStandardLength - w : kLeft;
    p.right = p.left + w;
    p.bottom = dy < -500.0f ? kStandardTop - h : kBottom;
    p.top = p.bottom + h;
    p.health_x = flip_x ? p.right - p.health.length : p.left;
    p.blood_x = flip_x ? p.right - p.blood.length : p.left;
    // Health is on top, or below when flipped.
    p.health_cy = flip_y ? p.bottom + p.health.height * 0.5f : p.top - p.health.height * 0.5f;
    p.blood_cy = flip_y ? p.top - p.blood.height * 0.5f : p.bottom + p.blood.height * 0.5f;
    return p;
}

void draw_plain_bar(UiCanvas& canvas, const char* prefix, const VialBarSpec& s) {
    if (s.alpha <= 0.005f || s.w <= 0.0f || s.h <= 0.0f) return;
    BarPen pen(canvas, prefix, s);
    switch (s.style) {
        case BarStyle::Blade:        blade(pen); break;
        case BarStyle::Line:         line(pen); break;
        case BarStyle::Sword:        sword(pen); break;
        case BarStyle::Thorns:       thorns(pen); break;
        case BarStyle::Pointed:      pointed(pen, false); break;
        case BarStyle::Gilded:       pointed(pen, true); break;
        case BarStyle::StainedGlass: stained_glass(pen); break;
        default:                     modern(pen); break;
    }
}

} // namespace giltui
