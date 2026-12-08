import pathlib,sys,tempfile,hashlib
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
import owner_vm as v

def rejects(fn,*args):
    try:fn(*args)
    except (ValueError,OSError):return
    raise AssertionError('expected rejection')

with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp);root=t/'owner';a=t/'a.img';b=t/'b.img'
    a.write_bytes(b'first test system');b.write_bytes(b'second test system')
    ha=hashlib.sha256(a.read_bytes()).hexdigest();hb=hashlib.sha256(b.read_bytes()).hexdigest()
    v.initialize(root,a,ha)
    assert v.load_record(root)==(ha,None)
    rejects(v.initialize,root,b,hb)
    rejects(v.rollback,root)
    state=root/'state.img'
    with state.open('r+b') as f:f.seek(512);f.write(b'owner layout sentinel')
    old=state.read_bytes()
    rejects(v.update,root,b,'0'*64)
    assert v.load_record(root)==(ha,None) and state.read_bytes()==old
    assert not v.image_path(root,'0'*64).exists()
    rejects(v.update,root,b,ha)
    with v.workspace(root):rejects(v.update,root,b,hb)
    v.update(root,b,hb)
    assert v.load_record(root)==(hb,ha)
    assert v.verify_image(root,hb).read_bytes()==b.read_bytes()
    assert v.verify_image(root,ha).read_bytes()==a.read_bytes()
    assert state.read_bytes()==old
    # Recovery must work even if the selected image becomes corrupted.
    v.image_path(root,hb).write_bytes(b'bad')
    rejects(v.verify_image,root,hb)
    v.rollback(root)
    assert v.load_record(root)==(ha,hb) and state.read_bytes()==old
    rejects(v.rollback,root)
    assert v.load_record(root)==(ha,hb)
    assert a.read_bytes()==b'first test system' and b.read_bytes()==b'second test system'
print('PASS: persistent VM layout, manual image switching, digest rejection, lock exclusion, rollback from corrupt selected image.')
