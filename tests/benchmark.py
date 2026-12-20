"""Repeatable end-to-end warm-cache benchmark with an exact 60 s source."""
from pathlib import Path
import statistics
import subprocess as sp
import tempfile
import time

root = Path(__file__).resolve().parents[1]
ff = root/'dist'/'ffmpeg.exe'
app = root/'dist'/'VideoSlicer.exe'


def run(*args):
    return sp.run([str(a) for a in args],capture_output=True,creationflags=sp.CREATE_NO_WINDOW,
                  timeout=180,check=True).stdout


with tempfile.TemporaryDirectory(dir=root/'.build', prefix='slicer bench ') as directory:
    d=Path(directory)
    src=d/'60 seconds.mp4'
    run(ff,'-nostdin','-loglevel','error','-filter_complex',
        'testsrc2=size=1280x720:rate=30:duration=60[v];sine=frequency=440:sample_rate=48000:duration=60[a]',
        '-map','[v]','-map','[a]','-c:v','libx264','-g',30,'-threads',4,'-preset','veryfast','-crf',20,
        '-c:a','aac','-b:a','128k',src)
    info = run(ff,'-slicer-info',src)
    print('Input:',info.decode().strip(),src.stat().st_size, 'bytes',flush=True)
    assert info.split()[0]==b'60000000'
    pieces=d/'sources'
    pieces.mkdir()
    run(app,'--split',src,'20',pieces)
    inputs=sorted(pieces.glob('*.mp4'))
    assert len(inputs)==3
    for op in ['cut','join','assemble','split']:
        results=[]
        for i in range(6):
            folder=d/f'{op} {i}'
            folder.mkdir()
            if op=='cut':
                args=['--cut',src,'4','54',folder/'out.mp4']
            elif op=='join':
                args=['--join',src,folder/'out.mp4','0','10','13','23','25','35','39','49','50','60']
            elif op=='assemble':
                args=['--assemble',folder/'out.mp4',inputs[0],'0','16',inputs[1],'1','18',inputs[2],'1','18']
            else:
                args=['--split',src,'5',folder]
            start=time.perf_counter()
            run(app,*args)
            elapsed=(time.perf_counter()-start)*1000
            if i:
                results.append(round(elapsed))
            files=sorted(folder.glob('*.mp4'))
            assert len(files)==(12 if op=='split' else 1),len(files)
            for f in files:
                assert f.stat().st_size>500000
                if i==5:
                    dur=int(run(ff,'-slicer-info',f).split()[0])/1e6
                    assert abs(dur-(5 if op=='split' else 50))<.05,(f,dur)
                f.unlink()
            folder.rmdir()
        print(op,results,'median',statistics.median(results),'ms',flush=True)
