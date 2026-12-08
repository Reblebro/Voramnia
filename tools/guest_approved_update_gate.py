#!/usr/bin/env python3
"""Real guest request -> authenticated host apply -> updated guest -> rollback."""
import argparse
import json
import pathlib
import shutil
import tempfile
import owner_vm as owner
import signed_vm_update as signed
import approved_vm_update as approved
from sovereignty_gate import digest,regular,run_boot,note_record,NOTE_FIXTURE

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('previous','candidate','out'):p.add_argument('--'+name,type=pathlib.Path,required=True)
    p.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'))
    p.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'))
    p.add_argument('--memory',type=int,default=512);p.add_argument('--timeout',type=int,default=90)
    a=p.parse_args();a.out=a.out.resolve();a.out.mkdir(parents=True,exist_ok=False)
    receipt={'status':'FAIL','guest_boots':0,'phases':[]}
    try:
        q=shutil.which('qemu-system-x86_64')
        if not q:raise RuntimeError('QEMU required')
        if not 128<=a.memory<=4096 or not 10<=a.timeout<=240:raise ValueError('invalid VM bounds')
        old,new,code,vars_=map(regular,(a.previous,a.candidate,a.code,a.vars))
        ha,hb=digest(old),digest(new)
        if ha==hb:raise RuntimeError('distinct images required')
        receipt.update(previous_sha256=ha,candidate_sha256=hb)
        with tempfile.TemporaryDirectory(prefix='vora-guest-approval-') as tmp:
            t=pathlib.Path(tmp);root=t/'owner';owner.initialize(root,old,ha);disk=root/'state.img'
            private=t/'test.pem';public=t/'test.der';manifest=t/'manifest';sig=t/'signature'
            signed.openssl('genpkey','-algorithm','ED25519','-out',private)
            signed.openssl('pkey','-in',private,'-pubout','-outform','DER','-out',public)
            signed.enroll(root,public,digest(public));manifest.write_bytes(signed.manifest_for(new))
            signed.openssl('pkeyutl','-sign','-inkey',private,'-rawin','-in',manifest,'-out',sig)
            approved.stage(root,manifest,sig,(0,0,20))
            def reject_unrequested():
                before=disk.read_bytes();selection=owner.load_record(root)
                try:approved.apply(root,new,manifest,sig)
                except ValueError as e:
                    if 'request missing or cancelled' not in str(e):raise
                else:raise RuntimeError('unrequested update accepted')
                if disk.read_bytes()!=before or owner.load_record(root)!=selection:raise RuntimeError('rejection changed state')
            reject_unrequested()
            def boot(i,sha,layout,compare,note_mode,request=False):
                with owner.workspace(root):
                    if owner.load_record(root)[0]!=sha:raise RuntimeError('wrong selected image')
                    image=owner.verify_image(root,sha)
                    result=run_boot(a,q,image,code,vars_,disk,a.out/f'boot-{i}',layout,compare,
                        note_mode=note_mode,note_reference=None if i==1 else a.out/'boot-1'/'notes-saved.ppm',
                        offline_status=7 if request else None,request_mode=request)
                    if digest(image)!=sha:raise RuntimeError('selected image mutated')
                receipt['guest_boots']+=1
                return result
            layout=boot(1,ha,None,True,'write',True)
            if note_record(disk)!=(1,NOTE_FIXTURE):raise RuntimeError('note was not saved')
            requested=disk.read_bytes();expected=requested[:6*512]+bytes(512)+requested[7*512:]
            receipt['phases'].append('real guest requested, cancelled, requested again')
            approved.apply(root,new,manifest,sig)
            if owner.load_record(root)!=(hb,ha) or disk.read_bytes()!=expected:raise RuntimeError('apply altered unrelated data')
            receipt['phases'].append('signature verified and request consumed')
            if boot(2,hb,layout,False,'restore')!=layout or disk.read_bytes()!=expected:raise RuntimeError('updated guest lost state')
            receipt['phases'].append('updated guest restored note and layout')
            owner.rollback(root)
            if owner.load_record(root)!=(ha,hb):raise RuntimeError('wrong rollback selection')
            reject_unrequested()
            if boot(3,ha,layout,True,'restore')!=layout or disk.read_bytes()!=expected:raise RuntimeError('rollback guest lost state')
            receipt['phases'].append('rollback restored note and rejected consumed request')
            shutil.copyfile(disk,a.out/'state.img')
        if digest(old)!=ha or digest(new)!=hb:raise RuntimeError('source image changed')
        receipt['status']='PASS';print('PASS: real Settings request/cancel/re-request, signed apply, persistent note and layout, rollback and replay rejection.')
    except Exception as e:receipt['error']=repr(e);raise
    finally:(a.out/'gate.json').write_text(json.dumps(receipt,indent=2))
if __name__=='__main__':main()
