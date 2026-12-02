"""Rebuild item.paloc (all languages) and cd_item_icon.xml as the game's 3850 copy + climbmod's entries only.

    CDMW_SRC=<CDMW-Full alpha.8 source> python merge_text_3850.py GAME_DIR PACK_DIR ITEMINFO_BODY OUT

GAME_DIR / PACK_DIR hold the game's and the 0.4.0 pack's copies under the same file names. A paloc entry
is ours only if its key is not in the game copy AND our ItemInfo rows reference it (0.4.0 also carried
strings the 3850 game removed). Needs `pip install lz4`. Inputs/outputs are local and never committed.
"""
import dataclasses, glob, hashlib, json, os, pathlib, struct, sys


def main(game, pack, iteminfo_body, out):
    sys.path.insert(0, os.environ['CDMW_SRC'])
    from cdmw.core.paloc_format import parse_paloc, encode_paloc
    game, pack, out = pathlib.Path(game), pathlib.Path(pack), pathlib.Path(out); out.mkdir(parents=True, exist_ok=True)
    tail = pathlib.Path(iteminfo_body).read_bytes()[-20000:]          # our rows are appended last
    rep = {}
    for f in sorted(game.glob('*item.paloc')):
        G = parse_paloc(f.read_bytes()); Pk = parse_paloc((pack / f.name).read_bytes())
        have = {e.key for e in G.entries}
        add = [e for e in Pk.entries if e.key not in have and struct.pack('<Q', int(e.key)) in tail]
        data = encode_paloc(dataclasses.replace(G, entries=tuple(G.entries) + tuple(add)))
        back = list(parse_paloc(data).entries); assert back == list(G.entries) + add
        (out / f.name).write_bytes(data)
        rep[f.name] = dict(game_entries=len(G.entries), added=len(add), sha256=hashlib.sha256(data).hexdigest())
    for f in game.glob('*cd_item_icon.xml'):
        graw = f.read_bytes(); bom = graw.startswith(b'\xef\xbb\xbf')
        g = graw.decode('utf-8-sig').splitlines(True); p = (pack / f.name).read_bytes().decode('utf-8-sig').splitlines(True)
        gs, res = set(g), list(g)
        for i, line in enumerate(p):
            if line not in gs:
                res.insert(res.index(p[i - 1]) + 1 if p[i - 1] in res else len(res) - 1, line)
        data = (b'\xef\xbb\xbf' if bom else b'') + ''.join(res).encode('utf-8')
        (out / f.name).write_bytes(data)
        rep[f.name] = dict(game_lines=len(g), added=len(res) - len(g), sha256=hashlib.sha256(data).hexdigest())
    (out / 'build_misc_3850.json').write_text(json.dumps(rep, indent=1)); print(json.dumps(rep, indent=1))


if __name__ == '__main__':
    main(*sys.argv[1:5])
