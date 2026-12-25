// Unified input hub: merges up to 4 physical SDL3 gamepads + Android Liquid Glass touch/3D stick overlay,
// and routes gamepad navigation into ConsoleOverlayMenu while the overlay is open.
#include "input/pad_hub.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <mutex>

#include "app/app.h"
#include "core/config.h"
#include "core/input.h"
#include "core/log.h"

// Forward declaration implemented in engine/core/jni_bridge.cpp
namespace br::jni {
void NotifyMenuNav(int action);
void NotifyRumble(int left, int right);
}  // namespace br::jni

namespace br::pad {

namespace {
std::mutex g_pad_mutex;
std::array<SDL_Gamepad*, 4> g_gamepads{};

std::atomic<uint32_t> g_touch_buttons{0};
std::atomic<uint32_t> g_touch_analog{0};
std::atomic<int32_t> g_touch_lx{0};
std::atomic<int32_t> g_touch_ly{0};
std::atomic<int32_t> g_touch_rx{0};
std::atomic<int32_t> g_touch_ry{0};
std::atomic<bool> g_touch_active{false};
std::atomic<bool> g_overlay_open{false};

// Accumulated touch-drag deltas for Free TPP camera look (consumed once per game frame)
std::mutex g_cam_look_mutex;
float g_cam_drag_dx = 0.0f;
float g_cam_drag_dy = 0.0f;
float g_rstick_vel_x = 0.0f;
float g_rstick_vel_y = 0.0f;
std::atomic<bool> g_swipe_to_rstick{false};
std::atomic<int32_t> g_last_rx{0};
std::atomic<int32_t> g_last_ry{0};
std::atomic<bool> g_last_l2{false};

// Menu navigation action codes shared with ConsoleOverlayMenu.java
constexpr int kNavUp = 1;
constexpr int kNavDown = 2;
constexpr int kNavLeft = 3;
constexpr int kNavRight = 4;
constexpr int kNavConfirm = 5;
constexpr int kNavBack = 6;
constexpr int kNavTabPrev = 7;
constexpr int kNavTabNext = 8;
constexpr int kNavToggleMenu = 9;

void ScanGamepadsLocked() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return;
    for (int i = 0; i < count; ++i) {
        bool already = false;
        for (auto* gp : g_gamepads) {
            if (gp && SDL_GetGamepadID(gp) == ids[i]) { already = true; break; }
        }
        if (already) continue;
        for (int slot = 0; slot < 4; ++slot) {
            if (!g_gamepads[slot]) {
                g_gamepads[slot] = SDL_OpenGamepad(ids[i]);
                if (g_gamepads[slot]) {
                    LOGI("input: gamepad port %d connected: %s", slot, SDL_GetGamepadName(g_gamepads[slot]));
                }
                break;
            }
        }
    }
    SDL_free(ids);
}
}  // namespace

void Init() {
    std::lock_guard<std::mutex> lk(g_pad_mutex);
    ScanGamepadsLocked();
}

void SetTouchState(uint32_t buttons, uint32_t analog_mask, int16_t lx, int16_t ly, int16_t rx, int16_t ry) {
    g_touch_active.store(true, std::memory_order_relaxed);
    g_touch_buttons.store(buttons, std::memory_order_relaxed);
    g_touch_analog.store(analog_mask, std::memory_order_relaxed);
    g_touch_lx.store(lx, std::memory_order_relaxed);
    g_touch_ly.store(ly, std::memory_order_relaxed);
    g_touch_rx.store(rx, std::memory_order_relaxed);
    g_touch_ry.store(ry, std::memory_order_relaxed);
}

void ClearTouchState() {
    g_touch_buttons.store(0, std::memory_order_relaxed);
    g_touch_analog.store(0, std::memory_order_relaxed);
    g_touch_lx.store(0, std::memory_order_relaxed);
    g_touch_ly.store(0, std::memory_order_relaxed);
    g_touch_rx.store(0, std::memory_order_relaxed);
    g_touch_ry.store(0, std::memory_order_relaxed);
}

void SetOverlayActive(bool active) { g_overlay_open.store(active, std::memory_order_release); }
bool IsOverlayActive() { return g_overlay_open.load(std::memory_order_acquire); }

void SetSwipeToRightStick(bool enable) {
    bool prev = g_swipe_to_rstick.exchange(enable, std::memory_order_relaxed);
    if (prev != enable) {
        std::lock_guard<std::mutex> lk(g_cam_look_mutex);
        g_rstick_vel_x = 0.0f;
        g_rstick_vel_y = 0.0f;
    }
}

void AddTouchLookDelta(float dx, float dy) {
    if (IsOverlayActive()) return;
    std::lock_guard<std::mutex> lk(g_cam_look_mutex);
    if (g_swipe_to_rstick.load(std::memory_order_relaxed)) {
        // Convert pixel swipe into responsive Right Stick look impulse (Room 302 First-Person!)
        g_rstick_vel_x = std::clamp(g_rstick_vel_x + dx * 2200.0f, -32767.0f, 32767.0f);
        g_rstick_vel_y = std::clamp(g_rstick_vel_y - dy * 2200.0f, -32767.0f, 32767.0f);
    } else {
        g_cam_drag_dx = std::clamp(g_cam_drag_dx + dx, -400.0f, 400.0f);
        g_cam_drag_dy = std::clamp(g_cam_drag_dy + dy, -400.0f, 400.0f);
    }
}

void ConsumeCameraInput(float& out_drag_dx, float& out_drag_dy, float& out_rx, float& out_ry, bool& out_l2) {
    {
        std::lock_guard<std::mutex> lk(g_cam_look_mutex);
        out_drag_dx = g_cam_drag_dx;
        out_drag_dy = g_cam_drag_dy;
        g_cam_drag_dx = 0.0f;
        g_cam_drag_dy = 0.0f;
    }
    int32_t rx = g_last_rx.load(std::memory_order_relaxed);
    int32_t ry = g_last_ry.load(std::memory_order_relaxed);
    out_rx = (std::abs(rx) > 3500) ? (float(rx) / 32767.0f) : 0.0f;
    out_ry = (std::abs(ry) > 3500) ? (float(ry) / 32767.0f) : 0.0f;
    out_l2 = g_last_l2.load(std::memory_order_relaxed);
}

void HandleSdlEvent(const void* raw) {
    const auto* ev = static_cast<const SDL_Event*>(raw);
    if (!ev) return;

    if (ev->type == SDL_EVENT_GAMEPAD_ADDED) {
        std::lock_guard<std::mutex> lk(g_pad_mutex);
        ScanGamepadsLocked();
        return;
    }
    if (ev->type == SDL_EVENT_GAMEPAD_REMOVED) {
        std::lock_guard<std::mutex> lk(g_pad_mutex);
        for (int i = 0; i < 4; ++i) {
            if (g_gamepads[i] && SDL_GetGamepadID(g_gamepads[i]) == ev->gdevice.which) {
                LOGI("input: gamepad port %d disconnected", i);
                SDL_CloseGamepad(g_gamepads[i]);
                g_gamepads[i] = nullptr;
            }
        }
        return;
    }

    // Physical gamepad button shortcut (Guide button or L3+R3) toggles Console Overlay Menu
    if (ev->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        uint8_t btn = ev->gbutton.button;
        if (btn == SDL_GAMEPAD_BUTTON_GUIDE) {
            br::jni::NotifyMenuNav(kNavToggleMenu);
            return;
        }
        if (btn == SDL_GAMEPAD_BUTTON_LEFT_STICK || btn == SDL_GAMEPAD_BUTTON_RIGHT_STICK) {
            bool combo = false;
            {
                std::lock_guard<std::mutex> lk(g_pad_mutex);
                for (auto* gp : g_gamepads) {
                    if (gp && SDL_GetGamepadID(gp) == ev->gbutton.which) {
                        combo = SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_LEFT_STICK) &&
                                SDL_GetGamepadButton(gp, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
                        break;
                    }
                }
            }
            if (combo) {
                br::jni::NotifyMenuNav(kNavToggleMenu);
                return;
            }
        }
        if (IsOverlayActive()) {
            switch (btn) {
                case SDL_GAMEPAD_BUTTON_DPAD_UP: br::jni::NotifyMenuNav(kNavUp); break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN: br::jni::NotifyMenuNav(kNavDown); break;
                case SDL_GAMEPAD_BUTTON_DPAD_LEFT: br::jni::NotifyMenuNav(kNavLeft); break;
                case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: br::jni::NotifyMenuNav(kNavRight); break;
                case SDL_GAMEPAD_BUTTON_SOUTH: br::jni::NotifyMenuNav(kNavConfirm); break;
                case SDL_GAMEPAD_BUTTON_EAST: br::jni::NotifyMenuNav(kNavBack); break;
                case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: br::jni::NotifyMenuNav(kNavTabPrev); break;
                case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: br::jni::NotifyMenuNav(kNavTabNext); break;
                case SDL_GAMEPAD_BUTTON_START: br::jni::NotifyMenuNav(kNavToggleMenu); break;
                default: break;
            }
        }
    }
}

}  // namespace br::pad

// SDK input:: implementation
namespace input {

void Init() { br::pad::Init(); }

Pad Poll(int port) {
    Pad p{};
    if (port < 0 || port >= 4) return p;

    {
        std::lock_guard<std::mutex> lk(br::pad::g_pad_mutex);
        SDL_Gamepad* gp = br::pad::g_gamepads[port];
        if (gp && SDL_GamepadConnected(gp)) {
            p.connected = true;
            auto btn = [&](SDL_GamepadButton b) { return SDL_GetGamepadButton(gp, b); };
            if (btn(SDL_GAMEPAD_BUTTON_DPAD_UP)) p.buttons |= 0x0001;
            if (btn(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) p.buttons |= 0x0002;
            if (btn(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) p.buttons |= 0x0004;
            if (btn(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) p.buttons |= 0x0008;
            if (btn(SDL_GAMEPAD_BUTTON_START)) p.buttons |= 0x0010;
            if (btn(SDL_GAMEPAD_BUTTON_BACK)) p.buttons |= 0x0020;
            if (btn(SDL_GAMEPAD_BUTTON_LEFT_STICK)) p.buttons |= 0x0040;
            if (btn(SDL_GAMEPAD_BUTTON_RIGHT_STICK)) p.buttons |= 0x0080;

            p.analog[0] = btn(SDL_GAMEPAD_BUTTON_SOUTH) ? 255 : 0;          // A
            p.analog[1] = btn(SDL_GAMEPAD_BUTTON_EAST) ? 255 : 0;           // B
            p.analog[2] = btn(SDL_GAMEPAD_BUTTON_WEST) ? 255 : 0;           // X
            p.analog[3] = btn(SDL_GAMEPAD_BUTTON_NORTH) ? 255 : 0;          // Y
            p.analog[4] = btn(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ? 255 : 0; // Black
            p.analog[5] = btn(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) ? 255 : 0;  // White
            p.analog[6] = uint8_t(std::clamp(int(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_LEFT_TRIGGER)) * 255 / 32767, 0, 255));
            p.analog[7] = uint8_t(std::clamp(int(SDL_GetGamepadAxis(gp, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)) * 255 / 32767, 0, 255));

            auto axis = [&](SDL_GamepadAxis ax, bool invert_y) -> int16_t {
                int v = SDL_GetGamepadAxis(gp, ax);
                if (std::abs(v) < 4000) return 0;
                if (invert_y) v = -v;
                return int16_t(std::clamp(v, -32768, 32767));
            };
            p.lx = axis(SDL_GAMEPAD_AXIS_LEFTX, false);
            p.ly = axis(SDL_GAMEPAD_AXIS_LEFTY, true);
            p.rx = axis(SDL_GAMEPAD_AXIS_RIGHTX, false);
            p.ry = axis(SDL_GAMEPAD_AXIS_RIGHTY, true);
        }
    }

    // Port 0 always stays connected on touch devices & merges Liquid Glass + 3D Stick input
    if (port == 0) {
        p.connected = true;
        p.buttons |= static_cast<uint16_t>(br::pad::g_touch_buttons.load(std::memory_order_relaxed));
        uint32_t am = br::pad::g_touch_analog.load(std::memory_order_relaxed);
        for (int i = 0; i < 8; ++i) {
            if (am & (1u << i)) p.analog[i] = 255;
        }
        auto merge_stick = [](int16_t& dst, int32_t src) {
            if (src != 0) dst = static_cast<int16_t>(src);
        };
        merge_stick(p.lx, br::pad::g_touch_lx.load(std::memory_order_relaxed));
        merge_stick(p.ly, br::pad::g_touch_ly.load(std::memory_order_relaxed));
        merge_stick(p.rx, br::pad::g_touch_rx.load(std::memory_order_relaxed));
        merge_stick(p.ry, br::pad::g_touch_ry.load(std::memory_order_relaxed));

        // When swipe-to-right-stick is active (e.g. SH4 Room 302 First-Person), inject decayed swipe look
        if (br::pad::g_swipe_to_rstick.load(std::memory_order_relaxed)) {
            std::lock_guard<std::mutex> lk(br::pad::g_cam_look_mutex);
            if (std::fabs(br::pad::g_rstick_vel_x) > 400.0f || std::fabs(br::pad::g_rstick_vel_y) > 400.0f) {
                int32_t sx = std::clamp(int32_t(p.rx) + int32_t(br::pad::g_rstick_vel_x), -32767, 32767);
                int32_t sy = std::clamp(int32_t(p.ry) + int32_t(br::pad::g_rstick_vel_y), -32767, 32767);
                p.rx = static_cast<int16_t>(sx);
                p.ry = static_cast<int16_t>(sy);
                br::pad::g_rstick_vel_x *= 0.62f;
                br::pad::g_rstick_vel_y *= 0.62f;
            } else {
                br::pad::g_rstick_vel_x = 0.0f;
                br::pad::g_rstick_vel_y = 0.0f;
            }
        }

        br::pad::g_last_rx.store(p.rx, std::memory_order_relaxed);
        br::pad::g_last_ry.store(p.ry, std::memory_order_relaxed);
        br::pad::g_last_l2.store(p.analog[6] > 128, std::memory_order_relaxed);
    }

    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    if (port < 0 || port >= 4) return;
    {
        std::lock_guard<std::mutex> lk(br::pad::g_pad_mutex);
        if (br::pad::g_gamepads[port]) {
            SDL_RumbleGamepad(br::pad::g_gamepads[port], left, right, 200);
        }
    }
    if (port == 0 && (left > 0 || right > 0)) {
        br::jni::NotifyRumble(left, right);
    }
}

}  // namespace input
