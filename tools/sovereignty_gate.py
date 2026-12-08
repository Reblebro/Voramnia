#!/usr/bin/env python3
"""Three cold boots; real guest input and persistent layout. Never uses host disks.
VM storage build: make VM_STORAGE=1 test. Artifacts are evidence, not success by existence.
"""
import argparse, hashlib, json, pathlib, re, shutil, socket, struct, subprocess, tempfile, time, zlib

BASE = ("EXIT_BOOT_SERVICES OK", "IDT READY", "STACK AND SEGMENTS VERIFIED",
        "PAGING OWNED", "PAGE WRITE VERIFIED", "PAGE RELEASE VERIFIED",
        "STATE DISK READY", "DESKTOP READY", "TIMER ARMED", "HALT WAKE VERIFIED", "TIMER IRQ VERIFIED")
BAD = ("FATAL EXCEPTION", "PAGING FALLBACK", "TIMER FALLBACK", "MEMORY MAP REJECTED", "SAVE FAILED")

def digest(path):
    with path.open('rb') as f: return hashlib.file_digest(f, 'sha256').hexdigest()

def state_image(path):
    b = bytearray(512); b[:8] = b'VORAST01'; struct.pack_into('<Q', b, 8, 2048)
    struct.pack_into('<I', b, 508, zlib.crc32(b[:508]))
    with path.open('xb') as f:
        f.write(b); f.truncate(2048 * 512)

def serial_ok(s):
    if any(x in s for x in BAD): raise RuntimeError('guest reported fatal/fallback state')
    lines = s.splitlines(); i = 0
    for line in lines:
        if i < len(BASE) and line == 'VORAMNIA: ' + BASE[i]: i += 1
    return i == len(BASE)

def last_value(s, key):
    m = re.findall(r'^VORAMNIA: '+re.escape(key)+r' (0x[0-9a-f]{16})\r?$', s, re.M)
    if not m: raise RuntimeError('missing serial value: '+key)
    return int(m[-1], 16)

def pixels(path):
    raw = path.read_bytes(); m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+255\s', raw)
    if not m: raise RuntimeError('bad PPM screenshot')
    w,h = map(int,m.groups()); data = raw[m.end():]
    if not (640<=w<=16384 and 480<=h<=16384) or len(data)!=w*h*3:
        raise RuntimeError('invalid screenshot dimensions or length')
    if len(set(data[::3])) < 4: raise RuntimeError('blank or implausibly uniform framebuffer')
    return w,h,data

def visual_change(before,after):
    a=pixels(before); b=pixels(after)
    if a[:2]!=b[:2] or a[2]==b[2]: raise RuntimeError('no independent visual change')
    return sum(a[2][i:i+3]!=b[2][i:i+3] for i in range(0,len(a[2]),3))

class QMP:
    def __init__(self,path,vm,deadline):
        self.sock=socket.socket(socket.AF_UNIX); self.sock.settimeout(5)
        while True:
            if vm.poll() is not None or time.monotonic()>deadline: raise RuntimeError('QMP connection deadline or VM exit')
            try: self.sock.connect(str(path)); break
            except (FileNotFoundError,ConnectionRefusedError): time.sleep(.1)
        self.f=self.sock.makefile('rwb'); self.seq=0
        if 'QMP' not in self._read(): raise RuntimeError('missing QMP greeting')
        self.call('qmp_capabilities')
    def _read(self):
        l=self.f.readline()
        if not l: raise RuntimeError('QMP closed')
        return json.loads(l)
    def call(self,cmd,**args):
        self.seq+=1; self.f.write((json.dumps({'execute':cmd,'arguments':args,'id':self.seq})+'\n').encode());self.f.flush()
        for _ in range(256):
            r=self._read()
            if r.get('id')!=self.seq:continue
            if 'error' in r: raise RuntimeError(str(r['error']))
            if 'return' not in r: raise RuntimeError('malformed QMP result')
            return r['return']
        raise RuntimeError('too many unrelated QMP events')
    def key(self,key):
        self.call('input-send-event',events=[{'type':'key','data':{'down':True,'key':{'type':'qcode','data':key}}}]);time.sleep(.12)
        self.call('input-send-event',events=[{'type':'key','data':{'down':False,'key':{'type':'qcode','data':key}}}]);time.sleep(.12)
    def close(self):self.f.close();self.sock.close()

def wait(vm,log,deadline,predicate):
    while time.monotonic()<deadline:
        s=log.read_text(errors='replace') if log.exists() else ''
        if any(x in s for x in BAD): raise RuntimeError('guest failure marker')
        if vm.poll() is not None: raise RuntimeError(f'VM prematurely exited: {vm.returncode}')
        if predicate(s):return s
        time.sleep(.1)
    raise TimeoutError('guest milestone deadline')

def settings_witness(m,vm,log,deadline,run,hardware_page=False,offline_status=None):
    """Prove real Settings interaction without moving icons or writing media."""
    baseline=log.read_text(errors='replace').count('VORAMNIA: INPUT APPLIED')
    prior=run/'before.ppm'; receipts=[]
    # Enum values are part of this revision's desktop/policy test contract.
    # F3 opens Updates, F4 returns unavailable, Tab advances page, Esc closes.
    decision=3 if offline_status is not None else 2
    actions=[('f3',1,0,0),('f4',1,0,decision),('tab',1,1,decision),('tab',1,2,decision)]
    if hardware_page:actions.extend([('tab',1,3,decision),('esc',0,3,0)])
    else:actions.append(('esc',0,2,0))
    for i,(key,opened,page,decision) in enumerate(actions,1):
        m.key(key)
        s=wait(vm,log,deadline,lambda v:v.count('VORAMNIA: INPUT APPLIED')>=baseline+i)
        actual=tuple(last_value(s,k) for k in ('SETTINGS OPEN','SETTINGS PAGE','UPDATE DECISION'))
        if actual!=(opened,page,decision):raise RuntimeError('wrong Settings state: '+str(actual))
        if offline_status is not None:
            actual_offline=last_value(s,'OFFLINE STATUS')
            if actual_offline!=(0 if i==1 else offline_status):raise RuntimeError('wrong offline inspection status')
        if tuple(last_value(s,k) for k in ('ICON X','ICON Y'))!=(24,56):
            raise RuntimeError('Settings interaction moved an icon')
        if not last_value(s,'REDRAW PIXELS'):raise RuntimeError('missing Settings redraw')
        shot=run/f'settings-{i}.ppm';m.call('screendump',filename=str(shot))
        changed=visual_change(prior,shot)
        receipts.append({'key':key,'settings_open':opened,'page':page,'update_decision':decision,'changed_pixels':changed})
        prior=shot
    if pixels(prior)!=pixels(run/'before.ppm'):raise RuntimeError('closing Settings did not restore desktop')
    return receipts

NOTE_FIXTURE=b'ABC 1\nE'

def note_record(disk):
    """Independently decode the synthetic acceptance note, not guest assertions."""
    with disk.open('rb') as f:
        f.seek(3*512);raw=f.read(1024)
    if len(raw)!=1024:raise RuntimeError('truncated note journal')
    records=[]
    for start in (0,512):
        p=raw[start:start+512]
        if p[:8]!=b'VORANT01' or zlib.crc32(p[:508])!=struct.unpack_from('<I',p,508)[0]:continue
        generation,length=struct.unpack_from('<QI',p,8)
        if generation and length<=240:records.append((generation,p[20:20+length]))
    if not records:raise RuntimeError('no valid note record')
    if len(records)==2 and records[0][0]==records[1][0]:raise RuntimeError('ambiguous note generation')
    return max(records,key=lambda x:x[0])

def note_witness(m,vm,log,deadline,run,disk,mode,reference=None):
    baseline=log.read_text(errors='replace').count('VORAMNIA: INPUT APPLIED')
    before=digest(disk)
    with disk.open('rb') as f:layout=f.read(3*512)
    desktop=run/'notes-desktop.ppm';m.call('screendump',filename=str(desktop))
    def key(k,opened,length):
        nonlocal baseline
        m.key(k);baseline+=1
        s=wait(vm,log,deadline,lambda v:v.count('VORAMNIA: INPUT APPLIED')>=baseline)
        if (last_value(s,'NOTES OPEN'),last_value(s,'NOTES LENGTH'))!=(opened,length):
            raise RuntimeError('unexpected note editor state')
        return s
    if mode=='write':
        key('f5',1,0)
        for k,length in [('a',1),('b',2),('c',3),('spc',4),('1',5),('ret',6),('d',7),('backspace',6),('e',7)]:
            key(k,1,length)
        if digest(disk)!=before:raise RuntimeError('unsaved note changed storage')
        s=key('f2',1,7)
        if (last_value(s,'NOTE SAVED GENERATION'),last_value(s,'NOTE SAVED LENGTH'))!=(1,7):
            raise RuntimeError('wrong note save receipt')
    elif mode=='restore':
        s=log.read_text(errors='replace')
        if (last_value(s,'NOTE RESTORED GENERATION'),last_value(s,'NOTE RESTORED LENGTH'))!=(1,7):
            raise RuntimeError('wrong restored note receipt')
        key('f5',1,7)
    else:raise ValueError('unsupported note test mode')
    if note_record(disk)!=(1,NOTE_FIXTURE):raise RuntimeError('stored note differs from typed fixture')
    shot=run/'notes-saved.ppm';m.call('screendump',filename=str(shot));visual_change(desktop,shot)
    if reference is not None and pixels(shot)!=pixels(reference):raise RuntimeError('restored note framebuffer differs')
    key('esc',0,7)
    closed=run/'notes-closed.ppm';m.call('screendump',filename=str(closed))
    if pixels(closed)!=pixels(desktop):raise RuntimeError('closing Notes did not restore desktop')
    with disk.open('rb') as f:
        if f.read(3*512)!=layout:raise RuntimeError('note editor changed layout sectors')
    if mode=='restore' and digest(disk)!=before:raise RuntimeError('reading note changed storage')
    return {'mode':mode,'generation':1,'length':7,'state_sha256':digest(disk)}

def request_witness(m,vm,log,deadline,run,disk):
    """Real local input; independently verify that only the request sector changes."""
    before=disk.read_bytes()
    if len(before)!=2048*512 or before[6*512:7*512]!=bytes(512):
        raise RuntimeError('request test requires an empty receipt')
    expected=b'VORARQ01'+hashlib.sha256(before[5*512:5*512+64]).digest()+bytes(472)
    requested=before[:6*512]+expected+before[7*512:]
    baseline=log.read_text(errors='replace').count('VORAMNIA: INPUT APPLIED')
    desktop=run/'request-desktop.ppm';m.call('screendump',filename=str(desktop))
    def key(k,opened,decision,request):
        nonlocal baseline
        m.key(k);baseline+=1
        s=wait(vm,log,deadline,lambda v:v.count('VORAMNIA: INPUT APPLIED')>=baseline)
        got=tuple(last_value(s,x) for x in ('SETTINGS OPEN','UPDATE DECISION','UPDATE REQUEST'))
        if got!=(opened,decision,request):raise RuntimeError('unexpected request state: '+str(got))
        return s
    key('f3',1,0,0)
    if disk.read_bytes()!=before:raise RuntimeError('opening Settings wrote state')
    s=key('f4',1,3,0)
    if last_value(s,'OFFLINE STATUS')!=7 or disk.read_bytes()!=before:raise RuntimeError('check changed state or rejected candidate')
    key('f6',1,3,1)
    if disk.read_bytes()!=requested:raise RuntimeError('request missing or changed unrelated bytes')
    approved=run/'request-saved.ppm';m.call('screendump',filename=str(approved));visual_change(desktop,approved)
    key('f7',1,3,2)
    if disk.read_bytes()!=before:raise RuntimeError('cancel failed to restore exact state')
    cancelled=run/'request-cancelled.ppm';m.call('screendump',filename=str(cancelled));visual_change(approved,cancelled)
    key('f6',1,3,1)
    if disk.read_bytes()!=requested:raise RuntimeError('fresh request not bound to candidate')
    key('esc',0,0,1)
    closed=run/'request-closed.ppm';m.call('screendump',filename=str(closed))
    if pixels(closed)!=pixels(desktop):raise RuntimeError('request UI did not restore desktop')
    return {'requested':True,'cancelled':True,'requested_again':True,'only_sector_6_changed':True,'before_sha256':hashlib.sha256(before).hexdigest(),'after_sha256':digest(disk)}

def regular(path):
    if not path.is_file() or path.is_symlink(): raise ValueError('requires a regular nonsymlink file: '+str(path))
    return path.resolve()

def run_boot(a,q,image,code,vars_,disk,run,expected,compare_framebuffer=True,note_mode=None,note_reference=None,offline_status=None,request_mode=False):
    run.mkdir(); log=run/'serial.log'; stderr=run/'qemu.stderr'; deadline=time.monotonic()+a.timeout
    with tempfile.TemporaryDirectory(prefix='vora-') as temp:
        t=pathlib.Path(temp); nv=t/'vars.fd';shutil.copyfile(vars_,nv); sock=t/'qmp.sock'
        cmd=[q,'-machine','q35','-accel','tcg','-cpu','max','-m',str(a.memory),'-smp','1','-display','none','-monitor','none','-nic','none','-no-reboot','-qmp',f'unix:{sock},server=on,wait=off',
             '-drive',f'if=pflash,format=raw,readonly=on,file={code}', '-drive',f'if=pflash,format=raw,file={nv}',
             '-drive',f'if=none,id=system,format=raw,readonly=on,file={image}', '-device','virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1',
             '-drive',f'if=none,id=state,format=raw,cache=directsync,file={disk}', '-device','virtio-blk-pci,drive=state,disable-modern=on,vectors=0', '-serial',f'file:{log}']
        (run/'command.json').write_text(json.dumps(cmd,indent=2)); before=digest(disk); result={'before_disk':before,'system_sha256':digest(image),'status':'FAIL'}
        with stderr.open('wb') as err, subprocess.Popen(cmd,stdout=subprocess.DEVNULL,stderr=err) as vm:
            m=None
            try:
                m=QMP(sock,vm,deadline); s=wait(vm,log,deadline,serial_ok);result['boot_seconds']=round(a.timeout-(deadline-time.monotonic()),3)
                if last_value(s,'IDLE TICKS AFTER')<=last_value(s,'IDLE TICKS BEFORE'):raise RuntimeError('no observed tick advancement during idle')
                m.call('screendump',filename=str(run/'before.ppm'));pixels(run/'before.ppm')
                if expected is None:
                    # Desktop default icon 0 is (24,56) on every supported viewport.
                    result['settings']=settings_witness(m,vm,log,deadline,run,hardware_page=note_mode is not None,offline_status=offline_status)
                    if digest(disk)!=before:raise RuntimeError('Settings unexpectedly wrote state media')
                    baseline=log.read_text(errors='replace').count('VORAMNIA: INPUT APPLIED')
                    for i,key in enumerate(['right','down','right']):
                        m.key(key);s=wait(vm,log,deadline,lambda v:v.count('VORAMNIA: INPUT APPLIED')>=baseline+i+1)
                    xy=(last_value(s,'ICON X'),last_value(s,'ICON Y'))
                    if xy!=(26,57) or last_value(s,'REDRAW PIXELS')==0:raise RuntimeError('unexpected real input coordinates/redraw')
                    m.call('screendump',filename=str(run/'after.ppm'));result['changed_pixels']=visual_change(run/'before.ppm',run/'after.ppm')
                    m.key('f2');s=wait(vm,log,deadline,lambda v:'VORAMNIA: SAVED Y ' in v)
                    expected=(last_value(s,'SAVED GENERATION'),last_value(s,'SAVED X'),last_value(s,'SAVED Y'))
                    if expected!=(1,26,57):raise RuntimeError('wrong save receipt')
                else:
                    got=tuple(last_value(s,'RESTORED '+k) for k in ('GENERATION','X','Y'))
                    if got!=expected:raise RuntimeError(f'wrong restored state: {got}')
                    if compare_framebuffer and pixels(run/'before.ppm')!=pixels(run.parent/'boot-1'/'after.ppm'):raise RuntimeError('restored framebuffer differs from committed layout')
                if note_mode:result['note']=note_witness(m,vm,log,deadline,run,disk,note_mode,note_reference)
                if request_mode:result['request']=request_witness(m,vm,log,deadline,run,disk)
                time.sleep(.5);s=log.read_text(errors='replace')
                if any(x in s for x in BAD) or vm.poll() is not None:raise RuntimeError('late guest failure')
                m.call('quit');vm.wait(timeout=10)
                if vm.returncode!=0:raise RuntimeError('nonzero controlled QEMU exit')
                after=digest(disk);result['after_disk']=after
                if run.name=='boot-1' and before==after:raise RuntimeError('state media never changed')
                if run.name!='boot-1' and note_mode!='write' and not request_mode and before!=after:raise RuntimeError('unexpected state media change on read-only restoration')
                result['layout']=expected;result['status']='PASS';return expected
            except Exception as e:
                result['error']=repr(e);raise
            finally:
                if vm.poll() is None:
                    vm.terminate()
                    try:vm.wait(timeout=5)
                    except subprocess.TimeoutExpired:vm.kill();vm.wait()
                if m:m.close()
                result['exit_code']=vm.returncode; (run/'receipt.json').write_text(json.dumps(result,indent=2))

def main():
    p=argparse.ArgumentParser();p.add_argument('--image',type=pathlib.Path,default=pathlib.Path('build/voramnia.img'));p.add_argument('--code',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_CODE_4M.fd'));p.add_argument('--vars',type=pathlib.Path,default=pathlib.Path('/usr/share/OVMF/OVMF_VARS_4M.fd'));p.add_argument('--out',type=pathlib.Path,default=pathlib.Path('build/sovereignty-evidence'));p.add_argument('--offline-payload',type=pathlib.Path);p.add_argument('--memory',type=int,default=512);p.add_argument('--timeout',type=int,default=90);a=p.parse_args()
    q=shutil.which('qemu-system-x86_64');a.out=a.out.resolve();a.out.mkdir(parents=True,exist_ok=False)
    if not q or not a.code.is_file() or not a.vars.is_file():
        (a.out/'gate.json').write_text(json.dumps({'status':'BLOCKED','reason':'QEMU or matching OVMF missing','guest_boots':0},indent=2));raise SystemExit('BLOCKED: missing QEMU/OVMF')
    image,code,vars_=map(regular,(a.image,a.code,a.vars));
    if not (128<=a.memory<=4096 and 10<=a.timeout<=240):raise ValueError('invalid bounded VM configuration')
    disk=a.out/'state.img';initial=digest(image);expected=None;count=0
    if a.offline_payload:
        import owner_vm,offline_mailbox
        with tempfile.TemporaryDirectory(prefix='vora-mailbox-gate-') as tmp:
            root=pathlib.Path(tmp)/'owner'
            owner_vm.initialize(root,image,initial)
            offline_mailbox.stage(root,a.offline_payload,(0,0,21))
            shutil.copyfile(root/'state.img',disk)
    else:state_image(disk)
    receipt={'status':'FAIL','image_sha256':initial,'code_sha256':digest(code),'vars_sha256':digest(vars_),'qemu':subprocess.check_output([q,'--version'],text=True).splitlines()[0],'guest_boots':0}
    try:
        for i in range(1,4):
            expected=run_boot(a,q,image,code,vars_,disk,a.out/f'boot-{i}',expected,note_mode='write' if i==1 else 'restore',note_reference=None if i==1 else a.out/'boot-1'/'notes-saved.ppm',offline_status=7 if a.offline_payload else None);count+=1
            if digest(image)!=initial:raise RuntimeError('system image was mutated')
        receipt['status']='PASS';receipt['layout']=expected
    except Exception as e:receipt['error']=repr(e);raise
    finally:receipt['guest_boots']=count;(a.out/'gate.json').write_text(json.dumps(receipt,indent=2))
if __name__=='__main__':main()
