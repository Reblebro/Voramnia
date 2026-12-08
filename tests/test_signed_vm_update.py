import hashlib,pathlib,sys,tempfile
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
import owner_vm as o
import signed_vm_update as s

def reject(fn,*args):
    try:fn(*args)
    except (ValueError,OSError):return
    raise AssertionError('expected rejection')

def key(t,name):
    private=t/(name+'.pem');public=t/(name+'.der')
    s.openssl('genpkey','-algorithm','ED25519','-out',private)
    s.openssl('pkey','-in',private,'-pubout','-outform','DER','-out',public)
    return private,public

def sign(private,manifest,sig):
    s.openssl('pkeyutl','-sign','-inkey',private,'-rawin','-in',manifest,'-out',sig)

with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp);root=t/'owner';a=t/'a.img';b=t/'b.img'
    a.write_bytes(b'old fixture');b.write_bytes(b'new fixture')
    ha=o.digest(a);hb=o.digest(b);o.initialize(root,a,ha)
    before=(root/'state.img').read_bytes()
    private,public=key(t,'trusted');other,_=key(t,'other')
    manifest=t/'manifest';manifest.write_bytes(s.manifest_for(b))
    sig=t/'signature';sign(private,manifest,sig)
    reject(s.apply,root,b,manifest,sig)
    reject(s.enroll,root,public,'0'*64)
    fingerprint=hashlib.sha256(public.read_bytes()).hexdigest()
    s.enroll(root,public,fingerprint);reject(s.enroll,root,public,fingerprint)
    reject(o.update,root,b,hb)
    wrong=t/'wrong-signature';sign(other,manifest,wrong)
    reject(s.apply,root,b,manifest,wrong)
    modified=t/'modified';modified.write_bytes(b'bad fixture')
    reject(s.apply,root,modified,manifest,sig)
    bad=t/'bad-manifest';raw=bytearray(manifest.read_bytes());raw[-1]^=1;bad.write_bytes(raw)
    reject(s.apply,root,b,bad,sig)
    assert o.load_record(root)==(ha,None)
    assert (root/'state.img').read_bytes()==before
    assert s.apply(root,b,manifest,sig)==hb
    assert o.load_record(root)==(hb,ha)
    assert (root/'state.img').read_bytes()==before
    o.rollback(root);assert o.load_record(root)==(ha,hb)
    reject(o.update,root,b,hb)
    assert s.apply(root,b,manifest,sig)==hb
    assert (root/'state.img').read_bytes()==before
print('PASS: enrolled Ed25519 key, unsigned/wrong-key/tampered image and manifest rejection, explicit signed update, rollback and reapply.')
