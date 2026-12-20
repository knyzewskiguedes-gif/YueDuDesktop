#include "core.h"
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <sstream>
#include "json.hpp"
using namespace reader;
static void require(bool condition,const char* msg){if(!condition)throw std::runtime_error(msg);}
int main(){
    try{
        require(wide(utf8(L"中文阅读😀"))==L"中文阅读😀","UTF-8 round trip");
        require(decode("\xef\xbb\xbfhello\r\nworld\n")==L"hello\rworld\r","BOM and paragraph offsets");
        require(decode(std::string("\xff\xfe\x2d\x4e\x87\x65",6))==L"中文","UTF-16 LE");
        require(decode(std::string("\xfe\xff\x4e\x2d\x65\x87",6))==L"中文","UTF-16 BE");
        require(decode(std::string("\xd6\xd0\xce\xc4",4))==L"中文","GB18030 fallback");
        bool bad=false;try{decode(std::string("\xff\xfe\x01",3));}catch(...){bad=true;}require(bad,"Reject truncated UTF-16");
        std::wstring novel=L"引言\r第一章 初见\r正文\r第十二章 重逢\r尾声\r";
        auto toc=chapters(novel);require(toc.size()==4,"Chinese chapter detection");
        require(toc[1].position==3 && novel.substr(toc[2].position,4)==L"第十二章","Chapter positions");
        require(chapters(L"普通的文字\r第二天，我们出发。").size()==1,"No false chapter match");
        require(chapters(L"Chapter 1 Arrival\rText\rCHAPTER 2 Home").size()==2,"English chapters");
        auto sources=parseSources(R"([{"bookSourceName":"Demo","bookSourceUrl":"https://example.org","enabled":false}])");
        require(sources.size()==1&&!sources[0].enabled,"Source metadata import");
        require(parseSources(R"({"bookSourceName":"Single","bookSourceUrl":"https://example.org"})").size()==1,"Single source import");
        bad=false;try{parseSources(R"([{"bookSourceName":"Invalid"}])");}catch(...){bad=true;}require(bad,"Reject malformed source");
        State s;s.settings={2,24,L"微软雅黑"};s.lastBook=L"E:\\中文.txt";
        s.settings.fontSize=8;s.settings.fontWeight=300;s.settings.readerTextColor=RGB(23,45,67);s.settings.mainBounds={30,40,1200,800,144,true};s.settings.readerBounds={70,80,480,300,96,false};
        Book b;b.title=L"测试书籍";b.path=s.lastBook;b.position=42;b.length=100;b.bookmarks.push_back({L"第一章",22});s.books.push_back(b);s.sources=sources;
        auto file=fs::temp_directory_path()/(L"yuedu-test-"+std::to_wstring(GetCurrentProcessId())+L".json");
        saveState(file,s);auto restored=loadState(file);
        {auto firstBackup=file;firstBackup+=L".bak";require(loadState(firstBackup).books[0].position==42,"First save also creates a flushed recovery copy");}
        require(restored.books[0].position==42&&restored.books[0].bookmarks[0].title==L"第一章","Persistent reading data");
        require(restored.settings.theme==2&&restored.settings.font==L"微软雅黑"&&restored.lastBook==s.lastBook,"Persistent settings");
        require(restored.settings.fontSize==8&&restored.settings.fontWeight==300&&restored.settings.readerTextColor==RGB(23,45,67),"Persist independent reader typography");
        require(restored.settings.mainBounds.width==1200&&restored.settings.mainBounds.dpi==144&&restored.settings.mainBounds.maximized&&restored.settings.readerBounds.width==480,"Persist separate mode placement");
        s.books[0].position=68;saveState(file,s);require(loadState(file).books[0].position==68,"Atomic overwrite");
        auto backup=file;backup+=L".bak";auto older=file;older+=L".bak.2";require(loadState(backup).books[0].position==68,"Latest valid state has a recovery copy");
        s.books[0].position=90;saveState(file,s);require(loadState(backup).books[0].position==90&&loadState(older).books[0].position==68,"Two validated backup generations retained");
        auto modified=fs::last_write_time(file);saveState(file,s);require(fs::last_write_time(file)==modified,"Unchanged state does not rewrite disk");
        {std::ofstream out(file,std::ios::binary);out<<std::string(4096,'\0');}bool recovered=false;auto salvaged=loadStateRecovering(file,recovered);require(recovered&&salvaged.books[0].position==90,"Zero-filled primary recovers from backup");require(readBytes(file)==std::string(4096,'\0'),"Recovery read preserves damaged primary");
        bad=false;try{saveState(file,s);}catch(...){bad=true;}require(bad&&readBytes(file)==std::string(4096,'\0'),"Save refuses to overwrite unreadable primary");
        {std::ofstream out(backup);out<<"{bad";}salvaged=loadStateRecovering(file,recovered);require(recovered&&salvaged.books[0].position==68,"Older valid backup survives primary and latest backup corruption");
        fs::remove(older);bad=false;try{loadStateRecovering(file,recovered);}catch(...){bad=true;}require(bad,"Startup fails closed when all saved copies are unreadable");
        auto temporary=file;temporary+=L".tmp";saveState(temporary,s);salvaged=loadStateRecovering(file,recovered);require(recovered&&salvaged.books[0].position==90,"Flushed temporary state is recoverable after interrupted replacement");
        fs::remove(temporary);fs::remove(file);fs::remove(backup);salvaged=loadStateRecovering(file,recovered);require(!recovered&&salvaged.books.empty(),"New installation starts empty only when no saved files exist");
        {std::ofstream out(file);out<<"{bad";}bad=false;try{loadState(file);}catch(...){bad=true;}require(bad,"Reject corrupted backup");
        fs::remove(file);
        auto root=fs::temp_directory_path()/(L"yuedu-split-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(root);
        State split=s;split.settings.theme=6;split.settings.customBackground=RGB(11,22,33);split.settings.customText=RGB(220,230,240);split.settings.accentColors[0]=RGB(190,30,80);
        split.sources=sources;split.feeds={L"https://example.org/feed"};split.replaceRules={{L"替换",L"旧",L"新",L"",true,false}};
        split.books[0].position=120;split.books[0].chapterIndex=1;split.books[0].onlineChapters={{L"首章",L"https://example.org/1"},{L"次章",L"https://example.org/2"}};
        BookEdition edition;edition.name=L"来源";edition.sourceUrl=L"https://example.org";edition.bookUrl=L"https://example.org/book";edition.chapters=split.books[0].onlineChapters;edition.chapterIndex=1;edition.position=99;edition.visited=true;split.books[0].editions={edition};
        Book second;second.path=L"E:\\另一本书.txt";second.title=L"另一本书";second.position=70;split.books.push_back(second);
        saveState(root/L"state.json",split);auto originalLegacy=readBytes(root/L"state.json");std::vector<std::wstring> notices;auto migrated=loadLibrary(root,notices);
        require(notices.empty()&&migrated.books.size()==2&&migrated.sources.size()==1&&migrated.settings.customBackground==split.settings.customBackground,"Legacy data migrates to separate components");
        require(readBytes(root/L"state.json")==originalLegacy,"Migration preserves legacy file unchanged");
        auto store=root/L"library";fs::path firstFolder,secondFolder;
        for(auto& entry:fs::directory_iterator(store/L"books")){auto data=nlohmann::json::parse(readBytes(entry.path()/L"book.json"));if(data["data"]["path"].get<std::string>()==utf8(split.books[0].path))firstFolder=entry.path();else secondFolder=entry.path();}
        require(!firstFolder.empty()&&!secondFolder.empty(),"Each book has its own record directory");
        auto metadata=nlohmann::json::parse(readBytes(firstFolder/L"book.json"));auto progress=nlohmann::json::parse(readBytes(firstFolder/L"progress.json"));
        require(!metadata["data"].contains("position")&&!metadata["data"].contains("bookmarks")&&!progress["data"].contains("onlineChapters"),"Book metadata, progress and bookmarks are separate");
        auto settingsTime=fs::last_write_time(store/L"settings.json"),sourcesTime=fs::last_write_time(store/L"sources.json"),bookTime=fs::last_write_time(firstFolder/L"book.json");
        split.books[0].position=150;split.books[0].editions[0].position=130;saveLibrary(root,split);
        require(fs::last_write_time(store/L"settings.json")==settingsTime&&fs::last_write_time(store/L"sources.json")==sourcesTime&&fs::last_write_time(firstFolder/L"book.json")==bookTime,"Reading progress does not rewrite settings, sources or book metadata");
        auto reopened=loadLibrary(root,notices);require(reopened.books[0].position==150&&reopened.books[0].editions[0].position==130&&reopened.books[0].bookmarks.size()==1,"Split records reassemble with source positions and bookmarks");
        auto settingsFile=store/L"settings.json";auto settingsBytes=readBytes(settingsFile);{std::ofstream badSettings(settingsFile,std::ios::binary);badSettings<<std::string(4096,'\0');}
        reopened=loadLibrary(root,notices);require(!notices.empty()&&reopened.settings.customBackground==split.settings.customBackground&&reopened.settings.customText==split.settings.customText&&reopened.settings.accentColors==split.settings.accentColors,"Theme colors recover independently from their own backup");
        for(auto suffix:{L"",L".tmp",L".bak",L".bak.2"}){auto path=settingsFile;path+=suffix;std::ofstream badSettings(path,std::ios::binary);badSettings<<std::string(4096,'\0');}
        reopened=loadLibrary(root,notices);require(!reopened.unavailableFiles.empty()&&reopened.books.size()==2&&reopened.books[0].position==150&&reopened.sources.size()==1,"Unrecoverable settings do not discard shelf, sources or progress");
        reopened.books[1].position=88;bad=false;try{saveLibrary(root,reopened);}catch(...){bad=true;}require(bad&&readBytes(settingsFile)==std::string(4096,'\0'),"Failed settings remain protected while other components save");reopened=loadLibrary(root,notices);require(reopened.books[1].position==88,"Healthy book progress still saves when another component is unavailable");
        for(auto suffix:{L"",L".bak"}){auto path=settingsFile;path+=suffix;std::ofstream restoredSettings(path,std::ios::binary);restoredSettings<<settingsBytes;}fs::remove(settingsFile.wstring()+L".tmp");
        auto firstProgress=firstFolder/L"progress.json";auto progressBytes=readBytes(firstProgress);
        for(auto suffix:{L"",L".tmp",L".bak",L".bak.2"}){auto path=firstProgress;path+=suffix;std::ofstream broken(path,std::ios::binary);broken<<"{bad";}
        reopened=loadLibrary(root,notices);require(reopened.books[1].position==88&&reopened.settings.customBackground==split.settings.customBackground&&reopened.books[0].onlineChapters.size()==2&&reopened.books[0].bookmarks.size()==1,"One book's damaged progress leaves other books, theme, TOC and bookmarks intact");
        reopened.books[1].position=92;try{saveLibrary(root,reopened);}catch(...){}require(readBytes(firstProgress)=="{bad"&&loadLibrary(root,notices).books[1].position==92,"Unavailable progress is not replaced with a default position");
        require(readBytes(root/L"state.json")==originalLegacy,"Split saves never overwrite the pre-migration snapshot");
        auto cleanupRoot=fs::temp_directory_path()/(L"yuedu-cleanup-"+std::to_wstring(GetCurrentProcessId()));fs::create_directories(cleanupRoot);
        State cleanup;Book removed;removed.title=L"待删除";removed.path=(cleanupRoot/L"original.txt").wstring();removed.bookUrl=L"https://example.org/deleted";removed.bookmarks={{L"书签",5}};BookEdition alternative;alternative.bookUrl=L"https://example.org/alternate";BookEdition shared;shared.bookUrl=L"https://example.org/shared";removed.editions={alternative,shared};
        Book retained;retained.title=L"保留";retained.path=(cleanupRoot/L"retained.txt").wstring();retained.bookUrl=shared.bookUrl;cleanup.books={removed,retained};cleanup.lastBook=removed.path;
        {std::ofstream original(fs::path(removed.path));original<<"Keep original";}saveLibrary(cleanupRoot,cleanup);
        auto cacheFolder=[&](const std::wstring& url){uint64_t hash=14695981039346656037ULL;for(unsigned char c:utf8(url)){hash^=c;hash*=1099511628211ULL;}std::ostringstream name;name<<std::hex<<hash;return cleanupRoot/L"cache"/fs::u8path(name.str());};
        for(auto url:{removed.bookUrl,alternative.bookUrl,shared.bookUrl}){auto folder=cacheFolder(url);fs::create_directories(folder);std::ofstream cached(folder/L"chapter.txt");cached<<"cached";}
        fs::path removedFolder;for(auto& entry:fs::directory_iterator(cleanupRoot/L"library"/L"books")){auto data=nlohmann::json::parse(readBytes(entry.path()/L"book.json"));if(data["data"]["path"].get<std::string>()==utf8(removed.path))removedFolder=entry.path();}
        removeLibraryBook(cleanupRoot,cleanup,0,notices);
        require(notices.empty()&&cleanup.books.size()==1&&cleanup.lastBook.empty()&&!fs::exists(removedFolder),"Removing a book deletes its metadata, progress, bookmarks and their backup files");
        require(!fs::exists(cacheFolder(removed.bookUrl))&&!fs::exists(cacheFolder(alternative.bookUrl))&&fs::exists(cacheFolder(shared.bookUrl)),"Removal deletes every unshared source cache and keeps shared cache");
        require(fs::exists(removed.path)&&readBytes(removed.path)=="Keep original","Removing shelf entry preserves the imported local original");
        removeLibraryBook(cleanupRoot,cleanup,0,notices);require(notices.empty()&&!fs::exists(cacheFolder(shared.bookUrl)),"Last cache reference removal deletes previously shared cache");
        {std::ofstream damaged(cleanupRoot/L"library"/L"shelf.json");damaged<<"{bad";}require(loadLibrary(cleanupRoot,notices).books.empty(),"Shelf backup recovery cannot resurrect deleted books");
        auto articles=cleanupRoot/L"articles";fs::create_directories(articles);Book article;article.title=L"订阅文章";article.path=(articles/L"1.txt").wstring();{std::ofstream content(fs::path(article.path));content<<"article";}cleanup.books={article};saveLibrary(cleanupRoot,cleanup);
        auto shelf=nlohmann::json::parse(readBytes(cleanupRoot/L"library"/L"shelf.json"));auto articleId=shelf["data"][0]["id"].get<std::string>();auto deletions=cleanupRoot/L"library"/L"deletions";fs::create_directories(deletions);
        nlohmann::json interrupted={{"version",2},{"kind","deletion"},{"data",{{"path",utf8(article.path)},{"committed",false},{"urls",nlohmann::json::array()}}}};{std::ofstream pending(deletions/fs::u8path(articleId+".json"));pending<<interrupted.dump();}
        auto canceledDeletion=loadLibrary(cleanupRoot,notices);require(notices.empty()&&canceledDeletion.books.size()==1&&fs::exists(article.path),"An uncommitted deletion never removes a retained book");
        interrupted["data"]["committed"]=true;{std::ofstream pending(deletions/fs::u8path(articleId+".json"));pending<<interrupted.dump();}
        auto afterCleanup=loadLibrary(cleanupRoot,notices);require(notices.empty()&&afterCleanup.books.empty()&&!fs::exists(article.path)&&!fs::exists(cleanupRoot/L"library"/L"books"/fs::u8path(articleId)),"Startup completes an interrupted deletion and removes owned RSS article data");
        std::cout<<"PASS: encoding, paragraphs, chapters, sources, persistence, corruption rejection\n";
        return 0;
    }catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}
