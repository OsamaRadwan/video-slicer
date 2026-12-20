// Runs the same window procedure and rendering path in a hidden test window.
#include "../src/main.cpp"
#include <stdexcept>
#include <iostream>
#include <psapi.h>
using namespace vs;
static void require(bool ok,const char* reason){
    if(!ok){std::cerr<<"FAILED: "<<reason<<std::endl;ExitProcess(1);}
}
static void pump(int ms){
    auto stop=GetTickCount64()+ms;
    MSG m;
    do{
        while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){
            TranslateMessage(&m);DispatchMessageW(&m);
        }
        Sleep(3);
    }while(GetTickCount64()<stop);
}
static void waitFor(std::function<bool()> done,int timeout,const char* name){
    auto start=GetTickCount64();
    while(!done() && GetTickCount64()-start<DWORD(timeout))pump(5);
    require(done(),name);
    std::cout<<name<<" "<<GetTickCount64()-start<<" ms\n";
}
static void snap(App& app,const wchar_t* name=nullptr){
    HDC screen=GetDC(app.hwnd);
    app.paint(screen);
    ReleaseDC(app.hwnd,screen);
    if(!name)return;
    if(app.edit){
        // The edit field has a separate native surface. Render it into its
        // own DC before compositing it with the parent window for inspection.
        SetWindowPos(app.hwnd,HWND_BOTTOM,-30000,-30000,0,0,SWP_NOACTIVATE|SWP_NOSIZE|SWP_SHOWWINDOW);
        RECT r;GetClientRect(app.edit,&r);
        auto dc=CreateCompatibleDC(app.buffer);
        auto bitmap=CreateCompatibleBitmap(app.buffer,r.right,r.bottom);
        auto old=SelectObject(dc,bitmap);
        SendMessageW(app.edit,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT|PRF_ERASEBKGND);
        auto b=app.modalBox();
        BitBlt(app.buffer,app.px(b.x+36),app.px(b.y+91),r.right,r.bottom,dc,0,0,SRCCOPY);
        SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
        ShowWindow(app.hwnd,SW_HIDE);
    }
    Gdiplus::Bitmap bmp(app.bitmap,nullptr);
    CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    require(bmp.Save((wstring(L".build\\")+name+L".png").c_str(),&png,nullptr)==Gdiplus::Ok,"snapshot");
}
static void resize(App& app,int w,int h,int dpi=96){
    app.scale=dpi/96.f;
    RECT r{0,0,app.px(w),app.px(h)};
    AdjustWindowRectExForDpi(&r,WS_OVERLAPPEDWINDOW,FALSE,0,dpi);
    SetWindowPos(app.hwnd,nullptr,0,0,r.right-r.left,r.bottom-r.top,SWP_NOZORDER|SWP_NOACTIVATE);
    SendMessageW(app.hwnd,WM_SIZE,SIZE_RESTORED,MAKELPARAM(app.px(w),app.px(h)));
}
static void click(App& a,int id){
    snap(a);
    auto it=std::find_if(a.hits.begin(),a.hits.end(),[&](auto& h){return h.id==id;});
    require(it!=a.hits.end(),"clickable control");
    int x=a.px(it->b.cx()),y=a.px(it->b.cy());
    SendMessageW(a.hwnd,WM_LBUTTONDOWN,0,MAKELPARAM(x,y));
    SendMessageW(a.hwnd,WM_LBUTTONUP,0,MAKELPARAM(x,y));
}
static void dragTo(App& a,int id,int x){
    snap(a);
    auto it=std::find_if(a.hits.begin(),a.hits.end(),[&](auto& h){return h.id==id;});
    require(it!=a.hits.end(),"draggable control");
    auto b=it->b;
    SendMessageW(a.hwnd,WM_LBUTTONDOWN,0,MAKELPARAM(a.px(b.cx()),a.px(b.cy())));
    x+=a.dragX;
    SendMessageW(a.hwnd,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(a.px(x),a.px(b.cy())));
    SendMessageW(a.hwnd,WM_LBUTTONUP,0,MAKELPARAM(a.px(x),a.px(b.cy())));
}
static void dropVideos(App& a,const Args& names){
    size_t size=sizeof(DROPFILES)+sizeof(wchar_t);
    for(auto& path:names)size+=(path.size()+1)*sizeof(wchar_t);
    HGLOBAL h=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,size);
    auto drop=static_cast<DROPFILES*>(GlobalLock(h));
    require(drop!=nullptr,"prepare file drop");
    drop->pFiles=sizeof(DROPFILES);drop->fWide=TRUE;
    auto p=reinterpret_cast<wchar_t*>(drop+1);
    for(auto& path:names){
        std::copy(path.begin(),path.end(),p);
        p+=path.size()+1;
    }
    GlobalUnlock(h);
    SendMessageW(a.hwnd,WM_DROPFILES,WPARAM(h),0);
}
static void multiVideo(App& a){
    auto red=fullPath(L".build\\Red scene.mp4");
    auto blue=fullPath(L".build\\Blue scene.mp4");
    auto green=fullPath(L".build\\Vertical silent.mp4");
    auto bad=fullPath(L"GUIDE.txt");
    a.edited=false;a.precise=false;
    a.importVideos({red,blue});
    waitFor([&]{return !a.loading && a.frame && a.thumbs.back();},12000,"load two videos");
    require(a.timeline.sourceCount==2 && a.media.path==red && a.timeline.total()==8000 && a.joined(),"two sources and one MP4");
    a.seek(1100);click(a,Cut);click(a,Include+1);
    require(a.timeline.selectedCount()==2 && a.timeline.total()==5100,"omit a clip without deletion");
    click(a,Row+2);
    a.seek(1100);click(a,Cut);
    require(a.timeline.clips[2]==Clip{0,1100,1} && a.timeline.clips[3]==Clip{1100,4000,1},"same cut time on another source");
    click(a,Include+3);
    require(a.timeline.total()==2200,"checked duration across two sources");
    auto plan=a.planFor(fullPath(L".build\\multi-ui-"+num(GetCurrentProcessId())+L".mp4"));
    require(plan.joined && plan.clips==vector<Clip>{{0,1100,0},{0,1100,1}},"only checked clips reach the exporter");
    Token token;
    auto result=exportAll(token,plan,[](int,int){});
    require(result.saved==1 && result.encoded && result.error.empty(),"GUI plan exports two off-keyframe clips");
    Media check;check.path=plan.files.front();
    require(inspect(token,check) && abs(check.duration-2200)<50 && check.audio==1,"GUI export duration and audio");
    DeleteFileW(check.path.c_str());
    click(a,SeparateOutput);
    auto separate=a.planFor(fullPath(L".build"));
    require(!separate.joined && separate.files.size()==2 && separate.files[0].find(L"Red scene")!=wstring::npos &&
        separate.files[1].find(L"Blue scene")!=wstring::npos,"separate clip filenames follow sources");
    click(a,JoinOutput);
    click(a,IncludeAll);require(a.timeline.selectedCount()==4,"include all");
    click(a,IncludeAll);require(!a.timeline.selectedCount(),"exclude all");
    snap(a);
    require(std::none_of(a.hits.begin(),a.hits.end(),[](const Hotspot& h){return h.id==Save || h.id==PlayList;}),"nothing selected disables export and preview");
    click(a,Back);click(a,Back);
    require(a.timeline.total()==2200 && a.timeline.selectedCount()==2,"undo checkbox changes");
    dropVideos(a,{green,bad});
    waitFor([&]{return !a.loading && a.frame && a.thumbs.back();},12000,"drop two files including invalid file");
    require(a.alert && a.timeline.total()==6200 && a.timeline.sourceCount==3 && a.media.path==green,"valid files append without losing edits");
    click(a,CloseNote);
    click(a,Back);require(a.timeline.sourceCount==2 && a.timeline.total()==2200 && a.media.path==blue,"undo import switches source");
    click(a,Forward);require(a.timeline.sourceCount==3 && a.media.path==green,"redo import");
    click(a,Earlier);click(a,Earlier);click(a,Earlier);click(a,Earlier);
    require(a.timeline.active==0 && a.timeline.current().source==2,"reorder source to first");
    a.timeline.mark(false,650);
    a.muted=true;
    click(a,PlayList);
    waitFor([&]{return a.listPlay && a.media.path==red;},11000,"preview moves between sources");
    require(a.timeline.active==1 && a.timeline.head<=1100,"source time updates during playlist");
    waitFor([&]{return a.listPlay && a.media.path==blue;},8000,"preview skips excluded range");
    require(a.timeline.active==3 && a.timeline.head<=1100,"handoff at matching source times");
    waitFor([&]{return !a.playing;},8000,"preview stops before excluded tail");
    require(a.timeline.head==1100 && a.timeline.active==3 && !a.previewFailed,"preview last checked frame");
    a.muted=false;
    a.selectSource(0);require(a.media.path==red,"choose a source");
    a.act(Reuse);require(a.timeline.clips.size()==6 && a.timeline.current()==Clip{0,4000,0},"reuse a source");
    click(a,Restore);
    require(a.timeline.clips.size()==3 && a.timeline.total()==12000 && a.media.path==red,"restore all imported files");
    a.importVideos({blue,red},true);
    a.onKey(VK_ESCAPE,false);pump(80);
    require(!a.loading && a.timeline.sourceCount==3 && a.timeline.total()==12000,"cancel import leaves edit untouched");
    a.edited=false;
    std::cout<<"Multi-source editor checks passed\n";
}
static void memory(const char* when){
    PROCESS_MEMORY_COUNTERS_EX mem{};
    GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS*)&mem,sizeof(mem));
    std::cout<<when<<": "<<mem.WorkingSetSize/1024<<" KiB working set, "<<mem.PrivateUsage/1024<<" KiB private\n";
}
static void exercise(){
    auto instance=GetModuleHandleW(nullptr);
    WNDCLASSW wc{};wc.lpszClassName=L"VideoSlicerUITest";wc.hInstance=instance;wc.lpfnWndProc=proc;
    RegisterClassW(&wc);
    App a;
    auto window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,wc.lpszClassName,L"UI test",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,0,0,1120,760,
        nullptr,nullptr,instance,&a);
    require(window!=nullptr,"window creation");
    resize(a,1100,704);
    snap(a,L"empty");memory("Idle");
    click(a,Help);snap(a,L"help");a.onKey(VK_ESCAPE,false);
    a.open(fullPath(L".build\\sample 01.mp4"));
    waitFor([&]{return a.loaded && a.frame;},12000,"first picture");
    waitFor([&]{return bool(a.thumbs.back());},15000,"timeline");
    snap(a,L"editor");memory("Paused");
    require(a.media.audio>0 && a.media.duration==12000,"sample metadata");
    click(a,Mute);require(a.muted,"mute");
    click(a,Toggle);
    waitFor([&]{return a.timeline.head>=500;},5000,"playing video");
    a.onKey('S',false);
    Ms first=a.timeline.head;
    waitFor([&]{return a.timeline.head>=first+250;},2000,"keep playing after split");
    a.onKey('S',false);
    require(a.playing && a.timeline.clips.size()==3 && a.timeline.total()==12000,"split twice while playing");
    click(a,Toggle);require(!a.playing,"pause");
    click(a,Restore);
    dragTo(a,LeftHandle,a.xAt(1250));dragTo(a,RightHandle,a.xAt(10250));
    require(abs(a.timeline.current().start-1250)<20 && abs(a.timeline.current().end-10250)<20,"trim");
    click(a,EditIn);SetWindowTextW(a.edit,L"1.25");a.onKey(VK_RETURN,false);
    click(a,EditOut);SetWindowTextW(a.edit,L"00:00:10.250");click(a,Confirm);
    require(a.timeline.current()==Clip{1250,10250},"time edits");
    snap(a);
    waitFor([&]{return a.actualStart==0 && a.keyFor==1250;},5000,"keyframe hint");
    snap(a,L"keyframe");
    click(a,Jump);SetWindowTextW(a.edit,L"4.250");click(a,Confirm);
    click(a,Cut);require(a.timeline.clips.size()==2 && a.timeline.current().start==4250,"manual split");
    require(a.joined(),"multi-cut defaults to one video");
    click(a,SeparateOutput);require(!a.joined(),"separate files option");
    click(a,JoinOutput);require(a.joined(),"join option");
    click(a,Back);require(a.timeline.clips.size()==1,"undo");
    click(a,Forward);require(a.timeline.clips.size()==2,"redo");
    click(a,Divide);SetWindowTextW(a.edit,L"2");snap(a,L"interval");click(a,Confirm);
    require(a.timeline.clips.size()==4 && a.timeline.current()==Clip{4250,6250},"interval split");
    click(a,EncodeMode);require(a.precise,"precise mode");
    a.seek(5200);
    waitFor([&]{return a.decoder && a.decoder->finished.load();},8000,"seek");pump(30);
    a.hot=0;snap(a,L"clips");
    resize(a,800,490);snap(a,L"small");
    require(a.visibleRows()>=2,"at least two clips shown in compact view");
    resize(a,1000,640,144);snap(a,L"large");
    resize(a,1100,704);
    click(a,Row+2);click(a,Remove+1);
    require(a.timeline.clips.size()==3 && a.timeline.active==1,"select and remove");
    click(a,Restore);
    require(a.timeline.clips.size()==1 && a.timeline.current().length()==12000,"reset");
    a.seek(8000);a.onKey('S',false);
    a.seek(2000);click(a,Cut);
    require(a.timeline.clips==vector<Clip>{{0,2000},{2000,8000},{8000,12000}},"split out of order");
    click(a,Remove+1);
    require(a.timeline.clips==vector<Clip>{{0,2000},{8000,12000}} && a.joined(),"remove middle section");
    click(a,Earlier);
    require(a.timeline.clips==vector<Clip>{{8000,12000},{0,2000}} && a.timeline.active==0,"move earlier");
    click(a,Later);require(a.timeline.current().start==8000 && a.timeline.active==1,"move later");
    click(a,Back);require(a.timeline.current().start==8000 && a.timeline.active==0,"undo reorder");
    int tx=a.px(a.xAt(1100)),ty=a.px(a.film().cy());
    snap(a);
    SendMessageW(a.hwnd,WM_LBUTTONDOWN,0,MAKELPARAM(tx,ty));
    SendMessageW(a.hwnd,WM_LBUTTONUP,0,MAKELPARAM(tx,ty));
    require(a.timeline.active==1 && a.timeline.current().start==0,"timeline selects reordered clip");
    click(a,SeparateOutput);
    click(a,Remove);require(a.joined() && a.timeline.clips.size()==1,"one remaining range still uses exact boundaries");
    click(a,Restore);require(!a.joined(),"reset join state");
    a.zoom(.5,400);require(a.span==6000,"zoom");a.onKey('0',false);
    for(int i=0;i<25;i++){a.seek(i*335,true);pump(6);}
    pump(120);a.pause();
    click(a,Toggle);pump(40);click(a,Toggle);
    a.edited=false;
    a.open(fullPath(L".build\\silent track.mp4"));
    waitFor([&]{return !a.loading && a.frame;},10000,"reopen");
    a.muted=false;
    a.timeline.mark(false,1100);
    a.act(PlayRange);
    waitFor([&]{return !a.playing;},8000,"playback with silent AAC track");
    require(a.timeline.head==1100 && !a.previewFailed,"selection playback end");
    a.timeline.reset();
    a.timeline.head=400;a.timeline.split();a.timeline.head=4600;a.timeline.split();
    a.timeline.remove(1);a.timeline.mark(false,5250);
    a.timeline.head=4900;a.timeline.split();
    click(a,PlayList);require(a.listPlay && a.timeline.active==0,"play list from first clip");
    auto group=a.decoder;
    waitFor([&]{return a.listPlay && a.timeline.active>=1;},9000,"play across the removed section");
    require(a.decoder==group && a.timeline.head>=4600 && a.timeline.head<=5250,"preview moves over gap without restarting");
    waitFor([&]{return !a.playing;},12000,"preview all retained clips");
    require(a.timeline.active==2 && a.timeline.head==5250 && !a.previewFailed,"skip discarded interval and play adjacent clips");
    a.muted=true;
    a.timeline.moveActive(-1);a.timeline.moveActive(-1);
    click(a,PlayList);
    waitFor([&]{return a.listPlay && a.timeline.active==1;},9000,"reordered muted preview");
    require(a.timeline.head>=0 && a.timeline.head<400,"playhead jumps backwards on reversed cut");
    waitFor([&]{return !a.playing;},9000,"reordered preview completes");
    require(a.timeline.active==2 && a.timeline.head==4900 && !a.previewFailed,"muted preview end");
    a.muted=false;
    a.timeline.reset();
    a.exporting=true;a.progress=475;snap(a,L"exporting");a.exporting=false;
    memory("After edits");
    auto dest=fullPath(L".build\\cancel-test-"+num(GetCurrentProcessId())+L".mp4");
    ExportPlan plan{{a.media},{{0,4300},{5000,11500}},{dest},true,true};
    auto job=std::make_shared<Token>();
    Outcome outcome;
    std::thread encoder([&]{outcome=exportAll(*job,plan,[](int,int){});});
    waitFor([&]{std::lock_guard guard(job->lock);return job->child!=nullptr;},3000,"encoder launched");
    pump(150);
    job->cancel();encoder.join();
    require(outcome.cancelled && !exists(dest),"cancelled encode leaves no output");
    WIN32_FIND_DATAW file{};
    HANDLE found=FindFirstFileW(L".build\\.slicer-{*}.mp4",&file);
    require(found==INVALID_HANDLE_VALUE,"cancelled encode cleans temporary files");
    auto bad=fullPath(L"GUIDE.txt");
    a.open(bad);
    waitFor([&]{return !a.loading;},5000,"invalid input handled");
    require(a.alert && a.loaded && a.media.path==plan.sources.front().path,"invalid open keeps current video");
    multiVideo(a);
    auto scene=fullPath(L".build\\Morning light.mp4");
    if(exists(scene)){
        a.open(scene,{{0,2000},{4000,6000},{6000,8000},{10000,12000}});
        waitFor([&]{return !a.loading && a.media.path==scene && a.frame && a.thumbs.back();},12000,"scenic fixture");
        a.precise=false;
        require(a.joined() && a.timeline.clips.size()==4 && a.timeline.total()==8000,"open with a clip list");
        a.timeline.active=1;
        a.seek(5083);
        waitFor([&]{return a.decoder && a.decoder->finished;},10000,"scene playback position");pump(40);
        a.hot=0;
        snap(a,L"morning");
    }
    Args demo{fullPath(L"Examples\\Morning light.mp4"),fullPath(L"Examples\\Dune flight.mp4"),fullPath(L"Examples\\City lights.mp4")};
    if(std::all_of(demo.begin(),demo.end(),[](const wstring& s){return exists(s);})){
        a.edited=false;
        a.importVideos(demo,false,{{3000,6000,0},{1000,4000,1},{2000,5000,2}});
        waitFor([&]{return !a.loading && a.frame && a.thumbs.back() && a.media.path==demo[0];},15000,"three video sample");
        require(a.joined() && a.timeline.total()==9000 && a.timeline.sourceCount==3,"demo imports clip list");
        a.hot=0;snap(a,L"multi");
        click(a,Row+1);
        waitFor([&]{return a.frame && a.thumbs.back() && a.media.path==demo[1];},12000,"second sample");
        click(a,Include);a.hot=0;snap(a,L"dune");
        resize(a,800,490);snap(a,L"mix-small");
        resize(a,1100,704);
        click(a,Row+2);
        waitFor([&]{return a.frame && a.thumbs.back() && a.media.path==demo[2];},12000,"third sample");
        a.hot=0;snap(a,L"city");
        resize(a,1000,640,144);snap(a,L"mix-large");
    }
    DestroyWindow(window);
}
int main(){
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    Gdiplus::GdiplusStartup(&token,&input,nullptr);
    exercise();
    Gdiplus::GdiplusShutdown(token);CoUninitialize();
    std::cout<<"UI tests passed\n";
}
