"""Exercise the one-video export end to end with packet, picture and sound checks."""
import array
import hashlib
from pathlib import Path
import subprocess as sp
import tempfile
import sys

root = Path(__file__).resolve().parents[1]
bins = Path(sys.argv[1]).resolve() if len(sys.argv)>1 else root/'dist'
app,ffmpeg = bins/'VideoSlicer.exe',bins/'ffmpeg.exe'


def run(*args, status=0):
    command = [str(a) for a in args]
    p = sp.run(command,capture_output=True,timeout=100,creationflags=sp.CREATE_NO_WINDOW)
    assert p.returncode==status,(command,p.returncode,p.stderr[:1800])
    return p.stdout


def ff(*args):
    return run(ffmpeg,'-loglevel','error','-nostdin','-y',*args)


def inspect(src):
    return run(ffmpeg,'-slicer-info',src).decode().split()


def join(src,dest,spans,precise=False,status=0):
    args=[a for span in spans for a in span]
    run(app,'--join',src,dest,*args, *(['--precise'] if precise else []),status=status)
    if not status:
        meta=inspect(dest)
        expected=sum(b-a for a,b in spans)
        assert abs(int(meta[0])/1e6-expected)<.075,(meta,expected)
        ff('-xerror','-threads',2,'-i',dest,'-map','0:v:0','-map','0:a?','-f','null','-')
        assert not list(dest.parent.glob('.slicer-*')) and not list(dest.parent.glob('slicer-*.mov'))


def packets(src,stream='v'):
    data=ff('-i',src,'-map','0:'+stream+':0','-c','copy','-f','framemd5','pipe:1')
    return [r.split(',')[5].strip() for r in data.decode().splitlines() if r.startswith('0,')]


def make_fixture(path):
    graph=''
    for i,(color,tone) in enumerate([('red',220),('lime',440),('blue',880)]):
        graph+=f'color=c={color}:size=320x180:rate=24:duration=2[v{i}];'
        graph+=f'sine=frequency={tone}:sample_rate=48000:duration=2[a{i}];'
    graph+='[v0][a0][v1][a1][v2][a2]concat=n=3:v=1:a=1[v][a]'
    ff('-filter_complex',graph,'-map','[v]','-map','[a]','-c:v','libx264','-threads',2,
       '-g',48,'-pix_fmt','yuv420p','-c:a','aac',path)
    assert abs(int(inspect(path)[0])-6000000)<1000


def colours(src):
    rgba=ff('-i',src,'-map','0:v:0','-vf','scale=8:8','-fps_mode','passthrough','-threads:v','1',
            '-pix_fmt','rgb24','-f','rawvideo','pipe:1')
    return [max(range(3),key=lambda c:rgba[i+c]) for i in range(0,len(rgba),8*8*3)]


def sound(src):
    data=ff('-i',src,'-map','0:a:0','-ar','48000','-ac',1,'-f','s16le','pipe:1')
    samples=array.array('h',data)
    return samples


def tone(samples,sec):
    part=samples[round((sec-.05)*48000):round((sec+.05)*48000)]
    return 10*sum(a<=0<b for a,b in zip(part,part[1:]))


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_join(folder):
    d=Path(folder)
    src=root/'.build'/'sample 01.mp4'
    before=sha(src)
    ref=packets(src)
    out=d/'one edit.mp4'
    join(src,out,[(0,4),(8,12)])
    assert packets(out)==ref[:120]+ref[240:]
    assert set(packets(out,'a'))<=set(packets(src,'a'))
    print('OK  removed 4 seconds, retained 240 original video packets and original AAC')
    rev=d/'reordered.mp4'
    join(src,rev,[(8,10),(0,2),(4,6)])
    assert packets(rev)==ref[240:300]+ref[:60]+ref[120:180]
    print('OK  joined segments in list order, including a backward seek')
    both=d/'unchanged.mp4'
    join(src,both,[(0,.75),(.75,2.675),(2.675,3),(3,12)])
    assert packets(both)==ref
    print('OK  splits with no removal preserve every source frame once')

    scene=d/"اختبار picture & sound's.mp4"
    make_fixture(scene)
    spans=[(4.25,5.5),(.25,1.75)]
    joined=d/'result 1.mp4'
    join(scene,joined,spans)
    frames=colours(joined)
    assert frames==[2]*30+[0]*36,(frames,len(frames))
    samples=sound(joined)
    assert abs(len(samples)/48000-2.75)<.025,len(samples)
    assert abs(tone(samples,1.17)-880)<=20 and abs(tone(samples,1.33)-220)<=20
    print('OK  non-keyframe cuts preserve a blue-to-red transition with the expected audio change')
    staged=d/'long list.mp4'
    many=[(4.5,4.75),(.25,.5)]*5+[(2.5,2.75)]
    join(scene,staged,many,True)
    frames=colours(staged)
    assert frames==([2]*6+[0]*6)*5+[1]*6,(frames,len(frames))
    samples=sound(staged)
    assert abs(len(samples)/48000-2.75)<.025,len(samples)
    for i,expected in enumerate([880,220]*5+[440]):
        hz=tone(samples,.125+i*.25)
        assert abs(hz-expected)<=20,(i,hz,expected)
    print('OK  11 ranges across multiple render groups, 66 frames and 11 matching tones')

    rapid=d/'rapid.mp4'
    short=[(.002,.101),(4.004,4.115)]*25
    join(scene,rapid,short)
    assert colours(rapid)==[0,0,2,2]*25
    samples=sound(rapid)
    assert abs(len(samples)/48000-5.25)<.023,len(samples)
    assert abs(tone(samples,5.19)-880)<=20
    print('OK  50 fractional-frame ranges keep the 5.25 second sequence in sync')
    copied=d/'many keyframes.mp4'
    join(scene,copied,[(0,2),(4,6)]*15)
    original=packets(scene)
    assert packets(copied)==(original[:48]+original[96:])*15
    samples=sound(copied)
    assert abs(len(samples)/48000-60)<.022,len(samples)
    assert abs(tone(samples,57.90)-220)<=20 and abs(tone(samples,58.10)-880)<=20
    print('OK  30 keyframe ranges retain the source video and stay within one AAC packet')

    partial=d/'partial soundtrack.mp4'
    ff('-i',scene,'-t','1','-i',scene,'-map','0:v','-map','1:a','-c','copy',partial)
    for i,first in enumerate([.5,4.5]):
        dest=d/f'partial edit {i}.mp4'
        join(partial,dest,[(first,first+1),(5-first,6-first)],True)
        samples=sound(dest)
        assert abs(len(samples)/48000-2)<.023
        assert abs(tone(samples,i+.2)-220)<=20 and max(map(abs,samples[(1-i)*48000+5000:(1-i)*48000+14000]))<=1
    print('OK  a soundtrack that ends early leaves timed silence before or after an audible section')

    limit=[(round(i*.012,3),round((i+1)*.012,3)) for i in range(500)]
    join(scene,d/'all splits.mp4',limit)
    assert packets(d/'all splits.mp4')==original
    join(scene,d/'too many.mp4',limit+[(0,2)],status=2)
    print('OK  500 adjacent cuts keep the original sequence, 501 clips rejected')

    silent=d/'no audio.mp4'
    ff('-i',scene,'-an','-c:v','copy',silent)
    join(silent,d/'silent edit.mp4',spans,True)
    assert inspect(d/'silent edit.mp4')[10]=='0' and colours(d/'silent edit.mp4')==[2]*30+[0]*36
    join(silent,d/'silent list.mp4',short[:10],True)
    assert inspect(d/'silent list.mp4')[10]=='0' and colours(d/'silent list.mp4')==[0,0,2,2]*5
    dual=d/'two.mkv'
    ff('-i',scene,'-map','0:v','-map','0:a','-map','0:a','-c','copy',dual)
    join(dual,d/'two-out.mp4',spans)
    assert inspect(d/'two-out.mp4')[10]=='2'
    portrait=d/'vertical.mov'
    ff('-display_rotation',90,'-i',scene,'-c','copy',portrait)
    join(portrait,d/'vertical-out.mp4',spans)
    assert inspect(d/'vertical-out.mp4')[1:3]==['180','320']
    print('OK  no sound, two audio streams, portrait MOV and MKV input')
    saved=sha(out)
    join(src,out,[(0,1),(5,7)],status=4)
    join(src,src,[(0,1),(5,7)],status=4)
    join(src,d/'invalid.mp4',[(0,1),(7,6)],status=2)
    join(src,d/'invalid.mp4',[(0,1),(6,13)],status=2)
    join(src,d/'invalid.mkv',[(0,1),(5,7)],status=2)
    join(src,d/'invalid.mp4',[(0,1),(5,5.001)],status=4)
    assert sha(out)==saved and sha(src)==before and not (d/'invalid.mp4').exists()
    print('OK  source and existing files protected, bad intervals rejected')
    print('All one-video checks passed.')


if __name__=='__main__':
    with tempfile.TemporaryDirectory(dir=root/'.build',prefix='multi edit ') as folder:
        check_join(folder)
