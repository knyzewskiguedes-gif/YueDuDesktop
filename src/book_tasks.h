#pragma once
#include "online.h"
#include <objbase.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
namespace reader {
inline std::wstring replacedChapter(const std::wstring& body,const std::vector<ReplaceRule>& rules,const std::wstring& title){
    auto end=body.find(L'\r');if(end==std::wstring::npos)return applyReplaceRules(body,rules,title,false);
    return applyReplaceRules(body.substr(0,end),rules,title,true)+L"\r"+applyReplaceRules(body.substr(end+1),rules,title,false);
}
inline Document replacedDocument(Document document,const std::vector<ReplaceRule>& rules,const std::wstring& title){
    if(rules.empty())return document;Document result;size_t cursor=0;
    for(auto& chapter:document.chapters){size_t start=chapter.position;if(start<cursor||start>=document.text.size())continue;auto end=document.text.find(L'\r',start);if(end==std::wstring::npos)end=document.text.size();auto line=document.text.substr(start,end-start);auto first=line.find_first_not_of(L" \t　"),last=line.find_last_not_of(L" \t　");if(first==std::wstring::npos||line.substr(first,last-first+1)!=chapter.title)continue;
        result.text+=applyReplaceRules(document.text.substr(cursor,start-cursor),rules,title,false);auto heading=applyReplaceRules(chapter.title,rules,title,true);result.chapters.push_back({heading,(long)result.text.size()});result.text+=line.substr(0,first)+heading+line.substr(last+1);if(end<document.text.size())result.text+=L'\r';cursor=std::min(end+1,document.text.size());
    }result.text+=applyReplaceRules(document.text.substr(cursor),rules,title,false);if(result.chapters.empty())result.chapters=chapters(result.text);return result;
}
struct BookTaskEvent {std::wstring path,message;bool finished=false,failed=false,exporting=false;};
class BookTasks {
    struct Task {Book book;fs::path output;std::vector<ReplaceRule> rules;std::shared_ptr<std::atomic_bool> cancel;std::function<void(BookTaskEvent)> notify;};
    std::mutex mutex;std::condition_variable changed;std::deque<Task> queue;std::thread worker;std::shared_ptr<std::atomic_bool> token;bool stopping=false,working=false;std::wstring currentKey;
    static void check(const Task& t){if(t.cancel->load())throw std::runtime_error("任务已取消");}
    static BookTaskEvent execute(Task& t){
        fs::path temporary;try{
            bool exporting=!t.output.empty();std::ofstream output;
            if(exporting){temporary=t.output;temporary+=L".part-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());output.open(temporary,std::ios::binary);if(!output)throw std::runtime_error("无法写入导出文件");}
            int failures=0,total=(int)t.book.onlineChapters.size();
            if(exporting&&total==0){check(t);std::ifstream source(fs::path(t.book.path),std::ios::binary);if(!source)throw std::runtime_error("无法读取原文件");char buffer[65536];while(source){check(t);source.read(buffer,sizeof(buffer));output.write(buffer,source.gcount());}if(source.bad())throw std::runtime_error("原文件读取失败");}
            for(int i=0;i<total;++i){check(t);try{auto text=onlineChapter(t.book,i,t.cancel.get());if(exporting){text=replacedChapter(text,t.rules,t.book.title);std::string bytes=utf8(text);std::string lines;lines.reserve(bytes.size()+100);for(char c:bytes){if(c=='\r')lines+='\n';else lines+=c;}output<<lines<<"\n\n";}}catch(const std::exception&){check(t);if(exporting)throw;++failures;}
                if(t.notify)t.notify({t.book.path,(exporting?L"导出 ":L"缓存 ")+std::to_wstring(i+1)+L" / "+std::to_wstring(total),false,false});
            }
            check(t);if(exporting){output.flush();if(!output)throw std::runtime_error("导出文件写入失败");output.close();check(t);if(!MoveFileExW(temporary.c_str(),t.output.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("无法保存导出文件");temporary.clear();}
            return {t.book.path,exporting?L"导出完成":failures?L"缓存完成 · 失败 "+std::to_wstring(failures):L"缓存完成",true,failures>0,exporting};
        }catch(const std::exception& e){if(!temporary.empty()){std::error_code ignored;fs::remove(temporary,ignored);}return {t.book.path,t.cancel->load()?L"任务已取消":wide(e.what()),true,!t.cancel->load(),!t.output.empty()};}
    }
    void run(){CoInitializeEx(nullptr,COINIT_MULTITHREADED);for(;;){Task task;{std::unique_lock<std::mutex> lock(mutex);changed.wait(lock,[&]{return stopping||!queue.empty();});if(stopping)break;task=std::move(queue.front());queue.pop_front();working=true;token=task.cancel;currentKey=task.book.path+L"\n"+task.output.wstring();}
            auto result=execute(task);{std::lock_guard<std::mutex> lock(mutex);working=false;currentKey.clear();token.reset();}changed.notify_all();if(task.notify)task.notify(std::move(result));
        }CoUninitialize();}
public:
    ~BookTasks(){shutdown();}
    bool enqueue(Book book,fs::path output,std::vector<ReplaceRule> rules,std::function<void(BookTaskEvent)> notify){std::lock_guard<std::mutex> lock(mutex);if(stopping)return false;auto key=book.path+L"\n"+output.wstring();if(currentKey==key||std::any_of(queue.begin(),queue.end(),[&](const Task& t){return t.book.path+L"\n"+t.output.wstring()==key;}))return false;queue.push_back({std::move(book),std::move(output),std::move(rules),std::make_shared<std::atomic_bool>(false),std::move(notify)});if(!worker.joinable())worker=std::thread([this]{run();});changed.notify_all();return true;}
    bool active(){std::lock_guard<std::mutex> lock(mutex);return working||!queue.empty();}
    void cancel(){std::lock_guard<std::mutex> lock(mutex);if(token)*token=true;queue.clear();changed.notify_all();}
    bool cancelAndWait(){cancel();std::unique_lock<std::mutex> lock(mutex);return changed.wait_for(lock,std::chrono::seconds(15),[&]{return !working&&queue.empty();});}
    bool waitIdle(std::chrono::milliseconds duration){std::unique_lock<std::mutex> lock(mutex);return changed.wait_for(lock,duration,[&]{return !working&&queue.empty();});}
    void shutdown(){{std::lock_guard<std::mutex> lock(mutex);stopping=true;if(token)*token=true;queue.clear();}changed.notify_all();if(worker.joinable())worker.join();}
};
}
