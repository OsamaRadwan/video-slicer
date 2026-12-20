#pragma once
#include "export.hpp"
#include "preview.hpp"
#include "drawing.hpp"
#include <windowsx.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <commctrl.h>

namespace vs {
enum Command {
    NoAction, Open, Help, Back, Forward, Restore, Video, Toggle, PrevFrame, NextFrame, Mute, PlayRange,
    MarkIn, MarkOut, EditIn, EditOut, Cut, Divide, CopyMode, EncodeMode, Save, Stop, Reveal, CloseNote,
    Track, LeftHandle, RightHandle, CloseModal, Confirm, Dismiss, Preset1, Preset2, Preset3, Preset4,
    Jump, ScrollBar, JoinOutput, SeparateOutput, PlayList, Earlier, Later, AddVideos, SourceMenu, Reuse, IncludeAll,
    Row=1000, Remove=2000, Include=3000
};
enum class Modal{None,Help,Interval,In,Out,Jump};
enum Style{Plain,Secondary,Primary,Chosen};
struct Hotspot{int id;Box b;wstring tip;bool tab;};
inline constexpr UINT message=WM_APP+1;
using Callback=std::function<void()>;
inline bool down(int key){return (GetKeyState(key)&0x8000)!=0;}
inline wstring num(int n){return std::to_wstring(n);}
inline wstring countText(int n){return num(n)+(n==1?L" clip":L" clips");}
inline wstring upper(wstring s){CharUpperBuffW(s.data(),DWORD(s.size()));return s;}
inline void post(HWND window,Callback fn){
    auto p=new Callback(std::move(fn));
    if(!PostMessageW(window,message,0,LPARAM(p)))delete p;
}

inline Args chooseVideos(HWND owner,bool append){
    Args files;
    IFileOpenDialog* dialog=nullptr;
    if(FAILED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return files;
    DWORD opts=0;dialog->GetOptions(&opts);
    dialog->SetOptions(opts|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_FILEMUSTEXIST|FOS_NOCHANGEDIR|FOS_ALLOWMULTISELECT);
    dialog->SetTitle(append?L"Add videos to this edit":L"Open videos");
    dialog->SetOkButtonLabel(append?L"Add videos":L"Open");
    COMDLG_FILTERSPEC types[]={{L"Videos",L"*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.ts;*.mts;*.m2ts;*.mpg;*.mpeg;*.flv;*.wmv;*.3gp;*.ogv"},{L"All files",L"*.*"}};
    dialog->SetFileTypes(2,types);
    IShellItemArray* result=nullptr;
    if(SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResults(&result))){
        DWORD count=0;result->GetCount(&count);
        for(DWORD i=0;i<count && files.size()<=maxClips;i++){
            IShellItem* item=nullptr;
            if(FAILED(result->GetItemAt(i,&item)))continue;
            PWSTR path=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&path))){files.emplace_back(path);CoTaskMemFree(path);}
            item->Release();
        }
        result->Release();
    }
    dialog->Release();
    return files;
}

inline wstring chooseFile(HWND owner,bool save=false,bool folder=false,const wstring& initial={},const wstring& suffix={},bool joined=false){
    IFileDialog *dialog=nullptr;
    wstring dest;
    if(FAILED(CoCreateInstance(save && !folder ? CLSID_FileSaveDialog : CLSID_FileOpenDialog,nullptr,
        CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog))))return dest;
    DWORD opts=0;
    dialog->GetOptions(&opts);
    opts|=FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST|FOS_NOCHANGEDIR;
    if(!save)opts|=FOS_FILEMUSTEXIST;
    if(folder)opts|=FOS_PICKFOLDERS;
    if(save)opts&=~FOS_OVERWRITEPROMPT;
    dialog->SetOptions(opts);
    dialog->SetTitle(folder?L"Choose a folder for the clips":joined?L"Export video":save?L"Export clip":L"Open video");
    if(folder)dialog->SetOkButtonLabel(L"Export here");
    wstring pattern=L"*"+suffix,format=upper(suffix.empty()?L"":suffix.substr(1))+L" video";
    COMDLG_FILTERSPEC input[]={{L"Videos",L"*.mp4;*.m4v;*.mov;*.mkv;*.webm;*.avi;*.ts;*.mts;*.m2ts;*.mpg;*.mpeg;*.flv;*.wmv;*.3gp;*.ogv"},{L"All files",L"*.*"}};
    COMDLG_FILTERSPEC output[]={{format.c_str(),pattern.c_str()}};
    if(!folder){
        dialog->SetFileTypes(save?1:2,save?output:input);
        if(save){
            dialog->SetDefaultExtension(suffix.c_str()+1);
            dialog->SetFileName(leaf(initial).c_str());
        }
    }
    if(!initial.empty()){
        IShellItem *where=nullptr;
        if(SUCCEEDED(SHCreateItemFromParsingName(parent(initial).c_str(),nullptr,IID_PPV_ARGS(&where)))){
            dialog->SetFolder(where);where->Release();
        }
    }
    if(SUCCEEDED(dialog->Show(owner))){
        IShellItem *item=nullptr;
        if(SUCCEEDED(dialog->GetResult(&item))){
            PWSTR s=nullptr;
            if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&s))){dest=s;CoTaskMemFree(s);}
            item->Release();
        }
    }
    dialog->Release();
    if(save && !folder && !dest.empty() && (dest.size()<suffix.size() ||
        _wcsicmp(dest.c_str()+dest.size()-suffix.size(),suffix.c_str())))dest+=suffix;
    return dest;
}
inline void showFile(const wstring& path){
    PIDLIST_ABSOLUTE pidl=ILCreateFromPathW(path.c_str());
    if(pidl){SHOpenFolderAndSelectItems(pidl,0,nullptr,0);ILFree(pidl);}
}

struct App{
    HWND hwnd=nullptr, edit=nullptr;
    HFONT editFont=nullptr;
    HBRUSH editBg=CreateSolidBrush(RGB(19,21,25));
    Fonts fonts;
    HDC buffer=nullptr;
    HBITMAP bitmap=nullptr,oldBitmap=nullptr;
    int width=0,height=0,bw=0,bh=0;
    float scale=1;
    Workers workers;
    Work opener,decoder,strip,exporter,keyfinder;
    Media media;
    vector<Media> sources;
    int displaying=-1,loadIndex=0,loadCount=0;
    Timeline timeline;
    State beforeDrag;
    Image frame;
    using Strip=std::array<Image,14>;
    Strip thumbs;
    std::deque<std::pair<wstring,Strip>> stripCache;
    int generation=0,session=0,opening=0;
    bool loaded=false,loading=false,playing=false,rangePlay=false,muted=false,precise=false;
    bool exporting=false,closeAfter=false,previewFailed=false,edited=false,picking=false;
    bool oneVideo=true,listPlay=false;
    bool joined()const{return timeline.multicut && (oneVideo || timeline.clips.size()==1);}
    int progress=0,part=0;
    wstring status,lastOutput;
    bool alert=false;
    Modal modal=Modal::None;
    wstring formError;
    vector<Hotspot> hits;
    int mx=-1,my=-1,hot=0,pressed=0,focus=0,drag=0,scroll=0,scrollOrigin=0;
    int dragX=0;
    bool tooltip=false;
    ULONGLONG nextScrub=0;
    Ms previewAt=-1;
    Ms viewStart=0,span=1;
    Ms keyFor=-1,actualStart=-1;
    int keySession=-1;
    void scheduleKey();
    void resolveKey();
    std::atomic_int queued=0;
    ~App(){workers.close();releaseBuffer();DeleteObject(editBg);if(editFont)DeleteObject(editFont);}
    void releaseBuffer(){
        if(buffer){SelectObject(buffer,oldBitmap);DeleteObject(bitmap);DeleteDC(buffer);buffer=nullptr;}
    }
    void redraw(){InvalidateRect(hwnd,nullptr,FALSE);}
    int px(int v)const{return int(std::lround(v*scale));}
    int dp(int v)const{return int(std::floor(v/scale));}
    int side()const{return clamp(width*28/100,248,348);}
    int left()const{return width-side();}
    int dock()const{return height-(height<580?192:218);}
    Box monitor()const{return{0,56,left(),dock()-56};}
    Box film()const{return{25,dock()+82,left()-50,height<580?48:64};}
    int exportHeight()const{return timeline.clips.size()>1?232:184;}
    Box listArea()const{return{left()+14,152,side()-28,height-152-exportHeight()};}
    int rowHeight()const{return listArea().h<124?52:62;}
    int visibleRows()const{return std::max(1,listArea().h/rowHeight());}
    int maxScroll()const{return std::max(0,int(timeline.clips.size())-visibleRows());}
    void ensureVisible(){
        scroll=clamp(scroll,timeline.active-visibleRows()+1,timeline.active);
        scroll=clamp(scroll,0,maxScroll());
    }
    Box modalBox()const{
        int w=modal==Modal::Help?510:438,h=modal==Modal::Help?460:modal==Modal::Interval?304:244;
        return{(width-w)/2,(height-h)/2,w,h};
    }
    Ms timeAt(int x)const{
        auto b=film();
        return viewStart+llround(double(clamp(x-b.x,0,b.w))*span/b.w);
    }
    int xAt(Ms t)const{
        auto b=film();
        return b.x+int(llround(clamp(double(t-viewStart)/span,-1.,2.)*b.w));
    }
    void follow(){
        if(timeline.head<viewStart || timeline.head>viewStart+span)
            viewStart=clamp<Ms>(timeline.head-span/4,0,media.duration-span);
    }
    void zoom(double ratio,int x){
        if(!loaded)return;
        Ms anchor=timeAt(x);
        span=clamp<Ms>(llround(span*ratio),std::min<Ms>(media.duration,500),media.duration);
        viewStart=clamp<Ms>(anchor-llround(double(clamp(x-film().x,0,film().w))*span/film().w),0,media.duration-span);
        redraw();
    }
    int hit(int x,int y)const{
        for(auto it=hits.rbegin();it!=hits.rend();++it)if(it->b.contains(x,y))return it->id;
        return 0;
    }
    void target(int id,Box b,wstring tip={},bool tab=true){
        hits.push_back({id,b,std::move(tip),tab});
    }
    void button(Canvas& c,int id,Box b,Icon icon,const wstring& label=L"",Style style=Plain,
                const wstring& tip=L"",bool enabled=true,int size=14);
    void draw(Canvas& c);
    void drawTop(Canvas& c);
    void drawMonitor(Canvas& c);
    void drawDock(Canvas& c);
    void drawPanel(Canvas& c);
    void drawModal(Canvas& c);
    void paint(HDC dc);
    void note(wstring text,bool error=false,wstring file=L""){
        status=std::move(text);alert=error;lastOutput=std::move(file);
        SetTimer(hwnd,2,lastOutput.empty()?4800:15000,nullptr);redraw();
    }
    void pause(){
        ++generation;workers.stop(decoder);
        KillTimer(hwnd,1);playing=rangePlay=listPlay=false;
    }
    void render(bool play=false,bool range=false,bool restart=true,bool sequence=false);
    void seek(Ms t,bool defer=false){
        pause();syncSource();timeline.head=clamp<Ms>(t,0,media.duration);
        follow();
        if(defer)SetTimer(hwnd,1,65,nullptr);else render();
        redraw();
    }
    void open(const wstring& path,vector<Clip> initial={});
    void importVideos(Args paths,bool append=false,vector<Clip> initial={});
    void syncSource();
    void showSources();
    void selectSource(int id,bool fresh=false);
    ExportPlan planFor(const wstring& destination) const;
    bool canHear()const{
        if(!listPlay)return media.audio>0;
        for(auto& c:timeline.clips)if(c.included && sources[c.source].audio)return true;
        return false;
    }
    void save();
    void setModal(Modal m);
    void placeEdit();
    void submit();
    wstring input() const {wchar_t str[64]{};GetWindowTextW(edit,str,64);return str;}
    void act(int command);
    void onDrag(int x,int y);
    void onKey(int key,bool repeat);
    LRESULT handle(UINT msg,WPARAM wp,LPARAM lp);
};
}
