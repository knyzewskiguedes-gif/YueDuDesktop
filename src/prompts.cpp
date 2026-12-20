#include "prompts.h"
namespace reader {
namespace {
struct Form {std::wstring description;std::vector<PromptField> fields;std::vector<std::wstring> actions;int result=0,dpi=96;HFONT font{};};
int scale(Form* f,int x){return MulDiv(x,f->dpi,96);}
LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){auto f=(Form*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);if(msg==WM_NCCREATE){f=(Form*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)f);}if(!f)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){case WM_CREATE:{f->dpi=GetDpiForWindow(hwnd);auto p=[&](int n){return scale(f,n);};f->font=CreateFontW(-p(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");
        auto control=[&](const wchar_t* cls,const std::wstring& text,int id,int x,int y,int w,int h,DWORD style){HWND child=CreateWindowExW(wcscmp(cls,L"EDIT")==0?WS_EX_CLIENTEDGE:0,cls,text.c_str(),WS_CHILD|WS_VISIBLE|style,p(x),p(y),p(w),p(h),hwnd,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(child,WM_SETFONT,(WPARAM)f->font,TRUE);return child;};
        int y=24;for(size_t i=0;i<f->fields.size();++i){auto& field=f->fields[i];if(field.checkbox){auto box=control(L"BUTTON",field.label,100+(int)i,24,y,570,30,BS_AUTOCHECKBOX|WS_TABSTOP);SendMessageW(box,BM_SETCHECK,field.value==L"1"?BST_CHECKED:BST_UNCHECKED,0);y+=40;continue;}control(L"STATIC",field.label,0,24,y,570,24,0);y+=26;auto edit=control(L"EDIT",field.value,100+(int)i,24,y,570,field.multiline?250:30,WS_TABSTOP|(field.password?ES_PASSWORD:0)|(field.multiline?ES_MULTILINE|WS_VSCROLL|ES_WANTRETURN:ES_AUTOHSCROLL));SendMessageW(edit,EM_SETLIMITTEXT,field.multiline?2*1024*1024:8192,0);y+=field.multiline?266:46;}
        int x=594-(int)(f->actions.size()+1)*112;control(L"BUTTON",L"取消",IDCANCEL,x,y+8,104,34,WS_TABSTOP);x+=112;for(size_t i=0;i<f->actions.size();++i){control(L"BUTTON",f->actions[i],200+(int)i,x,y+8,104,34,WS_TABSTOP|(i==0?BS_DEFPUSHBUTTON:0));x+=112;}return 0;}
    case WM_COMMAND:{int id=LOWORD(wp);if(id==IDOK)id=200;if(id==IDCANCEL){DestroyWindow(hwnd);return 0;}if(id>=200&&id<200+(int)f->actions.size()){for(size_t i=0;i<f->fields.size();++i){auto edit=GetDlgItem(hwnd,100+(int)i);if(f->fields[i].checkbox){f->fields[i].value=SendMessageW(edit,BM_GETCHECK,0,0)==BST_CHECKED?L"1":L"0";continue;}int n=GetWindowTextLengthW(edit);std::wstring value(n+1,L'\0');GetWindowTextW(edit,value.data(),n+1);value.resize(n);f->fields[i].value=std::move(value);}f->result=id-199;DestroyWindow(hwnd);return 0;}break;}
    case WM_CLOSE:DestroyWindow(hwnd);return 0;
    case WM_DESTROY:if(f->font)DeleteObject(f->font);return 0;}
    return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int promptForm(HWND owner,const std::wstring& title,const std::wstring& description,std::vector<PromptField>& fields,const std::vector<std::wstring>& actions){
    (void)description;Form f;f.fields=fields;f.actions=actions;f.dpi=GetDpiForWindow(owner);int h=24+66+38;for(auto& field:fields)h+=field.checkbox?40:field.multiline?292:72;WNDCLASSW c{};c.lpfnWndProc=proc;c.hInstance=GetModuleHandleW(nullptr);c.hCursor=LoadCursorW(nullptr,IDC_ARROW);c.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);c.lpszClassName=L"YueDu.Prompt";RegisterClassW(&c);RECT r{};GetWindowRect(owner,&r);int w=scale(&f,640),height=scale(&f,h);HWND dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,c.lpszClassName,title.c_str(),WS_CAPTION|WS_SYSMENU,(r.left+r.right-w)/2,(r.top+r.bottom-height)/2,w,height,owner,nullptr,c.hInstance,&f);if(!dialog)return 0;EnableWindow(owner,FALSE);ShowWindow(dialog,SW_SHOW);SetFocus(GetDlgItem(dialog,100));MSG msg{};while(IsWindow(dialog)){int n=GetMessageW(&msg,nullptr,0,0);if(n<=0){if(n==0)PostQuitMessage((int)msg.wParam);break;}if(!IsDialogMessageW(dialog,&msg)){TranslateMessage(&msg);DispatchMessageW(&msg);}}
    EnableWindow(owner,TRUE);SetActiveWindow(owner);if(f.result)fields=std::move(f.fields);return f.result;
}
namespace {
struct Choice {const std::vector<std::wstring>* items;std::wstring extra;int selected=0,result=0;HFONT font=nullptr;};
LRESULT CALLBACK choiceProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    auto c=(Choice*)GetWindowLongPtrW(hwnd,GWLP_USERDATA);if(msg==WM_NCCREATE){c=(Choice*)((CREATESTRUCTW*)lp)->lpCreateParams;SetWindowLongPtrW(hwnd,GWLP_USERDATA,(LONG_PTR)c);}if(!c)return DefWindowProcW(hwnd,msg,wp,lp);
    switch(msg){case WM_CREATE:{int dpi=GetDpiForWindow(hwnd);auto p=[&](int v){return MulDiv(v,dpi,96);};c->font=CreateFontW(-p(14),0,0,0,FW_NORMAL,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Microsoft YaHei UI");auto add=[&](const wchar_t* cls,const wchar_t* text,int id,int x,int y,int w,int h,DWORD style){auto child=CreateWindowExW(0,cls,text,WS_CHILD|WS_VISIBLE|style,p(x),p(y),p(w),p(h),hwnd,(HMENU)(INT_PTR)id,nullptr,nullptr);SendMessageW(child,WM_SETFONT,(WPARAM)c->font,TRUE);return child;};auto list=add(L"LISTBOX",L"",100,20,20,520,300,LBS_NOTIFY|WS_VSCROLL|WS_TABSTOP);for(auto& item:*c->items)SendMessageW(list,LB_ADDSTRING,0,(LPARAM)item.c_str());SendMessageW(list,LB_SETCURSEL,c->selected,0);if(!c->extra.empty())add(L"BUTTON",c->extra.c_str(),102,20,338,124,34,WS_TABSTOP);add(L"BUTTON",L"取消",IDCANCEL,312,338,108,34,WS_TABSTOP);auto apply=add(L"BUTTON",L"切换",IDOK,432,338,108,34,BS_DEFPUSHBUTTON|WS_TABSTOP);EnableWindow(apply,!c->items->empty());return 0;}
    case WM_COMMAND:{int id=LOWORD(wp);if(id==102){c->result=-1;DestroyWindow(hwnd);return 0;}if(id==IDCANCEL){DestroyWindow(hwnd);return 0;}if(id==IDOK||(id==100&&HIWORD(wp)==LBN_DBLCLK)){int i=(int)SendDlgItemMessageW(hwnd,100,LB_GETCURSEL,0,0);if(i!=LB_ERR){c->result=i+1;DestroyWindow(hwnd);}return 0;}break;}
    case WM_CLOSE:DestroyWindow(hwnd);return 0;
    case WM_DESTROY:DeleteObject(c->font);return 0;
    }return DefWindowProcW(hwnd,msg,wp,lp);
}
}
int chooseItem(HWND owner,const std::wstring& title,const std::vector<std::wstring>& items,int selected,const std::wstring& extra){
    Choice c{&items,extra,selected};WNDCLASSW cls{};cls.lpfnWndProc=choiceProc;cls.hInstance=GetModuleHandleW(nullptr);cls.hCursor=LoadCursorW(nullptr,IDC_ARROW);cls.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);cls.lpszClassName=L"YueDu.Choice";RegisterClassW(&cls);RECT r{};GetWindowRect(owner,&r);int dpi=GetDpiForWindow(owner),w=MulDiv(580,dpi,96),h=MulDiv(430,dpi,96);auto dialog=CreateWindowExW(WS_EX_DLGMODALFRAME,cls.lpszClassName,title.c_str(),WS_CAPTION|WS_SYSMENU,(r.left+r.right-w)/2,(r.top+r.bottom-h)/2,w,h,owner,nullptr,cls.hInstance,&c);if(!dialog)return 0;EnableWindow(owner,FALSE);ShowWindow(dialog,SW_SHOW);MSG m{};while(IsWindow(dialog)){int n=GetMessageW(&m,nullptr,0,0);if(n<=0){if(n==0)PostQuitMessage((int)m.wParam);break;}if(!IsDialogMessageW(dialog,&m)){TranslateMessage(&m);DispatchMessageW(&m);}}EnableWindow(owner,TRUE);SetActiveWindow(owner);return c.result;
}

}
