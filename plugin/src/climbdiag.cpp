// Climbmod ASI, diagnostic build. See README.md for what is proven and what is not.
#include "climbdiag.h"
#include "build_info.h"
#include "log.h"
#include "mem.h"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <vector>
#include <algorithm>
#include <map>
#include <unordered_set>
#include <cmath>

extern "C" uintptr_t cm_orig[8] = {};
extern "C" void cm_thunk0(); extern "C" void cm_thunk1(); extern "C" void cm_thunk2();
extern "C" void cm_thunk3(); extern "C" void cm_thunk4();

namespace cm
{
namespace
{
    using namespace cm::build;
    constexpr unsigned kSlots = kSlotCount;
    const BuildDef* g_b = nullptr; // selected by IdentityOk, never null after it succeeds
    static_assert(kSlots == 5, "one thunk per slot");
    void (*const kThunks[kSlots])() = { cm_thunk0, cm_thunk1, cm_thunk2, cm_thunk3, cm_thunk4 };

    Settings g_set;
    std::wstring g_dir;
    std::atomic<bool> g_stop{false};
    std::atomic<bool> g_hooked[kSlots];
    std::atomic<long> g_calls[kSlots];
    HANDLE g_worker = nullptr, g_event = nullptr;

    // Climb begin/end events handed from the game thread to the worker.
    struct Ev { uintptr_t self; int kind; DWORD tick; };
    constexpr unsigned kRing = 64;
    Ev g_ring[kRing];
    std::atomic<unsigned> g_head{0}, g_tail{0};
    std::atomic<long> g_dropped{0};
    std::atomic<long> g_climbDepth{0};

    void Post(uintptr_t self, int kind)
    {
        unsigned h = g_head.load(std::memory_order_relaxed);
        if (h - g_tail.load(std::memory_order_acquire) >= kRing) { g_dropped++; return; }
        g_ring[h % kRing] = { self, kind, GetTickCount() };
        g_head.store(h + 1, std::memory_order_release);
        if (g_event) SetEvent(g_event);
    }

    std::wstring IniPath() { return g_dir + L"ClimbmodASI.ini"; }
    int IniInt(const wchar_t* key, int def)
    {
        return (int)GetPrivateProfileIntW(L"climbmod", key, def, IniPath().c_str());
    }
    void ReadSettings()
    {
        g_set.enabled        = IniInt(L"Enabled", 1) != 0;
        g_set.logLevel       = IniInt(L"LogLevel", 1);
        g_set.hookPointClimb = IniInt(L"HookPointClimb", 1) != 0;
        g_set.equipScan      = IniInt(L"Probe", 1) != 0;
        g_set.maxScans       = IniInt(L"MaxProbes", 12);
        g_set.nodeBudget     = IniInt(L"ScanNodeBudget", 600);
        g_set.animSwap       = IniInt(L"AnimSwap", 0) != 0;
        g_set.keepAxesDrawn  = IniInt(L"KeepAxesDrawn", 0) != 0;
        if (g_set.maxScans < 0) g_set.maxScans = 0;
        if (g_set.maxScans > 64) g_set.maxScans = 64;
        if (g_set.nodeBudget < 50) g_set.nodeBudget = 50;
        if (g_set.nodeBudget > 4000) g_set.nodeBudget = 4000;
    }

    // ---- fail-closed identity gate -----------------------------------------
    bool IdentityOk(char* why, size_t n)
    {
        const auto& g = mem::Game();
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(g.base);
        auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(g.base + dos->e_lfanew);
        for (const BuildDef* b : kBuilds)
            if (nt->FileHeader.TimeDateStamp == b->timeDateStamp && nt->OptionalHeader.SizeOfImage == b->sizeOfImage &&
                nt->OptionalHeader.CheckSum == b->checkSum)
            {
                g_b = b;
                if (b->known)   // layout-identical structs; see build_info.h / mem.h
                    mem::SetKnownVtables(reinterpret_cast<const mem::KnownVtable*>(b->known), b->nKnown);
                return true;
            }
        snprintf(why, n, "PE identity TimeDateStamp=%08lX SizeOfImage=%08lX CheckSum=%08lX matches neither "
                 "exe 1.0.0.4014 (%08X/%08X/%08X), 1.0.0.3850 (%08X/%08X/%08X) nor 1.0.0.3732 (%08X/%08X/%08X)",
                 (unsigned long)nt->FileHeader.TimeDateStamp, (unsigned long)nt->OptionalHeader.SizeOfImage,
                 (unsigned long)nt->OptionalHeader.CheckSum, k4014.timeDateStamp, k4014.sizeOfImage, k4014.checkSum, k3850.timeDateStamp, k3850.sizeOfImage, k3850.checkSum,
                 k3732.timeDateStamp, k3732.sizeOfImage, k3732.checkSum);
        return false;
    }
    bool VtableOk(const Vt& v)
    {
        const char* name = mem::RttiOfVtable(mem::Game().base + v.rva);
        return name && strcmp(name, v.rtti) == 0;
    }

    // ---- hooks ---------------------------------------------------------------
    uintptr_t SlotAddr(unsigned i) { return mem::Game().base + g_b->pointClimb.rva + 8u * kSlotIndex[i]; }

    int InstallHooks()
    {
        int ok = 0;
        for (unsigned i = 0; i < kSlots; ++i)
        {
            const uintptr_t expect = mem::Game().base + g_b->slotRva[i];
            cm_orig[i] = expect;
            if (!mem::SwapPointer(SlotAddr(i), expect, reinterpret_cast<uintptr_t>(kThunks[i])))
            {
                uintptr_t cur = 0; mem::Get(SlotAddr(i), cur);
                LOGI("[hook] PointClimb slot %u (%s) NOT hooked: holds %p, expected game+0x%X. Another mod "
                     "may own it; leaving it alone.", kSlotIndex[i], kSlotLabel[i],
                     (void*)cur, g_b->slotRva[i]);
                continue;
            }
            g_hooked[i] = true; ++ok;
            LOGV("[hook] PointClimb slot %u (%s) -> thunk %u", kSlotIndex[i], kSlotLabel[i], i);
        }
        return ok;
    }
    void RemoveHooks()
    {
        for (unsigned i = 0; i < kSlots; ++i)
            if (g_hooked[i].exchange(false))
                mem::SwapPointer(SlotAddr(i), reinterpret_cast<uintptr_t>(kThunks[i]), cm_orig[i]);
    }
}
}

// Game thread. Must stay tiny and never fail: count, and hand begin/end to the worker.
extern "C" void cm_on_slot(unsigned idx, uintptr_t self)
{
    using namespace cm;
    if (idx >= kSlots) return;
    g_calls[idx].fetch_add(1, std::memory_order_relaxed);
    const unsigned slot = cm::build::kSlotIndex[idx];
    if (slot == 7) { g_climbDepth++; Post(self, 7); }
    else if (slot == 8) { g_climbDepth--; Post(self, 8); }
}

namespace cm
{
namespace
{
    // ======================================================================
    // Census helpers (from 0.1.3-diag). Worker thread only; every game read goes through
    // mem::Read (VirtualQuery + ReadProcessMemory), so a stale pointer fails the
    // read instead of faulting. Nothing is written to the game.
    //
    //  [inv]   deep walk of ClientInventoryActorComponent: every item-key-like
    //          dword (1000000..2099999) with count + sample path, climbmod keys
    //          1990000/1/2 with context, and what changed since the last session
    //          (so carrying different gear between climbs shows up directly).
    //  [equip] item-key-like dwords in the equip component (in-hand item).
    //  [state] subtree snapshots of ctrl/move/stat on the wall (x2) and off it
    //          (x2): small-int fields stable on the wall that differ off it
    //          (anim node / move mode / stow), and values that fall while on
    //          the wall and rise again off it (stamina candidates).
    // ======================================================================
    bool IsKey(uint32_t v) { return v == kItemAxeAdze || v == kItemAxeHammer || v == kItemBoots; }
    bool KeyLike(uint32_t v) { return v >= 1000000u && v < 2100000u; }
    std::string Short(const char* r) { return r ? std::string(r + 4, strcspn(r + 4, "@")) : std::string("?"); }

    size_t ReadUpTo(uintptr_t a, uint8_t* out, size_t want)
    {
        for (size_t n = want; n >= 0x40; n /= 2) if (mem::Read(a, out, n)) return n;
        return 0;
    }

    struct Blk { std::string chain; uintptr_t addr; std::vector<uint8_t> d; };

    // Bounded BFS below root over every plausible heap pointer (typed or raw).
    std::vector<Blk> Walk(uintptr_t root, const char* rootName, int maxDepth, size_t maxBlocks, size_t blockSize, size_t rootSize)
    {
        std::vector<Blk> out;
        if (!root) return out;
        struct N { uintptr_t a; int d; std::string chain; };
        std::vector<N> q{ { root, 0, rootName } };
        std::unordered_set<uintptr_t> seen{ root };
        std::vector<uint8_t> buf(std::max(blockSize, rootSize));
        for (size_t qi = 0; qi < q.size() && out.size() < maxBlocks && !g_stop; ++qi)
        {
            const N nd = q[qi];
            const size_t n = ReadUpTo(nd.a, buf.data(), nd.d == 0 ? rootSize : blockSize);
            if (!n) continue;
            out.push_back({ nd.chain, nd.a, std::vector<uint8_t>(buf.begin(), buf.begin() + n) });
            if (nd.d >= maxDepth) continue;
            for (size_t o = 0; o + 8 <= n; o += 8)
            {
                uintptr_t p; memcpy(&p, buf.data() + o, 8);
                if (!mem::PlausibleHeap(p) || mem::InImage(p) || !seen.insert(p).second) continue;
                const char* r = mem::RttiOfObject(p);
                if (r && (strstr(r, "UIGamePlay") || strstr(r, "hk") || strstr(r, "Actor@") || strstr(r, "Lock") ||
                          strstr(r, "SceneObject") || strstr(r, "ActorComponent@"))) continue; // stay inside this component
                char t[24]; snprintf(t, sizeof t, "+0x%zX>", o);
                q.push_back({ p, nd.d + 1, nd.chain + t + (r ? Short(r) : std::string("[raw]")) });
            }
        }
        return out;
    }

    struct Comps { uintptr_t actor = 0, equip = 0, inv = 0, ctrl = 0, arr = 0; std::string invPath, equipPath; uintptr_t stat[3] = {}; int nStat = 0; };

    Comps FindComps(uintptr_t self, bool logList)
    {
        Comps c;
        mem::Get(self + g_b->ownerOffset, c.ctrl);
        mem::Get(self + 0x20, c.actor);
        uintptr_t arr = 0; uint32_t cnt = 0;
        mem::Get(c.actor + 0x68, arr); mem::Get(c.actor + 0x70, cnt); c.arr = arr;
        if (logList) LOGI("[probe] actor=[climb+0x20]=%p (%s) components=[actor+0x68]=%p count?=[actor+0x70]=%u",
                          (void*)c.actor, Short(mem::RttiOfObject(c.actor)).c_str(), (void*)arr, cnt);
        for (unsigned i = 0; i < 96; ++i)
        {
            uintptr_t p = 0; if (!mem::Get(arr + 8u * i, p)) break;
            const char* r = mem::RttiOfObject(p);
            if (logList && mem::PlausibleHeap(p))
            {
                uintptr_t vt = 0; mem::Get(p, vt);
                if (mem::InImage(vt)) LOGI("[comps] actor+0x68>[+0x%X] vtable game+0x%llX%s%s", 8u * i, (unsigned long long)(vt - mem::Game().base), r ? " " : "", r ? Short(r).c_str() : "");
            }
            if (!r) { if (i >= cnt && cnt) break; continue; }
            if (logList) LOGI("[probe]   comp[%u] actor+0x68>[+0x%X] = %s", i, 8u * i, Short(r).c_str());
            char path[64]; snprintf(path, sizeof path, "climb+0x20>actor+0x68>[+0x%X]", 8u * i);
            if (!c.equip && strstr(r, "EquipSlotActorComponent")) { c.equip = p; c.equipPath = path; }
            if (!c.inv && strstr(r, "InventoryActorComponent")) { c.inv = p; c.invPath = path; }
            if (c.nStat < 3 && (strstr(r, "Stat") || strstr(r, "Status")) && strstr(r, "Component")) c.stat[c.nStat++] = p;
        }
        // 4014 (no RTTI beyond the pinned tables): fixed slots proven by the 0.1.8 log.
        if (!c.inv) { mem::Get(arr + 0xB8, c.inv); c.invPath = "actor+0x68>[+0xB8] (fixed)"; }
        if (!c.equip) { mem::Get(arr + 0x38, c.equip); c.equipPath = "actor+0x68>[+0x38] (fixed)"; }
        if (!c.nStat) { mem::Get(arr + 0x20, c.stat[0]); if (c.stat[0]) c.nStat = 1; }
        if (!c.inv)
        {
            // Bounded typed walk from actor and climb object for an inventory component.
            struct N { uintptr_t a; int d; std::string path; };
            std::vector<N> q{ { c.actor, 0, "climb+0x20" }, { self, 0, "climb" } };
            std::vector<uintptr_t> seen{ c.actor, self };
            static uint8_t buf[0x800];
            for (size_t qi = 0; qi < q.size() && q.size() < 2500 && !c.inv; ++qi)
            {
                const N nd = q[qi]; const size_t n = ReadUpTo(nd.a, buf, 0x800); if (!n) continue;
                for (size_t o = 8; o + 8 <= n; o += 8)
                {
                    uintptr_t p; memcpy(&p, buf + o, 8);
                    if (!mem::PlausibleHeap(p) || mem::InImage(p)) continue;
                    bool dup = false; for (auto s : seen) if (s == p) { dup = true; break; } if (dup) continue; seen.push_back(p);
                    const char* r = mem::RttiOfObject(p); if (!r) continue;
                    char t[24]; snprintf(t, sizeof t, "+0x%zX>", o);
                    std::string path = nd.path + t + Short(r);
                    if (strstr(r, "InventoryActorComponent")) { c.inv = p; c.invPath = path; break; }
                    if (nd.d < 4 && !strstr(r, "UIGamePlay")) q.push_back({ p, nd.d + 1, path });
                }
            }
        }
        return c;
    }

    // ---- [census] heap-wide count of the climbmod item keys ------------------------
    // ItemInfo rows for 1990000/1/2 live in loaded game data whether or not the player
    // carries them; inventory entries are extra copies. So the per-key hit count and
    // which addresses appear/disappear between climbs (with different gear carried)
    // is a direct, walk-independent presence signal. Read-only, worker thread.
    struct Census { std::vector<uintptr_t> hits[3]; double mb = 0; DWORD ms = 0; bool truncated = false; };

    template <class F> void ForEachRwRegion(F&& f, DWORD budgetMs, bool& truncated)
    {
        const auto& g = mem::Game();
        // Own VirtualAlloc region, so skipping "our" memory skips exactly this buffer.
        struct Buf { uint8_t* p; size_t n; uint8_t* data() { return p; } size_t size() const { return n; } };
        static Buf buf{ (uint8_t*)VirtualAlloc(nullptr, 1u << 20, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE), 1u << 20 };
        if (!buf.p) { truncated = true; return; }
        const DWORD t0 = GetTickCount();
        uintptr_t a = 0x10000;
        MEMORY_BASIC_INFORMATION mbi;
        while (a < 0x00007FFFFFFF0000ull && VirtualQuery((void*)a, &mbi, sizeof mbi) && !g_stop)
        {
            const uintptr_t base = (uintptr_t)mbi.BaseAddress, end = base + mbi.RegionSize;
            const DWORD prot = mbi.Protect & 0xFF;
            const bool rw = prot == PAGE_READWRITE || prot == PAGE_WRITECOPY || prot == PAGE_EXECUTE_READWRITE;
            const bool inImage = base >= g.base && base < g.base + g.size;
            // Never count our own scratch: the read buffer and this thread's stack.
            const uintptr_t me = (uintptr_t)&mbi, bp = (uintptr_t)buf.data();
            const bool ours = (me >= base && me < end) || (bp + buf.size() > base && bp < end);
            const bool slow = (mbi.Protect & (PAGE_NOCACHE | PAGE_WRITECOMBINE)) != 0; // GPU/uncached mappings
            if (mbi.State == MEM_COMMIT && rw && !(mbi.Protect & PAGE_GUARD) && !inImage && !ours && !slow)
                for (uintptr_t p = base; p < end; p += buf.size())
                {
                    const size_t n = (size_t)std::min<uintptr_t>(buf.size(), end - p);
                    if (mem::Read(p, buf.data(), n)) f(p, buf.data(), n);
                    if (GetTickCount() - t0 > budgetMs) { truncated = true; return; }
                }
            a = end;
        }
    }

    Census TakeCensus()
    {
        Census c; const DWORD t0 = GetTickCount();
        ForEachRwRegion([&](uintptr_t p, const uint8_t* d, size_t n) {
            c.mb += n / 1048576.0;
            for (size_t o = 0; o + 4 <= n; o += 4)
            {
                uint32_t v; memcpy(&v, d + o, 4);
                if (v - kItemAxeAdze <= 2u) { auto& h = c.hits[v - kItemAxeAdze]; if (h.size() < 512) h.push_back(p + o); }
            }
        }, 25000, c.truncated);
        c.ms = GetTickCount() - t0;
        return c;
    }

    // ======================================================================
    // 0.1.9-diag probes (exe 1.0.0.4014 has no RTTI, so nothing below needs class names).
    //  [comps]  every component in [actor+0x68] with its vtable as game+RVA (static mapping later).
    //  [census] once per launch: where the ItemInfo rows of 1990000/1/2 live and their runtime row index.
    //  [inv]    structural walk of the inventory component (pointer / array / count), matching our
    //           items by u32 key, by u32 runtime row index, or by a pointer into the item's row.
    //  [anim]   climb-state fields the 4014 PointClimb code touches (static RE), per second on the wall.
    //  [watch]  1 Hz snapshots of status / control / climb-touched components on the wall and for
    //           10 s on the ground afterwards; at the end only the fields that behave like stamina
    //           (fall on the wall, rise on the ground) or like climb/animation state are logged.
    // ======================================================================
    struct RecInfo { uint32_t row[3] = { 0x1B9C, 0x1B9D, 0x1B9E }; bool rowFromCensus[3] = {}; std::vector<uintptr_t> recs[3]; bool have = false; };
    RecInfo g_rec;

    void CensusOnce(int sess)
    {
        if (g_rec.have) return;
        Census c = TakeCensus();
        g_rec.have = true;
        LOGI("[census %d] scanned %.0f MB in %lu ms%s: 1990000 x%zu, 1990001 x%zu, 1990002 x%zu", sess, c.mb, (unsigned long)c.ms,
             c.truncated ? " (TRUNCATED)" : "", c.hits[0].size(), c.hits[1].size(), c.hits[2].size());
        for (int k = 0; k < 3; ++k)
        {
            std::map<uint32_t, int> votes;
            for (auto a : c.hits[k]) { uint32_t nx = 0; if (mem::Get(a + 4, nx) && nx >= 0x1000 && nx < 0x10000) votes[nx]++; }
            int best = 0; for (auto& v : votes) if (v.second > best) { best = v.second; g_rec.row[k] = v.first; g_rec.rowFromCensus[k] = true; }
            for (auto a : c.hits[k]) { uint32_t nx = 0; if (mem::Get(a + 4, nx) && nx == g_rec.row[k] && g_rec.recs[k].size() < 8) g_rec.recs[k].push_back(a); }
            std::string s; for (auto a : g_rec.recs[k]) { char t[24]; snprintf(t, sizeof t, " %p", (void*)a); s += t; }
            LOGI("[census %d] %u: runtime row %u (0x%X)%s, key+row copies:%s", sess, kItemAxeAdze + k, g_rec.row[k], g_rec.row[k],
                 g_rec.rowFromCensus[k] ? "" : " (fallback, not seen)", s.c_str());
        }
    }

    bool IsCompPtr(const Comps& c, uintptr_t p)
    {
        if (p == c.actor) return true;
        for (unsigned i = 0; i < 96; ++i) { uintptr_t q = 0; if (!mem::Get(c.arr + 8u * i, q)) break; if (q == p) return true; }
        return false;
    }

    void InventoryProbe(const Comps& c, int sess)
    {
        if (!c.inv) { LOGI("[inv %d] no inventory component (actor+0x68>[+0xB8]) on the climbing actor", sess); return; }
        struct N { uintptr_t a; size_t n; int d; std::string chain; };
        std::vector<N> q{ { c.inv, 0x400, 0, "inv" } };
        std::unordered_set<uintptr_t> seen{ c.inv };
        std::vector<uint8_t> buf(0x4000);
        std::unordered_set<uintptr_t> byKey[3], byRow[3], byPtr[3];
        int lines = 0; size_t nodes = 0;
        const size_t budget = (size_t)std::max(g_set.nodeBudget, 1500);
        for (size_t qi = 0; qi < q.size() && nodes < budget && !g_stop; ++qi)
        {
            const N nd = q[qi];
            const size_t n = ReadUpTo(nd.a, buf.data(), nd.n); if (!n) continue;
            ++nodes;
            for (size_t o = 0; o + 4 <= n; o += 4)
            {
                uint32_t v; memcpy(&v, buf.data() + o, 4);
                for (int k = 0; k < 3; ++k)
                {
                    const char* how = nullptr; long rel = 0;
                    if (v == kItemAxeAdze + (uint32_t)k) { if (byKey[k].insert(nd.a + o).second) how = "key"; }
                    else if (v == g_rec.row[k]) { if (byRow[k].insert(nd.a + o).second) how = "row"; }
                    else if (!(o & 7) && o + 8 <= n)
                    {
                        uintptr_t p; memcpy(&p, buf.data() + o, 8);
                        for (auto r : g_rec.recs[k]) if (p + 0x40 >= r && p <= r + 0x400) { rel = (long)(p - r); if (byPtr[k].insert(nd.a + o).second) how = "ptr"; break; }
                    }
                    if (how && lines < 40)
                    {
                        ++lines;
                        uint32_t ctx[8] = {}; mem::Read(nd.a + o - std::min<size_t>(o, 0x10), ctx, sizeof ctx);
                        LOGI("[inv %d] %u by %s%s at %s+0x%zX (%p)%s%lX ctx %08X %08X %08X %08X | %08X %08X %08X %08X", sess, kItemAxeAdze + k, how,
                             "", nd.chain.c_str(), o, (void*)(nd.a + o), how[0] == 'p' ? (rel >= 0 ? " ->rec+0x" : " ->rec-0x") : " ", how[0] == 'p' ? (unsigned long)(rel >= 0 ? rel : -rel) : 0ul,
                             ctx[0], ctx[1], ctx[2], ctx[3], ctx[4], ctx[5], ctx[6], ctx[7]);
                    }
                }
            }
            if (nd.d >= 4) continue;
            for (size_t o = 0; o + 8 <= n && nd.n <= 0x400; o += 8)
            {
                uintptr_t x; memcpy(&x, buf.data() + o, 8);
                if (!mem::PlausibleHeap(x) || mem::InImage(x) || IsCompPtr(c, x) || !seen.insert(x).second) continue;
                // pointer followed by a small count: treat as an array and read more of it
                uint32_t cnt = 0; if (o + 12 <= n) memcpy(&cnt, buf.data() + o + 8, 4);
                size_t want = 0x200;
                if (cnt >= 1 && cnt <= 4096) want = std::min<size_t>(std::max<size_t>(0x200, (size_t)cnt * 0x40), 0x4000);
                char t[40]; snprintf(t, sizeof t, "+0x%zX>%s", o, want > 0x200 ? "[arr]" : "");
                q.push_back({ x, want, nd.d + 1, nd.chain + t });
            }
        }
        LOGI("[inv %d] presence (distinct hits) adze key/row/ptr=%zu/%zu/%zu hammer=%zu/%zu/%zu crampons=%zu/%zu/%zu (walked %zu blocks%s)", sess,
             byKey[0].size(), byRow[0].size(), byPtr[0].size(), byKey[1].size(), byRow[1].size(), byPtr[1].size(),
             byKey[2].size(), byRow[2].size(), byPtr[2].size(), nodes, nodes >= budget ? ", budget hit" : "");
    }

    // ---- [anim] fields read/written by PointClimb begin/end on 4014 (tools/re static pass) ------
    struct AnimState { uint8_t kind = 0, kind2 = 0, b298 = 0, b299 = 0, b29a = 0, b2b4 = 0, flagB8 = 0; uint32_t d210 = 0, d90 = 0; int32_t equip40 = 0; uint64_t c1a0_6f0 = 0, c1a0 = 0; };
    AnimState ReadAnim(const Comps& c, uintptr_t self)
    {
        AnimState s;
        mem::Get(self + 0x2c, s.kind); mem::Get(self + 0x2d, s.kind2);
        mem::Get(self + 0x298, s.b298); mem::Get(self + 0x299, s.b299); mem::Get(self + 0x29a, s.b29a); mem::Get(self + 0x2b4, s.b2b4);
        mem::Get(self + 0x210, s.d210);
        uintptr_t move = 0, sub = 0; mem::Get(c.ctrl + 0x140, move); mem::Get(move + 0x2E1, sub);
        mem::Get(sub + 0xB8, s.flagB8); mem::Get(sub + 0x90, s.d90);
        mem::Get(c.equip + 0x40, s.equip40);
        mem::Get(c.arr + 0x1A0, s.c1a0); mem::Get(s.c1a0 + 0x6F0, s.c1a0_6f0);
        return s;
    }
    void LogAnim(const char* when, const Comps& c, uintptr_t self)
    {
        const AnimState s = ReadAnim(c, self);
        LOGI("[anim] %s climb+0x2c kind=%u +0x2d=%u +0x298..29a=%u/%u/%u +0x2b4=%u +0x210=%u | [[ctrl+0x140]+0x2E1]+0xB8=%u +0x90=%u | equip+0x40=%d | comp+0x1A0=%p +0x6F0=%llX",
             when, s.kind, s.kind2, s.b298, s.b299, s.b29a, s.b2b4, s.d210, s.flagB8, s.d90, s.equip40, (void*)s.c1a0, (unsigned long long)s.c1a0_6f0);
    }

    // ---- [watch] wall-vs-ground field differ ---------------------------------------------
    struct WRoot { std::string name; uintptr_t a; size_t n; };
    struct WSample { bool wall; std::vector<std::vector<uint8_t>> d; };
    std::vector<WRoot> g_roots; std::vector<WSample> g_samples;

    void AddRoot(const std::string& name, uintptr_t a, size_t n)
    {
        if (!mem::PlausibleHeap(a) || g_roots.size() >= 48) return;
        for (auto& r : g_roots) if (r.a == a) return;
        g_roots.push_back({ name, a, n });
    }
    void BuildRoots(const Comps& c, uintptr_t self)
    {
        g_roots.clear(); g_samples.clear();
        AddRoot("climb", self, 0x300);
        uintptr_t st = c.nStat ? c.stat[0] : 0;
        if (!st) mem::Get(c.arr + 0x20, st);
        AddRoot("status", st, 0x800);
        uint8_t sb[0x200] = {};
        int kids = 0;
        if (mem::Read(st, sb, sizeof sb))
            for (size_t o = 8; o < sizeof sb && kids < 20; o += 8)
            {
                uintptr_t p; memcpy(&p, sb + o, 8);
                if (mem::InImage(p) || IsCompPtr(c, p)) continue;
                if (!mem::PlausibleHeap(p)) continue; ++kids; char t[32]; snprintf(t, sizeof t, "status+0x%zX>", o); AddRoot(t, p, 0x400);
            }
        AddRoot("ctrl", c.ctrl, 0x400);
        uintptr_t move = 0, sub = 0; mem::Get(c.ctrl + 0x140, move); mem::Get(move + 0x2E1, sub);
        AddRoot("ctrl+0x140>", move, 0x400); AddRoot("ctrl+0x140>+0x2E1>", sub, 0x200);
        AddRoot("equip", c.equip, 0x400);
        static const uint32_t comps[] = { 0x1A0, 0x30, 0x58, 0x60, 0x70, 0x80, 0x88 };
        for (uint32_t o : comps) { uintptr_t p = 0; mem::Get(c.arr + o, p); char t[32]; snprintf(t, sizeof t, "comp+0x%X", o); AddRoot(t, p, 0x800); }
    }
    void TakeSample(bool wall)
    {
        if (g_roots.empty() || g_samples.size() >= 40) return;
        WSample s; s.wall = wall;
        for (auto& r : g_roots) { std::vector<uint8_t> v(r.n); if (!mem::Read(r.a, v.data(), r.n)) v.clear(); s.d.push_back(std::move(v)); }
        g_samples.push_back(std::move(s));
    }
    void Analyze(int sess)
    {
        std::vector<const WSample*> W, G;
        for (auto& s : g_samples) (s.wall ? W : G).push_back(&s);
        if (W.size() < 2 || G.size() < 2) { LOGI("[watch %d] not enough samples (wall %zu, ground %zu): hold the wall 3 s+ and stand 8 s+", sess, W.size(), G.size()); g_samples.clear(); return; }
        struct Cand { double score; std::string line; };
        std::vector<Cand> stam, state, moving;
        for (size_t ri = 0; ri < g_roots.size(); ++ri)
        {
            auto ok = [&](const WSample* s) { return s->d[ri].size() == g_roots[ri].n; };
            bool all = true; for (auto s : W) all &= ok(s); for (auto s : G) all &= ok(s); if (!all) continue;
            const size_t n = g_roots[ri].n;
            for (size_t o = 0; o + 4 <= n; o += 4)
            {
                auto u = [&](const WSample* s) { uint32_t v; memcpy(&v, s->d[ri].data() + o, 4); return v; };
                auto isPtrHalf = [&](const WSample* s) { size_t b = o & ~(size_t)7; if (b + 8 > n) return false; uintptr_t p; memcpy(&p, s->d[ri].data() + b, 8); return mem::PlausibleHeap(p) || mem::InImage(p); };
                if (isPtrHalf(W[0]) || isPtrHalf(G.back())) continue;
                // stamina-like: float or int, falls on the wall, rises on the ground
                for (int asFloat = 1; asFloat >= 0; --asFloat)
                {
                    auto val = [&](const WSample* s) { uint32_t v = u(s); if (asFloat) { float f; memcpy(&f, &v, 4); return (double)f; } return (double)(int32_t)v; };
                    bool good = true; int dec = 0, inc = 0;
                    for (auto s : W) { double v = val(s); if (!(v == v) || std::fabs(v) < 0.5 || std::fabs(v) > 1e7) good = false; }
                    for (auto s : G) { double v = val(s); if (!(v == v) || std::fabs(v) < 0.5 || std::fabs(v) > 1e7) good = false; }
                    if (!good) continue;
                    for (size_t i = 1; i < W.size(); ++i) { double a = val(W[i - 1]), b = val(W[i]); if (b < a) ++dec; else if (b > a) good = false; }
                    for (size_t i = 1; i < G.size(); ++i) { double a = val(G[i - 1]), b = val(G[i]); if (b > a) ++inc; else if (b < a) good = false; }
                    if (!good || !dec || !inc) continue;
                    const double w0 = val(W.front()), w1 = val(W.back()), g0 = val(G.front()), g1 = val(G.back());
                    char t[256]; snprintf(t, sizeof t, "%s+0x%zX %s wall %g->%g (%d drops) ground %g->%g (%d rises)", g_roots[ri].name.c_str(), o,
                                          asFloat ? "f32" : "i32", w0, w1, dec, g0, g1, inc);
                    stam.push_back({ (w0 - w1) / std::fabs(w0) + (g1 - g0) / std::fabs(g1) + 0.1 * (dec + inc), t });
                }
                // state-like: one value all wall, another all ground
                const uint32_t wv = u(W[0]), gv = u(G.back());
                bool cw = true, cg = true; for (auto s : W) cw &= u(s) == wv; size_t gs = G.size() > 2 ? 1 : 0;
                for (size_t i = gs; i < G.size(); ++i) cg &= u(G[i]) == gv;
                if (cw && cg && wv != gv && state.size() < 400)
                {
                    char t[160]; snprintf(t, sizeof t, "%s+0x%zX wall=%u (0x%X) ground=%u (0x%X)", g_roots[ri].name.c_str(), o, wv, wv, gv, gv);
                    state.push_back({ (double)ri, t });
                }
                // changes while on the wall between a few values (animation node / clip / phase ids)
                std::vector<uint32_t> dv; for (auto s : W) { uint32_t v = u(s); if (std::find(dv.begin(), dv.end(), v) == dv.end()) dv.push_back(v); }
                if (dv.size() >= 2 && dv.size() <= 6 && dv.size() < W.size() && moving.size() < 400)
                {
                    float f; memcpy(&f, &dv[0], 4);
                    if (f == f && std::fabs(f) > 1e-3f && std::fabs(f) < 1e6f) continue; // plain floats (positions, timers) are noise here
                    std::string t = g_roots[ri].name + "+0x"; char h[16]; snprintf(h, sizeof h, "%zX:", o); t += h;
                    for (auto s : W) { snprintf(h, sizeof h, " %X", u(s)); t += h; }
                    moving.push_back({ (double)ri, t });
                }
            }
        }
        std::sort(stam.begin(), stam.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
        LOGI("[watch %d] %zu wall + %zu ground samples over %zu blocks: %zu stamina-like, %zu wall/ground state, %zu changing on wall", sess, W.size(), G.size(),
             g_roots.size(), stam.size(), state.size(), moving.size());
        for (size_t i = 0; i < stam.size() && i < 12; ++i) LOGI("[watch %d] STAMINA? %s", sess, stam[i].line.c_str());
        for (size_t i = 0; i < state.size() && i < 30; ++i) LOGI("[watch %d] STATE %s", sess, state[i].line.c_str());
        for (size_t i = 0; i < moving.size() && i < 16; ++i) LOGI("[watch %d] ONWALL %s", sess, moving[i].line.c_str());
        g_samples.clear();
    }

    // ---- worker --------------------------------------------------------------
    DWORD WINAPI Worker(LPVOID)
    {
        constexpr unsigned kU2 = 1; // index of update2 in kSlotLabel
        DWORD lastSummary = GetTickCount(), lastU2Change = 0, sessStart = 0, endedAt = 0, lastTrack = 0;
        long prev[kSlots] = {}, lastU2 = 0;
        bool climbing = false, probedThis = false, haveComps = false, pendingAnalyze = false, watching = false;
        int sess = 0, grabs = 0, probed = 0;
        uintptr_t self = 0;
        Comps comps;
        while (!g_stop)
        {
            WaitForSingleObject(g_event, 100);
            const DWORD now = GetTickCount();
            const long u2 = g_calls[kU2].load();
            if (u2 != lastU2) { lastU2 = u2; lastU2Change = now; }
            while (g_tail.load(std::memory_order_acquire) != g_head.load(std::memory_order_acquire))
            {
                unsigned t = g_tail.load(std::memory_order_relaxed);
                Ev e = g_ring[t % kRing];
                g_tail.store(t + 1, std::memory_order_release);
                if (e.kind == 7)
                {
                    self = e.self; ++grabs; lastU2Change = now;
                    if (!climbing)
                    {
                        if (pendingAnalyze) { Analyze(sess); pendingAnalyze = false; }
                        climbing = true; ++sess; grabs = 1; sessStart = e.tick; probedThis = false; watching = false;
                        LOGI("[test] climb %d begin (probe %d of MaxProbes=%d) this=%p", sess, std::min(probed + 1, g_set.maxScans), g_set.maxScans, (void*)e.self);
                    }
                    else LOGV("[climb] grab/begin #%d this=%p", grabs, (void*)e.self);
                }
                else LOGV("[climb] PointClimb end this=%p", (void*)e.self);
            }
            if (climbing && !probedThis && now - sessStart >= 600)
            {
                probedThis = true;
                comps = FindComps(self, !haveComps); haveComps = true;
                LogAnim("begin+0.6s", comps, self);
                if (g_set.equipScan && probed < g_set.maxScans)
                {
                    ++probed; watching = true;
                    BuildRoots(comps, self);
                    CensusOnce(sess);
                    InventoryProbe(comps, sess);
                }
            }
            if (climbing && now - lastU2Change > 1500)
            {
                climbing = false; endedAt = now;
                LOGI("[test] climb %d end: %lu ms on the wall, %d grab(s)", sess, (unsigned long)(lastU2Change - sessStart), grabs);
                if (haveComps) LogAnim("end+1.5s", comps, self);
                pendingAnalyze = watching;
            }
            if (haveComps && now - lastTrack >= 1000 && (climbing || now - endedAt < 10000))
            {
                lastTrack = now;
                if (watching) TakeSample(climbing);
                if (climbing && probedThis) LogAnim("wall", comps, self);
            }
            if (pendingAnalyze && !climbing && now - endedAt >= 10000) { Analyze(sess); pendingAnalyze = false; LOGI("[test] climb %d done: you can start the next climb", sess); }
            if (now - lastSummary >= 10000)
            {
                lastSummary = now;
                bool any = false; char line[256]; int p = 0;
                for (unsigned i = 0; i < kSlots; ++i)
                {
                    long c = g_calls[i].load(); if (c != prev[i]) any = true;
                    p += snprintf(line + p, sizeof line - p, " %s=%ld", kSlotLabel[i], c - prev[i]);
                    prev[i] = c;
                }
                if (any) LOGV("[calls/10s]%s dropped=%ld", line, g_dropped.load());
            }
        }
        return 0;
    }
}

void Start(HMODULE self)
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(self, path, MAX_PATH);
    g_dir = path; g_dir.resize(g_dir.find_last_of(L"\\/") + 1);

    // Only the game itself. crashpad_handler.exe loads ASIs too.
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    const wchar_t* leaf = wcsrchr(exe, L'\\'); leaf = leaf ? leaf + 1 : exe;
    if (_wcsicmp(leaf, L"CrimsonDesert.exe") != 0) return;

    ReadSettings();
    log::Open((g_dir + L"ClimbmodASI.log").c_str(), g_set.logLevel);
    LOGI("[mod] Climbmod ASI %s (accepts exe 1.0.0.4014, 1.0.0.3850 and 1.0.0.3732 only). LogLevel=%d Enabled=%d HookPointClimb=%d "
         "Probe=%d MaxProbes=%d AnimSwap=%d KeepAxesDrawn=%d", kVersion, g_set.logLevel, g_set.enabled, g_set.hookPointClimb,
         g_set.equipScan, g_set.maxScans, g_set.animSwap, g_set.keepAxesDrawn);
    {
        // DMM may leave an older INI next to a newer ASI (or the reverse); say so loudly.
        char head[160] = {}; FILE* f = _wfopen(IniPath().c_str(), L"rb");
        if (f) { fread(head, 1, sizeof head - 1, f); fclose(f); }
        if (!strstr(head, kVersion))
            LOGI("[mod] WARNING: ClimbmodASI.ini next to this ASI is not the %s INI (stale deploy?). Defaults are used for missing keys.", kVersion);
    }
    if (!g_set.enabled) { LOGI("[mod] Enabled=0, doing nothing."); return; }

    char why[256];
    if (!IdentityOk(why, sizeof why)) { LOGI("[mod] unknown game build, doing nothing: %s", why); return; }
    LOGI("[mod] game build recognised: %s", g_b->label);
    const Vt checks[] = { g_b->pointClimb, g_b->ladderClimb, g_b->clientEquipSlot, g_b->commonEquipSlot, g_b->serverEquipSlot, g_b->clientSkill };
    for (const auto& v : checks)
        if (!VtableOk(v)) { LOGI("[mod] vtable check failed for %s at game+0x%X, doing nothing.", v.rtti, v.rva); return; }
    LOGI(g_b->known ? "[mod] build identity and 6 vtables verified (no RTTI in this build: pinned slot values)." : "[mod] build identity and 6 RTTI vtables verified.");

    if (g_set.animSwap || g_set.keepAxesDrawn)
        LOGI("[mod] AnimSwap/KeepAxesDrawn requested but this is the diagnostic build: the animation selector "
             "and hand-prop attach are not proven yet, so neither is applied. Vanilla animation is unchanged.");

    if (!g_set.hookPointClimb) { LOGI("[mod] HookPointClimb=0, nothing hooked."); return; }
    g_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_worker = CreateThread(nullptr, 0, Worker, nullptr, 0, nullptr);
    const int n = InstallHooks();
    LOGI("[mod] %d of %u PointClimbMovementMethod vtable slots observed (log-only, original always called).", n, kSlots);
}

void Stop(bool processExit)
{
    g_stop = true;
    if (!processExit)
    {
        RemoveHooks();
        if (g_event) SetEvent(g_event);
        if (g_worker) { WaitForSingleObject(g_worker, 2000); CloseHandle(g_worker); g_worker = nullptr; }
    }
    LOGI("[mod] stopping.");
    log::Close();
}
}
