// Silent Hill 2: Restless Dreams (USA) game descriptor and runtime hooks.
#include "app/app.h"
#include "core/config.h"
#include "core/input.h"
#include "core/log.h"
#include "input/pad_hub.h"

namespace app {

uint32_t ConsoleLanguage() {
    return br::config::Current().console_language;
}

const GameInfo kGame = {
    L"Silent Hill 2: Restless Dreams",
    L"Silent Hill 2",
    L"SilentHill2",
    "silenthill2",
    "settings.toml",
    L"",
    L"Place Silent Hill 2 - Restless Dreams.iso in /storage/emulated/0/SilentHill2/",
    {{"default.xbe", "SilentHill2"}},
    {},
    nullptr,  // load
    nullptr,  // save
    []() {
        br::config::Load();
        LOGI("game: Silent Hill 2: Restless Dreams initialized [lang=%u, scale=%u%%, fps=%u]",
             br::config::Current().console_language,
             br::config::Current().render_scale,
             br::config::Current().fps_limit);
    },
    nullptr,  // loaded
    nullptr,  // window
    nullptr,  // message
    nullptr,  // ui (handled natively in Android Minimalist Black-Red UI)
    [](int /*port*/, input::Pad& pad) {
        if (br::pad::IsOverlayActive()) {
            pad.buttons = 0;
            for (auto& a : pad.analog) a = 0;
            pad.lx = pad.ly = pad.rx = pad.ry = 0;
        }
    },
    [](int /*port*/, uint16_t& left, uint16_t& right) {
        if (!br::config::Current().gamepad_rumble) {
            left = right = 0;
        }
    },
};

}  // namespace app
