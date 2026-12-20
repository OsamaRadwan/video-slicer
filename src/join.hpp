#pragma once

// Include from export.hpp, which defines the output plan and temporary-file guard.
// Adjacent unchanged slices are a single interval. Avoid a seek, a splice and
// any encoder delay at a split that the user has simply left in place.
inline vector<Clip> continuousRuns(const vector<Clip>& clips) {
    vector<Clip> runs;
    for(const auto& c:clips){
        if(!runs.empty() && runs.back().source==c.source && runs.back().end==c.start)runs.back().end=c.end;
        else runs.push_back(c);
    }
    return runs;
}

inline Args joinBase(){
    return {L"-hide_banner",L"-nostdin",L"-loglevel",L"error",L"-nostats",L"-progress",L"pipe:1",
        L"-stats_period",L"0.15",L"-abort_on",L"empty_output",L"-xerror",L"-y",L"-filter_complex_threads",L"2"};
}

// Decoder memory scales with frame size. Limit concurrent inputs and keep
// the generated Windows command line within the process creation limit.
struct JoinSettings {
    Media output;
    int limit=8;
    bool mixed=false;
    Ms longestFrame=0;
};

inline int even(int n){return std::max(2,n-(n&1));}
inline JoinSettings joinSettings(const vector<Media>& sources,const vector<Clip>& clips){
    int first=clips.front().source;
    JoinSettings settings{sources.at(first)};
    auto& out=settings.output;
    size_t pathSize=0;
    for(auto& c:clips){
        const auto& m=sources.at(c.source);
        int64_t area=int64_t(m.w)*m.h;
        settings.limit=std::min(settings.limit,area>2400000?2:area>1100000?4:8);
        settings.mixed|=c.source!=first;
        settings.longestFrame=std::max(settings.longestFrame,m.frame());
        pathSize=std::max(pathSize,m.path.size());
        out.audio=std::max(out.audio,m.audio);
        if(out.ai<0 && m.ai>=0)out.ai=m.ai;
    }
    int cost=int(pathSize)+615+320*out.audio;
    settings.limit=std::min(settings.limit,std::max(1,27500/cost));
    if(settings.mixed){
        // The first included picture determines the canvas. Normalize
        // anamorphic and rotated inputs to an even, square-pixel frame.
        out.w=even(out.w+1);out.h=even(out.h+1);
        if(double(out.w)/out.h>out.aspect)out.w=even(int(std::lround(out.h*out.aspect)));
        else out.h=even(int(std::lround(out.w/out.aspect)));
        out.aspect=double(out.w)/out.h;
        out.rotation=0;
    }
    return settings;
}

inline wstring fitVideo(const Media& m,const Media& output){
    int w=output.w,h=output.h;
    if(m.aspect>double(w)/h)h=even(int(std::lround(w/m.aspect)));
    else w=even(int(std::lround(h*m.aspect)));
    return L"scale="+std::to_wstring(w)+L":"+std::to_wstring(h)+L":flags=bicubic,setsar=1,format=yuv420p,pad="+
        std::to_wstring(output.w)+L":"+std::to_wstring(output.h)+L":(ow-iw)/2:(oh-ih)/2:black";
}

// Seek to each kept interval independently. The concat filter requires each
// segment to begin at zero. Pad shorter soundtracks to keep all tracks aligned.
inline wstring joinGraph(Args& args,const vector<Media>& sources,const JoinSettings& settings,const vector<Clip>& runs,int begin,int end){
    wstring graph,inputs;
    auto& output=settings.output;
    for(int i=begin;i<end;++i){
        const auto& clip=runs[i];
        const auto& m=sources.at(clip.source);
        wstring n=std::to_wstring(i-begin),duration=seconds(clip.length());
        // The editor displays milliseconds. Treat 4.042 s as the 4.041667 s
        // picture at 24 fps, just as the preview and frame-step controls do.
        auto seek=std::max<int64_t>(0,clip.start*1000-500);
        args.insert(args.end(),{L"-threads",end-begin>2?L"1":L"2",L"-ss",micros(seek),
            L"-t",seconds(clip.length()+m.frame()),L"-i",m.path});
        wstring video=L"[v"+n+L"]";
        // concat estimates a segment's duration from its final picture PTS
        // multiplied by (N+1)/N. Cap that estimate at the actual range length
        // so fractional frames never accumulate across the edit. The audio
        // clock below supplies the exact boundary, including one-frame cuts.
        graph+=L"["+n+L":"+std::to_wstring(m.vi)+L"]settb=AVTB,trim=end="+micros(clip.end*1000-500-seek)+
            L",setpts='min(PTS-STARTPTS,"+std::to_wstring(clip.length()*1000)+
            L"*N/(N+1))',"+(settings.mixed?fitVideo(m,output):L"pad=ceil(iw/2)*2:ceil(ih/2)*2")+video+L";";
        inputs+=video;
        if(!output.audio){
            graph+=L"anullsrc=r=8000:cl=mono:d="+duration+L"[clock"+n+L"];";
            inputs+=L"[clock"+n+L"]";
        }
        for(int a=0;a<output.audio;++a){
            wstring track=std::to_wstring(a);
            wstring label=L"[a"+n+L"_"+track+L"]";
            inputs+=label;
            if(a>=m.audio){
                graph+=L"anullsrc=r=48000:cl=stereo:d="+duration+label+L";";
                continue;
            }
            // If this range starts after a short soundtrack ends, apad emits
            // untimed silence. Count samples to give it a clock before trimming.
            wstring resample=settings.mixed?L"aresample=48000:async=1:first_pts=0,aformat=sample_rates=48000:channel_layouts=stereo":
                L"aresample=async=1:first_pts=0";
            graph+=L"["+n+L":a:"+track+L"]"+resample+L",atrim=start="+micros(clip.start*1000-seek)+
                L",apad=whole_dur="+duration+L",asetpts=N/SR/TB,atrim=duration="+duration+label+L";";
        }
    }
    graph+=inputs+L"concat=n="+std::to_wstring(end-begin)+L":v=1:a="+std::to_wstring(std::max(1,output.audio))+L"[video]";
    if(!output.audio)graph+=L"[clock]";
    for(int a=0;a<output.audio;++a)graph+=L"[audio"+std::to_wstring(a)+L"]";
    return graph;
}

inline Args renderRuns(const vector<Media>& sources,const JoinSettings& settings,const vector<Clip>& runs,int begin,int end,const wstring& output,bool staged){
    Args args=joinBase();
    auto& m=settings.output;
    auto graph=joinGraph(args,sources,settings,runs,begin,end);
    args.insert(args.end(),{L"-filter_complex",graph,L"-map",L"[video]"});
    if(settings.mixed)args.insert(args.end(),{L"-map_metadata",L"-1"});
    for(int a=0;a<m.audio;++a){
        wstring track=std::to_wstring(a);
        args.insert(args.end(),{L"-map",L"[audio"+track+L"]"});
        if(!settings.mixed)args.insert(args.end(),{L"-map_metadata:s:a:"+track,L"0:s:a:"+track});
    }
    args.insert(args.end(),{L"-map_chapters",L"-1",L"-c:v",L"libx264",L"-preset",L"veryfast",L"-crf",L"18",
        L"-pix_fmt",L"yuv420p",L"-threads:v",L"4",L"-fps_mode",L"vfr",L"-enc_time_base:v",L"1:90000"});
    if(staged)args.insert(args.end(),{L"-bf",L"0",L"-c:a",L"pcm_s16le"});
    else args.insert(args.end(),{L"-c:a",L"aac",L"-b:a",L"192k"});
    args.push_back(output);
    if(!m.audio)args.insert(args.end(),{L"-map",L"[clock]",L"-c:a",L"pcm_s16le",L"-f",L"null",L"NUL"});
    return args;
}

// Each line contains only an internally generated, safe ASCII basename.
// No user-provided filename or expression is interpreted as a concat script.
inline bool writeManifest(const TempClip& file,const vector<std::unique_ptr<TempClip>>& parts,const vector<Ms>& lengths){
    std::string content;
    for(size_t i=0;i<parts.size();++i){
        auto name=leaf(parts[i]->path);
        if(name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")!=wstring::npos)return false;
        content+="file "+std::string(name.begin(),name.end())+"\n";
        auto time=seconds(lengths[i]);
        content+="duration "+std::string(time.begin(),time.end())+"\n";
    }
    Handle out(CreateFileW(file.path.c_str(),GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,0,nullptr));
    DWORD wrote=0;
    return out.h!=INVALID_HANDLE_VALUE && WriteFile(out,content.data(),DWORD(content.size()),&wrote,nullptr) && wrote==content.size();
}

inline Outcome exportJoined(Token& t,const ExportPlan& plan,Progress progress) {
    Outcome out;
    auto fail=[&](const wstring& reason,const std::string& detail=""){
        out.cancelled=t.stopped;
        if(!out.cancelled){
            out.error=reason;
            out.detail=widen(detail.substr(0,750));
        }
        return out;
    };
    if(plan.files.size()!=1 || plan.clips.empty() || plan.clips.size()>maxClips)return fail(L"Choose clips for one output file.");
    auto settings=joinSettings(plan.sources,plan.clips);
    auto& m=settings.output;
    const wstring& dest=plan.files.front();
    if(dest.size()<5 || _wcsicmp(dest.c_str()+dest.size()-4,L".mp4"))return fail(L"Choose an MP4 filename.");
    if(!_wcsicmp(dest.c_str(),m.path.c_str()) || exists(dest))return fail(L"File already exists. Choose a new name.");
    Ms total=0;
    for(auto c:plan.clips)total+=c.length();
    auto runs=continuousRuns(plan.clips);
    for(auto c:runs){
        const auto& file=plan.sources[c.source];
        if(c.length()+1<file.frame() && c.length()<file.duration)
            return fail(L"A section of "+leaf(file.path)+L" is shorter than one frame. Extend it or uncheck it.");
    }
    TempClip temp;
    if(!temp.create(dest,L".mp4"))return fail(L"Can’t write here. Choose a writable folder with space for the video.");
    auto invoke=[&](const Args& args,Ms before,Ms length,int base,int scale){
        int last=-1;
        return run(t,args,[&](HANDLE pipe){
            std::string pending;char buf[2048];DWORD got;
            while(ReadFile(pipe,buf,sizeof(buf),&got,nullptr)&&got){
                pending.append(buf,got);
                size_t pos;
                while((pos=pending.find('\n'))!=std::string::npos){
                    std::string line=pending.substr(0,pos);pending.erase(0,pos+1);
                    if(!line.starts_with("out_time_us=") && !line.starts_with("P "))continue;
                    Ms now=before+clamp<Ms>(std::atoll(line.c_str()+(line[0]=='P'?2:12))/1000,0,length);
                    int value=base+int(now*scale/total);
                    if(value<=last)continue;
                    last=value;
                    int index=0;
                    while(index+1<int(plan.clips.size()) && now>=plan.clips[index].length()){
                        now-=plan.clips[index].length();
                        ++index;
                    }
                    progress(index,std::min(value,999));
                }
                if(pending.size()>8192)pending.clear();
            }
        },{},true);
    };
    progress(0,0);
    bool copied=false;
    if(!t.stopped && !plan.precise && m.format.starts_with(L"mov") && (m.codec==L"h264" || m.codec==L"hevc")){
        bool compatible=true;
        Args args{settings.mixed?L"-slicer-splice":L"-slicer-join",m.path,temp.path};
        for(auto c:runs){
            auto& f=plan.sources[c.source];
            const auto& first=plan.sources[runs.front().source];
            if(!f.format.starts_with(L"mov") || f.codec!=first.codec || f.w!=first.w || f.h!=first.h ||
                f.audio!=first.audio || f.rotation!=first.rotation){compatible=false;break;}
            if(settings.mixed && args.size()>3)args.push_back(f.path);
            args.insert(args.end(),{std::to_wstring(c.start),std::to_wstring(c.end)});
        }
        size_t chars=engine.size()+3;
        for(auto& arg:args)chars+=arg.size()+3;
        copied=compatible && chars<32500 && invoke(args,0,total,0,990).ok();
    }
    if(t.stopped)return fail(L"");
    if(!copied){
        out.encoded=true;
        progress(0,0);
        int limit=settings.limit;
        bool staged=int(runs.size())>limit;
        vector<std::unique_ptr<TempClip>> parts;
        vector<Ms> lengths;
        Ms before=0;
        for(int i=0;i<int(runs.size());i+=limit){
            if(t.stopped)return fail(L"");
            int end=std::min(i+limit,int(runs.size()));
            wstring target=temp.path;
            if(staged){
                auto part=std::make_unique<TempClip>();
                if(!part->create(dest,L".mov",true))return fail(L"Can’t create a temporary video in this folder.");
                target=part->path;
                parts.push_back(std::move(part));
            }
            Ms length=0;
            for(int j=i;j<end;j++)length+=runs[j].length();
            lengths.push_back(length);
            auto result=invoke(renderRuns(plan.sources,settings,runs,i,end,target,staged),before,length,0,staged?910:990);
            if(!result.ok() || t.stopped)return fail(L"Couldn’t join these clips. Check the cut points and available space.",result.err);
            before+=length;
        }
        if(staged){
            TempClip manifest;
            if(!manifest.create(dest,L".txt") || !writeManifest(manifest,parts,lengths))return fail(L"Can’t prepare the final video.");
            Args args=joinBase();
            args.insert(args.end(),{L"-f",L"concat",L"-safe",L"1",L"-protocol_whitelist",L"file",
                L"-i",manifest.path,L"-map",L"0:v:0",L"-map",L"0:a?",L"-c:v",L"copy",L"-c:a",L"aac",L"-b:a",L"192k",temp.path});
            auto result=invoke(args,0,total,910,80);
            if(!result.ok() || t.stopped)return fail(L"Couldn’t finish joining the video.",result.err);
        }
    }
    Media check;check.path=temp.path;
    const Ms tolerance=std::max<Ms>(75,settings.longestFrame*2);
    if(!inspect(t,check) || check.audio!=m.audio || check.codec!=(copied?m.codec:L"h264") ||
       (settings.mixed && !copied && (check.w!=m.w || check.h!=m.h)) ||
       std::abs(check.duration-total)>tolerance)
        return fail(L"The joined video failed verification. Check for clips shorter than a frame.");
    if(t.stopped)return fail(L"");
    if(!temp.publish(dest))return fail(L"Couldn’t save this filename. Check that it’s still available.");
    out.saved=1;progress(int(plan.clips.size())-1,1000);
    return out;
}
