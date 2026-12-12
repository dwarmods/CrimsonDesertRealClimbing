"""Rebuild the gear pack's staticinfo tables for exe 1.0.0.4014 from the deployed 3850 pack (0.5.0).

    python port_tables_4014.py PACK050 G3850 G4014 OUT

PACK050: the 0.5.0 pack's tables (3850 format)   G3850: the game's 3850 tables   G4014: the game's 4014 tables (+ .dlc_01)
OUT    : where the rebuilt tables go. All inputs and outputs are local files and are never committed.

4014 keeps the 3850 container (named directory, _staticInfoIndex). The only ItemInfo row change is +2 bytes per
PageData entry (grammar_4014); stringinfo/multichangeinfo/dropsetinfo/partprefabdyeslotinfo rows decode unchanged.
Our rows carry no PageData, so each output table = the game's 4014 table byte-for-byte (directory entries copied
verbatim) + our rows (keys in PACK050 but not in G3850) with _staticInfoIndex = max over base + dlc_01 + 1.
Every ItemInfo row we add must decode and re-encode byte-exact with grammar_4014.
"""
import hashlib, json, os, pathlib, struct, sys
HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from iteminfo_codec import read_table_3850, grammar_4014, decode_row, encode_row, iteminfo_row_3850_to_3732

TABLES = ('iteminfo', 'stringinfo', 'multichangeinfo', 'dropsetinfo', 'partprefabdyeslotinfo')


def load(d, t):
    b = (pathlib.Path(d) / f'{t}.staticinfobody').read_bytes()
    h = (pathlib.Path(d) / f'{t}.staticinfoheader').read_bytes()
    return b, h


def build(pack, g3850, g4014, out):
    g = grammar_4014(); rep = {}
    os.makedirs(out, exist_ok=True)
    for t in TABLES:
        b, h = load(g4014, t)
        keys, rows, names, raw = read_table_3850(b, h)
        mx, dlc = -1, set()
        for tt in (t, t + '.dlc_01'):
            if (pathlib.Path(g4014) / f'{tt}.staticinfobody').exists():
                k2, r2, _, _ = read_table_3850(*load(g4014, tt))
                if tt != t: dlc = set(k2)
                mx = max([mx] + [struct.unpack_from('<I', r2[k], 4)[0] for k in k2])
        pk, pr, pn, _ = read_table_3850(*load(pack, t))
        old = set(read_table_3850(*load(g3850, t))[0])
        ours = [k for k in pk if k not in old]
        if not ours or any(k in rows or k in dlc for k in ours):
            raise SystemExit(f'{t}: no rows of ours, or a key collision')
        hdr = bytearray(struct.pack('<H', len(keys) + len(ours))); body = bytearray(b)
        for k in keys: hdr += raw[k]
        idx = mx + 1; first = idx
        for k in ours:
            r = bytearray(pr[k]); struct.pack_into('<I', r, 4, idx); idx += 1; r = bytes(r)
            if t == 'iteminfo':
                x = iteminfo_row_3850_to_3732(pn[k], r); tree, w = decode_row(x, g)
                assert encode_row(tree, g, w) == x, k
            hdr += struct.pack('<II', k, len(pn[k])) + pn[k] + struct.pack('<II', len(body), len(r)); body += r
        body, hdr = bytes(body), bytes(hdr)
        k3, r3, _, raw3 = read_table_3850(body, hdr)
        assert k3 == keys + ours and body[:len(b)] == b and all(raw3[k] == raw[k] for k in keys)
        (pathlib.Path(out) / f'{t}.staticinfobody').write_bytes(body)
        (pathlib.Path(out) / f'{t}.staticinfoheader').write_bytes(hdr)
        rep[t] = dict(vanilla_rows=len(keys), added=ours, static_info_index=[first, idx - 1],
                      body_sha256=hashlib.sha256(body).hexdigest(), header_sha256=hashlib.sha256(hdr).hexdigest())
        print(t, len(keys), '+', len(ours), 'index', first, idx - 1)
    (pathlib.Path(out) / 'build_tables_4014.json').write_text(json.dumps(rep, indent=1))


if __name__ == '__main__':
    build(*sys.argv[1:5])
