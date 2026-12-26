// Win32 KERNEL32 / ADVAPI32 / WINMM / GDI32 / IMM32 / OLE32 / OLEAUT32 bridge for Silent Hill 3 (PC)
// Runs recompiled x86 PE32 sh3.exe natively on Android ARM64 inside our unified SDK memory/thread model.
#include "win32/win32_bridge.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/log.h"
#include "kernel/memory.h"

namespace fs = std::filesystem;
using namespace kernel;

namespace win32 {

namespace {

std::string g_game_dir;
std::string g_save_dir;
std::string g_cur_dir = "C:\\Silent Hill 3";
uint32_t g_pe_base = 0x00400000u;

thread_local uint32_t tl_last_err = 0;
thread_local std::array<uint32_t, 128> tl_tls_vals{};
std::atomic<uint32_t> g_tls_next{1};

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(uint8_t(c)));
    return s;
}

struct ImportKey {
    std::string dll;
    std::string sym;
    bool operator==(const ImportKey& o) const { return dll == o.dll && sym == o.sym; }
};
struct ImportHash {
    size_t operator()(const ImportKey& k) const {
        return std::hash<std::string>{}(k.dll) ^ (std::hash<std::string>{}(k.sym) * 16777619u);
    }
};

std::unordered_map<ImportKey, X86Func*, ImportHash> g_imports;
std::mutex g_stub_lock;
std::unordered_map<uint32_t, std::string> g_missing_names;

// Generic fallback stub for unregistered Win32 imports (logs once, returns 0)
static void UnimplImportStub(X86Context& ctx, uint8_t*) {
    uint32_t ret = R32(ctx.esp);
    LOGW("win32: unimplemented import called from %08X (target=%08X)", ret, ctx.last_icall);
    ctx.eax = 0;
    ctx.esp += 4;  // best-effort cdecl return
}

// =============================================================================
// Win32 Heap (backed by mem::AllocSystem / mem::FreeSystem with size prefix)
// =============================================================================
constexpr uint32_t kDefaultHeap = 0x0001BEEFu;
constexpr uint32_t kHeapMagic = 0x57333248u;  // "W32H"
struct HeapHdr {
    uint32_t magic;
    uint32_t size;
};

uint32_t WinHeapAlloc(uint32_t flags, uint32_t bytes) {
    uint32_t sz = std::max<uint32_t>(bytes, 16u);
    uint32_t va = mem::AllocSystem(sz + 16u);
    if (!va) return 0;
    W32(va + 0, kHeapMagic);
    W32(va + 4, bytes);
    uint32_t ptr = va + 16u;
    if (flags & 0x08u) std::memset(HostPtr(ptr), 0, bytes);  // HEAP_ZERO_MEMORY
    return ptr;
}

uint32_t WinHeapSize(uint32_t ptr) {
    if (!ptr || ptr < 16u || !mem::IsCommitted(ptr - 16u)) return 0xFFFFFFFFu;
    if (R32(ptr - 16u) != kHeapMagic) return 0xFFFFFFFFu;
    return R32(ptr - 12u);
}

bool WinHeapFree(uint32_t ptr) {
    if (!ptr || ptr < 16u || !mem::IsCommitted(ptr - 16u)) return true;
    if (R32(ptr - 16u) != kHeapMagic) return true;
    W32(ptr - 16u, 0);
    mem::FreeSystem(ptr - 16u);
    return true;
}

// =============================================================================
// Win32 File / Find / Sync Handles
// =============================================================================
enum class HandleKind { File, Find, Event, Mutex, Semaphore, Mapping, Thread };
struct WinHandle {
    HandleKind kind;
    FILE* fp = nullptr;
    std::string path;
    std::vector<fs::directory_entry> find_list;
    size_t find_idx = 0;
    ObjectRef kobj;
    uint32_t map_size = 0;
};

std::mutex g_hlock;
std::unordered_map<uint32_t, std::shared_ptr<WinHandle>> g_handles;
uint32_t g_next_handle = 0x1000u;

uint32_t AllocHandle(std::shared_ptr<WinHandle> h) {
    std::lock_guard<std::mutex> lk(g_hlock);
    uint32_t id = g_next_handle;
    g_next_handle += 4u;
    g_handles[id] = std::move(h);
    return id;
}

std::shared_ptr<WinHandle> LookupHandle(uint32_t id) {
    std::lock_guard<std::mutex> lk(g_hlock);
    auto it = g_handles.find(id);
    return it == g_handles.end() ? nullptr : it->second;
}

// =============================================================================
// Win32 CriticalSection map (keyed by guest RTL_CRITICAL_SECTION VA)
// =============================================================================
std::mutex g_cs_map_lock;
std::unordered_map<uint32_t, std::unique_ptr<std::recursive_mutex>> g_cs_map;

std::recursive_mutex& GetCs(uint32_t va) {
    std::lock_guard<std::mutex> lk(g_cs_map_lock);
    auto& p = g_cs_map[va];
    if (!p) p = std::make_unique<std::recursive_mutex>();
    return *p;
}

// =============================================================================
// MMIO handles (WINMM wav/riff reader)
// =============================================================================
struct MmioFile {
    FILE* fp = nullptr;
    uint32_t size = 0;
};
std::mutex g_mmio_lock;
std::unordered_map<uint32_t, MmioFile> g_mmio;
uint32_t g_next_mmio = 0x50000u;

// Case-insensitive path lookup under base_dir
std::string ResolveCaseInsensitive(const fs::path& base, const std::string& rel) {
    fs::path cur = base;
    size_t i = 0;
    while (i < rel.size()) {
        while (i < rel.size() && (rel[i] == '/' || rel[i] == '\\')) ++i;
        size_t j = i;
        while (j < rel.size() && rel[j] != '/' && rel[j] != '\\') ++j;
        if (j == i) break;
        std::string part = rel.substr(i, j - i);
        i = j;
        if (part == ".") continue;
        if (part == "..") {
            cur = cur.parent_path();
            continue;
        }
        fs::path direct = cur / part;
        std::error_code ec;
        if (fs::exists(direct, ec)) {
            cur = direct;
            continue;
        }
        std::string low = Lower(part);
        bool matched = false;
        if (fs::is_directory(cur, ec)) {
            for (auto& ent : fs::directory_iterator(cur, ec)) {
                if (Lower(ent.path().filename().string()) == low) {
                    cur = ent.path();
                    matched = true;
                    break;
                }
            }
        }
        if (!matched) cur /= part;
    }
    return cur.string();
}

}  // namespace

void RegisterImport(const char* dll, const char* name, X86Func* fn) {
    g_imports[{Lower(dll), name}] = fn;
}

void RegisterImportOrdinal(const char* dll, uint16_t ordinal, X86Func* fn) {
    g_imports[{Lower(dll), "#" + std::to_string(ordinal)}] = fn;
}

uint32_t MakeComVtable(X86Func* const* methods, size_t count) {
    uint32_t va = mem::AllocSystem(uint32_t(count * 4u + 16u));
    for (size_t i = 0; i < count; ++i) {
        W32(va + uint32_t(i * 4u), methods[i] ? dispatch::HostThunk(methods[i]) : 0u);
    }
    return va;
}

uint32_t AllocComObject(uint32_t vtable_va, uint32_t host_id) {
    uint32_t va = mem::AllocSystem(32u);
    W32(va + 0, vtable_va);
    W32(va + 4, host_id);
    W32(va + 8, 1u);  // refcount
    return va;
}

const std::string& GameDir() { return g_game_dir; }
const std::string& SaveDir() { return g_save_dir; }
uint32_t GetLastErr() { return tl_last_err; }
void SetLastErr(uint32_t e) { tl_last_err = e; }

std::string ResolveWinPath(const std::string& win_path, bool for_write) {
    std::string p = win_path;
    for (char& c : p) if (c == '\\') c = '/';
    // Strip drive prefix (e.g. C:/Silent Hill 3/data/...)
    if (p.size() >= 2 && p[1] == ':') {
        p = p.substr(2);
    }
    while (!p.empty() && p[0] == '/') p.erase(p.begin());
    std::string low = Lower(p);
    // Strip leading "silent hill 3/" if present
    if (low.rfind("silent hill 3/", 0) == 0) {
        p = p.substr(14);
        low = Lower(p);
    }
    // Redirect saves/configs to save_dir if writing or savedata/
    if (low.rfind("savedata", 0) == 0 || low.rfind("save", 0) == 0 || low.find(".cfg") != std::string::npos ||
        low.find(".ini") != std::string::npos || low.find(".dat") != std::string::npos) {
        if (for_write) {
            fs::path out = fs::path(g_save_dir) / p;
            std::error_code ec;
            fs::create_directories(out.parent_path(), ec);
            return out.string();
        }
        std::string in_save = ResolveCaseInsensitive(g_save_dir, p);
        std::error_code ec;
        if (fs::exists(in_save, ec)) return in_save;
    }
    std::string resolved = ResolveCaseInsensitive(g_game_dir, p);
    if (for_write) {
        std::error_code ec;
        fs::create_directories(fs::path(resolved).parent_path(), ec);
    }
    return resolved;
}

// =============================================================================
// KERNEL32 Implementations
// =============================================================================
WIN32_STDCALL(GetLastError, 0) { return tl_last_err; }
WIN32_STDCALL(SetLastError, 1) { tl_last_err = a[0]; return 0; }
WIN32_STDCALL(GetCurrentProcess, 0) { return 0xFFFFFFFFu; }
WIN32_STDCALL(GetCurrentProcessId, 0) { return 1000u; }
WIN32_STDCALL(GetCurrentThread, 0) { return 0xFFFFFFFEu; }
WIN32_STDCALL(GetCurrentThreadId, 0) {
    Thread* t = Current();
    return t ? t->id : 1u;
}
WIN32_STDCALL(GetProcessHeap, 0) { return kDefaultHeap; }
WIN32_STDCALL(HeapCreate, 3) { return kDefaultHeap; }
WIN32_STDCALL(HeapDestroy, 1) { return 1u; }
WIN32_STDCALL(HeapAlloc, 3) { return WinHeapAlloc(a[1], a[2]); }
WIN32_STDCALL(HeapReAlloc, 4) {
    uint32_t old_p = a[2], new_sz = a[3];
    if (!old_p) return WinHeapAlloc(a[1], new_sz);
    uint32_t old_sz = WinHeapSize(old_p);
    uint32_t np = WinHeapAlloc(a[1], new_sz);
    if (!np) return 0;
    if (old_sz != 0xFFFFFFFFu) {
        std::memcpy(HostPtr(np), HostPtr(old_p), std::min(old_sz, new_sz));
    }
    WinHeapFree(old_p);
    return np;
}
WIN32_STDCALL(HeapFree, 3) { return WinHeapFree(a[2]) ? 1u : 0u; }
WIN32_STDCALL(HeapSize, 3) { return WinHeapSize(a[2]); }

WIN32_STDCALL(VirtualAlloc, 4) {
    uint32_t base = a[0], size = a[1], type = a[2], prot = a[3];
    if (base && (type & 0x1000u) && !(type & 0x2000u)) {
        mem::Commit(base, size);
        return base;
    }
    uint32_t st = mem::AllocateVirtual(base, size, type ? type : 0x3000u, prot ? prot : 4u);
    return st == 0 ? base : 0u;
}
WIN32_STDCALL(VirtualFree, 3) {
    uint32_t base = a[0], size = a[1], type = a[2];
    mem::FreeVirtual(base, size, type);
    return 1u;
}
WIN32_STDCALL(VirtualProtect, 4) {
    if (a[3] && mem::IsCommitted(a[3])) W32(a[3], 4u);
    return 1u;
}
WIN32_STDCALL(VirtualQuery, 3) {
    uint32_t addr = a[0], out = a[1], len = a[2];
    if (!out || len < 28u) return 0u;
    mem::RegionInfo ri{};
    if (!mem::QueryVirtual(addr, ri)) {
        ri.base = addr & ~0xFFFu;
        ri.alloc_base = ri.base;
        ri.alloc_protect = 4u;
        ri.size = 0x10000u;
        ri.state = mem::IsCommitted(addr) ? 0x1000u : 0x10000u;
        ri.protect = 4u;
        ri.type = 0x20000u;
    }
    W32(out + 0, ri.base);
    W32(out + 4, ri.alloc_base);
    W32(out + 8, ri.alloc_protect);
    W32(out + 12, ri.size);
    W32(out + 16, ri.state);
    W32(out + 20, ri.protect);
    W32(out + 24, ri.type ? ri.type : 0x20000u);  // MEM_PRIVATE
    return 28u;
}

WIN32_STDCALL(IsBadReadPtr, 2) { return (!a[0] || !mem::IsCommitted(a[0])) ? 1u : 0u; }
WIN32_STDCALL(IsBadWritePtr, 2) { return (!a[0] || !mem::IsCommitted(a[0])) ? 1u : 0u; }
WIN32_STDCALL(IsBadCodePtr, 1) { return a[0] ? 0u : 1u; }
WIN32_STDCALL(IsProcessorFeaturePresent, 1) {
    // Match Pentium III CPUID: MMX(3), SSE(6), RDTSC(8); no SSE2(10)
    return (a[0] == 3u || a[0] == 6u || a[0] == 8u) ? 1u : 0u;
}

WIN32_STDCALL(InitializeCriticalSection, 1) { (void)GetCs(a[0]); return 0; }
WIN32_STDCALL(DeleteCriticalSection, 1) {
    std::lock_guard<std::mutex> lk(g_cs_map_lock);
    g_cs_map.erase(a[0]);
    return 0;
}
WIN32_STDCALL(EnterCriticalSection, 1) { GetCs(a[0]).lock(); return 0; }
WIN32_STDCALL(LeaveCriticalSection, 1) { GetCs(a[0]).unlock(); return 0; }

WIN32_STDCALL(InterlockedIncrement, 1) {
    auto* p = reinterpret_cast<std::atomic<int32_t>*>(HostPtr(a[0]));
    return uint32_t(p->fetch_add(1) + 1);
}
WIN32_STDCALL(InterlockedDecrement, 1) {
    auto* p = reinterpret_cast<std::atomic<int32_t>*>(HostPtr(a[0]));
    return uint32_t(p->fetch_sub(1) - 1);
}
WIN32_STDCALL(InterlockedExchange, 2) {
    auto* p = reinterpret_cast<std::atomic<uint32_t>*>(HostPtr(a[0]));
    return p->exchange(a[1]);
}
WIN32_STDCALL(InterlockedExchangeAdd, 2) {
    auto* p = reinterpret_cast<std::atomic<int32_t>*>(HostPtr(a[0]));
    return uint32_t(p->fetch_add(int32_t(a[1])));
}
WIN32_STDCALL(InterlockedCompareExchange, 3) {
    auto* p = reinterpret_cast<std::atomic<uint32_t>*>(HostPtr(a[0]));
    uint32_t exp = a[2];
    p->compare_exchange_strong(exp, a[1]);
    return exp;
}

WIN32_STDCALL(TlsAlloc, 0) {
    uint32_t idx = g_tls_next.fetch_add(1);
    return idx < tl_tls_vals.size() ? idx : 0xFFFFFFFFu;
}
WIN32_STDCALL(TlsFree, 1) { return 1u; }
WIN32_STDCALL(TlsGetValue, 1) {
    tl_last_err = 0;
    return a[0] < tl_tls_vals.size() ? tl_tls_vals[a[0]] : 0u;
}
WIN32_STDCALL(TlsSetValue, 2) {
    if (a[0] < tl_tls_vals.size()) {
        tl_tls_vals[a[0]] = a[1];
        return 1u;
    }
    return 0u;
}

WIN32_STDCALL(CreateEventA, 4) {
    auto o = std::make_shared<Object>(ObjType::Event);
    o->notification = (a[1] != 0);
    o->signal = (a[2] != 0) ? 1 : 0;
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Event;
    h->kobj = o;
    return AllocHandle(h);
}
WIN32_STDCALL(SetEvent, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->kobj) kernel::SetEvent(*h->kobj);
    return 1u;
}
WIN32_STDCALL(ResetEvent, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->kobj) kernel::ResetEvent(*h->kobj);
    return 1u;
}
WIN32_STDCALL(PulseEvent, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->kobj) kernel::PulseEvent(*h->kobj);
    return 1u;
}
WIN32_STDCALL(CreateMutexA, 3) {
    auto o = std::make_shared<Object>(ObjType::Mutant);
    o->signal = a[1] ? 0 : 1;
    if (a[1]) {
        o->owner = Current() ? Current()->id : 1u;
        o->recursion = 1;
    }
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Mutex;
    h->kobj = o;
    return AllocHandle(h);
}
WIN32_STDCALL(ReleaseMutex, 1) {
    auto h = LookupHandle(a[0]);
    uint32_t st = 0;
    if (h && h->kobj) kernel::ReleaseMutant(*h->kobj, st);
    return 1u;
}
WIN32_STDCALL(CreateSemaphoreA, 4) {
    auto o = std::make_shared<Object>(ObjType::Semaphore);
    o->signal = int32_t(a[1]);
    o->limit = int32_t(a[2]);
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Semaphore;
    h->kobj = o;
    return AllocHandle(h);
}
WIN32_STDCALL(ReleaseSemaphore, 3) {
    auto h = LookupHandle(a[0]);
    uint32_t st = 0;
    int32_t prev = 0;
    if (h && h->kobj) prev = kernel::ReleaseSemaphore(*h->kobj, int32_t(a[1]), st);
    if (a[2] && mem::IsCommitted(a[2])) W32(a[2], uint32_t(prev));
    return 1u;
}
WIN32_STDCALL(WaitForSingleObject, 2) {
    auto h = LookupHandle(a[0]);
    if (!h || !h->kobj) return 0u;
    int64_t timeout = (a[1] == 0xFFFFFFFFu) ? 0 : -int64_t(a[1]) * 10000ll;
    uint32_t st = kernel::Wait({h->kobj}, false, timeout, false);
    return st == kTimeout ? 0x00000102u : 0u;
}
WIN32_STDCALL(WaitForMultipleObjects, 4) {
    uint32_t count = a[0], arr = a[1];
    bool all = a[2] != 0;
    std::vector<ObjectRef> objs;
    for (uint32_t i = 0; i < count && i < 64u; ++i) {
        auto h = LookupHandle(R32(arr + i * 4u));
        if (h && h->kobj) objs.push_back(h->kobj);
    }
    if (objs.empty()) return 0u;
    int64_t timeout = (a[3] == 0xFFFFFFFFu) ? 0 : -int64_t(a[3]) * 10000ll;
    uint32_t st = kernel::Wait(objs, all, timeout, false);
    return st == kTimeout ? 0x00000102u : st;
}

WIN32_STDCALL(CreateThread, 6) {
    uint32_t stack = std::max<uint32_t>(a[1], 0x40000u);
    uint32_t entry = a[2], param = a[3], flags = a[4], tid_out = a[5];
    bool suspended = (flags & 4u) != 0;
    ThreadRef t = kernel::CreateThread(stack, 0, 0, entry, param, suspended);
    if (tid_out && mem::IsCommitted(tid_out)) W32(tid_out, t->id);
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Thread;
    h->kobj = t;
    uint32_t hid = AllocHandle(h);
    // StartThread registers the thread and parks it on resume_cv if suspended==true
    kernel::StartThread(t);
    return hid;
}
WIN32_STDCALL(ResumeThread, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->kobj && h->kobj->type == ObjType::Thread) {
        auto t = std::static_pointer_cast<Thread>(h->kobj);
        uint32_t prev = uint32_t(std::max<int>(t->suspend.load(), 0));
        kernel::Resume(*t);
        return prev;
    }
    return 0u;
}
WIN32_STDCALL(SuspendThread, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->kobj && h->kobj->type == ObjType::Thread) {
        return kernel::Suspend(*std::static_pointer_cast<Thread>(h->kobj));
    }
    return 0u;
}
WIN32_STDCALL(ExitThread, 1) { kernel::ExitThread(a[0]); }
WIN32_STDCALL(Sleep, 1) {
    uint32_t ms = a[0];
    if (ms == 0) std::this_thread::yield();
    else std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return 0;
}
WIN32_STDCALL(SetThreadPriority, 2) { return 1u; }
WIN32_STDCALL(GetThreadPriority, 1) { return 0u; }
WIN32_STDCALL(SetPriorityClass, 2) { return 1u; }
WIN32_STDCALL(SetThreadAffinityMask, 2) { return 1u; }
WIN32_STDCALL(SetThreadPriorityBoost, 2) { return 1u; }

WIN32_STDCALL(CloseHandle, 1) {
    std::shared_ptr<WinHandle> h;
    {
        std::lock_guard<std::mutex> lk(g_hlock);
        auto it = g_handles.find(a[0]);
        if (it == g_handles.end()) return 1u;
        h = std::move(it->second);
        g_handles.erase(it);
    }
    if (h && h->fp) {
        std::fclose(h->fp);
        h->fp = nullptr;
    }
    return 1u;
}
WIN32_STDCALL(DuplicateHandle, 7) {
    auto h = LookupHandle(a[1]);
    if (a[3] && mem::IsCommitted(a[3])) {
        W32(a[3], h ? AllocHandle(h) : a[1]);
    }
    return 1u;
}

// =============================================================================
// Win32 File I/O -> /storage/emulated/0/SilentHillCollection/sh3_pc/
// =============================================================================
WIN32_STDCALL(CreateFileA, 7) {
    std::string raw = ReadCString(a[0]);
    uint32_t access = a[1], disp = a[4];
    bool write = (access & 0x40000000u) != 0;
    std::string host = ResolveWinPath(raw, write);
    const char* mode = "rb";
    if (write) {
        if (disp == 2u || disp == 5u) mode = "wb+";       // CREATE_ALWAYS / TRUNCATE_EXISTING
        else if (disp == 4u || disp == 1u) {              // OPEN_ALWAYS / CREATE_NEW
            std::error_code ec;
            mode = fs::exists(host, ec) ? "rb+" : "wb+";
        } else {
            mode = "rb+";
        }
    }
    FILE* fp = std::fopen(host.c_str(), mode);
    if (!fp) {
        tl_last_err = 2u;  // ERROR_FILE_NOT_FOUND
        LOGI("win32: CreateFileA MISS '%s' -> '%s'", raw.c_str(), host.c_str());
        return 0xFFFFFFFFu;
    }
    LOGI("win32: CreateFileA OK '%s' (%s)", raw.c_str(), mode);
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::File;
    h->fp = fp;
    h->path = host;
    return AllocHandle(h);
}
WIN32_STDCALL(CreateFileW, 7) {
    // Convert UTF-16LE to ASCII and delegate
    std::string s;
    for (uint32_t va = a[0]; va && mem::IsCommitted(va) && s.size() < 512; va += 2) {
        uint16_t ch = R16(va);
        if (!ch) break;
        s += char(ch & 0x7Fu);
    }
    uint32_t tmp = mem::AllocSystem(uint32_t(s.size() + 2));
    std::memcpy(HostPtr(tmp), s.c_str(), s.size() + 1);
    W32(ctx.esp + 4, tmp);
    uint32_t r = impl_CreateFileA(ctx, a);
    mem::FreeSystem(tmp);
    return r;
}
WIN32_STDCALL(ReadFile, 5) {
    auto h = LookupHandle(a[0]);
    if (!h || !h->fp) { tl_last_err = 6u; return 0u; }
    uint32_t buf = a[1], n = a[2], out_read = a[3], ov = a[4];
    if (ov && mem::IsCommitted(ov + 16u)) {
        uint64_t off = uint64_t(R32(ov + 8u)) | (uint64_t(R32(ov + 12u)) << 32);
        std::fseek(h->fp, long(off), SEEK_SET);
    }
    size_t got = std::fread(HostPtr(buf), 1, n, h->fp);
    if (out_read && mem::IsCommitted(out_read)) W32(out_read, uint32_t(got));
    if (ov && mem::IsCommitted(ov + 20u)) {
        W32(ov + 0u, 0u);               // Internal = STATUS_SUCCESS
        W32(ov + 4u, uint32_t(got));    // InternalHigh = bytes transferred
        uint32_t hev = R32(ov + 16u);
        if (hev) {
            if (auto eh = LookupHandle(hev); eh && eh->kobj) kernel::SetEvent(*eh->kobj);
        }
    }
    tl_last_err = 0;
    return 1u;
}
WIN32_STDCALL(WriteFile, 5) {
    auto h = LookupHandle(a[0]);
    uint32_t buf = a[1], n = a[2], out_written = a[3], ov = a[4];
    if (a[0] == 0xFFFFFFF5u || a[0] == 0xFFFFFFF4u) {
        if (out_written && mem::IsCommitted(out_written)) W32(out_written, n);
        return 1u;
    }
    if (!h || !h->fp) { tl_last_err = 6u; return 0u; }
    if (ov && mem::IsCommitted(ov + 16u)) {
        uint64_t off = uint64_t(R32(ov + 8u)) | (uint64_t(R32(ov + 12u)) << 32);
        std::fseek(h->fp, long(off), SEEK_SET);
    }
    size_t put = std::fwrite(HostPtr(buf), 1, n, h->fp);
    if (out_written && mem::IsCommitted(out_written)) W32(out_written, uint32_t(put));
    if (ov && mem::IsCommitted(ov + 20u)) {
        W32(ov + 0u, 0u);
        W32(ov + 4u, uint32_t(put));
        uint32_t hev = R32(ov + 16u);
        if (hev) {
            if (auto eh = LookupHandle(hev); eh && eh->kobj) kernel::SetEvent(*eh->kobj);
        }
    }
    tl_last_err = 0;
    return 1u;
}
WIN32_STDCALL(SetFilePointer, 4) {
    auto h = LookupHandle(a[0]);
    if (!h || !h->fp) return 0xFFFFFFFFu;
    int64_t dist = int32_t(a[1]);
    if (a[2] && mem::IsCommitted(a[2])) dist |= (int64_t(int32_t(R32(a[2]))) << 32);
    int whence = (a[3] == 1u) ? SEEK_CUR : (a[3] == 2u ? SEEK_END : SEEK_SET);
    if (std::fseek(h->fp, long(dist), whence) != 0) return 0xFFFFFFFFu;
    long pos = std::ftell(h->fp);
    if (a[2] && mem::IsCommitted(a[2])) W32(a[2], uint32_t(uint64_t(pos) >> 32));
    return uint32_t(pos);
}
WIN32_STDCALL(GetFileSize, 2) {
    auto h = LookupHandle(a[0]);
    if (!h || !h->fp) return 0xFFFFFFFFu;
    long cur = std::ftell(h->fp);
    std::fseek(h->fp, 0, SEEK_END);
    long sz = std::ftell(h->fp);
    std::fseek(h->fp, cur, SEEK_SET);
    if (a[1] && mem::IsCommitted(a[1])) W32(a[1], uint32_t(uint64_t(sz) >> 32));
    return uint32_t(sz);
}
WIN32_STDCALL(FlushFileBuffers, 1) {
    auto h = LookupHandle(a[0]);
    if (h && h->fp) std::fflush(h->fp);
    return 1u;
}
WIN32_STDCALL(SetEndOfFile, 1) { return 1u; }
WIN32_STDCALL(GetFileType, 1) { return (a[0] >= 0xFFFFFFF4u) ? 2u : 1u; }
WIN32_STDCALL(GetStdHandle, 1) { return a[0]; }
WIN32_STDCALL(SetStdHandle, 2) { return 1u; }
WIN32_STDCALL(GetOverlappedResult, 4) {
    uint32_t ov = a[1], out_xfer = a[2];
    uint32_t xfer = (ov && mem::IsCommitted(ov + 8u)) ? R32(ov + 4u) : 0u;
    if (out_xfer && mem::IsCommitted(out_xfer)) W32(out_xfer, xfer);
    tl_last_err = 0;
    return 1u;
}
WIN32_STDCALL(GetFileAttributesA, 1) {
    std::string raw = ReadCString(a[0]);
    std::string host = ResolveWinPath(raw, false);
    std::error_code ec;
    if (!fs::exists(host, ec)) {
        LOGW("win32: GetFileAttributesA('%s') -> '%s' NOT FOUND", raw.c_str(), host.c_str());
        tl_last_err = 2u;
        return 0xFFFFFFFFu;
    }
    return fs::is_directory(host, ec) ? 0x10u : 0x80u;
}
WIN32_STDCALL(CreateDirectoryA, 2) {
    std::string host = ResolveWinPath(ReadCString(a[0]), true);
    std::error_code ec;
    fs::create_directories(host, ec);
    return 1u;
}
WIN32_STDCALL(DeleteFileA, 1) {
    std::string host = ResolveWinPath(ReadCString(a[0]), true);
    std::error_code ec;
    return fs::remove(host, ec) ? 1u : 0u;
}
WIN32_STDCALL(FindFirstFileA, 2) {
    std::string pat = ReadCString(a[0]);
    uint32_t fd_va = a[1];
    std::string host = ResolveWinPath(pat, false);
    std::error_code ec;
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Find;
    fs::path p(host);
    fs::path dir = p.parent_path();
    if (fs::is_directory(dir, ec)) {
        std::string mask = Lower(p.filename().string());
        for (auto& ent : fs::directory_iterator(dir, ec)) {
            std::string fn = Lower(ent.path().filename().string());
            if (mask == "*" || mask == "*.*" || fn == mask ||
                (mask.size() > 1 && mask[0] == '*' && fn.size() >= mask.size() - 1 &&
                 fn.compare(fn.size() - (mask.size() - 1), mask.size() - 1, mask.substr(1)) == 0)) {
                h->find_list.push_back(ent);
            }
        }
    }
    if (h->find_list.empty()) { tl_last_err = 2u; return 0xFFFFFFFFu; }
    auto& e0 = h->find_list[0];
    std::memset(HostPtr(fd_va), 0, 320);
    W32(fd_va + 0, e0.is_directory(ec) ? 0x10u : 0x80u);
    auto fsz = e0.is_regular_file(ec) ? e0.file_size(ec) : 0ull;
    W32(fd_va + 28, uint32_t(fsz >> 32));
    W32(fd_va + 32, uint32_t(fsz & 0xFFFFFFFFu));
    std::string nm = e0.path().filename().string();
    std::strncpy(static_cast<char*>(HostPtr(fd_va + 44)), nm.c_str(), 259);
    h->find_idx = 1;
    return AllocHandle(h);
}
WIN32_STDCALL(FindNextFileA, 2) {
    auto h = LookupHandle(a[0]);
    if (!h || h->find_idx >= h->find_list.size()) { tl_last_err = 18u; return 0u; }
    auto& e = h->find_list[h->find_idx++];
    uint32_t fd_va = a[1];
    std::error_code ec;
    std::memset(HostPtr(fd_va), 0, 320);
    W32(fd_va + 0, e.is_directory(ec) ? 0x10u : 0x80u);
    auto fsz = e.is_regular_file(ec) ? e.file_size(ec) : 0ull;
    W32(fd_va + 28, uint32_t(fsz >> 32));
    W32(fd_va + 32, uint32_t(fsz & 0xFFFFFFFFu));
    std::string nm = e.path().filename().string();
    std::strncpy(static_cast<char*>(HostPtr(fd_va + 44)), nm.c_str(), 259);
    return 1u;
}
WIN32_STDCALL(FindClose, 1) { return impl_CloseHandle(ctx, a); }

WIN32_STDCALL(CreateFileMappingA, 6) {
    auto fh = LookupHandle(a[0]);
    auto h = std::make_shared<WinHandle>();
    h->kind = HandleKind::Mapping;
    h->path = fh ? fh->path : "";
    h->map_size = a[4];
    if (!h->map_size && fh && fh->fp) {
        long cur = std::ftell(fh->fp);
        std::fseek(fh->fp, 0, SEEK_END);
        h->map_size = uint32_t(std::ftell(fh->fp));
        std::fseek(fh->fp, cur, SEEK_SET);
    }
    return AllocHandle(h);
}
WIN32_STDCALL(MapViewOfFile, 5) {
    auto h = LookupHandle(a[0]);
    if (!h) return 0u;
    uint32_t sz = a[4] ? a[4] : h->map_size;
    if (!sz) sz = 0x1000u;
    uint32_t va = mem::AllocSystem(sz);
    if (!va) return 0u;
    if (!h->path.empty()) {
        if (FILE* fp = std::fopen(h->path.c_str(), "rb")) {
            std::fseek(fp, long(a[3]), SEEK_SET);
            std::fread(HostPtr(va), 1, sz, fp);
            std::fclose(fp);
        }
    }
    return va;
}
WIN32_STDCALL(UnmapViewOfFile, 1) {
    if (a[0]) mem::FreeSystem(a[0]);
    return 1u;
}

// =============================================================================
// Time, Version, System, Locale, Process, Module, Strings
// =============================================================================
static const auto g_boot_tp = std::chrono::steady_clock::now();

WIN32_STDCALL(GetTickCount, 0) {
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_boot_tp).count();
    return uint32_t(ms + 1000);
}
WIN32_STDCALL(QueryPerformanceFrequency, 1) {
    if (a[0] && mem::IsCommitted(a[0])) W64(a[0], 1000000000ull);
    return 1u;
}
WIN32_STDCALL(QueryPerformanceCounter, 1) {
    auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - g_boot_tp).count();
    if (a[0] && mem::IsCommitted(a[0])) W64(a[0], uint64_t(ns));
    return 1u;
}
WIN32_STDCALL(GetSystemTimeAsFileTime, 1) {
    uint64_t ft = uint64_t(kernel::Now100ns());
    if (a[0] && mem::IsCommitted(a[0])) { W32(a[0], uint32_t(ft)); W32(a[0] + 4, uint32_t(ft >> 32)); }
    return 0;
}
WIN32_STDCALL(GetLocalTime, 1) {
    if (a[0] && mem::IsCommitted(a[0])) {
        std::time_t t = std::time(nullptr);
        std::tm tm{};
        localtime_r(&t, &tm);
        W16(a[0] + 0, uint16_t(tm.tm_year + 1900));
        W16(a[0] + 2, uint16_t(tm.tm_mon + 1));
        W16(a[0] + 4, uint16_t(tm.tm_wday));
        W16(a[0] + 6, uint16_t(tm.tm_mday));
        W16(a[0] + 8, uint16_t(tm.tm_hour));
        W16(a[0] + 10, uint16_t(tm.tm_min));
        W16(a[0] + 12, uint16_t(tm.tm_sec));
        W16(a[0] + 14, 0);
    }
    return 0;
}
WIN32_STDCALL(FileTimeToLocalFileTime, 2) {
    if (a[0] && a[1]) W64(a[1], R64(a[0]));
    return 1u;
}
WIN32_STDCALL(FileTimeToSystemTime, 2) {
    if (a[1]) {
        std::memset(HostPtr(a[1]), 0, 16);
        W16(a[1] + 0, 2003); W16(a[1] + 2, 11); W16(a[1] + 6, 1);
    }
    return 1u;
}
WIN32_STDCALL(GetTimeZoneInformation, 1) {
    if (a[0]) std::memset(HostPtr(a[0]), 0, 172);
    return 0u;
}
WIN32_STDCALL(GetVersionExA, 1) {
    if (a[0]) {
        W32(a[0] + 4, 5u);   // Windows XP (5.1)
        W32(a[0] + 8, 1u);
        W32(a[0] + 12, 2600u);
        W32(a[0] + 16, 2u);  // VER_PLATFORM_WIN32_NT
    }
    return 1u;
}
WIN32_STDCALL(GetSystemInfo, 1) {
    if (a[0]) {
        std::memset(HostPtr(a[0]), 0, 36);
        W32(a[0] + 4, 4096u);
        W32(a[0] + 8, 0x00010000u);
        W32(a[0] + 12, 0x7FFEFFFFu);
        W32(a[0] + 16, 1u);
        W32(a[0] + 20, 1u);
        W32(a[0] + 24, 586u);
        W32(a[0] + 28, 65536u);
    }
    return 0;
}
WIN32_STDCALL(GetStartupInfoA, 1) {
    if (a[0]) { std::memset(HostPtr(a[0]), 0, 68); W32(a[0], 68u); }
    return 0;
}
WIN32_STDCALL(GetCommandLineA, 0) {
    static uint32_t va = 0;
    if (!va) {
        const char* s = "\"C:\\Silent Hill 3\\sh3.exe\"";
        va = mem::AllocSystem(64u);
        std::strcpy(static_cast<char*>(HostPtr(va)), s);
    }
    return va;
}
WIN32_STDCALL(GetEnvironmentStrings, 0) {
    static uint32_t va = 0;
    if (!va) { va = mem::AllocSystem(16u); W32(va, 0); }
    return va;
}
WIN32_STDCALL(GetEnvironmentStringsW, 0) { return impl_GetEnvironmentStrings(ctx, a); }
WIN32_STDCALL(FreeEnvironmentStringsA, 1) { return 1u; }
WIN32_STDCALL(FreeEnvironmentStringsW, 1) { return 1u; }
WIN32_STDCALL(SetEnvironmentVariableA, 2) { return 1u; }
WIN32_STDCALL(SetHandleCount, 1) { return a[0]; }
WIN32_STDCALL(SetConsoleCtrlHandler, 2) { return 1u; }
WIN32_STDCALL(SetErrorMode, 1) { return 0u; }
WIN32_STDCALL(SetUnhandledExceptionFilter, 1) { return 0u; }
WIN32_STDCALL(UnhandledExceptionFilter, 1) { return 1u; }
WIN32_STDCALL(RaiseException, 4) { LOGW("win32: RaiseException code=%08X", a[0]); return 0; }
WIN32_STDCALL(RtlUnwind, 4) { return 0; }
WIN32_STDCALL(ExitProcess, 1) { kernel::Shutdown(int(a[0])); }
WIN32_STDCALL(TerminateProcess, 2) { kernel::Shutdown(int(a[1])); }
WIN32_STDCALL(FatalAppExitA, 2) { LOGE("win32: FatalAppExitA: %s", ReadCString(a[1]).c_str()); kernel::Shutdown(1); }
WIN32_STDCALL(OutputDebugStringA, 1) { LOGI("sh3: %s", ReadCString(a[0]).c_str()); return 0; }

WIN32_STDCALL(GetModuleHandleA, 1) { return a[0] ? g_pe_base : g_pe_base; }
WIN32_STDCALL(LoadLibraryA, 1) {
    LOGI("win32: LoadLibraryA('%s')", ReadCString(a[0]).c_str());
    return 0x10000000u;
}
WIN32_STDCALL(FreeLibrary, 1) { return 1u; }
WIN32_STDCALL(GetProcAddress, 2) {
    std::string fn = ReadCString(a[1]);
    LOGI("win32: GetProcAddress('%s')", fn.c_str());
    for (auto& [k, v] : g_imports) {
        if (k.sym == fn) return dispatch::HostThunk(v);
    }
    return 0u;
}
WIN32_STDCALL(GetModuleFileNameA, 3) {
    const char* s = "C:\\Silent Hill 3\\sh3.exe";
    uint32_t n = std::min<uint32_t>(a[2] ? a[2] - 1 : 0, uint32_t(std::strlen(s)));
    if (a[1] && n) { std::memcpy(HostPtr(a[1]), s, n); static_cast<char*>(HostPtr(a[1]))[n] = 0; }
    return n;
}
WIN32_STDCALL(GetCurrentDirectoryA, 2) {
    uint32_t n = std::min<uint32_t>(a[0] ? a[0] - 1 : 0, uint32_t(g_cur_dir.size()));
    if (a[1] && n) { std::memcpy(HostPtr(a[1]), g_cur_dir.c_str(), n); static_cast<char*>(HostPtr(a[1]))[n] = 0; }
    return n;
}
WIN32_STDCALL(SetCurrentDirectoryA, 1) {
    g_cur_dir = ReadCString(a[0]);
    return 1u;
}
WIN32_STDCALL(GetFullPathNameA, 4) {
    std::string s = ReadCString(a[0]);
    uint32_t n = std::min<uint32_t>(a[1] ? a[1] - 1 : 0, uint32_t(s.size()));
    if (a[2] && n) { std::memcpy(HostPtr(a[2]), s.c_str(), n); static_cast<char*>(HostPtr(a[2]))[n] = 0; }
    if (a[3] && mem::IsCommitted(a[3])) W32(a[3], a[2]);
    return n;
}
WIN32_STDCALL(GetDriveTypeA, 1) {
    std::string d = Lower(ReadCString(a[0]));
    if (!d.empty() && d[0] == 'd') return 5u;  // DRIVE_CDROM
    return 3u;                                 // DRIVE_FIXED
}
WIN32_STDCALL(GetLogicalDrives, 0) { return (1u << 2) | (1u << 3); }  // C: and D:
WIN32_STDCALL(GetVolumeInformationA, 8) {
    if (a[1] && a[2] > 8) std::strcpy(static_cast<char*>(HostPtr(a[1])), "SH3_DVD");
    if (a[3]) W32(a[3], 0x53483301u);
    if (a[4]) W32(a[4], 255u);
    if (a[5]) W32(a[5], 0u);
    if (a[6] && a[7] > 4) std::strcpy(static_cast<char*>(HostPtr(a[6])), "UDF");
    return 1u;
}

WIN32_STDCALL(GetACP, 0) { return 1252u; }
WIN32_STDCALL(GetOEMCP, 0) { return 437u; }
WIN32_STDCALL(IsValidCodePage, 1) { return 1u; }
WIN32_STDCALL(IsValidLocale, 2) { return 1u; }
WIN32_STDCALL(GetThreadLocale, 0) { return 0x0409u; }
WIN32_STDCALL(GetUserDefaultLCID, 0) { return 0x0409u; }
WIN32_STDCALL(GetUserDefaultLangID, 0) { return 0x0409u; }
WIN32_STDCALL(GetCPInfo, 2) {
    if (a[1]) { std::memset(HostPtr(a[1]), 0, 20); W32(a[1], 1u); static_cast<uint8_t*>(HostPtr(a[1]))[4] = '?'; }
    return 1u;
}
WIN32_STDCALL(GetLocaleInfoA, 4) {
    const char* s = "ENU";
    if (a[2] && a[3] > 3) std::strcpy(static_cast<char*>(HostPtr(a[2])), s);
    return 4u;
}
WIN32_STDCALL(GetLocaleInfoW, 4) {
    if (a[2] && a[3] >= 4) { W16(a[2], 'E'); W16(a[2] + 2, 'N'); W16(a[2] + 4, 'U'); W16(a[2] + 6, 0); }
    return 4u;
}
WIN32_STDCALL(EnumSystemLocalesA, 2) { return 1u; }
WIN32_STDCALL(GetDateFormatA, 6) {
    const char* s = "11/01/2003";
    if (a[4] && a[5] > 10) std::strcpy(static_cast<char*>(HostPtr(a[4])), s);
    return 11u;
}
WIN32_STDCALL(GetTimeFormatA, 6) {
    const char* s = "12:00:00";
    if (a[4] && a[5] > 8) std::strcpy(static_cast<char*>(HostPtr(a[4])), s);
    return 9u;
}
WIN32_STDCALL(MultiByteToWideChar, 6) {
    const char* src = static_cast<const char*>(HostPtr(a[2]));
    int slen = int(a[3]);
    if (slen < 0) slen = int(std::strlen(src)) + 1;
    if (a[5] == 0) return uint32_t(slen);
    int n = std::min(slen, int(a[5]));
    for (int i = 0; i < n; ++i) W16(a[4] + uint32_t(i * 2), uint8_t(src[i]));
    return uint32_t(n);
}
WIN32_STDCALL(WideCharToMultiByte, 8) {
    int slen = int(a[3]);
    if (slen < 0) {
        slen = 0;
        while (R16(a[2] + uint32_t(slen * 2)) != 0) ++slen;
        ++slen;
    }
    if (a[5] == 0) return uint32_t(slen);
    int n = std::min(slen, int(a[5]));
    char* dst = static_cast<char*>(HostPtr(a[4]));
    for (int i = 0; i < n; ++i) dst[i] = char(R16(a[2] + uint32_t(i * 2)) & 0x7Fu);
    return uint32_t(n);
}
WIN32_STDCALL(LCMapStringA, 6) {
    int n = int(a[3]);
    if (n < 0) n = int(std::strlen(static_cast<const char*>(HostPtr(a[2])))) + 1;
    if (a[5] == 0) return uint32_t(n);
    int m = std::min(n, int(a[5]));
    const char* src = static_cast<const char*>(HostPtr(a[2]));
    char* dst = static_cast<char*>(HostPtr(a[4]));
    for (int i = 0; i < m; ++i) {
        char c = src[i];
        if (a[1] & 0x100u) c = char(std::tolower(uint8_t(c)));
        else if (a[1] & 0x200u) c = char(std::toupper(uint8_t(c)));
        dst[i] = c;
    }
    return uint32_t(m);
}
WIN32_STDCALL(LCMapStringW, 6) {
    int n = int(a[3]);
    if (n < 0) { n = 0; while (R16(a[2] + uint32_t(n * 2))) ++n; ++n; }
    if (a[5] == 0) return uint32_t(n);
    int m = std::min(n, int(a[5]));
    for (int i = 0; i < m; ++i) W16(a[4] + uint32_t(i * 2), R16(a[2] + uint32_t(i * 2)));
    return uint32_t(m);
}
WIN32_STDCALL(GetStringTypeA, 5) {
    int n = int(a[3]);
    if (n < 0) n = int(std::strlen(static_cast<const char*>(HostPtr(a[2]))));
    const char* s = static_cast<const char*>(HostPtr(a[2]));
    for (int i = 0; i < n; ++i) {
        uint16_t t = 0;
        unsigned char c = uint8_t(s[i]);
        if (std::isupper(c)) t |= 0x0001u | 0x0100u;
        if (std::islower(c)) t |= 0x0002u | 0x0100u;
        if (std::isdigit(c)) t |= 0x0004u;
        if (std::isspace(c)) t |= 0x0008u;
        if (std::ispunct(c)) t |= 0x0010u;
        if (std::iscntrl(c)) t |= 0x0020u;
        if (std::isxdigit(c)) t |= 0x0080u;
        W16(a[4] + uint32_t(i * 2), t);
    }
    return 1u;
}
WIN32_STDCALL(GetStringTypeW, 4) {
    int n = int(a[2]);
    if (n < 0) { n = 0; while (R16(a[1] + uint32_t(n * 2))) ++n; }
    for (int i = 0; i < n; ++i) {
        uint16_t c = R16(a[1] + uint32_t(i * 2));
        uint16_t t = 0;
        if (c < 128) {
            if (std::isupper(c)) t |= 0x0001u | 0x0100u;
            if (std::islower(c)) t |= 0x0002u | 0x0100u;
            if (std::isdigit(c)) t |= 0x0004u;
            if (std::isspace(c)) t |= 0x0008u;
            if (std::ispunct(c)) t |= 0x0010u;
            if (std::iscntrl(c)) t |= 0x0020u;
        }
        W16(a[3] + uint32_t(i * 2), t);
    }
    return 1u;
}
WIN32_STDCALL(CompareStringA, 6) {
    std::string s1 = ReadCString(a[2]);
    std::string s2 = ReadCString(a[4]);
    int c = (a[1] & 1u) ? Lower(s1).compare(Lower(s2)) : s1.compare(s2);
    return c < 0 ? 1u : (c > 0 ? 3u : 2u);
}
WIN32_STDCALL(CompareStringW, 6) { return 2u; }
WIN32_STDCALL(lstrlenA, 1) { return a[0] ? uint32_t(std::strlen(static_cast<const char*>(HostPtr(a[0])))) : 0u; }
WIN32_STDCALL(MulDiv, 3) {
    int64_t denom = int32_t(a[2]);
    if (!denom) return 0xFFFFFFFFu;
    return uint32_t(int32_t((int64_t(int32_t(a[0])) * int64_t(int32_t(a[1]))) / denom));
}
WIN32_STDCALL(FindResourceA, 3) { return 0u; }
WIN32_STDCALL(FindResourceW, 3) { return 0u; }
WIN32_STDCALL(LoadResource, 2) { return 0u; }
WIN32_STDCALL(LockResource, 1) { return 0u; }
WIN32_STDCALL(SizeofResource, 2) { return 0u; }

// =============================================================================
// ADVAPI32 (Registry: supply SH3 install path & language), IMM32, GDI32, OLE32, WINMM
// =============================================================================
WIN32_STDCALL(RegOpenKeyExA, 5) {
    if (a[4] && mem::IsCommitted(a[4])) W32(a[4], 0x9001u);
    return 0u;  // ERROR_SUCCESS
}
WIN32_STDCALL(RegOpenKeyA, 3) {
    if (a[2] && mem::IsCommitted(a[2])) W32(a[2], 0x9001u);
    return 0u;
}
WIN32_STDCALL(RegCloseKey, 1) { return 0u; }
WIN32_STDCALL(RegQueryValueExA, 6) {
    std::string val = Lower(ReadCString(a[1]));
    uint32_t type_out = a[3], data_out = a[4], sz_out = a[5];
    // SH3 concatenates "data/pic/konami.bmp", "data/movie/op.000", "data/sound/sd.afs"
    // directly onto reg["data"] / reg["movie"] / reg["sound"]!
    if (val == "installpath" || val == "data" || val == "movie" || val == "sound" || val == "save") {
        std::string str = (val == "save") ? "C:\\Silent Hill 3\\savedata\\"
                                          : "C:\\Silent Hill 3\\";
        if (type_out) W32(type_out, 1u);  // REG_SZ
        if (data_out && sz_out && R32(sz_out) > str.size()) {
            std::strcpy(static_cast<char*>(HostPtr(data_out)), str.c_str());
        }
        if (sz_out) W32(sz_out, uint32_t(str.size() + 1));
        return 0u;
    }
    return 2u;  // ERROR_FILE_NOT_FOUND
}

WIN32_STDCALL(ImmGetContext, 1) { return 0u; }
WIN32_STDCALL(ImmAssociateContext, 2) { return 0u; }

WIN32_STDCALL(CreateCompatibleDC, 1) { return 0x8001u; }
WIN32_STDCALL(DeleteDC, 1) { return 1u; }
WIN32_STDCALL(DeleteObject, 1) { return 1u; }
WIN32_STDCALL(SelectObject, 2) { return 0x8002u; }
WIN32_STDCALL(GetStockObject, 1) { return 0x8003u; }
WIN32_STDCALL(SetBkMode, 2) { return 1u; }
WIN32_STDCALL(SetBkColor, 2) { return 0u; }
WIN32_STDCALL(SetTextColor, 2) { return 0xFFFFFFu; }
WIN32_STDCALL(CreateFontIndirectA, 1) { return 0x8004u; }
WIN32_STDCALL(GetObjectA, 3) { return 0u; }
WIN32_STDCALL(CreateDIBSection, 6) {
    uint32_t bmi = a[1], ppv = a[3];
    int32_t w = bmi ? int32_t(R32(bmi + 4)) : 64;
    int32_t h = bmi ? std::abs(int32_t(R32(bmi + 8))) : 64;
    uint32_t px = mem::AllocSystem(uint32_t(std::max(1, w) * std::max(1, h) * 4));
    if (ppv && mem::IsCommitted(ppv)) W32(ppv, px);
    return 0x8005u;
}

WIN32_STDCALL(CoInitialize, 1) { return 0u; }
WIN32_STDCALL(CoUninitialize, 0) { return 0u; }
WIN32_STDCALL(CoFreeUnusedLibraries, 0) { return 0u; }
WIN32_STDCALL(CoTaskMemAlloc, 1) { return WinHeapAlloc(0x08u, a[0]); }
WIN32_STDCALL(CoTaskMemFree, 1) { WinHeapFree(a[0]); return 0u; }
WIN32_STDCALL(CoCreateInstance, 5) {
    // DirectShow FMV filter graph etc. — return E_NOINTERFACE cleanly so game skips unimplemented DirectShow
    if (a[4] && mem::IsCommitted(a[4])) W32(a[4], 0u);
    return 0x80004002u;  // E_NOINTERFACE
}
WIN32_STDCALL(SysFreeString, 1) { if (a[0]) WinHeapFree(a[0]); return 0; }
WIN32_STDCALL(SysAllocString, 1) { return WinHeapAlloc(0x08u, 64u); }

// WINMM
WIN32_STDCALL(timeGetTime, 0) { return impl_GetTickCount(ctx, a); }
WIN32_STDCALL(timeBeginPeriod, 1) { return 0u; }
WIN32_STDCALL(timeEndPeriod, 1) { return 0u; }
WIN32_STDCALL(timeSetEvent, 5) { return 1u; }
WIN32_STDCALL(timeKillEvent, 1) { return 0u; }
WIN32_STDCALL(mmioOpenA, 3) {
    std::string host = ResolveWinPath(ReadCString(a[0]), false);
    FILE* fp = std::fopen(host.c_str(), "rb");
    if (!fp) return 0u;
    std::fseek(fp, 0, SEEK_END);
    uint32_t sz = uint32_t(std::ftell(fp));
    std::fseek(fp, 0, SEEK_SET);
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    uint32_t id = g_next_mmio++;
    g_mmio[id] = {fp, sz};
    return id;
}
WIN32_STDCALL(mmioClose, 2) {
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    auto it = g_mmio.find(a[0]);
    if (it != g_mmio.end()) {
        if (it->second.fp) std::fclose(it->second.fp);
        g_mmio.erase(it);
    }
    return 0u;
}
WIN32_STDCALL(mmioRead, 3) {
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    auto it = g_mmio.find(a[0]);
    if (it == g_mmio.end() || !it->second.fp) return 0xFFFFFFFFu;
    return uint32_t(std::fread(HostPtr(a[1]), 1, a[2], it->second.fp));
}
WIN32_STDCALL(mmioWrite, 3) { return a[2]; }
WIN32_STDCALL(mmioSeek, 3) {
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    auto it = g_mmio.find(a[0]);
    if (it == g_mmio.end() || !it->second.fp) return 0xFFFFFFFFu;
    int w = (a[2] == 1u) ? SEEK_CUR : (a[2] == 2u ? SEEK_END : SEEK_SET);
    std::fseek(it->second.fp, int32_t(a[1]), w);
    return uint32_t(std::ftell(it->second.fp));
}
WIN32_STDCALL(mmioDescend, 4) {
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    auto it = g_mmio.find(a[0]);
    if (it == g_mmio.end() || !it->second.fp) return 265u;
    FILE* fp = it->second.fp;
    uint32_t ck = a[1], flags = a[3];
    uint32_t want_id = R32(ck + 0);
    uint32_t want_fcc = R32(ck + 8);
    while (!std::feof(fp)) {
        uint32_t hdr[2] = {};
        if (std::fread(hdr, 4, 2, fp) != 2) break;
        long data_off = std::ftell(fp);
        uint32_t fcc = 0;
        if (hdr[0] == 0x46464952u || hdr[0] == 0x5453494Cu) {  // RIFF / LIST
            std::fread(&fcc, 4, 1, fp);
        }
        bool match = ((flags & 0x10u) && hdr[0] == want_id) ||
                     ((flags & 0x20u) && hdr[0] == 0x46464952u && (!want_fcc || fcc == want_fcc)) ||
                     ((flags & 0x40u) && hdr[0] == 0x5453494Cu && (!want_fcc || fcc == want_fcc)) ||
                     (flags == 0);
        if (match) {
            W32(ck + 0, hdr[0]);
            W32(ck + 4, hdr[1]);
            W32(ck + 8, fcc);
            W32(ck + 12, uint32_t(data_off));
            W32(ck + 16, 0u);
            return 0u;
        }
        std::fseek(fp, data_off + long((hdr[1] + 1u) & ~1u), SEEK_SET);
    }
    return 265u;  // MMIOERR_CHUNKNOTFOUND
}
WIN32_STDCALL(mmioAscend, 3) {
    std::lock_guard<std::mutex> lk(g_mmio_lock);
    auto it = g_mmio.find(a[0]);
    if (it == g_mmio.end() || !it->second.fp) return 0u;
    uint32_t ck = a[1];
    uint32_t end = R32(ck + 12) + ((R32(ck + 4) + 1u) & ~1u);
    std::fseek(it->second.fp, long(end), SEEK_SET);
    return 0u;
}
WIN32_STDCALL(mmioGetInfo, 3) { if (a[1]) std::memset(HostPtr(a[1]), 0, 72); return 0u; }
WIN32_STDCALL(mmioSetInfo, 3) { return 0u; }
WIN32_STDCALL(mmioAdvance, 3) { return 0u; }
WIN32_STDCALL(mmioCreateChunk, 3) { return 0u; }

void RegisterKernelImports() {
#define REG_K(fn) RegisterImport("kernel32.dll", #fn, thunk_##fn)
    REG_K(GetLastError); REG_K(SetLastError);
    REG_K(GetCurrentProcess); REG_K(GetCurrentProcessId);
    REG_K(GetCurrentThread); REG_K(GetCurrentThreadId);
    REG_K(GetProcessHeap); REG_K(HeapCreate); REG_K(HeapDestroy);
    REG_K(HeapAlloc); REG_K(HeapReAlloc); REG_K(HeapFree); REG_K(HeapSize);
    REG_K(VirtualAlloc); REG_K(VirtualFree); REG_K(VirtualProtect); REG_K(VirtualQuery);
    REG_K(IsBadReadPtr); REG_K(IsBadWritePtr); REG_K(IsBadCodePtr); REG_K(IsProcessorFeaturePresent);
    REG_K(InitializeCriticalSection); REG_K(DeleteCriticalSection);
    REG_K(EnterCriticalSection); REG_K(LeaveCriticalSection);
    REG_K(InterlockedIncrement); REG_K(InterlockedDecrement); REG_K(InterlockedExchange);
    REG_K(InterlockedExchangeAdd); REG_K(InterlockedCompareExchange);
    REG_K(TlsAlloc); REG_K(TlsFree); REG_K(TlsGetValue); REG_K(TlsSetValue);
    REG_K(CreateEventA); REG_K(SetEvent); REG_K(ResetEvent); REG_K(PulseEvent);
    REG_K(CreateMutexA); REG_K(ReleaseMutex);
    REG_K(CreateSemaphoreA); REG_K(ReleaseSemaphore);
    REG_K(WaitForSingleObject); REG_K(WaitForMultipleObjects);
    REG_K(CreateThread); REG_K(ResumeThread); REG_K(SuspendThread); REG_K(ExitThread);
    REG_K(Sleep); REG_K(SetThreadPriority); REG_K(GetThreadPriority); REG_K(SetPriorityClass);
    REG_K(SetThreadAffinityMask); REG_K(SetThreadPriorityBoost);
    REG_K(CloseHandle); REG_K(DuplicateHandle);
    REG_K(CreateFileA); REG_K(CreateFileW); REG_K(ReadFile); REG_K(WriteFile);
    REG_K(SetFilePointer); REG_K(GetFileSize); REG_K(FlushFileBuffers); REG_K(SetEndOfFile);
    REG_K(GetFileType); REG_K(GetStdHandle); REG_K(SetStdHandle); REG_K(GetOverlappedResult);
    REG_K(GetFileAttributesA); REG_K(CreateDirectoryA); REG_K(DeleteFileA);
    REG_K(FindFirstFileA); REG_K(FindNextFileA); REG_K(FindClose);
    REG_K(CreateFileMappingA); REG_K(MapViewOfFile); REG_K(UnmapViewOfFile);
    REG_K(GetTickCount); REG_K(QueryPerformanceFrequency); REG_K(QueryPerformanceCounter);
    REG_K(GetSystemTimeAsFileTime); REG_K(GetLocalTime);
    REG_K(FileTimeToLocalFileTime); REG_K(FileTimeToSystemTime); REG_K(GetTimeZoneInformation);
    REG_K(GetVersionExA); REG_K(GetSystemInfo); REG_K(GetStartupInfoA); REG_K(GetCommandLineA);
    REG_K(GetEnvironmentStrings); REG_K(GetEnvironmentStringsW);
    REG_K(FreeEnvironmentStringsA); REG_K(FreeEnvironmentStringsW);
    REG_K(SetEnvironmentVariableA); REG_K(SetHandleCount); REG_K(SetConsoleCtrlHandler);
    REG_K(SetErrorMode); REG_K(SetUnhandledExceptionFilter); REG_K(UnhandledExceptionFilter);
    REG_K(RaiseException); REG_K(RtlUnwind); REG_K(ExitProcess); REG_K(TerminateProcess);
    REG_K(FatalAppExitA); REG_K(OutputDebugStringA);
    REG_K(GetModuleHandleA); REG_K(LoadLibraryA); REG_K(FreeLibrary); REG_K(GetProcAddress);
    REG_K(GetModuleFileNameA); REG_K(GetCurrentDirectoryA); REG_K(SetCurrentDirectoryA);
    REG_K(GetFullPathNameA); REG_K(GetDriveTypeA); REG_K(GetLogicalDrives); REG_K(GetVolumeInformationA);
    REG_K(GetACP); REG_K(GetOEMCP); REG_K(IsValidCodePage); REG_K(IsValidLocale);
    REG_K(GetThreadLocale); REG_K(GetUserDefaultLCID); REG_K(GetUserDefaultLangID);
    REG_K(GetCPInfo); REG_K(GetLocaleInfoA); REG_K(GetLocaleInfoW); REG_K(EnumSystemLocalesA);
    REG_K(GetDateFormatA); REG_K(GetTimeFormatA);
    REG_K(MultiByteToWideChar); REG_K(WideCharToMultiByte);
    REG_K(LCMapStringA); REG_K(LCMapStringW); REG_K(GetStringTypeA); REG_K(GetStringTypeW);
    REG_K(CompareStringA); REG_K(CompareStringW); REG_K(lstrlenA); REG_K(MulDiv);
    REG_K(FindResourceA); REG_K(FindResourceW); REG_K(LoadResource); REG_K(LockResource); REG_K(SizeofResource);
#undef REG_K

    RegisterImport("advapi32.dll", "RegOpenKeyExA", thunk_RegOpenKeyExA);
    RegisterImport("advapi32.dll", "RegOpenKeyA", thunk_RegOpenKeyA);
    RegisterImport("advapi32.dll", "RegCloseKey", thunk_RegCloseKey);
    RegisterImport("advapi32.dll", "RegQueryValueExA", thunk_RegQueryValueExA);

    RegisterImport("imm32.dll", "ImmGetContext", thunk_ImmGetContext);
    RegisterImport("imm32.dll", "ImmAssociateContext", thunk_ImmAssociateContext);

    RegisterImport("gdi32.dll", "CreateCompatibleDC", thunk_CreateCompatibleDC);
    RegisterImport("gdi32.dll", "DeleteDC", thunk_DeleteDC);
    RegisterImport("gdi32.dll", "DeleteObject", thunk_DeleteObject);
    RegisterImport("gdi32.dll", "SelectObject", thunk_SelectObject);
    RegisterImport("gdi32.dll", "GetStockObject", thunk_GetStockObject);
    RegisterImport("gdi32.dll", "SetBkMode", thunk_SetBkMode);
    RegisterImport("gdi32.dll", "SetBkColor", thunk_SetBkColor);
    RegisterImport("gdi32.dll", "SetTextColor", thunk_SetTextColor);
    RegisterImport("gdi32.dll", "CreateFontIndirectA", thunk_CreateFontIndirectA);
    RegisterImport("gdi32.dll", "GetObjectA", thunk_GetObjectA);
    RegisterImport("gdi32.dll", "CreateDIBSection", thunk_CreateDIBSection);

    RegisterImport("ole32.dll", "CoInitialize", thunk_CoInitialize);
    RegisterImport("ole32.dll", "CoUninitialize", thunk_CoUninitialize);
    RegisterImport("ole32.dll", "CoFreeUnusedLibraries", thunk_CoFreeUnusedLibraries);
    RegisterImport("ole32.dll", "CoTaskMemAlloc", thunk_CoTaskMemAlloc);
    RegisterImport("ole32.dll", "CoTaskMemFree", thunk_CoTaskMemFree);
    RegisterImport("ole32.dll", "CoCreateInstance", thunk_CoCreateInstance);
    RegisterImportOrdinal("oleaut32.dll", 2, thunk_SysAllocString);
    RegisterImportOrdinal("oleaut32.dll", 6, thunk_SysFreeString);

    RegisterImport("winmm.dll", "timeGetTime", thunk_timeGetTime);
    RegisterImport("winmm.dll", "timeBeginPeriod", thunk_timeBeginPeriod);
    RegisterImport("winmm.dll", "timeEndPeriod", thunk_timeEndPeriod);
    RegisterImport("winmm.dll", "timeSetEvent", thunk_timeSetEvent);
    RegisterImport("winmm.dll", "timeKillEvent", thunk_timeKillEvent);
    RegisterImport("winmm.dll", "mmioOpenA", thunk_mmioOpenA);
    RegisterImport("winmm.dll", "mmioClose", thunk_mmioClose);
    RegisterImport("winmm.dll", "mmioRead", thunk_mmioRead);
    RegisterImport("winmm.dll", "mmioWrite", thunk_mmioWrite);
    RegisterImport("winmm.dll", "mmioSeek", thunk_mmioSeek);
    RegisterImport("winmm.dll", "mmioDescend", thunk_mmioDescend);
    RegisterImport("winmm.dll", "mmioAscend", thunk_mmioAscend);
    RegisterImport("winmm.dll", "mmioGetInfo", thunk_mmioGetInfo);
    RegisterImport("winmm.dll", "mmioSetInfo", thunk_mmioSetInfo);
    RegisterImport("winmm.dll", "mmioAdvance", thunk_mmioAdvance);
    RegisterImport("winmm.dll", "mmioCreateChunk", thunk_mmioCreateChunk);
}

void ResolvePeImports(const xbe::Image& img, const std::string& game_dir, const std::string& data_dir) {
    g_game_dir = game_dir;
    g_save_dir = data_dir;
    g_pe_base = img.base;
    {
        std::error_code ec;
        fs::create_directories(fs::path(g_save_dir) / "savedata", ec);
    }

    RegisterKernelImports();
    RegisterUserImports();
    RegisterD3D8Imports();
    RegisterDSoundDInputImports();

    uint32_t resolved = 0, missing = 0;
    for (const auto& imp : img.pe_imports) {
        std::string sym = imp.name.empty() ? ("#" + std::to_string(imp.ordinal)) : imp.name;
        auto it = g_imports.find({Lower(imp.dll), sym});
        if (it != g_imports.end()) {
            W32(imp.iat_va, dispatch::HostThunk(it->second));
            ++resolved;
        } else {
            W32(imp.iat_va, dispatch::HostThunk(UnimplImportStub));
            LOGW("win32: MISSING import %s!%s (IAT %08X)", imp.dll.c_str(), sym.c_str(), imp.iat_va);
            ++missing;
        }
    }
    LOGI("win32: PE32 imports resolved (%u ok, %u missing) | game_dir=%s", resolved, missing, g_game_dir.c_str());
}

}  // namespace win32
