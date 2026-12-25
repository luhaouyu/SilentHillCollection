// Silent Hill 4: The Room (USA) game descriptor and runtime hooks.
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
    L"Silent Hill 4: The Room",
    L"Silent Hill 4",
    L"SilentHill4",
    "silenthill4",
    "settings.toml",
    L"",
    L"Place Silent Hill 4 - The Room.iso in /storage/emulated/0/SilentHillCollection/",
    {{"default.xbe", "SilentHill4"}},
    {},
    nullptr,  // load
    nullptr,  // save
    []() {
        br::config::Load();
        LOGI("game: Silent Hill 4: The Room initialized [lang=%u, scale=%u%%, fps=%u, cam=%u, fov=%u]",
             br::config::Current().console_language,
             br::config::Current().render_scale,
             br::config::Current().fps_limit,
             br::config::Current().camera_mode,
             br::config::Current().camera_fov);
    },
    nullptr,  // update_config
    nullptr,  // on_frame
    nullptr,  // on_menu
    nullptr,  // on_exit
};

}  // namespace app
