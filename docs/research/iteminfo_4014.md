# Static tables on exe 1.0.0.4014 (Dec 12 2026)

Compared the game's 4014 tables with 3850 (row by row, same key):

| table | 3850 rows | 4014 rows | result |
|---|---|---|---|
| iteminfo | 7068 | 7068 | 5504 identical; the rest grew by 2/4/6/8 bytes |
| iteminfo.dlc_01 | 8218 | 8202 | same pattern; 40 rows +41 bytes (data) |
| stringinfo (+dlc) | 33860 | 33861 | identical apart from _staticInfoIndex; ~350 keys swapped |
| dropsetinfo (+dlc) | 15420 | 15421 | identical apart from index; ~300 same-length data edits |
| multichangeinfo (+dlc), partprefabdyeslotinfo, equiptypeinfo | - | - | byte-identical |

The ItemInfo growth is one zero u16 per book PageData entry (plus data edits that append u16 entries to
existing arrays). grammar_4014() = grammar_3732() + a 2-byte field after PageData._unk3732_pageTail (the
inserted bytes are zero in every row, so the exact position inside PageData's tail is not pinned down).
Our row-level codec round-trips 7067/7068 base and 8201/8202 dlc_01 rows byte-exact; the one row it
refuses (1000604 Quest_WantedPaper_0103, 14 extra data bytes) is a vanilla row the pack copies verbatim.
The 3 climbmod ItemInfo rows (no PageData) round-trip unchanged, so the 3850 rows of pack 0.5.0 carry
over as-is with fresh _staticInfoIndex values (port_tables_4014.py). The container (named directory +
_staticInfoIndex) is unchanged from 3850.
