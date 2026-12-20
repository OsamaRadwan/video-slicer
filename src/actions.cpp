#include "app.hpp"
namespace vs {
void App::scheduleKey(){
    if(joined() || precise || drag || exporting || loading || !loaded)return;
    auto start=timeline.current().start;
    if(keySession==session && keyFor==start)return;
    keySession=session;keyFor=start;actualStart=start==0?0:-1;
    workers.stop(keyfinder);
    KillTimer(hwnd,4);
    if(start)SetTimer(hwnd,4,180,nullptr);
}
void App::resolveKey(){
    int sid=keySession;
    Ms requested=keyFor;
    auto file=media.path;
    workers.launch(keyfinder,[=,this](Token& token){
        auto r=run(token,{L"-slicer-keys",file,std::to_wstring(requested)});
        int64_t us;
        if(!token.stopped && r.ok() && std::istringstream(r.data)>>us && us>=0)
            post(hwnd,[=,this]{
                if(session==sid && keyFor==requested){actualStart=(us+500)/1000;redraw();}
            });
    });
}
void App::render(bool play,bool range,bool restart,bool sequence){
    if(!loaded||loading||exporting)return;
    pause();
    syncSource();
    auto sel=timeline.current();
    if(range && (restart || timeline.head>=sel.end))timeline.head=sel.start;
    if(play && timeline.head>=media.duration)timeline.head=0;
    follow();
    Ms start=timeline.head,end=range?sel.end:media.duration;
    int first=timeline.active,last=first;
    vector<Clip> spans;
    vector<Media> library;
    JoinSettings settings;
    Ms playbackEnd=end;
    if(sequence){
        settings=joinSettings(sources,timeline.selected());
        library=sources;
        spans.push_back({start,end,sel.source});
        for(;;){
            int i=timeline.nextIncluded(last+1);
            if(i>=int(timeline.clips.size()))break;
            const auto& next=timeline.clips[i];
            if(next.source==spans.back().source && next.start==end)spans.back().end=next.end;
            else if(int(spans.size())>=settings.limit)break;
            else spans.push_back(next);
            end=next.end;last=i;
            playbackEnd+=next.length();
        }
    }
    previewAt=play?-1:start;
    playing=play;rangePlay=range;listPlay=sequence;
    int w=px(monitor().w),h=px(monitor().h);
    auto stamp=generation;
    auto file=sequence?settings.output:media;
    bool silent=muted;
    workers.launch(decoder,[=,this](Token& t){
        auto show=[&](Image p,Ms when){
            if(queued.load()>=2 && play)return;
            queued++;
            post(hwnd,[=,this]{
                queued--;
                if(generation!=stamp)return;
                if(play){
                    timeline.head=when;
                    if(sequence){
                        // Map the running export clock back to source time.
                        int selected=first;
                        while(selected<last && timeline.head>=timeline.clips[selected].end){
                            int next=timeline.nextIncluded(selected+1);
                            timeline.head+=timeline.clips[next].start-timeline.clips[selected].end;
                            selected=next;
                        }
                        if(selected!=timeline.active){timeline.active=selected;syncSource();ensureVisible();}
                    }
                    follow();
                }
                frame=p;previewFailed=false;
                redraw();
            });
        };
        bool ok=preview(t,file,start,playbackEnd,play,silent,w,h,show,spans,library,settings);
        if(!t.stopped)post(hwnd,[=,this]{
            if(generation!=stamp)return;
            int next=timeline.nextIncluded(last+1);
            if(sequence && ok){timeline.active=last;syncSource();ensureVisible();}
            if(sequence && ok && next<int(timeline.clips.size())){
                timeline.active=next;ensureVisible();
                render(true,true,true,true);
                return;
            }
            playing=rangePlay=listPlay=false;
            if(play && ok){timeline.head=end;follow();}
            if(!ok){
                previewFailed=true;
                if(frame || play)note(L"Couldn’t preview this position.",true);
            }
            redraw();
        });
    });
    redraw();
}
void App::syncSource(){
    if(!loaded || timeline.clips.empty())return;
    int id=timeline.current().source;
    if(displaying==id)return;
    if(displaying>=0 && thumbs.back()){
        stripCache.push_front({media.path,thumbs});
        if(stripCache.size()>6)stripCache.pop_back();
    }
    displaying=id;
    media=sources.at(id);timeline.duration=media.duration;
    span=media.duration;viewStart=0;
    frame.reset();thumbs={};previewAt=-1;previewFailed=false;
    workers.stop(strip);workers.stop(keyfinder);KillTimer(hwnd,4);
    ++session;keySession=-1;keyFor=actualStart=-1;
    SetWindowTextW(hwnd,(leaf(media.path)+L"  –  Video Slicer 1.2").c_str());
    auto cached=std::find_if(stripCache.begin(),stripCache.end(),[&](const auto& row){return row.first==media.path;});
    if(cached!=stripCache.end()){
        thumbs=cached->second;stripCache.erase(cached);return;
    }
    int stamp=session;
    auto source=media;
    workers.launch(strip,[=,this](Token& job){
        thumbnails(job,source,[&](Image p,Ms i){
            post(hwnd,[=,this]{if(session==stamp){thumbs[i]=p;redraw();}});
        });
    });
}

void App::open(const wstring& path,vector<Clip> initial){
    importVideos({path},false,std::move(initial));
}

void App::importVideos(Args paths,bool append,vector<Clip> initial){
    if(paths.empty() || exporting || loading || modal!=Modal::None || drag)return;
    if(!exists(engine)){note(L"Keep ffmpeg.exe beside VideoSlicer.exe.",true);return;}
    append=loaded && append;
    size_t base=append?timeline.sourceCount:0;
    size_t previous=append?timeline.clips.size():0;
    if(base+paths.size()>maxClips || previous+std::max(paths.size(),initial.size())>maxClips){
        note(L"Import fewer videos. Each edit can have up to 500 clips.",true);return;
    }
    pause();
    if(!append && loaded && edited && MessageBoxW(hwnd,
        L"Opening a new edit will discard the current list. Use Add videos to keep your clips.\n\nStart a new edit?",
        L"Video Slicer",MB_YESNO|MB_DEFBUTTON2|MB_ICONQUESTION)!=IDYES)return;
    status.clear();focus=0;loading=true;loadIndex=1;loadCount=int(paths.size());redraw();
    int attempt=++opening;
    workers.launch(opener,[=,this](Token& t){
        vector<Media> ready;
        wstring skipped;
        auto inspected=inspectSources(t,paths,[&](int completed){
            if(completed<int(paths.size()))post(hwnd,[=,this]{if(opening==attempt){loadIndex=completed+1;redraw();}});
        });
        if(t.stopped)return;
        for(auto& file:inspected){
            if(!file.duration){
                if(skipped.empty())skipped=leaf(file.path);
                continue;
            }
            ready.push_back(std::move(file));
        }
        post(hwnd,[=,this]{
            if(attempt!=opening)return;
            loading=false;
            if(ready.empty() || (!initial.empty() && ready.size()!=paths.size())){
                note(L"Can’t open "+(skipped.empty()?wstring(L"this video"):skipped)+L". Check the file and codec.",true);return;
            }
            vector<Clip> added=initial;
            if(added.empty()){
                for(int i=0;i<int(ready.size());++i)added.push_back({0,ready[i].duration,i});
            }
            for(auto& c:added){
                if(c.source<0 || c.source>=int(ready.size()) || c.start<0 || c.end<=c.start || c.end>ready[c.source].duration){
                    note(L"Check the selected times for these videos.",true);return;
                }
                c.source+=int(base);
            }
            if(append){
                // Source IDs referenced by undo history never change. Only
                // the unused redo branch can be replaced by a new import.
                sources.resize(base);
                sources.insert(sources.end(),ready.begin(),ready.end());
                timeline.append(added,int(sources.size()));
                edited=true;
            }else{
                stripCache.clear();displaying=-1;
                sources=ready;
                timeline.init(sources.front().duration);
                timeline.clips=added;timeline.sourceCount=int(sources.size());
                timeline.multicut=!initial.empty() || added.size()>1;
                timeline.head=timeline.current().start;
                scroll=0;edited=false;
            }
            loaded=true;oneVideo=true;ensureVisible();
            render();
            if(ready.size()!=paths.size())
                note(L"Imported "+num(int(ready.size()))+L" of "+num(int(paths.size()))+L". Couldn’t open "+skipped+L".",true);
            redraw();
        });
    });
}

void App::selectSource(int id,bool fresh){
    if(id<0 || id>=timeline.sourceCount)return;
    if(!fresh){
        for(int i=0;i<int(timeline.clips.size());++i)if(timeline.clips[i].source==id){
            act(Row+i);return;
        }
    }
    if(timeline.clips.size()>=maxClips){note(L"The limit is 500 clips.",true);return;}
    timeline.append({{0,sources[id].duration,id}},timeline.sourceCount);
    edited=true;ensureVisible();seek(0);
}
void App::showSources(){
    pause();
    HMENU menu=CreatePopupMenu();
    if(!menu)return;
    for(int i=0;i<timeline.sourceCount;i++){
        auto label=padded(i+1)+L"    "+leaf(sources[i].path)+L"    ("+timecode(sources[i].duration,false,false)+L")";
        for(size_t pos=0;(pos=label.find(L'&',pos))!=wstring::npos;pos+=2)label.insert(pos,L"&");
        AppendMenuW(menu,MF_STRING|(i==displaying?MF_CHECKED:0),i+1,label.c_str());
    }
    AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
    AppendMenuW(menu,MF_STRING,maxClips+1,L"Add another clip from this video\tCtrl+J");
    AppendMenuW(menu,MF_STRING,maxClips+2,L"Add videos…\tCtrl+Shift+O");
    POINT pos{px(245),px(51)};ClientToScreen(hwnd,&pos);
    picking=true;
    int item=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_NONOTIFY|TPM_LEFTALIGN|TPM_RIGHTBUTTON,pos.x,pos.y,0,hwnd,nullptr);
    picking=false;DestroyMenu(menu);
    if(item==maxClips+1)act(Reuse);
    else if(item==maxClips+2)act(AddVideos);
    else if(item)selectSource(item-1);
    redraw();
}

ExportPlan App::planFor(const wstring& destination) const{
    auto kept=timeline.selected();
    bool merge=joined();
    Args files=kept.size()>1 && !merge?batchNames(destination,sources,kept,precise):Args{destination};
    return {{sources.begin(),sources.begin()+timeline.sourceCount},std::move(kept),std::move(files),precise,merge};
}
void App::save(){
    if(!loaded || exporting || loading || picking)return;
    int n=timeline.selectedCount();
    if(!n){note(L"Check the clips you want to export.",true);return;}
    pause();status.clear();redraw();
    bool merge=joined();
    const auto& first=sources[timeline.clips[timeline.nextIncluded(0)].source];
    auto ext=first.extension(precise || merge);
    bool batch=n>1 && !merge;
    picking=true;
    auto dest=chooseFile(hwnd,true,batch,batch?first.path:available(parent(first.path)+stem(first.path)+(merge?L" - edit":L" - clip"),ext),ext,merge);
    picking=false;
    if(dest.empty())return;
    auto plan=planFor(dest);
    exporting=true;progress=part=focus=hot=0;redraw();
    workers.launch(exporter,[=,this](Token& t){
        auto outcome=exportAll(t,plan,[&](int index,int value){
            post(hwnd,[=,this]{progress=value;part=index;redraw();});
        });
        post(hwnd,[=,this]{
            exporting=false;
            if(closeAfter){DestroyWindow(hwnd);return;}
            if(outcome.cancelled){
                note(outcome.saved?L"Cancelled. Kept "+countText(outcome.saved)+L".":L"Export cancelled.",false,
                    outcome.saved?plan.files.front():L"");
            }else if(!outcome.error.empty()){
                wstring msg=outcome.error;
                if(outcome.saved)msg+=L"\n\nAlready saved "+countText(outcome.saved)+L".";
                if(!outcome.detail.empty())msg+=L"\n\n"+outcome.detail;
                MessageBoxW(hwnd,msg.c_str(),L"Export failed",MB_OK|MB_ICONWARNING);
                redraw();
            }else{
                edited=false;
                auto msg=merge?wstring(outcome.encoded?L"Video exported   ·   Precise cuts":L"Video exported   ·   Original quality"):
                    batch?L"Exported "+countText(n):wstring(L"Clip exported");
                if(outcome.earliest>5)msg+=L"   ·   Start shifted up to "+seconds(outcome.earliest)+L" s";
                note(msg,false,plan.files.front());
            }
        });
    });
}
void App::act(int id){
    if(!id || picking || loading)return;
    if(exporting){
        if(id==Stop && exporter)exporter->cancel();
        return;
    }
    if(modal!=Modal::None){
        if(id==CloseModal || id==Dismiss)setModal(Modal::None);
        if(id==Confirm)submit();
        if(id>=Preset1 && id<=Preset4 && edit){
            int s[]={15,30,60,300};
            SetWindowTextW(edit,num(s[id-Preset1]).c_str());
            SetFocus(edit);SendMessageW(edit,EM_SETSEL,0,-1);
        }
        return;
    }
    if(id==Open || id==AddVideos){
        pause();picking=true;
        auto paths=chooseVideos(hwnd,id==AddVideos);
        picking=false;
        if(!paths.empty())importVideos(std::move(paths),id==AddVideos);
        redraw();return;
    }
    if(id==Help){setModal(Modal::Help);return;}
    if(id==CloseNote){status.clear();redraw();return;}
    if(id==Reveal){if(!lastOutput.empty())showFile(lastOutput);return;}
    if(!loaded)return;
    if(id==SourceMenu){showSources();return;}
    if(id==Reuse){selectSource(displaying,true);return;}
    if(id==IncludeAll || id>=Include){
        if(listPlay)pause();
        timeline.include(id==IncludeAll?-1:id-Include);
        edited=true;redraw();return;
    }
    auto select=[&](int i){
        timeline.active=clamp(i,0,int(timeline.clips.size())-1);
        ensureVisible();seek(timeline.current().start);
    };
    if(id>=Remove){
        if(id-Remove<int(timeline.clips.size()) && timeline.clips.size()>1){
            timeline.remove(id-Remove);edited=true;ensureVisible();seek(timeline.head);
        }
        return;
    }
    if(id>=Row){select(id-Row);return;}
    switch(id){
        case Video:case Toggle: if(playing)pause();else render(true);break;
        case PlayRange: if(rangePlay && !listPlay)pause();else render(true,true);break;
        case PlayList:
            if(listPlay)pause();
            else if(timeline.selectedCount()){
                timeline.active=timeline.nextIncluded(0);ensureVisible();render(true,true,true,true);
            }else note(L"Check the clips you want to preview.",true);
            break;
        case PrevFrame:case NextFrame:seek(media.step(timeline.head,id==PrevFrame?-1:1));break;
        case Mute:
            if(canHear()){
                muted=!muted;
                if(playing)render(true,rangePlay,false,listPlay);
            }
            break;
        case MarkIn:case MarkOut:
            pause();
            if(timeline.mark(id==MarkIn,timeline.head))edited=true;
            else note(id==MarkIn?L"The start must come before the end.":L"The end must come after the start.",true);
            break;
        case EditIn:setModal(Modal::In);break;
        case EditOut:setModal(Modal::Out);break;
        case Jump:setModal(Modal::Jump);break;
        case Cut:
            if(rangePlay)pause();
            if(timeline.split()){edited=true;ensureVisible();}
            else note(timeline.clips.size()>=maxClips?L"The limit is 500 clips.":L"Move the playhead inside a kept clip to split.",true);
            break;
        case Divide:setModal(Modal::Interval);break;
        case Restore:timeline.reset(sources);oneVideo=true;edited=true;scroll=0;span=media.duration;viewStart=0;seek(0);break;
        case Earlier:case Later:
            if(timeline.moveActive(id==Earlier?-1:1)){edited=true;ensureVisible();seek(timeline.head);}
            break;
        case JoinOutput:case SeparateOutput:oneVideo=id==JoinOutput;break;
        case Back:case Forward:
            if(id==Back)timeline.undo();else timeline.redo();
            edited=true;ensureVisible();seek(timeline.head);break;
        case CopyMode:case EncodeMode:precise=id==EncodeMode;break;
        case Save:save();break;
    }
    redraw();
}
void App::onDrag(int x,int y){
    if(drag==ScrollBar){
        auto b=listArea();
        int thumb=std::max(20,b.h*visibleRows()/int(timeline.clips.size()));
        scroll=clamp(scrollOrigin+(y-dragX)*maxScroll()/std::max(1,b.h-thumb),0,maxScroll());
        redraw();return;
    }
    Ms pos=timeAt(x-dragX);
    auto& sel=timeline.current();
    if(drag==LeftHandle)pos=sel.start=std::min(pos,sel.end-1);
    if(drag==RightHandle)pos=sel.end=std::max(pos,sel.start+1);
    if(drag==Track || drag==LeftHandle || drag==RightHandle){
        timeline.head=pos;
        // Never queue an unbounded number of seeks during a long drag.
        // Continue updating the handles at full pointer speed.
        auto now=GetTickCount64();
        if((!decoder || decoder->finished) && now>=nextScrub && pos!=previewAt){
            render();nextScrub=now+110;
        }else if(pos!=previewAt)SetTimer(hwnd,1,85,nullptr);
        else KillTimer(hwnd,1);
        redraw();
    }
}
void App::onKey(int k,bool repeat){
    if(picking || drag)return;
    bool ctrl=down(VK_CONTROL),shift=down(VK_SHIFT);
    if(k==VK_ESCAPE){
        if(modal!=Modal::None)setModal(Modal::None);
        else if(exporting)act(Stop);
        else if(loading){workers.stop(opener);++opening;loading=false;}
        else if(playing)pause();
        else{status.clear();focus=0;}
        redraw();return;
    }
    if(loading)return;
    if(k==VK_TAB){
        vector<int> ids;
        for(auto& h:hits)if(h.tab)ids.push_back(h.id);
        if(ids.empty())return;
        int index=0;
        auto it=std::find(ids.begin(),ids.end(),focus);
        if(it==ids.end())index=shift?int(ids.size())-1:0;
        else index=(int(it-ids.begin())+(shift?-1:1)+int(ids.size()))%int(ids.size());
        focus=ids[index];redraw();return;
    }
    if(k==VK_RETURN && !repeat){
        if(focus && std::any_of(hits.begin(),hits.end(),[&](auto& h){return h.id==focus;}))act(focus);
        else if(modal!=Modal::None)submit();
        else if(!loaded)act(Open);
        else act(Toggle);
        return;
    }
    if(k==VK_F1 && !repeat){
        if(modal==Modal::Help)setModal(Modal::None);
        else act(Help);
        return;
    }
    if(modal!=Modal::None || exporting)return;
    if(ctrl && k=='O' && !repeat){act(shift?AddVideos:Open);return;}
    if(!loaded)return;
    if(k==VK_LEFT||k==VK_RIGHT){
        int dir=k==VK_LEFT?-1:1;
        seek(shift?timeline.head+dir*5000:media.step(timeline.head,dir),repeat);
        return;
    }
    if(k==VK_UP||k==VK_DOWN){
        if(ctrl)act(k==VK_UP?Earlier:Later);
        else act(Row+clamp(timeline.active+(k==VK_UP?-1:1),0,int(timeline.clips.size())-1));
        return;
    }
    if(k==VK_ADD||k==VK_OEM_PLUS||k==VK_SUBTRACT||k==VK_OEM_MINUS){
        zoom(k==VK_ADD||k==VK_OEM_PLUS?.5:2.,xAt(timeline.head));return;
    }
    if(repeat)return;
    if(ctrl){
        if(k=='E'||k=='S')act(Save);
        if(k=='A' && timeline.clips.size()>1)act(IncludeAll);
        if(k=='J')act(Reuse);
        if(k=='G')act(Jump);
        if(k=='D')act(Divide);
        if(k=='Z')act(shift?Forward:Back);
        if(k=='Y')act(Forward);
        return;
    }
    switch(k){
        case VK_SPACE:act(Toggle);break;
        case 'P':act(shift?PlayList:PlayRange);break;
        case 'S':act(Cut);break;
        case 'X':if(timeline.clips.size()>1)act(Include+timeline.active);break;
        case 'I':act(MarkIn);break;
        case 'O':act(MarkOut);break;
        case 'M':act(Mute);break;
        case VK_DELETE:act(Remove+timeline.active);break;
        case VK_HOME:seek(timeline.current().start);break;
        case VK_END:seek(timeline.current().end);break;
        case '0':viewStart=0;span=media.duration;redraw();break;
    }
}
}
