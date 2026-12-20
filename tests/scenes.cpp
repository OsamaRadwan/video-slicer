// Two small, original motion fixtures. Write BGRA frames to stdout.
// Compile with a C++20 compiler on Windows. The showcase is optional.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <io.h>
#include <fcntl.h>

namespace {
using Color=uint32_t;
constexpr int W=960,H=540;
Color frame[H][W];
double bound(double x){return std::clamp(x,0.,1.);}
double noise(int i){
    uint32_t a=uint32_t(i)*0x8da6b343u;
    a^=a>>15;a*=0xa24baed5u;a^=a>>13;a*=0x9fb21c65u;a^=a>>16;
    return a/4294967296.;
}
Color mix(Color a,Color b,double x){
    double r=bound(x);
    auto ch=[&](int i){return (uint32_t(((a>>i)&255)*(1-r)+((b>>i)&255)*r+.5)<<i);};
    return ch(0)|ch(8)|ch(16);
}
void set(int x,int y,Color c){
    if(x>=0&&x<W&&y>=0&&y<H)frame[y][x]=c;
}
void balloon(double x0,double y0,double r,Color red,Color sand){
    for(int y=-int(r);y<int(r*1.6);y++){
        double p=y/r,rr=sqrt(std::max(0.,1-(p<0?p*p:pow(p/1.37,1.55))));
        if(p>1.2)rr=p<1.31?.185:p<1.52?.021:.12;
        for(int x=-int(r*rr);x<=int(r*rr);x++){
            double q=x/(r*rr+.01);
            Color c=(int((q+1.)*4.5)%2)?red:sand;
            if(p>1.22)c=0x5b2a3a;
            set(int(x0+x),int(y0+y),mix(c,0x451939,.12+.5*q*q-.29*q));
        }
    }
}
void dunes(double t){
    double sx=684-43*t,sy=201-21*t;
    for(int y=0;y<H;y++){
        auto sky=mix(0x5cc6d5,0xffe6af,y/285.);
        for(int x=0;x<W;x++){
            double q=((x-sx)*(x-sx)+(y-sy)*(y-sy))/2401.;
            frame[y][x]=q<1?0xfff9cc:mix(sky,0xfff4b3,.7/(1.+q*.21));
        }
    }
    balloon(380+78*t,192-48*t,19,0xd86040,0xffe7b8);
    balloon(85+170*t,222-33*t,11,0x437c83,0xf2d499);
    balloon(254+75*t,127-24*t,42,0xda382e,0xffdf97);
    Color light[]={0xffc982,0xffaf60,0xff8848,0xf96336,0xc43e32,0x83293c};
    Color shade[]={0xe69368,0xe07149,0xcc4c3f,0xa2363a,0x64203b,0x411f38};
    for(int i=0;i<6;i++){
        for(int x=0;x<W;x++){
            double z=x+t*(19+10*i*i),u=z/(87.+9*i)+2.63*i;
            double base=266+37*i+sin(u)*(15+7*i)+cos(u*2.22)*(6+i*1.5);
            double slope=cos(u)-sin(u*2.22)*.71;
            int first=std::max(0,int(base));
            for(int y=first;y<H;y++){
                double d=(y-base)/(35+4.*i);
                double side=bound(.44-1.4*slope+.55*d+.05*sin(d*2));
                auto color=mix(shade[i],light[i],side);
                color=mix(color,shade[i],.22*bound(d));
                if(y==first)color=mix(color,0xffcb81,.36);
                frame[y][x]=color;
            }
        }
    }
}
void skyline(double t){
    int line=355;
    double mx=302+120*t,my=125-50*t;
    for(int y=0;y<line;y++){
        auto sky=mix(0x0a1035,0x5d4a98,pow(double(y)/line,1.05));
        sky=mix(sky,0xfa857e,pow(double(y)/line,3.2));
        for(int x=0;x<W;x++){
            double d=((x-mx)*(x-mx)+(y-my)*(y-my))/1225.;
            auto color=d<1?0xffedc9:mix(sky,0xe289aa,.48/(1+.34*d));
            double star=noise(x+W*y);
            if(y<170 && star>.99945)color=mix(color,0xfff1da,.5+.38*sin(star*191912+t*8));
            frame[y][x]=color;
        }
    }
    for(int k=0;k<3;k++){
        Color tint[]={0x58487e,0x342e5d,0x141f42};
        int x=int(-10-t*(6+k*44));
        for(int i=0;x<W;i++){
            int seed=i*53+k*107;
            int h=int(42+noise(seed+5)*(89-13*k)+75*pow(sin(i*.26+1.6*k),8));
            if(i==19 && k==1)h=279;
            int w=13+int(noise(seed+1)*29),roof=line-h;
            for(int xx=0;xx<w;xx++){
                int top=roof+int(xx>w*.82 || xx<w*.1)*8;
                for(int y=top;y<line;y++){
                    bool win=k && (xx%6)<2 && (y%8)<3 && y>roof+12 && xx>2 && xx<w-4;
                    Color c=xx<w/4?mix(tint[k],0x17143c,.35):tint[k];
                    if(win && noise(seed*371+(xx/6)*32+y/8)>.55)
                        c=mix(c,noise(xx+seed)>.6?0xffb478:0x84dce7,.78);
                    set(x+xx,y,c);
                }
            }
            if(k && i%5==1){
                for(int y=roof-19;y<roof;y++)set(x+w/2,y,tint[k]);
                set(x+w/2,roof-19,0xff726e);
            }
            x+=w+int(noise(seed+3)*5);
        }
    }
    for(int y=line;y<H;y++){
        double q=(y-line)/double(H-line);
        for(int x=0;x<W;x++){
            double phase=sin(x*.052+y*8+t*24)+sin(y*12+x*.027-t*9);
            int ref=std::clamp(line-1-int((y-line)*1.3+phase*13),0,line-1);
            int at=std::clamp(x+int((3+q*11)*phase),0,W-1);
            Color c=mix(frame[ref][at],0x101b48,.25+.47*q);
            double gleam=bound(1.-std::abs(x-mx+phase*28)/(19+q*120))*bound(phase-.72);
            frame[y][x]=mix(c,0xffb090,gleam*.63);
        }
    }
    for(int i=0;i<3;i++){
        int x=284*i+int(t*(115+i*26)),y=386+i*42;
        for(int k=0;k<11;k++)for(int j=k;j<72-k;j++)set(x+j,y+k,0x0b1635);
        for(int k=0;k<44;k++)for(int j=0;j<=k*.72;j++)set(x+34-j,y-3-44+k,0xf6ccab);
        for(int k=0;k<39;k++)for(int j=0;j<=k*.60;j++)set(x+37+j,y-3-39+k,0xd99887);
    }
}
}
int main(int argc,char** argv){
    _setmode(_fileno(stdout),_O_BINARY);
    bool city=argc>1 && std::atoi(argv[1])==1;
    int frames=(city?24:30)*6;
    for(int i=0;i<frames;i++){
        (city?skyline:dunes)(double(i)/(frames-1));
        if(fwrite(frame,1,sizeof(frame),stdout)!=sizeof(frame))return 1;
    }
}
