#pragma once
#include "process.hpp"
#include <array>
#include <objbase.h>
namespace vs {
struct ExportPlan {
    vector<Media> sources;
    vector<Clip> clips;
    Args files;
    bool precise=false;
    bool joined=false;
};
struct Outcome{
    int saved=0;
    wstring error;
    wstring detail;
    bool cancelled=false;
    Ms earliest=0;
    bool encoded=false;
};
using Progress=std::function<void(int,int)>;

inline wstring available(wstring base,const wstring& ext){
    wstring name=base+ext;
    for(int i=2;exists(name) && i<=10000;++i)name=base+L" ("+std::to_wstring(i)+L")"+ext;
    return name;
}
inline Args batchNames(wstring folder,const Media& m,int count,bool precise){
    if(!folder.ends_with(L'\\'))folder+=L"\\";
    Args files;
    for(int i=1;i<=count;i++)files.push_back(available(folder+stem(m.path)+L" - "+padded(i,3),m.extension(precise)));
    return files;
}
inline Args batchNames(wstring folder,const vector<Media>& sources,const vector<Clip>& clips,bool precise){
    if(!folder.ends_with(L'\\'))folder+=L"\\";
    Args files;
    for(auto c:clips){
        const auto& m=sources.at(c.source);
        auto name=sources.size()>1?padded(int(files.size())+1,3)+L" - "+stem(m.path):
            stem(m.path)+L" - "+padded(int(files.size())+1,3);
        files.push_back(available(folder+name,m.extension(precise)));
    }
    return files;
}

struct TempClip {
    wstring path;
    TempClip()=default;
    TempClip(const TempClip&)=delete;
    TempClip& operator=(const TempClip&)=delete;
    ~TempClip(){ if(!path.empty())DeleteFileW(path.c_str()); }
    bool create(const wstring& dest,const wstring& ext,bool safeName=false) {
        GUID id{};wchar_t guid[48];
        if(FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,guid,48))return false;
        wstring tmp=parent(dest)+(safeName?L"slicer-"+wstring(guid+1,36):L".slicer-"+wstring(guid))+ext;
        Handle f(CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
        if(f.h==INVALID_HANDLE_VALUE)return false;
        path=tmp;
        return true;
    }
    bool publish(const wstring& dest){
        if(!MoveFileExW(path.c_str(),dest.c_str(),MOVEFILE_WRITE_THROUGH))return false;
        path.clear();
        return true;
    }
};
inline Args exportArgs(const Media& m,bool precise,int64_t start,int64_t length,const wstring& tmp){
    Args a{L"-hide_banner",L"-nostdin",L"-loglevel",L"error",L"-nostats",L"-progress",L"pipe:1",L"-stats_period",L"0.15",
        L"-abort_on",L"empty_output",L"-xerror",L"-y",L"-filter_threads",L"2",L"-threads",L"3",L"-ss",micros(start),
        L"-i",m.path,L"-t",micros(length),L"-map",L"0:"+std::to_wstring(m.vi),L"-map",L"0:a?",L"-map_chapters",L"-1"};
    if(precise){
        a.insert(a.end(),{L"-vf",L"pad=ceil(iw/2)*2:ceil(ih/2)*2",L"-fps_mode",L"vfr",
            L"-c:v",L"libx264",L"-preset",L"veryfast",L"-crf",L"18",L"-pix_fmt",L"yuv420p",L"-threads:v",L"4",
            L"-c:a",L"aac",L"-b:a",L"192k"});
    }else {
        a.insert(a.end(),{L"-c",L"copy",L"-copypriorss",L"0"});
    }
    a.push_back(tmp);
    return a;
}

#include "join.hpp"

inline Outcome exportOneSource(Token& token,const ExportPlan& plan,Progress progress){
    Outcome out;
    auto& m=plan.sources.front();
    int n=int(plan.clips.size());
    auto fail=[&](wstring message,const std::string& detail=""){
        out.cancelled=token.stopped;
        out.error=out.cancelled ? L"" : message;
        out.detail=widen(detail.substr(0,750));
        return out;
    };
    if(n<1 || n>maxClips || int(plan.files.size())!=n)return fail(L"Invalid clip list.");
    vector<int64_t> starts;
    Ms total=0,done=0;
    Args keys{L"-slicer-keys",m.path};
    for(int i=0;i<n;++i){
        const auto c=plan.clips[i];
        if(c.start<0 || c.end>m.duration || c.start>=c.end)return fail(L"Check the selected times.");
        if(!_wcsicmp(m.path.c_str(),plan.files[i].c_str()) || exists(plan.files[i]))return fail(L"File already exists. Choose a new name.");
        total+=c.length();
        if(plan.precise || c.start==0)starts.push_back(c.start*1000);
        else{starts.push_back(-1);keys.push_back(std::to_wstring(c.start));}
    }
    if(keys.size()>2){
        auto result=run(token,keys);
        std::istringstream in(result.data);
        for(int i=0;i<n;i++){
            if(starts[i]>=0)continue;
            if(!result.ok() || !(in>>starts[i]) || starts[i]<0 || starts[i]>=plan.clips[i].end*1000)
                return fail(L"Couldn’t find a usable keyframe. Try Precise mode.",result.err);
            out.earliest=std::max(out.earliest,plan.clips[i].start-starts[i]/1000);
        }
    }
    vector<int64_t> lengths;
    for(int i=0;i<n;++i){
        auto c=plan.clips[i];
        int64_t end=c.end*1000;
        // Keep adjacent cuts on a shared keyframe. Shorter GOPs may be
        // required when asking for many tiny slices of a long-GOP source.
        if(!plan.precise && i+1<n && plan.clips[i+1].start==c.end)
            end=starts[i+1];
        if(end<=starts[i])return fail(L"Two cuts fall on the same keyframe. Use Precise mode for short clips.");
        lengths.push_back(end-starts[i]);
    }
    // Avoid restarting the engine and reopening a large input for every MP4.
    // The helper acknowledges each file only after checking its muxed output.
    // If a stream isn't eligible, retry the remaining clips via standard FFmpeg.
    if(!plan.precise && m.extension(false)==L".mp4" && (m.codec==L"h264" || m.codec==L"hevc")){
        while(out.saved<n && !token.stopped){
            int first=out.saved, count=0;
            Args args{L"-slicer-batch",m.path};
            size_t chars=m.path.size()+engine.size()+128;
            std::array<TempClip,32> temps;
            for(int i=first;i<n && count<int(temps.size());i++){
                if(chars+plan.files[i].size()+156>32000)break;
                if(!temps[count].create(plan.files[i],L".mp4"))break;
                args.insert(args.end(),{std::to_wstring(starts[i]),std::to_wstring(lengths[i]),temps[count].path});
                chars+=temps[count].path.size()+64;
                count++;
            }
            if(!count)break;
            bool publishFailed=false;
            progress(first,int(1000*done/total));
            auto report=[&](HANDLE pipe){
                char buf[1024];DWORD got;
                std::string pending;
                while(ReadFile(pipe,buf,sizeof(buf),&got,nullptr)&&got){
                    pending.append(buf,got);
                    size_t pos;
                    while((pos=pending.find('\n'))!=std::string::npos){
                        auto line=pending.substr(0,pos);pending.erase(0,pos+1);
                        if(token.stopped || out.saved>=first+count || publishFailed)continue;
                        int idx=out.saved;
                        if(line.starts_with("P ")){
                            auto percent=clamp(double(std::atoll(line.c_str()+2))/lengths[idx],0.,1.);
                            progress(idx,std::min(999,int(1000.*(done+plan.clips[idx].length()*percent)/total)));
                        }else if(line=="D "+std::to_string(idx-first)){
                            if(!temps[idx-first].publish(plan.files[idx])){
                                publishFailed=true;
                                std::lock_guard guard(token.lock);
                                if(token.child)TerminateProcess(token.child,ERROR_WRITE_FAULT);
                                continue;
                            }
                            done+=plan.clips[idx].length();out.saved++;
                            progress(idx,int(1000*done/total));
                        }
                    }
                    if(pending.size()>8192)pending.clear();
                }
            };
            auto r=run(token,args,report,{},true);
            if(publishFailed)return fail(L"Can’t save this name. Check that it’s available.");
            if(!r.ok() || out.saved<first+count)break;
        }
    }
    for(int i=out.saved;i<n;++i){
        if(token.stopped)return fail(L"");
        const auto& dest=plan.files[i];
        TempClip tmp;
        if(!tmp.create(dest,m.extension(plan.precise)))return fail(L"Can’t create a file here. Check the folder and available space.");
        auto c=plan.clips[i];
        progress(i,int(1000*done/total));
        auto report=[&](HANDLE pipe){
            std::string pending; char buf[2048];DWORD got;
            while(ReadFile(pipe,buf,sizeof(buf),&got,nullptr)&&got){
                pending.append(buf,got);
                size_t pos;
                while((pos=pending.find('\n'))!=std::string::npos){
                    std::string line=pending.substr(0,pos);pending.erase(0,pos+1);
                    if(line.starts_with("out_time_us=")){
                        double fraction=clamp(double(std::atoll(line.c_str()+12))/lengths[i],0.,1.);
                        progress(i,std::min(999,int(1000.*(done+c.length()*fraction)/total)));
                    }
                }
                if(pending.size()>8192)pending.clear();
            }
        };
        auto r=run(token,exportArgs(m,plan.precise,starts[i],lengths[i],tmp.path),report,{},true);
        if(!r.ok() || token.stopped)
            return fail(plan.precise ? L"Couldn’t encode the clip. Check the source and free space." :
                                     L"Couldn’t copy these streams. Try Precise mode.",r.err);
        Media check;
        check.path=tmp.path;
        const auto tolerance=std::max<Ms>(300,m.frame()*4);
        if(!inspect(token,check) || check.audio<m.audio || (!plan.precise && check.codec!=m.codec)
            || std::abs(check.duration-lengths[i]/1000)>tolerance)
            return fail(L"The new clip failed validation. Try another cut or export mode.",r.err);
        if(token.stopped)return fail(L"");
        if(!tmp.publish(dest))return fail(L"Can’t save this name. Check that it’s available.");
        done+=c.length();out.saved++;
        progress(i,int(1000*done/total));
    }
    return out;
}

inline Outcome exportAll(Token& token,const ExportPlan& plan,Progress progress){
    Outcome out;
    int count=int(plan.clips.size());
    if(!count || count>maxClips || int(plan.files.size())!=(plan.joined?1:count))
        return {0,L"Select at least one clip to export."};
    Ms total=0;
    vector<bool> checked(plan.sources.size(),false);
    for(auto c:plan.clips){
        if(c.source<0 || c.source>=int(plan.sources.size()) || !c.included)return {0,L"Check the clip list."};
        const auto& media=plan.sources[c.source];
        if(!checked[c.source]){
            if(!exists(media.path))return {0,L"Source file unavailable: "+leaf(media.path)};
            checked[c.source]=true;
        }
        if(c.start<0 || c.end>media.duration || c.start>=c.end)return {0,L"Check the selected times in "+leaf(media.path)+L"."};
        total+=c.length();
    }
    for(const auto& file:plan.files){
        if(exists(file))return {0,L"File already exists. Choose a new name."};
        for(auto& source:plan.sources)if(!_wcsicmp(file.c_str(),source.path.c_str()))return {0,L"Choose a new filename."};
    }
    if(plan.joined)return exportJoined(token,plan,progress);
    // Batch adjacent clips from the same file in one helper invocation.
    Ms before=0;
    for(int i=0;i<count;){
        int id=plan.clips[i].source,stop=i;
        Ms length=0;
        while(stop<count && plan.clips[stop].source==id)length+=plan.clips[stop++].length();
        ExportPlan batch{{plan.sources[id]},{plan.clips.begin()+i,plan.clips.begin()+stop},
            {plan.files.begin()+i,plan.files.begin()+stop},plan.precise,false};
        auto result=exportOneSource(token,batch,[&](int j,int progressValue){
            progress(i+j,int((before*1000+length*progressValue)/total));
        });
        result.saved+=out.saved;
        result.earliest=std::max(out.earliest,result.earliest);
        if(result.cancelled || !result.error.empty())return result;
        out=result;
        i=stop;before+=length;
    }
    return out;
}
}
