import importlib.util, pathlib, tempfile
p=pathlib.Path(__file__).resolve().parents[1]/'tools'/'sovereignty_gate.py'; spec=importlib.util.spec_from_file_location('gate',p);g=importlib.util.module_from_spec(spec);spec.loader.exec_module(g)
lines=['VORAMNIA: '+x for x in g.BASE]; complete='\n'.join(lines);assert g.serial_ok(complete)
for i in range(len(lines)):assert not g.serial_ok('\n'.join(lines[:i]+lines[i+1:]))
assert not g.serial_ok('\n'.join(reversed(lines)))
for bad in g.BAD:
    try:g.serial_ok(complete+'\n'+bad)
    except RuntimeError:pass
    else:raise AssertionError('accepted fatal marker')
try:g.last_value(complete,'MISSING')
except RuntimeError:pass
else:raise AssertionError('accepted missing value')
with tempfile.TemporaryDirectory() as tmp:
    t=pathlib.Path(tmp);a=t/'a.ppm';b=t/'b.ppm';h=b'P6\n640 480\n255\n';data=bytes(range(256))*3600;assert len(data)==640*480*3
    a.write_bytes(h+data);b.write_bytes(h+data)
    try:g.visual_change(a,b)
    except RuntimeError:pass
    else:raise AssertionError('accepted identical screenshots')
    b.write_bytes(h+bytes(len(data)))
    try:g.visual_change(a,b)
    except RuntimeError:pass
    else:raise AssertionError('accepted blank screenshot')
    b.write_bytes(h+b'\xff'+data[1:]);assert g.visual_change(a,b)==1
    b.write_bytes(h+data[:-1])
    try:g.pixels(b)
    except RuntimeError:pass
    else:raise AssertionError('accepted truncated screenshot')
    g.state_image(t/'state.img');assert (t/'state.img').stat().st_size==2048*512
print('PASS: 11 missing markers, reversed order, 5 fatal/fallback markers, missing value, unchanged/blank/truncated screenshot rejection, changed pixel witness and state image size.')
