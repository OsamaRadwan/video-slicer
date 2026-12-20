"""Acceptance checks for multi-source programs, including picture and sound."""
from pathlib import Path
import sys
import tempfile
import time
sys.dont_write_bytecode=True
from join import app, root, ffmpeg, ff, run, packets, inspect, sound, tone, sha

build=root/'.build'
red=build/'Red scene.mp4'
blue=build/'Blue scene.mp4'
silent=build/'Vertical silent.mp4'


def create(path,color,hz=0,size='320x180',rate=24,sample_rate=48000):
    graph=f'color=c={color}:size={size}:rate={rate}:duration=4[v]'
    if hz: graph+=f';sine=frequency={hz}:sample_rate={sample_rate}:duration=4[a]'
    opts=['-filter_complex',graph,'-map','[v]']
    if hz: opts+=['-map','[a]','-c:a','aac','-b:a','128k']
    ff(*opts,'-c:v','libx264','-g',rate,'-threads:v',2,'-pix_fmt','yuv420p',path)


def assemble(dest,edits,precise=False,status=0):
    args=[k for edit in edits for k in edit]
    start=time.perf_counter()
    run(app,'--assemble',dest,*args,*(['--precise'] if precise else []),status=status)
    ms=round(1000*(time.perf_counter()-start))
    if status==0:
        duration=sum(b-a for _,a,b in edits)
        meta=inspect(dest)
        assert abs(int(meta[0])/1e6-duration)<.075,(meta,duration)
        ff('-xerror','-i',dest,'-map','0:v:0','-map','0:a?','-f','null','-')
    assert not list(dest.parent.glob('.slicer-*')) and not list(dest.parent.glob('slicer-*.mov'))
    return ms


def pictures(path):
    buf=ff('-i',path,'-map','0:v:0','-vf','fps=24,scale=32:32','-pix_fmt','rgb24','-threads:v','1','-f','rawvideo','pipe:1')
    def pixel(sec,x=16,y=16):
        i=(round(sec*24)*32*32+32*y+x)*3
        return tuple(buf[i:i+3])
    return pixel


def rgb(px,idx):
    return len(px)==3 and px[idx]>195 and sum(px)-px[idx]<50


def fixtures():
    create(red,'red',220)
    create(blue,'blue',880)
    create(silent,'lime',size='180x320',rate=30)


def check(d):
    src=d/"لقطة 'B' & clip.mp4"
    src.write_bytes(blue.read_bytes())
    before=[sha(f) for f in (red,src,silent)]
    cuts=[(red,0,1),(src,1,2),(red,3,4),(src,0,1)]
    out=d/'reordered.mp4'
    elapsed=assemble(out,cuts)
    a,b=packets(red),packets(src)
    assert packets(out)==a[:24]+b[24:48]+a[72:]+b[:24],'Auto did not keep compatible packets'
    assert set(packets(out,'a'))<=set(packets(red,'a')+packets(src,'a'))
    samples=sound(out)
    for i,hz in enumerate([220,880,220,880]):
        assert abs(tone(samples,i+.5)-hz)<=20
    print('OK  A/B/A/B preserved exactly 96 video packets, original AAC and four distinct ranges in',elapsed,'ms')

    # A failed probe must not shift any later input's source index.
    lines=run(ffmpeg,'-slicer-info',src,d/'missing.mp4',silent,red).splitlines()
    assert len(lines)==4 and lines[1]==b'!' and lines[2].split()[1:3]==[b'180',b'320']
    library=d/'sources'
    library.mkdir()
    series=[]
    for i in range(66):
        clip=library/f'part {i:03}.mp4'
        clip.write_bytes((src if i%2 else red).read_bytes())
        series.append((clip,0,1))
    assembled=d/'collection.mp4'
    elapsed=assemble(assembled,series)
    assert packets(assembled)==(a[:24]+b[:24])*33
    print('OK  66 distinct files across probe groups in',elapsed,'ms with no skipped or duplicated frames')

    other=d/'square.mov'
    create(other,'red',440,'240x240',25,44100)
    mixed=d/'mixed.mp4'
    edits=[(red,.375,1.625),(silent,.5,1.5),(src,1.25,2),(other,.6,1.6)]
    assemble(mixed,edits)
    assert inspect(mixed)[1:3]==['320','180']
    meta=inspect(mixed)
    assert 23.9<=int(meta[3])/int(meta[4])<=30.1,meta
    picture=pictures(mixed)
    test=[(.5,0,220),(1.7,1,0),(2.6,2,880),(3.5,0,440)]
    samples=sound(mixed)
    for sec,channel,hz in test:
        assert rgb(picture(sec),channel),(sec,picture(sec))
        assert abs(tone(samples,sec)-hz)<=20,(sec,tone(samples,sec),hz)
    assert max(picture(1.7,2))<16 and rgb(picture(1.7,16,1),1)
    assert max(picture(3.5,2))<16 and rgb(picture(3.5,16,1),0)
    assert max(map(abs,samples[round(1.4*48000):round(2.1*48000)]))<3
    print('OK  portrait, landscape, square, 24/25/30 fps, MP4/MOV, 44.1/48 kHz and timed silence')

    vertical=d/'vertical.mp4'
    assemble(vertical,[(silent,.5,1.5),(src,.5,1.5)],True)
    assert inspect(vertical)[1:3]==['180','320']
    picture=pictures(vertical)
    samples=sound(vertical)
    assert rgb(picture(.4),1) and rgb(picture(1.4),2) and max(picture(1.4,16,1))<12
    assert tone(samples,.4)==0 and abs(tone(samples,1.4)-880)<=20
    rot=d/'rotated.mov'
    ff('-display_rotation','90','-i',red,'-c','copy',rot)
    rotated=d/'rotated edit.mp4'
    assemble(rotated,[(rot,.25,1.25),(blue,.5,1.5)])
    assert inspect(rotated)[1:3]==['180','320']
    picture=pictures(rotated)
    assert rgb(picture(.5,3,2),0) and rgb(picture(1.5),2) and max(picture(1.5,16,1))<16
    print('OK  first checked source controls canvas, rotation applied once and first clip may be silent')

    dual=d/'two tracks.mkv'
    ff('-i',red,'-i',blue,'-map','0:v','-map','0:a','-map','1:a','-c','copy',dual)
    stereo=d/'extra track.mp4'
    assemble(stereo,[(silent,0,1),(dual,.25,1.25),(other,1,2)])
    assert inspect(stereo)[10]=='2'
    main=sound(stereo)
    aux=d/'track two.mp4'
    ff('-i',stereo,'-map','0:a:1','-c','copy',aux)
    second=sound(aux)
    for i,(left,right) in enumerate([(0,0),(220,880),(440,0)]):
        assert abs(tone(main,i+.5)-left)<=20 and abs(tone(second,i+.5)-right)<=20
    print('OK  both audio tracks retained, absent tracks filled with silence')

    many=d/'thirteen.mp4'
    spans=[(red,.25,.75),(silent,.25,.75),(src,1,1.5),(other,.2,.7)]*3+[(silent,0,.5)]
    assemble(many,spans)
    px=pictures(many)
    samples=sound(many)
    assert abs(len(samples)/48000-6.5)<.023
    for i,(channel,hz) in enumerate([(0,220),(1,0),(2,880),(0,440)]*3+[(1,0)]):
        sec=i*.5+.25
        assert rgb(px(sec),channel) and abs(tone(samples,sec)-hz)<=20,(i,px(sec),tone(samples,sec))
    print('OK  13 mixed sources in bounded render groups keep all transitions in sync')

    silent2=d/'silent wide.mp4'
    ff('-i',src,'-an','-c','copy',silent2)
    quiet=d/'quiet.mp4'
    assemble(quiet,[(silent,0,1),(silent2,.5,1.5)])
    assert inspect(quiet)[10]=='0'
    bad=d/'invalid.mp4'
    assemble(bad,[(red,0,1),(blue,1,5)],status=2)
    assemble(bad,[(red,0,1),(d/'missing.mp4',1,2)],status=3)
    assemble(red,cuts,status=4)
    assemble(src,cuts,status=4)
    saved=sha(out)
    assemble(out,cuts,status=4)
    assert not bad.exists() and sha(out)==saved and before==[sha(f) for f in (red,src,silent)]
    print('OK  no artificial sound track, invalid ranges, missing files and overwrite protection')
    print('All multi-video checks passed.')


if __name__=='__main__':
    fixtures()
    if '--fixtures' not in sys.argv:
        with tempfile.TemporaryDirectory(prefix='many sources ',dir=build) as directory:
            check(Path(directory))
