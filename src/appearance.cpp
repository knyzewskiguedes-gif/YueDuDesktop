#include "appearance.h"
#include "ui.h"
#include <commdlg.h>
#include <algorithm>
namespace reader {
const std::vector<ThemePreset>& themes(){
    static const std::vector<ThemePreset> list={
        {L"纯净白",RGB(246,246,248),RGB(255,255,255),RGB(29,29,31),RGB(125,125,132),RGB(225,225,231),RGB(0,122,255),RGB(224,237,253)},
        {L"羊皮纸",RGB(242,233,214),RGB(249,243,229),RGB(67,54,39),RGB(136,118,90),RGB(221,208,181),RGB(128,88,44),RGB(233,218,185)},
        {L"静谧夜",RGB(28,28,30),RGB(38,38,41),RGB(235,235,242),RGB(150,150,158),RGB(58,58,63),RGB(10,132,255),RGB(39,58,83)},
        {L"护眼绿",RGB(205,224,202),RGB(222,237,219),RGB(39,61,44),RGB(89,118,92),RGB(177,203,174),RGB(43,103,62),RGB(182,213,180)},
        {L"雾蓝",RGB(218,231,237),RGB(234,243,247),RGB(42,60,72),RGB(100,121,133),RGB(190,211,222),RGB(48,103,137),RGB(192,219,233)},
        {L"淡灰",RGB(226,225,222),RGB(241,240,237),RGB(61,60,57),RGB(117,115,109),RGB(204,202,196),RGB(88,96,92),RGB(208,214,209)},
        {L"自定义",0,0,0,0,0,0,0}
    };return list;
}
ThemePreset resolveTheme(const Settings& s){
    int index=std::clamp(s.theme,0,6);auto t=themes()[index==6?0:index];
    auto mix=[](COLORREF a,COLORREF b,int n){return RGB((GetRValue(a)*(100-n)+GetRValue(b)*n)/100,(GetGValue(a)*(100-n)+GetGValue(b)*n)/100,(GetBValue(a)*(100-n)+GetBValue(b)*n)/100);};
    if(index==6){t.name=L"自定义";t.bg=s.customBackground;t.ink=s.customText;t.panel=mix(t.bg,t.ink,4);t.muted=mix(t.bg,t.ink,65);t.line=mix(t.bg,t.ink,18);t.accent=t.ink;t.selected=mix(t.bg,t.ink,14);}
    if(index<(int)s.accentColors.size()&&s.accentColors[index]!=CLR_INVALID){t.accent=s.accentColors[index];t.selected=mix(t.bg,t.accent,18);}return t;
}
namespace {
struct Dialog {Settings draft;bool accepted=false;HWND owner=nullptr;HFONT font=nullptr,titleFont=nullptr;HBRUSH background=nullptr;COLORREF backgroundColor=CLR_INVALID;int dpi=96;};
int scale(Dialog* d,int x){return MulDiv(x,d->dpi,96);}
void refreshDialog(HWND hwnd,Dialog* d){auto t=resolveTheme(d->draft);ui::windowChrome(hwnd,t.bg,t.bg,t.ink);RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN);}
void chooseColor(HWND hwnd,Dialog* d,int kind){
    static COLORREF custom[16]{};CHOOSECOLORW c{sizeof(c)};c.hwndOwner=hwnd;c.lpCustColors=custom;c.rgbResult=kind==205?resolveTheme(d->draft).accent:kind==201?resolveTheme(d->draft).bg:(d->draft.readerTextColor==CLR_INVALID?resolveTheme(d->draft).ink:d->draft.readerTextColor);c.Flags=CC_RGBINIT|CC_FULLOPEN;
    if(ChooseColorW(&c)){if(kind==205){d->draft.accentColors[d->draft.theme]=c.rgbResult;}else if(kind==202){d->draft.readerTextColor=c.rgbResult;}else {if(d->draft.theme!=6){auto t=resolveTheme(d->draft);d->draft.customBackground=t.bg;d->draft.customText=t.ink;}d->draft.theme=6;if(kind==201)d->draft.customBackground=c.rgbResult;else d->draft.customText=c.rgbResult;}refreshDialog(hwnd,d);}
}
LRESULT CALLBACK dialogProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto d=(Dialog*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if(msg==WM_NCCREATE){d=(Dialog*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)d);}
    if(!d)return DefWindowProcW(hwnd,msg,wp,lp);
    auto unit=[&](int v){return scale(d,v);};
    switch(msg){
    case WM_CREATE:{
        d->dpi=GetDpiForWindow(hwnd);d->font=CreateFontW(-unit(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");d->titleFont=CreateFontW(-unit(22),0,0,0,FW_SEMIBOLD,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
        auto ctrl=[&](const wchar_t* cls,const wchar_t* title,int id,int x,int y,int w,int h,DWORD style){bool button=wcscmp(cls,L"BUTTON")==0;if(button)style=(style&~BS_TYPEMASK)|BS_OWNERDRAW;HWND c=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,title,WS_CHILD|WS_VISIBLE|style,unit(x),unit(y),unit(w),unit(h),hwnd,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(c,WM_SETFONT,(WPARAM)d->font,TRUE);return c;};
        auto title=ctrl(L"STATIC",L"主题与排版",10,26,18,500,30,0);SendMessageW(title,WM_SETFONT,(WPARAM)d->titleFont,TRUE);
        for(int i=0;i<7;++i)ctrl(L"BUTTON",themes()[i].name.c_str(),100+i,26+(i%4)*142,60+(i/4)*100,130,88,BS_OWNERDRAW|WS_TABSTOP);
        ctrl(L"BUTTON",L"背景颜色…",201,26,270,130,34,WS_TABSTOP);ctrl(L"BUTTON",L"文字颜色…",202,168,270,130,34,WS_TABSTOP);
        ctrl(L"BUTTON",L"选择字体…",203,310,270,130,34,WS_TABSTOP);ctrl(L"BUTTON",L"高光颜色…",205,452,270,138,34,WS_TABSTOP);
        const wchar_t* labels[]={L"字号（磅）",L"行距（%）",L"段距（磅）",L"左右留白",L"最大正文宽度",L"字体粗细"};
        int values[]={d->draft.fontSize,d->draft.lineSpacing,d->draft.paragraphSpacing,d->draft.horizontalMargin,d->draft.maxWidth,d->draft.fontWeight};
        for(int i=0;i<6;++i){int x=26+(i%3)*190,y=326+(i/3)*66;ctrl(L"STATIC",labels[i],0,x,y,176,22,0);ctrl(L"EDIT",std::to_wstring(values[i]).c_str(),300+i,x,y+24,170,28,ES_NUMBER|WS_TABSTOP);}
        ctrl(L"BUTTON",L"恢复默认",204,26,510,110,36,WS_TABSTOP);ctrl(L"BUTTON",L"取消",IDCANCEL,360,510,110,36,WS_TABSTOP);ctrl(L"BUTTON",L"应用",IDOK,480,510,110,36,BS_DEFPUSHBUTTON|WS_TABSTOP);refreshDialog(hwnd,d);return 0;
    }
    case WM_ERASEBKGND:{RECT r{};GetClientRect(hwnd,&r);auto brush=CreateSolidBrush(resolveTheme(d->draft).bg);FillRect((HDC)wp,&r,brush);DeleteObject(brush);return 1;}
    case WM_CTLCOLORSTATIC:case WM_CTLCOLOREDIT:{auto t=resolveTheme(d->draft);SetTextColor((HDC)wp,t.ink);SetBkColor((HDC)wp,t.bg);if(!d->background||d->backgroundColor!=t.bg){if(d->background)DeleteObject(d->background);d->background=CreateSolidBrush(t.bg);d->backgroundColor=t.bg;}return (LRESULT)d->background;}
    case WM_DRAWITEM:{auto item=(DRAWITEMSTRUCT*)lp;auto theme=resolveTheme(d->draft);auto background=CreateSolidBrush(theme.bg);FillRect(item->hDC,&item->rcItem,background);DeleteObject(background);RECT r=item->rcItem;InflateRect(&r,-unit(2),-unit(2));auto of=SelectObject(item->hDC,d->font);SetBkMode(item->hDC,TRANSPARENT);
        if(item->CtlID>=100&&item->CtlID<=106){int i=item->CtlID-100;Settings s=d->draft;s.theme=i;auto t=resolveTheme(s);ui::rounded(item->hDC,r,unit(11),t.bg,i==d->draft.theme?theme.accent:theme.line,unit(i==d->draft.theme?2:1));SetTextColor(item->hDC,t.ink);r.top+=unit(10);r.bottom-=unit(25);DrawTextW(item->hDC,L"阅读 · Aa",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);r.top=r.bottom;r.bottom=item->rcItem.bottom-unit(7);auto label=themes()[i].name+(i==d->draft.theme?L" ✓":L"");DrawTextW(item->hDC,label.c_str(),-1,&r,DT_CENTER|DT_SINGLELINE|DT_VCENTER);}
        else{bool primary=item->CtlID==IDOK,pressed=(item->itemState&ODS_SELECTED)!=0;auto fill=primary?theme.accent:theme.panel;auto ink=primary?ui::contrast(fill):theme.ink;if(pressed)fill=ui::mix(fill,ink,10);ui::rounded(item->hDC,r,unit(7),fill,primary?theme.accent:theme.line);SetTextColor(item->hDC,ink);wchar_t label[128]{};GetWindowTextW(item->hwndItem,label,128);DrawTextW(item->hDC,label,-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);if(item->itemState&ODS_FOCUS){InflateRect(&r,-unit(3),-unit(3));DrawFocusRect(item->hDC,&r);}}
        if((item->itemState&ODS_FOCUS)&&item->CtlID>=100&&item->CtlID<=106){RECT focus=item->rcItem;InflateRect(&focus,-unit(7),-unit(7));DrawFocusRect(item->hDC,&focus);}SelectObject(item->hDC,of);return TRUE;}
    case WM_COMMAND:{int id=LOWORD(wp);
        if(id>=100&&id<=106){d->draft.theme=id-100;refreshDialog(hwnd,d);return 0;}
        if(id==201||id==202||id==205){chooseColor(hwnd,d,id);return 0;}
        if(id==203){LOGFONTW f{};f.lfHeight=-MulDiv(d->draft.fontSize,d->dpi,72);f.lfWeight=d->draft.fontWeight;lstrcpynW(f.lfFaceName,d->draft.font.c_str(),LF_FACESIZE);CHOOSEFONTW cf{sizeof(cf)};cf.hwndOwner=hwnd;cf.lpLogFont=&f;cf.Flags=CF_SCREENFONTS|CF_INITTOLOGFONTSTRUCT|CF_LIMITSIZE|CF_EFFECTS;cf.rgbColors=d->draft.readerTextColor==CLR_INVALID?resolveTheme(d->draft).ink:d->draft.readerTextColor;cf.nSizeMin=8;cf.nSizeMax=72;if(ChooseFontW(&cf)){d->draft.font=f.lfFaceName;d->draft.fontSize=cf.iPointSize/10;d->draft.fontWeight=f.lfWeight;d->draft.readerTextColor=cf.rgbColors;SetDlgItemInt(hwnd,305,d->draft.fontWeight,FALSE);SetDlgItemInt(hwnd,300,d->draft.fontSize,FALSE);}return 0;}
        if(id==204){auto previous=d->draft;d->draft=Settings{};d->draft.hoverHide=previous.hoverHide;d->draft.mainBounds=previous.mainBounds;d->draft.readerBounds=previous.readerBounds;d->draft.webdavUrl=previous.webdavUrl;d->draft.webdavUser=previous.webdavUser;int values[]={20,140,7,48,1000,400};for(int i=0;i<6;++i)SetDlgItemInt(hwnd,300+i,values[i],FALSE);refreshDialog(hwnd,d);return 0;}
        if(id==IDOK){int limits[][2]={{8,72},{100,240},{0,40},{12,160},{420,1800},{100,900}};int* fields[]={&d->draft.fontSize,&d->draft.lineSpacing,&d->draft.paragraphSpacing,&d->draft.horizontalMargin,&d->draft.maxWidth,&d->draft.fontWeight};for(int i=0;i<6;++i){BOOL valid=FALSE;UINT v=GetDlgItemInt(hwnd,300+i,&valid,FALSE);if(!valid||v<(UINT)limits[i][0]||v>(UINT)limits[i][1]){std::wstring m=L"参数范围："+std::to_wstring(limits[i][0])+L"～"+std::to_wstring(limits[i][1]);MessageBoxW(hwnd,m.c_str(),L"排版参数",MB_OK);SetFocus(GetDlgItem(hwnd,300+i));return 0;}*fields[i]=(int)v;}d->accepted=true;DestroyWindow(hwnd);return 0;}
        if(id==IDCANCEL){DestroyWindow(hwnd);return 0;}break;
    }
    case WM_CLOSE:DestroyWindow(hwnd);return 0;
    case WM_DESTROY:if(d->font)DeleteObject(d->font);if(d->titleFont)DeleteObject(d->titleFont);if(d->background)DeleteObject(d->background);return 0;
    }return DefWindowProcW(hwnd,msg,wp,lp);
}
}
bool showAppearance(HWND owner,Settings& settings){
    Dialog d;d.draft=settings;d.owner=owner;d.dpi=GetDpiForWindow(owner);WNDCLASSW c{};c.lpfnWndProc=dialogProc;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);c.lpszClassName=L"YueDu.Appearance";RegisterClassW(&c);
    RECT parent{};GetWindowRect(owner,&parent);int w=scale(&d,640),h=scale(&d,610);
    HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_COMPOSITED,c.lpszClassName,L"主题与排版",WS_CAPTION|WS_SYSMENU,(parent.left+parent.right-w)/2,(parent.top+parent.bottom-h)/2,w,h,owner,nullptr,c.hInstance,&d);
    if(!dialog)return false;EnableWindow(owner,FALSE);ShowWindow(dialog,SW_SHOW);MSG msg{};while(IsWindow(dialog)){int r=GetMessageW(&msg,nullptr,0,0);if(r<=0){if(r==0)PostQuitMessage((int)msg.wParam);break;}if(msg.message==WM_KEYDOWN&&(msg.wParam==VK_RETURN||msg.wParam==VK_ESCAPE)){SendMessageW(dialog,WM_COMMAND,msg.wParam==VK_RETURN?IDOK:IDCANCEL,0);continue;}if(!IsDialogMessageW(dialog,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
    EnableWindow(owner,TRUE);SetActiveWindow(owner);if(d.accepted)settings=d.draft;return d.accepted;
}
}
