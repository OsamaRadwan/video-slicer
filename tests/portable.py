"""Smoke-test the packaged GUI and CLI from a new, non-ASCII directory."""
import ctypes as c
from ctypes import wintypes as w
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import zipfile

sys.stdout.reconfigure(encoding='utf-8')
root = Path(__file__).resolve().parents[1]
ui = c.WinDLL('user32', use_last_error=True)
callback = c.WINFUNCTYPE(w.BOOL,w.HWND,w.LPARAM)
ui.EnumWindows.argtypes = [callback,w.LPARAM]
ui.GetWindowThreadProcessId.argtypes = [w.HWND,c.POINTER(w.DWORD)]
ui.GetClassNameW.argtypes = [w.HWND,w.LPWSTR,c.c_int]
ui.GetWindowTextW.argtypes = [w.HWND,w.LPWSTR,c.c_int]
ui.PostMessageW.argtypes = [w.HWND,w.UINT,w.WPARAM,w.LPARAM]
ui.SendMessageW.argtypes = [w.HWND,w.UINT,w.WPARAM,w.LPARAM]
ui.SendMessageW.restype = w.LRESULT if hasattr(w,'LRESULT') else c.c_ssize_t


def locate(child):
    result = []

    @callback
    def check(hwnd, _):
        pid = w.DWORD()
        ui.GetWindowThreadProcessId(hwnd,c.byref(pid))
        if pid.value != child.pid:
            return True
        text = c.create_unicode_buffer(1000)
        ui.GetClassNameW(hwnd,text,1000)
        if text.value == 'VideoSlicerWindow':
            ui.GetWindowTextW(hwnd,text,1000)
            result.append((hwnd,text.value))
        return True
    ui.EnumWindows(check,0)
    return result


def gui(app, source=None, force_after=None, edit=False, other=None):
    startup = subprocess.STARTUPINFO()
    startup.dwFlags = subprocess.STARTF_USESHOWWINDOW
    startup.wShowWindow = subprocess.SW_HIDE
    start=time.perf_counter()
    args=[app,source] if source else [app]
    if other and edit:
        args=[app,'--edit-many',source,'0','2',other,'2','4']
    elif other:
        args=[app,source,other]
    elif edit:
        args=[app,'--edit',source,'0','4','8','12']
    proc=subprocess.Popen(args,startupinfo=startup)
    try:
        while time.perf_counter()-start<12:
            assert proc.poll() is None, proc.returncode
            matches=locate(proc)
            if matches and (not source or source.name in matches[0][1]):
                hwnd,title=matches[0]
                print(f'Window ready in {(time.perf_counter()-start)*1000:.0f} ms: {title}')
                assert 'Video Slicer' in title
                if force_after is not None:
                    time.sleep(force_after)
                    proc.kill()
                    proc.wait(5)
                    time.sleep(.35)
                    # A lingering worker locks its executable on Windows.
                    with (app.parent/'ffmpeg.exe').open('r+b'):
                        pass
                    return
                time.sleep(.6)
                assert ui.PostMessageW(hwnd,0x10,0,0)
                assert proc.wait(5)==0
                return
            time.sleep(.01)
        raise TimeoutError('No test window')
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(5)
            time.sleep(.5)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


for row in (root/'SHA256SUMS.txt').read_text().splitlines():
    digest, name = row.split('  ')
    assert sha(root/name)==digest
    with zipfile.ZipFile(root/name) as z:
        assert z.testzip() is None
        print('Archive integrity passed:',name)

with tempfile.TemporaryDirectory(dir=root/'.build',prefix='تجربة video ') as directory:
    d = Path(directory)
    with zipfile.ZipFile(root/'VideoSlicer-1.2.0-win-x64.zip') as z:
        assert set(z.namelist())=={'VideoSlicer.exe','ffmpeg.exe','GUIDE.txt','ThirdPartyNotices.txt','COPYING.GPLv2.txt'}
        z.extractall(d)
    app=d/'VideoSlicer.exe'
    media=d/'إختبار 1.mp4'
    media.write_bytes((root/'.build'/'sample 01.mp4').read_bytes())
    before=sha(media)
    gui(app)
    gui(app,media)
    gui(app,media,edit=True)
    other=d/'فيديو آخر.mp4'
    other.write_bytes((root/'.build'/'Vertical silent.mp4').read_bytes())
    gui(app,media,other=other)
    gui(app,media,edit=True,other=other)
    for delay in (0, .005, .02, .04, .08):
        gui(app,media,delay)
    print('All five abrupt-startup close tests released the media engine.')
    clips=d/'results';clips.mkdir()
    subprocess.run([app,'--split',media,'4',clips],timeout=20,check=True)
    parts=list(clips.glob('*.mp4'))
    assert len(parts)==3 and sha(media)==before and not list(clips.glob('.slicer-*'))
    for item in parts:
        subprocess.run([d/'ffmpeg.exe','-v','error','-xerror','-i',item,'-f','null','-'],
                       creationflags=subprocess.CREATE_NO_WINDOW,timeout=30,check=True)
    combined=d/'joined.mp4'
    subprocess.run([app,'--join',media,combined,'0','4','8','12'],timeout=20,check=True)
    meta=subprocess.check_output([d/'ffmpeg.exe','-slicer-info',combined],
                                 creationflags=subprocess.CREATE_NO_WINDOW,timeout=20).split()
    assert abs(int(meta[0])-8000000)<50000 and sha(media)==before
    subprocess.run([d/'ffmpeg.exe','-v','error','-xerror','-i',combined,'-f','null','-'],
                   creationflags=subprocess.CREATE_NO_WINDOW,timeout=30,check=True)
    mixed=d/'تجربة.mp4'
    subprocess.run([app,'--assemble',mixed,media,'0','1',other,'1','2',media,'8','9'],timeout=40,check=True)
    meta=subprocess.check_output([d/'ffmpeg.exe','-slicer-info',mixed],
                                 creationflags=subprocess.CREATE_NO_WINDOW,timeout=20).split()
    assert abs(int(meta[0])-3000000)<50000 and meta[1:3]==[b'1280',b'720'] and meta[10]==b'1'
    subprocess.run([d/'ffmpeg.exe','-v','error','-xerror','-i',mixed,'-f','null','-'],
                   creationflags=subprocess.CREATE_NO_WINDOW,timeout=30,check=True)
    print('Packaged application passed, including Unicode paths, multiple inputs, separate clips and one MP4.')
