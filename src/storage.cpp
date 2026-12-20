#include "serialization.h"
#include <algorithm>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>
namespace reader {
namespace {
using nlohmann::json;
json emptyState(){return {{"version",1},{"books",json::array()}};}
std::string bookKey(const std::wstring& path){
    uint64_t hash=14695981039346656037ULL;for(unsigned char c:utf8(path)){hash^=c;hash*=1099511628211ULL;}
    std::ostringstream out;out<<std::hex<<std::setfill('0')<<std::setw(16)<<hash;return out.str();
}
void validate(const json& value,const std::string& kind){
    if(value.at("version").get<int>()!=2||value.at("kind").get<std::string>()!=kind)throw std::runtime_error("Invalid component format");
    auto& data=value.at("data");auto state=emptyState();
    if(kind=="settings"){
        for(auto key:{"theme","fontSize","font","customBackground","customText","accentColors"})data.at(key);
        if(!data.is_object()||!data.at("accentColors").is_array()||data.at("accentColors").size()!=7)throw std::runtime_error("Invalid settings");state["settings"]=data;
    }else if(kind=="sources"||kind=="feeds"||kind=="replaceRules"){
        if(!data.is_array())throw std::runtime_error("Invalid component list");state[kind]=data;
    }else if(kind=="book"){
        if(!data.at("editions").is_array())throw std::runtime_error("Invalid book sources");for(auto& edition:data.at("editions")){edition.at("bookUrl").get<std::string>();edition.at("sourceUrl").get<std::string>();}
        state["books"]=json::array({data});
    }
    else if(kind=="progress"){
        data.at("position").get<long>();data.at("chapterIndex").get<int>();data.at("opened").get<int64_t>();data.at("length").get<long>();
        if(!data.at("editions").is_array())throw std::runtime_error("Invalid source progress");for(auto& edition:data.at("editions")){edition.at("bookUrl").get<std::string>();edition.at("sourceUrl").get<std::string>();edition.at("position").get<long>();edition.at("chapterIndex").get<int>();edition.at("visited").get<bool>();}
        auto book=data;book["title"]="";state["books"]=json::array({book});
    }else if(kind=="bookmarks"){
        if(!data.at("items").is_array())throw std::runtime_error("Invalid bookmarks");
        state["books"]=json::array({{{"path",data.at("path")},{"title",""},{"bookmarks",data.at("items")}}});
    }else if(kind=="reading")data.at("lastBook").get<std::string>();
    else if(kind=="shelf"){
        if(!data.is_array())throw std::runtime_error("Invalid shelf");std::set<std::string> identities;
        for(auto& item:data){auto path=wide(item.at("path").get<std::string>());auto id=item.at("id").get<std::string>();item.at("title").get<std::string>();
            if(id!=bookKey(path)||!identities.insert(id).second)throw std::runtime_error("Invalid book identity");}
    }else if(kind=="format"){if(data.at("schema").get<int>()!=2)throw std::runtime_error("Unsupported storage schema");}
    else if(kind=="deletion"){data.at("path").get<std::string>();data.at("committed").get<bool>();if(!data.at("urls").is_array())throw std::runtime_error("Invalid deletion record");for(auto& url:data.at("urls"))url.get<std::string>();}
    else throw std::runtime_error("Unknown component");
    stateFromJson(state);
}
void durableReplace(const fs::path& path,const std::string& bytes){
    auto temporary=path;temporary+=L".tmp";fs::create_directories(path.parent_path());
    HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);
    if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create saved component");bool ok=true;size_t offset=0;
    while(offset<bytes.size()){DWORD count=(DWORD)std::min<size_t>(bytes.size()-offset,1024*1024),written=0;if(!WriteFile(file,bytes.data()+offset,count,&written,nullptr)||!written){ok=false;break;}offset+=written;}
    if(ok)ok=FlushFileBuffers(file)!=FALSE;CloseHandle(file);if(!ok)throw std::runtime_error("Cannot flush saved component");
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot replace saved component");
}
json readOne(const fs::path& path,const std::string& kind){auto value=json::parse(readBytes(path,32*1024*1024));validate(value,kind);return value;}
json readComponent(const fs::path& path,const std::string& kind,bool& recovered){
    recovered=false;if(fs::exists(path))try{return readOne(path,kind);}catch(const std::exception&){}
    for(auto suffix:{L".tmp",L".bak",L".bak.2"}){auto candidate=path;candidate+=suffix;if(!fs::exists(candidate))continue;
        try{auto value=readOne(candidate,kind);recovered=true;return value;}catch(const std::exception&){}
    }
    throw std::runtime_error("No valid component copy");
}
void preserveDamaged(const fs::path& path){
    if(!fs::exists(path))return;auto copy=path;copy+=L".damaged-"+std::to_wstring(now())+L"-"+std::to_wstring(GetTickCount64());fs::copy_file(path,copy);
}
void writeComponent(const fs::path& path,const std::string& kind,const json& data,bool create){
    json value={{"version",2},{"kind",kind},{"data",data}};validate(value,kind);auto bytes=value.dump(2);if(bytes.size()>32*1024*1024)throw std::runtime_error("Component exceeds 32 MB");
    auto backup=path;backup+=L".bak";auto older=path;older+=L".bak.2";json previous;
    bool exists=fs::exists(path)||fs::exists(backup)||fs::exists(older);auto temporary=path;temporary+=L".tmp";exists|=fs::exists(temporary);
    if(exists){
        bool recovered=false;previous=readComponent(path,kind,recovered);
        if(!recovered&&previous==value&&fs::exists(backup)){try{if(readOne(backup,kind)==value)return;}catch(const std::exception&) {}}
        if(recovered)preserveDamaged(path);
        if(kind=="book"&&previous.at("data").at("path")!=data.at("path"))throw std::runtime_error("Book identity collision");
        durableReplace(older,previous.dump(2));
    }else if(!create)throw std::runtime_error("Saved component is missing");
    durableReplace(backup,bytes);durableReplace(path,bytes);
}
bool unavailable(const State& state,const fs::path& path){return std::find(state.unavailableFiles.begin(),state.unavailableFiles.end(),path)!=state.unavailableFiles.end();}
void saveDirectory(const fs::path& directory,const State& state,bool initialize){
    auto whole=stateToJson(state);std::vector<std::string> errors;
    auto save=[&](const fs::path& relative,const std::string& kind,const json& data,bool create=false){auto path=directory/relative;
        try{if(unavailable(state,path))throw std::runtime_error("Component was not loaded");writeComponent(path,kind,data,initialize||create);return true;}
        catch(const std::exception& e){errors.push_back(utf8(relative.wstring())+": "+e.what());return false;}
    };
    for(auto kind:{"settings","sources","replaceRules","feeds"})save(fs::u8path(std::string(kind)+".json"),kind,whole.at(kind));
    save(L"reading.json","reading",{{"lastBook",whole.at("lastBook")}});
    std::set<std::string> known;
    if(!initialize)try{bool recovered=false;auto existing=readComponent(directory/L"shelf.json","shelf",recovered);for(auto& item:existing.at("data"))known.insert(item.at("id").get<std::string>());}catch(const std::exception&){}
    json shelf=json::array();bool booksSaved=true;
    for(auto book:whole.at("books")){
        auto id=bookKey(wide(book.at("path").get<std::string>()));bool create=!known.count(id);auto folder=fs::path(L"books")/fs::u8path(id);
        shelf.push_back({{"id",id},{"path",book.at("path")},{"title",book.at("title")}});
        json progress={{"path",book.at("path")},{"position",book.at("position")},{"length",book.at("length")},{"opened",book.at("opened")},{"chapterIndex",book.at("chapterIndex")},{"editions",json::array()}};
        for(auto& edition:book.at("editions")){
            progress["editions"].push_back({{"sourceUrl",edition.at("sourceUrl")},{"bookUrl",edition.at("bookUrl")},{"chapterIndex",edition.at("chapterIndex")},{"position",edition.at("position")},{"visited",edition.at("visited")}});
            for(auto field:{"chapterIndex","position","visited"})edition.erase(field);
        }
        auto bookmarks=json{{"path",book.at("path")},{"items",book.at("bookmarks")}};
        for(auto field:{"position","length","opened","chapterIndex","bookmarks"})book.erase(field);
        // Commit all records before publishing a newly added book in the shelf index.
        bool a=save(folder/L"book.json","book",book,create),b=save(folder/L"progress.json","progress",progress,create),c=save(folder/L"bookmarks.json","bookmarks",bookmarks,create);booksSaved&=a&&b&&c;
    }
    if(booksSaved)save(L"shelf.json","shelf",shelf);
    if(!errors.empty()){std::string message;for(auto& error:errors){if(!message.empty())message+='\n';message+=error;}throw std::runtime_error(message);}
    if(initialize)writeComponent(directory/L"format.json","format",{{"schema",2}},true);
}
void initializeDirectory(const fs::path& root,const State& state){
    fs::create_directories(root);auto staging=root/(L"library-migrate-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    fs::create_directory(staging);saveDirectory(staging,state,true);
    if(!MoveFileExW(staging.c_str(),(root/L"library").c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot commit data migration");
}
std::set<std::wstring> bookUrls(const Book& book){std::set<std::wstring> urls;if(!book.bookUrl.empty())urls.insert(book.bookUrl);for(auto& edition:book.editions)if(!edition.bookUrl.empty())urls.insert(edition.bookUrl);return urls;}
void removeOwnedTree(const fs::path& parent,const fs::path& target){
    if(!fs::exists(target))return;
    auto base=fs::weakly_canonical(fs::absolute(parent)),resolved=fs::weakly_canonical(fs::absolute(target));
    if(resolved.parent_path()!=base||resolved==base)throw std::runtime_error("Cleanup path is outside the owned directory");
    fs::remove_all(target);
}
void finishDeletion(const fs::path& root,State& state,const fs::path& pending){
    auto record=readOne(pending,"deletion");auto& data=record.at("data");auto path=wide(data.at("path").get<std::string>());auto id=bookKey(path);auto directory=root/L"library";
    if(pending.filename()!=fs::u8path(id+".json"))throw std::runtime_error("Invalid deletion identity");
    if(unavailable(state,directory/L"shelf.json"))throw std::runtime_error("Shelf is unavailable for cleanup");
    auto present=std::find_if(state.books.begin(),state.books.end(),[&](const Book& book){return book.path==path;});
    if(present!=state.books.end()){
        if(!data.at("committed").get<bool>()){fs::remove(pending);return;}
        state.books.erase(present);if(state.lastBook==path)state.lastBook.clear();saveLibrary(root,state);
    }
    std::set<std::wstring> retained;for(auto& book:state.books){auto urls=bookUrls(book);retained.insert(urls.begin(),urls.end());}
    for(auto& item:data.at("urls")){auto url=wide(item.get<std::string>());if(retained.count(url))continue;auto hash=bookKey(url);auto first=hash.find_first_not_of('0');hash=first==std::string::npos?"0":hash.substr(first);removeOwnedTree(root/L"cache",root/L"cache"/fs::u8path(hash));}
    removeOwnedTree(directory/L"books",directory/L"books"/fs::u8path(id));
    auto article=fs::path(path);if(fs::exists(article)&&fs::weakly_canonical(article.parent_path())==fs::weakly_canonical(root/L"articles")){
        if(fs::weakly_canonical(article).parent_path()!=fs::weakly_canonical(root/L"articles"))throw std::runtime_error("Article cleanup is outside its directory");fs::remove(article);
    }
    // Do not let an older shelf backup resurrect a book whose files were deleted.
    for(auto name:{L"shelf.json",L"reading.json"}){
        auto file=directory/name;auto bytes=readBytes(file,32*1024*1024);readOne(file,name==std::wstring(L"shelf.json")?"shelf":"reading");
        for(auto suffix:{L".bak",L".bak.2"}){auto backup=file;backup+=suffix;durableReplace(backup,bytes);}
    }
    fs::remove(pending);
}
void finishPending(const fs::path& root,State& state,std::vector<std::wstring>& notices){
    auto folder=root/L"library"/L"deletions";if(!fs::exists(folder))return;std::vector<fs::path> records;
    for(auto& entry:fs::directory_iterator(folder))if(entry.is_regular_file()&&entry.path().extension()==L".json")records.push_back(entry.path());
    for(auto& record:records)try{finishDeletion(root,state,record);}catch(const std::exception&){notices.push_back(L"书籍清理未完成："+record.filename().wstring());}
}
}
void saveLibrary(const fs::path& root,const State& state){if(!fs::exists(root/L"library")){initializeDirectory(root,state);return;}saveDirectory(root/L"library",state,false);}
void removeLibraryBook(const fs::path& root,State& state,size_t index,std::vector<std::wstring>& notices){
    notices.clear();if(index>=state.books.size())throw std::runtime_error("Invalid book selection");auto removed=state.books[index];State remaining=state;remaining.books.erase(remaining.books.begin()+index);if(remaining.lastBook==removed.path)remaining.lastBook.clear();
    if(!fs::exists(root/L"library"))saveLibrary(root,state);
    auto pending=root/L"library"/L"deletions"/fs::u8path(bookKey(removed.path)+".json");json data={{"path",utf8(removed.path)},{"urls",json::array()},{"committed",false}};
    for(auto& url:bookUrls(removed))data["urls"].push_back(utf8(url));json record={{"version",2},{"kind","deletion"},{"data",data}};validate(record,"deletion");durableReplace(pending,record.dump(2));
    saveLibrary(root,remaining);state=std::move(remaining);
    try{record["data"]["committed"]=true;durableReplace(pending,record.dump(2));finishDeletion(root,state,pending);}
    catch(const std::exception& e){notices.push_back(L"书籍清理未完成："+wide(e.what()));}
}
State loadLibrary(const fs::path& root,std::vector<std::wstring>& notices){
    notices.clear();auto directory=root/L"library";
    if(!fs::exists(directory)){
        bool recovered=false;auto state=loadStateRecovering(root/L"state.json",recovered);initializeDirectory(root,state);
        if(recovered)notices.push_back(L"已从旧版备份恢复");return state;
    }
    State state;auto whole=emptyState();
    auto load=[&](const fs::path& relative,const std::string& kind,const json& fallback){auto path=directory/relative;
        try{bool recovered=false;auto value=readComponent(path,kind,recovered);if(recovered){writeComponent(path,kind,value.at("data"),false);notices.push_back(L"已恢复："+relative.wstring());}return value.at("data");}
        catch(const std::exception&){state.unavailableFiles.push_back(path);notices.push_back(L"无法读取："+relative.wstring()+L"（原文件已保留）");return fallback;}
    };
    load(L"format.json","format",json::object());
    auto defaults=stateToJson(State{});
    for(auto kind:{"settings","sources","replaceRules","feeds"})whole[kind]=load(fs::u8path(std::string(kind)+".json"),kind,defaults.at(kind));
    whole["lastBook"]=load(L"reading.json","reading",{{"lastBook",""}}).at("lastBook");
    auto shelf=load(L"shelf.json","shelf",json::array());
    for(auto& entry:shelf){
        auto folder=fs::path(L"books")/fs::u8path(entry.at("id").get<std::string>());json fallback={{"path",entry.at("path")},{"title",entry.at("title")}};
        auto book=load(folder/L"book.json","book",fallback);
        if(book.at("path")!=entry.at("path")){
            state.unavailableFiles.push_back(directory/folder/L"book.json");state.unavailableFiles.push_back(directory/folder/L"progress.json");state.unavailableFiles.push_back(directory/folder/L"bookmarks.json");
            notices.push_back(L"书籍资料不匹配："+wide(entry.at("title").get<std::string>()));book=fallback;
        }
        if(unavailable(state,directory/folder/L"book.json")){
            state.unavailableFiles.push_back(directory/folder/L"progress.json");state.unavailableFiles.push_back(directory/folder/L"bookmarks.json");whole["books"].push_back(book);continue;
        }
        auto progress=load(folder/L"progress.json","progress",{{"path",book.at("path")},{"position",0},{"length",0},{"opened",0},{"chapterIndex",0},{"editions",json::array()}});
        if(progress.at("path")!=book.at("path")){state.unavailableFiles.push_back(directory/folder/L"progress.json");notices.push_back(L"阅读记录不匹配："+wide(entry.at("title").get<std::string>()));}
        else{
            for(auto field:{"position","length","opened","chapterIndex"})book[field]=progress.at(field);
            if(book.contains("editions"))for(auto& edition:book["editions"])for(auto& saved:progress.at("editions"))if(edition.at("bookUrl")==saved.at("bookUrl")&&edition.at("sourceUrl")==saved.at("sourceUrl"))for(auto field:{"position","chapterIndex","visited"})edition[field]=saved.at(field);
        }
        auto bookmarks=load(folder/L"bookmarks.json","bookmarks",{{"path",book.at("path")},{"items",json::array()}});
        if(bookmarks.at("path")==book.at("path"))book["bookmarks"]=bookmarks.at("items");else{state.unavailableFiles.push_back(directory/folder/L"bookmarks.json");notices.push_back(L"书签不匹配："+wide(entry.at("title").get<std::string>()));}
        whole["books"].push_back(book);
    }
    auto loaded=stateFromJson(whole);loaded.unavailableFiles=std::move(state.unavailableFiles);finishPending(root,loaded,notices);return loaded;
}
}
