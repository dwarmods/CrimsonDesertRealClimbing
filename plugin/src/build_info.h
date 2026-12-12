#pragma once
#include <cstdint>
// Every constant here was read off the exe on disk by research/pe.py,
// tools/re/port3732.py (3732) and tools/re/port_build.py (3850).
// Nothing is trusted at runtime without being re-checked against the live
// image: PE identity first (selects the table below), then the RTTI name behind
// every vtable, then every slot value we touch. Any other build: fail closed.
namespace cm::build
{
    inline constexpr const char* kVersion = "0.1.9-diag";

    struct Vt { uint32_t rva; const char* rtti; };
    // PointClimbMovementMethod slots (ICharacterMovementMethod layout):
    // 1 per-frame update, 4 second update, 6 post-update, 7 begin(bool), 8 end.
    struct Slot { unsigned index; uint32_t rva; const char* label; };
    inline constexpr unsigned kSlotCount = 5;
    inline constexpr unsigned kSlotIndex[kSlotCount] = { 1, 4, 6, 7, 8 };
    inline constexpr const char* kSlotLabel[kSlotCount] = { "update", "update2", "post_update", "begin", "end" };

    // A vtable identified without RTTI: two of its slots must hold these exact code addresses in the
    // live image (on top of the exact PE identity). Used only for builds that ship without RTTI.
    struct KnownVt { uint32_t rva; const char* rtti; unsigned s1; uint32_t r1; unsigned s2; uint32_t r2; };

    struct BuildDef
    {
        const char* label;
        uint32_t timeDateStamp, sizeOfImage, checkSum;
        Vt pointClimb, ladderClimb, clientEquipSlot, commonEquipSlot, serverEquipSlot, clientSkill;
        uint32_t slotRva[kSlotCount];
        uint32_t ownerOffset; // [this+0x18] read by begin/end on both builds
        const struct KnownVt* known; unsigned nKnown; // builds whose RTTI is stripped (4014+); nullptr otherwise
    };

    // Nov 19 2026 update, CrimsonDesert.exe 1.0.0.3732,
    // sha256 dfcf5c507d09aa0e09cf9766db866fd1e7cf513b9dd7fdc72a8f121ba2d9a9d5
    // research/port3732.py: each RTTI name still has exactly one vtable with the
    // same slot count; PointClimb slots 4/6/7/8 are instruction-identical to 3663
    // (similarity 1.0, so [this+0x18]/[this+0x20] reads are unchanged); slot 1
    // (update, never called for PointClimb in practice) was recompiled (sim 0.38)
    // but is still an override in the same position. The equip worker still reads
    // actor->[+0x68]->[+0x38] (research/port3732_layout.py).
    inline constexpr BuildDef k3732 {
        "CrimsonDesert.exe 1.0.0.3732 (Nov 19 2026 update)",
        0x6AFDC0CFu, 0x13C7E000u, 0x13787B92u,
        { 0x059A7C90u, ".?AVPointClimbMovementMethod@pa@@" },
        { 0x059A7C38u, ".?AVLadderClimbMovementMethod@pa@@" },
        { 0x059CE1D8u, ".?AVClientEquipSlotActorComponent@pa@@" },
        { 0x05D48810u, ".?AVCommonEquipSlotActorComponent@pa@@" },
        { 0x05F71898u, ".?AVServerEquipSlotActorComponent@pa@@" },
        { 0x059D53E8u, ".?AVClientSkillActorComponent@pa@@" },
        { 0x0078E400u, 0x0078ED10u, 0x0078F0C0u, 0x0078DA40u, 0x0078DE50u },
        0x18,
        nullptr, 0,
    };

    // Nov 30 2026 update (2.06 + dlc_01 line), CrimsonDesert.exe 1.0.0.3850,
    // sha256 08d72c2b1a7c938c50ff17b328b7f6719ccf84cefd58c67ae8d0e68676a4f954
    // tools/re/port_build.py (3732 -> 3850): each RTTI name still has exactly one
    // vtable with the same slot count (10/10/67/67/67/54). PointClimb slots 4/6/7
    // are instruction-identical to 3732 (sim 1.0); slot 8 (sim 0.985) and slot 1
    // (sim 0.995) differ only in member offsets of other objects (+0x1e0 -> +0x1e8,
    // a vcall 0x748 -> 0x758); both still read [this+0x18]/[this+0x20]. A masked
    // 40-instruction signature of every hooked 3732 slot hits exactly once in 3850,
    // at the same address the vtable gives. The equip worker (0x192be90, sim 0.996)
    // still reads actor->[+0x68]->[+0x38]; tools/re/port_offsets.py shows ctrl+0x140,
    // status+0x90/+0x477 and equip+0x40 still used the same number of times.
    inline constexpr BuildDef k3850 {
        "CrimsonDesert.exe 1.0.0.3850 (Nov 30 2026 update)",
        0x6B0D18E9u, 0x142F3000u, 0x13DEF4E8u,
        { 0x05B360D0u, ".?AVPointClimbMovementMethod@pa@@" },
        { 0x05B36128u, ".?AVLadderClimbMovementMethod@pa@@" },
        { 0x05B5C6B0u, ".?AVClientEquipSlotActorComponent@pa@@" },
        { 0x05ED7128u, ".?AVCommonEquipSlotActorComponent@pa@@" },
        { 0x060FDE90u, ".?AVServerEquipSlotActorComponent@pa@@" },
        { 0x05B63948u, ".?AVClientSkillActorComponent@pa@@" },
        { 0x007C7C40u, 0x007C8550u, 0x007C8900u, 0x007C7280u, 0x007C7690u },
        0x18,
        nullptr, 0,
    };

    // Dec 12 2026 update, CrimsonDesert.exe 1.0.0.4014,
    // sha256 99663eedd467a04b4c79dc1bd250003c9be49e39043eba853052efdb0c4ada8b
    // This build ships WITHOUT RTTI: only ~100 type names are left and vtables sit back to back with no
    // COL pointer in front, so the RTTI check cannot work. tools/re/port_nortti.py found every vtable by
    // masked signatures of the 3850 slot functions (each a unique hit) and a pointer vote: all sampled
    // slots of each table agree. PointClimb slots 6/7 are instruction-identical (sim 1.0), slot 1 0.998,
    // slot 8 0.991 (all still read [this+0x18]/[this+0x20]); slot 4 (update2) was recompiled (sim 0.65);
    // the hooks are pass-through, so this only affects what the log can tell. Equip worker 0x1955a30
    // (sim 1.0) still reads actor->[+0x68]->[+0x38]. Instead of RTTI, kKnown4014 pins two slot values per
    // vtable; mem::RttiOfVtable falls back to this table so the component census still finds names.
    inline constexpr KnownVt kKnown4014[] = {
        { 0x05B82DD0u, ".?AVPointClimbMovementMethod@pa@@",           6, 0x007E3650u,  7, 0x007E2030u },
        { 0x05B82D80u, ".?AVLadderClimbMovementMethod@pa@@",          1, 0x007DDF70u,  8, 0x007DDE90u },
        { 0x05BA5598u, ".?AVClientEquipSlotActorComponent@pa@@",     11, 0x00B1E0C0u, 53, 0x00B3C810u },
        { 0x05EDD2A8u, ".?AVCommonEquipSlotActorComponent@pa@@",     42, 0x023E5E40u, 55, 0x023E8510u },
        { 0x060E1F88u, ".?AVServerEquipSlotActorComponent@pa@@",     13, 0x02F2D820u, 19, 0x02F2DBD0u },
        { 0x05BABD78u, ".?AVClientSkillActorComponent@pa@@",         31, 0x00BBCEA0u, 40, 0x00BC0BB0u },
        { 0x05BA66E8u, ".?AVClientInventoryActorComponent@pa@@",     40, 0x00B6CE40u, 44, 0x00B6E430u },
        { 0x05B791A0u, ".?AVClientStatusActorComponent@pa@@",        19, 0x00765340u, 22, 0x00765A70u },
        { 0x05B9E7E0u, ".?AVClientCharacterControlActorComponent@pa@@", 16, 0x009CA190u, 24, 0x009CA660u },
    };
    inline constexpr BuildDef k4014 {
        "CrimsonDesert.exe 1.0.0.4014 (Dec 12 2026 update, no RTTI)",
        0x6B1B65C1u, 0x1349D000u, 0x12F92E0Cu,
        { 0x05B82DD0u, ".?AVPointClimbMovementMethod@pa@@" },
        { 0x05B82D80u, ".?AVLadderClimbMovementMethod@pa@@" },
        { 0x05BA5598u, ".?AVClientEquipSlotActorComponent@pa@@" },
        { 0x05EDD2A8u, ".?AVCommonEquipSlotActorComponent@pa@@" },
        { 0x060E1F88u, ".?AVServerEquipSlotActorComponent@pa@@" },
        { 0x05BABD78u, ".?AVClientSkillActorComponent@pa@@" },
        { 0x007E29F0u, 0x007E3300u, 0x007E3650u, 0x007E2030u, 0x007E2440u },
        0x18,
        kKnown4014, 9,
    };
    // Newest first. 1.0.0.3576 was dropped in 0.1.6, 1.0.0.3663 in 0.1.7.
    inline constexpr const BuildDef* kBuilds[] = { &k4014, &k3850, &k3732 };

    // climbmod item keys.
    inline constexpr uint32_t kItemAxeAdze   = 1990000u;
    inline constexpr uint32_t kItemAxeHammer = 1990001u;
    inline constexpr uint32_t kItemBoots     = 1990002u;
}
