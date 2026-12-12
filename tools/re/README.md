# Offline reverse-engineering helpers (read-only)

These scripts work on a local copy of `CrimsonDesert.exe` that you supply. No game binary
or exe-derived dump is stored in this repo. Only the resulting offsets and similarity
scores (plain text in `docs/research/`) are committed.

Requirements: `pip install pefile capstone`. Run the scripts from this folder.

| Script | Inputs (env) | Output |
|---|---|---|
| `port3663.py` (+ `port3663_*.py`) | `CD_EXE_OLD`, `CD_EXE_NEW` | `vtables_3663.json` (3576 to 3663 port) |
| `port3732.py` | `CD_EXE_3663`, `CD_EXE_3732` | `port3732.json` (6 RTTI vtables + PointClimb slot similarity) |
| `port3732_layout.py` | same | `layout3732.json` (equip worker signature, component vtable similarity) |
| `port_build.py` | `CD_EXE_OLD`, `CD_EXE_NEW`, `CD_TAG_OLD`, `CD_TAG_NEW`, `CD_EQUIP_WORKER_OLD`, `CD_OUT` | `port<new>.json`: any build to the next (vtables, slot similarity, masked slot signatures, equip worker, component vtables) |
| `port_nortti.py` | same as `port_build.py` (+ `CD_SIG_SLOTS`) | `vtables_nortti<new>.json` + `port<new>.json` for builds without RTTI (slot signatures + pointer vote) |
| `port_offsets.py` | `CD_EXE_OLD`, `CD_EXE_NEW`, `CD_TAG_NEW`, `CD_OUT` | `offsets<new>.json`: member-offset use counts per component (ctrl+0x140, status+0x477, ...) |
| `verify_gate.py` | `CD_EXE_<build>` per BuildDef | `gate_replay.json`; prints `GATE_REPLAY_OK` when every BuildDef in `plugin/src/build_info.h` passes the plugin's gate |

`pe.py` is the shared PE/RTTI loader. `port3663.py`'s `load(path)` points it at a given exe.
