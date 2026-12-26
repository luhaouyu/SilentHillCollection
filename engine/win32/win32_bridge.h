#pragma once
#include <cstdint>
#include <string>

#include "cpu/x86_ops.h"
#include "kernel/kernel.h"
#include "xbe/xbe.h"

namespace dispatch {
uint32_t HostThunk(X86Func* fn);
}  // namespace dispatch

namespace win32 {

// Register a Win32 import handler by (dll_lower, func_name_or_ord)
void RegisterImport(const char* dll, const char* name, X86Func* fn);
void RegisterImportOrdinal(const char* dll, uint16_t ordinal, X86Func* fn);

// Build a guest COM vtable in AllocSystem memory from an array of host X86Func* methods
uint32_t MakeComVtable(X86Func* const* methods, size_t count);
// Allocate a guest COM object (vtable ptr at +0, host_id at +4, refcount at +8)
uint32_t AllocComObject(uint32_t vtable_va, uint32_t host_id = 0);

// Resolve a Windows path (relative or absolute) to a host path under game_dir (case-insensitive)
std::string ResolveWinPath(const std::string& win_path, bool for_write = false);
const std::string& GameDir();
const std::string& SaveDir();

// Last-error per thread
uint32_t GetLastErr();
void SetLastErr(uint32_t e);

// Shared guest HWND created by USER32!CreateWindowExA
uint32_t MainHwnd();
uint32_t MainWindowWidth();
uint32_t MainWindowHeight();
void SetMainWindowSize(uint32_t w, uint32_t h);

// Subsystem registrars (called by ResolvePeImports)
void RegisterKernelImports();
void RegisterUserImports();
void RegisterD3D8Imports();
void RegisterDSoundDInputImports();

// Entry point called by kernel::Boot for PE32 images
void ResolvePeImports(const xbe::Image& img, const std::string& game_dir, const std::string& data_dir);

// Convenience macros for defining stdcall / cdecl Win32 API thunks
#define WIN32_STDCALL(name, nargs)                                                            \
    static uint32_t impl_##name(X86Context& ctx, const kernel::Args& a);                      \
    static void thunk_##name(X86Context& ctx, uint8_t*) {                                     \
        uint32_t r = impl_##name(ctx, kernel::Args{ctx});                                     \
        kernel::Return(ctx, r, nargs);                                                        \
    }                                                                                         \
    static uint32_t impl_##name(X86Context& ctx, const kernel::Args& a)

#define WIN32_CDECL(name)                                                                     \
    static uint32_t impl_##name(X86Context& ctx, const kernel::Args& a);                      \
    static void thunk_##name(X86Context& ctx, uint8_t*) {                                     \
        uint32_t r = impl_##name(ctx, kernel::Args{ctx});                                     \
        kernel::Return(ctx, r, 0);                                                            \
    }                                                                                         \
    static uint32_t impl_##name(X86Context& ctx, const kernel::Args& a)

inline float ArgF(const kernel::Args& a, int idx) {
    uint32_t raw = a[idx];
    float f = 0.0f;
    std::memcpy(&f, &raw, 4);
    return f;
}

}  // namespace win32
