#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <deque>
#include <string>
#include <sstream>
#include <vector>

namespace vs {
using std::wstring;
using std::vector;
using Ms = int64_t;
using std::clamp;
constexpr int maxClips = 500;

inline wstring padded(int n, int width=2) {
    auto s=std::to_wstring(n);
    return wstring(std::max(0,width-int(s.size())), L'0') + s;
}

inline wstring timecode(Ms t, bool millis=true, bool forceHours=true) {
    t=std::max<Ms>(0,t);
    wstring out;
    if (forceHours || t>=3600000) out=padded(int(t/3600000))+L":";
    out+=padded(t/60000%60)+L":"+padded(t/1000%60);
    if (millis) out+=L"."+padded(t%1000,3);
    return out;
}

inline wstring seconds(Ms ms) {
    return std::to_wstring(ms/1000)+L"."+padded(ms%1000,3);
}
inline wstring micros(int64_t us) {
    return std::to_wstring(us/1000000)+L"."+padded(us%1000000,6);
}

// Seconds, m:ss or h:mm:ss, with up to three fractional digits.
inline Ms parseTime(wstring s) {
    auto first=s.find_first_not_of(L" \t\r\n");
    if(first==wstring::npos)return -1;
    s=s.substr(first,s.find_last_not_of(L" \t\r\n")-first+1);
    if(s.front()==L'.' || s.front()==L',')s=L"0"+s;
    if (s.empty() || s.size()>24) return -1;
    auto pos=s.find_first_of(L".,");
    Ms fraction=0;
    if(pos!=wstring::npos) {
        auto f=s.substr(pos+1);
        if(f.empty() || f.size()>3 || f.find_first_not_of(L"0123456789")!=wstring::npos) return -1;
        fraction=std::stoi(f+wstring(3-f.size(),L'0'));
        s.resize(pos);
    }
    Ms val=0,part=0;
    int fields=0,digits=0;
    for (auto ch:s+L":") {
        if(ch==L':') {
            if(!digits || fields>2 || (fields>0 && part>=60)) return -1;
            val=val*60+part;
            fields++; digits=0; part=0;
        } else if(ch>=L'0' && ch<=L'9' && ++digits<=8) part=part*10+(ch-L'0');
        else return -1;
    }
    return val*1000+fraction;
}

struct Media {
    wstring path,codec,format;
    Ms duration=0;
    int w=0,h=0, vi=-1, ai=-1, audio=0;
    double fps=0, aspect=1;
    bool average=false;
    int rotation=0;
    bool parse(const std::string& line) {
        std::istringstream stream(line);
        int64_t us=0;
        int n,d,a,b;
        std::string c,fmt;
        if (!(stream>>us>>w>>h>>n>>d>>a>>b>>rotation>>vi>>ai>>audio>>c>>fmt)
             || us<1 || us>36000000000000LL || w<=0 || h<=0 || vi<0) return false;
        duration=std::max<Ms>(1,(us+500)/1000);
        codec.assign(c.begin(),c.end());
        format.assign(fmt.begin(),fmt.end());
        stream>>average;
        fps = d>0 ? double(n)/d : 0;
        if (fps<.01 || fps>1000) fps=0;
        aspect=double(w)/h;
        if (a>0 && b>0) aspect*=double(a)/b;
        if (rotation&1) {aspect=1./aspect; std::swap(w,h);}
        aspect=clamp(aspect,.02,50.);
        return true;
    }
    Ms frame() const {return fps ? std::max<Ms>(1,llround(1000/fps)) : 40;}
    Ms step(Ms t,int dir) const {
        double period=fps ? 1000./fps : 40.;
        return clamp<Ms>(llround((std::round(t/period)+dir)*period),0,duration);
    }
    wstring extension(bool precise) const {
        if(precise) return L".mp4";
        if(format.starts_with(L"mov")) {
            auto ext=path.substr(path.find_last_of(L'.')==wstring::npos ? path.size() : path.find_last_of(L'.'));
            return !_wcsicmp(ext.c_str(),L".mov") ? L".mov" : L".mp4";
        }
        if(format.starts_with(L"matroska") && path.size()>5 && !_wcsicmp(path.c_str()+path.size()-5,L".webm"))
            return L".webm";
        return L".mkv";
    }
};

struct Clip {
    Ms start=0, end=0;
    int source=0;
    bool included=true;
    Ms length() const {return end-start;}
    bool operator==(const Clip&) const = default;
};
struct State {
    vector<Clip> clips;
    int active=0;
    bool multicut=false;
    int sourceCount=1;
    bool operator==(const State&) const = default;
};
class Timeline : public State {
    std::deque<State> past, future;
    void restore(std::deque<State>& from,std::deque<State>& to) {
        if(from.empty()) return;
        to.push_back(*this);
        static_cast<State&>(*this)=std::move(from.back());
        from.pop_back();
        head=current().start;
    }
public:
    Ms duration=0,head=0;
    void init(Ms end) {
        duration=end; head=0; active=0; multicut=false;sourceCount=1;clips={{0,end}};
        past.clear();future.clear();
    }
    Clip& current(){return clips.at(active);}
    const Clip& current() const {return clips.at(active);}
    bool canUndo()const{return !past.empty();}
    bool canRedo()const{return !future.empty();}
    void undo(){restore(past,future);}
    void redo(){restore(future,past);}
    void changed(const State& before){
        if(before==static_cast<const State&>(*this))return;
        if(past.size()>=100)past.pop_front();
        past.push_back(before);
        future.clear();
    }
    int clipAtHead()const{
        if(clips.empty())return -1;
        auto inside=[&](const Clip& c){return c.source==current().source && head>c.start && head<c.end;};
        if(inside(current()))return active;
        for(int i=0;i<int(clips.size());i++)if(inside(clips[i]))return i;
        return -1;
    }
    bool canSplit()const{return clips.size()<maxClips && clipAtHead()>=0;}
    bool split(){
        if(clips.size()>=maxClips)return false;
        int index=clipAtHead();
        if(index<0)return false;
        State prev=*this;
        active=index;multicut=true;
        auto tail=current();
        tail.start=head;
        current().end=head;
        active++;
        clips.insert(clips.begin()+active,tail);
        changed(prev);
        return true;
    }
    bool moveActive(int delta){
        int to=active+delta;
        if(to<0 || to>=int(clips.size()))return false;
        State prev=*this;
        std::swap(clips[active],clips[to]);
        active=to;head=current().start;
        changed(prev);return true;
    }
    bool divide(Ms interval,Ms tolerance=0) {
        const auto c=current();
        if(interval<=0 || interval>=c.length())return false;
        Ms tail=c.length()%interval;
        bool merge=tail && tail<=tolerance && interval>4*tolerance;
        int64_t count=(c.length()+interval-1)/interval-merge;
        if(count<2)return false;
        if(count+int64_t(clips.size())-1>maxClips)return false;
        State prev=*this;
        vector<Clip> parts;
        for(Ms i=0;i<count;i++)parts.push_back({c.start+i*interval,i+1==count?c.end:c.start+(i+1)*interval,c.source,c.included});
        clips.erase(clips.begin()+active);
        clips.insert(clips.begin()+active,parts.begin(),parts.end());
        head=c.start;multicut=true;changed(prev);return true;
    }
    void remove(int i) {
        if(clips.size()==1)return;
        State prev=*this;
        clips.erase(clips.begin()+i);
        if(active>i || active==int(clips.size()))active--;
        if(clips.size()==1)current().included=true;
        head=current().start; changed(prev);
    }
    void reset(const vector<Media>& sources={}) {
        State prev=*this;
        active=0;head=0;multicut=sourceCount>1;clips.clear();
        if(sources.empty()){sourceCount=1;clips.push_back({0,duration});}
        else for(int i=0;i<sourceCount;i++)clips.push_back({0,sources.at(i).duration,i});
        changed(prev);
    }
    void append(const vector<Clip>& add,int count){
        State prev=*this;
        active=int(clips.size());
        clips.insert(clips.end(),add.begin(),add.end());
        head=current().start;sourceCount=count;multicut=true;
        changed(prev);
    }
    void include(int index){
        if(clips.size()<2 || index>=int(clips.size()))return;
        State prev=*this;
        if(index<0){
            bool all=selectedCount()==int(clips.size());
            for(auto& c:clips)c.included=!all;
        }else clips[index].included=!clips[index].included;
        changed(prev);
    }
    int nextIncluded(int start) const {
        while(start<int(clips.size()) && !clips[start].included)++start;
        return start;
    }
    int selectedCount() const {
        return int(std::count_if(clips.begin(),clips.end(),[](const Clip& c){return c.included;}));
    }
    vector<Clip> selected() const {
        vector<Clip> result;
        for(auto c:clips)if(c.included)result.push_back(c);
        return result;
    }
    bool mark(bool start, Ms time) {
        if(time<0 || time>duration || (start? time>=current().end : time<=current().start))return false;
        State prev=*this;
        (start ? current().start : current().end)=time;
        head=time;changed(prev);
        return true;
    }
    Ms total() const {Ms sum=0;for(auto c:clips)if(c.included)sum+=c.length();return sum;}
};
}
