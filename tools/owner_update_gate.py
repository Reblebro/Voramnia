#!/usr/bin/env python3
"""Boot two distinct builds and roll back via the actual owner VM manager."""
import argparse
import json
import pathlib
import shutil
import tempfile
from sovereignty_gate import digest,regular,run_boot
import owner_vm as owner
import signed_vm_update as signed

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--previous',required=True,type=pathlib.Path)
    p.add_argument('--candidate',required=True,type=pathlib.Path)
    p.add_argument('--out',required=True,type=pathlib.Path)
    p.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'))
    p.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'))
    p.add_argument('--memory',type=int,default=512)
    p.add_argument('--timeout',type=int,default=90)
    a=p.parse_args()
    a.out=a.out.resolve();a.out.mkdir(parents=True,exist_ok=False)
    receipt={'status':'FAIL','guest_boots':0,'phases':[]}
    try:
        q=shutil.which('qemu-system-x86_64')
        if not q:raise RuntimeError('QEMU required')
        if not 128<=a.memory<=4096 or not 10<=a.timeout<=240:raise ValueError('invalid VM bounds')
        old,new,code,vars_=map(regular,(a.previous,a.candidate,a.code,a.vars))
        ha,hb=digest(old),digest(new)
        receipt.update(previous_sha256=ha,candidate_sha256=hb)
        if ha==hb:raise ValueError('two distinct system images required')
        with tempfile.TemporaryDirectory(prefix='vora-update-gate-') as tmp:
            root=pathlib.Path(tmp)/'owner'
            owner.initialize(root,old,ha)
            disk=root/'state.img'
            # Ephemeral test authority, never a production or owner signing key.
            authority=pathlib.Path(tmp)/'test-key.pem';public=pathlib.Path(tmp)/'test-key.der'
            manifest=pathlib.Path(tmp)/'manifest';signature=pathlib.Path(tmp)/'signature'
            signed.openssl('genpkey','-algorithm','ED25519','-out',authority)
            signed.openssl('pkey','-in',authority,'-pubout','-outform','DER','-out',public)
            signed.enroll(root,public,digest(public))
            manifest.write_bytes(signed.manifest_for(new))
            signed.openssl('pkeyutl','-sign','-inkey',authority,'-rawin','-in',manifest,'-out',signature)
            def boot(index,selected,expected,compare=True,note_mode=None,note_reference=None):
                with owner.workspace(root):
                    current,_=owner.load_record(root)
                    if current!=selected:raise RuntimeError('wrong selected system')
                    image=owner.verify_image(root,current)
                    result=run_boot(a,q,image,code,vars_,disk,a.out/f'boot-{index}',expected,compare,note_mode,note_reference)
                    if digest(image)!=current:raise RuntimeError('system image mutated')
                receipt['guest_boots']+=1
                return result
            layout=boot(1,ha,None)
            saved=digest(disk);receipt['phases'].append({'phase':'initial','layout':layout,'state_sha256':saved})
            signed.apply(root,new,manifest,signature)
            if owner.load_record(root)!=(hb,ha) or digest(disk)!=saved:raise RuntimeError('update altered owner state')
            if boot(2,hb,layout,False,'write')!=layout:raise RuntimeError('candidate did not preserve layout')
            saved=digest(disk)
            receipt['phases'].append({'phase':'updated_with_note','layout':layout,'state_sha256':saved})
            owner.rollback(root)
            if owner.load_record(root)!=(ha,hb) or digest(disk)!=saved:raise RuntimeError('rollback altered owner state')
            if boot(3,ha,layout)!=layout or digest(disk)!=saved:raise RuntimeError('rollback did not preserve state')
            receipt['phases'].append({'phase':'rolled_back','layout':layout,'state_sha256':saved})
            signed.apply(root,new,manifest,signature)
            if owner.load_record(root)!=(hb,ha) or digest(disk)!=saved:raise RuntimeError('reapply changed state')
            if boot(4,hb,layout,False,'restore',a.out/'boot-2'/'notes-saved.ppm')!=layout or digest(disk)!=saved:
                raise RuntimeError('note or layout lost after rollback and reapply')
            receipt['phases'].append({'phase':'reapplied_with_note','layout':layout,'state_sha256':saved})
            shutil.copyfile(disk,a.out/'state.img')
        if digest(old)!=ha or digest(new)!=hb:raise RuntimeError('source image mutated')
        receipt['status']='PASS'
        print('PASS: old/new/old/new guest boots; manual update, rollback, reapply and persistent layout/note.')
    except Exception as e:
        receipt['error']=repr(e);raise
    finally:
        (a.out/'gate.json').write_text(json.dumps(receipt,indent=2))
if __name__=='__main__':main()
