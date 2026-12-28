#ifndef GILTUI_CONTROLLER_H
#define GILTUI_CONTROLLER_H

// XInput controller support for GiltUI.
// - Loads XInput dynamically at runtime (xinput1_4 -> xinput1_3 -> xinput9_1_0); safe if absent.
// - Idle-safe polling: one of the four places is asked once a second when disconnected (zero per-frame XInput stalls).
// - Replaceable IControllerSource for offline unit tests and hidden in-game testing (giltui_pad).
// - Steam Input double-input guard to prevent concurrent controller + keyboard-emulation double fires.

#include "blse_api.h"
#include "ui_kit.h"

#include <cstdint>
#include <string>

namespace giltui {

// Controller support is not finished: switched off, with everything it needs left in place. Its MCM page and
// that page's texts are on the branch "controller-support".
constexpr bool kControllerSupport = false;

// Button bitmask matching XINPUT_GAMEPAD_* bits (no <Xinput.h> link dependency).
namespace pad_btn {
constexpr uint16_t kDpadUp        = 0x0001u;
constexpr uint16_t kDpadDown      = 0x0002u;
constexpr uint16_t kDpadLeft      = 0x0004u;
constexpr uint16_t kDpadRight     = 0x0008u;
constexpr uint16_t kStart         = 0x0010u;
constexpr uint16_t kBack          = 0x0020u;
constexpr uint16_t kLeftThumb     = 0x0040u;
constexpr uint16_t kRightThumb    = 0x0080u;
constexpr uint16_t kLeftShoulder  = 0x0100u;
constexpr uint16_t kRightShoulder = 0x0200u;
constexpr uint16_t kA             = 0x1000u;
constexpr uint16_t kB             = 0x2000u;
constexpr uint16_t kX             = 0x4000u;
constexpr uint16_t kY             = 0x8000u;
} // namespace pad_btn

struct PadRawState {
    bool connected = false;
    uint16_t buttons = 0;
    float lx = 0.0f; // -1..1 (right positive)
    float ly = 0.0f; // -1..1 (up positive)
    float rx = 0.0f; // -1..1 (right positive)
    float ry = 0.0f; // -1..1 (up positive)
    float lt = 0.0f; // 0..1
    float rt = 0.0f; // 0..1
};

// Replaceable controller input backend (XInput at runtime, mock/synthetic in tests).
class IControllerSource {
public:
    virtual ~IControllerSource() = default;
    virtual bool is_available() const = 0;
    virtual bool poll(int slot, PadRawState& out) = 0;
};

enum class ControllerMode {
    Off = 0,       // Completely disabled
    MenusOnly = 1, // GiltUI menus, dialogue, creation, pause, MCM only (leaves gameplay to Steam Input / KB+M)
    Full = 2       // GiltUI menus + gameplay movement, camera, combat, use, disciplines
};

struct ControllerConfig {
    ControllerMode mode = ControllerMode::Full;
    float deadzone = 0.22f;
    float look_sensitivity = 1.0f;
    bool invert_y = false;
    bool steam_input_guard = true;
};

// Edge/repeat events produced per frame for UI screens.
struct PadFrameEvents {
    bool connected = false;
    bool active_this_frame = false; // any non-zero stick/trigger/button input

    // Directional navigation (D-Pad OR Left Stick, with hold-repeat)
    bool nav_up = false;
    bool nav_down = false;
    bool nav_left = false;
    bool nav_right = false;

    // Button rising edges (one frame)
    bool a = false;
    bool b = false;
    bool x = false;
    bool y = false;
    bool lb = false;
    bool rb = false;
    bool lt_edge = false;
    bool rt_edge = false;
    bool start = false;
    bool back = false;
    bool ls_click = false;
    bool rs_click = false;

    // Raw D-Pad rising edges (for gameplay slots / camera)
    bool dpad_up = false;
    bool dpad_down = false;
    bool dpad_left = false;
    bool dpad_right = false;

    // Continuous shaped stick/trigger values (after radial deadzone)
    float lx = 0.0f;
    float ly = 0.0f;
    float rx = 0.0f;
    float ry = 0.0f;
    float lt = 0.0f;
    float rt = 0.0f;
    uint16_t buttons = 0;
};

// Synthetic source for offline unit tests and hidden in-game `giltui_pad` commands.
class SyntheticControllerSource : public IControllerSource {
public:
    bool is_available() const override { return true; }
    bool poll(int slot, PadRawState& out) override;

    void set_state(const PadRawState& st) { state_ = st; }
    PadRawState& state() { return state_; }
    void pulse_button(uint16_t mask, int frames = 2);
    void pulse_trigger(bool right, float value, int frames = 2);
    void set_stick(bool right, float x, float y, int frames = 4);
    void reset();

private:
    PadRawState state_{};
    uint16_t pulse_buttons_ = 0;
    int pulse_btn_frames_ = 0;
    float pulse_lt_ = 0.0f;
    int pulse_lt_frames_ = 0;
    float pulse_rt_ = 0.0f;
    int pulse_rt_frames_ = 0;
    float pulse_lx_ = 0.0f, pulse_ly_ = 0.0f;
    int pulse_ls_frames_ = 0;
    float pulse_rx_ = 0.0f, pulse_ry_ = 0.0f;
    int pulse_rs_frames_ = 0;
};

class ControllerManager {
public:
    ControllerManager();
    ~ControllerManager();

    void set_config(const ControllerConfig& cfg);
    const ControllerConfig& config() const { return cfg_; }

    // Injects a custom source (e.g. SyntheticControllerSource for tests). Pass nullptr to restore XInput.
    void set_source(IControllerSource* custom_source);
    IControllerSource* active_source() const;
    bool xinput_loaded() const;
    const char* xinput_dll_name() const;

    // Polls the controller (idle-safe when disconnected) and computes this frame's UI/gameplay events.
    PadFrameEvents poll_frame(float dt);

    // Call when a real (non-controller-injected) keyboard or mouse event arrives.
    // Returns true if the event looks like a Steam Input duplicate of a controller action just fired
    // and should be ignored to prevent double input.
    bool notify_real_kb_mouse(bool is_key, bool is_significant_mouse = true);

    // Call whenever GiltUI dispatches a controller UI/gameplay button action (arms Steam Input dedupe window).
    void mark_pad_action_dispatched();

    // Gameplay input driver (movement via bound keys, look via host->camera_turn, actions via press_key/console).
    // Pass allow_gameplay = true only while actively in-level with no menu/dialog/console open.
    void update_gameplay(const BLSE_HostAPI* host, const PadFrameEvents& ev, float dt, bool allow_gameplay);
    void release_all_gameplay(const BLSE_HostAPI* host);

    bool is_connected() const { return connected_; }
    int active_slot() const { return connected_slot_; }
    bool steam_input_suspected() const { return steam_suspect_timer_ > 0.0f; }
    int probe_count() const { return probe_count_; } // exposed for idle-cost unit test

private:
    void shape_stick(float raw_x, float raw_y, float& out_x, float& out_y) const;
    std::string resolve_bind(const BLSE_HostAPI* host, const char* action, const char* fallback) const;
    void set_held_action(const BLSE_HostAPI* host, int slot_idx, const char* action, const char* fallback_key, bool want_down);
    void tap_action(const BLSE_HostAPI* host, const char* action, const char* fallback_key);

    struct XInputImpl;
    XInputImpl* xinput_ = nullptr;
    IControllerSource* custom_source_ = nullptr;

    ControllerConfig cfg_{};
    float clock_ = 0.0f;
    bool connected_ = false;
    int connected_slot_ = -1;
    float reconnect_timer_ = 0.0f;
    int probe_count_ = 0;

    uint16_t prev_buttons_ = 0;
    bool prev_lt_ = false;
    bool prev_rt_ = false;

    // A button that is still down from a menu (B closed a shop) does nothing in play until it was let go.
    uint32_t poll_no_ = 0, gameplay_poll_ = 0;
    uint16_t stale_buttons_ = 0;
    bool stale_lt_ = false, stale_rt_ = false;

    // Directional hold-repeat state (0=up, 1=down, 2=left, 3=right)
    bool dir_held_[4] = {};
    float dir_timer_[4] = {};

    // Steam Input double-input guard timestamps
    float last_kb_time_ = -10.0f;
    float last_pad_dispatch_time_ = -10.0f;
    float steam_suspect_timer_ = 0.0f;

    // Held gameplay keys (released cleanly when entering menus or disconnecting)
    static constexpr int kHeldSlotCount = 9;
    bool held_down_[kHeldSlotCount] = {};
    std::string held_key_[kHeldSlotCount];
};

// Parses mode string ("off", "menus", "full") from INI/MCM.
ControllerMode parse_controller_mode(const char* s);
const char* controller_mode_name(ControllerMode m);

} // namespace giltui

#endif
