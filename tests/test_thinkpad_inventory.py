import pathlib,sys,tempfile
sys.path.insert(0,str(pathlib.Path(__file__).resolve().parents[1]/'tools'))
from thinkpad_inventory import inventory
with tempfile.TemporaryDirectory() as tmp:
    root=pathlib.Path(tmp)
    def put(path,value):
        p=root/path;p.parent.mkdir(parents=True,exist_ok=True)
        p.write_bytes(value if isinstance(value,bytes) else value.encode())
    put('class/dmi/id/product_version','ThinkPad X1 Yoga 3rd')
    put('class/dmi/id/product_serial','PRIVATE-SERIAL')
    put('bus/pci/devices/0000:00:02.0/vendor','0x8086')
    put('bus/pci/devices/0000:00:02.0/device','0x5917')
    put('bus/pci/devices/0000:00:02.0/class','0x030000')
    put('bus/pci/devices/bad/vendor','not-hex')
    put('class/input/input0/id/bustype','0011')
    put('class/input/input1/id/bustype','0018')
    put('class/input/input2/id/bustype','0011')
    (root/'class/block/nvme0n1').mkdir(parents=True)
    (root/'class/block/nvme0n1p1').mkdir()
    put('firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c',b'\x07\x00\x00\x00\x01')
    r=inventory(root)
    assert r['model_version']=='ThinkPad X1 Yoga 3rd'
    assert r['uefi_boot'] and r['secure_boot'] is True
    assert len(r['pci'])==1 and r['pci'][0]['device']=='0x5917'
    assert r['input_buses']==['0011','0018'] and r['storage_types']==['NVMe']
    assert 'PRIVATE-SERIAL' not in str(r)
    assert inventory(root/'missing')['pci']==[]
print('PASS: Linux inventory fixture, PCI validation, input/storage identification, Secure Boot and privacy exclusions.')
