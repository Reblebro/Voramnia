import pathlib,sys,tempfile,hashlib
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
import owner_vm as o
import signed_vm_update as s
import approved_vm_update as a
with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp);root=t/'owner';old=t/'old';new=t/'new'
    old.write_bytes(b'old fixture');new.write_bytes(b'new fixture')
    ha,hb=o.digest(old),o.digest(new);o.initialize(root,old,ha)
    key=t/'key.pem';pub=t/'key.der';manifest=t/'manifest';sig=t/'sig'
    s.openssl('genpkey','-algorithm','ED25519','-out',key)
    s.openssl('pkey','-in',key,'-pubout','-outform','DER','-out',pub)
    s.enroll(root,pub,o.digest(pub))
    manifest.write_bytes(s.manifest_for(new));s.openssl('pkeyutl','-sign','-inkey',key,'-rawin','-in',manifest,'-out',sig)
    a.stage(root,manifest,sig,(0,0,20));disk=root/'state.img';before=disk.read_bytes()[:5*512]
    def reject():
        try:a.apply(root,new,manifest,sig)
        except ValueError:pass
        else:raise AssertionError('unapproved update accepted')
    reject()
    def request():
        with disk.open('r+b') as f:
            f.seek(5*512);m=f.read(64);f.seek(6*512);f.write(b'VORARQ01'+hashlib.sha256(m).digest()+bytes(472))
    request();a.stage(root,manifest,sig,(0,0,20));reject()
    request()
    with disk.open('r+b') as f:f.seek(8*512);f.write(b'X')
    reject();a.stage(root,manifest,sig,(0,0,20));request()
    assert a.apply(root,new,manifest,sig)==hb and o.load_record(root)==(hb,ha)
    assert disk.read_bytes()[:5*512]==before and disk.read_bytes()[6*512:7*512]==bytes(512)
    o.rollback(root);reject()
print('PASS: exact guest request binding, restage invalidation, tamper rejection, consumption, rollback and state preservation.')
