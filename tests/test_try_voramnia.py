import pathlib, sys, tempfile
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
import try_voramnia as v
with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp)
    image=t/'disk,copy.img';code=t/'code.fd';nv=t/'vars.fd';state=t/'state.img'
    cmd=v.build_command('qemu-system-x86_64',image,code,nv,state,512)
    assert cmd[cmd.index('-nic')+1]=='none'
    assert cmd[cmd.index('-monitor')+1]=='none'
    assert cmd[cmd.index('-display')+1]=='gtk'
    drives=[cmd[i+1] for i,x in enumerate(cmd) if x=='-drive']
    assert len(drives)==4 and 'readonly=on' in drives[0] and 'readonly=on' in drives[2]
    assert str(image).replace(',',',,') in drives[2]
    assert '-virtfs' not in cmd and '-fsdev' not in cmd and '-device' in cmd
    v.state_image(state)
    assert state.stat().st_size==2048*512
    try:v.state_image(state)
    except FileExistsError:pass
    else:raise AssertionError('existing state overwritten')
print('PASS: preview command isolation, read-only boot media, path escaping and exclusive state creation.')
