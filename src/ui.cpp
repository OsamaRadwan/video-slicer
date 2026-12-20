#include "app.hpp"
namespace vs {
void App::button(Canvas& c,int id,Box b,Icon icon,const wstring& label,Style style,const wstring& tip,bool enabled,int size){
    if(enabled)target(id,b,tip);
    bool over=enabled && hot==id,down=over && pressed==id;
    Col fg=enabled?ink:0x737b86;
    if(style==Primary){
        c.fill(b,!enabled?tile:down?0x36c9a4:over?0x7af5d4:accent,8);
        if(enabled)fg=deep;
    }else if(style==Chosen){
        c.fill(b,over?0x2a514b:teal,6);fg=accent;
    }else if(style==Secondary || over){
        c.fill(b,down?edge:over?hover:tile,7);
        if(style==Secondary)c.outline(b,over?0x555e6c:edge,7);
    }else if(label.empty())fg=enabled?soft:0x575f69;
    int offset=icon==None?0:24;
    if(icon!=None){
        int x=b.cx();
        if(!label.empty()){
            int len=0;
            for(auto ch:label)len+=ch==L'i' || ch==L'l' || ch==L' '?4:ch==L'm'||ch==L'w'?11:8;
            x-=std::min(len*size/14/2+4,b.w/2-15);
        }
        c.icon(icon,x,b.cy(),fg,label.empty()?19:17);
    }
    if(!label.empty())c.txt({b.x+offset,b.y,b.w-offset,b.h},label,size,fg,Strong,Center);
}
void App::paint(HDC dc){
    RECT bounds;GetClientRect(hwnd,&bounds);
    if(bounds.right<=0 || bounds.bottom<=0)return;
    if(!buffer||bw!=bounds.right||bh!=bounds.bottom){
        releaseBuffer();
        bw=bounds.right;bh=bounds.bottom;
        buffer=CreateCompatibleDC(dc);
        bitmap=CreateCompatibleBitmap(dc,bw,bh);
        oldBitmap=(HBITMAP)SelectObject(buffer,bitmap);
    }
    { Canvas c(buffer,fonts,scale);draw(c); }
    BitBlt(dc,0,0,bw,bh,buffer,0,0,SRCCOPY);
}
void App::draw(Canvas& c){
    hits.clear();
    c.g.Clear(rgb(bg));
    wstring openingText=loadCount>1?L"Opening video "+num(loadIndex)+L" of "+num(loadCount)+L"…":L"Opening video…";
    if(!loaded){
        Box drop{24,24,width-48,height-92};
        c.fill(drop,0x171a1f,16);
        c.outline(drop,0x3d444d,16,1.1f,true);
        int x=drop.cx(),y=drop.cy();
        c.artwork(x,y-98);
        c.txt({0,y-25,width,50},loading?openingText:L"Drop videos here",30,ink,Strong,Center);
        c.txt({0,y+26,width,30},loading?L"Press Esc to cancel.":L"Trim clips from several videos and save one MP4.",16,soft,Body,Center);
        if(!loading){
            button(c,Open,{x-91,y+78,182,46},Folder,L"Open videos",Primary,L"Select one or more files   Ctrl+O",true,16);
            target(Open,drop,L"",false);
        }
        c.txt({0,y+143,width,24},L"MP4   ·   MOV   ·   MKV   ·   WebM   ·   AVI   ·   TS",13,dim,Body,Center);
        c.txt({26,height-55,width-230,38},L"Video Slicer   1.2",13,dim,Strong);
        button(c,Help,{width-208,height-55,184,38},Keyboard,L"Keyboard shortcuts",Plain,L"Shortcuts   F1");
    }else{
        scheduleKey();
        drawTop(c);drawMonitor(c);drawDock(c);drawPanel(c);
        if(loading){
            hits.clear();c.fill({0,0,width,height},black,0,185);
            c.txt({0,height/2-28,width,44},openingText,22,ink,Strong,Center);
            c.txt({0,height/2+15,width,30},L"Esc to cancel",14,soft,Body,Center);
        }else if(exporting){
            hits.clear();
            target(Stop,{left()+18,height-62,side()-36,43});
        }
    }
    if(!status.empty() && !loading && !exporting){
        int area=loaded?left():width;
        int w=std::min(area-28,640);
        Box toast{(area-w)/2,loaded?dock()-58:38,w,44};
        c.fill(toast,0x252a30,8,253);c.outline(toast,0x424b55,8);
        if(alert)c.txt({toast.x+9,toast.y,24,44},L"!",18,red,Strong,Center);
        else c.icon(Check,toast.x+21,toast.cy(),accent,16);
        c.txt({toast.x+38,toast.y,w-(lastOutput.empty()?82:202),44},status,14,ink,Strong);
        if(!lastOutput.empty())button(c,Reveal,{toast.right()-159,toast.y+5,118,34},Show,L"Show in folder",Chosen,L"",13);
        button(c,CloseNote,{toast.right()-37,toast.y+6,32,32},Cross);
    }
    if(modal!=Modal::None)drawModal(c);
    for(auto& h:hits){
        if(focus && h.id==focus && h.tab)c.outline(h.b.inset(-3),gold,8,1.5f);
        if(tooltip && hot==h.id && !pressed && !h.tip.empty()){
            int w=std::min(width-8,int(h.tip.size()*7.1)+23);
            Box tip{clamp(mx-w/2,4,width-w-4),my>48?my-41:my+22,w,29};
            c.fill(tip,0x3b424b,5);c.txt(tip,h.tip,12,ink,Body,Center);
        }
    }
}
void App::drawTop(Canvas& c){
    c.fill({0,0,width,56},panel);
    c.fill({0,55,width,1},edge);
    button(c,Open,{14,10,88,35},Folder,L"Open",Secondary,L"Start a new edit   Ctrl+O");
    button(c,AddVideos,{110,10,120,35},Plus,L"Add videos",Chosen,L"Append videos   Ctrl+Shift+O");
    c.fill({244,14,1,28},edge);
    Box sourceBox{253,5,std::min(500,width-418),46};
    if(hot==SourceMenu)c.fill(sourceBox,tile,7);
    int available=sourceBox.w-44;
    c.txt({262,4,available,25},leaf(media.path),15,ink,Strong);
    wchar_t fps[50]{};
    if(media.fps)swprintf(fps,50,media.average?L"   ·   %.4g fps avg":L"   ·   %.4g fps",media.fps);
    auto codec=media.codec==L"h264"?L"H.264":media.codec==L"hevc"?L"HEVC":upper(media.codec);
    auto meta=L"Video "+num(displaying+1)+L" of "+num(timeline.sourceCount)+L"   ·   "+num(media.w)+L" × "+num(media.h)+L"   ·   "+codec+fps;
    if(!media.audio)meta+=L"   ·   No audio";
    c.txt({262,28,available,21},meta,12,dim);
    c.txt({sourceBox.right()-34,7,29,39},L"⌄",18,soft,Strong,Center);
    target(SourceMenu,sourceBox,L"Switch video or add a clip   ·   "+media.path);
    button(c,Back,{width-151,10,36,36},Undo,L"",Plain,L"Undo   Ctrl+Z",timeline.canUndo());
    button(c,Forward,{width-111,10,36,36},Redo,L"",Plain,L"Redo   Ctrl+Y",timeline.canRedo());
    c.fill({width-65,17,1,22},edge);
    button(c,Help,{width-53,10,38,36},Keyboard,L"",Plain,L"Keyboard shortcuts   F1");
}
void App::drawMonitor(Canvas& c){
    auto box=monitor();
    c.fill(box,black);
    if(frame){
        double s=std::min(double(box.w)/frame->w,double(box.h)/frame->h);
        int w=int(std::round(frame->w*s)),h=int(std::round(frame->h*s));
        c.image({box.cx()-w/2,box.cy()-h/2,w,h},frame->w,frame->h,frame->pixels.data(),true);
    }else c.txt(box,previewFailed?L"Preview unavailable for this video":L"Loading preview…",16,soft,Body,Center);
    target(Video,box,L"",false);
}
void App::drawDock(Canvas& c){
    int top=dock(),w=left(),mid=w/2;
    auto sel=timeline.current();
    c.fill({0,top,w,height-top},panel);
    c.fill({0,top,w,1},edge);
    bool compact=w<665;
    Box clock{14,top+11,compact?162:211,36};
    if(hot==Jump)c.fill(clock,hover,6);
    target(Jump,clock,L"Go to time   Ctrl+G");
    bool longTime=media.duration>=3600000;
    c.txt({20,top+11,112,36},timecode(timeline.head,true,!compact),compact?13:15,ink,Mono);
    c.txt({compact?(longTime?113:100):129,top+11,94,36},L"/ "+timecode(media.duration,false,!compact),compact?12:13,dim,Mono);
    int transport=mid+(compact?0:8);
    button(c,PrevFrame,{transport-67,top+12,34,34},StepBack,L"",Plain,L"Previous frame   Left");
    c.dot(transport,top+29,19,hot==Toggle?0xffffff:0xe9edf2);
    c.icon(playing?Pause:Play,transport,top+29,black,19);
    target(Toggle,{transport-20,top+9,40,40},L"Play or pause   Space");
    button(c,NextFrame,{transport+33,top+12,34,34},StepNext,L"",Plain,L"Next frame   Right");
    button(c,Mute,{w-170,top+11,35,36},muted||!canHear()?Muted:Sound,L"",Plain,
           muted?L"Unmute preview   M":L"Mute preview   M",canHear());
    bool singlePlay=rangePlay&&!listPlay;
    button(c,PlayRange,{w-129,top+12,110,34},singlePlay?Pause:Play,singlePlay?L"Pause clip":L"Play clip",
           singlePlay?Chosen:Secondary,L"Preview the active clip   P",true,13);

    auto b=film();
    Ms step=std::max<Ms>(1,span/6);
    for(Ms interval:{100,200,250,500,1000,2000,5000,10000,15000,30000,60000,120000,300000,
                    600000,900000,1800000,3600000,7200000,14400000,36000000,86400000}){
        if(interval*int64_t(b.w)>=span*85){step=interval;break;}
    }
    bool fraction=step<1000;
    auto stamp=[&](Ms t){
        auto s=timecode(t,fraction,false);
        if(fraction && step%100==0)s.resize(s.size()-2);
        else if(fraction && step%10==0)s.resize(s.size()-1);
        return s;
    };
    for(Ms t=(viewStart/step)*step;t<=viewStart+span;t+=step){
        int x=xAt(t);
        if(x>=b.x+65 && x<=b.right()-65)
            c.txt({x-45,b.y-28,90,20},stamp(t),12,dim,Mono,Center);
        if(x>=b.x)
        c.fill({x,b.y-7,1,5},0x707883);
        for(int j=1;j<4;j++){
            int sx=xAt(t+step*j/4);
            if(sx>b.x && sx<b.right())c.fill({sx,b.y-4,1,2},0x50565e);
        }
    }
    c.txt({b.x,b.y-28,96,20},stamp(viewStart),12,dim,Mono);
    c.txt({b.right()-96,b.y-28,96,20},stamp(viewStart+span),12,dim,Mono,Right);
    c.fill(b,black);
    int slots=std::max(4,int(std::round(b.w/(1.78*b.h))));
    for(int i=0;i<slots;i++){
        auto thumb=thumbs[clamp(int((viewStart+(i+.5)*span/slots)*14./media.duration),0,13)];
        int a=b.x+i*b.w/slots,d=b.x+(i+1)*b.w/slots;
        Box r{a,b.y,d-a,b.h};
        if(thumb)c.image(r,thumb->w,thumb->h,thumb->pixels.data());
        else c.fill(r.inset(1),tile);
    }
    c.fill(b,black,0,42);
    int start=xAt(sel.start),end=xAt(sel.end);
    int x1=clamp(start,b.x,b.right()),x2=clamp(end,b.x,b.right());
    c.fill({b.x,b.y,x1-b.x,b.h},black,0,167);
    c.fill({x2,b.y,b.right()-x2,b.h},black,0,167);
    for(auto clip:timeline.clips){
        if(clip.source!=sel.source)continue;
        int a=clamp(xAt(clip.start),b.x,b.right()),d=clamp(xAt(clip.end),b.x,b.right());
        if(d<=a)continue;
        if(clip!=sel && clip.included)c.fill({a+1,b.bottom()-3,d-a-2,3},accent,0,155);
        if(clip.start>viewStart)c.fill({a,b.y,1,b.h},ink,0,190);
        if(clip.end<viewStart+span)c.fill({d,b.y,1,b.h},ink,0,190);
    }
    target(Track,{b.x-4,b.y-28,b.w+8,b.h+35},L"",false);
    Col trim=sel.included?accent:soft;
    if(!sel.included)c.fill({x1,b.y,x2-x1,b.h},black,0,105);
    c.fill({x1,b.y,x2-x1,3},trim);
    c.fill({x1,b.bottom()-3,x2-x1,3},trim);
    if(!joined() && !precise && actualStart>=viewStart && actualStart<viewStart+span &&
        keyFor==sel.start && actualStart<sel.start && xAt(actualStart)<x1-10){
        int keyX=xAt(actualStart);
        c.fill({keyX,b.y,x1-keyX,b.h},accent,0,36);
        c.fill({keyX,b.y,2,b.h},accent,0,190);
    }
    for(bool in:{true,false}){
        int x=in?start:end,id=in?LeftHandle:RightHandle;
        if(x<b.x || x>b.right())continue;
        Box handle{in?x-10:x-1,b.y,11,b.h};
        c.fill(handle,drag==id||hot==id?0xa4ffe4:trim,3);
        c.fill({handle.cx(),b.cy()-8,2,16},deep,1);
        Box grab=handle.inset(-5);
        if(end-start<12){if(in)grab.w-=5;else{grab.x+=5;grab.w-=5;}}
        target(id,grab,in?L"Drag to trim the start":L"Drag to trim the end",false);
    }
    if(timeline.head>=viewStart && timeline.head<=viewStart+span){
        int x=xAt(timeline.head);
        c.fill({x-2,b.y-7,4,b.h+12},black,0,120);
        c.fill({x-1,b.y-7,2,b.h+12},gold);
        c.fill({x-5,b.y-10,10,7},gold,2);
    }
    int y=height-(height<580?49:54);
    int block=clamp((w-178)/2,165,205);
    for(int i:{0,1}){
        int x=20+i*(block+12);
        Box box{x,y,block,36};
        c.fill(box,bg,7);c.outline(box,edge,7);
        int id=i?MarkOut:MarkIn,field=i?EditOut:EditIn;
        int labelW=block<180?54:63;
        if(hot==id)c.fill({x,y,labelW,36},teal,6);
        c.icon(i?End:Start,x+16,y+18,accent,16);
        c.txt({x+28,y,labelW-28,36},i?L"Out":L"In",13,accent,Strong);
        target(id,{x,y,labelW,36},i?L"Set end at playhead   O":L"Set start at playhead   I");
        c.fill({x+labelW,y+8,1,20},edge);
        Box fieldBox{x+labelW+1,y,block-labelW-1,36};
        c.txt(fieldBox,timecode(i?sel.end:sel.start),14,hot==field?accent:ink,Mono,Center);
        target(field,fieldBox,i?L"Edit end time":L"Edit start time");
    }
    button(c,Cut,{w-128,y,108,36},Split,L"Split",Secondary,L"Split at playhead   S",timeline.canSplit());
    if(w>790)c.txt({450,y,w-590,36},timecode(sel.length(),true,false),14,dim,Mono,Center);
}
void App::drawPanel(Canvas& c){
    int x=left(),w=side(),n=int(timeline.clips.size());
    int kept=timeline.selectedCount();
    bool many=timeline.sourceCount>1;
    auto checkbox=[&](int id,int cx,int cy,bool checked,bool partial,wstring tip){
        Box square{cx-8,cy-8,16,16};
        if(checked || partial){
            c.fill(square,hot==id?0x91fada:accent,4);
            c.icon(partial?Minus:Check,cx,cy,deep,15);
        }else{
            c.fill(square,hot==id?hover:bg,4);
            c.outline(square,hot==id?accent:0x71808c,4,1.3f);
        }
        target(id,square.inset(-6),tip);
    };
    c.fill({x,56,w,height-56},0x171a1e);
    c.fill({x,56,1,height-56},edge);
    if(n>1)checkbox(IncludeAll,x+31,83,kept==n,kept>0 && kept<n,kept==n?L"Uncheck all clips   Ctrl+A":L"Check all clips   Ctrl+A");
    c.txt({x+(n>1?49:19),63,55,39},L"Clips",17,ink,Strong);
    if(n>1){
        int bw=std::min(66,w-220);
        c.fill({x+96,72,bw,22},tile,9);
        c.txt({x+96,72,bw,22},bw<45 && n>9?num(kept):num(kept)+L"/"+num(n),12,soft,Strong,Center);
    }
    if(n>1){
        button(c,Earlier,{width-123,67,31,32},UpArrow,L"",Plain,L"Move clip earlier   Ctrl+Up",timeline.active>0);
        button(c,Later,{width-88,67,31,32},DownArrow,L"",Plain,L"Move clip later   Ctrl+Down",timeline.active+1<n);
        button(c,Restore,{width-49,67,31,32},Reset,L"",Plain,L"Reset all clips");
        int a=(w-44)/2;
        button(c,Divide,{x+18,107,a,33},None,L"Split every…",Secondary,L"Split this clip at regular intervals   Ctrl+D",true,13);
        button(c,PlayList,{x+26+a,107,a,33},listPlay?Pause:Play,listPlay?L"Stop":kept<n?L"Preview":L"Play all",
               listPlay?Chosen:Secondary,L"Preview checked clips in order   Shift+P",kept>0,13);
    }else{
        button(c,Restore,{width-96,67,78,32},Reset,L"Reset",Plain,L"Restore every imported video",many || timeline.multicut || timeline.current().length()!=media.duration,13);
        button(c,Divide,{x+18,107,w-36,33},Timer,L"Split every…",Secondary,L"Split this clip at regular intervals   Ctrl+D");
    }
    auto area=listArea();
    scroll=clamp(scroll,0,maxScroll());
    for(int i=scroll;i<std::min(scroll+visibleRows(),n);++i){
        auto clip=timeline.clips[i];
        Box item{area.x,area.y+(i-scroll)*rowHeight(),area.w,rowHeight()-5};
        bool selected=i==timeline.active,enabled=clip.included;
        if(selected){c.fill(item,enabled?0x203933:0x292e34,7);c.outline(item,enabled?0x387863:0x626b77,7);}
        else if(hot==Row+i||hot==Remove+i||hot==Include+i)c.fill(item,tile,7);
        int a=item.x+(n>1?35:12);
        const auto& source=sources[clip.source];
        int dw=(many && item.w<263)?0:(clip.length()>=3600000?96:74);
        int end=item.right()-(n>1?32:9);
        int yy=item.y+(rowHeight()<62?2:5);
        wstring label=many?leaf(source.path):L"Clip "+padded(i+1);
        c.txt({a,yy,end-a-dw-3,22},label,14,!enabled?dim:selected?accent:ink,Strong);
        if(dw)c.txt({end-dw,yy,dw,22},timecode(clip.length(),true,false),12,enabled && selected?accent:dim,Mono,Right);
        auto range=timecode(clip.start,true,false)+L" – "+timecode(clip.end,true,false);
        c.txt({a,yy+21,item.right()-a-6,21},range,range.size()>24 && item.w<245?11:12,!enabled?0x88909b:selected?0xc2d8d3:soft,Mono);
        target(Row+i,item,L"Clip "+num(i+1)+L"   ·   "+source.path);
        if(n>1)checkbox(Include+i,x+31,item.cy(),enabled,false,enabled?L"Skip this clip   X":L"Include this clip   X");
        if(n>1)button(c,Remove+i,{item.right()-33,item.y+4,28,24},Cross,L"",Plain,L"Remove clip   Delete");
    }
    if(n==1 && visibleRows()>=3){
        c.txt({area.x,area.y+77,area.w,20},L"Drag the green handles to trim.",13,dim,Body,Center);
        c.txt({area.x,area.y+98,area.w,20},L"Press S to split at the playhead.",13,dim,Body,Center);
    }
    if(maxScroll()>0){
        int h=area.h,thumb=std::max(20,h*visibleRows()/n);
        c.fill({width-9,area.y+scroll*(h-thumb)/maxScroll(),4,thumb},hot==ScrollBar?soft:0x545c66,2);
        target(ScrollBar,{width-14,area.y,14,h},L"",false);
    }
    int y=height-exportHeight();
    bool merge=joined();
    c.fill({x+1,y,w-1,1},edge);
    if(!exporting){
        if(n>1){
            c.fill({x+18,y+13,w-36,38},black,8);
            int a=(w-42)/2;
            button(c,JoinOutput,{x+21,y+16,a,32},None,L"One video",merge?Chosen:Plain,L"Join checked clips into one MP4",true,13);
            button(c,SeparateOutput,{x+21+a,y+16,a,32},None,L"Separate files",merge?Plain:Chosen,L"Save a file for each checked clip",true,13);
            y+=48;
        }
        auto& first=kept?sources[timeline.clips[timeline.nextIncluded(0)].source]:media;
        wstring label=merge?L"MP4 video":L"Export mode";
        if(merge && many && kept){
            auto output=joinSettings(sources,timeline.selected()).output;
            label=L"MP4  ·  "+num(output.w)+L" × "+num(output.h);
        }
        c.txt({x+18,y+10,w-120,25},label,13,ink,Strong);
        auto format=many && kept>1 && !precise?L"Original":upper(first.extension(precise).substr(1));
        c.txt({width-121,y+10,102,25},merge?timecode(timeline.total(),true,false):format,13,soft,merge?Mono:Strong,Right);
        c.fill({x+18,y+42,w-36,38},black,8);
        int half=(w-42)/2;
        button(c,CopyMode,{x+21,y+45,half,32},Lightning,merge?L"Auto":L"Fast",precise?Plain:Chosen,
               merge?L"Copy when aligned, otherwise encode":L"Copy original streams",true,13);
        button(c,EncodeMode,{x+21+half,y+45,half,32},Target,L"Precise",precise?Chosen:Plain,L"Encode H.264 and AAC",true,13);
        bool shifted=!merge && !precise && actualStart>=0 && keyFor==timeline.current().start && std::abs(actualStart-keyFor)>2;
        wstring hint=precise?L"Re-encodes at your cut points.":merge?L"Joins clips in the order shown.":shifted?
            L"Keyframe start   "+timecode(actualStart,true,false):L"Cuts may shift to keyframes.";
        if(merge && n>1)hint=countText(kept)+L" selected in list order";
        if(!kept)hint=L"Check a clip to export.";
        c.txt({x+14,y+83,w-28,31},hint,13,shifted?gold:soft,Body,Center);
        button(c,Save,{x+18,height-62,w-36,43},Download,merge?L"Export video":kept==1?L"Export clip":L"Export "+countText(kept),Primary,
               merge?L"Save one MP4   Ctrl+E":L"Export checked clips   Ctrl+E",kept>0,15);
    }else{
        c.txt({x+18,y+17,w-92,30},merge?L"Joining clips":L"Saving "+num(part+1)+L" of "+num(kept),15,ink,Strong);
        c.txt({width-90,y+17,70,30},num(progress/10)+L"%",14,accent,Mono,Right);
        c.fill({x+18,y+57,w-36,6},edge,3);c.fill({x+18,y+57,(w-36)*progress/1000,6},accent,3);
        c.txt({x+18,y+72,w-36,29},merge?L"Creating one MP4…":precise?L"Encoding video…":L"Copying original streams…",13,soft);
        button(c,Stop,{x+18,height-62,w-36,43},Cross,L"Cancel",Secondary);
    }
}
}
