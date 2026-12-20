#pragma once
#include "export.hpp"
#include <mmsystem.h>
#include <array>
#include <chrono>

namespace vs {
struct Picture {
    int w,h;
    vector<uint32_t> pixels;
    Picture(int w,int h):w(w),h(h),pixels(size_t(w)*h){}
    bool read(HANDLE pipe){return readAll(pipe,pixels.data(),pixels.size()*4);}
};
using Image=std::shared_ptr<Picture>;
using Present=std::function<void(Image,Ms)>;
using Clock=std::chrono::steady_clock;

// Keep the audio queue bounded. Only preview audio is muted. Source streams
// always pass through to the export, irrespective of playback settings.
class Audio {
    static constexpr size_t count=12, size=4096;
    HWAVEOUT device=nullptr;
    Handle event{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    std::array<WAVEHDR,count> headers{};
    std::array<std::array<char,size>,count> buffers{};
public:
    ~Audio(){
        if(device){
            waveOutReset(device);
            for(auto& h:headers) if(h.dwFlags&WHDR_PREPARED)waveOutUnprepareHeader(device,&h,sizeof(h));
            waveOutClose(device);
        }
    }
    void play(HANDLE pipe,Token& token,std::atomic_bool& started){
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM,2,48000,192000,4,16,0};
        if(waveOutOpen(&device,WAVE_MAPPER,&fmt,DWORD_PTR(event.h),0,CALLBACK_EVENT)!=MMSYSERR_NOERROR){
            device=nullptr;
            std::string discard;drain(pipe,discard,0);return;
        }
        waveOutPause(device);
        bool paused=true;
        auto begin=Clock::now();
        auto check=[&]{
            if(paused && (started || Clock::now()-begin>std::chrono::milliseconds(800))){
                waveOutRestart(device);paused=false;
            }
        };
        size_t i=0;
        while(!token.stopped){
            auto& h=headers[i];
            check();
            while((h.dwFlags&WHDR_INQUEUE) && !token.stopped){
                WaitForSingleObject(event,8);check();
            }
            if(token.stopped)return;
            if(h.dwFlags&WHDR_PREPARED)waveOutUnprepareHeader(device,&h,sizeof(h));
            h={};h.lpData=buffers[i].data();
            DWORD got=0;
            while(h.dwBufferLength<size && ReadFile(pipe,h.lpData+h.dwBufferLength,size-h.dwBufferLength,&got,nullptr) && got)
                h.dwBufferLength+=got;
            h.dwBufferLength&=~DWORD(3);
            if(!h.dwBufferLength)break;
            if(waveOutPrepareHeader(device,&h,sizeof(h))!=MMSYSERR_NOERROR ||
               waveOutWrite(device,&h,sizeof(h))!=MMSYSERR_NOERROR)break;
            i=(i+1)%count;
        }
        if(paused)waveOutRestart(device);
        for(auto& h:headers)
            while(!token.stopped && (h.dwFlags&WHDR_INQUEUE))WaitForSingleObject(event,10);
    }
};

inline bool preview(Token& token,const Media& m,Ms start,Ms end,bool playing,bool mute,int maxW,int maxH,
                    Present present,const vector<Clip>& runs={},const vector<Media>& sources={},JoinSettings settings={}){
    maxW=clamp(maxW,160,playing?960:1440);
    maxH=clamp(maxH,90,playing?540:900);
    maxH=std::min(maxH,m.h);
    maxW=std::min(maxW,int(std::ceil(maxH*m.aspect)));
    int h=std::max(2,std::min(maxH,int(std::round(maxW/m.aspect))));
    int w=std::max(2,int(std::round(h*m.aspect)));
    int fps=m.fps ? clamp(int(std::round(m.fps)),1,30) : 30;
    bool audio=playing && !mute && m.ai>=0;
    bool joined=runs.size()>1 || settings.mixed;
    const Ms seek=joined?start:clamp<Ms>(start,0,std::max<Ms>(0,m.duration-m.frame()));
    wstring vf=playing? L"fps="+std::to_wstring(fps)+L":start_time=0," : L"";
    vf+=L"scale="+std::to_wstring(w)+L":"+std::to_wstring(h)+L":flags=fast_bilinear,format=bgra";
    Args args{L"-hide_banner",L"-loglevel",audio?L"quiet":L"error",L"-nostdin",L"-nostats",L"-filter_threads",L"1"};
    if(joined){
        // One decoder graph and one audio queue for the whole group. This
        // avoids pauses while crossing removed ranges or seeking backwards.
        settings.output.audio=audio?1:0;
        if(settings.mixed){
            settings.output.w=even(w);
            settings.output.h=even(h);
        }
        args.insert(args.end(),{L"-filter_complex_threads",L"2"});
        auto graph=joinGraph(args,sources,settings,runs,0,int(runs.size()));
        graph+=L";[video]"+vf+L"[preview]";
        args.insert(args.end(),{L"-filter_complex",graph,L"-map",L"[preview]"});
    }else args.insert(args.end(),{L"-threads",L"3",L"-ss",micros(std::max<int64_t>(0,seek*1000-500)),
        L"-i",m.path,L"-map",L"0:"+std::to_wstring(m.vi),L"-vf",vf});
    args.insert(args.end(),{L"-c:v",L"rawvideo",L"-threads:v",L"1",L"-f",L"rawvideo"});
    if(playing) args.insert(args.end(),{L"-t",seconds(end-seek)});
    else args.insert(args.end(),{L"-frames:v",L"1"});
    args.push_back(L"pipe:1");
    if(audio){
        if(joined)args.insert(args.end(),{L"-map",L"[audio0]"});
        else args.insert(args.end(),{L"-map",L"0:"+std::to_wstring(m.ai),L"-af",L"aresample=48000:async=1:first_pts=0"});
        args.insert(args.end(),{L"-ac",L"2",L"-ar",L"48000",L"-t",seconds(end-seek),
            L"-c:a",L"pcm_s16le",L"-f",L"s16le",L"pipe:2"});
    }else if(joined)args.insert(args.end(),{L"-map",L"[clock]",L"-c:a",L"pcm_s16le",L"-f",L"null",L"NUL"});

    std::atomic_bool started=false;
    int index=0;
    auto video=[&](HANDLE pipe){
        Handle timer(CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS));
        Clock::time_point epoch;
        while(!token.stopped){
            auto pic=std::make_shared<Picture>(w,h);
            if(!pic->read(pipe))break;
            if(!index){epoch=Clock::now();started=true;}
            Ms delta=Ms(index++)*1000/fps;
            if(playing){
                auto deadline=epoch+std::chrono::milliseconds(delta);
                while(!token.stopped && Clock::now()<deadline){
                    auto left=std::chrono::duration_cast<std::chrono::microseconds>(deadline-Clock::now()).count();
                    if(left<100)break;
                    LARGE_INTEGER due{};due.QuadPart=-10*std::min<int64_t>(left,25000);
                    if(timer && SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE))WaitForSingleObject(timer,30);
                    else Sleep(1);
                }
                if(Clock::now()>deadline+std::chrono::milliseconds(75) && delta+80<end-start)continue;
            }
            if(!token.stopped)present(std::move(pic),std::min(end,start+delta));
            if(!playing)break;
        }
    };
    PipeReader sound;
    if(audio)sound=[&](HANDLE pipe){Audio a;a.play(pipe,token,started);};
    auto result=run(token,args,video,sound);
    return started && (result.ok() || !playing);
}

inline void thumbnails(Token& t,const Media& m,Present show){
    run(t,{L"-slicer-strip",m.path},[&](HANDLE pipe){
        for(int i=0;i<14 && !t.stopped;i++){
            auto p=std::make_shared<Picture>(128,72);
            if(!p->read(pipe))break;
            show(std::move(p),i);
        }
    },{},true);
}
}
