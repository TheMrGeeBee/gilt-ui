#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "controller.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace giltui {

namespace {

// Minimal XInput ABI definitions (identical across xinput1_4, xinput1_3, xinput9_1_0).
#pragma pack(push, 1)
struct RawXInputGamepad {
    uint16_t wButtons;
    uint8_t bLeftTrigger;
    uint8_t bRightTrigger;
    int16_t sThumbLX;
    int16_t sThumbLY;
    int16_t sThumbRX;
    int16_t sThumbRY;
};
struct RawXInputState {
    uint32_t dwPacketNumber;
    RawXInputGamepad Gamepad;
};
#pragma pack(pop)

using XInputGetStateFn = DWORD(WINAPI*)(DWORD dwUserIndex, RawXInputState* pState);

constexpr float kReconnectProbeInterval = 1.0f; // seconds between empty-slot probes when disconnected
constexpr float kNavInitialDelay        = 0.36f;
constexpr float kNavRepeatInterval      = 0.095f;
constexpr float kTriggerPressThresh     = 0.45f;
constexpr float kTriggerReleaseThresh   = 0.25f;
constexpr float kStickNavThresh         = 0.55f;
constexpr float kWalkRunThreshold       = 0.56f;
constexpr float kSteamGuardWindow       = 0.065f; // 65ms window to detect concurrent KB+Pad duplicate events

float clamp_unit(float v) {
    return std::clamp(v, -1.0f, 1.0f);
}

float norm_axis(int16_t v) {
    if (v >= 0) return static_cast<float>(v) / 32767.0f;
    return std::max(-1.0f, static_cast<float>(v) / 32768.0f);
}

} // namespace

struct ControllerManager::XInputImpl : public IControllerSource {
    HMODULE dll = nullptr;
    XInputGetStateFn get_state = nullptr;
    const char* dll_name = "";
    bool tried_load = false;

    ~XInputImpl() override {
        if (dll) {
            FreeLibrary(dll);
            dll = nullptr;
        }
    }

    void ensure_loaded() {
        if (tried_load) return;
        tried_load = true;
        static const struct { const wchar_t* w; const char* a; } kCandidates[] = {
            { L"xinput1_4.dll",   "xinput1_4.dll"   },
            { L"xinput1_3.dll",   "xinput1_3.dll"   },
            { L"xinput9_1_0.dll", "xinput9_1_0.dll" },
        };
        for (const auto& c : kCandidates) {
            HMODULE h = LoadLibraryW(c.w);
            if (!h) continue;
            auto fn = reinterpret_cast<XInputGetStateFn>(GetProcAddress(h, "XInputGetState"));
            if (fn) {
                dll = h;
                get_state = fn;
                dll_name = c.a;
                return;
            }
            FreeLibrary(h);
        }
    }

    bool is_available() const override {
        return get_state != nullptr;
    }

    bool poll(int slot, PadRawState& out) override {
        out = PadRawState{};
        ensure_loaded();
        if (!get_state || slot < 0 || slot > 3) return false;
        RawXInputState st{};
        const DWORD rc = get_state(static_cast<DWORD>(slot), &st);
        if (rc != ERROR_SUCCESS) return false;
        out.connected = true;
        out.buttons = st.Gamepad.wButtons;
        out.lx = norm_axis(st.Gamepad.sThumbLX);
        out.ly = norm_axis(st.Gamepad.sThumbLY);
        out.rx = norm_axis(st.Gamepad.sThumbRX);
        out.ry = norm_axis(st.Gamepad.sThumbRY);
        out.lt = static_cast<float>(st.Gamepad.bLeftTrigger) / 255.0f;
        out.rt = static_cast<float>(st.Gamepad.bRightTrigger) / 255.0f;
        return true;
    }
};

bool SyntheticControllerSource::poll(int slot, PadRawState& out) {
    if (slot != 0) {
        out = PadRawState{};
        return false;
    }
    out = state_;
    if (pulse_btn_frames_ > 0) {
        out.connected = true;
        out.buttons |= pulse_buttons_;
        if (--pulse_btn_frames_ <= 0) pulse_buttons_ = 0;
    }
    if (pulse_lt_frames_ > 0) {
        out.connected = true;
        out.lt = std::max(out.lt, pulse_lt_);
        if (--pulse_lt_frames_ <= 0) pulse_lt_ = 0.0f;
    }
    if (pulse_rt_frames_ > 0) {
        out.connected = true;
        out.rt = std::max(out.rt, pulse_rt_);
        if (--pulse_rt_frames_ <= 0) pulse_rt_ = 0.0f;
    }
    if (pulse_ls_frames_ > 0) {
        out.connected = true;
        out.lx = pulse_lx_;
        out.ly = pulse_ly_;
        if (--pulse_ls_frames_ <= 0) { pulse_lx_ = 0.0f; pulse_ly_ = 0.0f; }
    }
    if (pulse_rs_frames_ > 0) {
        out.connected = true;
        out.rx = pulse_rx_;
        out.ry = pulse_ry_;
        if (--pulse_rs_frames_ <= 0) { pulse_rx_ = 0.0f; pulse_ry_ = 0.0f; }
    }
    return out.connected;
}

void SyntheticControllerSource::pulse_button(uint16_t mask, int frames) {
    state_.connected = true;
    pulse_buttons_ |= mask;
    pulse_btn_frames_ = std::max(pulse_btn_frames_, std::max(1, frames));
}

void SyntheticControllerSource::pulse_trigger(bool right, float value, int frames) {
    state_.connected = true;
    if (right) {
        pulse_rt_ = std::clamp(value, 0.0f, 1.0f);
        pulse_rt_frames_ = std::max(1, frames);
    } else {
        pulse_lt_ = std::clamp(value, 0.0f, 1.0f);
        pulse_lt_frames_ = std::max(1, frames);
    }
}

void SyntheticControllerSource::set_stick(bool right, float x, float y, int frames) {
    state_.connected = true;
    if (right) {
        pulse_rx_ = clamp_unit(x);
        pulse_ry_ = clamp_unit(y);
        pulse_rs_frames_ = std::max(1, frames);
    } else {
        pulse_lx_ = clamp_unit(x);
        pulse_ly_ = clamp_unit(y);
        pulse_ls_frames_ = std::max(1, frames);
    }
}

void SyntheticControllerSource::reset() {
    state_ = PadRawState{};
    pulse_buttons_ = 0;
    pulse_btn_frames_ = 0;
    pulse_lt_ = pulse_rt_ = 0.0f;
    pulse_lt_frames_ = pulse_rt_frames_ = 0;
    pulse_lx_ = pulse_ly_ = pulse_rx_ = pulse_ry_ = 0.0f;
    pulse_ls_frames_ = pulse_rs_frames_ = 0;
}

ControllerManager::ControllerManager() : xinput_(new XInputImpl()) {}

ControllerManager::~ControllerManager() {
    delete xinput_;
    xinput_ = nullptr;
}

void ControllerManager::set_config(const ControllerConfig& cfg) {
    cfg_ = cfg;
    cfg_.deadzone = std::clamp(cfg_.deadzone, 0.08f, 0.45f);
    cfg_.look_sensitivity = std::clamp(cfg_.look_sensitivity, 0.25f, 3.0f);
    if (cfg_.mode == ControllerMode::Off) {
        connected_ = false;
        connected_slot_ = -1;
        prev_buttons_ = 0;
        prev_lt_ = prev_rt_ = false;
        for (int i = 0; i < 4; ++i) { dir_held_[i] = false; dir_timer_[i] = 0.0f; }
    }
}

void ControllerManager::set_source(IControllerSource* custom_source) {
    custom_source_ = custom_source;
    connected_ = false;
    connected_slot_ = -1;
    reconnect_timer_ = 0.0f;
    prev_buttons_ = 0;
    prev_lt_ = prev_rt_ = false;
    for (int i = 0; i < 4; ++i) { dir_held_[i] = false; dir_timer_[i] = 0.0f; }
}

IControllerSource* ControllerManager::active_source() const {
    return custom_source_ ? custom_source_ : static_cast<IControllerSource*>(xinput_);
}

bool ControllerManager::xinput_loaded() const {
    if (!xinput_) return false;
    xinput_->ensure_loaded();
    return xinput_->is_available();
}

const char* ControllerManager::xinput_dll_name() const {
    if (!xinput_) return "";
    xinput_->ensure_loaded();
    return xinput_->dll_name;
}

void ControllerManager::shape_stick(float raw_x, float raw_y, float& out_x, float& out_y) const {
    const float mag = std::sqrt(raw_x * raw_x + raw_y * raw_y);
    const float dz = cfg_.deadzone;
    if (mag <= dz || mag < 1e-5f) {
        out_x = 0.0f;
        out_y = 0.0f;
        return;
    }
    const float scaled = std::min(1.0f, (mag - dz) / std::max(0.05f, 1.0f - dz));
    const float s = scaled / mag;
    out_x = clamp_unit(raw_x * s);
    out_y = clamp_unit(raw_y * s);
}

PadFrameEvents ControllerManager::poll_frame(float dt) {
    dt = std::clamp(dt, 0.0f, 0.25f);
    clock_ += dt;
    if (steam_suspect_timer_ > 0.0f) steam_suspect_timer_ = std::max(0.0f, steam_suspect_timer_ - dt);

    PadFrameEvents ev{};
    if (cfg_.mode == ControllerMode::Off) return ev;

    IControllerSource* src = active_source();
    if (!src) return ev;

    PadRawState raw{};
    if (connected_ && connected_slot_ >= 0) {
        ++probe_count_;
        if (!src->poll(connected_slot_, raw) || !raw.connected) {
            connected_ = false;
            connected_slot_ = -1;
            reconnect_timer_ = kReconnectProbeInterval;
            prev_buttons_ = 0;
            prev_lt_ = prev_rt_ = false;
            for (int i = 0; i < 4; ++i) { dir_held_[i] = false; dir_timer_[i] = 0.0f; }
            return ev;
        }
    } else {
        // Idle-safe polling: when disconnected, NEVER poll every frame (XInput empty-slot stall).
        // Synthetic sources (tests) bypass the wait so unit/in-game tests respond immediately.
        if (!custom_source_) {
            reconnect_timer_ -= dt;
            if (reconnect_timer_ > 0.0f) return ev;
            reconnect_timer_ = kReconnectProbeInterval;
        }
        // One place per try, the first one every other time: a wireless controller can sit in any of the four.
        const int slot = custom_source_ || (probe_count_ % 2) == 0 ? 0 : 1 + (probe_count_ / 2) % 3;
        ++probe_count_;
        if (!src->poll(slot, raw) || !raw.connected) return ev;
        connected_ = true;
        connected_slot_ = slot;
    }

    ev.connected = true;
    ev.buttons = raw.buttons;
    ev.lt = std::clamp(raw.lt, 0.0f, 1.0f);
    ev.rt = std::clamp(raw.rt, 0.0f, 1.0f);
    shape_stick(raw.lx, raw.ly, ev.lx, ev.ly);
    shape_stick(raw.rx, raw.ry, ev.rx, ev.ry);

    ++poll_no_;
    const uint16_t pressed = static_cast<uint16_t>(raw.buttons & ~prev_buttons_);
    prev_buttons_ = raw.buttons;

    const bool lt_now = prev_lt_ ? (ev.lt >= kTriggerReleaseThresh) : (ev.lt >= kTriggerPressThresh);
    const bool rt_now = prev_rt_ ? (ev.rt >= kTriggerReleaseThresh) : (ev.rt >= kTriggerPressThresh);
    ev.lt_edge = lt_now && !prev_lt_;
    ev.rt_edge = rt_now && !prev_rt_;
    prev_lt_ = lt_now;
    prev_rt_ = rt_now;

    ev.a = (pressed & pad_btn::kA) != 0;
    ev.b = (pressed & pad_btn::kB) != 0;
    ev.x = (pressed & pad_btn::kX) != 0;
    ev.y = (pressed & pad_btn::kY) != 0;
    ev.lb = (pressed & pad_btn::kLeftShoulder) != 0;
    ev.rb = (pressed & pad_btn::kRightShoulder) != 0;
    ev.start = (pressed & pad_btn::kStart) != 0;
    ev.back = (pressed & pad_btn::kBack) != 0;
    ev.ls_click = (pressed & pad_btn::kLeftThumb) != 0;
    ev.rs_click = (pressed & pad_btn::kRightThumb) != 0;
    ev.dpad_up = (pressed & pad_btn::kDpadUp) != 0;
    ev.dpad_down = (pressed & pad_btn::kDpadDown) != 0;
    ev.dpad_left = (pressed & pad_btn::kDpadLeft) != 0;
    ev.dpad_right = (pressed & pad_btn::kDpadRight) != 0;

    // Directional navigation with hold-repeat (D-Pad OR Left Stick)
    const bool cur_dir[4] = {
        ((raw.buttons & pad_btn::kDpadUp) != 0)    || (ev.ly >=  kStickNavThresh),
        ((raw.buttons & pad_btn::kDpadDown) != 0)  || (ev.ly <= -kStickNavThresh),
        ((raw.buttons & pad_btn::kDpadLeft) != 0)  || (ev.lx <= -kStickNavThresh),
        ((raw.buttons & pad_btn::kDpadRight) != 0) || (ev.lx >=  kStickNavThresh),
    };
    bool* out_dir[4] = { &ev.nav_up, &ev.nav_down, &ev.nav_left, &ev.nav_right };
    for (int i = 0; i < 4; ++i) {
        if (cur_dir[i]) {
            if (!dir_held_[i]) {
                dir_held_[i] = true;
                dir_timer_[i] = kNavInitialDelay;
                *out_dir[i] = true;
            } else {
                dir_timer_[i] -= dt;
                if (dir_timer_[i] <= 0.0f) {
                    dir_timer_[i] = kNavRepeatInterval;
                    *out_dir[i] = true;
                }
            }
        } else {
            dir_held_[i] = false;
            dir_timer_[i] = 0.0f;
        }
    }

    ev.active_this_frame = (raw.buttons != 0) ||
                           (std::fabs(ev.lx) > 0.01f) || (std::fabs(ev.ly) > 0.01f) ||
                           (std::fabs(ev.rx) > 0.01f) || (std::fabs(ev.ry) > 0.01f) ||
                           (ev.lt > 0.15f) || (ev.rt > 0.15f);

    if (ev.active_this_frame) {
        // Steam Input double-input guard: if a real keyboard press just arrived within 65ms of a pad edge,
        // Steam Input is likely translating this controller to keyboard keys at the same time.
        const bool any_edge = (pressed != 0) || ev.lt_edge || ev.rt_edge;
        if (cfg_.steam_input_guard && any_edge && (clock_ - last_kb_time_) <= kSteamGuardWindow) {
            steam_suspect_timer_ = 2.0f;
            ev.a = ev.b = ev.x = ev.y = ev.lb = ev.rb = ev.lt_edge = ev.rt_edge = false;
            ev.start = ev.back = ev.ls_click = ev.rs_click = false;
            ev.nav_up = ev.nav_down = ev.nav_left = ev.nav_right = false;
            ev.dpad_up = ev.dpad_down = ev.dpad_left = ev.dpad_right = false;
            return ev;
        }
        set_input_mode(InputMode::Gamepad);
    }

    return ev;
}

bool ControllerManager::notify_real_kb_mouse(bool is_key, bool is_significant_mouse) {
    if (is_key) {
        last_kb_time_ = clock_;
        if (cfg_.steam_input_guard && connected_ && (clock_ - last_pad_dispatch_time_) <= kSteamGuardWindow) {
            // Concurrent keyboard key right after a controller button edge -> Steam Input echo.
            steam_suspect_timer_ = 2.0f;
            return true;
        }
        set_input_mode(InputMode::KeyboardMouse);
        return false;
    }
    if (is_significant_mouse) {
        set_input_mode(InputMode::KeyboardMouse);
    }
    return false;
}

void ControllerManager::mark_pad_action_dispatched() {
    last_pad_dispatch_time_ = clock_;
}

std::string ControllerManager::resolve_bind(const BLSE_HostAPI* host, const char* action, const char* fallback) const {
    if (host && BLSE_HOST_HAS(host, key_binding) && host->key_binding && action && action[0]) {
        char buf[64] = {};
        if (host->key_binding(host->context, action, buf, sizeof(buf), nullptr) && buf[0]) {
            return std::string(buf);
        }
    }
    return fallback ? std::string(fallback) : std::string();
}

void ControllerManager::set_held_action(const BLSE_HostAPI* host, int slot_idx,
                                        const char* action, const char* fallback_key, bool want_down) {
    if (slot_idx < 0 || slot_idx >= kHeldSlotCount) return;
    if (want_down == held_down_[slot_idx]) return;
    if (!host) {
        held_down_[slot_idx] = false;
        held_key_[slot_idx].clear();
        return;
    }
    const bool use_cmd = (!fallback_key || !fallback_key[0]);
    if (use_cmd) {
        if (BLSE_HOST_HAS(host, console_command) && host->console_command && action && action[0] == '+') {
            std::string cmd = want_down ? std::string(action) : (std::string("-") + (action + 1));
            host->console_command(host->context, cmd.c_str());
            held_key_[slot_idx] = std::string("cmd:") + action;
            held_down_[slot_idx] = want_down;
            if (want_down) mark_pad_action_dispatched();
        } else {
            held_down_[slot_idx] = false;
            held_key_[slot_idx].clear();
        }
        return;
    }
    if (!BLSE_HOST_HAS(host, press_key) || !host->press_key) {
        held_down_[slot_idx] = false;
        held_key_[slot_idx].clear();
        return;
    }
    if (want_down) {
        const std::string key = resolve_bind(host, action, fallback_key);
        if (!key.empty()) {
            host->press_key(host->context, key.c_str(), BLSE_KEY_DOWN);
            held_key_[slot_idx] = key;
            held_down_[slot_idx] = true;
            mark_pad_action_dispatched();
        }
    } else {
        if (!held_key_[slot_idx].empty()) {
            host->press_key(host->context, held_key_[slot_idx].c_str(), BLSE_KEY_UP);
        }
        held_down_[slot_idx] = false;
        held_key_[slot_idx].clear();
    }
}

void ControllerManager::tap_action(const BLSE_HostAPI* host, const char* action, const char* fallback_key) {
    if (!host) return;
    if ((!fallback_key || !fallback_key[0]) && BLSE_HOST_HAS(host, console_command) && host->console_command && action && action[0]) {
        host->console_command(host->context, action);
        mark_pad_action_dispatched();
        return;
    }
    if (BLSE_HOST_HAS(host, press_key) && host->press_key) {
        const std::string key = resolve_bind(host, action, fallback_key);
        if (!key.empty()) {
            host->press_key(host->context, key.c_str(), BLSE_KEY_TAP);
            mark_pad_action_dispatched();
            return;
        }
    }
    if (BLSE_HOST_HAS(host, console_command) && host->console_command && action && action[0]) {
        host->console_command(host->context, action);
        mark_pad_action_dispatched();
    }
}

void ControllerManager::release_all_gameplay(const BLSE_HostAPI* host) {
    for (int i = 0; i < kHeldSlotCount; ++i) {
        if (held_down_[i]) {
            if (host && !held_key_[i].empty()) {
                if (held_key_[i].compare(0, 5, "cmd:+") == 0) {
                    if (BLSE_HOST_HAS(host, console_command) && host->console_command) {
                        std::string off = std::string("-") + held_key_[i].substr(5);
                        host->console_command(host->context, off.c_str());
                    }
                } else if (BLSE_HOST_HAS(host, press_key) && host->press_key) {
                    host->press_key(host->context, held_key_[i].c_str(), BLSE_KEY_UP);
                }
            }
            held_down_[i] = false;
            held_key_[i].clear();
        }
    }
}

void ControllerManager::update_gameplay(const BLSE_HostAPI* host, const PadFrameEvents& ev, float dt, bool allow_gameplay) {
    if (!allow_gameplay || cfg_.mode != ControllerMode::Full || !ev.connected || !host) {
        release_all_gameplay(host);
        return;
    }
    // If Steam Input emulation is actively firing keyboard keys concurrently, avoid double-driving gameplay.
    if (cfg_.steam_input_guard && steam_suspect_timer_ > 0.0f) {
        release_all_gameplay(host);
        return;
    }

    if (gameplay_poll_ + 1 != poll_no_ && gameplay_poll_ != poll_no_) { // back from a menu
        stale_buttons_ = ev.buttons;
        stale_lt_ = prev_lt_;
        stale_rt_ = prev_rt_;
    }
    gameplay_poll_ = poll_no_;
    stale_buttons_ &= ev.buttons;
    stale_lt_ = stale_lt_ && prev_lt_;
    stale_rt_ = stale_rt_ && prev_rt_;
    const uint16_t buttons = static_cast<uint16_t>(ev.buttons & ~stale_buttons_);

    // Left Stick -> Movement (+forward/+back/+moveleft/+moveright) + analog walk/run threshold (+speed).
    const float ls_mag = std::sqrt(ev.lx * ev.lx + ev.ly * ev.ly);
    const bool want_fwd   = ev.ly >  0.22f;
    const bool want_back  = ev.ly < -0.22f;
    const bool want_left  = ev.lx < -0.22f;
    const bool want_right = ev.lx >  0.22f;
    const bool want_walk  = (ls_mag > 0.05f && ls_mag < kWalkRunThreshold);

    set_held_action(host, 0, "+forward",   "w",     want_fwd);
    set_held_action(host, 1, "+back",      "s",     want_back);
    set_held_action(host, 2, "+moveleft",  "a",     want_left);
    set_held_action(host, 3, "+moveright", "d",     want_right);
    set_held_action(host, 4, "+speed",     "SHIFT", want_walk);

    // Triggers & held actions
    set_held_action(host, 5, "+attack",           "MOUSE1", ev.rt >= kTriggerPressThresh && !stale_rt_);
    set_held_action(host, 6, "+wpn_secondaryatk", "",       ev.lt >= kTriggerPressThresh && !stale_lt_);
    set_held_action(host, 7, "+use",              "e",      (buttons & pad_btn::kA) != 0);
    set_held_action(host, 8, "+duck",             "CTRL",   (buttons & pad_btn::kB) != 0);

    // Right Stick -> Smooth analog camera look via BLSE camera_turn (quadratic response curve).
    if ((std::fabs(ev.rx) > 0.005f || std::fabs(ev.ry) > 0.005f) &&
        BLSE_HOST_HAS(host, camera_turn) && host->camera_turn) {
        const float cx = ev.rx * std::fabs(ev.rx); // quadratic curve: fine precision near center, brisk turn at edge
        const float cy = ev.ry * std::fabs(ev.ry);
        constexpr float kBaseYawDegPerSec   = 190.0f;
        constexpr float kBasePitchDegPerSec = 135.0f;
        const float dyaw   = -cx * kBaseYawDegPerSec * cfg_.look_sensitivity * dt;
        const float dpitch = (cfg_.invert_y ? cy : -cy) * kBasePitchDegPerSec * cfg_.look_sensitivity * dt;
        host->camera_turn(host->context, dyaw, dpitch);
    }

    // One-shot gameplay actions
    if (ev.x)        tap_action(host, "+reload",       "r");
    if (ev.y)        tap_action(host, "vm_discipline", "");
    if (ev.ls_click) tap_action(host, "+jump",         "SPACE");
    if (ev.rs_click) tap_action(host, "vm_feed",       "");

    if (ev.lb)         tap_action(host, "invprev",      "");
    if (ev.rb)         tap_action(host, "invnext",      "");
    if (ev.dpad_left)  tap_action(host, "slot1",        "");
    if (ev.dpad_right) tap_action(host, "slot2",        "");
    if (ev.dpad_up)    tap_action(host, "slot3",        "");
    if (ev.dpad_down)  tap_action(host, "togglecamera", "");
}

ControllerMode parse_controller_mode(const char* s) {
    if (!s || !s[0]) return ControllerMode::Full;
    if (_stricmp(s, "off") == 0 || std::strcmp(s, "0") == 0) return ControllerMode::Off;
    if (_stricmp(s, "menus") == 0 || _stricmp(s, "menus_only") == 0 || std::strcmp(s, "1") == 0)
        return ControllerMode::MenusOnly;
    return ControllerMode::Full;
}

const char* controller_mode_name(ControllerMode m) {
    switch (m) {
        case ControllerMode::Off:       return "off";
        case ControllerMode::MenusOnly: return "menus";
        case ControllerMode::Full:      return "full";
    }
    return "full";
}

} // namespace giltui
