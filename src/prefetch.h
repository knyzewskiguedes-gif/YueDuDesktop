#pragma once
#include "online.h"
#include <objbase.h>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <chrono>
namespace reader {
class ChapterPrefetch {
    struct Task {Book book;int chapter;std::shared_ptr<std::atomic_bool> cancel;};
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Task> tasks;
    std::shared_ptr<std::atomic_bool> token;
    std::wstring bookKey;
    std::thread worker;
    bool stopping=false,working=false;
    void run(){
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        for(;;){Task task;
            {std::unique_lock<std::mutex> lock(mutex);changed.wait(lock,[&]{return stopping||!tasks.empty();});if(stopping)break;task=std::move(tasks.front());tasks.pop_front();working=true;}
            try{if(!task.cancel->load())onlineChapter(task.book,task.chapter,task.cancel.get());}catch(const std::exception&){}
            {std::lock_guard<std::mutex> lock(mutex);working=false;}changed.notify_all();
        }
        CoUninitialize();
    }
public:
    ~ChapterPrefetch(){shutdown();}
    void schedule(const Book& book,int chapter){
        std::lock_guard<std::mutex> lock(mutex);if(stopping)return;
        auto key=book.bookUrl+L"\n"+wide(book.sourceRule);
        if(key!=bookKey||!token||token->load()){if(token)*token=true;token=std::make_shared<std::atomic_bool>(false);bookKey=std::move(key);}
        tasks.clear();for(int i:{chapter+1,chapter+2,chapter-1})if(i>=0&&i<(int)book.onlineChapters.size())tasks.push_back({book,i,token});
        if(!worker.joinable())worker=std::thread([this]{run();});changed.notify_all();
    }
    void cancel(){std::lock_guard<std::mutex> lock(mutex);if(token)*token=true;tasks.clear();bookKey.clear();changed.notify_all();}
    bool cancelAndWait(){cancel();return waitIdle(std::chrono::seconds(15));}
    void shutdown(){
        {std::lock_guard<std::mutex> lock(mutex);stopping=true;if(token)*token=true;tasks.clear();}changed.notify_all();if(worker.joinable())worker.join();
    }
    bool waitIdle(std::chrono::milliseconds timeout){std::unique_lock<std::mutex> lock(mutex);return changed.wait_for(lock,timeout,[&]{return tasks.empty()&&!working;});}
};
}
