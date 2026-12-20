#pragma once
#include "core.h"
namespace reader {
struct PromptField { std::wstring label,value;bool password=false,multiline=false,checkbox=false; };
int promptForm(HWND owner,const std::wstring& title,const std::wstring& description,std::vector<PromptField>& fields,const std::vector<std::wstring>& actions={L"确定"});
int chooseItem(HWND owner,const std::wstring& title,const std::vector<std::wstring>& items,int selected=0,const std::wstring& extra={});
}
