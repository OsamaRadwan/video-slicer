// Optional moving test scene for the editor screenshot.
// Emits 12 seconds of 960x540 BGRA at 24 fps. No input media needed.
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace {
constexpr int W=960,H=540,horizon=356;
using Pixel=uint32_t;
Pixel frame[H][W];
double limit(double x){return std::clamp(x,0.,1.);}
Pixel mix(Pixel a,Pixel b,double t){
    t=limit(t);
    auto ch=[&](int s){return int(((a>>s)&255)*(1-t)+((b>>s)&255)*t+.5)<<s;};
    return ch(0)|ch(8)|ch(16);
}
double rand1(int i){
    uint32_t a=uint32_t(i)*0x8da6b343u;
    a^=a>>16;a*=0x45d9f3bu;a^=a>>16;
    return (a&0xffffff)/16777215.;
}
double noise(double x){
    int k=int(floor(x));double t=x-k;
    return (1-t)*rand1(k)+t*rand1(k+1);
}
double rough(double x,int layers=8){
    double v=0,a=1;
    for(int i=0;i<layers;i++){v+=a*(noise(x)-.5);a*=.53;x=x*2.08+18;}
    return v;
}
void set(int x,int y,Pixel c){
    if(x>=0 && x<W && y>=0 && y<H)frame[y][x]=c;
}
void fir(int x,int y,int h,Pixel c){
    for(int j=0;j<h;++j){
        int radius=int((.4+.6*rand1(x*303+j/2))*j*.19);
        int offset=int(rand1(x*900+j/3)*4-2);
        for(int k=-radius;k<=radius;k++)set(x+k+offset,y-h+j+int(abs(k)*.4),c);
    }
}
void render(double u){
    double sx=650-215*u, sy=244-102*u, radius=42;
    for(int y=0;y<horizon;++y){
        double p=y/double(horizon), sunset=limit(u*1.25);
        Pixel sky=mix(mix(0x1b214f,0x306692,sunset),mix(0xef6977,0xffb68a,sunset),pow(p,.9));
        sky=mix(sky,0xffda95,p*p*.9);
        for(int x=0;x<W;x++){
            double r2=((x-sx)*(x-sx)+(y-sy)*(y-sy))/(radius*radius);
            Pixel c=mix(sky,0xffc07a,.93/(1+r2*.18));
            if(r2<1)c=mix(0xfff9ce,0xffd496,limit(.5+(y-sy)/(2*radius)));
            if(y<155){
                double r=rand1(x+W*y);
                if(r>.99955)c=mix(c,0xfffadd,(1-u)*.75);
            }
            frame[y][x]=c;
        }
    }
    // Receding mountain ridges and a ribbon of distant forest.
    Pixel colors[]={0xae6572,0x825774,0x544971,0x313d5a,0x172e49,0x122438};
    for(int i=0;i<6;i++){
        for(int x=0;x<W;x++){
            double xx=x+u*(12+i*i*9),d=abs((x-490.)/490);
            double z=rough(xx/(280-i*22.)+i*13.71);
            double hh=(92-14*i)+z*(159-16*i)+(90-i*2)*d;
            if(i>=4)hh=(hh-40)*(.7+.3*d)+22+rand1(int(xx))*4;
            int y0=std::clamp(int(horizon-hh),0,horizon-1);
            for(int y=y0;y<horizon;y++){
                double fog=limit(1.-(horizon-y)/120.);
                double shine=limit(1.-abs(sx-x)/380.)*.23;
                frame[y][x]=mix(colors[i],0xffaf83,(fog*fog*.66+shine)*(1-i*.135));
            }
        }
    }
    for(int y=horizon;y<H;y++){
        double f=(y-horizon)/double(H-horizon),xx=sin(y*45.+u*17.);
        int source=std::clamp(horizon-1-int((y-horizon)*1.17+(rand1(y)*2-1)*22*f),0,horizon-1);
        for(int x=0;x<W;x++){
            int offset=int((12+f*18)*sin(x*.056+y*16+u*7)+xx*16);
            Pixel reflected=frame[source][std::clamp(x+offset,0,W-1)];
            Pixel water=mix(reflected,0x183754,.25+.4*f);
            double light=limit(1.-abs(x-sx+xx*35)/(26+112*f));
            double ribbon=limit(.74+sin(y*17.1+u*21)+.55*sin(x*.048+y*.4))*light*light;
            frame[y][x]=mix(water,0xffcb87,ribbon);
        }
    }
    for(int i=0;i<15;i++){
        double bx=164+u*560-i*17,by=136-u*48+sin(i*.9)*12+abs(i-4)*4;
        int r=4+int(rand1(i)*5);
        for(int k=-r;k<=r;k++){
            int x=int(bx+k),y=int(by+sin(u*63+i*.8)*abs(k)*.53-k*k*.046);
            set(x,y,0x1b2137);if(abs(k)<r*.78)set(x,y+1,0x1b2137);
        }
    }
    for(int j=0;j<2;j++){
        Pixel dark=j?0x091527:0x0c2034;
        for(int x=0;x<W;x++){
            int xx=x+int((170+165*j)*u);
            double coast=495+70*j-std::max(0.,abs(x-510.)-230)*.42+40*rough(xx/110.+j*31.7);
            int y0=int(coast);
            for(int y=y0;y<H;y++)set(x,y,dark);
            if(rand1(xx*15)>.9 && (x<200 || x>800)){
                int h=int((.16+rand1(xx)*.88)*(15+std::max(0,abs(x-500)-299)*(.61+j*.53)));
                fir(x,y0+7,h,dark);
            }
        }
    }
}
}
int main(){
    _setmode(_fileno(stdout),_O_BINARY);
    for(int i=0;i<288;i++){
        render(i/287.);
        if(fwrite(frame,1,sizeof(frame),stdout)!=sizeof(frame))return 1;
    }
}
