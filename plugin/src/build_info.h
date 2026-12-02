#pragma once
#include <cstdint>
// Every constant here was read off the exe on disk by research/pe.py,
// tools/re/port3732.py (3732) and tools/re/port_build.py (3850).
// Nothing is trusted at runtime without being re-checked against the live
// image: PE identity first (selects the table below), then the RTTI name behind
// every vtable, then every slot value we touch. Any other build: fail closed.
namespace cm::build
{
    inline constexpr const char* kVersion = "0.1.7-diag";

    struct Vt { uint32_t rva; const char* rtti; };
    // PointClimbMovementMethod slots (ICharacterMovementMethod layout):
    // 1 per-frame update, 4 second update, 6 post-update, 7 begin(bool), 8 end.
    struct Slot { unsigned index; uint32_t rva; const char* label; };
    inline constexpr unsigned kSlotCount = 5;
    inline constexpr unsigned kSlotIndex[kSlotCount] = { 1, 4, 6, 7, 8 };
    inline constexpr const char* kSlotLabel[kSlotCount] = { "update", "update2", "post_update", "begin", "end" };

    struct BuildDef
    {
        const char* label;
        uint32_t timeDateStamp, sizeOfImage, checkSum;
        Vt pointClimb, ladderClimb, clientEquipSlot, commonEquipSlot, serverEquipSlot, clientSkill;
        uint32_t slotRva[kSlotCount];
        uint32_t ownerOffset; // [this+0x18] read by begin/end on both builds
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
    };
    // Newest first. 1.0.0.3576 was dropped in 0.1.6, 1.0.0.3663 in 0.1.7.
    inline constexpr const BuildDef* kBuilds[] = { &k3850, &k3732 };

    // climbmod item keys.
    inline constexpr uint32_t kItemAxeAdze   = 1990000u;
    inline constexpr uint32_t kItemAxeHammer = 1990001u;
    inline constexpr uint32_t kItemBoots     = 1990002u;
}
