#include "core.h"
#include "appearance.h"
#include "online.h"
#include "pdf.h"
#include "interaction.h"
#include "prompts.h"
#include "prefetch.h"
#include "book_tasks.h"
#include "ui.h"
#include "json.hpp"
#include <commctrl.h>
#include <commdlg.h>
#include <richedit.h>
#include <tom.h>
#include <shellapi.h>
#include <windowsx.h>
#include <sapi.h>
#include <cwctype>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <memory>
#include <thread>
#include <functional>
#include <atomic>
#include <set>
#include <mutex>
#include <optional>

using namespace reader;
namespace {
enum Id { Library=100, Continue, Sources, Import, Remove, Backup, Restore, Theme, Smaller, Larger, Font,
    FindEdit, FindNext, Mark, Marks, Contents, Previous, Next, Speak, List, Editor, SourceImport,
    Online, Keyword, SourcePick, SearchNow, Discover, CancelWork, Hover, HideMenu, FullScreen,
    PdfView, Rss, FeedUrl, FeedLoad, Sync, EditSource, ToggleSource, DebugSource, SearchPrevious, SearchNext, FeedRemove, CacheAll, SourceNetwork, Replacements, AddRule, EditRule, ToggleRule, RuleImport, RuleExport, SearchErrors, SearchOpen, SwitchSource, ReadingMore, ReadingFind, WindowMinimize, WindowMaximize, WindowClose, ExportBook };
enum class Page { Shelf, Reading, Sources, Search, Feed, Replacements };
constexpr UINT WorkDone=WM_APP+1, ToggleMenu=WM_APP+2, WorkProgress=WM_APP+3, SearchBatch=WM_APP+4, EditionBatch=WM_APP+5, BookTaskUpdate=WM_APP+6;
HWND window{}, list{}, editor{}, findEdit{};
HWND pdfView{},keyword{},sourcePick{},feedUrl{};
HFONT uiFont{}, headingFont{}, smallFont{},itemFont{},brandFont{};
HWND hotButton{};
HBRUSH bgBrush{}, panelBrush{};
State state;
fs::path statePath;
std::vector<Chapter> toc;
std::wstring text, notice, searchErrors, activeSearchKey;
int active=-1, dpi=96;
Page page=Page::Shelf;
bool bookmarkMode=false, savingError=false, fullScreen=false;
bool activationClick=false,readerWindowActive=false;
bool readingMenu=false,directoryVisible=false,closing=false,findVisible=false;
ChapterPrefetch prefetch;BookTasks bookTasks;
int wheelRemainder=0;bool wheelBoundaryArmed=false;
HoverState hover;
RECT hoverBounds{};
std::unique_ptr<PdfDocument> pdf;
HBITMAP pdfBitmap{};int bitmapPage=-1,bitmapWidth=0,bitmapHeight=0;
std::wstring pdfRenderError;
WNDPROC originalEditorProc{};
std::vector<SearchHit> hits;
std::vector<FeedArticle> articles;
std::atomic_bool cancelWork{false};
std::thread worker;
bool busy=false;
int navigationEpoch=0;
int searchPage=1;bool discovery=false;
bool searching=false,findingSources=false;
std::optional<std::pair<int,int>> pendingEdition;
std::optional<SearchHit> pendingSearchHit;
struct ChapterRequest {int book,chapter;long position;};
std::optional<ChapterRequest> pendingChapter;
struct WorkResult {
    enum class Kind { Search, AddOnline, Chapter, Feed, Article, PdfSearch, SyncUpload, SyncDownload, Debug, Cache, ImportSources, SwitchEdition, FindSources } kind;
    std::string error,details;std::vector<Source> sources;std::vector<SearchHit> hits;std::vector<FeedArticle> articles;Book book;State restored;
    std::wstring body,title;int bookIndex=-1,chapterIndex=0,epoch=0,foundPage=-1,resultPage=1;long position=0;bool explore=false;
};
WorkResult::Kind activeWork=WorkResult::Kind::Debug;
bool readingBackground(){return busy&&(findingSources||activeWork==WorkResult::Kind::Cache);}
WINDOWPLACEMENT placement{sizeof(WINDOWPLACEMENT)};
ISpVoice* voice=nullptr;
bool speaking=false;
std::vector<HWND> buttons;
int frameUpdateDepth=0;
bool frameRedrawSuspended=false;
bool nativeMoveSize=false,nativeMoving=false,moveLayoutPending=false;
SIZE lastLayoutClient{-1,-1};
WPARAM lastSizeKind=(WPARAM)-1;
bool movingNativeWindow(){return nativeMoveSize&&nativeMoving;}
struct FrameUpdate {
    FrameUpdate(){if(frameUpdateDepth++==0){frameRedrawSuspended=!movingNativeWindow()&&window&&(GetWindowLongPtrW(window,GWL_STYLE)&WS_VISIBLE);if(frameRedrawSuspended)SendMessageW(window,WM_SETREDRAW,FALSE,0);}}
    ~FrameUpdate(){if(--frameUpdateDepth==0&&frameRedrawSuspended){SendMessageW(window,WM_SETREDRAW,TRUE,0);frameRedrawSuspended=false;RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME|RDW_ALLCHILDREN|RDW_UPDATENOW);}}
};
std::set<HWND>* pendingVisible=nullptr;
int px(int value){return MulDiv(value,dpi,96);}
ThemePreset palette(){return resolveTheme(state.settings);}
RECT statusBounds(RECT client){return {px(244),client.bottom-px(40),client.right-px(144),client.bottom-px(14)};}
Book* current(){return active>=0 && active<(int)state.books.size()?&state.books[active]:nullptr;}
void saveModeBounds();void changeMode(Page p);void toggleFullScreen();
void layout();void jump(long pos);void persist();void populateList();void setPage(Page p);void openBook(int index);
void openOnline(int index,int chapter,long position=0);void toggleReadingMenu();void restoreHoveredWindow();
void command(int id);void findNext();bool readingShortcut(UINT key,bool control,bool alt,bool shift,HWND focus);void readingMoreMenu();void refreshSourcePick();void sourceMenu();void switchBookSource(int bookIndex,int editionIndex);
void resetPdfBitmap(){if(pdfBitmap)DeleteObject(pdfBitmap);pdfBitmap=nullptr;bitmapPage=-1;pdfRenderError.clear();}
bool isPdf(){return page==Page::Reading&&pdf!=nullptr;}
bool isOnline(){return page==Page::Reading&&current()&&!current()->onlineChapters.empty();}
void error(const std::wstring& msg){MessageBoxW(window,msg.c_str(),L"阅读 · 提示",MB_OK|MB_ICONINFORMATION);}
void failure(const std::wstring& msg,const std::exception& e){error(msg+L"\n\n"+wide(e.what()));}
void repaint(){if(movingNativeWindow()){moveLayoutPending=true;return;}InvalidateRect(window,nullptr,TRUE); InvalidateRect(list,nullptr,TRUE); for(auto b:buttons) InvalidateRect(b,nullptr,TRUE);}
void drawText(HDC dc,std::wstring s,RECT r,HFONT f,COLORREF color,UINT flags=DT_LEFT|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS){
    auto old=SelectObject(dc,f); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,color); DrawTextW(dc,s.c_str(),(int)s.size(),&r,flags); SelectObject(dc,old);
}
void refreshFonts(){
    if(uiFont) DeleteObject(uiFont); if(headingFont) DeleteObject(headingFont); if(smallFont) DeleteObject(smallFont);
    if(itemFont)DeleteObject(itemFont);if(brandFont)DeleteObject(brandFont);
    uiFont=CreateFontW(-px(14),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    headingFont=CreateFontW(-px(26),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    smallFont=CreateFontW(-px(12),0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    itemFont=CreateFontW(-px(14),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    brandFont=CreateFontW(-px(20),0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
    SendMessageW(list,WM_SETFONT,(WPARAM)uiFont,TRUE); SendMessageW(findEdit,WM_SETFONT,(WPARAM)uiFont,TRUE);
    for(auto c:{keyword,sourcePick,feedUrl})if(c)SendMessageW(c,WM_SETFONT,(WPARAM)uiFont,TRUE);
    if(sourcePick){SendMessageW(sourcePick,CB_SETITEMHEIGHT,(WPARAM)-1,px(28));SendMessageW(sourcePick,CB_SETITEMHEIGHT,0,px(28));}
    for(auto b:buttons) SendMessageW(b,WM_SETFONT,(WPARAM)uiFont,TRUE);
}
void applyReadingStyle(){
    FrameUpdate frame;
    auto p=palette();
    ui::windowChrome(window,p.bg,p.panel,p.ink);
    if(bgBrush) DeleteObject(bgBrush); if(panelBrush) DeleteObject(panelBrush);
    bgBrush=CreateSolidBrush(p.bg); panelBrush=CreateSolidBrush(p.panel);
    SendMessageW(editor,EM_SETBKGNDCOLOR,0,p.bg);
    CHARRANGE selection{}; SendMessageW(editor,EM_EXGETSEL,0,(LPARAM)&selection);
    CHARFORMAT2W cf{}; cf.cbSize=sizeof(cf); cf.dwMask=CFM_FACE|CFM_SIZE|CFM_COLOR|CFM_WEIGHT|CFM_CHARSET;
    cf.yHeight=state.settings.fontSize*20; cf.crTextColor=state.settings.readerTextColor==CLR_INVALID?p.ink:state.settings.readerTextColor; cf.wWeight=state.settings.fontWeight;cf.dwEffects=state.settings.fontWeight>=600?CFE_BOLD:0; cf.bCharSet=DEFAULT_CHARSET;
    lstrcpynW(cf.szFaceName,state.settings.font.c_str(),LF_FACESIZE);
    SendMessageW(editor,EM_SETCHARFORMAT,SCF_ALL,(LPARAM)&cf);
    CHARFORMAT2W heading{};heading.cbSize=sizeof(heading);heading.dwMask=CFM_SIZE|CFM_WEIGHT;
    heading.yHeight=(state.settings.fontSize*5/4+2)*20;heading.wWeight=std::max(700,state.settings.fontWeight);heading.dwEffects=CFE_BOLD;
    auto formatHeading=[&](long start,const std::wstring& title){
        if(start<0||start>=(long)text.size())return;
        auto end=text.find(L'\r',start);if(end==std::wstring::npos)end=text.size();
        auto line=text.substr(start,end-start);auto first=line.find_first_not_of(L" \t　"),last=line.find_last_not_of(L" \t　");
        if(first==std::wstring::npos||line.substr(first,last-first+1)!=title)return;
        CHARRANGE range{start+(long)first,start+(long)last+1};SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&range);SendMessageW(editor,EM_SETCHARFORMAT,SCF_SELECTION,(LPARAM)&heading);
    };
    if(!pdf){
        if(current()&&!current()->onlineChapters.empty()){
            int index=current()->chapterIndex;if(index>=0&&index<(int)current()->onlineChapters.size())formatHeading(0,applyReplaceRules(current()->onlineChapters[index].title,state.replaceRules,current()->title,true));
        }else for(auto& chapter:toc)formatHeading(chapter.position,chapter.title);
    }
    PARAFORMAT2 pf{}; pf.cbSize=sizeof(pf); pf.dwMask=PFM_LINESPACING|PFM_SPACEAFTER;
    pf.bLineSpacingRule=5; pf.dyLineSpacing=state.settings.lineSpacing/5; pf.dySpaceAfter=state.settings.paragraphSpacing*20;
    SendMessageW(editor,EM_SETSEL,0,-1); SendMessageW(editor,EM_SETPARAFORMAT,0,(LPARAM)&pf);
    SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&selection);
    repaint();
}
long visiblePosition(){
    if(isPdf())return current()?current()->position:0;
    auto line=SendMessageW(editor,EM_GETFIRSTVISIBLELINE,0,0);
    return std::max(0L,(long)SendMessageW(editor,EM_LINEINDEX,line,0));
}
void captureProgress(){
    if(page==Page::Reading && current()) {
        current()->position=visiblePosition(); current()->length=isPdf()?pdf->pages():(long)text.size();
        state.lastBook=current()->path;
    }
}
void persist(){
    captureProgress();
    try{saveLibrary(statePath.parent_path(),state); savingError=false;}
    catch(const std::exception& e){if(!savingError){savingError=true; failure(L"保存失败",e);}}
}
void stopSpeech(){if(voice) voice->Speak(nullptr,SPF_PURGEBEFORESPEAK,nullptr); speaking=false; SetWindowTextW(GetDlgItem(window,Speak),L"朗读");}
void populateList(){
    FrameUpdate frame;
    bool wasVisible=(GetWindowLongPtrW(list,GWL_STYLE)&WS_VISIBLE)!=0;
    if(wasVisible)SendMessageW(list,WM_SETREDRAW,FALSE,0); SendMessageW(list,LB_RESETCONTENT,0,0);
    if(page==Page::Shelf) {
        for(auto& b:state.books) SendMessageW(list,LB_ADDSTRING,0,(LPARAM)b.title.c_str());
        SendMessageW(list,LB_SETITEMHEIGHT,0,px(100));
    } else if(page==Page::Sources) {
        for(auto& s:state.sources) SendMessageW(list,LB_ADDSTRING,0,(LPARAM)s.name.c_str());
        SendMessageW(list,LB_SETITEMHEIGHT,0,px(92));
    } else if(page==Page::Replacements){
        for(auto& r:state.replaceRules)SendMessageW(list,LB_ADDSTRING,0,(LPARAM)r.name.c_str());SendMessageW(list,LB_SETITEMHEIGHT,0,px(92));
    } else if(page==Page::Search){
        for(auto& item:hits)SendMessageW(list,LB_ADDSTRING,0,(LPARAM)item.title.c_str());SendMessageW(list,LB_SETITEMHEIGHT,0,px(92));
    } else if(page==Page::Feed){
        for(auto& item:articles)SendMessageW(list,LB_ADDSTRING,0,(LPARAM)item.title.c_str());SendMessageW(list,LB_SETITEMHEIGHT,0,px(80));
    } else {
        if(bookmarkMode && current()) for(auto& m:current()->bookmarks) SendMessageW(list,LB_ADDSTRING,0,(LPARAM)m.title.c_str());
        else for(auto& c:toc) SendMessageW(list,LB_ADDSTRING,0,(LPARAM)c.title.c_str());
        SendMessageW(list,LB_SETITEMHEIGHT,0,px(42));
    }
    if(wasVisible)SendMessageW(list,WM_SETREDRAW,TRUE,0);
    bool show=SendMessageW(list,LB_GETCOUNT,0,0)>0&&(page!=Page::Reading||(readingMenu&&directoryVisible));
    if(wasVisible!=show)ShowWindow(list,show?SW_SHOW:SW_HIDE);InvalidateRect(list,nullptr,TRUE);
}
void moveControl(int id,int x,int y,int w,int h,bool show=true){
    HWND hWnd=GetDlgItem(window,id);
    if(show){
        RECT current{};GetWindowRect(hWnd,&current);MapWindowPoints(nullptr,window,(POINT*)&current,2);
        RECT target{px(x),px(y),px(x+w),px(y+h)};
        if(!EqualRect(&current,&target))SetWindowPos(hWnd,nullptr,target.left,target.top,target.right-target.left,target.bottom-target.top,SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_DEFERERASE);
    }
    if(pendingVisible){if(show)pendingVisible->insert(hWnd);}else if(((GetWindowLongPtrW(hWnd,GWL_STYLE)&WS_VISIBLE)!=0)!=show)ShowWindow(hWnd,show?SW_SHOW:SW_HIDE);
}
void layout(){
    if(movingNativeWindow()){moveLayoutPending=true;return;}
    FrameUpdate frame;
    std::set<HWND> visible;auto previousPlan=pendingVisible;pendingVisible=&visible;
    RECT client{}; GetClientRect(window,&client);lastLayoutClient={client.right,client.bottom}; int w=MulDiv(client.right,96,dpi),h=MulDiv(client.bottom,96,dpi);
    int x=244, contentW=w-x-32;
    if(page==Page::Reading){
        int top=readingMenu?68:0,bottom=readingMenu?(findVisible?70:22):0;
        int readX=readingMenu&&directoryVisible?272:0,readW=w-readX;
        if(readingMenu){
            moveControl(Contents,20,32,72,30);moveControl(Hover,100,32,std::min(124,w-220),30);moveControl(ReadingMore,w-100,32,80,30);
            if(findVisible){moveControl(FindEdit,26,h-53,std::max(100,w-164),18);moveControl(FindNext,w-124,h-60,104,32);}
            if(directoryVisible)moveControl(List,18,76,236,h-104,SendMessageW(list,LB_GETCOUNT,0,0)>0);
        }
        if(isPdf()){moveControl(PdfView,readX,top,readW,h-top-bottom);resetPdfBitmap();InvalidateRect(pdfView,nullptr,TRUE);}
        else {
            // Finish geometry and formatting before exposing the enlarged reader.
            MoveWindow(editor,px(readX),px(top),px(readW),px(h-top-bottom),FALSE);
            ShowScrollBar(editor,SB_VERT,readingMenu);
            int margin=std::max(state.settings.horizontalMargin,(readW-state.settings.maxWidth)/2);
            margin=std::min(margin,std::max(12,(readW-160)/2));
            int vertical=readingMenu?8:4;RECT inner{px(margin),px(vertical),px(std::max(margin+100,readW-margin)),px(h-top-bottom-vertical)};
            SendMessageW(editor,EM_SETRECTNP,0,(LPARAM)&inner);
            visible.insert(editor);
            RedrawWindow(editor,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME);
        }
    } else {
        moveControl(Library,14,96,192,36);moveControl(Continue,14,136,192,36);moveControl(Online,14,176,192,36);moveControl(Rss,14,216,192,36);moveControl(Sources,14,288,192,36);moveControl(Replacements,14,328,192,36);
        moveControl(Theme,14,h-176,192,36);moveControl(Sync,14,h-136,192,36);moveControl(Backup,14,h-82,92,32);moveControl(Restore,114,h-82,92,32);
        moveControl(Import,w-174,30,142,34,page==Page::Shelf);moveControl(SourceImport,w-182,30,150,34,page==Page::Sources);
        moveControl(Remove,w-132,h-86,100,34,page==Page::Shelf||page==Page::Sources||page==Page::Replacements);
        if(page==Page::Sources)moveControl(SourceNetwork,w-304,30,114,34);
        if(page==Page::Replacements){moveControl(AddRule,w-132,30,100,34);moveControl(RuleImport,w-348,30,100,34);moveControl(RuleExport,w-240,30,100,34);moveControl(EditRule,x,h-86,84,34);moveControl(ToggleRule,x+92,h-86,108,34);}
        if(page==Page::Search){moveControl(SearchOpen,x,h-86,84,34);EnableWindow(GetDlgItem(window,SearchOpen),SendMessageW(list,LB_GETCURSEL,0,0)!=LB_ERR);if(!searchErrors.empty())moveControl(SearchErrors,x+92,h-86,100,34);}
        if(page==Page::Search){moveControl(SourcePick,x,100,210,240);moveControl(Keyword,x+228,107,std::max(130,contentW-414),20);moveControl(SearchNow,w-198,100,76,34);moveControl(Discover,w-114,100,82,34);}
        if(page==Page::Search){moveControl(SearchPrevious,w-220,h-86,88,34);moveControl(SearchNext,w-124,h-86,92,34);EnableWindow(GetDlgItem(window,SearchPrevious),searchPage>1&&!busy);EnableWindow(GetDlgItem(window,SearchNext),!hits.empty()&&!busy);}
        if(page==Page::Feed){moveControl(FeedUrl,x,100,std::max(160,contentW-112),240);moveControl(FeedLoad,w-132,100,100,34);}
        if(page==Page::Feed)moveControl(FeedRemove,w-144,h-86,112,34);
        if(page==Page::Sources){moveControl(EditSource,x,h-86,84,34);moveControl(ToggleSource,x+92,h-86,108,34);moveControl(DebugSource,x+208,h-86,96,34);}
        int listTop=(page==Page::Search||page==Page::Feed)?156:112;moveControl(List,x,listTop,contentW,h-listTop-108,SendMessageW(list,LB_GETCOUNT,0,0)>0);
    }
    if(page!=Page::Reading||readingMenu){moveControl(WindowMinimize,w-138,0,46,30);moveControl(WindowMaximize,w-92,0,46,30);moveControl(WindowClose,w-46,0,46,30);}
    if((busy||bookTasks.active())&&page!=Page::Reading)moveControl(CancelWork,w-130,h-36,110,28);
    const wchar_t* hoverLabel=state.settings.hoverHide?L"悬停 ✓":L"悬停";
    wchar_t oldLabel[32]{};GetWindowTextW(GetDlgItem(window,Hover),oldLabel,32);if(wcscmp(oldLabel,hoverLabel)!=0)SetWindowTextW(GetDlgItem(window,Hover),hoverLabel);
    pendingVisible=previousPlan;
    auto applyVisibility=[&](HWND control){bool show=visible.count(control)!=0;if(((GetWindowLongPtrW(control,GWL_STYLE)&WS_VISIBLE)!=0)!=show)ShowWindow(control,show?SW_SHOWNA:SW_HIDE);};
    for(auto b:buttons)applyVisibility(b);
    for(auto c:{keyword,sourcePick,feedUrl,findEdit,editor,pdfView,list})applyVisibility(c);
    bool topmost=state.settings.hoverHide&&page==Page::Reading;
    bool wasTopmost=(GetWindowLongPtrW(window,GWL_EXSTYLE)&WS_EX_TOPMOST)!=0;
    if(topmost!=wasTopmost)SetWindowPos(window,topmost?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
    for(auto b:buttons)if(visible.count(b))SetWindowPos(b,HWND_TOP,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOREDRAW|SWP_DEFERERASE);
    repaint();
}
void updateFrame(){if(fullScreen)return;LONG_PTR before=GetWindowLongPtrW(window,GWL_STYLE),style=before&~WS_CAPTION;if(style==before)return;SetWindowLongPtrW(window,GWL_STYLE,style);SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);}
void saveModeBounds(){
    if(!window||fullScreen||IsIconic(window)||hover.hidden)return;
    WINDOWPLACEMENT pos{sizeof(pos)};if(!GetWindowPlacement(window,&pos))return;
    RECT r=pos.rcNormalPosition;
    if(!IsZoomed(window))GetWindowRect(window,&r);
    else {MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi);OffsetRect(&r,mi.rcWork.left-mi.rcMonitor.left,mi.rcWork.top-mi.rcMonitor.top);}
    auto& b=page==Page::Reading?state.settings.readerBounds:state.settings.mainBounds;
    b={r.left,r.top,r.right-r.left,r.bottom-r.top,dpi,IsZoomed(window)!=FALSE};
}
void restoreModeBounds(const WindowBounds& b){
    if(b.width<=0||b.height<=0)return;
    RECT r{b.x,b.y,b.x+b.width,b.y+b.height};MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromRect(&r,MONITOR_DEFAULTTONEAREST),&mi);
    int workWidth=std::max(1L,mi.rcWork.right-mi.rcWork.left),workHeight=std::max(1L,mi.rcWork.bottom-mi.rcWork.top);
    int width=std::clamp(MulDiv(b.width,dpi,b.dpi),std::min(workWidth,px(page==Page::Reading?360:1040)),workWidth);
    int height=std::clamp(MulDiv(b.height,dpi,b.dpi),std::min(workHeight,px(page==Page::Reading?280:680)),workHeight);
    int x=std::clamp(b.x,int(mi.rcWork.left),int(mi.rcWork.right)-width),y=std::clamp(b.y,int(mi.rcWork.top),int(mi.rcWork.bottom)-height);
    if(IsZoomed(window))ShowWindow(window,SW_RESTORE);
    SetWindowPos(window,nullptr,x,y,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
    if(b.maximized)ShowWindow(window,SW_MAXIMIZE);
}
void changeMode(Page next){
    if((page==Page::Reading)==(next==Page::Reading)){page=next;return;}
    activationClick=false;
    if(fullScreen)toggleFullScreen();saveModeBounds();
    RECT old{};GetWindowRect(window,&old);page=next;updateFrame();
    auto b=page==Page::Reading?state.settings.readerBounds:state.settings.mainBounds;
    if(!b.width){b={old.left,old.top,page==Page::Reading?px(900):px(1280),page==Page::Reading?px(700):px(860),dpi,false};}
    restoreModeBounds(b);
}
void setPage(Page p){captureProgress();if(page!=p){++navigationEpoch;if(busy)cancelWork=true;}if(page==Page::Reading&&p!=page){stopSpeech();prefetch.cancel();restoreHoveredWindow();}{FrameUpdate frame;changeMode(p);findVisible=false;populateList();updateFrame();layout();}persist();}
void toggleReadingMenu(){
    if(page!=Page::Reading)return;
    FrameUpdate frame;
    long pos=visiblePosition();readingMenu=!readingMenu;layout();jump(pos);
    // FrameUpdate commits after both clipping geometry and scrolling are final.
}
void jump(long pos){
    if(isPdf()){current()->position=std::clamp(pos,0L,(long)pdf->pages()-1);resetPdfBitmap();InvalidateRect(pdfView,nullptr,TRUE);SetFocus(pdfView);repaint();return;}
    pos=std::clamp(pos,0L,(long)text.size());
    SendMessageW(editor,EM_SETSEL,pos,pos); SendMessageW(editor,EM_SCROLLCARET,0,0);
    auto targetLine=SendMessageW(editor,EM_EXLINEFROMCHAR,0,pos);
    auto firstLine=SendMessageW(editor,EM_GETFIRSTVISIBLELINE,0,0);
    SendMessageW(editor,EM_LINESCROLL,0,targetLine-firstLine);
    // Line scrolling preserves a partial pixel offset after a viewport resize.
    // Align the first line to the formatting rectangle, then repaint its whole area.
    POINT scroll{};POINTL linePoint{};RECT format{};
    SendMessageW(editor,EM_GETSCROLLPOS,0,(LPARAM)&scroll);
    long firstChar=(long)SendMessageW(editor,EM_LINEINDEX,SendMessageW(editor,EM_GETFIRSTVISIBLELINE,0,0),0);
    SendMessageW(editor,EM_POSFROMCHAR,(WPARAM)&linePoint,firstChar);
    SendMessageW(editor,EM_GETRECT,0,(LPARAM)&format);
    scroll.y=std::max(0L,scroll.y+linePoint.y-format.top);
    SendMessageW(editor,EM_SETSCROLLPOS,0,(LPARAM)&scroll);
    RedrawWindow(editor,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|RDW_FRAME);
    SetFocus(editor); captureProgress(); repaint();
}
void openBook(int index){
    if(busy){error(L"任务进行中");return;}
    if(index<0 || index>=(int)state.books.size()) return;
    captureProgress();
    try {
        if(!state.books[index].onlineChapters.empty()){openOnline(index,state.books[index].chapterIndex,state.books[index].position);return;}
        std::wstring ext=fs::path(state.books[index].path).extension().wstring();for(auto& c:ext)c=(wchar_t)towlower(c);
        Document document;std::unique_ptr<PdfDocument> nextPdf;
        if(ext==L".pdf"){nextPdf=std::make_unique<PdfDocument>();nextPdf->open(state.books[index].path);for(int i=0;i<nextPdf->pages();++i)document.chapters.push_back({L"第 "+std::to_wstring(i+1)+L" 页",i});}
        else {document=loadDocument(state.books[index].path);if(document.text.empty()){error(L"这本书没有可阅读的文字。"); return;}}
        prefetch.cancel();stopSpeech();active=index;pdf=std::move(nextPdf);resetPdfBitmap();text=std::move(document.text);toc=std::move(document.chapters);bookmarkMode=false;readingMenu=false;directoryVisible=false;findVisible=false;wheelRemainder=0;wheelBoundaryArmed=false;
        if(!pdf){auto replaced=replacedDocument({text,toc},state.replaceRules,current()->title);text=std::move(replaced.text);toc=std::move(replaced.chapters);}
        auto b=current(); b->length=pdf?pdf->pages():(long)text.size(); b->opened=now(); state.lastBook=b->path;
        long target=std::clamp(b->position,0L,b->length);
        SendMessageW(editor,WM_SETREDRAW,FALSE,0);
        SetWindowTextW(editor,text.c_str()); applyReadingStyle(); changeMode(Page::Reading);populateList();updateFrame();layout();
        SendMessageW(editor,WM_SETREDRAW,TRUE,0); jump(target);
        notice=L"已打开 · "+b->title; persist();
    }catch(const std::exception& e){failure(L"无法打开书籍",e);}
}
std::vector<std::wstring> chooseFiles(const wchar_t* filter,bool multi=false,bool save=false,const wchar_t* extension=L"json",const std::wstring& suggested=L""){
    std::vector<wchar_t> buffer(65536);if(!suggested.empty())lstrcpynW(buffer.data(),suggested.c_str(),(int)buffer.size()); OPENFILENAMEW of{}; of.lStructSize=sizeof(of); of.hwndOwner=window;
    of.lpstrFilter=filter; of.lpstrFile=buffer.data(); of.nMaxFile=(DWORD)buffer.size();
    of.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|(save?OFN_OVERWRITEPROMPT:OFN_FILEMUSTEXIST)|(multi?OFN_ALLOWMULTISELECT:0);
    if(save) of.lpstrDefExt=extension;
    if(!(save?GetSaveFileNameW(&of):GetOpenFileNameW(&of))) return {};
    std::vector<std::wstring> result; std::wstring first=buffer.data();
    auto next=buffer.data()+first.size()+1;
    if(!multi || !*next) result.push_back(first);
    else while(*next){result.push_back((fs::path(first)/next).wstring()); next+=wcslen(next)+1;}
    return result;
}
void importBooks(const std::vector<std::wstring>& paths){
    if(busy){error(L"任务进行中");return;}
    captureProgress(); int last=-1,added=0;
    for(auto& file:paths){
        auto ext=fs::path(file).extension().wstring(); std::transform(ext.begin(),ext.end(),ext.begin(),::towlower);
        if(ext!=L".txt"&&ext!=L".epub"&&ext!=L".pdf"&&ext!=L".html"&&ext!=L".htm"&&ext!=L".md"){error(L"请选择 TXT、EPUB、PDF、HTML 或 Markdown 文件。"); continue;}
        auto path=fs::absolute(file).lexically_normal().wstring();
        auto found=std::find_if(state.books.begin(),state.books.end(),[&](const Book& b){return _wcsicmp(b.path.c_str(),path.c_str())==0;});
        if(found!=state.books.end()){last=(int)(found-state.books.begin()); continue;}
        try {
            Book b; b.path=path; b.title=fs::path(path).stem().wstring();
            if(ext==L".pdf"){PdfDocument check;check.open(path);b.length=check.pages();}else{auto content=loadDocument(path);if(content.text.empty())throw std::runtime_error("Empty file");b.length=(long)content.text.size();}
            state.books.push_back(b); last=(int)state.books.size()-1; ++added;
        }catch(const std::exception& e){failure(L"无法导入："+fs::path(file).filename().wstring(),e);}
    }
    notice=L"已添加 "+std::to_wstring(added)+L" 本";
    if(last>=0 && paths.size()==1) openBook(last); else setPage(Page::Shelf);
    persist(); repaint();
}
void mergeSources(const std::vector<Source>& incoming){
    for(auto& source:incoming){auto it=std::find_if(state.sources.begin(),state.sources.end(),[&](const Source& v){return v.url==source.url;});if(it==state.sources.end())state.sources.push_back(source);else *it=source;}
    refreshSourcePick();notice=L"已导入 "+std::to_wstring(incoming.size())+L" 个书源";setPage(Page::Sources);
}
void importSources(const std::vector<std::wstring>& supplied={}){
    auto paths=supplied.empty()?chooseFiles(L"Legado 书源 JSON (*.json)\0*.json\0\0",true):supplied; if(paths.empty()) return;
    for(auto& path:paths)try {
        if(fs::file_size(path)>16*1024*1024) throw std::runtime_error("Source file exceeds 16 MB");
        std::ifstream file(fs::path(path),std::ios::binary); std::string raw((std::istreambuf_iterator<char>(file)),{});
        auto incoming=parseSources(utf8(decode(raw))); // Accept UTF-8 / UTF-16 / GB18030 JSON.
        // Preserve full source rules separately, including unimplemented rule fields.
        auto dir=statePath.parent_path()/L"source-imports"; fs::create_directories(dir);
        fs::copy_file(path,dir/(std::to_wstring(now())+L"-"+fs::path(path).filename().wstring()),fs::copy_options::overwrite_existing);
        mergeSources(incoming);
    } catch(const std::exception& e){failure(L"书源导入失败",e);}
}
void refreshSourcePick(){
    int previous=(int)SendMessageW(sourcePick,CB_GETCURSEL,0,0);SendMessageW(sourcePick,CB_RESETCONTENT,0,0);SendMessageW(sourcePick,CB_ADDSTRING,0,(LPARAM)L"所有启用书源");
    for(auto& s:state.sources)SendMessageW(sourcePick,CB_ADDSTRING,0,(LPARAM)(s.name+(s.enabled?L"":L"（停用）")).c_str());
    SendMessageW(sourcePick,CB_SETCURSEL,std::clamp(previous,0,(int)state.sources.size()),0);
}
void beginWork(WorkResult::Kind kind,std::function<void(WorkResult&)> task){
    if(busy){error(L"任务进行中");return;}
    if(worker.joinable())worker.join();cancelWork=false;busy=true;activeWork=kind;int epoch=navigationEpoch;HWND target=window;
    worker=std::thread([kind,task=std::move(task),epoch,target]{auto result=std::make_unique<WorkResult>();result->kind=kind;result->epoch=epoch;CoInitializeEx(nullptr,COINIT_MULTITHREADED);try{task(*result);}catch(const std::exception& e){result->error=e.what();}catch(...){result->error="Unexpected background task error";}CoUninitialize();if(PostMessageW(target,WorkDone,0,(LPARAM)result.get()))result.release();});
    notice=L"处理中…";layout();
}
void importNetworkSources(){
    std::vector<PromptField> fields={{L"书源地址",L"https://"}};
    if(promptForm(window,L"网络导入",L"",fields)){auto url=fields[0].value;beginWork(WorkResult::Kind::ImportSources,[url](WorkResult& r){r.sources=downloadSources(url,&cancelWork);});}
}
void importReplacementFiles(const std::vector<std::wstring>& files){
    for(auto& file:files){auto rules=parseReplaceRules(utf8(decode(readBytes(file,16*1024*1024))));for(auto& rule:rules){auto old=std::find_if(state.replaceRules.begin(),state.replaceRules.end(),[&](const ReplaceRule& r){return r.name==rule.name&&r.pattern==rule.pattern&&r.scope==rule.scope;});if(old==state.replaceRules.end())state.replaceRules.push_back(std::move(rule));else *old=std::move(rule);}}
    notice=L"已导入 "+std::to_wstring(state.replaceRules.size())+L" 条规则";populateList();persist();layout();
}
void importDroppedFiles(const std::vector<std::wstring>& files){
    auto target=page;std::vector<std::wstring> books;
    for(auto& file:files){if(_wcsicmp(fs::path(file).extension().c_str(),L".json")!=0){books.push_back(file);continue;}
        try{if(target==Page::Sources)importSources({file});else if(target==Page::Replacements)importReplacementFiles({file});else {auto raw=utf8(decode(readBytes(file,16*1024*1024)));auto value=nlohmann::json::parse(raw);auto first=value.is_array()?(value.empty()?nlohmann::json{}:value[0]):value;if(first.contains("bookSourceName"))importSources({file});else if(first.contains("pattern")){setPage(Page::Replacements);importReplacementFiles({file});}else throw std::runtime_error("无法识别 JSON 文件");}}
        catch(const std::exception& e){failure(L"导入失败",e);}
    }if(!books.empty())importBooks(books);
}
void replacementAction(int action){
    int index=(int)SendMessageW(list,LB_GETCURSEL,0,0);
    try{
        if(action==RuleImport){auto files=chooseFiles(L"替换规则 JSON (*.json)\0*.json\0\0");if(files.empty())return;importReplacementFiles(files);return;}
        else if(action==RuleExport){auto files=chooseFiles(L"替换规则 JSON (*.json)\0*.json\0\0",false,true);if(files.empty())return;std::ofstream out(fs::path(files[0]),std::ios::binary);out<<exportReplaceRules(state.replaceRules);if(!out)throw std::runtime_error("规则导出失败");return;}
        else if(action==AddRule||action==EditRule){if(action==EditRule&&(index<0||index>=(int)state.replaceRules.size()))return;ReplaceRule r=action==AddRule?ReplaceRule{}:state.replaceRules[index];
            std::vector<PromptField> fields={{L"名称",r.name},{L"匹配内容",r.pattern},{L"替换内容",r.replacement},{L"书名",r.scope},{L"正则表达式",r.regex?L"1":L"0",false,false,true},{L"启用",r.enabled?L"1":L"0",false,false,true}};
            if(!promptForm(window,L"替换规则",L"",fields))return;r.name=fields[0].value;r.pattern=fields[1].value;r.replacement=fields[2].value;r.scope=fields[3].value;r.regex=fields[4].value==L"1";r.enabled=fields[5].value==L"1";validateReplaceRule(r);if(action==AddRule)state.replaceRules.push_back(r);else state.replaceRules[index]=r;
        }else if(action==ToggleRule&&index>=0&&index<(int)state.replaceRules.size()){if(!state.replaceRules[index].enabled)validateReplaceRule(state.replaceRules[index]);state.replaceRules[index].enabled=!state.replaceRules[index].enabled;}
        populateList();persist();layout();
    }catch(const std::exception& e){failure(L"替换规则处理失败",e);}
}
void installOnlineText(int index,int chapter,const std::wstring& body,long position){
    if(index<0||index>=(int)state.books.size())return;captureProgress();stopSpeech();pdf.reset();resetPdfBitmap();active=index;current()->chapterIndex=chapter;current()->position=position;current()->opened=now();current()->length=(long)body.size();state.lastBook=current()->path;
    text=replacedChapter(body,state.replaceRules,current()->title);current()->length=(long)text.size();toc.clear();for(int i=0;i<(int)current()->onlineChapters.size();++i)toc.push_back({current()->onlineChapters[i].title,i});
    bookmarkMode=false;readingMenu=false;directoryVisible=false;{FrameUpdate frame;SetWindowTextW(editor,text.c_str());applyReadingStyle();changeMode(Page::Reading);populateList();updateFrame();layout();jump(position);}persist();prefetch.schedule(*current(),chapter);
}
void openOnline(int index,int chapter,long position){
    if(index<0||index>=(int)state.books.size()||chapter<0||chapter>=(int)state.books[index].onlineChapters.size())return;
    auto book=state.books[index];
    auto cache=chapterCachePath(book,chapter);if(fs::exists(cache)){pendingChapter.reset();try{installOnlineText(index,chapter,loadText(cache),position);return;}catch(const std::exception& e){failure(L"章节读取失败",e);return;}}
    if(busy){if(readingBackground()){pendingChapter=ChapterRequest{index,chapter,position};cancelWork=true;}return;}
    beginWork(WorkResult::Kind::Chapter,[book,index,chapter,position](WorkResult& r){r.bookIndex=index;r.chapterIndex=chapter;r.position=position;r.body=onlineChapter(book,chapter,&cancelWork);});
}
std::wstring controlText(HWND control){int n=GetWindowTextLengthW(control);std::wstring s(n+1,L'\0');GetWindowTextW(control,s.data(),n+1);s.resize(n);return s;}
void updateSearchResults(std::vector<SearchHit> incoming,bool append){
    FrameUpdate frame;int selected=(int)SendMessageW(list,LB_GETCURSEL,0,0),top=(int)SendMessageW(list,LB_GETTOPINDEX,0,0);std::optional<SearchHit> chosen,topHit;
    if(page==Page::Search&&selected>=0&&selected<(int)hits.size())chosen=hits[selected];if(page==Page::Search&&top>0&&top<(int)hits.size())topHit=hits[top];
    if(!append)hits.clear();for(auto& item:incoming)if(std::none_of(hits.begin(),hits.end(),[&](const SearchHit& old){return old.url==item.url&&old.source.url==item.source.url;}))hits.push_back(std::move(item));
    rankSearchHits(hits,activeSearchKey);populateList();for(int i=0;i<(int)hits.size();++i){if(chosen&&hits[i].url==chosen->url&&hits[i].source.url==chosen->source.url)SendMessageW(list,LB_SETCURSEL,i,0);if(topHit&&hits[i].url==topHit->url&&hits[i].source.url==topHit->source.url)SendMessageW(list,LB_SETTOPINDEX,i,0);}
}
void attachRelatedEditions(Book& book,const SearchHit& selected){
    for(auto& hit:hits)if(sameBook(selected,hit))addBookEdition(book,hit);addBookEdition(book,selected);
    for(auto& old:state.books){SearchHit identity;identity.title=old.title;identity.author=old.author;if(!old.sourceRule.empty()&&sameBook(selected,identity))for(auto& e:old.editions)if(std::none_of(book.editions.begin(),book.editions.end(),[&](const BookEdition& item){return item.bookUrl==e.bookUrl&&item.sourceUrl==e.sourceUrl;}))book.editions.push_back(e);}
}
void switchBookSource(int bookIndex,int editionIndex){
    if(bookIndex<0||bookIndex>=(int)state.books.size()||editionIndex<0||editionIndex>=(int)state.books[bookIndex].editions.size())return;
    if(busy){if(readingBackground()){pendingEdition=std::make_pair(bookIndex,editionIndex);cancelWork=true;return;}error(L"任务进行中");return;}
    captureProgress();rememberBookEdition(state.books[bookIndex]);auto previous=state.books[bookIndex];auto edition=previous.editions[editionIndex];
    if(edition.bookUrl==previous.bookUrl&&edition.rules==previous.sourceRule){if(page!=Page::Reading||active!=bookIndex)openBook(bookIndex);return;}
    prefetch.cancel();beginWork(WorkResult::Kind::SwitchEdition,[previous,edition,bookIndex](WorkResult& r){
        SearchHit hit;hit.title=previous.title;hit.author=previous.author;hit.url=edition.bookUrl;hit.tocUrl=edition.tocUrl;hit.source={edition.name,edition.sourceUrl,{},true,edition.rules};Book replacement;if(edition.visited&&!edition.chapters.empty()){replacement=previous;replacement.sourceRule=edition.rules;replacement.bookUrl=edition.bookUrl;replacement.onlineChapters=edition.chapters;}else replacement=loadOnlineBook(hit,&cancelWork);
        int chapter=matchedChapter(previous,replacement);r.body=onlineChapter(replacement,chapter,&cancelWork);replacement.path=previous.path;replacement.editions=previous.editions;replacement.bookmarks=previous.bookmarks;
        for(auto& mark:replacement.bookmarks)if(mark.chapterIndex>=0){auto reference=previous;reference.chapterIndex=mark.chapterIndex;mark.chapterIndex=matchedChapter(reference,replacement);}
        r.bookIndex=bookIndex;r.chapterIndex=chapter;r.position=edition.visited&&edition.chapterIndex==chapter?edition.position:previous.length>0?(long)(std::clamp((double)previous.position/previous.length,0.0,1.0)*r.body.size()):0;r.book=std::move(replacement);
    });
}
void findBookSources(){
    if(!isOnline()||busy)return;captureProgress();rememberBookEdition(*current());int index=active;auto book=*current();auto sources=state.sources;HWND target=window;int epoch=navigationEpoch;findingSources=true;
    beginWork(WorkResult::Kind::FindSources,[book,index,sources,target,epoch](WorkResult& r){r.bookIndex=index;std::atomic_size_t next{0};std::mutex mutex;int done=0;SearchHit identity;identity.title=book.title;identity.author=book.author;
        auto run=[&]{CoInitializeEx(nullptr,COINIT_MULTITHREADED);for(;;){auto i=next.fetch_add(1);if(i>=sources.size()||cancelWork.load())break;if(!sources[i].enabled)continue;auto batch=std::make_unique<WorkResult>();batch->epoch=epoch;batch->bookIndex=index;
            try{for(auto& hit:searchSource(sources[i],book.title,1,&cancelWork))if(sameBook(identity,hit))batch->hits.push_back(std::move(hit));}catch(const std::exception&){}
            {std::lock_guard<std::mutex> lock(mutex);r.hits.insert(r.hits.end(),batch->hits.begin(),batch->hits.end());batch->chapterIndex=++done;batch->foundPage=(int)sources.size();if(PostMessageW(target,EditionBatch,0,(LPARAM)batch.get()))batch.release();}
        }CoUninitialize();};std::vector<std::thread> threads;for(size_t i=0;i<std::min<size_t>(6,sources.size());++i)threads.emplace_back(run);for(auto& t:threads)t.join();
    });
}
void sourceMenu(){
    if(!isOnline())return;captureProgress();rememberBookEdition(*current());std::vector<std::wstring> labels;int selected=0;
    for(int i=0;i<(int)current()->editions.size();++i){auto& e=current()->editions[i];bool chosen=e.bookUrl==current()->bookUrl&&e.rules==current()->sourceRule;if(chosen)selected=i;labels.push_back(e.name+(chosen?L" ✓":L"")+L" · "+e.sourceUrl);}
    int choice=chooseItem(window,L"切换书源",labels,selected,L"查找书源");if(choice==-1)findBookSources();else if(choice>0)switchBookSource(active,choice-1);
}
void startSearch(bool explore,int number=1){
    if(busy){error(L"任务进行中");return;}
    auto key=controlText(keyword);if(key.empty()&&!explore){SetFocus(keyword);return;}
    int choice=(int)SendMessageW(sourcePick,CB_GETCURSEL,0,0);std::vector<Source> selected;
    if(choice>0&&choice<=(int)state.sources.size()){if(state.sources[choice-1].enabled)selected.push_back(state.sources[choice-1]);}
    else {if(explore){error(L"未选择书源");return;}for(auto& s:state.sources)if(s.enabled)selected.push_back(s);}
    if(selected.empty()){error(L"无可用书源");return;}
    activeSearchKey=key;searching=true;pendingSearchHit.reset();hits.clear();searchErrors.clear();populateList();int epoch=navigationEpoch;HWND target=window;
    beginWork(WorkResult::Kind::Search,[selected,key,explore,number,epoch,target](WorkResult& r){
        r.resultPage=number;r.explore=explore;std::atomic_size_t next{0};std::mutex mutex;int completed=0;
        auto search=[&]{CoInitializeEx(nullptr,COINIT_MULTITHREADED);for(;;){size_t index=next.fetch_add(1);if(index>=selected.size()||cancelWork.load())break;auto batch=std::make_unique<WorkResult>();batch->epoch=epoch;
            try{batch->hits=searchSource(selected[index],key,number,&cancelWork,explore);}catch(const std::exception& e){batch->details=utf8(selected[index].name)+": "+e.what()+"\n";}
            {std::lock_guard<std::mutex> lock(mutex);r.hits.insert(r.hits.end(),batch->hits.begin(),batch->hits.end());r.details+=batch->details;batch->bookIndex=++completed;batch->chapterIndex=(int)selected.size();if(PostMessageW(target,SearchBatch,0,(LPARAM)batch.get()))batch.release();}
        }CoUninitialize();};
        std::vector<std::thread> threads;for(size_t i=0;i<std::min<size_t>(6,selected.size());++i)threads.emplace_back(search);for(auto& t:threads)t.join();
    });
}
void loadSearchHit(SearchHit hit){
    for(int i=0;i<(int)state.books.size();++i){auto& book=state.books[i];SearchHit identity;identity.title=book.title;identity.author=book.author;
        if(!book.sourceRule.empty()&&(book.bookUrl==hit.url||sameBook(identity,hit))){rememberBookEdition(book);attachRelatedEditions(book,hit);if(book.bookUrl==hit.url&&book.sourceRule==hit.source.rules){openBook(i);return;}for(int e=0;e<(int)book.editions.size();++e)if(book.editions[e].bookUrl==hit.url&&book.editions[e].sourceUrl==hit.source.url){switchBookSource(i,e);return;}}
    }
    Book related;related.title=hit.title;related.author=hit.author;attachRelatedEditions(related,hit);
    beginWork(WorkResult::Kind::AddOnline,[hit,related](WorkResult& r){r.book=loadOnlineBook(hit,&cancelWork);for(auto& e:related.editions)if(std::none_of(r.book.editions.begin(),r.book.editions.end(),[&](const BookEdition& item){return item.bookUrl==e.bookUrl&&item.sourceUrl==e.sourceUrl;}))r.book.editions.push_back(e);r.body=onlineChapter(r.book,0,&cancelWork);});
}

void openSearchHit(int index){
    if(index<0||index>=(int)hits.size())return;
    if(busy&&searching){pendingSearchHit=hits[index];cancelWork=true;notice=L"正在打开…";repaint();return;}
    loadSearchHit(hits[index]);
}

void loadFeed(){
    auto url=controlText(feedUrl);if(url.empty()){SetFocus(feedUrl);return;}
    beginWork(WorkResult::Kind::Feed,[url](WorkResult& r){r.articles=readFeed(url,&cancelWork);r.title=url;});
}
void openArticle(int index){
    if(index<0||index>=(int)articles.size())return;auto article=articles[index];beginWork(WorkResult::Kind::Article,[article](WorkResult& r){auto html=article.html;if(html.empty())html=utf8(decode(httpRequest(article.url,L"GET",{},{},&cancelWork).body));r.body=article.title+L"\r\r"+htmlText(html);r.title=article.title;auto dir=dataDirectory()/L"articles";fs::create_directories(dir);auto path=dir/(std::to_wstring(std::hash<std::wstring>{}(article.url))+L".txt");auto content=utf8(r.body);std::ofstream out(path,std::ios::binary);out.write(content.data(),content.size());if(!out)throw std::runtime_error("Cannot save RSS article");r.book.path=path.wstring();r.book.title=article.title;r.book.length=(long)r.body.size();});
}
void synchronize(){
    std::vector<PromptField> fields={{L"远端文件地址",state.settings.webdavUrl},{L"用户名",state.settings.webdavUser},{L"密码",{},true}};
    int action=promptForm(window,L"WebDAV",L"",fields,{L"上传备份",L"下载恢复"});if(!action)return;
    auto url=fields[0].value,user=fields[1].value,password=fields[2].value;if(url.empty())return;state.settings.webdavUrl=url;state.settings.webdavUser=user;persist();auto snapshot=state;
    if(action==1)beginWork(WorkResult::Kind::SyncUpload,[url,user,password,snapshot](WorkResult&){auto path=dataDirectory()/L"sync-upload.json";saveState(path,snapshot);httpRequest(url,L"PUT",readBytes(path),{{L"Content-Type",L"application/json; charset=utf-8"}},&cancelWork,user,password);});
    else beginWork(WorkResult::Kind::SyncDownload,[url,user,password](WorkResult& r){auto res=httpRequest(url,L"GET",{},{},&cancelWork,user,password);auto path=dataDirectory()/L"sync-download.json";{std::ofstream out(path,std::ios::binary);out.write(res.body.data(),res.body.size());if(!out)throw std::runtime_error("Cannot save downloaded backup");}r.restored=loadState(path);});
}
void sourceAction(int action){
    int index=(int)SendMessageW(list,LB_GETCURSEL,0,0);if(page!=Page::Sources||index<0||index>=(int)state.sources.size())return;
    if(action==ToggleSource){state.sources[index].enabled=!state.sources[index].enabled;populateList();persist();return;}
    if(action==EditSource){std::vector<PromptField> fields={{L"JSON",wide(state.sources[index].rules),false,true}};if(promptForm(window,L"编辑书源",L"",fields)){try{auto incoming=parseSources(utf8(fields[0].value));if(incoming.size()!=1)throw std::runtime_error("Expected exactly one source object");state.sources[index]=incoming[0];populateList();persist();}catch(const std::exception& e){failure(L"书源格式错误",e);}}return;}
    if(action==DebugSource){auto source=state.sources[index];std::vector<PromptField> fields={{L"页面地址",source.url},{L"规则",L"body@text"}};
        if(promptForm(window,L"规则测试",L"",fields)){auto url=fields[0].value,rule=fields[1].value;beginWork(WorkResult::Kind::Debug,[url,rule](WorkResult& r){auto response=httpRequest(url,L"GET",{},{},&cancelWork);r.body=wide(Rules({response.url,{},1,&cancelWork}).value(utf8(decode(response.body)),utf8(rule))).substr(0,6000);});}}
}
void finishWork(WorkResult* raw){
    std::unique_ptr<WorkResult> result(raw);if(worker.joinable())worker.join();busy=false;bool cancelled=cancelWork.load()||result->epoch!=navigationEpoch;cancelWork=false;layout();if(result->kind==WorkResult::Kind::Search)searching=false;if(result->kind==WorkResult::Kind::FindSources)findingSources=false;if(closing||cancelled){if(!closing&&pendingChapter&&result->epoch==navigationEpoch&&page==Page::Reading){auto request=*pendingChapter;pendingChapter.reset();openOnline(request.book,request.chapter,request.position);return;}pendingChapter.reset();if(!closing&&pendingEdition&&result->epoch==navigationEpoch){auto request=*pendingEdition;pendingEdition.reset();switchBookSource(request.first,request.second);return;}if(!closing&&pendingSearchHit&&page==Page::Search&&result->epoch==navigationEpoch){auto hit=std::move(*pendingSearchHit);pendingSearchHit.reset();loadSearchHit(std::move(hit));return;}pendingEdition.reset();pendingSearchHit.reset();notice=L"任务已取消";repaint();return;}
    if(!result->error.empty()){notice=L"任务失败";error(wide(result->error));repaint();return;}
    switch(result->kind){
    case WorkResult::Kind::ImportSources:mergeSources(result->sources);break;
    case WorkResult::Kind::Search:searchErrors=wide(result->details);updateSearchResults(std::move(result->hits),false);searchPage=result->resultPage;discovery=result->explore;notice=L"第 "+std::to_wstring(searchPage)+L" 页 · "+std::to_wstring(hits.size())+L" 个结果";if(!result->details.empty())notice+=L" · 部分书源失败";layout();break;
    case WorkResult::Kind::AddOnline:state.books.push_back(std::move(result->book));installOnlineText((int)state.books.size()-1,0,result->body,0);break;
    case WorkResult::Kind::FindSources:for(auto& hit:result->hits)addBookEdition(state.books[result->bookIndex],hit);persist();notice=L"已找到 "+std::to_wstring(state.books[result->bookIndex].editions.size())+L" 个书源";layout();break;
    case WorkResult::Kind::SwitchEdition:state.books[result->bookIndex]=std::move(result->book);installOnlineText(result->bookIndex,result->chapterIndex,result->body,result->position);rememberBookEdition(*current());persist();break;
    case WorkResult::Kind::Chapter:installOnlineText(result->bookIndex,result->chapterIndex,result->body,result->position);break;
    case WorkResult::Kind::Feed:articles=std::move(result->articles);if(std::find(state.feeds.begin(),state.feeds.end(),result->title)==state.feeds.end()){state.feeds.push_back(result->title);SendMessageW(feedUrl,CB_ADDSTRING,0,(LPARAM)result->title.c_str());}notice=std::to_wstring(articles.size())+L" 篇文章";populateList();layout();persist();break;
    case WorkResult::Kind::Article:{int index=-1;for(int i=0;i<(int)state.books.size();++i)if(state.books[i].path==result->book.path)index=i;if(index<0){state.books.push_back(result->book);index=(int)state.books.size()-1;}openBook(index);break;}
    case WorkResult::Kind::PdfSearch:if(result->foundPage>=0){jump(result->foundPage);notice=L"第 "+std::to_wstring(result->foundPage+1)+L" 页";}else error(L"无匹配结果");break;
    case WorkResult::Kind::SyncUpload:notice=L"WebDAV 备份已上传";break;
    case WorkResult::Kind::SyncDownload:if(MessageBoxW(window,(L"恢复 "+std::to_wstring(result->restored.books.size())+L" 本书并替换当前数据？").c_str(),L"恢复远端备份",MB_YESNO|MB_ICONQUESTION)==IDYES){persist();saveState(statePath.parent_path()/L"before-restore.json",state);stopSpeech();active=-1;pdf.reset();text.clear();toc.clear();bookTasks.cancelAndWait();state=std::move(result->restored);applyReadingStyle();setPage(Page::Shelf);notice=L"已恢复 WebDAV 备份";}break;
    case WorkResult::Kind::Debug:error(result->body.empty()?L"规则没有匹配到内容":result->body);break;
    case WorkResult::Kind::Cache:notice=L"缓存完成";break;
    }repaint();
}
void removeShelfBook(int selected){
    if(selected<0||selected>=(int)state.books.size())return;
    if(busy){error(L"任务进行中");return;}
    if(!bookTasks.cancelAndWait()){error(L"书籍任务尚未停止");return;}
    if(!prefetch.cancelAndWait()){error(L"章节任务尚未停止");return;}
    try{
        std::vector<std::wstring> notices;removeLibraryBook(statePath.parent_path(),state,(size_t)selected,notices);
        if(active==selected){stopSpeech();active=-1;pdf.reset();resetPdfBitmap();text.clear();toc.clear();SetWindowTextW(editor,L"");}
        else if(active>selected)--active;
        populateList();repaint();for(auto& notice:notices)error(notice);
    }catch(const std::exception& e){failure(L"移出书架失败",e);}
}
void removeSelection(){
    int selected=(int)SendMessageW(list,LB_GETCURSEL,0,0); if(selected<0) return;
    if(page==Page::Shelf){
        if(busy){error(L"任务进行中");return;}
        if(MessageBoxW(window,(L"移除《"+state.books[selected].title+L"》及阅读记录？").c_str(),L"移出书架",MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
        removeShelfBook(selected);return;
    } else if(page==Page::Replacements){state.replaceRules.erase(state.replaceRules.begin()+selected);
    } else if(page==Page::Sources){state.sources.erase(state.sources.begin()+selected);}
    else if(bookmarkMode && current()){current()->bookmarks.erase(current()->bookmarks.begin()+selected);}
    populateList(); persist(); repaint();
}
void navigateChapter(int direction){
    if(page!=Page::Reading||!current()||(busy&&!readingBackground()))return;
    if(isPdf()){long next=visiblePosition()+direction;if(next>=0&&next<pdf->pages())jump(next);return;}
    if(isOnline()){int next=current()->chapterIndex+direction;if(next>=0&&next<(int)current()->onlineChapters.size())openOnline(active,next);return;}
    long pos=visiblePosition();int i=0;for(int n=0;n<(int)toc.size();++n)if(toc[n].position<=pos)i=n;
    int next=i+direction;if(next<0||next>=(int)toc.size())return;jump(toc[next].position);
    if(!bookmarkMode)SendMessageW(list,LB_SETCURSEL,next,0);
}
ITextDocument* readerDocument(HWND hwnd){
    IUnknown* ole=nullptr;ITextDocument* document=nullptr;SendMessageW(hwnd,EM_GETOLEINTERFACE,0,(LPARAM)&ole);if(!ole)return nullptr;
    static const IID id={0x8cc497c0,0xa1df,0x11ce,{0x80,0x98,0x00,0xaa,0x00,0x47,0xbe,0x5d}};
    ole->QueryInterface(id,(void**)&document);ole->Release();return document;
}
bool readerAtBottom(){
    auto last=text.find_last_not_of(L"\r\n \t");if(last==std::wstring::npos)return true;
    auto document=readerDocument(editor);if(document){
        ITextRange* range=nullptr;HRESULT result=document->Range((long)last,(long)last,&range);long x=0,bottom=0;
        if(SUCCEEDED(result)&&range){result=range->GetPoint(tomStart|tomClientCoord|512|TA_BOTTOM,&x,&bottom);range->Release();}document->Release();
        if(result==S_OK){RECT format{};SendMessageW(editor,EM_GETRECT,0,(LPARAM)&format);return bottom<=format.bottom+1;}
    }
    SCROLLINFO info{sizeof(info),SIF_RANGE|SIF_PAGE|SIF_POS};return GetScrollInfo(editor,SB_VERT,&info)&&info.nPage&&info.nPos>=std::max(info.nMin,info.nMax-(int)info.nPage+1);
}
void scrollReadingPage(bool down){
    if(isPdf()){navigateChapter(down?1:-1);return;}
    if(down&&readerAtBottom()){navigateChapter(1);return;}
    SendMessageW(editor,WM_VSCROLL,down?SB_PAGEDOWN:SB_PAGEUP,0);
}
bool readingShortcut(UINT key,bool control,bool alt,bool shift,HWND focus){
    if(page!=Page::Reading)return false;
    bool body=focus==editor||focus==pdfView||focus==window;
    if((key==VK_LEFT||key==VK_RIGHT)&&!shift&&(alt||control||body)){navigateChapter(key==VK_RIGHT?1:-1);return true;}
    if((key==VK_PRIOR||key==VK_NEXT)&&control){navigateChapter(key==VK_NEXT?1:-1);return true;}
    if(control&&shift&&key=='H'){command(Hover);return true;}
    if(control&&key=='T'){command(Contents);return true;}
    if(control&&key=='F'){command(ReadingFind);return true;}
    if(control&&key=='D'){command(Mark);return true;}
    if(control&&key=='B'){command(Marks);return true;}
    if(control&&(key==VK_OEM_PLUS||key==VK_ADD||key==VK_OEM_MINUS||key==VK_SUBTRACT)){command(key==VK_OEM_PLUS||key==VK_ADD?Larger:Smaller);return true;}
    if(key==VK_F3){findNext();return true;}
    if(body&&!control&&!alt&&(key==VK_SPACE||(!shift&&(key==VK_NEXT||key==VK_PRIOR)))){scrollReadingPage(key==VK_NEXT||(key==VK_SPACE&&!shift));return true;}
    if(body&&!control&&!alt&&!shift&&(key==VK_UP||key==VK_DOWN)){if(isPdf())navigateChapter(key==VK_DOWN?1:-1);else SendMessageW(editor,EM_LINESCROLL,0,key==VK_DOWN?1:-1);return true;}
    if(body&&!control&&!alt&&!shift&&(key==VK_HOME||key==VK_END)){if(isPdf())jump(key==VK_HOME?0:pdf->pages()-1);else SendMessageW(editor,WM_VSCROLL,key==VK_HOME?SB_TOP:SB_BOTTOM,0);return true;}
    return false;
}
HMENU createReadingMoreMenu(){
    HMENU menu=CreatePopupMenu(),marks=CreatePopupMenu(),reading=CreatePopupMenu(),windowMenu=CreatePopupMenu();
    AppendMenuW(marks,MF_STRING,Marks,L"书签列表\tCtrl+B");AppendMenuW(marks,MF_STRING,Mark,L"添加书签\tCtrl+D");AppendMenuW(menu,MF_POPUP,(UINT_PTR)marks,L"书签");
    AppendMenuW(reading,MF_STRING,ReadingFind,L"查找\tCtrl+F");AppendMenuW(reading,MF_STRING,Theme,L"主题与排版");AppendMenuW(reading,MF_STRING,ExportBook,L"导出书籍");AppendMenuW(reading,MF_STRING,Speak,speaking?L"停止朗读":L"朗读");if(isOnline())AppendMenuW(reading,MF_STRING,SwitchSource,L"切换书源");AppendMenuW(menu,MF_POPUP,(UINT_PTR)reading,L"阅读");
    AppendMenuW(windowMenu,MF_STRING,FullScreen,fullScreen?L"退出全屏\tF11":L"全屏\tF11");AppendMenuW(windowMenu,MF_STRING,Library,L"返回书架");AppendMenuW(menu,MF_POPUP,(UINT_PTR)windowMenu,L"窗口");
    if(busy||bookTasks.active())AppendMenuW(menu,MF_STRING,CancelWork,L"取消任务");AppendMenuW(menu,MF_STRING,HideMenu,L"收起\tEsc");
    return menu;
}
#include "reading_popup.inl"
void readingMoreMenu(){
    if(page!=Page::Reading||readingPopupOpen)return;
    RECT anchor{};GetWindowRect(GetDlgItem(window,ReadingMore),&anchor);if(!IsWindowVisible(GetDlgItem(window,ReadingMore))){POINT cursor{};GetCursorPos(&cursor);anchor.right=cursor.x;anchor.bottom=cursor.y;}
    int choice=showReadingPopup(anchor);if(choice)command(choice);
}

void findNext(){
    wchar_t query[512]{}; GetWindowTextW(findEdit,query,512); if(!*query) {SetFocus(findEdit); return;}
    if(isPdf()){auto path=current()->path;int start=current()->position;std::wstring needle=query;beginWork(WorkResult::Kind::PdfSearch,[path,start,needle](WorkResult& r){PdfDocument doc;doc.open(path);for(int step=1;step<=doc.pages();++step){if(cancelWork.load())return;int page=(start+step)%doc.pages();if(doc.text(page).find(needle)!=std::wstring::npos){r.foundPage=page;break;}}});return;}
    CHARRANGE range{}; SendMessageW(editor,EM_EXGETSEL,0,(LPARAM)&range);
    FINDTEXTEXW f{}; f.chrg={range.cpMax,-1}; f.lpstrText=query;
    auto pos=SendMessageW(editor,EM_FINDTEXTEXW,FR_DOWN,(LPARAM)&f);
    if(pos<0 && range.cpMax>0){f.chrg={0,range.cpMax}; pos=SendMessageW(editor,EM_FINDTEXTEXW,FR_DOWN,(LPARAM)&f);}
    if(pos<0){error(L"没有找到这段文字。");return;}
    SendMessageW(editor,EM_EXSETSEL,0,(LPARAM)&f.chrgText); SendMessageW(editor,EM_SCROLLCARET,0,0);
    SetFocus(editor); repaint();
}
void addBookmark(){
    if(!current()) return; long pos=visiblePosition();
    int chapter=isOnline()?current()->chapterIndex:-1;
    for(auto& b:current()->bookmarks) if(b.position==pos&&b.chapterIndex==chapter){notice=L"这个位置已添加书签"; repaint(); return;}
    if(isPdf()){current()->bookmarks.push_back({L"第 "+std::to_wstring(pos+1)+L" 页",pos});notice=L"已添加 PDF 书签";if(bookmarkMode)populateList();persist();repaint();return;}
    auto start=text.find_first_not_of(L"\r \t　",pos); if(start==std::wstring::npos) start=pos;
    auto end=text.find(L'\r',start); if(end==std::wstring::npos) end=text.size();
    std::wstring title=text.substr(start,std::min<size_t>(32,end-start));
    current()->bookmarks.push_back({title.empty()?L"书签":title,pos,chapter});
    std::sort(current()->bookmarks.begin(),current()->bookmarks.end(),[](auto& a,auto& b){return a.chapterIndex==b.chapterIndex?a.position<b.position:a.chapterIndex<b.chapterIndex;});
    notice=L"已添加书签"; if(bookmarkMode) populateList(); persist(); repaint();
}
void backup(bool restore){
    auto files=chooseFiles(L"阅读数据 (*.json)\0*.json\0\0",false,!restore); if(files.empty()) return;
    try{
        if(restore){
            State incoming=loadState(files[0]);
            if(MessageBoxW(window,L"恢复并替换当前数据？",L"恢复数据",MB_YESNO|MB_ICONQUESTION)!=IDYES) return;
            persist(); saveState(statePath.parent_path()/L"before-restore.json",state);
            stopSpeech(); active=-1;pdf.reset();text.clear(); toc.clear(); bookTasks.cancelAndWait();state=std::move(incoming); applyReadingStyle(); setPage(Page::Shelf); notice=L"已恢复";
        } else{captureProgress(); saveState(files[0],state); notice=L"已备份";}
        repaint();
    }catch(const std::exception& e){failure(L"备份或恢复失败。",e);}
}
void chooseFont(){
    long readingPosition=visiblePosition();
    LOGFONTW lf{}; lf.lfHeight=-MulDiv(state.settings.fontSize,dpi,72);lf.lfWeight=state.settings.fontWeight; lstrcpynW(lf.lfFaceName,state.settings.font.c_str(),LF_FACESIZE);
    CHOOSEFONTW cf{}; cf.lStructSize=sizeof(cf); cf.hwndOwner=window; cf.lpLogFont=&lf; cf.Flags=CF_SCREENFONTS|CF_INITTOLOGFONTSTRUCT|CF_LIMITSIZE|CF_EFFECTS;cf.rgbColors=state.settings.readerTextColor==CLR_INVALID?palette().ink:state.settings.readerTextColor; cf.nSizeMin=8; cf.nSizeMax=72;
    if(ChooseFontW(&cf)){state.settings.font=lf.lfFaceName; state.settings.fontSize=std::clamp((int)cf.iPointSize/10,8,72);state.settings.fontWeight=lf.lfWeight;state.settings.readerTextColor=cf.rgbColors; applyReadingStyle(); jump(readingPosition); persist();}
}
void toggleSpeech(){
    if(speaking){stopSpeech();return;}
    if(!voice && FAILED(CoCreateInstance(CLSID_SpVoice,nullptr,CLSCTX_ALL,IID_ISpVoice,(void**)&voice))){error(L"无法启动 Windows 语音服务。");return;}
    if(!voice) return;
    auto remaining=isPdf()?pdf->text(current()->position):text.substr(visiblePosition());
    if(FAILED(voice->Speak(remaining.c_str(),SPF_ASYNC|SPF_PURGEBEFORESPEAK|SPF_IS_NOT_XML,nullptr))){error(L"朗读启动失败");return;}
    speaking=true; SetWindowTextW(GetDlgItem(window,Speak),L"停止");
}
void toggleFullScreen(){
    if(!fullScreen){GetWindowPlacement(window,&placement); MONITORINFO mi{sizeof(mi)}; GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&mi);
        SetWindowLongPtrW(window,GWL_STYLE,GetWindowLongPtrW(window,GWL_STYLE)&~WS_OVERLAPPEDWINDOW);
        SetWindowPos(window,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_FRAMECHANGED);
    }else{SetWindowLongPtrW(window,GWL_STYLE,GetWindowLongPtrW(window,GWL_STYLE)|WS_OVERLAPPEDWINDOW); SetWindowPlacement(window,&placement); SetWindowPos(window,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);}
    fullScreen=!fullScreen;
    updateFrame();
}
void restoreHoveredWindow(){
    bool hidden=hover.hidden;hover.hidden=false;
    if(hidden)ShowWindow(window,SW_SHOWNOACTIVATE);
}
void hoverAtPoint(POINT mouse,bool modal=false){
    bool enabled=state.settings.hoverHide&&page==Page::Reading;
    if(!hover.hidden&&!IsIconic(window))GetWindowRect(window,&hoverBounds);
    // Use geometry, not foreground/focus ownership. Keep the rectangle after SW_HIDE.
    bool inMain=PtInRect(&hoverBounds,mouse)!=FALSE;
    auto action=hover.tick(enabled,inMain,modal,IsIconic(window)!=FALSE);
    if(action==HoverState::Action::Hide){
        captureProgress();ShowWindow(window,SW_HIDE);
    }else if(action==HoverState::Action::Show){ShowWindow(window,SW_SHOWNOACTIVATE);SetWindowPos(window,enabled?HWND_TOPMOST:HWND_NOTOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);}
}
void hoverTick(){
    POINT mouse{};if(!GetCursorPos(&mouse))return;
    GUITHREADINFO info{sizeof(info)};GetGUIThreadInfo(GetCurrentThreadId(),&info);
    HWND captured=GetCapture();bool dragging=captured&&(GetAsyncKeyState(VK_LBUTTON)&0x8000);
    RECT bounds{};GetWindowRect(window,&bounds);
    if(captured&&!dragging&&!PtInRect(&bounds,mouse)&&GetAncestor(captured,GA_ROOT)==window)ReleaseCapture();
    bool modal=readingPopupOpen||!IsWindowEnabled(window)||(info.flags&(GUI_INMENUMODE|GUI_POPUPMENUMODE|GUI_SYSTEMMENUMODE|GUI_INMOVESIZE))||dragging;
    hoverAtPoint(mouse,modal);
}
RECT completeReaderLines(HWND hwnd){
    RECT format{};SendMessageW(hwnd,EM_GETRECT,0,(LPARAM)&format);
    ITextDocument* document=readerDocument(hwnd);if(!document)return format;
    const long allowOffClient=512;
    long first=(long)SendMessageW(hwnd,EM_GETFIRSTVISIBLELINE,0,0);
    long count=(long)SendMessageW(hwnd,EM_GETLINECOUNT,0,0);
    for(long line=first;line<count;++line){
        long index=(long)SendMessageW(hwnd,EM_LINEINDEX,line,0);
        ITextRange* range=nullptr;if(FAILED(document->Range(index,index,&range))||!range)break;
        long x=0,top=0,bottom=0;
        HRESULT a=range->GetPoint(tomStart|tomClientCoord|allowOffClient|TA_TOP,&x,&top);
        HRESULT b=range->GetPoint(tomStart|tomClientCoord|allowOffClient|TA_BOTTOM,&x,&bottom);
        range->Release();if(a!=S_OK||b!=S_OK||bottom<=top)break;
        if(top>=format.bottom)break;
        if(top<format.top&&bottom>format.top)format.top=std::min(bottom,format.bottom);
        if(bottom>format.bottom){format.bottom=std::max(format.top,top);break;}
    }
    document->Release();return format;
}
void paintReader(HWND hwnd,HDC dc){
    RECT client{};GetClientRect(hwnd,&client);FillRect(dc,&client,bgBrush);
    RECT complete=completeReaderLines(hwnd);
    int saved=SaveDC(dc);IntersectClipRect(dc,complete.left,complete.top,complete.right,complete.bottom);
    CallWindowProcW(originalEditorProc,hwnd,WM_PRINTCLIENT,(WPARAM)dc,PRF_CLIENT);
    RestoreDC(dc,saved);
}
struct ReaderPointer {POINT down{},screen{};RECT bounds{};bool active=false,blank=false,moved=false,allowMenu=false;} readerPointer;
bool readerBlankAt(HWND hwnd,POINT point){
    RECT format=completeReaderLines(hwnd);if(!PtInRect(&format,point))return true;
    POINTL query{point.x,point.y};long index=(long)SendMessageW(hwnd,EM_CHARFROMPOS,0,(LPARAM)&query);
    if(index<0||index>=(long)text.size()||iswspace(text[index]))return true;
    auto document=readerDocument(hwnd);if(!document)return false;
    ITextRange* range=nullptr;long left=0,top=0,right=0,bottom=0;bool blank=false;
    if(SUCCEEDED(document->Range(index,index+1,&range))&&range){
        auto a=range->GetPoint(tomStart|tomClientCoord|TA_TOP,&left,&top);
        auto b=range->GetPoint(tomEnd|tomClientCoord|TA_BOTTOM,&right,&bottom);
        if(a==S_OK&&b==S_OK&&right>left&&bottom>top)blank=point.x<left||point.x>=right||point.y<top||point.y>=bottom;
        range->Release();
    }document->Release();return blank;
}
void moveReaderWindow(POINT screen){
    int dx=screen.x-readerPointer.screen.x,dy=screen.y-readerPointer.screen.y;
    if(abs(dx)>=GetSystemMetrics(SM_CXDRAG)||abs(dy)>=GetSystemMetrics(SM_CYDRAG))readerPointer.moved=true;
    if(readerPointer.blank&&readerPointer.moved)SetWindowPos(window,nullptr,readerPointer.bounds.left+dx,readerPointer.bounds.top+dy,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOREDRAW);
}
bool readerMouse(HWND hwnd,UINT msg,LPARAM lp,bool blank){
    POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    if(msg==WM_LBUTTONDOWN){
        readerPointer={};readerPointer.active=true;readerPointer.down=point;readerPointer.screen=point;ClientToScreen(hwnd,&readerPointer.screen);GetWindowRect(window,&readerPointer.bounds);
        readerPointer.blank=blank&&!fullScreen&&!IsZoomed(window);readerPointer.allowMenu=!activationClick&&readerWindowActive;activationClick=false;
        if(readerPointer.blank){SetFocus(hwnd);SetCapture(hwnd);readerPointer.active=true;return true;}
    }else if(msg==WM_MOUSEMOVE&&readerPointer.active){
        POINT screen{};if(GetCursorPos(&screen))moveReaderWindow(screen);
        if(readerPointer.blank&&readerPointer.moved)return true;
    }else if(msg==WM_LBUTTONUP&&readerPointer.active){
        bool consumed=readerPointer.blank;bool click=readerPointer.allowMenu&&!readerPointer.moved&&abs(point.x-readerPointer.down.x)<4&&abs(point.y-readerPointer.down.y)<4;
        if(!consumed&&hwnd==editor){CHARRANGE selection{};SendMessageW(hwnd,EM_EXGETSEL,0,(LPARAM)&selection);click=click&&selection.cpMin==selection.cpMax;}
        readerPointer.active=false;if(consumed&&GetCapture()==hwnd)ReleaseCapture();
        if(click)PostMessageW(window,ToggleMenu,0,0);if(consumed&&readerPointer.moved){saveModeBounds();RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_FRAME);}return consumed;
    }else if(msg==WM_CANCELMODE||(msg==WM_CAPTURECHANGED&&readerPointer.blank&&(HWND)lp!=hwnd))readerPointer.active=false;
    return false;
}
LRESULT CALLBACK editorProcedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_MOUSEACTIVATE)return SendMessageW(window,msg,wp,lp);
    if(page==Page::Reading&&readerMouse(hwnd,msg,lp,msg==WM_LBUTTONDOWN&&readerBlankAt(hwnd,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})))return 0;
    if(msg==WM_SETCURSOR&&LOWORD(lp)==HTCLIENT){SetCursor(LoadCursorW(nullptr,IDC_ARROW));return TRUE;}
    if((msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN)&&readingShortcut((UINT)wp,(GetKeyState(VK_CONTROL)&0x8000)!=0,(GetKeyState(VK_MENU)&0x8000)!=0,(GetKeyState(VK_SHIFT)&0x8000)!=0,hwnd))return 0;
    if(msg==WM_CONTEXTMENU){readingMoreMenu();return 0;}
    if(msg==WM_MOUSEWHEEL&&page==Page::Reading&&!isPdf()){
        int delta=GET_WHEEL_DELTA_WPARAM(wp);bool bottom=readerAtBottom();
        if(delta<0&&bottom&&wheelBoundaryArmed&&!busy){wheelRemainder-=delta;if(wheelRemainder>=WHEEL_DELTA){wheelRemainder=0;wheelBoundaryArmed=false;navigateChapter(1);}return 0;}
        wheelRemainder=0;wheelBoundaryArmed=true;
    }
    if(msg==WM_PAINT){
        PAINTSTRUCT ps{};HDC dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);
        // Render one complete frame: native scroll blits must not preserve clipped glyphs.
        HDC buffer=CreateCompatibleDC(dc);HBITMAP bitmap=CreateCompatibleBitmap(dc,std::max(1L,r.right),std::max(1L,r.bottom));
        auto old=SelectObject(buffer,bitmap);paintReader(hwnd,buffer);
        BitBlt(dc,0,0,r.right,r.bottom,buffer,0,0,SRCCOPY);
        SelectObject(buffer,old);DeleteObject(bitmap);DeleteDC(buffer);EndPaint(hwnd,&ps);if(GetFocus()==hwnd)DestroyCaret();return 0;
    }
    if(msg==WM_PRINTCLIENT){paintReader(hwnd,(HDC)wp);return 0;}

    LRESULT result=CallWindowProcW(originalEditorProc,hwnd,msg,wp,lp);
    if(msg==WM_VSCROLL||msg==WM_HSCROLL||msg==WM_MOUSEWHEEL||msg==EM_LINESCROLL||msg==EM_SETSCROLLPOS)
        RedrawWindow(hwnd,nullptr,nullptr,RDW_INVALIDATE|RDW_ERASE|(frameUpdateDepth?0:RDW_UPDATENOW));
    if(GetFocus()==hwnd&&(msg==WM_SETFOCUS||msg==WM_LBUTTONDOWN||msg==WM_LBUTTONUP||msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN||msg==WM_CHAR||msg==EM_SETSEL||msg==EM_EXSETSEL||msg==EM_SCROLLCARET))DestroyCaret();

    return result;
}
LRESULT CALLBACK pdfProcedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    if(msg==WM_MOUSEACTIVATE)return SendMessageW(window,msg,wp,lp);
    RECT area{};GetClientRect(hwnd,&area);BITMAP image{};if(pdfBitmap)GetObjectW(pdfBitmap,sizeof(image),&image);POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
    bool blank=!pdfBitmap||point.x<(area.right-image.bmWidth)/2||point.x>=(area.right+image.bmWidth)/2||point.y<(area.bottom-image.bmHeight)/2||point.y>=(area.bottom+image.bmHeight)/2;
    if(readerMouse(hwnd,msg,lp,blank))return 0;
    if((msg==WM_KEYDOWN||msg==WM_SYSKEYDOWN)&&readingShortcut((UINT)wp,(GetKeyState(VK_CONTROL)&0x8000)!=0,(GetKeyState(VK_MENU)&0x8000)!=0,(GetKeyState(VK_SHIFT)&0x8000)!=0,hwnd))return 0;
    switch(msg){
    case WM_PAINT:{PAINTSTRUCT ps;HDC dc=BeginPaint(hwnd,&ps);RECT r{};GetClientRect(hwnd,&r);FillRect(dc,&r,bgBrush);
        if(pdf&&current())try{int pageIndex=current()->position;if(!pdfBitmap&&pdfRenderError.empty())pdfBitmap=pdf->render(pageIndex,std::max(1,(int)r.right-px(32)),std::max(1,(int)r.bottom-px(24)));
            if(pdfBitmap){BITMAP bitmap{};GetObjectW(pdfBitmap,sizeof(bitmap),&bitmap);HDC memory=CreateCompatibleDC(dc);auto old=SelectObject(memory,pdfBitmap);BitBlt(dc,(r.right-bitmap.bmWidth)/2,(r.bottom-bitmap.bmHeight)/2,bitmap.bmWidth,bitmap.bmHeight,memory,0,0,SRCCOPY);SelectObject(memory,old);DeleteDC(memory);}else if(!pdfRenderError.empty())drawText(dc,pdfRenderError,r,uiFont,palette().ink,DT_CENTER|DT_VCENTER|DT_WORDBREAK);
        }catch(const std::exception& e){pdfRenderError=wide(e.what());drawText(dc,pdfRenderError,r,uiFont,palette().ink,DT_CENTER|DT_WORDBREAK);}
        EndPaint(hwnd,&ps);return 0;}
    case WM_ERASEBKGND:return 1;

    case WM_MOUSEWHEEL:if(page==Page::Reading&&pdf)navigateChapter(GET_WHEEL_DELTA_WPARAM(wp)<0?1:-1);return 0;
    case WM_KEYDOWN:if(wp==VK_NEXT||wp==VK_RIGHT||wp==VK_DOWN){navigateChapter(1);return 0;}if(wp==VK_PRIOR||wp==VK_LEFT||wp==VK_UP){navigateChapter(-1);return 0;}if(wp==VK_HOME){jump(0);return 0;}if(wp==VK_END&&pdf){jump(pdf->pages()-1);return 0;}break;
    }return DefWindowProcW(hwnd,msg,wp,lp);
}
void command(int id){
    switch(id){
    case WindowMinimize:ShowWindow(window,SW_MINIMIZE);break;
    case WindowMaximize:if(fullScreen)toggleFullScreen();else ShowWindow(window,IsZoomed(window)?SW_RESTORE:SW_MAXIMIZE);break;
    case WindowClose:PostMessageW(window,WM_CLOSE,0,0);break;
    case Library:setPage(Page::Shelf);break;
    case Continue:{int index=active; if(index<0) for(int i=0;i<(int)state.books.size();++i) if(state.books[i].path==state.lastBook) index=i;
        if(index>=0) openBook(index); else {notice=L"无阅读记录";repaint();}break;}
    case Sources:setPage(Page::Sources);break;
    case Online:refreshSourcePick();setPage(Page::Search);break;
    case Rss:SendMessageW(feedUrl,CB_RESETCONTENT,0,0);for(auto& url:state.feeds)SendMessageW(feedUrl,CB_ADDSTRING,0,(LPARAM)url.c_str());if(!state.feeds.empty())SendMessageW(feedUrl,CB_SETCURSEL,0,0);setPage(Page::Feed);break;
    case Import:{auto paths=chooseFiles(L"电子书 (TXT / EPUB / PDF / HTML / MD)\0*.txt;*.epub;*.pdf;*.html;*.htm;*.md\0所有文件\0*.*\0\0",true);if(!paths.empty()) importBooks(paths);break;}
    case SourceImport:importSources();break;
    case SourceNetwork:importNetworkSources();break;
    case Replacements:setPage(Page::Replacements);break;
    case AddRule:case EditRule:case ToggleRule:case RuleImport:case RuleExport:replacementAction(id);break;
    case SearchOpen:if(page==Page::Search)openSearchHit((int)SendMessageW(list,LB_GETCURSEL,0,0));break;
    case SwitchSource:sourceMenu();break;
    case SearchErrors:{std::vector<PromptField> fields={{L"书源",searchErrors,false,true}};promptForm(window,L"搜索失败",L"",fields);break;}
    case Remove:removeSelection();break;
    case Backup:backup(false);break;
    case Restore:backup(true);break;
    case Theme:{long pos=visiblePosition();if(showAppearance(window,state.settings)){applyReadingStyle();layout();if(page==Page::Reading)jump(pos);persist();}break;}
    case Smaller:case Larger:{long pos=visiblePosition();state.settings.fontSize=std::clamp(state.settings.fontSize+(id==Larger?1:-1),8,72);applyReadingStyle();jump(pos);persist();break;}
    case Font:chooseFont();break;
    case FindNext:if(page==Page::Reading) findNext();break;
    case Mark:if(page==Page::Reading) addBookmark();break;
    case ReadingMore:readingMoreMenu();break;
    case ReadingFind:{long pos=visiblePosition();readingMenu=true;findVisible=true;layout();jump(pos);SetFocus(findEdit);SendMessageW(findEdit,EM_SETSEL,0,-1);break;}
    case Marks:{FrameUpdate frame;long pos=visiblePosition();readingMenu=true;directoryVisible=bookmarkMode?!directoryVisible:true;bookmarkMode=true;populateList();layout();jump(pos);if(directoryVisible)SetFocus(list);break;}
    case Contents:{FrameUpdate frame;long pos=visiblePosition();readingMenu=true;directoryVisible=!bookmarkMode?!directoryVisible:true;bookmarkMode=false;populateList();layout();jump(pos);if(directoryVisible){SetFocus(list);if(isOnline())SendMessageW(list,LB_SETCURSEL,current()->chapterIndex,0);}break;}
    case Previous:case Next:if(page==Page::Reading&&!toc.empty()) navigateChapter(id==Next?1:-1);break;
    case Speak:if(page==Page::Reading) toggleSpeech();break;
    case SearchNow:if(page==Page::Search)startSearch(false);break;
    case Discover:if(page==Page::Search)startSearch(true);break;
    case SearchPrevious:if(page==Page::Search&&searchPage>1)startSearch(discovery,searchPage-1);break;
    case SearchNext:if(page==Page::Search)startSearch(discovery,searchPage+1);break;
    case FeedLoad:loadFeed();break;
    case FeedRemove:{auto url=controlText(feedUrl);auto it=std::find(state.feeds.begin(),state.feeds.end(),url);if(it!=state.feeds.end()){state.feeds.erase(it);SendMessageW(feedUrl,CB_RESETCONTENT,0,0);for(auto& address:state.feeds)SendMessageW(feedUrl,CB_ADDSTRING,0,(LPARAM)address.c_str());SetWindowTextW(feedUrl,L"");articles.clear();populateList();layout();persist();}break;}
    case CacheAll:case ExportBook:{int index=page==Page::Shelf?(int)SendMessageW(list,LB_GETCURSEL,0,0):active;if(index<0||index>=(int)state.books.size())break;auto book=state.books[index];fs::path output;
        if(id==ExportBook){bool online=!book.onlineChapters.empty();auto extension=online?L".txt":fs::path(book.path).extension().wstring();std::wstring title=book.title;for(auto& c:title)if(wcschr(L"<>:\"/\\|?*",c))c=L'_';auto files=chooseFiles(online?L"TXT (*.txt)\0*.txt\0\0":L"电子书\0*.*\0\0",false,true,extension.size()>1?extension.c_str()+1:L"txt",title+extension);if(files.empty())break;output=files[0];if(!online&&fs::weakly_canonical(output)==fs::weakly_canonical(fs::path(book.path))){error(L"导出文件不能覆盖原文件");break;}}
        if(id==CacheAll&&book.onlineChapters.empty())break;HWND target=window;bookTasks.enqueue(book,output,state.replaceRules,[target](BookTaskEvent e){auto item=std::make_unique<BookTaskEvent>(std::move(e));if(PostMessageW(target,BookTaskUpdate,0,(LPARAM)item.get()))item.release();});notice=id==CacheAll?L"缓存中":L"导出中";layout();break;}
    case CancelWork:bookTasks.cancel();cancelWork=true;notice=busy||bookTasks.active()?L"正在取消任务…":L"任务已取消";layout();break;
    case Hover:state.settings.hoverHide=!state.settings.hoverHide;if(!state.settings.hoverHide)restoreHoveredWindow();persist();layout();break;
    case HideMenu:toggleReadingMenu();break;
    case FullScreen:toggleFullScreen();break;
    case Sync:synchronize();break;
    case EditSource:case ToggleSource:case DebugSource:sourceAction(id);break;
    }
}
void paintScene(HDC dc){
    RECT r; GetClientRect(window,&r);auto p=palette();
    FillRect(dc,&r,bgBrush);
    for(auto field:{keyword,findEdit})if(field&&IsWindowVisible(field)){RECT border{};GetWindowRect(field,&border);MapWindowPoints(nullptr,window,(POINT*)&border,2);InflateRect(&border,px(6),px(6));ui::rounded(dc,border,px(8),p.panel,p.line);}
    if(page==Page::Reading&&current()){
        long pos=visiblePosition();int percent=isPdf()?(int)(100LL*(pos+1)/std::max(1,pdf->pages())):text.empty()?0:(int)(100LL*pos/text.size());
        std::wstring chapter;
        if(isOnline()){int index=current()->chapterIndex;chapter=current()->onlineChapters[index].title;percent=(int)((100LL*index+percent)/current()->onlineChapters.size());}
        else for(auto& c:toc)if(c.position<=pos)chapter=c.title;
        if(readingMenu){drawText(dc,current()->title,{px(20),px(4),r.right-px(148),px(28)},uiFont,p.ink);
            if(directoryVisible&&bookmarkMode&&current()->bookmarks.empty())drawText(dc,L"还没有书签",{px(18),px(110),px(254),px(160)},uiFont,p.muted,DT_CENTER|DT_SINGLELINE|DT_VCENTER);

        }
        if(readingMenu){drawText(dc,chapter,{px(24),r.bottom-px(21),r.right-px(170),r.bottom},smallFont,p.muted);
        drawText(dc,std::to_wstring(percent)+L"%",{r.right-px(164),r.bottom-px(21),r.right-px(24),r.bottom},smallFont,p.muted,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);}
        return;
    }
    auto sidebar=ui::mix(p.bg,p.ink,3);RECT side{0,0,px(220),r.bottom};auto sideBrush=CreateSolidBrush(sidebar);FillRect(dc,&side,sideBrush);DeleteObject(sideBrush);
    RECT toolbar{px(220),0,r.right,px(90)};FillRect(dc,&toolbar,panelBrush);
    HPEN pen=CreatePen(PS_SOLID,1,p.line);auto old=SelectObject(dc,pen);MoveToEx(dc,px(220),0,nullptr);LineTo(dc,px(220),r.bottom);MoveToEx(dc,px(220),px(90),nullptr);LineTo(dc,r.right,px(90));SelectObject(dc,old);DeleteObject(pen);
    auto icon=(HICON)LoadImageW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(101),IMAGE_ICON,px(32),px(32),LR_SHARED);if(icon)DrawIconEx(dc,px(20),px(24),icon,px(32),px(32),0,nullptr,DI_NORMAL);
    drawText(dc,L"阅读",{px(64),px(22),px(200),px(58)},brandFont,p.ink);
    drawText(dc,L"书库",{px(28),px(68),px(200),px(92)},smallFont,p.muted);
    drawText(dc,L"管理",{px(28),px(260),px(200),px(284)},smallFont,p.muted);
    drawText(dc,L"设置",{px(28),r.bottom-px(210),px(200),r.bottom-px(182)},smallFont,p.muted);
    std::wstring title=page==Page::Shelf?L"我的书架":page==Page::Sources?L"书源管理":page==Page::Search?L"在线书城":page==Page::Replacements?L"替换规则":L"RSS 订阅";
    int right=page==Page::Reading?r.right-px(380):r.right-px(210);
    drawText(dc,title,{px(244),px(18),right,px(55)},headingFont,p.ink);
    if(page==Page::Shelf||page==Page::Sources||page==Page::Replacements){RECT count{px(244),px(60),px(302),px(82)};ui::rounded(dc,count,px(7),p.bg);drawText(dc,std::to_wstring(page==Page::Shelf?state.books.size():page==Page::Replacements?state.replaceRules.size():state.sources.size()),count,smallFont,p.muted,DT_CENTER|DT_VCENTER|DT_SINGLELINE);}
    int count=(int)SendMessageW(list,LB_GETCOUNT,0,0);
    if(!count){int center=(px(244)+r.right-px(32))/2,top=std::max<int>(px(182),(r.bottom-px(100))/2-px(54));RECT symbol{center-px(36),top,center+px(36),top+px(72)};ui::rounded(dc,symbol,px(18),p.panel,p.line);InflateRect(&symbol,-px(20),-px(20));ui::icon(dc,page==Page::Search?ui::Icon::Search:page==Page::Sources?ui::Icon::Stack:ui::Icon::Book,symbol,p.muted);
        drawText(dc,page==Page::Shelf?L"暂无书籍":page==Page::Sources?L"暂无书源":page==Page::Search?L"暂无结果":page==Page::Replacements?L"暂无规则":L"暂无文章",{px(244),top+px(86),r.right-px(32),top+px(120)},brandFont,p.muted,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
    }
    if(page==Page::Reading && current()){
        long pos=visiblePosition();int percent=text.empty()?0:(int)(100LL*pos/text.size());
        std::wstring chapter;for(auto& c:toc)if(c.position<=pos)chapter=c.title;
        drawText(dc,chapter,{px(510),r.bottom-px(78),r.right-px(176),r.bottom-px(48)},smallFont,p.muted);
        drawText(dc,std::to_wstring(percent)+L"% · "+std::to_wstring(state.settings.fontSize)+L" 磅",{r.right-px(164),r.bottom-px(78),r.right-px(32),r.bottom-px(48)},smallFont,p.accent,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        RECT track{px(244),r.bottom-px(39),r.right-px(32),r.bottom-px(36)}; HBRUSH line=CreateSolidBrush(p.line); FillRect(dc,&track,line);DeleteObject(line);
        track.right=track.left+MulDiv(track.right-track.left,percent,100); HBRUSH fill=CreateSolidBrush(p.accent);FillRect(dc,&track,fill);DeleteObject(fill);
    }else drawText(dc,notice,statusBounds(r),smallFont,p.muted);
    
}
void paint(){PAINTSTRUCT ps{};auto dc=BeginPaint(window,&ps);paintScene(dc);EndPaint(window,&ps);}
bool sidebarButton(int id){return page!=Page::Reading&&(id==Library||id==Continue||id==Online||id==Sources||id==Rss||id==Replacements||id==Theme||id==Sync||id==Backup||id==Restore);}
std::optional<ui::Icon> buttonIcon(int id){
    switch(id){case Library:return ui::Icon::Book;case Continue:case SearchOpen:return ui::Icon::Play;case Online:return ui::Icon::Compass;case Sources:case SourceImport:return ui::Icon::Stack;case Rss:return ui::Icon::Rss;case Replacements:return ui::Icon::Swap;case Theme:return ui::Icon::Sliders;case Sync:case SourceNetwork:return ui::Icon::Cloud;case Backup:case RuleExport:return ui::Icon::Up;case Restore:case RuleImport:return ui::Icon::Down;case Import:case AddRule:return ui::Icon::Plus;case Contents:return ui::Icon::List;case Hover:return ui::Icon::Eye;case ReadingMore:return ui::Icon::More;case Remove:case FeedRemove:return ui::Icon::Trash;case SearchNow:return ui::Icon::Search;default:return {};}
}
LRESULT CALLBACK buttonInteraction(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR){
    if(msg==WM_LBUTTONDOWN)activationClick=false;
    if(msg==WM_MOUSEMOVE&&hotButton!=hwnd){auto old=hotButton;hotButton=hwnd;if(old)InvalidateRect(old,nullptr,FALSE);InvalidateRect(hwnd,nullptr,FALSE);TRACKMOUSEEVENT tracking{sizeof(tracking),TME_LEAVE,hwnd,0};TrackMouseEvent(&tracking);}
    if(msg==WM_MOUSELEAVE&&hotButton==hwnd){hotButton=nullptr;InvalidateRect(hwnd,nullptr,FALSE);}
    if(msg==WM_NCDESTROY){if(hotButton==hwnd)hotButton=nullptr;RemoveWindowSubclass(hwnd,buttonInteraction,id);}
    return DefSubclassProc(hwnd,msg,wp,lp);
}
void drawItem(DRAWITEMSTRUCT* d){
    if(d->itemID==(UINT)-1) return;auto p=palette(); bool selected=(d->itemState&ODS_SELECTED)!=0;
    RECT r=d->rcItem; bool isList=d->CtlID==List;
    if(d->CtlID==SourcePick){auto brush=CreateSolidBrush(selected&&!(d->itemState&ODS_COMBOBOXEDIT)?p.selected:p.panel);FillRect(d->hDC,&r,brush);DeleteObject(brush);int size=(int)SendMessageW(d->hwndItem,CB_GETLBTEXTLEN,d->itemID,0);if(size>=0){std::wstring label(size+1,L'\0');SendMessageW(d->hwndItem,CB_GETLBTEXT,d->itemID,(LPARAM)label.data());label.resize(size);r.left+=px(10);r.right-=px(6);drawText(d->hDC,label,r,uiFont,p.ink);}return;}
    bool activeButton=(d->CtlID==Library&&page==Page::Shelf)||(d->CtlID==Continue&&page==Page::Reading)||(d->CtlID==Sources&&page==Page::Sources)||(d->CtlID==Online&&page==Page::Search)||(d->CtlID==Rss&&page==Page::Feed)||(d->CtlID==Replacements&&page==Page::Replacements)||(d->CtlID==Hover&&state.settings.hoverHide)||(d->CtlID==Contents&&!bookmarkMode&&directoryVisible)||(d->CtlID==Marks&&bookmarkMode&&directoryVisible);
    bool sidebar=sidebarButton(d->CtlID);COLORREF base=sidebar?ui::mix(p.bg,p.ink,3):p.bg;if(d->CtlID>=WindowMinimize&&d->CtlID<=WindowClose&&page!=Page::Reading)base=p.panel;
    COLORREF bg=base;
    HBRUSH brush=CreateSolidBrush(bg); FillRect(d->hDC,&r,brush);DeleteObject(brush);
    if(!isList){
        if(d->CtlID>=WindowMinimize&&d->CtlID<=WindowClose){
            bool hot=hotButton==d->hwndItem;auto fill=base,ink=p.ink;
            if(hot){fill=d->CtlID==WindowClose?RGB(196,43,28):ui::mix(base,p.ink,10);if(d->CtlID==WindowClose)ink=RGB(255,255,255);}auto brush=CreateSolidBrush(fill);FillRect(d->hDC,&r,brush);DeleteObject(brush);
            int size=px(18),x=(r.left+r.right-size)/2,y=(r.top+r.bottom-size)/2;
            ui::icon(d->hDC,d->CtlID==WindowClose?ui::Icon::Close:d->CtlID==WindowMinimize?ui::Icon::Minus:IsZoomed(window)?ui::Icon::Restore:ui::Icon::Maximize,{x,y,x+size,y+size},ink);return;
        }
        wchar_t label[128];GetWindowTextW(d->hwndItem,label,128);
        bool disabled=(d->itemState&ODS_DISABLED)!=0,hot=hotButton==d->hwndItem,primary=d->CtlID==Import||d->CtlID==SearchNow||d->CtlID==AddRule||d->CtlID==SearchOpen||d->CtlID==FeedLoad;
        COLORREF fill=sidebar?base:p.panel,ink=p.ink,border=sidebar?CLR_INVALID:p.line;
        if(primary&&!disabled){fill=p.accent;ink=ui::contrast(fill);border=fill;}
        if(activeButton){fill=p.selected;ink=p.ink;}
        if(hot&&!disabled)fill=ui::mix(fill,ink,7);
        if(selected&&!disabled)fill=ui::mix(fill,ink,12);
        if(disabled)ink=p.muted;
        RECT surface=r;InflateRect(&surface,-1,-1);ui::rounded(d->hDC,surface,px(7),fill,border);
        RECT labelRect=r;auto glyph=buttonIcon(d->CtlID);
        if(glyph){int size=px(17),left=r.left+px(sidebar?14:10),top=(r.top+r.bottom-size)/2;ui::icon(d->hDC,*glyph,{left,top,left+size,top+size},sidebar&&!disabled?p.accent:ink);labelRect.left=left+size+px(sidebar?12:7);labelRect.right-=px(8);}
        drawText(d->hDC,label,labelRect,activeButton?itemFont:uiFont,ink,(sidebar||glyph?DT_LEFT:DT_CENTER)|DT_SINGLELINE|DT_VCENTER);
        if((d->itemState&ODS_FOCUS)&&!(d->itemState&ODS_NOFOCUSRECT)){auto brush=SelectObject(d->hDC,GetStockObject(NULL_BRUSH));auto pen=CreatePen(PS_SOLID,px(2),p.accent);auto old=SelectObject(d->hDC,pen);InflateRect(&surface,-px(2),-px(2));RoundRect(d->hDC,surface.left,surface.top,surface.right,surface.bottom,px(12),px(12));SelectObject(d->hDC,old);SelectObject(d->hDC,brush);DeleteObject(pen);}return;
    }
    InflateRect(&r,-px(4),-px(page==Page::Reading?3:5));ui::rounded(d->hDC,r,px(10),selected?p.selected:p.panel);
    int i=(int)d->itemID;
    if(page==Page::Reading){
        std::wstring label;if(bookmarkMode&&current()&&i<(int)current()->bookmarks.size())label=current()->bookmarks[i].title;
        else if(i<(int)toc.size())label=toc[i].title;
        r.left+=px(14);r.right-=px(12);drawText(d->hDC,label,r,uiFont,selected?p.accent:p.ink);
    }else{
        RECT badge{r.left+px(18),r.top+px(18),r.left+px(62),r.bottom-px(18)};
        ui::rounded(d->hDC,badge,px(6),p.selected);
        std::wstring badgeText=page==Page::Shelf?L"TXT":page==Page::Search?L"书":page==Page::Feed?L"RSS":L"源";
        if(page==Page::Shelf&&i<(int)state.books.size()){auto& book=state.books[i];auto ext=fs::path(book.path).extension().wstring();if(!book.onlineChapters.empty())badgeText=L"云";else if(_wcsicmp(ext.c_str(),L".epub")==0)badgeText=L"EPUB";else if(_wcsicmp(ext.c_str(),L".pdf")==0)badgeText=L"PDF";}
        drawText(d->hDC,badgeText,badge,smallFont,p.accent,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
        RECT top{r.left+px(80),r.top+px(17),r.right-px(20),r.top+px(45)};
        RECT bottom{top.left,r.top+px(49),top.right,r.bottom-px(14)};
        if(page==Page::Shelf && i<(int)state.books.size()){
            auto& book=state.books[i];int percent=book.length?(int)(100LL*book.position/book.length):0;
            if(!book.onlineChapters.empty())percent=(int)((100LL*book.chapterIndex+percent)/book.onlineChapters.size());
            top.right-=px(148);bottom.right-=px(148);drawText(d->hDC,book.title,top,itemFont,p.ink);
            drawText(d->hDC,(book.author.empty()?L"":book.author+L"    ·    ")+(book.opened?L"已读":L"未读")+L"    ·    "+std::to_wstring(book.bookmarks.size())+L" 个书签",bottom,smallFont,p.muted);
            percent=std::clamp(percent,0,100);RECT rail{r.right-px(144),r.top+px(54),r.right-px(24),r.top+px(58)};ui::rounded(d->hDC,rail,px(2),p.line);if(percent){rail.right=rail.left+MulDiv(rail.right-rail.left,percent,100);ui::rounded(d->hDC,rail,px(2),p.accent);}drawText(d->hDC,std::to_wstring(percent)+L"%",{r.right-px(144),r.top+px(20),r.right-px(24),r.top+px(44)},smallFont,p.muted,DT_RIGHT|DT_SINGLELINE|DT_VCENTER);
        }else if(page==Page::Replacements&&i<(int)state.replaceRules.size()){auto& rule=state.replaceRules[i];drawText(d->hDC,rule.name+(rule.enabled?L"":L"（已停用）"),top,itemFont,p.ink);drawText(d->hDC,rule.pattern+L" → "+rule.replacement,bottom,smallFont,p.muted);
        }else if(page==Page::Sources && i<(int)state.sources.size()){
            auto& s=state.sources[i];drawText(d->hDC,s.name+(s.enabled?L"":L"（已停用）"),top,itemFont,p.ink);
            drawText(d->hDC,(s.group.empty()?L"未分组":s.group)+L"    ·    "+s.url,bottom,smallFont,p.muted);
        }else if(page==Page::Search&&i<(int)hits.size()){auto& hit=hits[i];drawText(d->hDC,hit.title,top,itemFont,p.ink);drawText(d->hDC,hit.author+L"    ·    "+hit.source.name,bottom,smallFont,p.muted);
        }else if(page==Page::Feed&&i<(int)articles.size()){auto& article=articles[i];drawText(d->hDC,article.title,top,itemFont,p.ink);drawText(d->hDC,article.url,bottom,smallFont,p.muted);
        }
    }
    if(d->itemState&ODS_FOCUS){InflateRect(&r,-2,-2);DrawFocusRect(d->hDC,&r);}
}
LRESULT CALLBACK procedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_CREATE:{
        window=hwnd;dpi=GetDpiForWindow(hwnd);
        auto button=[&](int id,const wchar_t* label){auto child=CreateWindowW(L"BUTTON",label,WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,0,0,0,0,hwnd,(HMENU)(INT_PTR)id,nullptr,nullptr);buttons.push_back(child);SetWindowSubclass(child,buttonInteraction,1,0);};
        button(Library,L"我的书架");button(Continue,L"继续阅读");button(Sources,L"书源管理");button(Import,L"+ 导入 TXT");button(SourceImport,L"+ 导入书源 JSON");
        button(Remove,L"移除选中");button(Backup,L"备份");button(Restore,L"恢复");button(Theme,L"切换阅读主题");button(Smaller,L"A−");button(Larger,L"A+");
        button(Font,L"字体");button(Mark,L"加书签");button(Marks,L"书签");button(Contents,L"目录");button(Previous,L"上一章");button(Next,L"下一章");button(FindNext,L"查找下一个");button(Speak,L"朗读");
        SetWindowTextW(GetDlgItem(hwnd,Import),L"导入书籍");SetWindowTextW(GetDlgItem(hwnd,SourceImport),L"导入书源 JSON");SetWindowTextW(GetDlgItem(hwnd,Theme),L"主题与排版");
        button(Online,L"在线书城");button(SearchNow,L"搜索");button(Discover,L"发现");button(CancelWork,L"取消任务");button(Hover,L"悬停隐藏");button(FullScreen,L"全屏");button(HideMenu,L"收起菜单");button(Rss,L"RSS 订阅");button(FeedLoad,L"读取订阅");button(Sync,L"WebDAV 同步");
        button(WindowMinimize,L"最小化");button(WindowMaximize,L"最大化 / 还原");button(WindowClose,L"关闭");button(ReadingMore,L"更多");button(SearchOpen,L"阅读");button(SwitchSource,L"切换书源");button(SourceNetwork,L"网络导入");button(Replacements,L"替换规则");button(AddRule,L"新建规则");button(EditRule,L"编辑");button(ToggleRule,L"启用 / 停用");button(RuleImport,L"导入规则");button(RuleExport,L"导出规则");button(SearchErrors,L"失败详情");
        button(EditSource,L"编辑");button(ToggleSource,L"启用 / 停用");button(DebugSource,L"规则测试");button(SearchPrevious,L"上一页");button(SearchNext,L"下一页");button(FeedRemove,L"移除订阅");button(CacheAll,L"缓存全书");
        list=CreateWindowExW(0,L"LISTBOX",L"书架和目录",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|LBS_NOTIFY|LBS_OWNERDRAWFIXED|LBS_HASSTRINGS|LBS_NOINTEGRALHEIGHT,0,0,0,0,hwnd,(HMENU)List,nullptr,nullptr);
        editor=CreateWindowExW(0,MSFTEDIT_CLASS,L"",WS_CHILD|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|ES_NOHIDESEL,0,0,0,0,hwnd,(HMENU)Editor,nullptr,nullptr);
        originalEditorProc=(WNDPROC)SetWindowLongPtrW(editor,GWLP_WNDPROC,(LONG_PTR)editorProcedure);
        WNDCLASSW pdfClass{};pdfClass.lpfnWndProc=pdfProcedure;pdfClass.hInstance=GetModuleHandleW(nullptr);pdfClass.hCursor=LoadCursorW(nullptr,IDC_ARROW);pdfClass.lpszClassName=L"YueDu.PdfView";RegisterClassW(&pdfClass);
        pdfView=CreateWindowExW(0,pdfClass.lpszClassName,L"PDF 阅读区",WS_CHILD|WS_TABSTOP,0,0,0,0,hwnd,(HMENU)PdfView,pdfClass.hInstance,nullptr);
        SendMessageW(editor,EM_SETTEXTMODE,TM_RICHTEXT,0);SendMessageW(editor,EM_EXLIMITTEXT,0,64*1024*1024);
        SendMessageW(editor,EM_SETEVENTMASK,0,ENM_SCROLL|ENM_SELCHANGE);
        findEdit=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,hwnd,(HMENU)FindEdit,nullptr,nullptr);
        SendMessageW(findEdit,EM_SETCUEBANNER,TRUE,(LPARAM)L"查找"); SendMessageW(findEdit,EM_SETLIMITTEXT,511,0);
        keyword=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,hwnd,(HMENU)Keyword,nullptr,nullptr);SendMessageW(keyword,EM_SETCUEBANNER,TRUE,(LPARAM)L"书名 / 作者");SendMessageW(keyword,EM_SETLIMITTEXT,256,0);
        sourcePick=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWNLIST|CBS_OWNERDRAWFIXED|CBS_HASSTRINGS|WS_VSCROLL,0,0,0,0,hwnd,(HMENU)SourcePick,nullptr,nullptr);SendMessageW(sourcePick,CB_SETITEMHEIGHT,(WPARAM)-1,px(28));SendMessageW(sourcePick,CB_SETITEMHEIGHT,0,px(28));
        feedUrl=CreateWindowW(L"COMBOBOX",L"",WS_CHILD|WS_TABSTOP|CBS_DROPDOWN|CBS_AUTOHSCROLL|WS_VSCROLL,0,0,0,0,hwnd,(HMENU)FeedUrl,nullptr,nullptr);SendMessageW(feedUrl,CB_LIMITTEXT,8192,0);
        refreshFonts();applyReadingStyle();populateList();refreshSourcePick();DragAcceptFiles(hwnd,TRUE);SetTimer(hwnd,1,2000,nullptr);SetTimer(hwnd,2,USER_TIMER_MINIMUM,nullptr);RegisterHotKey(hwnd,1,MOD_CONTROL|MOD_ALT|MOD_NOREPEAT,'R');updateFrame();return 0;
    }
    case WM_ENTERSIZEMOVE:nativeMoveSize=true;nativeMoving=false;return 0;
    case WM_MOVING:if(nativeMoveSize)nativeMoving=true;return TRUE;
    case WM_SIZING:nativeMoving=false;return TRUE;
    case WM_WINDOWPOSCHANGING:{
        auto position=(WINDOWPOS*)lp;
        if(movingNativeWindow()&&!(position->flags&SWP_FRAMECHANGED)){
            RECT bounds{};GetWindowRect(hwnd,&bounds);
            if((position->flags&SWP_NOSIZE)||(position->cx==bounds.right-bounds.left&&position->cy==bounds.bottom-bounds.top))
                position->flags|=SWP_NOSIZE|SWP_NOREDRAW;
        }
        break;
    }
    case WM_SIZE:{RECT client{};GetClientRect(hwnd,&client);if(wp!=lastSizeKind||client.right!=lastLayoutClient.cx||client.bottom!=lastLayoutClient.cy){lastSizeKind=wp;layout();}return 0;}
    case WM_EXITSIZEMOVE:{bool refresh=nativeMoveSize||moveLayoutPending;nativeMoveSize=false;nativeMoving=false;moveLayoutPending=false;if(refresh)layout();saveModeBounds();persist();return 0;}
    case WM_ACTIVATE:readerWindowActive=LOWORD(wp)!=WA_INACTIVE;if(!readerWindowActive)activationClick=false;return DefWindowProcW(hwnd,msg,wp,lp);
    case WM_MOUSEACTIVATE:activationClick=!readerWindowActive&&LOWORD(lp)==HTCLIENT&&HIWORD(lp)==WM_LBUTTONDOWN;return MA_ACTIVATE;
    case WM_GETMINMAXINFO:{auto info=(MINMAXINFO*)lp;info->ptMinTrackSize=page==Page::Reading?POINT{px(360),px(280)}:POINT{px(1040),px(680)};return 0;}
    case WM_DPICHANGED:{dpi=HIWORD(wp);auto r=(RECT*)lp;SetWindowPos(hwnd,nullptr,r->left,r->top,r->right-r->left,r->bottom-r->top,SWP_NOZORDER|SWP_NOACTIVATE);refreshFonts();applyReadingStyle();populateList();layout();return 0;}
    case WM_PAINT:paint();return 0;
    case WM_PRINTCLIENT:paintScene((HDC)wp);return 0;
    case WM_ERASEBKGND:return 1;
    case ToggleMenu:toggleReadingMenu();return 0;
    case EditionBatch:{std::unique_ptr<WorkResult> batch((WorkResult*)lp);if(!closing&&busy&&findingSources&&!cancelWork.load()&&batch->epoch==navigationEpoch&&batch->bookIndex>=0&&batch->bookIndex<(int)state.books.size()){for(auto& hit:batch->hits)addBookEdition(state.books[batch->bookIndex],hit);notice=L"查找书源 "+std::to_wstring(batch->chapterIndex)+L" / "+std::to_wstring(batch->foundPage);repaint();}return 0;}
    case SearchBatch:{std::unique_ptr<WorkResult> batch((WorkResult*)lp);if(!closing&&busy&&searching&&!cancelWork.load()&&page==Page::Search&&batch->epoch==navigationEpoch){searchErrors+=wide(batch->details);if(!batch->hits.empty()){updateSearchResults(std::move(batch->hits),true);}notice=L"搜索 "+std::to_wstring(batch->bookIndex)+L" / "+std::to_wstring(batch->chapterIndex)+L" · "+std::to_wstring(hits.size())+L" 个结果";layout();}return 0;}
    case WorkDone:try{finishWork((WorkResult*)lp);}catch(const std::exception& e){failure(L"后台结果处理失败",e);}return 0;
    case BookTaskUpdate:{std::unique_ptr<BookTaskEvent> event((BookTaskEvent*)lp);if(!closing){notice=event->message;if(event->finished&&event->failed&&event->exporting)error(event->message);if(!movingNativeWindow()&&!(readerPointer.active&&readerPointer.blank&&readerPointer.moved)){if(event->finished)layout();else if(page!=Page::Reading)InvalidateRect(hwnd,nullptr,FALSE);}}return 0;}
    case WorkProgress:if(busy){notice=L"缓存 "+std::to_wstring(wp)+L" / "+std::to_wstring(lp);repaint();}return 0;
    case WM_HOTKEY:if(wp==1){restoreHoveredWindow();ShowWindow(hwnd,IsIconic(hwnd)?SW_RESTORE:SW_SHOW);SetForegroundWindow(hwnd);if(page==Page::Reading){readingMenu=true;layout();}}return 0;
    case WM_LBUTTONDOWN:case WM_MOUSEMOVE:case WM_LBUTTONUP:case WM_CAPTURECHANGED:if(page==Page::Reading&&readerMouse(hwnd,msg,lp,true))return 0;break;
    case WM_NCHITTEST:{auto hit=DefWindowProcW(hwnd,msg,wp,lp);if(hit==HTCLIENT&&(page!=Page::Reading||readingMenu)){POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};ScreenToClient(hwnd,&point);if(point.y<px(page==Page::Reading?68:28)){HWND child=ChildWindowFromPointEx(hwnd,point,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED|CWP_SKIPTRANSPARENT);if(!child||child==hwnd)return HTCAPTION;}}return hit;}
    case WM_DRAWITEM:drawItem((DRAWITEMSTRUCT*)lp);return TRUE;
    case WM_MEASUREITEM:((MEASUREITEMSTRUCT*)lp)->itemHeight=px(((MEASUREITEMSTRUCT*)lp)->CtlID==SourcePick?28:100);return TRUE;
    case WM_CTLCOLORLISTBOX:SetTextColor((HDC)wp,palette().ink);SetBkColor((HDC)wp,palette().bg);return (LRESULT)bgBrush;
    case WM_CTLCOLOREDIT:case WM_CTLCOLORSTATIC:SetTextColor((HDC)wp,palette().ink);SetBkColor((HDC)wp,palette().panel);return (LRESULT)panelBrush;
    case WM_DROPFILES:{std::vector<std::wstring> paths;auto drop=(HDROP)wp;UINT count=DragQueryFileW(drop,0xffffffff,nullptr,0);for(UINT i=0;i<count;++i){UINT n=DragQueryFileW(drop,i,nullptr,0);std::wstring path(n+1,L'\0');DragQueryFileW(drop,i,path.data(),n+1);path.resize(n);paths.push_back(path);}DragFinish(drop);importDroppedFiles(paths);return 0;}
    case WM_COMMAND:{int id=LOWORD(wp),event=HIWORD(wp);
        if(id==List){activationClick=false;int i=(int)SendMessageW(list,LB_GETCURSEL,0,0);
            if(event==LBN_SELCHANGE&&page==Page::Search)EnableWindow(GetDlgItem(hwnd,SearchOpen),i>=0);
            if(i>=0 && event==LBN_DBLCLK && page==Page::Shelf) openBook(i);
            else if(i>=0&&event==LBN_DBLCLK&&page==Page::Search)openSearchHit(i);
            else if(i>=0&&event==LBN_DBLCLK&&page==Page::Feed)openArticle(i);
            else if(i>=0&&event==LBN_DBLCLK&&page==Page::Replacements)replacementAction(EditRule);
            else if(i>=0 && event==LBN_SELCHANGE && page==Page::Reading){
                if(bookmarkMode&&current()&&i<(int)current()->bookmarks.size()){auto mark=current()->bookmarks[i];if(isOnline()&&mark.chapterIndex>=0&&mark.chapterIndex!=current()->chapterIndex)openOnline(active,mark.chapterIndex,mark.position);else {readingMenu=false;layout();jump(mark.position);}}
                else if(i<(int)toc.size()){if(isOnline())openOnline(active,i);else {readingMenu=false;layout();jump(toc[i].position);}}
            }
            return 0;
        }
        if(id==Editor && event==EN_VSCROLL){InvalidateRect(editor,nullptr,TRUE);InvalidateRect(hwnd,nullptr,FALSE);return 0;}
        if(id==FindEdit||id==Keyword||id==SourcePick||id==FeedUrl) return 0;
        command(id);return 0;
    }
    case WM_CONTEXTMENU:if((HWND)wp==list){
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        if(point.x==-1){GetCursorPos(&point);}else{POINT local=point;ScreenToClient(list,&local);LRESULT hit=SendMessageW(list,LB_ITEMFROMPOINT,0,MAKELPARAM(local.x,local.y));if(!HIWORD(hit))SendMessageW(list,LB_SETCURSEL,LOWORD(hit),0);}
        if(SendMessageW(list,LB_GETCURSEL,0,0)==LB_ERR)return 0;
        HMENU menu=CreatePopupMenu();if(page==Page::Shelf||page==Page::Search)AppendMenuW(menu,MF_STRING,1,L"阅读");
        if(page==Page::Shelf){int index=(int)SendMessageW(list,LB_GETCURSEL,0,0);if(index>=0&&index<(int)state.books.size()&&!state.books[index].onlineChapters.empty())AppendMenuW(menu,MF_STRING,CacheAll,L"缓存全书");}
        if(page==Page::Shelf)AppendMenuW(menu,MF_STRING,ExportBook,L"导出书籍");
        if(page==Page::Sources){AppendMenuW(menu,MF_STRING,ToggleSource,L"启用 / 停用");AppendMenuW(menu,MF_STRING,EditSource,L"编辑书源 JSON");AppendMenuW(menu,MF_STRING,DebugSource,L"规则测试");}
        if(page==Page::Shelf||page==Page::Sources||page==Page::Replacements||(page==Page::Reading&&bookmarkMode))AppendMenuW(menu,MF_STRING,2,L"移除");
        int choice=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,point.x,point.y,0,hwnd,nullptr);DestroyMenu(menu);
        if(choice==1){int index=(int)SendMessageW(list,LB_GETCURSEL,0,0);if(page==Page::Search)openSearchHit(index);else openBook(index);}if(choice==2)removeSelection();if(choice==ToggleSource||choice==EditSource||choice==DebugSource)sourceAction(choice);if(choice==CacheAll||choice==ExportBook)command(choice);return 0;
    }break;
    case WM_QUERYENDSESSION:
        try{saveModeBounds();captureProgress();saveLibrary(statePath.parent_path(),state);return TRUE;}
        catch(const std::exception&){return FALSE;}
    case WM_TIMER:if(closing)return 0;if(wp==2){hoverTick();return 0;}if(wp==1){if(nativeMoveSize)return 0;if(readerPointer.active&&readerPointer.blank&&readerPointer.moved)return 0;persist();if(speaking&&voice){SPVOICESTATUS status{};voice->GetStatus(&status,nullptr);if(status.dwRunningState==SPRS_DONE)stopSpeech();}if(page==Page::Reading)InvalidateRect(hwnd,nullptr,FALSE);}return 0;
    case WM_CLOSE:saveModeBounds();closing=true;bookTasks.shutdown();cancelWork=true;prefetch.cancel();persist();if(worker.joinable())worker.join();{MSG pending{};while(PeekMessageW(&pending,hwnd,WorkDone,WorkDone,PM_REMOVE))delete (WorkResult*)pending.lParam;while(PeekMessageW(&pending,hwnd,SearchBatch,EditionBatch,PM_REMOVE))delete (WorkResult*)pending.lParam;}DestroyWindow(hwnd);return 0;
    case WM_DESTROY:bookTasks.shutdown();{MSG pending{};while(PeekMessageW(&pending,hwnd,BookTaskUpdate,BookTaskUpdate,PM_REMOVE))delete (BookTaskEvent*)pending.lParam;}prefetch.shutdown();KillTimer(hwnd,1);KillTimer(hwnd,2);UnregisterHotKey(hwnd,1);stopSpeech();pdf.reset();resetPdfBitmap();if(voice){voice->Release();voice=nullptr;}PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){
    HANDLE mutex=CreateMutexW(nullptr,FALSE,L"Local\\YueDuDesktop.SingleInstance");
    if(GetLastError()==ERROR_ALREADY_EXISTS){MessageBoxW(nullptr,L"阅读已在运行",L"阅读",MB_OK);if(mutex)CloseHandle(mutex);return 0;}
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};InitCommonControlsEx(&controls);
    auto rich=LoadLibraryW(L"Msftedit.dll");if(!rich){MessageBoxW(nullptr,L"无法加载 Windows Rich Edit 组件。",L"阅读",MB_OK|MB_ICONERROR);return 1;}
    std::wstring startupError;
    try{statePath=dataDirectory()/L"state.json";std::vector<std::wstring> notices;state=loadLibrary(statePath.parent_path(),notices);
        for(auto& item:notices){if(!startupError.empty())startupError+=L"\n";startupError+=item;}
        bool needsRules=std::any_of(state.sources.begin(),state.sources.end(),[](auto& s){return s.rules.empty();});auto imports=statePath.parent_path()/L"source-imports";
        if(needsRules&&fs::exists(imports))for(auto& entry:fs::directory_iterator(imports))try{if(entry.is_regular_file()&&entry.path().extension()==L".json")for(auto& imported:parseSources(utf8(decode(readBytes(entry.path(),16*1024*1024)))))for(auto& source:state.sources)if(source.url==imported.url&&source.rules.empty())source.rules=imported.rules;}catch(...){}
    }
    catch(const std::exception& e){
        try{if(!statePath.empty()&&fs::exists(statePath))fs::copy_file(statePath,statePath.parent_path()/(L"state-unreadable-"+std::to_wstring(now())+L".json"));}
        catch(...){MessageBoxW(nullptr,L"数据读取及备份失败",L"阅读",MB_OK|MB_ICONERROR);return 1;}
        startupError=L"数据读取失败，原文件已保留\n"+statePath.wstring()+L"\n"+wide(e.what());
        MessageBoxW(nullptr,startupError.c_str(),L"阅读",MB_OK|MB_ICONERROR);return 1;
    }
    WNDCLASSEXW cls{sizeof(cls)};cls.lpfnWndProc=procedure;cls.hInstance=instance;cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    cls.hIcon=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,GetSystemMetrics(SM_CXICON),GetSystemMetrics(SM_CYICON),LR_SHARED);
    cls.hIconSm=(HICON)LoadImageW(instance,MAKEINTRESOURCEW(101),IMAGE_ICON,GetSystemMetrics(SM_CXSMICON),GetSystemMetrics(SM_CYSMICON),LR_SHARED);cls.lpszClassName=L"YueDu.NativeReader";
    RegisterClassExW(&cls);
    window=CreateWindowExW(WS_EX_COMPOSITED,cls.lpszClassName,L"阅读 · Windows 桌面版",(WS_OVERLAPPEDWINDOW&~WS_CAPTION)|WS_CLIPCHILDREN,CW_USEDEFAULT,CW_USEDEFAULT,1280,860,nullptr,nullptr,instance,nullptr);
    if(!window)return 1;updateFrame();restoreModeBounds(state.settings.mainBounds);ShowWindow(window,state.settings.mainBounds.maximized?SW_MAXIMIZE:show);UpdateWindow(window);
    if(!startupError.empty())error(startupError);
    int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(argv&&argc>1){std::vector<std::wstring> files;for(int i=1;i<argc;++i)files.push_back(argv[i]);importDroppedFiles(files);}if(argv)LocalFree(argv);
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0){
        bool control=(GetKeyState(VK_CONTROL)&0x8000)!=0,alt=(GetKeyState(VK_MENU)&0x8000)!=0;
        if(message.message==WM_KEYDOWN||message.message==WM_SYSKEYDOWN){int key=(int)message.wParam;
            if(readingShortcut(key,control,alt,(GetKeyState(VK_SHIFT)&0x8000)!=0,GetFocus()))continue;
            if(control && key=='O'){command(Import);continue;}
            if(control && key=='F' && page==Page::Reading){long pos=visiblePosition();readingMenu=true;layout();jump(pos);SetFocus(findEdit);SendMessageW(findEdit,EM_SETSEL,0,-1);continue;}
            if(control&&(GetKeyState(VK_SHIFT)&0x8000)&&key=='H'&&page==Page::Reading){command(Hover);continue;}
            if(control && key=='D' && page==Page::Reading){addBookmark();continue;}
            if(key==VK_F3 && page==Page::Reading){findNext();continue;}
            if(key==VK_F11){toggleFullScreen();continue;}
            if(key==VK_ESCAPE&&fullScreen){toggleFullScreen();continue;}
            if(key==VK_ESCAPE&&page==Page::Reading){if(readingMenu)toggleReadingMenu();else setPage(Page::Shelf);continue;}
            if(key==VK_RETURN&&GetFocus()==findEdit){findNext();continue;}
            if(key==VK_RETURN&&GetFocus()==list&&page==Page::Shelf){openBook((int)SendMessageW(list,LB_GETCURSEL,0,0));continue;}
            if(key==VK_RETURN&&GetFocus()==list&&page==Page::Search){openSearchHit((int)SendMessageW(list,LB_GETCURSEL,0,0));continue;}
            if(key==VK_RETURN&&GetFocus()==list&&page==Page::Feed){openArticle((int)SendMessageW(list,LB_GETCURSEL,0,0));continue;}
            if(key==VK_RETURN&&GetFocus()==keyword&&page==Page::Search){startSearch(false);continue;}
            if(key==VK_RETURN&&page==Page::Feed&&(GetFocus()==feedUrl||GetParent(GetFocus())==feedUrl)){loadFeed();continue;}
            if(key==VK_DELETE&&GetFocus()==list&&(page!=Page::Reading||bookmarkMode)){removeSelection();continue;}
            if(alt&&page==Page::Reading&&(key==VK_LEFT||key==VK_RIGHT)){navigateChapter(key==VK_RIGHT?1:-1);continue;}
            if(key==VK_TAB){HWND next=GetNextDlgTabItem(window,GetFocus(),(GetKeyState(VK_SHIFT)&0x8000)!=0);if(next)SetFocus(next);continue;}
        }
        TranslateMessage(&message);DispatchMessageW(&message);
    }
    DeleteObject(uiFont);DeleteObject(headingFont);DeleteObject(smallFont);DeleteObject(itemFont);DeleteObject(brandFont);DeleteObject(bgBrush);DeleteObject(panelBrush);FreeLibrary(rich);CoUninitialize();if(mutex)CloseHandle(mutex);return (int)message.wParam;
}
