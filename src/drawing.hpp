#pragma once
#include <windows.h>
#include <cstdint>
#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <map>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>

namespace vs {
using namespace Gdiplus;
using std::wstring;
using Col=unsigned;
constexpr Col bg=0x131519,panel=0x1b1e23, tile=0x25292f,hover=0x32373e,edge=0x353a42,
 ink=0xf2f4f7,soft=0xadb5c1,dim=0x929ba8,accent=0x56e9c2,teal=0x203f3a,deep=0x092c24,
 gold=0xffbf65,black=0x090b0e,red=0xff8f86;
inline Color rgb(Col c,int opacity=255){return Color((DWORD(opacity)<<24)|c);}
struct Box{
    int x=0,y=0,w=0,h=0;
    int right()const{return x+w;}
    int bottom()const{return y+h;}
    int cx()const{return x+w/2;}
    int cy()const{return y+h/2;}
    bool contains(int px,int py)const{return px>=x && px<right() && py>=y && py<bottom();}
    Box inset(int n)const{return{x+n,y+n,w-2*n,h-2*n};}
    RectF rect()const{return RectF(float(x),float(y),float(w),float(h));}
};
inline void rounded(GraphicsPath& path,Box b,int r){
    auto p=b.rect();
    float d=(float)std::min({r*2,b.w,b.h});
    if(d<=1){path.AddRectangle(p);return;}
    path.AddArc(p.X,p.Y,d,d,180,90);
    path.AddArc(p.GetRight()-d,p.Y,d,d,270,90);
    path.AddArc(p.GetRight()-d,p.GetBottom()-d,d,d,0,90);
    path.AddArc(p.X,p.GetBottom()-d,d,d,90,90);
    path.CloseFigure();
}
enum Face {Body,Strong,Mono};
enum Align {Left,Center,Right};
struct Fonts{
    std::map<int,std::unique_ptr<Font>> entries;
    Font* get(int size,Face face){
        int key=size*4+face;
        auto& p=entries[key];
        if(!p)p=std::make_unique<Font>(face==Mono?L"Consolas":face==Strong?L"Segoe UI Semibold":L"Segoe UI",float(size),FontStyleRegular,UnitPixel);
        return p.get();
    }
};
enum Icon {None,Folder,Play,Pause,StepBack,StepNext,Sound,Muted,Split,Timer,Download,Undo,Redo,
           Cross,Reset,Start,End,Check,Keyboard,Lightning,Target,ArrowRight,Show,Movie,Trash,Add,Loop,Plus,Minus,UpArrow,DownArrow};
struct Canvas {
    Graphics g;
    Fonts& fonts;
    Canvas(HDC dc,Fonts& fonts,float scale):g(dc),fonts(fonts){
        g.ScaleTransform(scale,scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    }
    void fill(Box b, Col c,int r=0,int alpha=255){
        if(b.w<=0||b.h<=0)return;
        SolidBrush brush(rgb(c,alpha));
        if(!r){
            g.SetSmoothingMode(SmoothingModeNone);
            g.FillRectangle(&brush,b.x,b.y,b.w,b.h);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
        }else{
            GraphicsPath path;rounded(path,b,r);
            g.FillPath(&brush,&path);
        }
    }
    void outline(Box b,Col c,int r=0,float weight=1,bool dashed=false){
        GraphicsPath path;rounded(path,b,r);
        Pen pen(rgb(c),weight);
        if(dashed){float dashes[]={6,6};pen.SetDashPattern(dashes,2);}
        g.DrawPath(&pen,&path);
    }
    void dot(int x,int y,int radius, Col c,int alpha=255){
        SolidBrush brush(rgb(c,alpha));g.FillEllipse(&brush,x-radius,y-radius,radius*2,radius*2);
    }
    void line(float x,float y,float x2,float y2,Col c,float weight=1.5f){
        Pen pen(rgb(c),weight);
        pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
        g.DrawLine(&pen,x,y,x2,y2);
    }
    void shape(std::initializer_list<PointF> points,Col c){
        SolidBrush brush(rgb(c));
        g.FillPolygon(&brush,points.begin(),int(points.size()));
    }
    void txt(Box b,const wstring& s,int size=14, Col color=ink,Face face=Body,Align align=Left){
        if(b.w<=0||b.h<=0||s.empty())return;
        auto font=fonts.get(size,face);
        SolidBrush brush(rgb(color));
        StringFormat fmt(StringFormat::GenericTypographic());
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetAlignment(align==Left?StringAlignmentNear:align==Center?StringAlignmentCenter:StringAlignmentFar);
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(s.c_str(),int(s.size()),font,b.rect(),&fmt,&brush);
    }
    void image(Box b,int w,int h,const uint32_t* data,bool quality=false){
        if(b.w<=0 || b.h<=0)return;
        Bitmap bitmap(w,h,w*4,PixelFormat32bppRGB,(BYTE*)data);
        g.SetInterpolationMode(quality?InterpolationModeBilinear:InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.DrawImage(&bitmap,b.x,b.y,b.w,b.h);
        g.SetPixelOffsetMode(PixelOffsetModeDefault);
    }
    void icon(Icon id,int x,int y,Col c,int size=20){
        if(id==None)return;
        auto st=g.Save();
        g.TranslateTransform(float(x),float(y));
        g.ScaleTransform(size/20.f,size/20.f);
        auto l=[&](float a,float b,float d,float e){line(a,b,d,e,c,1.55f);};
        auto ring=[&](int r){Pen p(rgb(c),1.55f);g.DrawEllipse(&p,-r,-r,r*2,r*2);};
        switch(id){
            case Play:shape({{-5,-8},{8,0},{-5,8}},c);break;
            case Pause:fill({-6,-7,4,14},c,1);fill({2,-7,4,14},c,1);break;
            case StepBack:case StepNext:
                if(id==StepBack)g.ScaleTransform(-1.f,1.f);
                shape({{-6,-6},{3,0},{-6,6}},c);l(6,-6,6,6);break;
            case Folder:l(-8,6,-8,-6);l(-8,-6,-2,-6);l(-2,-6,0,-4);l(0,-4,7,-4);l(7,-4,7,-1);
                l(-8,6,-5,-1);l(-5,-1,9,-1);l(9,-1,6,6);l(6,6,-8,6);break;
            case Sound:case Muted:{
                shape({{-8,-3},{-5,-3},{0,-7},{0,7},{-5,3},{-8,3}},c);
                if(id==Muted){l(4,-3,9,3);l(4,3,9,-3);}
                else{Pen p(rgb(c),1.55f);g.DrawArc(&p,-6,-6,11,12,-40,80);g.DrawArc(&p,-10,-10,19,20,-40,80);}
                break;}
            case Split:l(-8,-6,-4,-6);l(-8,-6,-8,6);l(-8,6,-4,6);
                l(8,-6,4,-6);l(8,-6,8,6);l(8,6,4,6);l(0,-8,0,-5);l(0,-2,0,2);l(0,5,0,8);break;
            case Timer:ring(8);l(0,-5,0,0);l(0,0,4,2);break;
            case Download:l(0,-8,0,3);l(-4,-1,0,3);l(4,-1,0,3);l(-7,4,-7,7);l(-7,7,7,7);l(7,7,7,4);break;
            case Undo:case Redo:{
                if(id==Redo)g.ScaleTransform(-1.f,1.f);
                l(-7,-3,-3,-7);l(-7,-3,-3,1);l(-7,-3,1,-3);
                Pen p(rgb(c),1.55f);g.DrawBezier(&p,1,-3,6,-3,8,0,6,6);break;}
            case Cross:l(-4,-4,4,4);l(-4,4,4,-4);break;
            case Reset:{Pen p(rgb(c),1.55f);g.DrawArc(&p,-7,-7,14,14,-145.f,290.f);l(-6,-8,-6,-3);l(-6,-3,-1,-3);break;}
            case Start:case End:
                if(id==End)g.ScaleTransform(-1.f,1.f);
                l(-6,-7,-6,7);l(-6,-7,-2,-7);l(-6,7,-2,7);l(-1,0,7,0);l(-1,0,2,3);l(-1,0,2,-3);break;
            case Check:l(-6,0,-2,4);l(-2,4,6,-5);break;
            case Keyboard:outline({-9,-6,18,12},c,2,1.4f);
                for(int j=-1;j<=1;j++)for(int i=-2;i<=2;i++)if(j!=1||abs(i)==2)dot(i*3,j*3,1,c);
                l(-3,3,3,3);break;
            case Lightning:shape({{2,-9},{-7,1},{-1,1},{-3,9},{7,-2},{1,-2}},c);break;
            case Target:ring(7);ring(3);l(-9,0,-6,0);l(6,0,9,0);l(0,-9,0,-6);l(0,6,0,9);break;
            case ArrowRight:l(-7,0,6,0);l(1,-5,6,0);l(1,5,6,0);break;
            case UpArrow:case DownArrow:
                if(id==DownArrow)g.ScaleTransform(1.f,-1.f);
                l(0,-6,0,7);l(-5,-1,0,-6);l(5,-1,0,-6);break;
            case Show:l(-6,6,6,-6);l(-2,-6,6,-6);l(6,-6,6,2);break;
            case Movie:outline({-9,-7,18,14},c,3,1.5f);shape({{-2,-4},{4,0},{-2,4}},c);break;
            case Trash:l(-7,-5,7,-5);l(-2,-7,2,-7);l(-5,-5,-4,7);l(5,-5,4,7);l(-4,7,4,7);l(-1,-2,-1,4);l(1,-2,1,4);break;
            case Plus:l(0,-5,0,5);[[fallthrough]];
            case Minus:l(-5,0,5,0);break;
            default:break;
        }
        g.Restore(st);
    }
    void artwork(int x,int y) {
        auto st=g.Save();g.TranslateTransform(float(x),float(y));
        // A small original filmstrip with a lit frame between two cut marks.
        for(int side:{-1,1}){
            auto save=g.Save();g.ScaleTransform(float(side),1);
            fill({80,-40,60,80},0x242b31,7);
            for(int i=0;i<4;i++){
                fill({91+i*12,-35,6,5},0x121519,1);
                fill({91+i*12,30,6,5},0x121519,1);
            }
            fill({88,-25,46,50},0x304046,4);
            shape({{88,14},{106,-5},{117,7},{124,1},{134,10},{134,24},{88,24}},0x212d34);
            g.Restore(save);
        }
        GraphicsPath path;rounded(path,{-79,-50,158,100},8);
        LinearGradientBrush gradient(Point(0,-50),Point(0,48),rgb(0x31566a),rgb(0x9ee2c3));
        g.FillPath(&gradient,&path);
        auto clip=g.Save();g.SetClip(&path);
        dot(28,-16,16,0xffd59b);
        shape({{-80,6},{-42,-25},{-9,3},{8,-8},{51,22},{79,8},{79,50},{-80,50}},0x42777a);
        shape({{-80,24},{-36,1},{-10,14},{43,-8},{80,6},{80,51},{-80,51}},0x235360);
        shape({{-80,18},{-29,31},{24,16},{80,27},{80,51},{-80,51}},0x142f3b);
        g.Restore(clip);
        dot(0,0,22,black,140);icon(Play,1,0,ink,22);
        outline({-80,-51,160,102},accent,8,2);
        for(int dx:{-80,80}){fill({dx-5,-51,10,102},accent,5);fill({dx-1,-9,2,18},deep,1);}
        g.Restore(st);
    }
};
inline void logo(Graphics& g,float size){
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    auto st=g.Save();g.ScaleTransform(size/64,size/64);
    GraphicsPath path;rounded(path,{1,1,62,62},15);
    LinearGradientBrush brush(Point(4,0),Point(60,63),rgb(0x82f5cd),rgb(0x19c8ab));
    g.FillPath(&brush,&path);
    SolidBrush dark(rgb(0x0b2c30));
    PointF a[]={{17,12},{34,21},{25,48},{17,52}},b[]={{39,24},{53,32},{31,45}};
    g.FillPolygon(&dark,a,4);g.FillPolygon(&dark,b,3);g.Restore(st);
}
}
