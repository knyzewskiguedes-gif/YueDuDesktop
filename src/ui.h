#pragma once
#include <windows.h>
#include <algorithm>
#include <initializer_list>
namespace reader::ui {
inline COLORREF mix(COLORREF a,COLORREF b,int percent){return RGB((GetRValue(a)*(100-percent)+GetRValue(b)*percent)/100,(GetGValue(a)*(100-percent)+GetGValue(b)*percent)/100,(GetBValue(a)*(100-percent)+GetBValue(b)*percent)/100);}
inline COLORREF contrast(COLORREF background){return GetRValue(background)*299+GetGValue(background)*587+GetBValue(background)*114>165000?RGB(28,28,30):RGB(255,255,255);}
inline void windowChrome(HWND hwnd,COLORREF background,COLORREF caption,COLORREF text){
    auto library=LoadLibraryW(L"dwmapi.dll");if(!library)return;
    using SetAttribute=HRESULT(WINAPI*)(HWND,DWORD,LPCVOID,DWORD);auto set=(SetAttribute)GetProcAddress(library,"DwmSetWindowAttribute");
    if(set){BOOL dark=GetRValue(background)+GetGValue(background)+GetBValue(background)<384;DWORD corner=2;set(hwnd,20,&dark,sizeof(dark));set(hwnd,33,&corner,sizeof(corner));set(hwnd,35,&caption,sizeof(caption));set(hwnd,36,&text,sizeof(text));}FreeLibrary(library);
}
inline void rounded(HDC dc,RECT r,int radius,COLORREF fill,COLORREF border=CLR_INVALID,int width=1){
    auto brush=CreateSolidBrush(fill);auto pen=border==CLR_INVALID?nullptr:CreatePen(PS_SOLID,width,border);auto oldBrush=SelectObject(dc,brush);auto oldPen=SelectObject(dc,pen?(HGDIOBJ)pen:GetStockObject(NULL_PEN));
    RoundRect(dc,r.left,r.top,r.right,r.bottom,radius*2,radius*2);SelectObject(dc,oldPen);SelectObject(dc,oldBrush);DeleteObject(brush);if(pen)DeleteObject(pen);
}
enum class Icon {Book,Play,Compass,Stack,Rss,Swap,Sliders,Cloud,Up,Down,Plus,List,Eye,More,Trash,Search,Close,Minus,Expand,Maximize,Restore};
inline void iconPaths(HDC dc,Icon kind,RECT rect,COLORREF color){
    auto x=[&](int v)->int{return rect.left+MulDiv(v,rect.right-rect.left,20);};auto y=[&](int v)->int{return rect.top+MulDiv(v,rect.bottom-rect.top,20);};
    LOGBRUSH lb{BS_SOLID,color,0};auto pen=ExtCreatePen(PS_GEOMETRIC|PS_SOLID|PS_ENDCAP_ROUND|PS_JOIN_ROUND,std::max(1,MulDiv(18,rect.right-rect.left,200)),&lb,0,nullptr);auto old=SelectObject(dc,pen);auto ob=SelectObject(dc,GetStockObject(NULL_BRUSH));
    auto line=[&](int a,int b,int c,int d){MoveToEx(dc,x(a),y(b),nullptr);LineTo(dc,x(c),y(d));};
    auto box=[&](int a,int b,int c,int d){RoundRect(dc,x(a),y(b),x(c),y(d),std::max(2,x(2)-x(0)),std::max(2,y(2)-y(0)));};
    auto circle=[&](int a,int b,int c,int d){Ellipse(dc,x(a),y(b),x(c),y(d));};
    switch(kind){
    case Icon::Book:box(2,3,18,17);line(10,3,10,17);line(5,7,7,7);line(13,7,15,7);break;
    case Icon::Play:line(6,3,16,10);line(16,10,6,17);line(6,17,6,3);break;
    case Icon::Compass:circle(2,2,18,18);line(13,6,11,11);line(11,11,6,14);line(6,14,8,9);line(8,9,13,6);break;
    case Icon::Stack:box(3,2,17,6);box(3,8,17,12);box(3,14,17,18);break;
    case Icon::Rss:{int direction=SetArcDirection(dc,AD_CLOCKWISE);circle(2,15,5,18);Arc(dc,x(-6),y(8),x(12),y(26),x(3),y(8),x(12),y(17));Arc(dc,x(-12),y(2),x(18),y(32),x(3),y(2),x(18),y(17));SetArcDirection(dc,direction);break;}
    case Icon::Swap:line(3,6,17,6);line(13,2,17,6);line(17,6,13,10);line(17,14,3,14);line(3,14,7,10);line(3,14,7,18);break;
    case Icon::Sliders:line(3,5,17,5);line(3,10,17,10);line(3,15,17,15);box(6,3,9,7);box(12,8,15,12);box(6,13,9,17);break;
    case Icon::Cloud:{POINT curve[]={{x(5),y(16)},{x(0),y(16)},{x(0),y(8)},{x(5),y(8)},{x(5),y(1)},{x(15),y(0)},{x(16),y(8)},{x(20),y(8)},{x(20),y(16)},{x(15),y(16)}};PolyBezier(dc,curve,10);line(5,16,15,16);break;}
    case Icon::Up:case Icon::Down:{bool up=kind==Icon::Up;line(10,3,10,14);line(10,up?3:14,6,up?7:10);line(10,up?3:14,14,up?7:10);line(3,14,3,18);line(3,18,17,18);line(17,18,17,14);break;}
    case Icon::Plus:line(10,3,10,17);line(3,10,17,10);break;
    case Icon::List:for(int v:{5,10,15}){line(3,v,4,v);line(8,v,17,v);}break;
    case Icon::Eye:Ellipse(dc,x(1),y(5),x(19),y(15));circle(7,7,13,13);break;
    case Icon::More:{auto b=CreateSolidBrush(color);auto previous=SelectObject(dc,b);for(int v:{4,10,16})circle(v-1,9,v+1,11);SelectObject(dc,previous);DeleteObject(b);break;}
    case Icon::Trash:line(3,5,17,5);box(5,5,15,18);line(8,2,12,2);line(8,9,8,14);line(12,9,12,14);break;
    case Icon::Close:line(6,6,14,14);line(14,6,6,14);break;
    case Icon::Minus:line(5,10,15,10);break;
    case Icon::Maximize:box(4,4,16,16);break;
    case Icon::Restore:box(4,7,13,16);line(7,7,7,4);line(7,4,16,4);line(16,4,16,13);line(16,13,13,13);break;
    case Icon::Expand:line(5,13,13,5);line(7,5,14,5);line(14,5,14,12);break;
    case Icon::Search:circle(2,2,13,13);line(12,12,18,18);break;
    }
    SelectObject(dc,ob);SelectObject(dc,old);DeleteObject(pen);
}
inline void icon(HDC dc,Icon kind,RECT rect,COLORREF color){
    int w=rect.right-rect.left,h=rect.bottom-rect.top;if(w<=0||h<=0)return;
    constexpr int scale=4;HDC memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,w*scale,h*scale);auto old=SelectObject(memory,bitmap);
    SetStretchBltMode(memory,COLORONCOLOR);StretchBlt(memory,0,0,w*scale,h*scale,dc,rect.left,rect.top,w,h,SRCCOPY);
    iconPaths(memory,kind,{0,0,w*scale,h*scale},color);
    int mode=SetStretchBltMode(dc,HALFTONE);POINT origin{};SetBrushOrgEx(dc,0,0,&origin);StretchBlt(dc,rect.left,rect.top,w,h,memory,0,0,w*scale,h*scale,SRCCOPY);SetBrushOrgEx(dc,origin.x,origin.y,nullptr);SetStretchBltMode(dc,mode);
    SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);
}

inline void dot(HDC dc,RECT r,COLORREF color){
    int w=r.right-r.left,h=r.bottom-r.top;if(w<=0||h<=0)return;
    HDC memory=CreateCompatibleDC(dc);auto bitmap=CreateCompatibleBitmap(dc,w*4,h*4);auto old=SelectObject(memory,bitmap);
    StretchBlt(memory,0,0,w*4,h*4,dc,r.left,r.top,w,h,SRCCOPY);auto brush=CreateSolidBrush(color);auto ob=SelectObject(memory,brush);auto op=SelectObject(memory,GetStockObject(NULL_PEN));Ellipse(memory,1,1,w*4-1,h*4-1);SelectObject(memory,op);SelectObject(memory,ob);DeleteObject(brush);
    int mode=SetStretchBltMode(dc,HALFTONE);POINT origin{};SetBrushOrgEx(dc,0,0,&origin);StretchBlt(dc,r.left,r.top,w,h,memory,0,0,w*4,h*4,SRCCOPY);SetBrushOrgEx(dc,origin.x,origin.y,nullptr);SetStretchBltMode(dc,mode);SelectObject(memory,old);DeleteObject(bitmap);DeleteDC(memory);
}

}
