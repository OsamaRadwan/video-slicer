"""End-to-end checks with generated media. No installed codecs or external test files."""
import hashlib
import statistics
import subprocess
import tempfile
import time
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
BIN = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / 'dist'
BUILD = ROOT / '.build'
BUILD.mkdir(exist_ok=True)
FF = BIN / 'ffmpeg.exe'
APP = BIN / 'VideoSlicer.exe'


def run(*cmd, code=0):
    p = subprocess.run([str(a) for a in cmd], capture_output=True, timeout=100,
                       creationflags=subprocess.CREATE_NO_WINDOW)
    assert p.returncode == code, (cmd, p.returncode, p.stderr[:1000])
    return p.stdout


def ff(*args):
    return run(FF, '-nostdin', '-loglevel', 'error', '-y', *args)


def info(src):
    fields = run(FF, '-slicer-info', src).decode().split()
    return dict(duration=int(fields[0])/1e6, w=int(fields[1]), h=int(fields[2]),
                rot=int(fields[7]), audio=int(fields[10]), codec=fields[11])


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def packets(src, track='v'):
    data = ff('-i', src, '-map', '0:'+track+':0', '-c', 'copy', '-f', 'framemd5', 'pipe:1')
    return [line.split(',')[5].strip() for line in data.decode().splitlines() if line.startswith('0,')]


def verify(src, duration, audio=1, eps=.15):
    meta = info(src)
    assert abs(meta['duration']-duration) < eps and meta['audio'] == audio, (src, meta, duration)
    ff('-xerror', '-threads', 3, '-i', src, '-map', '0:v:0', '-map', '0:a?', '-f', 'null', '-')
    return meta


def sample(dest, size='1280x720', fps='30', length=12, gop=60):
    ff('-filter_complex', f'testsrc2=size={size}:rate={fps}:duration={length}[v];'
       f'sine=frequency=330:sample_rate=48000:duration={length}[a]',
       '-map', '[v]', '-map', '[a]', '-c:v', 'libx264', '-g', gop, '-threads', 4,
       '-preset', 'veryfast', '-crf', 20, '-c:a', 'aac', '-b:a', '128k', dest)


src = BUILD / 'sample 01.mp4'
sample(src)
quiet=BUILD/'silent track.mp4'
ff('-i',src,'-filter_complex','sine=frequency=0:sample_rate=48000:duration=12[a]',
   '-map','0:v','-map','[a]','-c:v','copy','-c:a','aac',quiet)
pcm=ff('-i',quiet,'-map','0:a','-ac','2','-t','2','-f','s16le','pipe:1')
assert pcm == bytes(48000*2*4)
original = digest(src)
reference = packets(src)
assert len(reference) == 360
assert len(run(FF, '-slicer-strip', src)) == 14*128*72*4
print('OK  generated 12 s, 720p 30 fps, AAC, 14 thumbnails', flush=True)
with tempfile.TemporaryDirectory(prefix='slicer test ', dir=BUILD) as work:
    root = Path(work)
    output = root/'اختبار 1 (trim) & copy.mp4'
    run(APP, '--cut', src, '00:00:02.650', '6', output)
    verify(output, 4, eps=.04)
    assert packets(output) == reference[60:180]
    orig_audio = set(packets(src, 'a'))
    assert set(packets(output, 'a')) <= orig_audio
    print('OK  fast cut keeps compressed video and audio bytes, Arabic output name', flush=True)
    encoded = root/'precise clip.mp4'
    run(APP, '--cut', output, '0.5', '2.75', encoded, '--precise')
    verify(encoded, 2.25, eps=.04)
    assert len(packets(encoded)) in (67,68)
    print('OK  precise off-keyframe cut', flush=True)
    for ext in ['mp4','mov','mkv','ts']:
        file = root/('original.'+ext)
        ff('-i', src, '-c', 'copy', file)
        folder = root/ext
        folder.mkdir()
        run(APP, '--split', file, '00:02', folder)
        parts = sorted(folder.iterdir())
        assert len(parts) == 6, parts
        joined = []
        for part in parts:
            verify(part, 2, eps=.1)
            joined.extend(packets(part))
        assert len(joined)==360, (ext,len(joined))
        if ext!='ts':
            assert joined == reference, ext
        print(f'OK  {ext} timed split, 6 clips, 360 complete video packets', flush=True)
    folder = root/'precise'
    folder.mkdir()
    run(APP, '--split', src, '5.5', folder, '--precise')
    parts = sorted(folder.iterdir())
    assert len(parts)==3
    for p,d in zip(parts,[5.5,5.5,1]):
        verify(p,d,eps=.04)
    print('OK  precise timed split keeps a short final part', flush=True)

    silent = root/'silent.mp4'
    ff('-i', src, '-an', '-c:v', 'copy', silent)
    run(APP,'--cut',silent,1,4,root/'mute.mp4')
    verify(root/'mute.mp4',4,0)
    dual = root/'two.mkv'
    ff('-i', src, '-map','0:v', '-map','0:a', '-map','0:a', '-c','copy',dual)
    run(APP,'--cut',dual,'2.5','4.5',root/'two-out.mkv')
    verify(root/'two-out.mkv',2.5,2)
    run(APP,'--cut',dual,'2.5','4.5',root/'two-out.mp4','--precise')
    verify(root/'two-out.mp4',2,2)
    print('OK  silent video and two audio tracks', flush=True)
    rotated = root/'portrait.mov'
    ff('-display_rotation',90,'-i',src,'-c','copy',rotated)
    run(APP,'--cut',rotated,'2','3',root/'portrait-fast.mov')
    assert verify(root/'portrait-fast.mov',1)['rot']==3
    run(APP,'--cut',rotated,'2.5','3.5',root/'portrait-precise.mp4','--precise')
    props = verify(root/'portrait-precise.mp4',1)
    assert (props['w'],props['h'],props['rot'])==(720,1280,0), props
    print('OK  portrait orientation for copied and re-encoded video', flush=True)
    ntsc = root/'ntsc.mp4'
    sample(ntsc,'640x360','30000/1001',8,60)
    run(APP,'--cut',ntsc,2.5,6.006,root/'ntsc-fast.mp4')
    verify(root/'ntsc-fast.mp4',4.004,eps=.04)
    assert packets(root/'ntsc-fast.mp4')==packets(ntsc)[60:180]
    print('OK  29.97 fps packet boundaries', flush=True)
    special = root/'test.avi'
    ff('-i',src,'-c:v','mpeg4','-q:v',6,'-threads',3,'-c:a','pcm_s16le','-t',4,special)
    run(APP,'--cut',special,0,2,root/'avi.mkv')
    verify(root/'avi.mkv',2)
    print('OK  AVI to MKV stream copy', flush=True)

    saved = digest(output)
    run(APP,'--cut',src,2,6,output,code=4)
    assert digest(output)==saved
    run(APP,'--cut',src,2,6,src,code=4)
    run(APP,'--cut',src,3,2,root/'invalid.mp4',code=2)
    run(APP,'--cut',src,0,99,root/'invalid.mp4',code=2)
    run(APP,'--cut',src,'1:68',9,root/'invalid.mp4',code=2)
    run(APP,'--split',src,'0.01',root,code=2)
    run(APP,'--split',src,'0.75',root,code=4)
    bad=root/'bad.mp4'
    bad.write_bytes(b'bad input')
    run(APP,'--cut',bad,0,2,root/'bad-out.mp4',code=3)
    assert not (root/'invalid.mp4').exists() and not (root/'bad-out.mp4').exists()
    assert not list(root.rglob('.slicer-*')) and digest(src)==original
    print('OK  no overwrite, invalid data and ranges, unsplittable GOP, temporary cleanup', flush=True)

    elapsed = []
    for i in range(5):
        out = root/f'bench{i}.mp4'
        start=time.perf_counter()
        run(APP,'--cut',src,2,10,out)
        elapsed.append((time.perf_counter()-start)*1000)
    print(f'Fast 8 s cut with process start and verification: {elapsed}, median {statistics.median(elapsed):.0f} ms')
    quality=root/'bench-precise.mp4'
    start=time.perf_counter()
    run(APP,'--cut',src,2,10,quality,'--precise')
    print(f'Precise 8 s: {(time.perf_counter()-start)*1000:.0f} ms')
    verify(quality,8)
    assert digest(src)==original
print('All integration checks passed.')
