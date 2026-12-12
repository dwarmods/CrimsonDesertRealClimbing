# Build-to-build port for exes whose RTTI type names are not on disk (1.0.0.4014+).
# The new exe keeps code in plain text but its RTTI/vtable data region is only filled in at run time,
# so RTTI names cannot be searched statically. Instead: take every slot function of each old vtable,
# find it in the new exe by masked instruction signature (unique hits only), then find the new vtable as
# the table that holds pointers to those functions at the same slot positions (majority vote).
# The plugin still verifies the RTTI name behind every vtable in the live image before hooking.
# Then runs the rest of port_build.py with these vtables. env: same as port_build.py, plus CD_SIG_SLOTS (max slots sampled per vtable, default 14).
import os, sys, re, struct, collections, json, difflib, statistics
exec(open('port3663.py').read().split("old=load")[0])
import capstone
old=load(os.environ['CD_EXE_OLD']); new=load(os.environ['CD_EXE_NEW'])
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64); md.detail=True
def sig(m,rva,nins):
    o=m.rva2off(rva); pat=b''; k=0
    for ins in md.disasm(m.d[o:o+nins*15],m.IB+rva):
        b=bytes(ins.bytes); mask=[True]*len(b)
        if ins.mnemonic in('call','jmp') and len(b)>=5 and b[0] in (0xe8,0xe9): mask[1:5]=[False]*4
        elif ins.mnemonic.startswith('j') and len(b)==6: mask[2:6]=[False]*4
        if 'rip' in ins.op_str and getattr(ins,'disp_offset',0): d=ins.disp_offset; mask[d:d+4]=[False]*4
        for x,mk in zip(b,mask): pat+= re.escape(bytes([x])) if mk else b'.'
        k+=1
        if ins.mnemonic in ('ret','int3'): break
        if k>=nins: break
    return pat,k
# only the plain-text code section(s) of the new exe; skip encrypted, high-entropy blobs over 100 MB
CODE=[s for s in new.pe.sections if (s.Characteristics & 0x20000000) and s.SizeOfRawData<0x8000000]
CODEDATA=[(s.VirtualAddress,new.d[s.PointerToRawData:s.PointerToRawData+s.SizeOfRawData]) for s in CODE]
def find(pat):
    out=[]
    for va,data in CODEDATA:
        for h in re.finditer(pat,data,re.S):
            out.append(va+h.start())
            if len(out)>3: return out
    return out
def nslots(m,vt):
    n=0
    while True:
        p=m.u64(vt+8*n)-m.IB; ok=False
        for s in m.pe.sections:
            if s.VirtualAddress<=p<s.VirtualAddress+max(s.Misc_VirtualSize,s.SizeOfRawData): ok=bool(s.Characteristics & 0x20000000)
        if not ok: return n
        n+=1
names=['.?AVPointClimbMovementMethod@pa@@','.?AVLadderClimbMovementMethod@pa@@','.?AVClientEquipSlotActorComponent@pa@@','.?AVCommonEquipSlotActorComponent@pa@@','.?AVServerEquipSlotActorComponent@pa@@','.?AVClientSkillActorComponent@pa@@','.?AVICharacterMovementMethod@pa@@','.?AVClientInventoryActorComponent@pa@@','.?AVClientStatusActorComponent@pa@@','.?AVClientCharacterControlActorComponent@pa@@','.?AVClientChildOnlyInGameActor@pa@@']
MAXS=int(os.environ.get('CD_SIG_SLOTS','14')); FOUND={}; REPORT={}
for nm in names:
    vo=[a for a,o in old.vtables(nm) if o==0]
    if len(vo)!=1: print(nm,'old vtable count',len(vo)); continue
    vt=vo[0]; n=nslots(old,vt); fns=[old.u64(vt+8*i)-old.IB for i in range(n)]
    cnt=collections.Counter(fns)
    order=sorted(range(n),key=lambda i:(cnt[fns[i]]>1,-i if nm.endswith('ClimbMovementMethod@pa@@') else i))
    votes=collections.Counter(); used=0; matched={}
    for i in order:
        if used>=MAXS: break
        if cnt[fns[i]]>1: continue
        for nins in (40,25,15):
            pat,k=sig(old,fns[i],nins)
            if k<6: break
            h=find(pat)
            if len(h)==1: break
        if k<6 or len(h)!=1: continue
        used+=1; matched[i]=h[0]
        for p in re.finditer(re.escape(struct.pack('<Q',new.IB+h[0])),new.d):
            r=new.off2rva(p.start())
            if r is not None and r%8==0: votes[r-8*i]+=1
    top=votes.most_common(3)
    REPORT[nm]=dict(old=hex(vt),old_slots=n,sampled=used,top=[(hex(a),c) for a,c in top])
    if top and top[0][1]>=max(2,int(0.8*used)) and (len(top)==1 or top[1][1]<top[0][1]):
        nv=top[0][0]; nn=nslots(new,nv)
        agree=sum(1 for i,f in matched.items() if new.u64(nv+8*i)-new.IB==f)
        col=new.u64(nv-8)-new.IB
        REPORT[nm].update(matched={i:hex(f) for i,f in matched.items()},new=hex(nv),new_slots=nn,slot_agree=f'{agree}/{len(matched)}',col_rva=hex(col))
        # on-disk COL slots of 4014 hold code pointers, so the slot count read off disk runs past the table end;
        # the plugin checks the live RTTI instead.
        if agree==len(matched): FOUND[nm]=nv
    print(nm,REPORT[nm],flush=True)
new.vtables=lambda name: [(FOUND[name],0)] if name in FOUND else []
OUT=os.environ.get('CD_OUT','.')
json.dump(REPORT,open(os.path.join(OUT,f"vtables_nortti{os.environ.get('CD_TAG_NEW','new')}.json"),'w'),indent=1)
TO=os.environ.get('CD_TAG_OLD','old'); TN=os.environ.get('CD_TAG_NEW','new')
rest=open('port_build.py').read().split("new=load(os.environ['CD_EXE_NEW'])",1)[1]
# the abstract base table has no unique slot function to vote with; compare overrides against PointClimb itself
rest=rest.replace("bm_n=int(vt[names[6]]['new'][0],16)","bm_n=int(vt[names[6]]['new'][0],16) if vt[names[6]]['new'] else pc_n")
exec(rest)
