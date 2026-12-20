#include "core.h"
#include <richedit.h>
#include <commdlg.h>
#include <iostream>
#include <stdexcept>
static void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){
    HMODULE module=LoadLibraryW(L"Msftedit.dll");
    HWND host=CreateWindowExW(0,L"STATIC",L"Private control test",WS_OVERLAPPEDWINDOW,0,0,1000,700,nullptr,nullptr,nullptr,nullptr);
    HWND edit=CreateWindowExW(0,MSFTEDIT_CLASS,L"",WS_CHILD|WS_VSCROLL|ES_MULTILINE|ES_READONLY,0,0,700,500,host,nullptr,nullptr,nullptr);
    try{
        require(module&&host&&edit,"Create Windows Rich Edit control");
        SendMessageW(edit,EM_SETTEXTMODE,TM_PLAINTEXT,0);
        auto text=reader::decode(reader::utf8(L"前言\n第一章 开始\r\n中文段落。\n第二章 结束\n最后一行。"));
        SetWindowTextW(edit,text.c_str());
        GETTEXTLENGTHEX length{GTL_NUMCHARS|GTL_PRECISE,1200};
        require(SendMessageW(edit,EM_GETTEXTLENGTHEX,(WPARAM)&length,0)==(LRESULT)text.size(),"Control and core character offsets agree");
        auto chapters=reader::chapters(text);require(chapters.size()==3,"Detected chapter count");
        wchar_t buffer[64]{};TEXTRANGEW range{{chapters[1].position,chapters[1].position+6},buffer};
        SendMessageW(edit,EM_GETTEXTRANGE,0,(LPARAM)&range);
        require(std::wstring(buffer)==L"第一章 开始","Directory positions match actual rendered text");
        FINDTEXTEXW find{};find.chrg={0,-1};find.lpstrText=L"中文段落";
        require(SendMessageW(edit,EM_FINDTEXTEXW,FR_DOWN,(LPARAM)&find)==(LRESULT)text.find(L"中文段落"),"Search offsets agree");
        std::wstring longText;
        for(int i=0;i<500;++i)longText+=L"用于验证阅读位置恢复的文本段落。\r";
        SetWindowTextW(edit,longText.c_str());long target=3000;
        SendMessageW(edit,EM_SETSEL,target,target);SendMessageW(edit,EM_SCROLLCARET,0,0);
        auto line=SendMessageW(edit,EM_EXLINEFROMCHAR,0,target);
        auto first=SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0);
        SendMessageW(edit,EM_LINESCROLL,0,line-first);
        auto restored=SendMessageW(edit,EM_LINEINDEX,SendMessageW(edit,EM_GETFIRSTVISIBLELINE,0,0),0);
        require(restored<=target&&target-restored<40,"Resume places saved paragraph at viewport top");
        DestroyWindow(edit);DestroyWindow(host);FreeLibrary(module);
        std::cout<<"PASS: Rich Edit character offsets, directory, search, viewport restoration\n";return 0;
    }catch(const std::exception& e){if(edit)DestroyWindow(edit);if(host)DestroyWindow(host);if(module)FreeLibrary(module);std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}
