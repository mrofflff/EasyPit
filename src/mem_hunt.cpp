#include "mem_hunt.h"

#ifndef PITMOD_HUNT_TEST   // the offline test builds the scan core without ReShade/ImGui
#include <imgui.h>      // must come before reshade.hpp so the ImGui wrappers are enabled
#include <reshade.hpp>
#endif

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "log.h"

namespace
{
    using u64 = uint64_t;
    using u32 = uint32_t;

    constexpr const char *kSection = "EasyPit";
    constexpr u32 kChunk = 1u << 20;                 // bytes per disk record
    constexpr u32 kSlotsPerChunk = kChunk / 4;
    constexpr u32 kBitmapBytes = kSlotsPerChunk / 8;
    constexpr u64 kPage = 4096;
    constexpr u64 kCandReserve = 4ull << 30;         // address space reserved for in-memory candidates
    constexpr int kStates = 3;

    // Our own scratch memory lives in VirtualAlloc'd blocks that the scan skips; otherwise the copies of the
    // values we keep would match themselves round after round.
    struct Cand
    {
        u64 addr;
        u32 v[kStates];
        u32 pad;
    };

    enum class Op { snapshot, unchanged_disk, changed_to_mem, unchanged_mem, equals_state, new_state };
    struct StepDef
    {
        const char *instruction;
        Op op;
        int state;
        bool skippable;
    };
    const StepDef kSteps[] = {
        // Attempt 2 order: no full-memory "unchanged" pass on disk (60 s, froze the game); the wait step runs on the
        // in-memory candidates instead.
        {"In the in-car pit menu, set the pit-stop tyre to the FIRST compound in its list.", Op::snapshot, 0, false},
        {"Set the pit-stop tyre to the SECOND compound.", Op::changed_to_mem, 1, false},
        {"Change nothing. Wait about 5 seconds.", Op::unchanged_mem, 1, false},
        {"Move the pit-menu cursor up and down a few times, but leave the tyre on the SECOND compound.", Op::unchanged_mem, 1, false},
        {"Set the pit-stop tyre back to the FIRST compound.", Op::equals_state, 0, false},
        {"Set the pit-stop tyre to the SECOND compound again.", Op::equals_state, 1, false},
        {"Set the pit-stop tyre to the THIRD compound (Ctrl+Shift+K skips this if the car has only two).", Op::new_state, 2, true},
        {"Set the pit-stop tyre back to the FIRST compound.", Op::equals_state, 0, false},
    };
    constexpr int kStepCount = static_cast<int>(sizeof(kSteps) / sizeof(kSteps[0]));

    struct ChunkHdr
    {
        u64 base;
        u32 len;
        u32 pad;
    };

    std::wstring g_dir;
    bool g_enabled = false;   // debug only; the tyre values were found in Step 5
    std::thread g_worker;
    std::atomic<bool> g_busy{false};
    std::atomic<bool> g_stop{false};
    std::atomic<int> g_permille{0};
    std::atomic<int> g_step{0};          // next step to run; kStepCount = finished
    std::atomic<u64> g_count{0};         // candidates (slots) after the last step
    bool g_state_used[kStates] = {};
    std::mutex g_msg_mutex;
    std::string g_msg = "Ready.";
    std::string g_dump_name;
    std::string g_context;   // game state text from the monitor, logged with every step (guarded by g_msg_mutex)

    // Give the game air while scanning GBs: 1 ms pause every 4 MB (attempt 1 froze the game for 30-60 s).
    void throttle()
    {
        static thread_local unsigned n = 0;
        if ((++n & 3u) == 0)
            Sleep(1);
    }

    std::string context()
    {
        std::lock_guard<std::mutex> lock(g_msg_mutex);
        return g_context;
    }

    // Scratch buffers and the candidate store (all VirtualAlloc, excluded from scans).
    unsigned char *g_cur = nullptr, *g_old = nullptr, *g_bm_old = nullptr, *g_bm_new = nullptr;
    Cand *g_cands = nullptr;
    size_t g_ncands = 0;
    size_t g_cands_committed = 0;         // bytes
    u64 g_own_module = 0;

    ULONGLONG g_next_cmd_check = 0;
    bool g_hotkey_down = false, g_skipkey_down = false;

    void set_msg(const char *fmt, ...)
    {
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        {
            std::lock_guard<std::mutex> lock(g_msg_mutex);
            g_msg = buf;
        }
        pitmod::log::line("Hunt: %s", buf);
    }

    [[maybe_unused]] std::string get_msg()
    {
        std::lock_guard<std::mutex> lock(g_msg_mutex);
        return g_msg;
    }

    std::wstring path(const wchar_t *name) { return g_dir + L"\\" + name; }

    bool excluded(const MEMORY_BASIC_INFORMATION &mbi)
    {
        const u64 ab = reinterpret_cast<u64>(mbi.AllocationBase);
        return ab == g_own_module || ab == reinterpret_cast<u64>(g_cands) || ab == reinterpret_cast<u64>(g_cur) ||
            ab == reinterpret_cast<u64>(g_old) || ab == reinterpret_cast<u64>(g_bm_old) || ab == reinterpret_cast<u64>(g_bm_new);
    }

    bool scannable(const MEMORY_BASIC_INFORMATION &mbi)
    {
        if (mbi.State != MEM_COMMIT)
            return false;
        const DWORD p = mbi.Protect;
        if (p & (PAGE_GUARD | PAGE_NOCACHE | PAGE_WRITECOMBINE | PAGE_NOACCESS))
            return false;
        if (!(p & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)))
            return false;
        return !excluded(mbi);
    }

    struct Region { u64 base, size; };

    std::vector<Region> regions(u64 *total)
    {
        std::vector<Region> out;
        *total = 0;
        SYSTEM_INFO si;
        GetSystemInfo(&si);
        u64 a = reinterpret_cast<u64>(si.lpMinimumApplicationAddress);
        const u64 end = reinterpret_cast<u64>(si.lpMaximumApplicationAddress);
        MEMORY_BASIC_INFORMATION mbi;
        while (a < end && VirtualQuery(reinterpret_cast<void *>(a), &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            if (scannable(mbi))
            {
                out.push_back({reinterpret_cast<u64>(mbi.BaseAddress), static_cast<u64>(mbi.RegionSize)});
                *total += mbi.RegionSize;
            }
            a = reinterpret_cast<u64>(mbi.BaseAddress) + mbi.RegionSize;
        }
        return out;
    }

    // Reads [base, base+len) of our own process without faulting. Bit i of bitmap = slot i readable.
    void read_chunk(u64 base, u32 len, unsigned char *buf, unsigned char *bitmap)
    {
        const u32 slots = len / 4;
        SIZE_T got = 0;
        if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(base), buf, len, &got) && got == len)
        {
            std::memset(bitmap, 0xFF, (slots + 7) / 8);
            return;
        }
        std::memset(bitmap, 0, (slots + 7) / 8);
        for (u64 off = 0; off < len; off += kPage)
        {
            const u32 n = static_cast<u32>(len - off < kPage ? len - off : kPage);
            if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(base + off), buf + off, n, &got) && got == n)
            {
                for (u32 s = static_cast<u32>(off / 4); s < (off + n) / 4; ++s)
                    bitmap[s >> 3] |= static_cast<unsigned char>(1u << (s & 7));
            }
            else
            {
                std::memset(buf + off, 0, n);
            }
        }
    }

    bool bit(const unsigned char *bm, u32 i) { return (bm[i >> 3] >> (i & 7)) & 1u; }

    bool write_all(HANDLE f, const void *p, DWORD n)
    {
        DWORD w = 0;
        return WriteFile(f, p, n, &w, nullptr) && w == n;
    }
    bool read_all(HANDLE f, void *p, DWORD n)
    {
        DWORD r = 0;
        return ReadFile(f, p, n, &r, nullptr) && r == n;
    }

    bool ensure_cands(size_t n)
    {
        const size_t need = n * sizeof(Cand);
        if (need > kCandReserve)
            return false;
        if (need <= g_cands_committed)
            return true;
        size_t grow = (need - g_cands_committed + (64u << 20) - 1) & ~static_cast<size_t>((64u << 20) - 1);
        if (g_cands_committed + grow > kCandReserve)
            grow = kCandReserve - g_cands_committed;
        if (!VirtualAlloc(reinterpret_cast<unsigned char *>(g_cands) + g_cands_committed, grow, MEM_COMMIT, PAGE_READWRITE))
            return false;
        g_cands_committed += grow;
        return true;
    }

    void release_cands()
    {
        if (g_cands != nullptr && g_cands_committed > 0)
            VirtualFree(g_cands, g_cands_committed, MEM_DECOMMIT);
        g_cands_committed = 0;
        g_ncands = 0;
    }

    // Step 0: full snapshot of every scannable region to snapshot.bin.
    bool op_snapshot()
    {
        u64 total = 0;
        const std::vector<Region> rs = regions(&total);
        const std::wstring tmp = path(L"snapshot.tmp");
        HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (f == INVALID_HANDLE_VALUE)
        {
            set_msg("Could not create the snapshot file (error %lu).", GetLastError());
            return false;
        }
        u64 done = 0, slots = 0;
        bool ok = true;
        for (const Region &r : rs)
        {
            for (u64 off = 0; off < r.size && ok; off += kChunk)
            {
                if (g_stop)
                {
                    ok = false;
                    break;
                }
                const u32 len = static_cast<u32>(r.size - off < kChunk ? r.size - off : kChunk);
                ChunkHdr h{r.base + off, len, 0};
                read_chunk(h.base, len, g_cur, g_bm_new);
                for (u32 i = 0; i < len / 4; ++i)
                    slots += bit(g_bm_new, i);
                ok = write_all(f, &h, sizeof(h)) && write_all(f, g_cur, len) && write_all(f, g_bm_new, (len / 4 + 7) / 8);
                done += len;
                g_permille = static_cast<int>(done * 1000 / (total ? total : 1));
                throttle();
            }
        }
        CloseHandle(f);
        if (!ok)
        {
            DeleteFileW(tmp.c_str());
            set_msg("Snapshot failed or stopped (disk full?).");
            return false;
        }
        MoveFileExW(tmp.c_str(), path(L"snapshot.bin").c_str(), MOVEFILE_REPLACE_EXISTING);
        g_count = slots;
        pitmod::log::line("Hunt: snapshot %llu regions, %.1f MB, %llu readable slots", static_cast<unsigned long long>(rs.size()),
            static_cast<double>(total) / (1024.0 * 1024.0), static_cast<unsigned long long>(slots));
        return true;
    }

    // Disk steps after the snapshot: compare snapshot.bin with memory now.
    // to_mem = false: keep unchanged slots, rewrite the file. to_mem = true: changed slots become candidates.
    bool op_disk_filter(bool to_mem, int new_state)
    {
        const std::wstring in_name = path(L"snapshot.bin"), out_name = path(L"snapshot.tmp");
        HANDLE in = CreateFileW(in_name.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (in == INVALID_HANDLE_VALUE)
        {
            set_msg("No snapshot file: reset and start again.");
            return false;
        }
        LARGE_INTEGER size{};
        GetFileSizeEx(in, &size);
        HANDLE out = INVALID_HANDLE_VALUE;
        if (!to_mem)
        {
            out = CreateFileW(out_name.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (out == INVALID_HANDLE_VALUE)
            {
                CloseHandle(in);
                set_msg("Could not create the snapshot file (error %lu).", GetLastError());
                return false;
            }
        }
        else
        {
            release_cands();
        }

        u64 read_bytes = 0, kept = 0;
        bool ok = true, overflow = false;
        ChunkHdr h;
        while (ok && read_all(in, &h, sizeof(h)))
        {
            if (g_stop || h.len > kChunk)
            {
                ok = false;
                break;
            }
            const u32 slots = h.len / 4, bm = (slots + 7) / 8;
            ok = read_all(in, g_old, h.len) && read_all(in, g_bm_old, bm);
            if (!ok)
                break;
            read_chunk(h.base, h.len, g_cur, g_bm_new);
            const u32 *o = reinterpret_cast<const u32 *>(g_old);
            const u32 *c = reinterpret_cast<const u32 *>(g_cur);
            for (u32 i = 0; i < slots; ++i)
            {
                const bool live = bit(g_bm_old, i) && bit(g_bm_new, i);
                if (!to_mem)
                {
                    const bool keep = live && o[i] == c[i];
                    if (!keep)
                        g_bm_new[i >> 3] &= static_cast<unsigned char>(~(1u << (i & 7)));
                    kept += keep;
                }
                else if (live && o[i] != c[i])
                {
                    if (!ensure_cands(g_ncands + 1))
                    {
                        overflow = true;
                        ok = false;
                        break;
                    }
                    Cand &k = g_cands[g_ncands++];
                    k.addr = h.base + static_cast<u64>(i) * 4;
                    k.v[0] = o[i];
                    k.v[new_state] = c[i];
                    ++kept;
                }
            }
            if (ok && !to_mem)
                ok = write_all(out, &h, sizeof(h)) && write_all(out, g_cur, h.len) && write_all(out, g_bm_new, bm);
            read_bytes += sizeof(h) + h.len + bm;
            g_permille = static_cast<int>(read_bytes * 1000 / static_cast<u64>(size.QuadPart ? size.QuadPart : 1));
            throttle();
        }
        CloseHandle(in);
        if (out != INVALID_HANDLE_VALUE)
            CloseHandle(out);
        if (!ok)
        {
            DeleteFileW(out_name.c_str());
            set_msg(overflow ? "Too many changed values to keep in memory: reset and keep the car still." : "Disk step failed or stopped.");
            return false;
        }
        if (!to_mem)
            MoveFileExW(out_name.c_str(), in_name.c_str(), MOVEFILE_REPLACE_EXISTING);
        else
            DeleteFileW(in_name.c_str());   // candidates are in memory now
        g_count = kept;
        return true;
    }

    // In-memory steps: read each candidate (page by page) and keep the ones that pass.
    bool op_mem_filter(Op op, int state)
    {
        size_t w = 0;
        u64 cached_page = ~0ull;
        bool page_ok = false;
        for (size_t i = 0; i < g_ncands; ++i)
        {
            if (g_stop)
                return false;
            const Cand k = g_cands[i];
            const u64 page = k.addr & ~(kPage - 1);
            if (page != cached_page)
            {
                SIZE_T got = 0;
                page_ok = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(page), g_cur, kPage, &got) && got == kPage;
                cached_page = page;
            }
            if (!page_ok)
                continue;
            u32 v;
            std::memcpy(&v, g_cur + (k.addr - page), 4);
            bool keep = false;
            switch (op)
            {
            case Op::unchanged_mem: keep = v == k.v[state]; break;
            case Op::equals_state: keep = v == k.v[state]; break;
            case Op::new_state:
                keep = true;
                for (int s = 0; s < kStates; ++s)
                    if (s != state && g_state_used[s] && v == k.v[s])
                        keep = false;
                break;
            default: break;
            }
            if (keep)
            {
                g_cands[w] = k;
                if (op == Op::new_state)
                    g_cands[w].v[state] = v;
                ++w;
            }
            if ((i & 0xFFFF) == 0)
                g_permille = static_cast<int>(i * 1000 / (g_ncands ? g_ncands : 1));
        }
        g_ncands = w;
        g_count = w;
        return true;
    }

    void describe_address(u64 addr, char *buf, size_t n)
    {
        HMODULE mod = nullptr;
        MEMORY_BASIC_INFORMATION mbi{};
        VirtualQuery(reinterpret_cast<void *>(addr), &mbi, sizeof(mbi));
        if (mbi.Type == MEM_IMAGE &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCWSTR>(addr), &mod))
        {
            wchar_t name[MAX_PATH] = {};
            GetModuleFileNameW(mod, name, MAX_PATH);
            const wchar_t *base = wcsrchr(name, L'\\');
            std::snprintf(buf, n, "%ls+0x%llX", base ? base + 1 : name, static_cast<unsigned long long>(addr - reinterpret_cast<u64>(mod)));
            return;
        }
        std::snprintf(buf, n, "%s alloc 0x%llX +0x%llX prot 0x%lX",
            mbi.Type == MEM_PRIVATE ? "private" : (mbi.Type == MEM_MAPPED ? "mapped" : "image"),
            static_cast<unsigned long long>(reinterpret_cast<u64>(mbi.AllocationBase)),
            static_cast<unsigned long long>(addr - reinterpret_cast<u64>(mbi.AllocationBase)), mbi.Protect);
    }

    void dump()
    {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t name[64];
        swprintf(name, 64, L"candidates_%04u%02u%02u_%02u%02u%02u.txt", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        const std::wstring file = path(name);
        FILE *f = _wfopen(file.c_str(), L"w");
        if (f == nullptr)
        {
            set_msg("Could not write the candidates file.");
            return;
        }
        std::fprintf(f, "# EasyPit tyre hunt: %zu candidates after step %d. Values: first, second, third compound (third '-' if skipped).\n",
            g_ncands, g_step.load());
        const size_t n = g_ncands < 5000 ? g_ncands : 5000;
        for (size_t i = 0; i < n; ++i)
        {
            const Cand &k = g_cands[i];
            char where[200];
            describe_address(k.addr, where, sizeof(where));
            std::fprintf(f, "0x%016llX  %-48s  first %u (0x%X)  second %u (0x%X)  third ", static_cast<unsigned long long>(k.addr), where,
                k.v[0], k.v[0], k.v[1], k.v[1]);
            if (g_state_used[2])
                std::fprintf(f, "%u (0x%X)\n", k.v[2], k.v[2]);
            else
                std::fprintf(f, "-\n");
            // 64 bytes around it.
            unsigned char around[64];
            SIZE_T got = 0;
            const u64 from = (k.addr & ~15ull) - 16;
            if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(from), around, sizeof(around), &got) && got == sizeof(around))
            {
                for (int row = 0; row < 4; ++row)
                {
                    std::fprintf(f, "    %016llX ", static_cast<unsigned long long>(from + row * 16));
                    for (int b = 0; b < 16; ++b)
                        std::fprintf(f, " %02X", around[row * 16 + b]);
                    std::fprintf(f, "  ");
                    for (int b = 0; b < 16; ++b)
                    {
                        const unsigned char ch = around[row * 16 + b];
                        std::fputc(ch >= 32 && ch < 127 ? ch : '.', f);
                    }
                    std::fputc('\n', f);
                }
            }
        }
        std::fclose(f);
        char narrow[64];
        std::snprintf(narrow, sizeof(narrow), "%ls", name);
        g_dump_name = narrow;
        pitmod::log::line("Hunt: wrote %s (%zu candidates)", narrow, g_ncands);
    }

    // ---- Read-only inspection of the running game (v0.5.2) ----
    // Results are appended to inspect.txt. Nothing here writes game memory.
    struct Link { u64 at, target; };
    std::vector<Link> g_links;            // pointers to candidates, found by op_links (worker only)
    u64 g_find_hits = 0;                  // last find/ptr result count

    struct Watch { u64 addr; u32 last; u32 changes; bool ok; };
    constexpr size_t kMaxWatch = 24;
    constexpr u32 kMaxWatchLog = 200;     // log lines per address, so a busy value can't flood the log
    std::mutex g_watch_mutex;
    std::vector<Watch> g_watch;

    bool read_mem(u64 addr, void *dst, size_t n)
    {
        SIZE_T got = 0;
        return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(addr), dst, n, &got) && got == n;
    }

    void add_watch(u64 addr)
    {
        std::lock_guard<std::mutex> lock(g_watch_mutex);
        if (g_watch.size() >= kMaxWatch)
            return;
        for (const Watch &w : g_watch)
            if (w.addr == addr)
                return;
        Watch w{addr, 0, 0, false};
        w.ok = read_mem(addr, &w.last, 4);
        g_watch.push_back(w);
        pitmod::log::line("Hunt: watch 0x%llX = %u%s", static_cast<unsigned long long>(addr), w.last, w.ok ? "" : " (unreadable)");
    }

    void hexdump(FILE *f, u64 from, u64 len)
    {
        unsigned char row[16];
        for (u64 a = from & ~15ull; a < from + len; a += 16)
        {
            if (!read_mem(a, row, sizeof(row)))
            {
                std::fprintf(f, "    %016llX  unreadable\n", static_cast<unsigned long long>(a));
                continue;
            }
            std::fprintf(f, "    %016llX ", static_cast<unsigned long long>(a));
            for (unsigned char b : row)
                std::fprintf(f, " %02X", b);
            std::fprintf(f, "  ");
            for (unsigned char b : row)
                std::fputc(b >= 32 && b < 127 ? b : '.', f);
            std::fputc('\n', f);
        }
    }

    // Calls fn(base, len) for every readable piece of scannable memory, with the bytes in g_cur. Pieces overlap by
    // `overlap` bytes so a pattern across a border is still found once (fn gets the overlap length to skip).
    template <class Fn>
    bool for_memory(u32 overlap, Fn fn)
    {
        u64 total = 0, done = 0;
        const std::vector<Region> rs = regions(&total);
        const u32 step = kChunk - overlap;
        for (const Region &r : rs)
            for (u64 off = 0; off < r.size; off += step)
            {
                if (g_stop)
                    return false;
                const u32 len = static_cast<u32>(std::min<u64>(r.size - off, kChunk));
                read_chunk(r.base + off, len, g_cur, g_bm_new);   // unreadable pages come back as zeros
                fn(r.base + off, len, std::min<u32>(len, step));
                done += std::min<u64>(r.size - off, step);
                g_permille = static_cast<int>(done * 1000 / (total ? total : 1));
                throttle();
            }
        return true;
    }

    // Which 8-byte pointers in the game point exactly at a candidate? A menu item linked to its setting does.
    bool op_links()
    {
        g_links.clear();
        g_links.reserve(4000);            // no reallocation below: our own list must not match itself
        if (g_ncands == 0 || g_ncands > 200000)
            return true;
        const u64 own_lo = reinterpret_cast<u64>(g_links.data()), own_hi = own_lo + 4000 * sizeof(Link);
        const u64 lo = g_cands[0].addr, hi = g_cands[g_ncands - 1].addr;   // candidates are in address order
        return for_memory(0, [&](u64 base, u32 len, u32) {
            for (u32 o = 0; o + 8 <= len; o += 8)
            {
                u64 q;
                std::memcpy(&q, g_cur + o, 8);
                if (q < lo || q > hi || (q & 3) != 0)
                    continue;
                const Cand *end = g_cands + g_ncands;
                const Cand *c = std::lower_bound(static_cast<const Cand *>(g_cands), end, q, [](const Cand &k, u64 a) { return k.addr < a; });
                const u64 at = base + o;
                if (c != end && c->addr == q && !(at >= own_lo && at < own_hi) && g_links.size() < 4000)
                    g_links.push_back({at, q});
            }
        });
    }

    const Cand *cand_at(u64 addr)
    {
        const Cand *end = g_cands + g_ncands;
        const Cand *c = std::lower_bound(static_cast<const Cand *>(g_cands), end, addr, [](const Cand &k, u64 a) { return k.addr < a; });
        return c != end && c->addr == addr ? c : nullptr;
    }

    // Writes the links and watches the pointed-at candidates with small (index-like) values.
    void report_links()
    {
        FILE *f = _wfopen(path(L"inspect.txt").c_str(), L"a");
        if (f != nullptr)
            std::fprintf(f, "\n# links: %zu pointers to candidates\n", g_links.size());
        for (const Link &l : g_links)
        {
            const Cand *c = cand_at(l.target);
            if (c == nullptr)
                continue;
            if (f != nullptr)
            {
                char where[200];
                describe_address(l.at, where, sizeof(where));
                std::fprintf(f, "pointer at 0x%llX (%s) -> 0x%llX  first %u second %u\n", static_cast<unsigned long long>(l.at), where,
                    static_cast<unsigned long long>(l.target), c->v[0], c->v[1]);
                hexdump(f, l.at - 64, 160);
                std::fprintf(f, "  target:\n");
                hexdump(f, l.target - 128, 320);
            }
            if (c->v[0] < 256 && c->v[1] < 256)
                add_watch(l.target);
        }
        if (f != nullptr)
            std::fclose(f);
        pitmod::log::line("Hunt: %zu pointers to candidates (inspect.txt)", g_links.size());
    }

    // "AB 00 ?? 03" -> bytes and mask in g_old (excluded from scans, so the pattern can't find itself).
    u32 parse_pattern(const char *s, unsigned char *bytes, unsigned char *mask, u32 max)
    {
        u32 n = 0;
        while (*s != '\0' && n < max)
        {
            if (*s == ' ')
            {
                ++s;
                continue;
            }
            if (s[1] == '\0')
                return 0;
            const char two[3] = {s[0], s[1], '\0'};
            char *end = nullptr;
            mask[n] = s[0] == '?' ? 0 : 1;
            bytes[n] = mask[n] ? static_cast<unsigned char>(std::strtoul(two, &end, 16)) : 0;
            if (mask[n] && end != two + 2)
                return 0;
            ++n;
            s += 2;
        }
        return n;
    }

    // find <hex pattern>, peek <addr> <len>, ptr <addr> [<range below addr>], links
    bool op_inspect(const std::string &line)
    {
        g_find_hits = 0;
        FILE *f = _wfopen(path(L"inspect.txt").c_str(), L"a");
        if (f == nullptr)
            return false;
        std::fprintf(f, "\n# %s  [%s]\n", line.c_str(), context().c_str());
        const size_t sp = line.find(' ');
        const std::string cmd = line.substr(0, sp), arg = sp == std::string::npos ? "" : line.substr(sp + 1);
        bool ok = true;
        auto hit = [&](u64 at, u64 before, u64 len) {
            if (++g_find_hits > 400)
                return;
            char where[200];
            describe_address(at, where, sizeof(where));
            std::fprintf(f, "0x%llX  %s\n", static_cast<unsigned long long>(at), where);
            hexdump(f, at - before, len);
        };
        if (cmd == "peek")
        {
            char *rest = nullptr;
            const u64 a = std::strtoull(arg.c_str(), &rest, 16);
            const u64 n = std::strtoull(rest, nullptr, 0);
            hexdump(f, a, std::min<u64>(n ? n : 256, 65536));
        }
        else if (cmd == "ptr")
        {
            char *rest = nullptr;
            const u64 a = std::strtoull(arg.c_str(), &rest, 16);
            const u64 range = std::strtoull(rest, nullptr, 0);
            ok = a > range && for_memory(0, [&](u64 base, u32 len, u32) {
                for (u32 o = 0; o + 8 <= len; o += 8)
                {
                    u64 q;
                    std::memcpy(&q, g_cur + o, 8);
                    if (q <= a && q >= a - range)
                        hit(base + o, 32, 96);
                }
            });
        }
        else if (cmd == "find")
        {
            unsigned char *pat = g_old, *mask = g_old + 64;
            const u32 n = parse_pattern(arg.c_str(), pat, mask, 64);
            ok = n >= 4 && for_memory(64, [&](u64 base, u32 len, u32 own) {
                for (u32 o = 0; o < own && o + n <= len; ++o)
                {
                    u32 i = 0;
                    while (i < n && (!mask[i] || g_cur[o + i] == pat[i]))
                        ++i;
                    if (i == n)
                        hit(base + o, 64, 256);
                }
            });
        }
        std::fprintf(f, "# %llu hits%s\n", static_cast<unsigned long long>(g_find_hits), ok ? "" : " (failed or bad arguments)");
        std::fclose(f);
        return ok;
    }

    [[maybe_unused]] void run_inspect(std::string line)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        g_permille = 0;
        bool ok;
        if (line == "links")
        {
            ok = op_links();
            report_links();
        }
        else
        {
            ok = op_inspect(line);
        }
        set_msg("%s: %s, %llu hits.", line.substr(0, 60).c_str(), ok ? "done" : "failed", static_cast<unsigned long long>(g_find_hits));
        g_busy = false;
    }

    // Every frame: log watched values that changed.
    [[maybe_unused]] void poll_watches()
    {
        std::lock_guard<std::mutex> lock(g_watch_mutex);
        for (Watch &w : g_watch)
        {
            u32 v = 0;
            const bool ok = read_mem(w.addr, &v, 4);
            if (ok == w.ok && (!ok || v == w.last))
                continue;
            if (++w.changes <= kMaxWatchLog)
            {
                if (ok)
                    pitmod::log::line("Hunt: watch 0x%llX: %u -> %u", static_cast<unsigned long long>(w.addr), w.last, v);
                else
                    pitmod::log::line("Hunt: watch 0x%llX: unreadable now", static_cast<unsigned long long>(w.addr));
            }
            w.ok = ok;
            if (ok)
                w.last = v;
        }
    }

    void run_step(int step, bool skip)
    {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        const StepDef &d = kSteps[step];
        const ULONGLONG t0 = GetTickCount64();
        g_permille = 0;
        bool ok = true;
        if (skip)
        {
            pitmod::log::line("Hunt: step %d skipped (%s)  [%s]", step + 1, d.instruction, context().c_str());
        }
        else
        {
            pitmod::log::line("Hunt: step %d start (%s)  [%s]", step + 1, d.instruction, context().c_str());
            switch (d.op)
            {
            case Op::snapshot: ok = op_snapshot(); break;
            case Op::unchanged_disk: ok = op_disk_filter(false, 0); break;
            case Op::changed_to_mem: ok = op_disk_filter(true, d.state); break;
            default: ok = op_mem_filter(d.op, d.state); break;
            }
            if (ok)
                g_state_used[d.state] = true;
        }
        if (ok)
        {
            g_step = step + 1;
            const double secs = static_cast<double>(GetTickCount64() - t0) / 1000.0;
            if (g_step >= kStepCount)
            {
                dump();
                if (op_links())
                    report_links();
                set_msg("Done: %llu candidates (step %d took %.1f s). Results in %s.", static_cast<unsigned long long>(g_count.load()), step + 1, secs,
                    g_dump_name.c_str());
            }
            else
            {
                set_msg("Step %d done: %llu candidates left (%.1f s).", step + 1, static_cast<unsigned long long>(g_count.load()), secs);
            }
        }
        g_permille = 1000;
        g_busy = false;
    }

    void reset()
    {
        release_cands();
        DeleteFileW(path(L"snapshot.bin").c_str());
        DeleteFileW(path(L"snapshot.tmp").c_str());
        for (bool &u : g_state_used)
            u = false;
        g_step = 0;
        g_count = 0;
        g_dump_name.clear();
        g_links.clear();
        {
            std::lock_guard<std::mutex> lock(g_watch_mutex);
            g_watch.clear();
        }
        set_msg("Reset: ready for step 0.");
    }

#ifndef PITMOD_HUNT_TEST
    void start(bool skip)
    {
        if (g_busy)
            return;
        const int step = g_step;
        if (step >= kStepCount)
        {
            set_msg("Already finished; write 'reset' to start again.");
            return;
        }
        if (skip && !kSteps[step].skippable)
        {
            set_msg("Step %d can't be skipped.", step + 1);
            return;
        }
        if (g_worker.joinable())
            g_worker.join();
        g_busy = true;
        g_worker = std::thread(run_step, step, skip);
    }

    bool key_combo(int vk) { return (GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000) && (GetAsyncKeyState(vk) & 0x8000); }

    bool game_window_focused()
    {
        DWORD pid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        return pid == GetCurrentProcessId();
    }

    void poll_command_file(bool in_session)
    {
        const ULONGLONG now = GetTickCount64();
        if (now < g_next_cmd_check)
            return;
        g_next_cmd_check = now + 1000;
        const std::wstring file = path(L"command.txt");
        FILE *f = _wfopen(file.c_str(), L"r");
        if (f == nullptr)
            return;
        char cmd[512] = {};
        const bool got_line = std::fgets(cmd, sizeof(cmd), f) != nullptr;
        std::fclose(f);
        DeleteFileW(file.c_str());
        cmd[std::strcspn(cmd, "\r\n")] = '\0';
        if (!got_line || cmd[0] == '\0')
            return;
        pitmod::log::line("Hunt: command '%s'", cmd);
        if (g_busy)
            set_msg("Busy; command '%s' ignored.", cmd);
        else if (std::strcmp(cmd, "reset") == 0)
            reset();
        else if (std::strcmp(cmd, "dump") == 0)
            dump();
        else if (std::strcmp(cmd, "unwatch") == 0)
        {
            std::lock_guard<std::mutex> lock(g_watch_mutex);
            g_watch.clear();
        }
        else if (!in_session)
            set_msg("Not in a single-player session; command '%s' ignored.", cmd);
        else if (std::strcmp(cmd, "next") == 0)
            start(false);
        else if (std::strcmp(cmd, "skip") == 0)
            start(true);
        else if (std::strncmp(cmd, "watch ", 6) == 0)
        {
            for (char *p = cmd + 6; *p != '\0';)
            {
                char *end = nullptr;
                const u64 a = std::strtoull(p, &end, 16);
                if (end == p)
                    break;
                add_watch(a);
                p = end;
            }
        }
        else if (std::strcmp(cmd, "links") == 0 || std::strncmp(cmd, "find ", 5) == 0 || std::strncmp(cmd, "peek ", 5) == 0 ||
            std::strncmp(cmd, "ptr ", 4) == 0)
        {
            if (g_worker.joinable())
                g_worker.join();
            g_busy = true;
            g_worker = std::thread(run_inspect, std::string(cmd));
        }
        else
            set_msg("Unknown command.");
    }

    void draw_panel()
    {
        const ImGuiIO &io = ImGui::GetIO();
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 90.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.8f);
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
        if (!ImGui::Begin("##ams2pitmod_hunt", nullptr, flags))
        {
            ImGui::End();
            return;
        }
        const int step = g_step;
        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "PitMod tyre hunt (read-only)");
        if (g_busy)
        {
            ImGui::Text("Scanning ... %.0f%%  (keep the car still)", g_permille.load() / 10.0f);
        }
        else if (step < kStepCount)
        {
            ImGui::Text("Step %d of %d:", step + 1, kStepCount);
            ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.4f, 1.0f), "%s", kSteps[step].instruction);
            ImGui::Text("Then press Ctrl+Shift+H.");
        }
        else
        {
            ImGui::Text("Finished: %llu candidates.", static_cast<unsigned long long>(g_count.load()));
            ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.4f, 1.0f), "Leave the game running and tell Claude you are here.");
        }
        {
            std::lock_guard<std::mutex> lock(g_watch_mutex);
            for (const Watch &w : g_watch)
                ImGui::Text("0x%llX = %u%s", static_cast<unsigned long long>(w.addr), w.last, w.ok ? "" : " (gone)");
        }
        ImGui::TextDisabled("%s", get_msg().c_str());
        ImGui::End();
    }
#endif
}

void pitmod::hunt::init(const std::wstring &folder)
{
    g_dir = folder;
    CreateDirectoryW(g_dir.c_str(), nullptr);
#ifndef PITMOD_HUNT_TEST
    reshade::get_config_value(nullptr, kSection, "TyreHunt", g_enabled);
#endif

    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&pitmod::hunt::init), &self);
    g_own_module = reinterpret_cast<u64>(self);
    g_cur = static_cast<unsigned char *>(VirtualAlloc(nullptr, kChunk, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    g_old = static_cast<unsigned char *>(VirtualAlloc(nullptr, kChunk, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    g_bm_old = static_cast<unsigned char *>(VirtualAlloc(nullptr, kBitmapBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    g_bm_new = static_cast<unsigned char *>(VirtualAlloc(nullptr, kBitmapBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    g_cands = static_cast<Cand *>(VirtualAlloc(nullptr, kCandReserve, MEM_RESERVE, PAGE_READWRITE));
    // A snapshot left over from an earlier game run is useless: memory moved.
    DeleteFileW(path(L"snapshot.bin").c_str());
    DeleteFileW(path(L"snapshot.tmp").c_str());
    pitmod::log::line("Hunt: %s (read-only tyre value scan, Ctrl+Shift+H / %ls\\command.txt)", g_enabled ? "enabled" : "disabled", g_dir.c_str());
}

void pitmod::hunt::shutdown()
{
    // Called from DllMain (loader lock held): never join here. Ask the worker to stop and wait for it to leave
    // its work (it checks g_stop every chunk), then detach. At process exit the thread is already gone.
    g_stop = true;
    for (int i = 0; i < 200 && g_busy; ++i)
        Sleep(10);
    if (g_worker.joinable())
        g_worker.detach();
    if (g_busy)
        return;   // still running after 2 s: leak the buffers rather than free them under it
    Sleep(20);
    release_cands();
    for (void *p : {static_cast<void *>(g_cur), static_cast<void *>(g_old), static_cast<void *>(g_bm_old), static_cast<void *>(g_bm_new),
             static_cast<void *>(g_cands)})
        if (p != nullptr)
            VirtualFree(p, 0, MEM_RELEASE);
    g_cur = g_old = g_bm_old = g_bm_new = nullptr;
    g_cands = nullptr;
}

#ifndef PITMOD_HUNT_TEST
void pitmod::hunt::on_frame(bool in_session, const char *game_context)
{
    {
        std::lock_guard<std::mutex> lock(g_msg_mutex);
        g_context = game_context != nullptr ? game_context : "";
    }
    if (!g_enabled || g_cur == nullptr || g_cands == nullptr)
        return;
    poll_command_file(in_session);
    poll_watches();

    const bool focused = game_window_focused();
    const bool hot = focused && key_combo('H');
    const bool skip = focused && key_combo('K');
    if (in_session && hot && !g_hotkey_down)
        start(false);
    if (in_session && skip && !g_skipkey_down)
        start(true);
    g_hotkey_down = hot;
    g_skipkey_down = skip;

    if (in_session || g_busy)
        draw_panel();
}

void pitmod::hunt::draw_settings_tab()
{
    if (ImGui::Checkbox("Debug: tyre value hunt panel (Step 5, read-only)", &g_enabled))
        reshade::set_config_value(nullptr, kSection, "TyreHunt", g_enabled);
    ImGui::Text("Hunt: step %d of %d, %llu candidates%s", g_step.load(), kStepCount, static_cast<unsigned long long>(g_count.load()),
        g_busy ? " (scanning)" : "");
}
#else
// Offline test hooks: run steps synchronously on the calling thread.
bool pitmod::hunt::test::run_next(bool skip)
{
    const int before = g_step;
    if (g_step >= kStepCount || (skip && !kSteps[before].skippable))
        return false;
    g_busy = true;
    run_step(before, skip);
    return g_step == before + 1;
}
uint64_t pitmod::hunt::test::count() { return g_count; }
int pitmod::hunt::test::step() { return g_step; }
bool pitmod::hunt::test::contains(uint64_t addr)
{
    for (size_t i = 0; i < g_ncands; ++i)
        if (g_cands[i].addr == addr)
            return true;
    return false;
}
void pitmod::hunt::test::reset() { ::reset(); }
bool pitmod::hunt::test::linked(uint64_t at, uint64_t target)
{
    for (const Link &l : g_links)
        if (l.at == at && l.target == target)
            return true;
    return false;
}
uint64_t pitmod::hunt::test::inspect(const char *line) { return op_inspect(line) ? g_find_hits : ~0ull; }
#endif
