# Offline replay of the plugin's fail-closed gate: parses src/build_info.h and checks
# every BuildDef against the matching exe on disk (paths via env CD_EXE_<build>).
import os, re, sys, json
exec(open('port3663.py').read().split("old=load")[0])
H=open('../../plugin/src/build_info.h').read()
idx=[1,4,6,7,8]; out={}
defs=re.findall(r"inline constexpr BuildDef (k\d+) \{(.*?)\n    \};",H,re.S)
for name,body in defs:
    nums=[int(x,16) for x in re.findall(r"0x([0-9A-Fa-f]+)u?",body)]; rtti=re.findall(r'"(\.\?AV[^"]+)"',body)
    path=os.environ.get('CD_EXE_'+name[1:], f'CrimsonDesert_{name[1:]}.exe')
    m=load(path); p=m.pe
    r={'identity':(p.FILE_HEADER.TimeDateStamp,p.OPTIONAL_HEADER.SizeOfImage,p.OPTIONAL_HEADER.CheckSum)==tuple(nums[:3])}
    vts=nums[3:9]
    km=re.search(r"kKnown%s\[\] = \{(.*?)\n    \};"%name[1:],H,re.S)
    known={(int(a,16),n):[(int(s1),int(r1,16)),(int(s2),int(r2,16))] for a,n,s1,r1,s2,r2 in re.findall(r'\{ 0x([0-9A-F]+)u, "([^"]+)",\s+(\d+), 0x([0-9A-F]+)u,\s+(\d+), 0x([0-9A-F]+)u \}',km.group(1))} if km else {}
    for nm,vt in zip(rtti,vts):
        if known:   # build without RTTI: the plugin checks two pinned slot values instead
            pins=known.get((vt,nm)); r[nm]=bool(pins) and all(m.u64(vt+8*i)-m.IB==v for i,v in pins); continue
        col=m.u64(vt-8)-m.IB; td=m.u32(col+0xC)
        r[nm]=(m.u32(col)==1 and m.u32(col+0x14)==col and m.d[m.rva2off(td+0x10):m.rva2off(td+0x10)+len(nm)].decode()==nm)
    for (vt,nm),pins in known.items():
        r['pin '+nm]=all(m.u64(vt+8*i)-m.IB==v for i,v in pins)
    pc=vts[0]; r['slots']=all(m.u64(pc+8*i)-m.IB==s for i,s in zip(idx,nums[9:14]))
    out[name]=r; print(name,r)
assert all(v for r in out.values() for v in r.values()); json.dump(out,open('gate_replay.json','w'),indent=1); print('GATE_REPLAY_OK')
