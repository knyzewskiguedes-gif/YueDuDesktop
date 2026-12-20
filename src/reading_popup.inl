// Native popup keeps the same command hierarchy while painting with the active palette.
struct ReadingPopup {
    HMENU root{};std::vector<HMENU> levels;std::vector<std::wstring> titles;
    int hot=0,choice=0;bool pressed=false;
    HMENU menu()const{return levels.back();}
    int count()const{return GetMenuItemCount(menu())+(levels.size()>1?1:0);}
};
bool readingPopupOpen=false;
void sizeReadingPopup(HWND hwnd,ReadingPopup* p){
    RECT r{};GetWindowRect(hwnd,&r);MONITORINFO mi{sizeof(mi)};GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);
    int w=px(258),h=px(12+38*p->count());int x=std::clamp(int(r.left),int(mi.rcWork.left),int(mi.rcWork.right)-w),y=std::clamp(int(r.top),int(mi.rcWork.top),int(mi.rcWork.bottom)-h);
    SetWindowPos(hwnd,HWND_TOP,x,y,w,h,SWP_NOACTIVATE);InvalidateRect(hwnd,nullptr,FALSE);
}
void popupBack(HWND hwnd,ReadingPopup* p){if(p->levels.size()>1){p->levels.pop_back();p->titles.pop_back();p->hot=0;sizeReadingPopup(hwnd,p);}else DestroyWindow(hwnd);}
void popupChoose(HWND hwnd,ReadingPopup* p){
    int item=p->hot;if(item<0)return;
    if(p->levels.size()>1){if(item==0){popupBack(hwnd,p);return;}--item;}
    if(auto sub=GetSubMenu(p->menu(),item)){wchar_t name[128]{};GetMenuStringW(p->menu(),item,name,128,MF_BYPOSITION);p->levels.push_back(sub);p->titles.push_back(name);p->hot=1;sizeReadingPopup(hwnd,p);return;}
    p->choice=GetMenuItemID(p->menu(),item);DestroyWindow(hwnd);
}
LRESULT CALLBACK readingPopupProcedure(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto p=(ReadingPopup*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);
    if(msg==WM_NCCREATE){p=(ReadingPopup*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)p);}
    if(!p)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){
    case WM_ERASEBKGND:return 1;
    case WM_PRINTCLIENT:case WM_PAINT:{
        PAINTSTRUCT ps{};HDC target=msg==WM_PAINT?BeginPaint(hwnd,&ps):(HDC)wp;RECT r{};GetClientRect(hwnd,&r);HDC dc=CreateCompatibleDC(target);auto bitmap=CreateCompatibleBitmap(target,std::max(1L,r.right),std::max(1L,r.bottom));auto previous=SelectObject(dc,bitmap);auto t=palette();auto brush=CreateSolidBrush(t.panel);FillRect(dc,&r,brush);DeleteObject(brush);ui::rounded(dc,r,px(10),t.panel,t.line);
        for(int row=0;row<p->count();++row){RECT cell{px(6),px(6+row*38),r.right-px(6),px(6+(row+1)*38)};if(row==p->hot)ui::rounded(dc,cell,px(6),t.selected);std::wstring label;bool back=p->levels.size()>1&&row==0;int item=row-(p->levels.size()>1?1:0);bool submenu=false;
            if(back)label=L"‹  "+p->titles.back();else {wchar_t value[160]{};GetMenuStringW(p->menu(),item,value,160,MF_BYPOSITION);label=value;submenu=GetSubMenu(p->menu(),item)!=nullptr;}
            auto tab=label.find(L'\t');std::wstring key;if(tab!=std::wstring::npos){key=label.substr(tab+1);label.resize(tab);}cell.left+=px(12);cell.right-=px(12);drawText(dc,label,cell,back?itemFont:uiFont,t.ink);drawText(dc,submenu?L"›":key,cell,smallFont,t.muted,DT_RIGHT|DT_VCENTER|DT_SINGLELINE);
        }BitBlt(target,0,0,r.right,r.bottom,dc,0,0,SRCCOPY);SelectObject(dc,previous);DeleteObject(bitmap);DeleteDC(dc);if(msg==WM_PAINT)EndPaint(hwnd,&ps);return 0;
    }
    case WM_MOUSEMOVE:{POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};RECT r{};GetClientRect(hwnd,&r);int row=PtInRect(&r,point)?(point.y-px(6))/px(38):-1;if(row<0||row>=p->count())row=-1;if(row!=p->hot){p->hot=row;InvalidateRect(hwnd,nullptr,FALSE);}return 0;}
    case WM_LBUTTONDOWN:{POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};RECT r{};GetClientRect(hwnd,&r);if(!PtInRect(&r,point)){DestroyWindow(hwnd);return 0;}p->pressed=true;return 0;}
    case WM_LBUTTONUP:if(p->pressed){p->pressed=false;popupChoose(hwnd,p);}return 0;
    case WM_KEYDOWN:if(wp==VK_ESCAPE){DestroyWindow(hwnd);return 0;}if(wp==VK_LEFT||wp==VK_BACK){popupBack(hwnd,p);return 0;}if(wp==VK_RETURN||wp==VK_SPACE||wp==VK_RIGHT){popupChoose(hwnd,p);return 0;}if(wp==VK_UP||wp==VK_DOWN){p->hot=p->hot<0?(wp==VK_DOWN?0:p->count()-1):(p->hot+(wp==VK_DOWN?1:p->count()-1))%p->count();InvalidateRect(hwnd,nullptr,FALSE);return 0;}break;
    case WM_ACTIVATE:if(LOWORD(wp)==WA_INACTIVE)DestroyWindow(hwnd);return 0;
    case WM_CAPTURECHANGED:if((HWND)lp!=hwnd)DestroyWindow(hwnd);return 0;
    case WM_CLOSE:DestroyWindow(hwnd);return 0;
    }
    return DefWindowProcW(hwnd,msg,wp,lp);
}
int showReadingPopup(RECT anchor){
    ReadingPopup p;p.root=createReadingMoreMenu();p.levels.push_back(p.root);
    WNDCLASSW cls{};cls.lpfnWndProc=readingPopupProcedure;cls.hInstance=GetModuleHandleW(nullptr);cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.lpszClassName=L"YueDu.ReadingPopup";RegisterClassW(&cls);
    readingPopupOpen=true;
    HWND popup=CreateWindowExW(WS_EX_TOOLWINDOW,cls.lpszClassName,L"更多",WS_POPUP,anchor.right-px(258),anchor.bottom+px(6),px(258),px(12+38*p.count()),window,nullptr,cls.hInstance,&p);
    if(popup){auto t=palette();ui::windowChrome(popup,t.panel,t.panel,t.ink);sizeReadingPopup(popup,&p);ShowWindow(popup,SW_SHOW);SetFocus(popup);SetCapture(popup);
        MSG msg{};while(IsWindow(popup)){int result=GetMessageW(&msg,nullptr,0,0);if(result<=0){if(result==0)PostQuitMessage((int)msg.wParam);DestroyWindow(popup);break;}TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(GetCapture()==popup)ReleaseCapture();if(GetForegroundWindow()==window)SetFocus(isPdf()?pdfView:editor);
    }readingPopupOpen=false;DestroyMenu(p.root);return p.choice;
}
