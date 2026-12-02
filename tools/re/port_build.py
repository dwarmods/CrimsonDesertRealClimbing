# Generic build-to-build port (read-only, offline): RTTI vtables, PointClimb slot matching,
# equip-worker signature, component vtable similarity, member-offset reads in hooked slots.
# env: CD_EXE_OLD, CD_EXE_NEW, CD_TAG_OLD, CD_TAG_NEW, CD_EQUIP_WORKER_OLD (hex RVA), CD_OUT (dir)
import os, sys, json, re, difflib, statistics
exec(open('port3663.py').read().split("old=load")[0])
import capstone
TO=os.environ.get('CD_TAG_OLD','old'); TN=os.environ.get('CD_TAG_NEW','new'); OUT=os.environ.get('CD_OUT','.')
old=load(os.environ['CD_EXE_OLD']); new=load(os.environ['CD_EXE_NEW'])
R={'identity':{}}
for tag,m in ((TO,old),(TN,new)):
    p=m.pe; R['identity'][tag]=dict(TimeDateStamp=hex(p.FILE_HEADER.TimeDateStamp),SizeOfImage=hex(p.OPTIONAL_HEADER.SizeOfImage),CheckSum=hex(p.OPTIONAL_HEADER.CheckSum),ImageBase=hex(m.IB))
    print(tag,R['identity'][tag])
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64); md.detail=True
def norm(m,rva,n=400):
    o=m.rva2off(rva); out=[]
    for ins in md.disasm(m.d[o:o+n*15],m.IB+rva):
        s=re.sub(r'0x[0-9a-f]{6,}','ADDR',ins.mnemonic+' '+ins.op_str); out.append(s)
        if ins.mnemonic in ('ret','int3') and len(out)>3: break
        if len(out)>=n: break
    return out
def sim(a,b): return difflib.SequenceMatcher(None,a,b,autojunk=False).ratio()
def execsec(m,p):
    r=p-m.IB
    for s in m.pe.sections:
        if s.VirtualAddress<=r<s.VirtualAddress+max(s.Misc_VirtualSize,s.SizeOfRawData): return bool(s.Characteristics & 0x20000000)
    return False
def ns(m,vt):
    n=0
    while execsec(m,m.u64(vt+8*n)): n+=1
    return n
names=['.?AVPointClimbMovementMethod@pa@@','.?AVLadderClimbMovementMethod@pa@@','.?AVClientEquipSlotActorComponent@pa@@','.?AVCommonEquipSlotActorComponent@pa@@','.?AVServerEquipSlotActorComponent@pa@@','.?AVClientSkillActorComponent@pa@@','.?AVICharacterMovementMethod@pa@@','.?AVClientInventoryActorComponent@pa@@','.?AVClientStatusActorComponent@pa@@','.?AVClientCharacterControlActorComponent@pa@@','.?AVClientChildOnlyInGameActor@pa@@']
vt={}
for nm in names:
    vo=[a for a,o in old.vtables(nm) if o==0]; vn=[a for a,o in new.vtables(nm) if o==0]
    vt[nm]=dict(old=[hex(a) for a in vo],new=[hex(a) for a in vn],slots_old=[ns(old,a) for a in vo],slots_new=[ns(new,a) for a in vn],all_new=[(hex(a),o) for a,o in new.vtables(nm)])
    print(nm,vt[nm]['old'],'->',vt[nm]['new'],vt[nm]['slots_old'],vt[nm]['slots_new'])
R['vtables']=vt
pc_o=int(vt[names[0]]['old'][0],16); pc_n=int(vt[names[0]]['new'][0],16)
bm_o=int(vt[names[6]]['old'][0],16); bm_n=int(vt[names[6]]['new'][0],16)
slots={}
for i in range(ns(old,pc_o)):
    fo=old.u64(pc_o+8*i)-old.IB; fn=new.u64(pc_n+8*i)-new.IB
    s=sim(norm(old,fo),norm(new,fn))
    ovo=fo!=old.u64(bm_o+8*i)-old.IB; ovn=fn!=new.u64(bm_n+8*i)-new.IB
    # member offsets read off rcx(this) in the first 60 instructions
    def mem(m,rva):
        o=m.rva2off(rva); offs=set()
        for k,ins in enumerate(md.disasm(m.d[o:o+900],m.IB+rva)):
            for mm in re.finditer(r'\[r(?:cx|bx|di|si) \+ (0x[0-9a-f]+)\]',ins.op_str): offs.add(mm.group(1))
            if k>60 or ins.mnemonic=='ret': break
        return sorted(offs,key=lambda x:int(x,16))
    slots[i]=dict(rva_old=hex(fo),rva_new=hex(fn),sim=round(s,3),override_old=ovo,override_new=ovn,ninstr_old=len(norm(old,fo)),ninstr_new=len(norm(new,fn)),members_old=mem(old,fo),members_new=mem(new,fn))
    print(f'slot {i:2d} {fo:#x} -> {fn:#x} sim={s:.3f} override {ovo}/{ovn}')
R['pointclimb_slots']=slots
def sig(m,rva,nins=40):
    o=m.rva2off(rva); pat=b''; k=0
    for ins in md.disasm(m.d[o:o+nins*15],m.IB+rva):
        b=bytes(ins.bytes); mask=[True]*len(b)
        if ins.mnemonic in('call','jmp') and len(b)>=5 and b[0] in (0xe8,0xe9): mask[1:5]=[False]*4
        elif ins.mnemonic.startswith('j') and len(b)==6: mask[2:6]=[False]*4
        if 'rip' in ins.op_str and getattr(ins,'disp_offset',0): d=ins.disp_offset; mask[d:d+4]=[False]*4
        for x,mk in zip(b,mask): pat+= re.escape(bytes([x])) if mk else b'.'
        k+=1
        if k>=nins: break
    return pat
def find(m,pat):
    hits=[]
    for s in m.pe.sections:
        if not (s.Characteristics & 0x20000000): continue
        ro=s.PointerToRawData; data=m.d[ro:ro+s.SizeOfRawData]
        for h in re.finditer(pat,data,re.S): hits.append(s.VirtualAddress+h.start())
    return hits
# exact masked signature for each hooked slot (independent of the vtable)
R['slot_signatures']={}
for i in (1,4,6,7,8):
    fo=int(slots[i]['rva_old'],16)
    for n in (40,25,15):
        h=find(new,sig(old,fo,n))
        if h: break
    R['slot_signatures'][i]=dict(nins=n,hits=[hex(x) for x in h[:4]],matches_vtable=(len(h)==1 and hex(h[0])==slots[i]['rva_new']))
    print('slot',i,'sig hits',R['slot_signatures'][i])
ew=os.environ.get('CD_EQUIP_WORKER_OLD')
if ew:
    ew=int(ew,16)
    for n in (40,25,15):
        h=find(new,sig(old,ew,n)); print('equip worker nins',n,[hex(x) for x in h][:4])
        if len(h)==1:
            L=new.dis(h[0],260,stop_ret=False)
            R['equip_condition_worker']=dict(rva_old=hex(ew),rva_new=hex(h[0]),nins=n,sim=round(sim(norm(old,ew),norm(new,h[0])),3),reads=[l for l in L if '0x68]' in l or '0x38]' in l][:8])
            print(R['equip_condition_worker']); break
comp={}
for nm in names[2:3]+names[7:11]:
    if not vt[nm]['old'] or not vt[nm]['new']: continue
    a=int(vt[nm]['old'][0],16); b=int(vt[nm]['new'][0],16); ss=[]
    for i in range(min(ns(old,a),ns(new,b))):
        ss.append(sim(norm(old,old.u64(a+8*i)-old.IB,200),norm(new,new.u64(b+8*i)-new.IB,200)))
    comp[nm]=dict(slots=len(ss),identical=sum(1 for x in ss if x>0.999),median=round(statistics.median(ss),3),min=round(min(ss),3))
    print(nm,comp[nm])
R['component_vtables']=comp
json.dump(R,open(os.path.join(OUT,f'port{TN}.json'),'w'),indent=1)
