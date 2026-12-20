#include "drawing.hpp"
#include <cstdio>
#include <cstdint>

#pragma pack(push,2)
struct Dir { WORD reserved,type,count; };
struct Entry{BYTE width,height,palette,reserved;WORD planes,bits; DWORD bytes,offset;};
#pragma pack(pop)
int main(){
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token;
    if(Gdiplus::GdiplusStartup(&token,&input,nullptr)!=Gdiplus::Ok)return 1;
    const int sizes[]={16,20,24,32,40,48,64,128,256};
    Dir header{0,1,WORD(std::size(sizes))};
    FILE* f=fopen(".build/app.ico","wb");
    if(!f)return 1;
    fwrite(&header,sizeof(header),1,f);
    DWORD offset=sizeof(header)+sizeof(Entry)*header.count;
    CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
    std::vector<std::vector<BYTE>> images;
    for(int s:sizes){
        std::vector<uint32_t> pixels(s*s);
        Gdiplus::Bitmap bitmap(s,s,s*4,PixelFormat32bppARGB,(BYTE*)pixels.data());
        {Gdiplus::Graphics g(&bitmap);vs::logo(g,float(s));}
        IStream* stream=nullptr;
        if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)) || bitmap.Save(stream,&png,nullptr)!=Gdiplus::Ok)return 1;
        STATSTG stat{};
        stream->Stat(&stat,STATFLAG_NONAME);
        auto bytes=stat.cbSize.LowPart;
        stream->Seek({},STREAM_SEEK_SET,nullptr);
        auto& data=images.emplace_back(bytes);
        ULONG n=0;
        if(FAILED(stream->Read(data.data(),bytes,&n)) || n!=bytes)return 1;
        stream->Release();
        Entry e{BYTE(s),BYTE(s),0,0,1,32,bytes,offset};
        offset+=bytes;fwrite(&e,sizeof(e),1,f);
    }
    for(auto& image:images)fwrite(image.data(),1,image.size(),f);
    int rc=fclose(f);
    Gdiplus::GdiplusShutdown(token);
    return rc;
}
