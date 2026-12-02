# Static table format change in exe 1.0.0.3850 (2.06 line, Nov 30 2026)

exe 1.0.0.3850 (PE TimeDateStamp `0x6B0D18E9`) uses the format CDMW 0.12.0-alpha.7/8 describes for
1.0.0.3840: variable-length `.staticinfoheader` directories, indexed rows and inline conditions.
Everything below was measured on the shipped 3850 tables with `tools/iteminfo/port_tables_3850.py
--validate`. The tables themselves are not in this repo.

## Container (every table we touch)

- Header: `u16 count`, then per row: `key` (u32, or u16 for storeinfo/itemgroupinfo/categoryinfo),
  `u32 name length`, `name` (utf-8, the row's `_stringKey`), `u32 body offset`, `u32 size`.
- Row: `key`, `u32 _staticInfoIndex`, then the old row minus its inline `_stringKey`.
- `_staticInfoIndex` is 0..N-1 in base tables. The `.dlc_01` tables now repeat most base keys with
  their own indices (iteminfo.dlc_01: 8218 rows, 6907 shared with base), so new rows take
  max(base, dlc_01) + 1, the rule CDMW alpha.8 uses. Our rows got iteminfo 8379-8381,
  stringinfo 37140-37147, multichangeinfo 20811-20848, dropsetinfo 17192-17229,
  partprefabdyeslotinfo 1703-1707.

## Row changes beyond the container

| Table | Change | Vanilla 3732 rows that transcode byte-identical to 3850 |
|---|---|---|
| iteminfo | none (ItemInfo 3732 grammar after putting the name back) | 5635 / 7067 (1432 are patch content edits: `_priceList`, `_multiChangeInfoList`, `_itemUseInfoList`, ...) |
| iteminfo round trip | 3732 grammar, name moved back | 7068 / 7068 base, 8218 / 8218 dlc_01 byte-identical |
| stringinfo | none | 33317 / 33317 |
| multichangeinfo | `FailMessageInfoData._conditionInfo` u32 hash -> inline optional `Condition` | 10928 / 19237 (the other 8307 were renamed/re-pointed by the patch; 2 hold real conditions) |
| dropsetinfo | root `_isToVehicle` removed; 3 DropInfoData condition hashes -> inline optional `Condition` (absent = `00`); `_enchantLevel` 3 -> 2 bytes | 15091 / 15419 (324 hold real conditions, 4 content edits) |
| partprefabdyeslotinfo | none | 1699 / 1700 |

Our added rows carry no conditions, so they transcode without guessing. A non-empty condition
hash makes the tool stop.

## Gear pack 0.5.0 (built locally, not committed)

- Tables = game 3850 table byte-for-byte + our rows:
  - ItemInfo 1990000/1/2 (stat 1000037 still removed).
  - 8 stringinfo names.
  - 38 multichange recipe rows and 38 dropset recipe rows.
  - 5 dye-slot rows.
- CDMW alpha.8's reader parses every transcoded row. Our codec round-trips the ItemInfo rows.
- 0.4.0 also carried full 2.05.01 `item.paloc` copies (15 languages). Those would hide 2632 newer
  item strings on 3850. 0.5.0 rebuilds each one as the 3850 copy + our 6 strings (`merge_text_3850.py`).
  It rebuilds `cd_item_icon.xml` as the 3850 copy + our 3 icons.
- Shop key 6600 is still `Store_Camp_Equipment`, and all 20 item groups the shop/group intents use
  still exist in 3850.
