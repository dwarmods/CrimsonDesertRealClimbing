# Port to exe 1.0.0.3850 (Nov 30 2026 update)

Identity: PE TimeDateStamp `0x6B0D18E9`, SizeOfImage `0x142F3000`, CheckSum `0x13DEF4E8`
(file version 1.0.0.3850, sha256 `08d72c2b…a4f954`). Produced with `tools/re/port_build.py`
and `tools/re/port_offsets.py` against a local 3732 and 3850 exe. No game bytes are stored here.

| RTTI type | 3732 vtable RVA | 3850 vtable RVA | slots |
|---|---|---|---|
| PointClimbMovementMethod | 0x059A7C90 | 0x05B360D0 | 10 / 10 |
| LadderClimbMovementMethod | 0x059A7C38 | 0x05B36128 | 10 / 10 |
| ClientEquipSlotActorComponent | 0x059CE1D8 | 0x05B5C6B0 | 67 / 67 |
| CommonEquipSlotActorComponent | 0x05D48810 | 0x05ED7128 | 67 / 67 |
| ServerEquipSlotActorComponent | 0x05F71898 | 0x060FDE90 | 67 / 67 |
| ClientSkillActorComponent | 0x059D53E8 | 0x05B63948 | 54 / 54 |

Each RTTI name resolves to exactly one vtable on 3850.

PointClimb hooked slots (3732 -> 3850, normalized-disassembly similarity):

| slot | role | 3732 | 3850 | sim |
|---|---|---|---|---|
| 1 | update | 0x0078E400 | 0x007C7C40 | 0.995 |
| 4 | update2 | 0x0078ED10 | 0x007C8550 | 1.000 |
| 6 | post_update | 0x0078F0C0 | 0x007C8900 | 1.000 |
| 7 | begin | 0x0078DA40 | 0x007C7280 | 1.000 |
| 8 | end | 0x0078DE50 | 0x007C7690 | 0.985 |

A masked 40-instruction signature of each hooked 3732 slot hits exactly once in the 3850 code,
at the address the vtable gives. Slots 1 and 8 differ only in member offsets of *other* objects
(one field moved `+0x1e0 -> +0x1e8`, one vcall `+0x748 -> +0x758`, a few immediates). The
PointClimb members read in each slot's prologue are unchanged (`[this+0x18]`, `[this+0x20]`, ...).

Runtime layout the plugin reads:
- equip-condition worker moved to 0x0192BE90 (sim 0.996). It still reads `[[actor+0x68]+0x38]`.
- `port_offsets.py` counts member displacements across each component's own vtable functions:
  ClientCharacterControl `+0x140` 3/3, ClientStatus `+0x90` 4/4 and `+0x477` 3/3,
  ClientEquipSlot `+0x40` 14/15. No sign that these fields moved. This is static evidence only;
  the 0.1.7-diag in-game log is the real check.
- Components are still located by RTTI name at runtime, so a moved component slot is logged, not misread.

Offline gate replay: `gate_replay.json` (`tools/re/verify_gate.py`). k3850 and k3732 pass.
1.0.0.3663 was dropped from the gate in 0.1.7.
