#include "memtracker.h"

#ifdef Q_OS_WIN

// PSAPI_VERSION 2 binds EnumProcessModules to kernel32's K32 export,
// avoiding a psapi link dependency (same pattern as session.cpp).
#define PSAPI_VERSION 2
#include <windows.h>
#include <psapi.h>

#include <atomic>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <algorithm>

namespace {

typedef void* (__cdecl* MallocFn)(size_t);
typedef void (__cdecl* FreeFn)(void*);
typedef void* (__cdecl* ReallocFn)(void*, size_t);
typedef void* (__cdecl* CallocFn)(size_t, size_t);
typedef USHORT (WINAPI* CaptureFn)(ULONG, ULONG, PVOID*, PULONG);

MallocFn realMalloc = nullptr;
FreeFn realFree = nullptr;
ReallocFn realRealloc = nullptr;
CallocFn realCalloc = nullptr;
CaptureFn captureStack = nullptr;

std::atomic<bool> armed{false};
// Reentrancy guard: the ledger's own containers allocate through the
// real CRT; while a hook is doing ledger work, nested allocations must
// pass through untracked or they recurse forever.
//
// This MUST use native Win32 TLS, not `thread_local`. On this mingw
// toolchain thread_local is emulated (emutls) and the first access on
// each thread calls malloc to allocate the TLS block — which re-enters
// the hook, which reads the guard, which allocates... unbounded
// recursion, stack overflow at startup (live 2026-08-28). TlsGetValue/
// TlsSetValue are pure TEB slot access and never allocate. The depth is
// stored inline in the slot value (int<->pointer), so no allocation.
DWORD depthTls = TLS_OUT_OF_INDEXES;

inline int hookDepthGet() {
    if (depthTls == TLS_OUT_OF_INDEXES) return 1; // fail safe: suppress
    return static_cast<int>(reinterpret_cast<intptr_t>(TlsGetValue(depthTls)));
}

inline void hookDepthSet(int value) {
    if (depthTls == TLS_OUT_OF_INDEXES) return;
    TlsSetValue(depthTls,
                reinterpret_cast<void*>(static_cast<intptr_t>(value)));
}

// 16 frames: 6 was too shallow — leaks inside Qt showed only Qt frames,
// with our own calling code cut off, so they could not be attributed
// (2026-08-28). Deep enough that a Qt-internal allocation still reaches
// the GrayDR frame that caused it.
constexpr int FrameCount = 16;

struct Site {
    void* frames[FrameCount] = {};
    std::atomic<long long> liveBytes{0};
    std::atomic<long long> liveCount{0};
};

struct Record {
    Site* site = nullptr;
    size_t size = 0;
};

struct Shard {
    CRITICAL_SECTION lock;
    std::unordered_map<void*, Record> records;
};

constexpr int ShardCount = 64;
Shard* shards = nullptr;

CRITICAL_SECTION siteLock;
std::unordered_map<unsigned long long, Site*>* sites = nullptr;
std::atomic<long long> untrackedFrees{0};

CRITICAL_SECTION moduleLock;
std::unordered_set<HMODULE>* patchedModules = nullptr;

inline Shard& shardFor(void* pointer) {
    const auto value = reinterpret_cast<uintptr_t>(pointer);
    return shards[(value >> 4) % ShardCount];
}

unsigned long long hashFrames(void* const* frames, int count) {
    unsigned long long hash = 1469598103934665603ULL;
    for (int index = 0; index < count; ++index) {
        hash ^= reinterpret_cast<unsigned long long>(frames[index]);
        hash *= 1099511628211ULL;
    }
    return hash;
}

void recordAllocation(void* pointer, size_t size) {
    void* frames[FrameCount] = {};
    // Skip 2: the capture call and our hook. The remaining frames are
    // the allocating code and its callers.
    const USHORT captured = captureStack
        ? captureStack(2, FrameCount, frames, nullptr) : 0;
    const unsigned long long key = hashFrames(frames, FrameCount);

    Site* site = nullptr;
    EnterCriticalSection(&siteLock);
    auto found = sites->find(key);
    if (found != sites->end()) {
        site = found->second;
    } else {
        site = new Site();
        for (int index = 0; index < captured && index < FrameCount; ++index)
            site->frames[index] = frames[index];
        sites->emplace(key, site);
    }
    LeaveCriticalSection(&siteLock);

    site->liveBytes.fetch_add(static_cast<long long>(size),
                              std::memory_order_relaxed);
    site->liveCount.fetch_add(1, std::memory_order_relaxed);

    Shard& shard = shardFor(pointer);
    EnterCriticalSection(&shard.lock);
    // Address reuse reconciliation (2026-09-01): if this address already
    // has a live record, its free went through a route the hooks did not
    // cover (a DLL loaded after arming, before the next rescan). Without
    // this decrement the stale record's site stays inflated FOREVER and
    // reads as a phantom ever-climbing leak - which is exactly how the
    // morning ledger manufactured "growing Qt image allocations".
    auto existing = shard.records.find(pointer);
    if (existing != shard.records.end()) {
        existing->second.site->liveBytes.fetch_sub(
            static_cast<long long>(existing->second.size),
            std::memory_order_relaxed);
        existing->second.site->liveCount.fetch_sub(
            1, std::memory_order_relaxed);
    }
    shard.records[pointer] = Record{site, size};
    LeaveCriticalSection(&shard.lock);
}

void recordFree(void* pointer) {
    Shard& shard = shardFor(pointer);
    EnterCriticalSection(&shard.lock);
    auto found = shard.records.find(pointer);
    if (found == shard.records.end()) {
        LeaveCriticalSection(&shard.lock);
        // Allocated before the hooks armed; not evidence of anything.
        untrackedFrees.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    Record record = found->second;
    shard.records.erase(found);
    LeaveCriticalSection(&shard.lock);
    record.site->liveBytes.fetch_sub(static_cast<long long>(record.size),
                                     std::memory_order_relaxed);
    record.site->liveCount.fetch_sub(1, std::memory_order_relaxed);
}

void* __cdecl hookMalloc(size_t size) {
    void* pointer = realMalloc(size);
    if (pointer && armed.load(std::memory_order_relaxed) && hookDepthGet() == 0) {
        hookDepthSet(hookDepthGet() + 1);
        recordAllocation(pointer, size);
        hookDepthSet(hookDepthGet() - 1);
    }
    return pointer;
}

void __cdecl hookFree(void* pointer) {
    if (pointer && armed.load(std::memory_order_relaxed) && hookDepthGet() == 0) {
        hookDepthSet(hookDepthGet() + 1);
        recordFree(pointer);
        hookDepthSet(hookDepthGet() - 1);
    }
    realFree(pointer);
}

void* __cdecl hookRealloc(void* pointer, size_t size) {
    void* result = realRealloc(pointer, size);
    if (armed.load(std::memory_order_relaxed) && hookDepthGet() == 0) {
        hookDepthSet(hookDepthGet() + 1);
        if (result != nullptr) {
            if (pointer != nullptr)
                recordFree(pointer);
            recordAllocation(result, size);
        }
        hookDepthSet(hookDepthGet() - 1);
    }
    return result;
}

void* __cdecl hookCalloc(size_t count, size_t size) {
    void* pointer = realCalloc(count, size);
    if (pointer && armed.load(std::memory_order_relaxed) && hookDepthGet() == 0) {
        hookDepthSet(hookDepthGet() + 1);
        recordAllocation(pointer, count * size);
        hookDepthSet(hookDepthGet() - 1);
    }
    return pointer;
}

bool crtModuleName(const char* name) {
    // msvcrt ONLY (mingw runtime + Qt 5.12 mingw DLLs). The real
    // malloc/free/realloc/calloc pointers are resolved from msvcrt, so
    // patching a module that imports the UCRT heap (ucrtbase /
    // api-ms-win-crt-heap-*) would route ucrt-allocated pointers into
    // msvcrt's free - cross-heap, undefined behavior (flagged
    // 2026-09-01). UCRT importers stay unpatched: less coverage,
    // never corruption.
    return _stricmp(name, "msvcrt.dll") == 0;
}

void patchModule(HMODULE module) {
    auto* base = reinterpret_cast<unsigned char*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return;
    const IMAGE_DATA_DIRECTORY importDirectory =
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (importDirectory.VirtualAddress == 0 || importDirectory.Size == 0)
        return;

    auto* descriptor = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(
        base + importDirectory.VirtualAddress);
    for (; descriptor->Name != 0; ++descriptor) {
        const char* dllName =
            reinterpret_cast<const char*>(base + descriptor->Name);
        if (!crtModuleName(dllName)) continue;
        if (descriptor->OriginalFirstThunk == 0) continue;
        auto* nameThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + descriptor->OriginalFirstThunk);
        auto* addressThunk = reinterpret_cast<IMAGE_THUNK_DATA*>(
            base + descriptor->FirstThunk);
        for (; nameThunk->u1.AddressOfData != 0; ++nameThunk, ++addressThunk) {
            if (IMAGE_SNAP_BY_ORDINAL(nameThunk->u1.Ordinal)) continue;
            auto* importByName = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(
                base + nameThunk->u1.AddressOfData);
            const char* function =
                reinterpret_cast<const char*>(importByName->Name);
            void* replacement = nullptr;
            if (strcmp(function, "malloc") == 0)
                replacement = reinterpret_cast<void*>(&hookMalloc);
            else if (strcmp(function, "free") == 0)
                replacement = reinterpret_cast<void*>(&hookFree);
            else if (strcmp(function, "realloc") == 0)
                replacement = reinterpret_cast<void*>(&hookRealloc);
            else if (strcmp(function, "calloc") == 0)
                replacement = reinterpret_cast<void*>(&hookCalloc);
            if (replacement == nullptr) continue;

            DWORD previousProtection = 0;
            if (!VirtualProtect(&addressThunk->u1.Function,
                                sizeof(addressThunk->u1.Function),
                                PAGE_READWRITE, &previousProtection))
                continue;
            addressThunk->u1.Function =
                reinterpret_cast<ULONGLONG>(replacement);
            VirtualProtect(&addressThunk->u1.Function,
                           sizeof(addressThunk->u1.Function),
                           previousProtection, &previousProtection);
        }
    }
}

QString frameLabel(void* address) {
    if (address == nullptr) return QString();
    HMODULE module = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                           | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(address), &module)
        && module != nullptr) {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(module, path, MAX_PATH);
        QString name = QString::fromWCharArray(path);
        const int slash = name.lastIndexOf(QLatin1Char('\\'));
        if (slash >= 0) name = name.mid(slash + 1);
        const auto offset = reinterpret_cast<uintptr_t>(address)
            - reinterpret_cast<uintptr_t>(module);
        return name + QStringLiteral("+0x")
            + QString::number(static_cast<qulonglong>(offset), 16);
    }
    return QStringLiteral("?+0x")
        + QString::number(reinterpret_cast<qulonglong>(address), 16);
}

} // namespace

namespace MemTracker {

static std::once_flag installOnce;
static std::atomic<bool> installedFlag{false};

void rescanModules() {
    if (!installedFlag.load(std::memory_order_acquire)) return;
    HMODULE modules[1024];
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules),
                            &needed))
        return;
    const int count = static_cast<int>(needed / sizeof(HMODULE));
    EnterCriticalSection(&moduleLock);
    for (int index = 0; index < count && index < 1024; ++index) {
        if (patchedModules->count(modules[index]) != 0) continue;
        patchedModules->insert(modules[index]);
        patchModule(modules[index]);
    }
    LeaveCriticalSection(&moduleLock);
}

void install() {
    std::call_once(installOnce, []() {
        HMODULE crt = GetModuleHandleW(L"msvcrt.dll");
        if (crt == nullptr) return;
        realMalloc = reinterpret_cast<MallocFn>(
            reinterpret_cast<void*>(GetProcAddress(crt, "malloc")));
        realFree = reinterpret_cast<FreeFn>(
            reinterpret_cast<void*>(GetProcAddress(crt, "free")));
        realRealloc = reinterpret_cast<ReallocFn>(
            reinterpret_cast<void*>(GetProcAddress(crt, "realloc")));
        realCalloc = reinterpret_cast<CallocFn>(
            reinterpret_cast<void*>(GetProcAddress(crt, "calloc")));
        if (!realMalloc || !realFree || !realRealloc || !realCalloc) return;
        // Native TLS slot for the reentrancy guard (see depthTls note).
        // Without this the guard reads TLS_OUT_OF_INDEXES and suppresses
        // every record. TlsAlloc does not allocate heap memory.
        depthTls = TlsAlloc();
        if (depthTls == TLS_OUT_OF_INDEXES) return;
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        captureStack = ntdll ? reinterpret_cast<CaptureFn>(
            reinterpret_cast<void*>(
                GetProcAddress(ntdll, "RtlCaptureStackBackTrace")))
            : nullptr;

        shards = new Shard[ShardCount];
        for (int index = 0; index < ShardCount; ++index)
            InitializeCriticalSection(&shards[index].lock);
        InitializeCriticalSection(&siteLock);
        sites = new std::unordered_map<unsigned long long, Site*>();
        InitializeCriticalSection(&moduleLock);
        patchedModules = new std::unordered_set<HMODULE>();

        installedFlag.store(true, std::memory_order_release);
        rescanModules();
        armed.store(true, std::memory_order_release);
    });
}

bool installed() {
    return installedFlag.load(std::memory_order_acquire);
}

QStringList reportTop(int maximumSites, Totals* totals) {
    QStringList lines;
    if (!installedFlag.load(std::memory_order_acquire)) return lines;
    hookDepthSet(hookDepthGet() + 1);
    rescanModules();

    struct Row {
        long long bytes;
        long long count;
        const Site* site;
    };
    std::vector<Row> rows;
    long long totalBytes = 0;
    long long totalCount = 0;
    EnterCriticalSection(&siteLock);
    rows.reserve(sites->size());
    for (const auto& entry : *sites) {
        const long long bytes =
            entry.second->liveBytes.load(std::memory_order_relaxed);
        const long long count =
            entry.second->liveCount.load(std::memory_order_relaxed);
        totalBytes += bytes;
        totalCount += count;
        if (bytes > 0)
            rows.push_back(Row{bytes, count, entry.second});
    }
    const long long siteCount = static_cast<long long>(sites->size());
    LeaveCriticalSection(&siteLock);

    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.bytes > b.bytes;
    });
    const int limit = std::min<int>(maximumSites,
                                    static_cast<int>(rows.size()));
    for (int index = 0; index < limit; ++index) {
        const Row& row = rows[index];
        QStringList frames;
        for (int frame = 0; frame < FrameCount; ++frame) {
            if (row.site->frames[frame] == nullptr) break;
            frames.append(frameLabel(row.site->frames[frame]));
        }
        lines.append(QStringLiteral("live_kb=%1 count=%2 stack=%3")
                     .arg(row.bytes / 1024)
                     .arg(row.count)
                     .arg(frames.join(QLatin1Char(';'))));
    }
    if (totals != nullptr) {
        totals->liveBytes = totalBytes;
        totals->liveCount = totalCount;
        totals->siteCount = siteCount;
        totals->untrackedFrees =
            untrackedFrees.load(std::memory_order_relaxed);
    }
    hookDepthSet(hookDepthGet() - 1);
    return lines;
}

} // namespace MemTracker

#else

namespace MemTracker {
void install() {}
bool installed() { return false; }
void rescanModules() {}
QStringList reportTop(int, Totals*) { return QStringList(); }
} // namespace MemTracker

#endif
