#pragma once
#include "model.hpp"
#include <windows.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <memory>
#include <thread>
#include <utility>

namespace vs {
using Args=vector<wstring>;
inline wstring widen(const std::string& s){
    int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),nullptr,0);
    wstring r(n,0);
    if(n)MultiByteToWideChar(CP_UTF8,0,s.c_str(),int(s.size()),r.data(),n);
    return r;
}
inline wstring applicationDir(){
    wstring s(32768,L' ');
    s.resize(GetModuleFileNameW(nullptr,s.data(),DWORD(s.size())));
    return s.substr(0,s.find_last_of(L'\\')+1);
}
inline wstring engine=applicationDir()+L"ffmpeg.exe";
inline wstring quote(const wstring& arg){
    wstring s=L"\"";
    size_t backslashes=0;
    for(auto ch:arg){
        if(ch==L'\\'){backslashes++;continue;}
        if(ch==L'"') s.append(backslashes+1,L'\\');
        s.append(backslashes,L'\\'); backslashes=0;
        s+=ch;
    }
    s.append(backslashes*2,L'\\');
    return s+L"\"";
}
struct Handle{
    HANDLE h=nullptr;
    explicit Handle(HANDLE h=nullptr):h(h){}
    ~Handle(){close();}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    void close(){if(h && h!=INVALID_HANDLE_VALUE)CloseHandle(h);h=nullptr;}
    operator HANDLE()const{return h;}
};
struct Token {
    std::atomic_bool stopped=false,finished=false;
    std::mutex lock;
    HANDLE child=nullptr;
    void cancel(){
        stopped=true;
        std::lock_guard guard(lock);
        if(child)TerminateProcess(child,ERROR_CANCELLED);
    }
};
using Work=std::shared_ptr<Token>;
class Workers {
    struct Thread {Work token; std::thread worker;};
    vector<Thread> threads;
public:
    void reap(){
        std::erase_if(threads,[](Thread& t){
            if(!t.token->finished)return false;
            t.worker.join();return true;
        });
    }
    void launch(Work& slot, std::function<void(Token&)> fn){
        stop(slot); reap();
        slot=std::make_shared<Token>();
        threads.push_back({slot,std::thread([t=slot,fn=std::move(fn)]{
            fn(*t);
            t->finished=true;
        })});
    }
    void stop(Work& slot){if(slot)slot->cancel();slot.reset();}
    void close(){
        for(auto& t:threads)t.token->cancel();
        for(auto& t:threads)t.worker.join();
        threads.clear();
    }
    ~Workers(){close();}
};
inline bool readAll(HANDLE pipe, void *buf, size_t n) {
    char *p=static_cast<char*>(buf);
    while(n){
        DWORD got=0;
        if(!ReadFile(pipe,p,DWORD(n),&got,nullptr)||!got)return false;
        p+=got;n-=got;
    }
    return true;
}
inline void drain(HANDLE pipe,std::string& data,size_t limit=16384){
    char buf[4096];DWORD n;
    while(ReadFile(pipe,buf,sizeof(buf),&n,nullptr)&&n) {
        data.append(buf,n);
        if(data.size()>limit)data.erase(0,data.size()-limit);
    }
}
using PipeReader=std::function<void(HANDLE)>;
struct Result {
    DWORD status=DWORD(-1);
    std::string data,err;
    bool ok()const{return status==0;}
};

// Each process gets its own three handles. Without an explicit list concurrent
// thumbnail and export jobs can keep each other's pipe writers alive.
inline Result run(Token& token, const Args& args,PipeReader output={},PipeReader error={},bool background=false){
    Result result;
    if(token.stopped)return result;
    SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
    Handle outR,outW,errR,errW,input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
    if(input.h==INVALID_HANDLE_VALUE || !CreatePipe(&outR.h,&outW.h,&sa,output ? 256*1024 : 4096) ||
       !CreatePipe(&errR.h,&errW.h,&sa,error ? 65536 : 4096))return result;
    SetHandleInformation(outR,HANDLE_FLAG_INHERIT,0);
    SetHandleInformation(errR,HANDLE_FLAG_INHERIT,0);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb=sizeof(si);
    si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput=input;si.StartupInfo.hStdOutput=outW;si.StartupInfo.hStdError=errW;
    HANDLE handles[]={input,outW,errW};
    SIZE_T bytes=0;
    InitializeProcThreadAttributeList(nullptr,2,0,&bytes);
    vector<char> storage(bytes);
    si.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    wstring command=quote(engine);
    for(auto& a:args)command+=L" "+quote(a);
    PROCESS_INFORMATION p{};
    Handle job(CreateJobObjectW(nullptr,nullptr));
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    // Join the job as part of process creation. A CREATE_SUSPENDED child
    // could otherwise outlive a parent killed before AssignProcessToJobObject.
    auto launch=[&](bool withJob){
        if(token.stopped || !InitializeProcThreadAttributeList(si.lpAttributeList,2,0,&bytes))return false;
        auto cmd=command;
        bool ok=UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr)
            && (!withJob || UpdateProcThreadAttribute(si.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_JOB_LIST,&job.h,sizeof(job.h),nullptr,nullptr))
            && CreateProcessW(engine.c_str(),cmd.data(),nullptr,nullptr,TRUE,
               CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT|(background?BELOW_NORMAL_PRIORITY_CLASS:0),
               nullptr,nullptr,&si.StartupInfo,&p);
        DeleteProcThreadAttributeList(si.lpAttributeList);
        return ok;
    };
    bool protectedJob=job && SetInformationJobObject(job,JobObjectExtendedLimitInformation,&limits,sizeof(limits)) && launch(true);
    // Restricted host jobs can disallow nested jobs. Never leave a suspended
    // process behind in that case either.
    if(!protectedJob && !launch(false)){
        result.err="Could not launch ffmpeg.exe beside VideoSlicer.exe.";return result;
    }
    Handle child(p.hProcess),thread(p.hThread);
    outW.close();errW.close();input.close();
    {
        std::lock_guard guard(token.lock);
        token.child=child;
        if(token.stopped)TerminateProcess(child,ERROR_CANCELLED);
    }
    std::thread reader([&]{
        if(error)error(errR);
        else drain(errR,result.err);
        errR.close();
    });
    if(output)output(outR); else drain(outR,result.data,65536);
    outR.close();
    reader.join();
    WaitForSingleObject(child,INFINITE);
    GetExitCodeProcess(child,&result.status);
    {std::lock_guard guard(token.lock);token.child=nullptr;}
    return result;
}

inline wstring leaf(const wstring& path){return path.substr(path.find_last_of(L"\\/")+1);}
inline wstring stem(const wstring& path){auto s=leaf(path);return s.substr(0,s.find_last_of(L'.'));}
inline wstring parent(const wstring& path){return path.substr(0,path.find_last_of(L"\\/")+1);}
inline bool exists(const wstring& path){return GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES;}
inline bool inspect(Token& token,Media& m) {
    auto r=run(token,{L"-slicer-info",m.path});
    return r.ok() && m.parse(r.data);
}

// One probe process per group. Preserve input positions when one video is
// unreadable so a later clip can never get the wrong source or duration.
inline vector<Media> inspectSources(Token& token,const Args& files,std::function<void(int)> progress={}){
    vector<Media> result(files.size());
    for(size_t i=0;i<files.size();++i)result[i].path=files[i];
    for(size_t start=0;start<files.size() && !token.stopped;){
        Args args{L"-slicer-info"};
        size_t size=engine.size()+64,end=start;
        while(end<files.size() && end-start<64){
            size+=files[end].size()+4;
            if(size>32000 && end>start)break;
            args.push_back(files[end++]);
        }
        size_t pos=start;
        run(token,args,[&](HANDLE pipe){
            char buf[4096];DWORD bytes=0;
            std::string pending;
            while(ReadFile(pipe,buf,sizeof(buf),&bytes,nullptr) && bytes){
                pending.append(buf,bytes);
                size_t nl;
                while((nl=pending.find('\n'))!=std::string::npos){
                    if(pos<end){
                        if(!result[pos].parse(pending.substr(0,nl)))result[pos].duration=0;
                        if(progress)progress(int(pos+1));
                        ++pos;
                    }
                    pending.erase(0,nl+1);
                }
            }
        },{},true);
        // If the helper stopped unexpectedly, isolate the remaining files.
        for(;pos<end && !token.stopped;pos++){
            if(!inspect(token,result[pos]))result[pos].duration=0;
            if(progress)progress(int(pos+1));
        }
        start=end;
    }
    return result;
}
}
