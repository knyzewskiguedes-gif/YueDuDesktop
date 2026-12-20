#define wWinMain UnusedReaderEntry
#include "../src/main.cpp"
#undef wWinMain
#include <iostream>
#include <shlobj.h>
#include "../third_party/json.hpp"
static void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
static bool shown(HWND child){return (GetWindowLongPtrW(child,GWL_STYLE)&WS_VISIBLE)!=0;}
static State readSavedLibrary(){std::vector<std::wstring> notices;return loadLibrary(statePath.parent_path(),notices);}
static CHARFORMAT2W characterStyle(long position){CHARRANGE saved{},range{position,position+1};SendMessageW(editor,EM_EXGETSEL,0,(LPARAM)&saved);SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&range);CHARFORMAT2W format{};format.cbSize=sizeof(format);SendMessageW(editor,EM_GETCHARFORMAT,SCF_SELECTION,(LPARAM)&format);SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&saved);return format;}
static void checkChapterTypography(long title,long body){auto heading=characterStyle(title),paragraph=characterStyle(body);if(!(heading.yHeight>paragraph.yHeight&&(heading.dwEffects&CFE_BOLD)&&heading.wWeight>=FW_BOLD))std::cerr<<"Typography title="<<title<<" body="<<body<<" heading="<<heading.yHeight<<","<<heading.wWeight<<","<<heading.dwEffects<<" paragraph="<<paragraph.yHeight<<","<<paragraph.wWeight<<","<<paragraph.dwEffects<<"\n";check(heading.yHeight>paragraph.yHeight&&(heading.dwEffects&CFE_BOLD)&&heading.wWeight>=FW_BOLD,"Chapter title is larger and bold");check(paragraph.yHeight==state.settings.fontSize*20&&!(paragraph.dwEffects&CFE_BOLD)&&paragraph.wWeight==FW_NORMAL,"Body keeps the configured regular font");}
static WNDPROC testedEditorProc{};
static int fullReaderPaints=0,dragPaints=0,nativeMovePaints=0,nativeMoveFlags=0;
static int navigationVisibilityChanges=0,emptyListShows=0,frameChanges=0,earlyParentPaints=0;
static LRESULT CALLBACK observeTransitions(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(id==3&&msg==WM_PAINT&&movingNativeWindow())++nativeMovePaints;
    if(id==3&&msg==WM_PAINT&&readerPointer.active&&readerPointer.blank&&readerPointer.moved)++dragPaints;
    if(id==1&&msg==WM_SHOWWINDOW)++navigationVisibilityChanges;
    if(id==2&&msg==WM_SHOWWINDOW&&wp&&page==Page::Feed&&articles.empty())++emptyListShows;
    if(id==3&&msg==WM_WINDOWPOSCHANGED&&(((WINDOWPOS*)lp)->flags&SWP_FRAMECHANGED))++frameChanges;
    if(id==3&&msg==WM_PAINT&&frameUpdateDepth>0)++earlyParentPaints;
    auto result=DefSubclassProc(hwnd,msg,wp,lp);
    if(id==3&&msg==WM_WINDOWPOSCHANGING&&movingNativeWindow()&&(((WINDOWPOS*)lp)->flags&SWP_NOREDRAW))++nativeMoveFlags;
    return result;
}
static LRESULT CALLBACK observeReaderPaint(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_PAINT&&!readingMenu){
        RECT dirty{},client{};GetUpdateRect(hwnd,&dirty,FALSE);GetClientRect(hwnd,&client);
        if(EqualRect(&dirty,&client))++fullReaderPaints;
    }
    return CallWindowProcW(testedEditorProc,hwnd,msg,wp,lp);
}
static void pump(){MSG m{};while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)){if(m.message!=WM_QUIT){TranslateMessage(&m);DispatchMessageW(&m);}}}
static std::vector<DWORD> readerPixels(bool native){
    RECT r{};GetClientRect(editor,&r);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth=r.right;info.bmiHeader.biHeight=-r.bottom;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;
    void* bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);HBITMAP bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto old=SelectObject(dc,bitmap);
    FillRect(dc,&r,bgBrush);
    if(native)CallWindowProcW(originalEditorProc,editor,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    else SendMessageW(editor,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    GdiFlush();std::vector<DWORD> result((DWORD*)bits,(DWORD*)bits+r.right*r.bottom);
    {
        BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+(DWORD)result.size()*4;
        std::ofstream out(native?"build/menu-boundary-native.bmp":"build/menu-boundary-fixed.bmp",std::ios::binary);out.write((char*)&file,sizeof(file));out.write((char*)&info.bmiHeader,sizeof(info.bmiHeader));out.write((char*)result.data(),result.size()*4);
    }
    SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);return result;
}
static std::vector<DWORD> readerFooter(){
    RECT r{};GetClientRect(window,&r);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=r.right;info.bmiHeader.biHeight=-r.bottom;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;void* bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto old=SelectObject(dc,bitmap);paintScene(dc);GdiFlush();std::vector<DWORD> pixels((DWORD*)bits+(r.bottom-px(22))*r.right,(DWORD*)bits+r.bottom*r.right);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);return pixels;
}
static void saveWindowFrame(HWND target,const char* filename){
    RECT r{};GetClientRect(target,&r);BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=r.right;info.bmiHeader.biHeight=-r.bottom;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;void* bits=nullptr;HDC dc=CreateCompatibleDC(nullptr);auto bitmap=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);auto old=SelectObject(dc,bitmap);SendMessageW(target,WM_ERASEBKGND,(WPARAM)dc,0);SendMessageW(target,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    for(auto child=GetWindow(target,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))if(IsWindowVisible(child)){RECT bounds{};GetWindowRect(child,&bounds);MapWindowPoints(nullptr,target,(POINT*)&bounds,2);int saved=SaveDC(dc);SetViewportOrgEx(dc,bounds.left,bounds.top,nullptr);IntersectClipRect(dc,0,0,bounds.right-bounds.left,bounds.bottom-bounds.top);SendMessageW(child,WM_PRINT,(WPARAM)dc,PRF_CLIENT|PRF_NONCLIENT|PRF_ERASEBKGND|PRF_CHILDREN);RestoreDC(dc,saved);}
    GdiFlush();BITMAPFILEHEADER file{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(BITMAPINFOHEADER);file.bfSize=file.bfOffBits+r.right*r.bottom*4;std::ofstream out(filename,std::ios::binary);out.write((char*)&file,sizeof(file));out.write((char*)&info.bmiHeader,sizeof(info.bmiHeader));out.write((char*)bits,r.right*r.bottom*4);SelectObject(dc,old);DeleteObject(bitmap);DeleteDC(dc);
}
static void saveReaderFrame(){saveWindowFrame(window,"build/reader-menu-frame.bmp");}
static int popupTestAction=0;static std::string popupSuffix;static bool popupCaptured=false;
static VOID CALLBACK exercisePopup(HWND hwnd,UINT,UINT_PTR id,DWORD){
    KillTimer(hwnd,id);saveWindowFrame(hwnd,("build/ui-reading-more"+popupSuffix+".bmp").c_str());popupCaptured=true;
    if(popupTestAction==1){SendMessageW(hwnd,WM_MOUSEMOVE,0,MAKELPARAM(20,20));SendMessageW(hwnd,WM_KEYDOWN,VK_DOWN,0);SendMessageW(hwnd,WM_KEYDOWN,VK_RIGHT,0);saveWindowFrame(hwnd,("build/ui-reading-submenu"+popupSuffix+".bmp").c_str());SendMessageW(hwnd,WM_KEYDOWN,VK_RETURN,0);}
    else if(popupTestAction==2)SendMessageW(hwnd,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(-20,-20));
    else SendMessageW(hwnd,WM_KEYDOWN,VK_ESCAPE,0);
}
static LRESULT CALLBACK observePopup(int code,WPARAM wp,LPARAM lp){if(code==HCBT_ACTIVATE){wchar_t name[80]{};GetClassNameW((HWND)wp,name,80);if(wcscmp(name,L"YueDu.ReadingPopup")==0)SetTimer((HWND)wp,902,20,exercisePopup);}return CallNextHookEx(nullptr,code,wp,lp);}
static bool appearanceCaptured=false,appearanceAccept=false;
static VOID CALLBACK captureAppearance(HWND hwnd,UINT,UINT_PTR id,DWORD){
    KillTimer(hwnd,id);SendMessageW(hwnd,WM_COMMAND,100,0);RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);saveWindowFrame(hwnd,"build/ui-appearance-light.bmp");SendMessageW(hwnd,WM_COMMAND,102,0);RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_ALLCHILDREN|RDW_UPDATENOW);saveWindowFrame(hwnd,"build/ui-appearance-dark.bmp");appearanceCaptured=true;PostMessageW(hwnd,WM_KEYDOWN,appearanceAccept?VK_RETURN:VK_ESCAPE,0);
}
static LRESULT CALLBACK observeAppearance(int code,WPARAM wp,LPARAM lp){if(code==HCBT_ACTIVATE){wchar_t name[80]{};GetClassNameW((HWND)wp,name,80);if(wcscmp(name,L"YueDu.Appearance")==0)SetTimer((HWND)wp,901,20,captureAppearance);}return CallNextHookEx(nullptr,code,wp,lp);}
static void checkWholeLineRendering(HWND host){
    bool reproduced=false;COLORREF bg=palette().bg;
    DWORD rgb=(GetRValue(bg)<<16)|(GetGValue(bg)<<8)|GetBValue(bg);
    for(int size : {12,19,20,24,31}){
        state.settings.fontSize=size;applyReadingStyle();
        bool covered=false;
        for(int height=430;height<510&&!covered;++height){
            SetWindowPos(host,nullptr,0,0,646,height,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);jump(350);toggleReadingMenu();toggleReadingMenu();
            RECT format{},client{};SendMessageW(editor,EM_GETRECT,0,(LPARAM)&format);GetClientRect(editor,&client);RECT complete=completeReaderLines(editor);
            if(complete.bottom>=format.bottom)continue;
            auto before=readerPixels(true);bool nativeFragment=false;
            for(int y=complete.bottom;y<format.bottom;++y)for(int x=format.left;x<format.right;++x)
                if((before[y*client.right+x]&0xffffff)!=rgb)nativeFragment=true;
            if(!nativeFragment)continue;
            reproduced=covered=true;auto after=readerPixels(false);bool hasText=false;
            for(int y=0;y<client.bottom;++y)for(int x=0;x<client.right;++x){
                bool ink=(after[y*client.right+x]&0xffffff)!=rgb;
                if(y>=complete.bottom)check(!ink,"Rendered bottom band contains no truncated glyph pixels");
                else hasText|=ink;
            }
            check(hasText,"Complete lines remain rendered");
            long anchor=visiblePosition();SendMessageW(editor,WM_VSCROLL,SB_LINEDOWN,0);
            check(visiblePosition()>anchor,"Scrolling still reaches the text excluded at the bottom edge");toggleReadingMenu();toggleReadingMenu();
        }
        check(covered,"Reproduce native partial bottom glyphs for each font size");
    }
    check(reproduced,"Pixel test reproduces the reported native bottom-line clipping");
    SetWindowPos(host,nullptr,0,0,1280,860,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);jump(350);
}
int main(int argc,char** argv){
    HWND host{};HMODULE rich{};
    try{
        auto resourceInstance=GetModuleHandleW(nullptr);check(FindResourceW(resourceInstance,MAKEINTRESOURCEW(101),RT_GROUP_ICON)!=nullptr,"Executable embeds the Legado icon group");
        for(int size:{16,24,32,48,64,128,256}){auto icon=(HICON)LoadImageW(resourceInstance,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,0);check(icon!=nullptr,"Legado icon loads at every Windows size");ICONINFO info{};check(GetIconInfo(icon,&info)!=0,"Legado icon has valid bitmaps");BITMAP bitmap{};GetObjectW(info.hbmColor,sizeof(bitmap),&bitmap);check(bitmap.bmWidth==size&&bitmap.bmHeight==size,"Legado icon dimensions match requested size");DeleteObject(info.hbmColor);DeleteObject(info.hbmMask);DestroyIcon(icon);}
        CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);rich=LoadLibraryW(L"Msftedit.dll");check(rich!=nullptr,"Load Rich Edit");
        auto dir=fs::temp_directory_path()/(L"yuedu-window-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(dir);statePath=dir/L"state.json";
        auto path=dir/L"test.txt";std::wstring body=L"第一章 开始\r";for(int i=0;i<100;++i)body+=L"用于检查目录定位和阅读进度的测试内容。\r";body+=L"第二章 继续\r";for(int i=0;i<100;++i)body+=L"第二章正文。\r";{std::ofstream out(path,std::ios::binary);out<<utf8(body);}Book b;b.path=path.wstring();b.title=L"Window fixture";state.books={b};
        WNDCLASSW c{};c.lpfnWndProc=procedure;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.lpszClassName=L"YueDu.WindowTests";check(RegisterClassW(&c)!=0,"Register test window");
        host=CreateWindowExW(WS_EX_COMPOSITED,c.lpszClassName,L"Private reader integration test",WS_OVERLAPPEDWINDOW|WS_CLIPCHILDREN,-30000,-30000,1280,860,nullptr,nullptr,c.hInstance,nullptr);check(host!=nullptr,"Create reader window");layout();ShowWindow(host,SW_SHOWNOACTIVATE);pump();
        check(page==Page::Shelf&&shown(GetDlgItem(host,Library)),"Shelf navigation is visible");
        check(GetWindowLongPtrW(host,GWL_EXSTYLE)&WS_EX_COMPOSITED,"Window buffers the full child control tree");
        {
            auto original=state;state.books[0].title=L"河边的旧书店";state.books[0].length=40000;state.books[0].position=12600;state.books[0].opened=now();
            Book visual=state.books[0];visual.title=L"赛博英雄传";visual.path=(dir/L"preview.online").wstring();visual.onlineChapters={{L"第一章",L"https://example.org/1"},{L"第二章",L"https://example.org/2"}};visual.chapterIndex=1;visual.bookmarks={{L"第一章",0}};state.books.push_back(visual);visual.title=L"示例文档";visual.path=(dir/L"preview.pdf").wstring();visual.onlineChapters.clear();visual.chapterIndex=0;visual.position=4000;state.books.push_back(visual);
            state.settings.theme=0;applyReadingStyle();populateList();layout();saveWindowFrame(host,"build/ui-shelf-light.bmp");
            auto nav=GetDlgItem(host,Online);auto focus=GetFocus();SendMessageW(nav,WM_MOUSEMOVE,0,MAKELPARAM(10,10));check(hotButton==nav&&GetFocus()==focus,"Button hover feedback does not move keyboard focus");SendMessageW(nav,WM_MOUSELEAVE,0,0);check(hotButton==nullptr,"Hover feedback clears when pointer leaves");
            state.settings.theme=2;applyReadingStyle();layout();saveWindowFrame(host,"build/ui-shelf-dark.bmp");
            {int originalDpi=dpi;dpi=144;refreshFonts();applyReadingStyle();SetWindowPos(host,nullptr,0,0,px(1040),px(680),SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);populateList();layout();saveWindowFrame(host,"build/ui-shelf-150dpi.bmp");RECT parent{},control{},overlap{};GetClientRect(host,&parent);GetWindowRect(GetDlgItem(host,Import),&control);MapWindowPoints(nullptr,host,(POINT*)&control,2);check(control.left>=px(244)&&control.right<=parent.right,"Toolbar action fits at 150 percent DPI and minimum width");GetWindowRect(GetDlgItem(host,Theme),&control);MapWindowPoints(nullptr,host,(POINT*)&control,2);RECT navigation{};GetWindowRect(GetDlgItem(host,Replacements),&navigation);MapWindowPoints(nullptr,host,(POINT*)&navigation,2);check(!IntersectRect(&overlap,&control,&navigation),"Sidebar settings and management groups never overlap at minimum height");dpi=originalDpi;refreshFonts();applyReadingStyle();SetWindowPos(host,nullptr,0,0,1280,860,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);populateList();layout();}
            state.settings.theme=0;state.sources={{L"笔趣阁42",L"https://biquge42.com/",L"小说",true,""},{L"起点中文网",L"https://www.qidian.com/",L"正版",false,""},{L"本地书源",L"https://example.org/",L"未分组",true,""}};page=Page::Sources;applyReadingStyle();populateList();layout();saveWindowFrame(host,"build/ui-sources-light.bmp");
            page=Page::Search;populateList();layout();saveWindowFrame(host,"build/ui-search-empty.bmp");state=original;page=Page::Shelf;applyReadingStyle();populateList();layout();
            auto hook=SetWindowsHookExW(WH_CBT,observeAppearance,nullptr,GetCurrentThreadId());check(hook!=nullptr,"Install private appearance dialog observer");Settings appearance=state.settings;appearance.theme=0;appearanceAccept=false;check(!showAppearance(host,appearance)&&appearanceCaptured&&appearance.theme==0&&IsWindowEnabled(host),"Escape cancels the styled appearance dialog without changing saved settings");appearanceAccept=true;check(showAppearance(host,appearance)&&appearance.theme==2&&IsWindowEnabled(host),"Enter applies the styled dialog and restores the owner");UnhookWindowsHookEx(hook);
        }
        SetWindowSubclass(host,observeTransitions,3,0);SetWindowSubclass(list,observeTransitions,2,0);
        for(int id:{Library,Continue,Online,Sources,Rss,Replacements,Theme,Sync,Backup,Restore})SetWindowSubclass(GetDlgItem(host,id),observeTransitions,1,0);
        SetFocus(GetDlgItem(host,Library));
        for(int cycle=0;cycle<4;++cycle)for(auto p:{Page::Sources,Page::Feed,Page::Search,Page::Replacements,Page::Shelf}){
            setPage(p);
            check(!frameUpdateDepth&&!frameRedrawSuspended&&shown(host),"Page commit restores redraw and visibility");
            check(!GetUpdateRect(host,nullptr,FALSE),"Page commit completes the parent paint before returning");
            for(auto child:buttons)if(shown(child))check(!GetUpdateRect(child,nullptr,FALSE),"Page commit completes visible button paints");
            check(GetFocus()==GetDlgItem(host,Library),"Unchanged navigation retains keyboard focus");
        }
        check(navigationVisibilityChanges==0,"Page switching never hides and re-shows persistent navigation");
        check(emptyListShows==0,"Empty feed list is never exposed as an intermediate white rectangle");
        check(frameChanges==0,"Non-reading page switches do not rebuild the window frame");
        check(earlyParentPaints==0,"Parent paints only after the page update is complete");
        {
            for(auto target:{Page::Shelf,Page::Sources,Page::Feed,Page::Search,Page::Replacements}){
                setPage(target);RECT start{};GetWindowRect(host,&start);auto focus=GetFocus();auto saved=readBytes(statePath.parent_path()/L"library"/L"settings.json");nativeMovePaints=0;nativeMoveFlags=0;
                SendMessageW(host,WM_ENTERSIZEMOVE,0,0);RECT next=start;SendMessageW(host,WM_MOVING,WMSZ_LEFT,(LPARAM)&next);
                for(int step=1;step<=30;++step){SetWindowPos(host,nullptr,start.left+step,start.top+step/2,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);SendMessageW(host,WM_TIMER,1,0);pump();}
                check(nativeMoveFlags==30&&nativeMovePaints==0,"Main pages reuse the native window surface throughout a caption drag");check(GetFocus()==focus&&shown(host),"Caption movement preserves focus and visibility");
                check(readBytes(statePath.parent_path()/L"library"/L"settings.json")==saved,"Caption movement defers disk persistence until release");
                layout();check(moveLayoutPending,"Layout requests wait until caption movement finishes");SendMessageW(host,WM_EXITSIZEMOVE,0,0);pump();check(!nativeMoveSize&&!nativeMoving&&!moveLayoutPending,"Release restores normal layout and painting");
                RECT end{};GetWindowRect(host,&end);auto stored=readSavedLibrary().settings.mainBounds;check(end.left==start.left+30&&end.top==start.top+15&&stored.x==end.left&&stored.y==end.top,"Caption release stores the final main-window position");
                RECT resize=end;SendMessageW(host,WM_ENTERSIZEMOVE,0,0);SendMessageW(host,WM_SIZING,WMSZ_RIGHT,(LPARAM)&resize);SetWindowPos(host,nullptr,0,0,end.right-end.left+10,end.bottom-end.top+10,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);RECT client{};GetClientRect(host,&client);check(!movingNativeWindow()&&lastLayoutClient.cx==client.right&&lastLayoutClient.cy==client.bottom,"Native resizing still lays out content live");SendMessageW(host,WM_EXITSIZEMOVE,0,0);
                SetWindowPos(host,nullptr,start.left,start.top,start.right-start.left,start.bottom-start.top,SWP_NOZORDER|SWP_NOACTIVATE);
            }setPage(Page::Shelf);
        }
        ShowWindow(host,SW_HIDE);layout();check(!shown(host),"Layout must not reveal a deliberately hidden window");ShowWindow(host,SW_SHOWNOACTIVATE);pump();
        openBook(0);pump();check(page==Page::Reading&&!readingMenu&&!directoryVisible,"Books open in immersion");check(!(GetWindowLongPtrW(host,GWL_STYLE)&WS_CAPTION),"Reading removes title bar");check(shown(editor)&&!shown(GetDlgItem(host,Theme))&&!shown(list),"Immersion hides menus and directory");
        {
            auto original=state.settings;RECT main{},reader{};
            check(original.mainBounds.width>0&&original.mainBounds.height>0,"Entering reader stores the main window bounds");
            SetWindowPos(host,nullptr,120,120,480,300,SWP_NOZORDER|SWP_NOACTIVATE);SendMessageW(host,WM_EXITSIZEMOVE,0,0);GetWindowRect(host,&reader);
            setPage(Page::Shelf);GetWindowRect(host,&main);check(main.right-main.left>=px(1040)&&main.bottom-main.top>=px(680),"Leaving a small reader restores the main window dimensions");
            SetWindowPos(host,nullptr,100,100,1120,740,SWP_NOZORDER|SWP_NOACTIVATE);SendMessageW(host,WM_EXITSIZEMOVE,0,0);GetWindowRect(host,&main);openBook(0);RECT restored{};GetWindowRect(host,&restored);
            check(restored.right-restored.left==reader.right-reader.left&&restored.bottom-restored.top==reader.bottom-reader.top,"Reopening a book restores the independent small reader dimensions");
            setPage(Page::Shelf);GetWindowRect(host,&restored);check(restored.right-restored.left==main.right-main.left&&restored.bottom-restored.top==main.bottom-main.top,"Main window resize remains independent from reader size");
            auto disk=readSavedLibrary();check(disk.settings.readerBounds.width==480&&disk.settings.mainBounds.width==main.right-main.left,"Both window geometries survive split storage reload");
            state.settings.readerBounds={120,120,900,700,dpi,false};openBook(0);
            state.settings.fontSize=8;state.settings.fontWeight=300;state.settings.readerTextColor=RGB(113,39,155);applyReadingStyle();auto style=characterStyle((long)text.find(L'\r')+1);
            check(style.yHeight==160&&style.wWeight==300&&style.crTextColor==RGB(113,39,155),"Reader applies small type, light weight and independent text color");
            state.settings.fontWeight=700;applyReadingStyle();style=characterStyle((long)text.find(L'\r')+1);check(style.wWeight>=700&&(style.dwEffects&CFE_BOLD),"Reader applies bold body type");
            persist();disk=readSavedLibrary();check(disk.settings.fontSize==8&&disk.settings.fontWeight==700&&disk.settings.readerTextColor==RGB(113,39,155),"Font size, weight and color survive split storage reload");
            state.settings=original;state.settings.readerBounds={120,120,900,700,dpi,false};applyReadingStyle();restoreModeBounds(state.settings.readerBounds);layout();jump(0);
            SendMessageW(host,WM_ACTIVATE,WA_INACTIVE,0);SendMessageW(editor,WM_MOUSEACTIVATE,(WPARAM)host,MAKELPARAM(HTCLIENT,WM_LBUTTONDOWN));SendMessageW(host,WM_ACTIVATE,WA_ACTIVE,0);
            SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,90));SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(8,90));pump();check(!readingMenu,"Activation click does not reveal reading controls");
            SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,90));SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(8,90));pump();check(readingMenu,"A subsequent click in the active reader reveals controls");toggleReadingMenu();
            long position=visiblePosition();CHARRANGE selection{23,30},after{};SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&selection);RECT before{};GetWindowRect(host,&before);
            SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(8,90));moveReaderWindow({readerPointer.screen.x+40,readerPointer.screen.y+25});SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(8,90));pump();GetWindowRect(host,&restored);SendMessageW(editor,EM_EXGETSEL,0,(LPARAM)&after);
            check(restored.left==before.left+40&&restored.top==before.top+25&&!readingMenu,"Dragging blank reader space moves the window without opening controls");
            check(dragPaints==0,"Moving a blank-space drag does not repaint the full native window tree");
            check(visiblePosition()==position&&selection.cpMin==after.cpMin&&selection.cpMax==after.cpMax,"Blank-space dragging preserves location and text selection");
            POINTL glyph{};long bodyIndex=(long)text.find(L'\r')+1;SendMessageW(editor,EM_POSFROMCHAR,(WPARAM)&glyph,bodyIndex);check(!readerBlankAt(editor,{glyph.x+2,glyph.y+2}),"Real text is excluded from blank-space drag hit testing");
            SetWindowPos(host,nullptr,120,120,px(360),px(280),SWP_NOZORDER|SWP_NOACTIVATE);toggleReadingMenu();
            RECT first{},second{},overlap{};GetWindowRect(GetDlgItem(host,Hover),&first);GetWindowRect(GetDlgItem(host,ReadingMore),&second);check(!IntersectRect(&overlap,&first,&second),"Reader actions do not overlap in a small window");
            GetWindowRect(GetDlgItem(host,WindowMinimize),&second);check(!IntersectRect(&overlap,&first,&second),"Custom caption controls remain separate from reading actions");
            auto complete=completeReaderLines(editor);check(complete.bottom>complete.top,"Small reader retains space for a complete text line");saveWindowFrame(host,"build/ui-reader-small.bmp");toggleReadingMenu();restoreModeBounds(state.settings.readerBounds);jump(0);state.settings.mainBounds=original.mainBounds;
        }
        checkChapterTypography(0,(long)text.find(L'\r')+1);checkChapterTypography(toc.back().position,toc.back().position+(long)toc.back().title.size()+1);
        {auto originalText=text;auto originalToc=toc;text=L"没有章节标题的普通正文。\r第二段正文。";toc=chapters(text);SetWindowTextW(editor,text.c_str());applyReadingStyle();auto regular=characterStyle(0);check(regular.yHeight==state.settings.fontSize*20&&!(regular.dwEffects&CFE_BOLD),"Virtual directory entries do not enlarge the first body paragraph");text=originalText;toc=originalToc;SetWindowTextW(editor,text.c_str());applyReadingStyle();}
        CHARRANGE selected{20,35},restored{};SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&selected);state.settings.fontSize=24;applyReadingStyle();SendMessageW(editor,EM_EXGETSEL,0,(LPARAM)&restored);check(selected.cpMin==restored.cpMin&&selected.cpMax==restored.cpMax,"Restyling headings preserves the body selection");checkChapterTypography(0,(long)text.find(L'\r')+1);
        testedEditorProc=(WNDPROC)SetWindowLongPtrW(editor,GWLP_WNDPROC,(LONG_PTR)observeReaderPaint);
        checkWholeLineRendering(host);
        // Cross former menu boundaries from a deliberately partial-line scroll position.
        for(int size : {19,24,31}){
            state.settings.fontSize=size;applyReadingStyle();jump(350);
            POINT scroll{};SendMessageW(editor,EM_GETSCROLLPOS,0,(LPARAM)&scroll);scroll.y+=7;SendMessageW(editor,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
            for(int cycle=0;cycle<4;++cycle){
                long anchor=visiblePosition();int paints=fullReaderPaints;toggleReadingMenu();toggleReadingMenu();
                RECT format{},client{};SendMessageW(editor,EM_GETRECT,0,(LPARAM)&format);GetClientRect(editor,&client);
                check(format.top==px(4)&&format.bottom==client.bottom-px(4),"Immersion restores the full text formatting rectangle");
                POINTL first{};SendMessageW(editor,EM_POSFROMCHAR,(WPARAM)&first,visiblePosition());
                check(first.y==format.top,"Menu cycle removes partial-line pixel scrolling");
                check(visiblePosition()==anchor,"Menu cycle preserves the first visible character");
                check(fullReaderPaints>paints,"Closing menu completes a full reader paint, including both former boundaries");
                pump();
            }
        }
        SetActiveWindow(host);SendMessageW(host,WM_ACTIVATE,WA_ACTIVE,0);activationClick=false;SendMessageW(editor,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(150,70));SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(150,70));pump();check(readingMenu&&shown(GetDlgItem(host,Contents))&&shown(GetDlgItem(host,Hover))&&shown(GetDlgItem(host,ReadingMore)),"Body click reveals compact reading menu");
        state.settings.hoverHide=false;auto normalFooter=readerFooter();state.settings.hoverHide=true;auto hoverFooter=readerFooter();state.settings.hoverHide=false;check(normalFooter==hoverFooter,"Footer does not render hover status or descriptive text");
        saveReaderFrame();
        int visibleActions=0;for(auto button:buttons)if(shown(button))++visibleActions;check(visibleActions==6,"Reader shows three actions and three window controls");
        for(int id:{Theme,Font,Smaller,Larger,Mark,Marks,Previous,Next,Speak,SwitchSource,Library,CacheAll,FindEdit})check(!shown(GetDlgItem(host,id)),"Secondary and non-reading actions stay off the first level");
        {
            auto hook=SetWindowsHookExW(WH_CBT,observePopup,nullptr,GetCurrentThreadId());check(hook!=nullptr,"Install popup interaction observer");RECT anchor{};GetWindowRect(GetDlgItem(host,ReadingMore),&anchor);auto position=visiblePosition();
            popupTestAction=0;check(showReadingPopup(anchor)==0&&popupCaptured&&!readingPopupOpen,"Escape dismisses the styled reading popup");
            popupTestAction=1;check(showReadingPopup(anchor)==ReadingFind,"Styled submenu supports keyboard navigation and command selection");
            {auto originalTheme=state.settings.theme;int originalDpi=dpi;state.settings.theme=2;applyReadingStyle();popupSuffix="-dark";popupTestAction=1;check(showReadingPopup(anchor)==ReadingFind,"Dark popup retains keyboard behavior");dpi=144;refreshFonts();popupSuffix="-150dpi";check(showReadingPopup(anchor)==ReadingFind,"Popup remains operable at 150 percent DPI");dpi=originalDpi;state.settings.theme=originalTheme;refreshFonts();applyReadingStyle();popupSuffix.clear();}
            popupTestAction=2;check(showReadingPopup(anchor)==0&&!readingPopupOpen,"Clicking outside dismisses the styled popup");
            check(visiblePosition()==position,"Popup navigation preserves the saved reading location");UnhookWindowsHookEx(hook);
            for(int id:{WindowMinimize,WindowMaximize,WindowClose,Contents,Hover,ReadingMore}){RECT control{};GetWindowRect(GetDlgItem(host,id),&control);POINT center{(control.left+control.right)/2,(control.top+control.bottom)/2};check(SendMessageW(host,WM_NCHITTEST,0,MAKELPARAM(center.x,center.y))==HTCLIENT,"Caption hit testing leaves custom buttons clickable");}
            command(WindowMaximize);check(IsZoomed(host),"Custom window control maximizes the reader");command(WindowMaximize);check(!IsZoomed(host),"Custom window control restores the reader");
        }
        auto more=createReadingMoreMenu();check(GetSubMenu(more,0)&&GetSubMenu(more,1)&&GetSubMenu(more,2),"Secondary reader actions use bookmark, reading and window submenus");check(GetMenuState(more,CacheAll,MF_BYCOMMAND)==(UINT)-1&&GetMenuState(more,SourceImport,MF_BYCOMMAND)==(UINT)-1&&GetMenuState(GetSubMenu(more,1),ExportBook,MF_BYCOMMAND)!=(UINT)-1,"Non-reading operations are absent from reader menus");DestroyMenu(more);
        check(GetWindowLongPtrW(editor,GWL_STYLE)&ES_READONLY,"Reading text is read-only");auto length=GetWindowTextLengthW(editor);SendMessageW(editor,WM_CHAR,'X',0);check(GetWindowTextLengthW(editor)==length,"Typing cannot modify the book");
        SetCursor(LoadCursorW(nullptr,IDC_IBEAM));SendMessageW(editor,WM_SETCURSOR,(WPARAM)editor,MAKELPARAM(HTCLIENT,WM_MOUSEMOVE));check(GetCursor()==LoadCursorW(nullptr,IDC_ARROW),"Reader uses the normal arrow pointer");
        auto gui=GUITHREADINFO{sizeof(GUITHREADINFO)};GetGUIThreadInfo(GetCurrentThreadId(),&gui);check(!(gui.flags&GUI_CARETBLINKING),"Reader does not show an insertion caret");
        toggleReadingMenu();jump(0);check(!readerAtBottom(),"Long chapter is not mistaken for its bottom");SendMessageW(editor,WM_VSCROLL,SB_BOTTOM,0);check(readerAtBottom(),"Actual last glyph determines the bottom of long text");jump(0);SendMessageW(editor,WM_KEYDOWN,VK_RIGHT,0);check(visiblePosition()>=toc[1].position&&!readingMenu,"Right arrow changes chapter without showing menus");
        SendMessageW(editor,WM_SYSKEYDOWN,VK_LEFT,0);check(visiblePosition()<toc[1].position,"System-key messages also support previous chapter");
        check(!readingShortcut(VK_RIGHT,false,false,false,findEdit),"Text entry fields retain their own arrow keys");
        check(!readingShortcut(VK_RIGHT,false,false,true,editor),"Shift-arrow text selection is preserved");
        readingShortcut(VK_NEXT,true,false,false,findEdit);check(visiblePosition()>=toc[1].position,"Ctrl+PageDown switches chapter from any reading control");readingShortcut(VK_LEFT,false,true,false,findEdit);check(visiblePosition()<toc[1].position,"Alt+Left switches chapter from a text field");
        command(ReadingFind);check(readingMenu&&findVisible&&shown(findEdit)&&GetFocus()==findEdit,"Find opens its secondary toolbar");toggleReadingMenu();check(!shown(findEdit),"Immersion hides the find toolbar");command(Contents);command(Contents);
        long before=visiblePosition();command(Contents);pump();check(directoryVisible&&shown(list),"Directory is a reading subpanel");check(visiblePosition()>=before,"Opening directory preserves reading location");
        SendMessageW(list,LB_SETCURSEL,1,0);SendMessageW(host,WM_COMMAND,MAKEWPARAM(List,LBN_SELCHANGE),(LPARAM)list);pump();check(!readingMenu&&!shown(list),"Chapter selection restores immersion");check(visiblePosition()>=toc[1].position&&visiblePosition()-toc[1].position<80,"Chapter selection positions the actual viewport");
        command(Mark);check(state.books[0].bookmarks.size()==1,"Bookmark records actual viewport");toggleReadingMenu();command(Marks);pump();check(bookmarkMode&&directoryVisible&&SendMessageW(list,LB_GETCOUNT,0,0)==1,"Bookmarks use reading subpanel");
        command(Hover);check(state.settings.hoverHide,"Hover mode can be enabled");check((GetWindowLongPtrW(host,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0,"Hover reader floats without focus activation");
        RECT bounds{};GetWindowRect(host,&bounds);POINT inside{bounds.left+20,bounds.top+20},outside{bounds.left-200,bounds.top-200};HWND foreground=GetForegroundWindow();
        hoverAtPoint(inside);hoverAtPoint(outside);check(hover.hidden&&!IsWindowVisible(host),"First outside sample hides the actual window without focus change");foreground=GetForegroundWindow();
        hoverAtPoint(inside);check(!hover.hidden&&IsWindowVisible(host),"Returning to original window area restores the actual window");check(GetForegroundWindow()==foreground,"Hover restoration does not steal keyboard focus");
        check(FindWindowW(L"YueDu.HoverWake",nullptr)==nullptr,"Reader never creates a floating wake tab");
        for(int i=0;i<100;++i){hoverAtPoint(outside);check(hover.hidden&&!IsWindowVisible(host),"Outside samples remain hidden without flicker");}
        for(int i=0;i<100;++i){hoverAtPoint(inside);check(!hover.hidden&&IsWindowVisible(host),"Inside samples remain visible without flicker");}
        check(GetForegroundWindow()==foreground,"Stable hover never steals focus");
        hoverAtPoint(outside);check(hover.hidden,"Repeated leave hides immediately");command(Hover);check(!state.settings.hoverHide&&!hover.hidden&&IsWindowVisible(host),"Disabling hover restores hidden window");check(!(GetWindowLongPtrW(host,GWL_EXSTYLE)&WS_EX_TOPMOST),"Disabling hover clears topmost state");
        setPage(Page::Shelf);pump();check(!(GetWindowLongPtrW(host,GWL_STYLE)&WS_CAPTION)&&shown(GetDlgItem(host,Library))&&!shown(editor),"Returning to shelf retains custom frame and navigation");
        {
            auto oldRules=state.replaceRules;auto oldSources=state.sources;auto bookCount=state.books.size();auto ruleFile=dir/L"drop-rule.json",sourceFile=dir/L"drop-source.json";
            {std::ofstream file(ruleFile);file<<R"({"name":"drag rule","pattern":"广告","replacement":"","isRegex":false})";}{std::ofstream file(sourceFile);file<<R"({"bookSourceName":"drag source","bookSourceUrl":"https://drop.example/"})";}
            auto drop=[&](const fs::path& file){auto name=file.wstring();SIZE_T bytes=sizeof(DROPFILES)+(name.size()+2)*sizeof(wchar_t);auto memory=GlobalAlloc(GHND,bytes);auto header=(DROPFILES*)GlobalLock(memory);header->pFiles=sizeof(DROPFILES);header->fWide=TRUE;memcpy((BYTE*)header+sizeof(DROPFILES),name.c_str(),(name.size()+1)*sizeof(wchar_t));GlobalUnlock(memory);SendMessageW(host,WM_DROPFILES,(WPARAM)memory,0);};
            setPage(Page::Sources);drop(sourceFile);check(state.sources.size()==oldSources.size()+1&&state.books.size()==bookCount,"Dropping JSON on sources imports a source, not a book");setPage(Page::Replacements);drop(ruleFile);check(state.replaceRules.size()==oldRules.size()+1&&state.books.size()==bookCount,"Dropping JSON on replacement page imports rules");drop(ruleFile);check(state.replaceRules.size()==oldRules.size()+1,"Repeated rule drop updates without duplication");state.replaceRules=oldRules;state.sources=oldSources;refreshSourcePick();populateList();persist();
        }
        state.replaceRules={{L"正文替换",L"用于",L"回归",L"",true,false}};command(Replacements);pump();
        check(page==Page::Replacements&&shown(GetDlgItem(host,AddRule))&&shown(GetDlgItem(host,RuleImport))&&SendMessageW(list,LB_GETCOUNT,0,0)==1,"Replacement manager exposes rule actions");
        SendMessageW(list,LB_SETCURSEL,0,0);command(ToggleRule);check(!state.replaceRules[0].enabled,"Rule toggle disables replacement");SendMessageW(list,LB_SETCURSEL,0,0);command(ToggleRule);openBook(0);check(text.find(L"回归检查")!=std::wstring::npos,"Reader applies enabled replacements");check(loadText(path).find(L"用于检查")!=std::wstring::npos,"Replacement preserves the original book file");
        command(Sources);check(shown(GetDlgItem(host,SourceNetwork)),"Source manager exposes network import");RECT client{},button{},overlap{};GetClientRect(host,&client);auto status=statusBounds(client);
        for(int id:{EditSource,ToggleSource,DebugSource,Remove}){GetWindowRect(GetDlgItem(host,id),&button);MapWindowPoints(nullptr,host,(POINT*)&button,2);check(!IntersectRect(&overlap,&status,&button),"Status text does not overlap source action buttons");}
        if(argc>1){
            auto base=wide(argv[1]);mergeSources(downloadSources(base+L"/sources"));check(state.sources.size()==1,"Downloaded source enters the actual manager");
            Source failed=state.sources[0];failed.name=L"Failure fixture";failed.rules=R"({"bookSourceType":0,"searchUrl":"/404","ruleSearch":{"bookList":".book"}})";state.sources.push_back(failed);
            command(Online);SetWindowTextW(keyword,L"测试");SendMessageW(sourcePick,CB_SETCURSEL,0,0);command(SearchNow);
            auto deadline=GetTickCount64()+15000;while(busy&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}
            pump();check(!busy&&hits.size()==1&&hits[0].title==L"测试书籍","Actual async UI search returns imported source results despite another source failing");
            check(!searchErrors.empty()&&shown(GetDlgItem(host,SearchErrors)),"Search failures remain accessible beside successful results");
            check(shown(GetDlgItem(host,SearchOpen)),"Search results expose an explicit reading action");
            auto real=hits[0],similar=real;similar.title=L"测试书籍外传";similar.url=base+L"/similar";activeSearchKey=L"测试书籍";updateSearchResults({similar},false);SendMessageW(list,LB_SETCURSEL,0,0);updateSearchResults({real},true);
            check(hits[0].url==real.url&&hits[(int)SendMessageW(list,LB_GETCURSEL,0,0)].url==similar.url,"Live exact matches move to the top without changing the selected book");check(SendMessageW(list,LB_GETTOPINDEX,0,0)==0,"Exact match stays visible at the top");
            Source slow=state.sources[0];slow.name=L"Slow fixture";auto slowJson=nlohmann::json::parse(slow.rules);slowJson["searchUrl"]="/slow";slow.rules=slowJson.dump();state.sources.push_back(slow);refreshSourcePick();command(SearchNow);
            deadline=GetTickCount64()+15000;while(busy&&hits.empty()&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}
            check(busy&&!hits.empty(),"Results are available before slow sources finish");SendMessageW(list,LB_SETCURSEL,0,0);SendMessageW(host,WM_COMMAND,MAKEWPARAM(List,LBN_SELCHANGE),(LPARAM)list);check(IsWindowEnabled(GetDlgItem(host,SearchOpen)),"Selecting a result enables the reading action");command(SearchOpen);
            while(busy&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();
            check(!busy&&page==Page::Reading&&current()&&current()->title==L"测试书籍","Opening a live result cancels remaining search and loads the book");
            checkChapterTypography(0,(long)text.find_first_not_of(L"\r",text.find(L'\r')));
            check(prefetch.waitIdle(std::chrono::seconds(5))&&fs::exists(chapterCachePath(*current(),1)),"Opening a book automatically preloads the next chapter");
            check(!readingMenu&&current()->chapterIndex==0,"Reader starts in first chapter immersion");
            SendMessageW(editor,WM_VSCROLL,SB_BOTTOM,0);check(readerAtBottom(),"Bottom detection works with the scrollbar hidden");
            SendMessageW(editor,WM_MOUSEWHEEL,MAKEWPARAM(0,(WORD)-WHEEL_DELTA),0);check(current()->chapterIndex==0,"First boundary wheel gesture arms chapter navigation");
            SendMessageW(editor,WM_MOUSEWHEEL,MAKEWPARAM(0,(WORD)-WHEEL_DELTA),0);check(current()->chapterIndex==1&&!busy&&!readingMenu,"Next boundary wheel switches instantly to the cached chapter");
            SendMessageW(editor,WM_KEYDOWN,VK_RIGHT,0);check(current()->chapterIndex==1,"Next at final chapter never reloads its beginning");
            SendMessageW(editor,WM_SYSKEYDOWN,VK_LEFT,0);check(current()->chapterIndex==0&&!busy&&!readingMenu,"Keyboard returns to cached previous chapter without opening menus");
            {
                int previousActive=active;setPage(Page::Shelf);SendMessageW(list,LB_SETCURSEL,active,0);Book background=state.books[active];background.path+=L"-bulk";background.bookUrl=base+L"/bulk-native-"+std::to_wstring(GetCurrentProcessId());background.onlineChapters={{L"第一章",base+L"/preload/native/0"},{L"第二章",base+L"/preload/native/1"},{L"第三章",base+L"/preload/native/2"}};state.books.push_back(background);int index=(int)state.books.size()-1;SendMessageW(list,LB_ADDSTRING,0,(LPARAM)L"background");SendMessageW(list,LB_SETCURSEL,index,0);command(CacheAll);check(bookTasks.active()&&!busy,"Full-book cache uses an independent background queue");openBook(index);auto until=GetTickCount64()+10000;while(busy&&GetTickCount64()<until){pump();MsgWaitForMultipleObjectsEx(0,nullptr,10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();check(page==Page::Reading&&active==index&&!busy,"Reader opens uncached books while full-book caching continues");check(bookTasks.waitIdle(std::chrono::seconds(8)),"Background cache finishes while reader stays open");pump();openBook(previousActive);while(busy){pump();MsgWaitForMultipleObjectsEx(0,nullptr,10,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();
            }
            auto originalPath=current()->path;int bookIndex=active;size_t bookCount=state.books.size();
            auto alternativeJson=nlohmann::json::parse(state.sources[0].rules);alternativeJson["bookSourceName"]="Alternative fixture";alternativeJson["bookSourceUrl"]=utf8(base+L"/alternate/");alternativeJson["searchUrl"]="/search-alt";
            auto alternative=parseSources(alternativeJson.dump())[0];auto altHit=searchSource(alternative,L"测试",1)[0];addBookEdition(*current(),altHit);int altIndex=(int)current()->editions.size()-1;
            switchBookSource(bookIndex,altIndex);deadline=GetTickCount64()+15000;while(busy&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();
            check(!busy&&active==bookIndex&&state.books.size()==bookCount&&current()->path==originalPath,"Switching source retains one shelf book and its identity");
            check(current()->chapterIndex==1&&current()->onlineChapters[1].title==L"第一章"&&text.find(L"备用正文")!=std::wstring::npos,"Switching source loads aligned chapter content");
            toggleReadingMenu();check(shown(GetDlgItem(host,ReadingMore))&&!shown(GetDlgItem(host,SwitchSource)),"Source switching stays in the secondary menu");switchBookSource(bookIndex,0);deadline=GetTickCount64()+15000;
            while(busy&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();check(!busy&&current()->chapterIndex==0&&current()->bookUrl==real.url,"Switching back restores the original source chapter");
            current()->editions.resize(1);state.sources={state.sources[0],alternative};findBookSources();SendMessageW(editor,WM_KEYDOWN,VK_RIGHT,0);check(current()->chapterIndex==1&&busy,"Background source discovery does not block cached reading");SendMessageW(editor,WM_KEYDOWN,VK_LEFT,0);deadline=GetTickCount64()+15000;while(busy&&GetTickCount64()<deadline){pump();MsgWaitForMultipleObjectsEx(0,nullptr,20,QS_ALLINPUT,MWMO_INPUTAVAILABLE);}pump();
            check(!busy&&current()->editions.size()==2&&current()->bookUrl==real.url,"Find sources adds same-book editions without replacing the current reader");
            auto restored=readSavedLibrary();check(restored.books[bookIndex].editions.size()==2,"Source choices are retained after restart");
        }
        auto pdfPath=fs::current_path()/L"samples"/L"示例文档.pdf";if(fs::exists(pdfPath)){setPage(Page::Shelf);Book document;document.path=pdfPath.wstring();document.title=L"PDF fixture";state.books.push_back(document);openBook((int)state.books.size()-1);check(isPdf()&&!readingMenu,"PDF starts in immersion");SendMessageW(pdfView,WM_KEYDOWN,VK_RIGHT,0);check(visiblePosition()==1,"PDF supports chapter/page keys");SendMessageW(pdfView,WM_SYSKEYDOWN,VK_LEFT,0);check(visiblePosition()==0,"PDF supports system-key messages");}
        auto saved=readSavedLibrary();check(saved.books.size()>=1&&!saved.books[0].bookmarks.empty(),"UI actions persist reading data");
        check(SendMessageW(host,WM_QUERYENDSESSION,0,0)==TRUE,"Windows restart request saves the current session");check(readSavedLibrary().lastBook==state.lastBook,"Restart save is readable before shutdown approval");
        auto readingFile=statePath.parent_path()/L"library"/L"reading.json";auto readingBytes=readBytes(readingFile);for(auto suffix:{L"",L".bak",L".bak.2"}){auto damaged=readingFile;damaged+=suffix;std::ofstream out(damaged,std::ios::binary);out<<std::string(4096,'\0');}
        check(SendMessageW(host,WM_QUERYENDSESSION,0,0)==FALSE,"Failed component save does not approve shutdown with discarded state");for(auto suffix:{L"",L".bak"}){auto restored=readingFile;restored+=suffix;std::ofstream out(restored,std::ios::binary);out<<readingBytes;}
        setPage(Page::Shelf);auto beforeRemove=state.books.size();removeShelfBook(0);check(state.books.size()+1==beforeRemove&&fs::exists(path),"Native shelf removal clears app records and preserves the local original");auto afterRemove=readSavedLibrary();check(std::none_of(afterRemove.books.begin(),afterRemove.books.end(),[&](const Book& book){return book.path==path.wstring();}),"Removed book stays absent after reopening split storage");
        DestroyWindow(host);host=nullptr;DeleteObject(uiFont);DeleteObject(headingFont);DeleteObject(smallFont);DeleteObject(itemFont);DeleteObject(brandFont);DeleteObject(bgBrush);DeleteObject(panelBrush);FreeLibrary(rich);CoUninitialize();std::cout<<"PASS: native window, body-click menu, immersion, directory navigation, bookmarks, hover toggle, frame restoration\n";return 0;
    }catch(const std::exception& e){if(host)DestroyWindow(host);if(rich)FreeLibrary(rich);std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}
