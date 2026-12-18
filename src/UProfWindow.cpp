#include <BasicTelemetry/UProfWindow.h>

#include <BasicTelemetry/Telemetry.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <format>
#include <iterator>
#include <mutex>
#include <utility>
#endif

namespace basic_telemetry::uprof
{
#if defined(_WIN32)
namespace
{
    // uProf's profile control, as its AMDProfileController library speaks it (uProf 6.0). That library finds the profiler
    // among the process's parents and reads a variable the CLI sets when it launches the program, so it fails when the CLI
    // attaches with --pid. The protocol itself works either way: each running collection holds a slot in a shared object,
    // and a request is the slot's state byte (1 paused, 0 running) followed by its StateChangeRequested event; the profiler
    // signals StateChangeProcessed once it has acted. Only a collection started with --start-paused listens.
    constexpr wchar_t kSharedObject[] = L"Global\\AMDPROFILER_CPUPROF_SHARED_OBJ";
    constexpr wchar_t kRequested[] = L"Global\\AMDTProfileControl_StateChangeRequested_%u";
    constexpr wchar_t kProfilerName[] = L"AMD Cpu Profiling";
    constexpr std::uint32_t kSlots = 8;
    constexpr std::size_t kSlotSize = 0x210;
    constexpr std::size_t kNameOffset = 2;
    constexpr std::size_t kPidOffset = 0x20C;
    // How often a missing collection is looked for again.
    constexpr auto kRetry = std::chrono::milliseconds(500);
    constexpr std::uint64_t kReportEvery = 2000;

    // Set once by Install, before any zone can open, and read without a lock after.
    std::vector<std::string> g_names;
    LogSink g_log = nullptr;
    std::atomic<bool> g_active{ false };

    // Everything below changes under the lock, so a pause on one thread cannot land after a resume on another that opened
    // the window again.
    std::mutex g_lock;
    std::uint32_t g_depth = 0;
    std::uint8_t* g_shared = nullptr;
    std::uint32_t g_slot = kSlots;
    std::uint32_t g_slotPid = 0;
    HANDLE g_requested = nullptr;
    std::chrono::steady_clock::time_point g_nextLook{};
    std::uint64_t g_windows = 0;
    std::uint64_t g_missed = 0;
    double g_requestUs = 0.0;

    void Log(const std::string& message) noexcept
    {
        if (g_log)
            g_log(message);
    }

    bool Named(std::string_view name) noexcept
    {
        for (const auto& named : g_names) {
            if (named == name)
                return true;
        }
        return false;
    }

    std::uint32_t SlotPid(std::uint32_t slot)
    {
        std::uint32_t pid;
        std::memcpy(&pid, g_shared + slot * kSlotSize + kPidOffset, sizeof(pid));
        return pid;
    }

    void DropSlot()
    {
        if (g_requested)
            CloseHandle(g_requested);
        g_requested = nullptr;
        g_slot = kSlots;
        g_slotPid = 0;
    }

    // The running collection's slot, found again when its profiler changed; false while there is none.
    bool FindSlot()
    {
        if (g_slot < kSlots && SlotPid(g_slot) == g_slotPid)
            return true;
        DropSlot();
        const auto now = std::chrono::steady_clock::now();
        if (now < g_nextLook)
            return false;
        g_nextLook = now + kRetry;
        if (!g_shared) {
            const HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kSharedObject);
            if (!mapping)
                return false;
            g_shared = static_cast<std::uint8_t*>(MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, kSlots * kSlotSize));
            CloseHandle(mapping);
            if (!g_shared)
                return false;
        }
        for (std::uint32_t slot = 0; slot < kSlots; ++slot) {
            const auto* name = reinterpret_cast<const wchar_t*>(g_shared + slot * kSlotSize + kNameOffset);
            if (std::wcsncmp(name, kProfilerName, std::size(kProfilerName)) != 0 || SlotPid(slot) == 0)
                continue;
            wchar_t eventName[96];
            swprintf_s(eventName, kRequested, slot);
            g_requested = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName);
            if (!g_requested) {
                DropSlot();
                continue;
            }
            g_slot = slot;
            g_slotPid = SlotPid(slot);
            Log(std::format("[uProf] collection found: slot {}, profiler process {}", g_slot, g_slotPid));
            return true;
        }
        return false;
    }

    // Asks the collection to pause or run, without waiting for it to act.
    void Request(bool paused)
    {
        const auto start = std::chrono::steady_clock::now();
        if (!FindSlot()) {
            ++g_missed;
            return;
        }
        std::atomic_ref<std::uint8_t>(g_shared[g_slot * kSlotSize]).store(paused ? 1 : 0, std::memory_order_release);
        SetEvent(g_requested);
        g_requestUs += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    }

    bool Hook(const Callsite& callsite, bool enter) noexcept
    {
        if (!enter) {
            Leave();
            return false;
        }
        return Enter(callsite.name);
    }
}

void Install(std::vector<std::string> zoneNames, LogSink log)
{
    if (zoneNames.empty())
        return;
    g_names = std::move(zoneNames);
    g_log = log;
    std::string list;
    for (const auto& name : g_names)
        list += (list.empty() ? "" : ", ") + name;
    Log("[uProf] profiling window: " + list);
    g_active.store(true, std::memory_order_release);
    SetScopeHook(&Hook);
}

bool Enter(std::string_view name) noexcept
{
    if (!g_active.load(std::memory_order_acquire) || !Named(name))
        return false;
    const std::scoped_lock lock(g_lock);
    if (g_depth++ == 0)
        Request(false);
    return true;
}

void Leave() noexcept
{
    const std::scoped_lock lock(g_lock);
    if (g_depth == 0)
        return;
    if (--g_depth == 0) {
        Request(true);
        if (++g_windows % kReportEvery == 0) {
            Log(std::format("[uProf] {} windows, {} requests with no collection to send them to; a request took {:.1f} us on average",
                g_windows, g_missed, g_requestUs / static_cast<double>(2 * g_windows)));
        }
    }
}
#else
void Install(std::vector<std::string>, LogSink) {}
bool Enter(std::string_view) noexcept { return false; }
void Leave() noexcept {}
#endif
}
