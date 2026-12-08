import pathlib,sys,tempfile,hashlib,struct
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
import owner_vm as o
from offline_mailbox import stage
with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp);root=t/'owner';image=t/'image';payload=t/'payload'
    image.write_bytes(b'boot fixture');o.initialize(root,image,hashlib.sha256(image.read_bytes()).hexdigest())
    payload.write_bytes(b'candidate'*100)
    disk=root/'state.img';before=disk.read_bytes();selection=o.load_record(root)
    stage(root,payload,(0,0,16))
    after=disk.read_bytes()
    assert before[:5*512]==after[:5*512]
    assert before[6*512:8*512]==after[6*512:8*512]
    m=struct.unpack('<8sHHIIIQ32s',after[5*512:5*512+64])
    assert m==(b'VORAUP01',1,0,0,0,16,900,hashlib.sha256(payload.read_bytes()).digest())
    assert after[8*512:8*512+900]==payload.read_bytes()
    assert selection==o.load_record(root)
    with o.workspace(root):
        try:stage(root,payload,(0,0,17))
        except OSError:pass
        else:raise AssertionError('concurrent stage accepted')
    assert disk.read_bytes()==after
print('PASS: offline staging, exact manifest, persistent layout/note preservation and exclusive workspace lock.')
