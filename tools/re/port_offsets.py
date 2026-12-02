# Count member-offset displacements used by each component's own vtable functions, old vs new.
# A field that moved shows up as a count shift (e.g. +0x477 hits drop and +0x47F hits appear).
import os, json, re, collections
exec(open('port3663.py').read().split("old=load")[0])
import capstone
old=load(os.environ['CD_EXE_OLD']); new=load(os.environ['CD_EXE_NEW'])
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
P=json.load(open(os.path.join(os.environ['CD_OUT'],f"port{os.environ['CD_TAG_NEW']}.json")))
def execsec(m,p):
    r=p-m.IB
    for s in m.pe.sections:
        if s.VirtualAddress<=r<s.VirtualAddress+max(s.Misc_VirtualSize,s.SizeOfRawData): return bool(s.Characteristics & 0x20000000)
    return False
def disps(m,vt):
    c=collections.Counter(); i=0
    while execsec(m,m.u64(vt+8*i)):
        f=m.u64(vt+8*i)-m.IB; o=m.rva2off(f)
        for k,ins in enumerate(md.disasm(m.d[o:o+6000],m.IB+f)):
            for mm in re.finditer(r'\[r[a-z0-9]+ \+ (0x[0-9a-f]+)\]',ins.op_str):
                if 'rsp' in ins.op_str or 'rbp' in ins.op_str: continue
                c[int(mm.group(1),16)]+=1
            if ins.mnemonic in('ret','int3') or k>400: break
        i+=1
    return c
checks={'.?AVClientCharacterControlActorComponent@pa@@':[0x20,0x140,0x164],'.?AVClientStatusActorComponent@pa@@':[0x90,0x477],'.?AVClientEquipSlotActorComponent@pa@@':[0x40],'.?AVClientInventoryActorComponent@pa@@':[]}
out={}
for nm,offs in checks.items():
    co=disps(old,int(P['vtables'][nm]['old'][0],16)); cn=disps(new,int(P['vtables'][nm]['new'][0],16))
    diff={hex(k):(co[k],cn[k]) for k in sorted(set(co)|set(cn)) if co[k]!=cn[k]}
    out[nm]=dict(watched={hex(o):dict(old=co[o],new=cn[o],near_new={hex(o+d):cn[o+d] for d in (-8,-4,4,8) if cn[o+d]}) for o in offs},changed_counts=diff)
    print(nm, out[nm]['watched']); print('   changed counts:',dict(list(diff.items())[:30]))
json.dump(out,open(os.path.join(os.environ['CD_OUT'],f"offsets{os.environ['CD_TAG_NEW']}.json"),'w'),indent=1)
