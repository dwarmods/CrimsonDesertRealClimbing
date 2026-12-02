"""Port the gear pack's staticinfo additions from the 3732 format to exe 1.0.0.3850 (2.06 line).

    CDMW_SRC=<CDMW-Full 0.12.0-alpha.8 source checkout> python port_tables_3850.py PACK G3732 G3850 OUT [--validate]

PACK  : the 0.4.0 pack's tables (3732 format)        G3732: the game's 3732 tables
G3850 : the game's 3850 tables (base + .dlc_01)       OUT  : where the rebuilt tables go
All inputs and outputs are local files and are never committed.

Each output table = the game's 3850 table byte-for-byte (directory entries copied verbatim) + our rows
(keys in PACK but not in G3732), transcoded to 3850 and stamped with _staticInfoIndex = max index over
base + dlc_01 + 1 (the rule CDMW alpha.8 uses). ItemInfo rows use this repo's codec; the other tables
use CDMW alpha.8's layout reader (MIT, not vendored) to find each leaf field. Transforms, measured on the
shipped tables (docs/research/iteminfo_3850.md): drop `_stringKey` (moved to the directory), insert the
index after `_key`, drop dropsetinfo `_isToVehicle`, empty u32 condition hashes -> 1-byte absent
`Condition`, dropset `_enchantLevel` 3 -> 2 bytes. A non-empty condition hash is refused, not guessed.
"""
import hashlib, json, os, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from iteminfo_codec import (read_table, read_table_3850, grammar_3732, decode_row, encode_row,
                            iteminfo_row_3732_to_3850, iteminfo_row_3850_to_3732, static_info_index)

TABLES = ('iteminfo', 'stringinfo', 'multichangeinfo', 'dropsetinfo', 'partprefabdyeslotinfo')
COND = {('DropInfoData', '_ownerConditionInfo'), ('DropInfoData', '_playerConditionInfo'),
        ('DropInfoData', '_gimmickCachedTargetConditionInfo'), ('FailMessageInfoData', '_conditionInfo')}
DROP = {'dropsetinfo': {('ROOT', '_isToVehicle')}}


class Untranscodable(ValueError):
    pass


def _cdmw():
    src = os.environ.get('CDMW_SRC')
    if not src:
        raise SystemExit('set CDMW_SRC to a CDMW-Full 0.12.0-alpha.8 source checkout')
    sys.path.insert(0, src)
    from cdmw.core.compact_static import read_compact_layout
    return read_compact_layout


def leaves(read, raw, t, key_layout):
    lay = read(raw, t, key_layout=key_layout)
    ms = [(m.span.start, m.span.end, (m.owner, m.name)) for m in lay.members]
    fs = [(s.start, s.end, ('ROOT', n)) for n, s in lay.fields.items()]
    fs = [f for f in fs if not any(f[0] <= m[0] and m[1] <= f[1] and (m[0], m[1]) != (f[0], f[1]) for m in ms)]
    out, last = [], -1
    for a, b, n in sorted(set(ms + fs)):
        if a >= last:
            out.append((a, b, n)); last = b
    return out


def transcode(read, raw, t, index):
    """3732 row -> (directory name, 3850 row)."""
    if t in ('stringinfo', 'iteminfo'):
        return iteminfo_row_3732_to_3850(raw, index)      # root-only change for both
    out, pos, name = bytearray(), 0, None
    for a, b, n in leaves(read, raw, t, 'named'):
        out += raw[pos:a]; v = raw[a:b]; pos = b
        if n == ('ROOT', '_stringKey'):
            name = v[4:4 + struct.unpack_from('<I', v, 0)[0]]; continue
        if n in DROP.get(t, ()):
            continue
        if n in COND:
            if v != b'\0\0\0\0':
                raise Untranscodable(f'{n} holds condition hash {v.hex()}')
            out += b'\0'; continue
        if n == ('DropInfoData', '_enchantLevel') and len(v) == 3:
            if v[2]:
                raise Untranscodable(f'_enchantLevel {v.hex()}')
            out += v[:2]; continue
        out += v
        if n == ('ROOT', '_key'):
            out += struct.pack('<I', index)
    return name, bytes(out + raw[pos:])


def load(d, t, fmt):
    b = (d / f'{t}.staticinfobody').read_bytes(); h = (d / f'{t}.staticinfoheader').read_bytes()
    return (b, h) + ((read_table(b, h),) if fmt == 3732 else (read_table_3850(b, h),))


def validate(read, g32, g38, t):
    """Transcode every vanilla 3732 row and compare it with the shipped 3850 row."""
    _, _, (k32, r32) = load(g32, t, 3732)
    _, _, (k38, r38, n38, _) = load(g38, t, 3850)
    res = dict(common=0, identical=0, differ=0, untranscodable=0)
    for k in k38:
        if k not in r32:
            continue
        res['common'] += 1
        try:
            nm, row = transcode(read, r32[k], t, static_info_index(r38[k]))
        except Untranscodable:
            res['untranscodable'] += 1; continue
        same = row == r38[k] and (nm == n38[k] or t == 'stringinfo')
        res['identical' if same else 'differ'] += 1
    return res


def main(argv):
    pack, g32, g38, out = (pathlib.Path(a) for a in argv[:4])
    read = _cdmw(); out.mkdir(parents=True, exist_ok=True); g = grammar_3732(); report = {}
    for t in TABLES:
        _, _, (_, r32) = load(g32, t, 3732)
        _, _, (kp, rp) = load(pack, t, 3732)
        b, h, (k38, r38, n38, raw38) = load(g38, t, 3850)
        idx, dlc_keys = max(static_info_index(r) for r in r38.values()), set()
        if (g38 / f'{t}.dlc_01.staticinfobody').exists():
            _, _, (kd, rd, _, _) = load(g38, t + '.dlc_01', 3850)
            idx = max([idx] + [static_info_index(r) for r in rd.values()]); dlc_keys = set(kd)
        ours = [k for k in kp if k not in r32]
        clash = [k for k in ours if k in r38 or k in dlc_keys]
        if clash:
            raise SystemExit(f'{t}: keys {clash} already exist in the 3850 game tables')
        body, header = bytearray(b), bytearray(struct.pack('<H', len(k38) + len(ours)))
        for k in k38:
            header += raw38[k]
        first = idx + 1
        for k in ours:
            idx += 1
            nm, row = transcode(read, rp[k], t, idx)
            if t == 'iteminfo':
                back = iteminfo_row_3850_to_3732(nm, row)
                tree, w = decode_row(back, g)
                assert back == rp[k] and encode_row(tree, g, w) == back
            elif t != 'stringinfo':
                read(row, t, key_layout='indexed')      # CDMW alpha.8 must read the transcoded row
            header += struct.pack('<II', k, len(nm)) + nm + struct.pack('<II', len(body), len(row)); body += row
        body, header = bytes(body), bytes(header)
        k2, r2, _, _ = read_table_3850(body, header)
        assert k2 == k38 + ours and body[:len(b)] == b and all(r2[k] == r38[k] for k in k38)
        (out / f'{t}.staticinfobody').write_bytes(body); (out / f'{t}.staticinfoheader').write_bytes(header)
        report[t] = dict(vanilla_3850_rows=len(k38), added=ours, static_info_index=[first, idx],
                         body_sha256=hashlib.sha256(body).hexdigest(), header_sha256=hashlib.sha256(header).hexdigest())
        if '--validate' in argv:
            report[t]['vanilla_transcode_check'] = validate(read, g32, g38, t)
        print(t, len(k38), '+', len(ours), report[t].get('vanilla_transcode_check', ''))
    (out / 'build_tables_3850.json').write_text(json.dumps(report, indent=1))


if __name__ == '__main__':
    main(sys.argv[1:])
