#include "app.hpp"
namespace vs {
void App::placeEdit(){
    if(!edit)return;
    auto box=modalBox();
    if(editFont)DeleteObject(editFont);
    editFont=CreateFontW(-px(21),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,L"Consolas");
    SendMessageW(edit,WM_SETFONT,WPARAM(editFont),TRUE);
    MoveWindow(edit,px(box.x+36),px(box.y+91),px(box.w-72),px(27),TRUE);
}
void App::setModal(Modal m){
    if(edit){DestroyWindow(edit);edit=nullptr;}
    focus=hot=pressed=0;tooltip=false;
    modal=m;formError.clear();status.clear();
    if(m!=Modal::None){
        pause();
        if(m!=Modal::Help){
            auto a=timeline.current();
            auto s=m==Modal::Interval?seconds(std::max<Ms>(1,std::min<Ms>(60000,a.length()/2))) :
                   timecode(m==Modal::In?a.start:m==Modal::Out?a.end:timeline.head);
            edit=CreateWindowExW(0,L"EDIT",s.c_str(),WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,0,0,hwnd,(HMENU)101,nullptr,nullptr);
            placeEdit();
            SendMessageW(edit,EM_LIMITTEXT,24,0);
            SendMessageW(edit,EM_SETSEL,0,-1);
            SetFocus(edit);
        }
    }else SetFocus(hwnd);
    redraw();
}
void App::submit(){
    if(modal==Modal::Help){setModal(Modal::None);return;}
    if(!edit)return;
    Ms t=parseTime(input());
    if(t<0)formError=L"Use seconds or a time like 00:01:23.500.";
    else if(modal==Modal::Interval){
        if(timeline.divide(t,media.frame())){
            edited=true;setModal(Modal::None);ensureVisible();seek(timeline.head);return;
        }
        formError=t<1 || t+media.frame()>=timeline.current().length()?L"Enter a time shorter than the active clip.":L"Choose a longer interval. The limit is 500 clips.";
    }else if(modal==Modal::Jump){
        if(t<=media.duration){setModal(Modal::None);seek(t);return;}
        formError=L"Enter a time within this video.";
    }else if(timeline.mark(modal==Modal::In,t)){
        edited=true;setModal(Modal::None);seek(t);return;
    }else formError=L"Check the order and the length of the clip.";
    SetFocus(edit);redraw();
}
void App::drawModal(Canvas& c){
    hits.clear();
    c.fill({0,0,width,height},0x040507,0,182);
    auto box=modalBox();
    int x=box.x,y=box.y,w=box.w;
    c.fill(box,panel,14);c.outline(box,edge,14);
    button(c,CloseModal,{box.right()-52,y+13,36,34},Cross);
    if(modal==Modal::Help){
        c.txt({x+24,y+12,w-88,40},L"Keyboard shortcuts",21,ink,Strong);
        struct Entry { const wchar_t* label;const wchar_t* key;};
        Entry list[]={
            {L"Open videos  /  Export",L"Ctrl+O  /  Ctrl+E"},
            {L"Add videos  /  Reuse current video",L"Ctrl+Shift+O  /  Ctrl+J"},
            {L"Include or skip one clip  /  All",L"X  /  Ctrl+A"},
            {L"Play source  /  Clip  /  Checked clips",L"Space  /  P  /  Shift+P"},
            {L"Step one frame  /  Seek five seconds",L"← →  /  Shift+← →"},
            {L"Go to time  /  Mute preview",L"Ctrl+G  /  M"},
            {L"Set in point  /  Set out point",L"I  /  O"},
            {L"Jump to clip start  /  end",L"Home  /  End"},
            {L"Split here  /  Split every…",L"S  /  Ctrl+D"},
            {L"Select clip  /  Remove clip",L"↑ ↓  /  Delete"},
            {L"Move clip earlier or later",L"Ctrl+↑ ↓"},
            {L"Undo  /  Redo",L"Ctrl+Z  /  Ctrl+Y"},
            {L"Zoom timeline  /  Fit",L"+ − or wheel  /  0"},
            {L"Navigate controls  /  Activate",L"Tab  /  Enter"},
            {L"Keyboard shortcuts  /  Close dialog",L"F1  /  Esc"}
        };
        for(int i=0;i<int(std::size(list));i++){
            int a=y+56+i*26;
            c.fill({x+24,a,w-48,1},edge);
            c.txt({x+25,a,273,26},list[i].label,14,ink);
            c.txt({x+296,a,w-322,26},list[i].key,14,accent,Strong,Right);
        }
        return;
    }
    bool interval=modal==Modal::Interval;
    auto title=interval?L"Split every…":modal==Modal::In?L"Set in point":modal==Modal::Out?L"Set out point":L"Go to time";
    c.txt({x+24,y+13,w-85,36},title,21,ink,Strong);
    c.txt({x+24,y+46,w-48,24},interval?L"Enter a duration in seconds or hh:mm:ss.sss.":L"Enter seconds or hh:mm:ss.sss.",14,soft);
    c.fill({x+24,y+80,w-48,46},bg,7);
    c.outline({x+24,y+80,w-48,46},formError.empty()?accent:red,7);
    if(interval){
        const wchar_t* presets[]={L"15 sec",L"30 sec",L"1 min",L"5 min"};
        for(int i=0;i<4;i++)button(c,Preset1+i,{x+24+100*i,y+141,90,32},None,presets[i],Secondary,L"",true,13);
    }
    wstring hint;
    if(interval){
        auto t=parseTime(input()),len=timeline.current().length();
        if(t>0 && t+media.frame()<len){
            Ms count=(len+t-1)/t;
            if(len%t && len%t<=media.frame() && t>4*media.frame())--count;
            hint=L"Clip "+padded(timeline.active+1)+L" will become "+std::to_wstring(count)+L" clips.";
        }
        else hint=L"Active clip duration   "+timecode(len);
    }else hint=L"Video duration   "+timecode(media.duration);
    c.txt({x+24,box.bottom()-105,w-48,32},formError.empty()?hint:formError,14,formError.empty()?soft:red);
    button(c,Dismiss,{box.right()-236,box.bottom()-58,94,36},None,L"Cancel",Plain);
    button(c,Confirm,{box.right()-132,box.bottom()-58,108,36},None,interval?L"Split":modal==Modal::Jump?L"Go":L"Apply",Primary);
}
}
