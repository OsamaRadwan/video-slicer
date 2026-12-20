#include "app.hpp"

namespace vs {
LRESULT App::handle(UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
        case WM_CREATE:{
            scale=GetDpiForWindow(hwnd)/96.f;
            BOOL dark=TRUE;
            DwmSetWindowAttribute(hwnd,20,&dark,sizeof(dark));
            COLORREF bgColor=RGB(27,30,35);
            DwmSetWindowAttribute(hwnd,35,&bgColor,sizeof(bgColor));
            DragAcceptFiles(hwnd,TRUE);
            return 0;
        }
        case WM_GETMINMAXINFO:{
            auto info=reinterpret_cast<MINMAXINFO*>(lp);
            RECT r{0,0,px(800),px(490)};
            AdjustWindowRectExForDpi(&r,WS_OVERLAPPEDWINDOW,FALSE,0,UINT(96*scale));
            info->ptMinTrackSize={r.right-r.left,r.bottom-r.top};return 0;
        }
        case WM_DPICHANGED:{
            scale=HIWORD(wp)/96.f;
            auto r=reinterpret_cast<RECT*>(lp);
            SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOACTIVATE|SWP_NOZORDER);
            placeEdit();redraw();return 0;
        }
        case WM_SIZE:
            if(wp!=SIZE_MINIMIZED){
                width=dp(LOWORD(lp));height=dp(HIWORD(lp));placeEdit();
                if(loaded)ensureVisible();
                redraw();
            }
            return 0;
        case WM_DROPFILES:{
            HDROP drop=reinterpret_cast<HDROP>(wp);
            UINT n=DragQueryFileW(drop,0xffffffff,nullptr,0);
            Args paths;
            for(UINT i=0;i<n && i<=maxClips;++i){
                wstring path(DragQueryFileW(drop,i,nullptr,0)+1,L'\0');
                path.resize(DragQueryFileW(drop,i,path.data(),UINT(path.size())));
                paths.push_back(std::move(path));
            }
            DragFinish(drop);
            if(picking || exporting || loading)return 0;
            importVideos(std::move(paths),loaded);
            return 0;
        }
        case WM_ERASEBKGND:return 1;
        case WM_PAINT:{
            PAINTSTRUCT ps{};
            HDC dc=BeginPaint(hwnd,&ps);paint(dc);EndPaint(hwnd,&ps);return 0;
        }
        case WM_PRINTCLIENT:paint(reinterpret_cast<HDC>(wp));return 0;
        case WM_SETCURSOR:
            if(LOWORD(lp)==HTCLIENT){
                auto cursor=hot==LeftHandle||hot==RightHandle||drag==LeftHandle||drag==RightHandle?
                    IDC_SIZEWE:hot==Track?IDC_CROSS:hot==ScrollBar?IDC_SIZENS:hot?IDC_HAND:IDC_ARROW;
                SetCursor(LoadCursorW(nullptr,cursor));return TRUE;
            }break;
        case WM_MOUSEMOVE:{
            mx=dp(GET_X_LPARAM(lp));my=dp(GET_Y_LPARAM(lp));
            int over=hit(mx,my);
            if(drag){onDrag(mx,my);return 0;}
            if(hot!=over || tooltip){
                tooltip=false;hot=over;KillTimer(hwnd,3);
                if(hot)SetTimer(hwnd,3,600,nullptr);
                redraw();
            }
            TRACKMOUSEEVENT e{sizeof(e),TME_LEAVE,hwnd,0};
            TrackMouseEvent(&e);return 0;
        }
        case WM_MOUSELEAVE:hot=0;tooltip=false;redraw();return 0;
        case WM_LBUTTONDOWN:{
            int x=dp(GET_X_LPARAM(lp)),y=dp(GET_Y_LPARAM(lp));
            focus=0;tooltip=false;KillTimer(hwnd,3);
            pressed=hot=hit(x,y);
            if(!pressed){redraw();return 0;}
            SetCapture(hwnd);
            if(pressed==Track||pressed==LeftHandle||pressed==RightHandle||pressed==ScrollBar){
                drag=pressed;scrollOrigin=scroll;beforeDrag=timeline;
                dragX=drag==ScrollBar ? y : drag==Track ? 0 :
                    x-xAt(drag==LeftHandle ? timeline.current().start : timeline.current().end);
                if(drag!=ScrollBar){pause();previewAt=-1;nextScrub=0;}
                if(drag==Track)onDrag(x,y);
            }
            redraw();return 0;
        }
        case WM_LBUTTONUP:case WM_CAPTURECHANGED:{
            bool release=msg==WM_LBUTTONUP;
            int x=dp(GET_X_LPARAM(lp)),y=dp(GET_Y_LPARAM(lp));
            int click=pressed,mode=drag;
            if(!pressed && !drag)return 0;
            if(mode!=ScrollBar && mode){
                if(release && (mode==Track || beforeDrag!=static_cast<const State&>(timeline)))onDrag(x,y);
                if(release && mode==Track){
                    // Selecting a kept span on the source strip also selects
                    // the corresponding row, even when the list was reordered.
                    int item=timeline.clipAtHead();
                    if(item>=0){timeline.active=item;ensureVisible();}
                }
                if(mode!=Track && beforeDrag!=static_cast<const State&>(timeline)){
                    timeline.changed(beforeDrag);edited=true;
                }
                KillTimer(hwnd,1);
                if(previewAt!=timeline.head)render();
            }
            pressed=drag=0;
            if(release){
                ReleaseCapture();
                if(!mode && click==hit(x,y))act(click);
            }
            redraw();return 0;
        }
        case WM_MOUSEWHEEL:{
            if(!loaded || loading || exporting || modal!=Modal::None || drag)return 0;
            POINT p{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&p);
            int x=dp(p.x),direction=GET_WHEEL_DELTA_WPARAM(wp)>0?1:-1;
            if(x>=left()){scroll=clamp(scroll-2*direction,0,maxScroll());redraw();}
            else if(down(VK_SHIFT)){
                viewStart=clamp<Ms>(viewStart-direction*span/8,0,media.duration-span);redraw();
            }else zoom(direction>0?.6:1./.6,x);
            return 0;
        }
        case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:
            if(HWND(lp)==edit){
                auto dc=HDC(wp);SetTextColor(dc,RGB(242,244,247));SetBkColor(dc,RGB(19,21,25));
                return LRESULT(editBg);
            }break;
        case WM_COMMAND:
            if(HIWORD(wp)==EN_CHANGE && LOWORD(wp)==101){formError.clear();redraw();}
            return 0;
        case WM_KEYDOWN:onKey(int(wp),lp&(1<<30));return 0;
        case WM_TIMER:{
            KillTimer(hwnd,wp);
            if(wp==1 && !playing)render();
            if(wp==2){status.clear();redraw();}
            if(wp==3){tooltip=true;redraw();}
            if(wp==4)resolveKey();
            return 0;
        }
        case message:{
            std::unique_ptr<Callback> callback(reinterpret_cast<Callback*>(lp));
            (*callback)();return 0;
        }
        case WM_CLOSE:
            if(modal!=Modal::None){setModal(Modal::None);return 0;}
            if(exporting){
                if(MessageBoxW(hwnd,L"Cancel the export and close Video Slicer?",L"Video Slicer",MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2)==IDYES){
                    if(!exporting)DestroyWindow(hwnd);
                    else{closeAfter=true;exporter->cancel();}
                }
                return 0;
            }
            DestroyWindow(hwnd);return 0;
        case WM_DESTROY:{
            workers.close();
            MSG m;
            while(PeekMessageW(&m,hwnd,message,message,PM_REMOVE))delete reinterpret_cast<Callback*>(m.lParam);
            PostQuitMessage(0);return 0;
        }
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
LRESULT CALLBACK proc(HWND hwnd,UINT message,WPARAM wp,LPARAM lp){
    App* a=reinterpret_cast<App*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if(message==WM_NCCREATE){
        a=static_cast<App*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        a->hwnd=hwnd;
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,LONG_PTR(a));
    }
    return a?a->handle(message,wp,lp):DefWindowProcW(hwnd,message,wp,lp);
}
wstring fullPath(const wstring& path){
    wstring p(32768,0);
    DWORD len=GetFullPathNameW(path.c_str(),DWORD(p.size()),p.data(),nullptr);
    if(!len || len>=p.size())return {};
    p.resize(len);return p;
}
int reportResult(const Outcome& result){
    if(!result.error.empty()){
        auto err=GetStdHandle(STD_ERROR_HANDLE);
        wstring message=result.error+L"\n"+result.detail+L"\n";
        char str[4096]{};
        int len=WideCharToMultiByte(CP_UTF8,0,message.c_str(),int(message.size()),str,sizeof(str),nullptr,nullptr);
        DWORD n;
        if(err && len)WriteFile(err,str,len,&n,nullptr);
        return 4;
    }
    return 0;
}

bool parseSources(const Args& args,size_t begin,size_t end,Args& paths,vector<Clip>& clips){
    if(end<begin+3 || (end-begin)%3 || (end-begin)/3>maxClips)return false;
    for(size_t i=begin;i<end;i+=3){
        auto file=fullPath(args[i]);
        if(file.empty())return false;
        auto it=std::find(paths.begin(),paths.end(),file);
        int source=int(it-paths.begin());
        if(it==paths.end())paths.push_back(std::move(file));
        Clip c{parseTime(args[i+1]),parseTime(args[i+2]),source};
        if(c.start<0 || c.end<=c.start)return false;
        clips.push_back(c);
    }
    return true;
}

int assemble(const Args& args){
    bool precise=args.back()==L"--precise";
    Args paths;
    vector<Clip> clips;
    if(!parseSources(args,3,args.size()-precise,paths,clips))return 2;
    auto out=fullPath(args[2]);
    if(out.size()<5 || _wcsicmp(out.c_str()+out.size()-4,L".mp4"))return 2;
    Token token;
    auto inputs=inspectSources(token,paths);
    for(auto& source:inputs)if(!source.duration)return 3;
    for(auto& c:clips)if(c.end>inputs[c.source].duration)return 2;
    return reportResult(exportAll(token,{inputs,clips,{out},precise,true},[](int,int){}));
}

int commandLine(const Args& args){
    bool split=args[1]==L"--split";
    bool join=args[1]==L"--join";
    bool precise=args.back()==L"--precise";
    size_t end=args.size()-precise;
    if(join?(end<6 || end%2 || (end-4)/2>maxClips):end!=size_t(split?5:6))return 2;
    Token token;
    Media m;m.path=fullPath(args[2]);
    if(!inspect(token,m))return 3;
    Timeline tl;tl.init(m.duration);
    Args destinations;
    if(join){
        auto out=fullPath(args[3]);
        if(out.size()<5 || _wcsicmp(out.c_str()+out.size()-4,L".mp4"))return 2;
        tl.clips.clear();
        for(size_t i=4;i<end;i+=2){
            Clip c{parseTime(args[i]),parseTime(args[i+1])};
            if(c.start<0 || c.end<=c.start || c.end>m.duration)return 2;
            tl.clips.push_back(c);
        }
        destinations.push_back(out);
    }else if(split){
        if(!tl.divide(parseTime(args[3]),m.frame()))return 2;
        auto dir=fullPath(args[4]);
        auto attr=GetFileAttributesW(dir.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES || !(attr&FILE_ATTRIBUTE_DIRECTORY))return 2;
        destinations=batchNames(dir,m,int(tl.clips.size()),precise);
    }else{
        auto out=fullPath(args[5]),ext=m.extension(precise);
        if(out.size()<ext.size() || _wcsicmp(out.c_str()+out.size()-ext.size(),ext.c_str()))return 2;
        if(!tl.mark(true,parseTime(args[3])) || !tl.mark(false,parseTime(args[4])))return 2;
        destinations={out};
    }
    auto result=exportAll(token,{{m},tl.clips,destinations,precise,join},[](int,int){});
    return reportResult(result);
}

int gui(HINSTANCE instance,int show,const Args& args){
    vector<Clip> initial;
    Args paths;
    if(args.size()>1 && args[1]==L"--edit-many"){
        if(!parseSources(args,2,args.size(),paths,initial))return 2;
    }else if(args.size()>1 && args[1]==L"--edit"){
        if(args.size()<5 || !(args.size()%2) || (args.size()-3)/2>maxClips)return 2;
        for(size_t i=3;i<args.size();i+=2){
            Clip c{parseTime(args[i]),parseTime(args[i+1])};
            if(c.start<0 || c.end<=c.start)return 2;
            initial.push_back(c);
        }
        paths.push_back(fullPath(args[2]));
    }else for(size_t i=1;i<args.size();++i)paths.push_back(fullPath(args[i]));
    WNDCLASSEXW cls{sizeof(cls)};
    cls.lpfnWndProc=proc;cls.hInstance=instance;
    cls.lpszClassName=L"VideoSlicerWindow";
    cls.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    if(!RegisterClassExW(&cls))return 1;
    App app;
    app.scale=GetDpiForSystem()/96.f;
    RECT area;SystemParametersInfoW(SPI_GETWORKAREA,0,&area,0);
    int aw=area.right-area.left,ah=area.bottom-area.top;
    int w=std::min(app.px(1120),aw-app.px(40)),h=std::min(app.px(762),ah-app.px(40));
    HWND window=CreateWindowExW(0,cls.lpszClassName,L"Video Slicer",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,
        area.left+(aw-w)/2,area.top+(ah-h)/2,w,h,nullptr,nullptr,instance,&app);
    if(!window)return 1;
    ShowWindow(window,show);UpdateWindow(window);
    if(!paths.empty())app.importVideos(std::move(paths),false,std::move(initial));
    MSG msg{};
    while(GetMessageW(&msg,nullptr,0,0)>0){
        if(app.edit && msg.hwnd==app.edit && msg.message==WM_KEYDOWN &&
          (msg.wParam==VK_RETURN || msg.wParam==VK_ESCAPE || msg.wParam==VK_TAB)){
            app.onKey(int(msg.wParam),false);continue;
        }
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    return int(msg.wParam);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    int count=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&count);
    vs::Args args(argv,argv+count);LocalFree(argv);
    if(args.size()>1 && args[1]==L"--assemble")return vs::assemble(args);
    if(args.size()>1 && (args[1]==L"--cut" || args[1]==L"--split" || args[1]==L"--join"))return vs::commandLine(args);
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED|COINIT_DISABLE_OLE1DDE);
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR gdiplus=0;
    if(Gdiplus::GdiplusStartup(&gdiplus,&input,nullptr)!=Gdiplus::Ok)return 1;
    int code=vs::gui(instance,show,args);
    Gdiplus::GdiplusShutdown(gdiplus);CoUninitialize();
    return code;
}
