# Static RE notes: climbing on exe 1.0.0.4014 (no RTTI)

Read off the exe with capstone; addresses are game-image RVAs. No game bytes are stored here.

PointClimbMovementMethod vtable game+0x5B82DD0. Inside its methods, [this+0x18] is the
movement owner, [[this+0x18]+8] the actor, [actor+0x68] the component array.

| Site | What it does on 4014 |
|---|---|
| slot 7 begin (0x7E2030) | resets climb state (+0x2C0, +0x298..+0x29A, +0x210), copies the climb point transform into +0x78..+0xA0, then (grab) calls 0x7E3950 |
| 0x7E3950 (grab helper) | branches on climb kind byte [this+0x2C] (1..4), sets [[[ctrl+0x140]+0x2E1]+0xB8]=1 (on-wall flag), calls 0x7E6AA0 with [this+0x2D] (climb sub-mode) |
| slot 8 end (0x7E2440) | clears [[[ctrl+0x140]+0x2E1]+0xB8] and +0x90, writes -1 to [actor+0x68>[+0x1A0]]+0x6F0, sets a float at [[ctrl]+0xD8]+0x224C |
| components touched by slots 1/2/4/7/8 (depth 3) | +0x20 status, +0x30, +0x40 control, +0x58, +0x60, +0x68, +0x70, +0x80, +0x88, +0x140, +0x1A0 (heaviest: 1/2/4/7/8) |

Findings:
- No item / equipment lookup and no animation-clip hash is passed by the climb code itself;
  the clip comes from the action chart (basic_lower_climb, see ROUTING_BLOCKERS.md).
- Weapons are stowed by the action chart's ModelAttachmentSocket frame event (data, not code),
  which is why [equip+0x40] reads -1 on the wall. The climb code has no attach/detach call.
- The 4014 exe keeps engine type names for attachment (AttachChild, AttachToActor,
  ModelAttachmentSocket, AttachmentActionLayer) and ActionChart*, but with RTTI stripped the
  attach API is not located statically yet.
- Stamina: no stamina write in the climb methods; 0.1.9-diag finds the field at runtime.

0.1.9-diag therefore logs: every component vtable (to map comp+0x1A0 etc. statically next),
the fields above once a second on the wall, and a wall-vs-ground differ over status, control,
movement and the climb-touched components.
