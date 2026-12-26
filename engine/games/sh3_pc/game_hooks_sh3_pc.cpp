// Silent Hill 3 (PC, Windows PE32) game descriptor and runtime hooks.
#include "app/app.h"
#include "core/config.h"
#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"
#include "x86_recomp_shared.h"

X86_EXTERN_FUNC(__imp__sub_0063B6AA);

// Force D3DXCpuOptimizations(FALSE) so SH3 uses the 100% pure x87/C D3DX8 math table (0x007258C0,
// all 57 functions statically recompiled) instead of unimplemented 3DNow!/SSE2/unlisted SIMD routines.
X86_FUNC(sub_0063B6AA) {
    if (mem::IsCommitted(ctx.esp + 4u)) {
        kernel::W32(ctx.esp + 4u, 0u);
    }
    __imp__sub_0063B6AA(ctx, base);
}

namespace app {

uint32_t ConsoleLanguage() {
    return br::config::Current().console_language;
}

const GameInfo kGame = {
    L"Silent Hill 3",
    L"Silent Hill 3",
    L"SilentHill3",
    "silenthill3",
    "settings.toml",
    L"",
    L"Extract Silent Hill 3 PC into /storage/emulated/0/SilentHillCollection/sh3_pc/",
    {{"sh3.exe", "SilentHill3"}},
    {},
    nullptr,  // load
    nullptr,  // save
    []() {
        br::config::Load();
        LOGI("game: Silent Hill 3 (PC Native Vulkan) initialized [lang=%u, scale=%u%%, fps=%u, aspect=%u]",
             br::config::Current().console_language,
             br::config::Current().render_scale,
             br::config::Current().fps_limit,
             br::config::Current().aspect_mode);
    },
    nullptr,  // update_config
    nullptr,  // on_frame
    nullptr,  // on_menu
    nullptr,  // on_exit
};

}  // namespace app
