#include "core.h"
#include "json.hpp"
#include "serialization.h"
#include "online.h"
#include <shlobj.h>
#include <fstream>
#include <regex>
#include <chrono>
#include <stdexcept>
#include <algorithm>
#include <set>
using nlohmann::json;
namespace reader {
std::string utf8(const std::wstring& s) {
    if(s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}
static std::wstring convert(const std::string& s, UINT cp, DWORD flags = 0) {
    if(s.empty()) return {};
    int n = MultiByteToWideChar(cp, flags, s.data(), (int)s.size(), nullptr, 0);
    if(!n) throw std::runtime_error("Invalid text encoding");
    std::wstring out(n, L'\0');
    MultiByteToWideChar(cp, flags, s.data(), (int)s.size(), out.data(), n);
    return out;
}
std::wstring wide(const std::string& s) { return convert(s, CP_UTF8, MB_ERR_INVALID_CHARS); }
std::wstring decode(const std::string& input) {
    std::wstring text;
    auto u = [&](size_t i){return static_cast<unsigned char>(input[i]);};
    if(input.size() >= 2 && ((u(0)==0xff && u(1)==0xfe) || (u(0)==0xfe && u(1)==0xff))) {
        if(input.size()%2) throw std::runtime_error("Truncated UTF-16 file");
        bool le = u(0)==0xff;
        for(size_t i=2; i+1<input.size(); i+=2) text.push_back((wchar_t)(le ? u(i)|(u(i+1)<<8) : (u(i)<<8)|u(i+1)));
    } else {
        std::string s = input;
        if(s.size()>=3 && u(0)==0xef && u(1)==0xbb && u(2)==0xbf) s.erase(0,3);
        try { text = wide(s); } catch(...) { text = convert(s, 54936); }
    }
    // Rich Edit uses a single CR for each paragraph. Keep offsets identical to the control.
    std::wstring out; out.reserve(text.size());
    for(size_t i=0; i<text.size(); ++i) {
        wchar_t c=text[i];
        if(c==L'\r') { out+=L'\r'; if(i+1<text.size() && text[i+1]==L'\n') ++i; }
        else if(c==L'\n') out+=L'\r';
        else if(c!=L'\0') out+=c;
    }
    return out;
}
std::string readBytes(const fs::path& path, std::uintmax_t limit) {
    if(fs::file_size(path)>limit) throw std::runtime_error("File is too large");
    std::ifstream in(path, std::ios::binary);
    if(!in) throw std::runtime_error("Cannot open file");
    std::string s((std::istreambuf_iterator<char>(in)), {});
    if(in.bad()) throw std::runtime_error("Cannot read file");
    return s;
}
std::wstring loadText(const fs::path& path) { return decode(readBytes(path)); }
std::vector<Chapter> chapters(const std::wstring& text) {
    std::vector<Chapter> result;
    static const std::wregex rule(LR"(^[\s　]*(第[零〇一二三四五六七八九十百千万两0-9０-９]+[章节卷回部篇集].*|序章.*|楔子.*|前言|后记|尾声.*|番外.*|[Cc][Hh][Aa][Pp][Tt][Ee][Rr]\s+[0-9]+.*)[\s　]*$)");
    size_t start=0;
    while(start<text.size()) {
        size_t end=text.find(L'\r',start); if(end==std::wstring::npos) end=text.size();
        if(end-start<=80 && end>start) {
            std::wstring line=text.substr(start,end-start);
            if(std::regex_match(line,rule)) {
                auto first=line.find_first_not_of(L" \t　"); auto last=line.find_last_not_of(L" \t　");
                result.push_back({line.substr(first,last-first+1),(long)start});
            }
        }
        start=end+1;
    }
    if(result.empty()) result.push_back({L"正文",0});
    else if(result.front().position>0) result.insert(result.begin(),{L"开篇",0});
    return result;
}
std::vector<Source> parseSources(const std::string& input) {
    json j=json::parse(input);
    if(j.is_object()) j=json::array({j});
    if(!j.is_array()) throw std::runtime_error("Expected a book source object or array");
    std::vector<Source> sources;
    for(const auto& v:j) {
        if(!v.is_object() || !v.contains("bookSourceName") || !v.contains("bookSourceUrl"))
            throw std::runtime_error("Missing bookSourceName or bookSourceUrl");
        Source s{wide(v.at("bookSourceName").get<std::string>()),wide(v.at("bookSourceUrl").get<std::string>()),wide(v.value("bookSourceGroup",std::string{})),v.value("enabled",true)};
        if(s.name.empty() || s.url.empty()) throw std::runtime_error("Empty book source name or URL");
        s.rules=v.dump();
        sources.push_back(std::move(s));
    }
    return sources;
}
static const char* replaceBootstrap=R"JS(
function makeRegex(pattern,literal){
    let flags='g';if(literal)pattern=pattern.replace(/[.*+?^${}()|[\]\\]/g,'\\$&');
    else {pattern=pattern.replace(/\(\?([ims]+)\)/g,(_,f)=>{for(const c of f)if(!flags.includes(c))flags+=c;return ''});let expanded='',inside=false;const horizontal='\\t\\x20\\u00a0\\u1680\\u2000-\\u200a\\u202f\\u205f\\u3000';
        for(let i=0;i<pattern.length;++i){const c=pattern[i];if(c==='\\'&&i+1<pattern.length){const next=pattern[++i];if(next==='h')expanded+=inside?horizontal:'['+horizontal+']';else if(next==='H')expanded+=inside?'\\S\\n\\r\\v\\f\\u0085\\u2028\\u2029':'[^'+horizontal+']';else expanded+='\\'+next;}else {if(c==='[')inside=true;else if(c===']')inside=false;expanded+=c;}}pattern=expanded;}
    return new RegExp(pattern,flags);
}
)JS";
void validateReplaceRule(const ReplaceRule& r){
    if(r.name.empty()||r.pattern.empty())throw std::runtime_error("规则名称和匹配内容不能为空");
    if(r.regex)try{static thread_local std::set<std::wstring> validated;if(validated.count(r.pattern))return;Rules().javascript(std::string(replaceBootstrap)+"makeRegex("+json(utf8(r.pattern)).dump()+",false);true",{});if(validated.size()>4096)validated.clear();validated.insert(r.pattern);}catch(const std::exception& e){throw std::runtime_error("正则表达式无效："+utf8(r.name)+"\n"+e.what());}
}
std::vector<ReplaceRule> parseReplaceRules(const std::string& input){
    auto j=json::parse(input);if(j.is_object())j=json::array({j});if(!j.is_array())throw std::runtime_error("替换规则格式错误");
    std::vector<ReplaceRule> out;for(auto& v:j){ReplaceRule r;r.name=wide(v.value("name",std::string{}));r.pattern=wide(v.value("pattern",std::string{}));r.replacement=wide(v.value("replacement",std::string{}));r.scope=wide(v.value("scope",std::string{}));r.enabled=v.value("isEnabled",v.value("enabled",true));r.regex=v.value("isRegex",v.value("regex",true));r.scopeTitle=v.value("scopeTitle",true);r.scopeContent=v.value("scopeContent",true);r.metadata=v.dump();if(r.enabled)validateReplaceRule(r);else if(r.name.empty()||r.pattern.empty())throw std::runtime_error("规则名称和匹配内容不能为空");out.push_back(r);}return out;
}
std::string exportReplaceRules(const std::vector<ReplaceRule>& rules){
    json j=json::array();for(auto& r:rules){auto v=r.metadata.empty()?json::object():json::parse(r.metadata);v.update(json{{"name",utf8(r.name)},{"pattern",utf8(r.pattern)},{"replacement",utf8(r.replacement)},{"scope",utf8(r.scope)},{"isEnabled",r.enabled},{"isRegex",r.regex},{"scopeTitle",r.scopeTitle},{"scopeContent",r.scopeContent}});j.push_back(v);}return j.dump(2);
}
std::wstring applyReplaceRules(std::wstring text,const std::vector<ReplaceRule>& rules,const std::wstring& title,bool titleField){
    json selected=json::array();for(auto& r:rules){if(!r.enabled||!(titleField?r.scopeTitle:r.scopeContent))continue;
        if(!r.scope.empty()){bool match=false;size_t at=0;while(at<=r.scope.size()){auto end=r.scope.find(L';',at);if(end==std::wstring::npos)end=r.scope.size();if(r.scope.substr(at,end-at)==title)match=true;at=end+1;}if(!match)continue;}
        selected.push_back({{"pattern",utf8(r.pattern)},{"replacement",utf8(r.replacement)},{"regex",r.regex},{"name",utf8(r.name)}});
    }if(selected.empty())return text;
    std::string code=std::string(replaceBootstrap)+"const rules="+selected.dump()+R"JS(;
        for(const rule of rules){
            try{
                const re=makeRegex(rule.pattern,!rule.regex);
                if(rule.replacement.startsWith('@js:')){
                    const script=rule.replacement.slice(4);
                    const source=result;
                    result=source.replace(re,function(){
                        const args=Array.from(arguments);let result=args[0];
                        const code=script.replace(/(['"])\$(\d+)\1/g,(_,quote,n)=>JSON.stringify(String(args[Number(n)]??'')));
                        const evaluated=eval(code);return evaluated===undefined?String(result):String(evaluated);
                    });
                }else result=rule.regex?result.replace(re,rule.replacement):result.replace(re,()=>rule.replacement);
            }catch(e){throw new Error(rule.name+': '+e.message);}
        }result;
    )JS";
    std::replace(text.begin(),text.end(),L'\r',L'\n');return decode(Rules().javascript(code,utf8(text)));
}
fs::path dataDirectory() {
    wchar_t path[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_LOCAL_APPDATA,nullptr,SHGFP_TYPE_CURRENT,path)))
        throw std::runtime_error("Cannot locate application data directory");
    fs::path out=fs::path(path)/L"YueDuDesktop"; fs::create_directories(out); return out;
}
std::int64_t now(){return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();}
State loadState(const fs::path& path) {
    if(!fs::exists(path))return {};
    return stateFromJson(json::parse(readBytes(path,32*1024*1024)));
}
State stateFromJson(const json& j){
    State s;
    if(j.value("version",0)!=1) throw std::runtime_error("Unsupported data version");
    auto cfg=j.value("settings",json::object());
    s.settings.theme=std::clamp(cfg.value("theme",0),0,6);
    s.settings.fontSize=std::clamp(cfg.value("fontSize",20),8,72);
    s.settings.fontWeight=std::clamp(cfg.value("fontWeight",400),100,900);
    s.settings.readerTextColor=cfg.value("readerTextColor",(COLORREF)CLR_INVALID);
    auto bounds=[&](const char* name,WindowBounds& b){auto v=cfg.value(name,json::object());b.x=v.value("x",0);b.y=v.value("y",0);b.width=std::clamp(v.value("width",0),0,16000);b.height=std::clamp(v.value("height",0),0,16000);b.dpi=std::clamp(v.value("dpi",96),48,768);b.maximized=v.value("maximized",false);};
    bounds("mainBounds",s.settings.mainBounds);bounds("readerBounds",s.settings.readerBounds);
    s.settings.font=wide(cfg.value("font",std::string("Microsoft YaHei UI")));
    s.settings.lineSpacing=std::clamp(cfg.value("lineSpacing",140),100,240);
    s.settings.paragraphSpacing=std::clamp(cfg.value("paragraphSpacing",7),0,40);
    s.settings.horizontalMargin=std::clamp(cfg.value("horizontalMargin",48),12,160);
    s.settings.maxWidth=std::clamp(cfg.value("maxWidth",1000),420,1800);
    s.settings.hoverHide=cfg.value("hoverHide",false);
    s.settings.customBackground=cfg.value("customBackground",(COLORREF)RGB(242,233,214));
    s.settings.customText=cfg.value("customText",(COLORREF)RGB(67,54,39));
    if(cfg.contains("accentColors"))for(size_t i=0;i<7&&i<cfg["accentColors"].size();++i)s.settings.accentColors[i]=cfg["accentColors"][i].get<COLORREF>();
    if(j.contains("replaceRules"))s.replaceRules=parseReplaceRules(j["replaceRules"].dump());
    s.settings.webdavUrl=wide(cfg.value("webdavUrl",std::string{}));s.settings.webdavUser=wide(cfg.value("webdavUser",std::string{}));
    for(auto& value:j.value("feeds",json::array()))s.feeds.push_back(wide(value.get<std::string>()));
    s.lastBook=wide(j.value("lastBook",std::string{}));
    for(auto& v:j.at("books")) {
        Book b; b.path=wide(v.at("path").get<std::string>()); b.title=wide(v.at("title").get<std::string>());
        b.position=std::max(0L,v.value("position",0L)); b.length=std::max(0L,v.value("length",0L)); b.opened=v.value("opened",0LL);
        b.author=wide(v.value("author",std::string{}));
        for(auto& e:v.value("editions",json::array())){BookEdition edition;edition.name=wide(e.value("name",std::string{}));edition.sourceUrl=wide(e.value("sourceUrl",std::string{}));edition.bookUrl=wide(e.value("bookUrl",std::string{}));edition.tocUrl=wide(e.value("tocUrl",std::string{}));edition.rules=e.value("rules",std::string{});edition.chapterIndex=std::max(0,e.value("chapterIndex",0));edition.position=std::max(0L,e.value("position",0L));edition.visited=e.value("visited",false);for(auto& c:e.value("chapters",json::array()))edition.chapters.push_back({wide(c.at("title").get<std::string>()),wide(c.at("url").get<std::string>())});b.editions.push_back(std::move(edition));}
        b.sourceRule=v.value("sourceRule",std::string{});b.bookUrl=wide(v.value("bookUrl",std::string{}));b.chapterIndex=std::max(0,v.value("chapterIndex",0));
        for(auto& c:v.value("onlineChapters",json::array())) b.onlineChapters.push_back({wide(c.at("title").get<std::string>()),wide(c.at("url").get<std::string>())});
        if(!b.onlineChapters.empty())b.chapterIndex=std::min(b.chapterIndex,(int)b.onlineChapters.size()-1);
        for(auto& m:v.value("bookmarks",json::array())) b.bookmarks.push_back({wide(m.at("title").get<std::string>()),std::max(0L,m.at("position").get<long>()),m.value("chapterIndex",-1)});
        s.books.push_back(std::move(b));
    }
    for(auto& v:j.value("sources",json::array())) s.sources.push_back({wide(v.at("name").get<std::string>()),wide(v.at("url").get<std::string>()),wide(v.value("group",std::string{})),v.value("enabled",true),v.value("rules",std::string{})});
    return s;
}
State loadStateRecovering(const fs::path& path,bool& recovered){
    recovered=false;bool found=fs::exists(path);
    if(found)try{return loadState(path);}catch(const std::exception&){}
    for(auto suffix:{L".tmp",L".bak",L".bak.2"}){fs::path candidate=path;candidate+=suffix;if(!fs::exists(candidate))continue;found=true;
        try{auto state=loadState(candidate);recovered=true;return state;}catch(const std::exception&){}
    }
    if(found)throw std::runtime_error("Saved data is unreadable and no valid recovery copy exists");
    return {};
}
static void durableReplace(const fs::path& path,const std::string& bytes){
    fs::path temporary=path;temporary+=L".tmp";
    HANDLE file=CreateFileW(temporary.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);
    if(file==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot create data file");
    bool ok=true;size_t offset=0;
    while(offset<bytes.size()){DWORD written=0;DWORD count=(DWORD)std::min<size_t>(bytes.size()-offset,1024*1024);
        if(!WriteFile(file,bytes.data()+offset,count,&written,nullptr)||!written){ok=false;break;}offset+=written;
    }
    if(ok)ok=FlushFileBuffers(file)!=FALSE;CloseHandle(file);
    if(!ok)throw std::runtime_error("Cannot flush saved data to disk");
    if(!MoveFileExW(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot replace data file");
}
json stateToJson(const State& s){
    json j={{"version",1},{"lastBook",utf8(s.lastBook)},{"settings",{{"theme",s.settings.theme},{"fontSize",s.settings.fontSize},{"fontWeight",s.settings.fontWeight},{"readerTextColor",s.settings.readerTextColor},{"font",utf8(s.settings.font)},{"lineSpacing",s.settings.lineSpacing},{"paragraphSpacing",s.settings.paragraphSpacing},{"horizontalMargin",s.settings.horizontalMargin},{"maxWidth",s.settings.maxWidth},{"hoverHide",s.settings.hoverHide},{"customBackground",s.settings.customBackground},{"customText",s.settings.customText}}},{"books",json::array()},{"sources",json::array()}};
    auto bounds=[](const WindowBounds& b){return json{{"x",b.x},{"y",b.y},{"width",b.width},{"height",b.height},{"dpi",b.dpi},{"maximized",b.maximized}};};
    j["settings"]["mainBounds"]=bounds(s.settings.mainBounds);j["settings"]["readerBounds"]=bounds(s.settings.readerBounds);
    j["replaceRules"]=json::parse(exportReplaceRules(s.replaceRules));j["settings"]["accentColors"]=s.settings.accentColors;
    j["settings"]["webdavUrl"]=utf8(s.settings.webdavUrl);j["settings"]["webdavUser"]=utf8(s.settings.webdavUser);j["feeds"]=json::array();for(auto& url:s.feeds)j["feeds"].push_back(utf8(url));
    for(auto& b:s.books) {
        json v={{"path",utf8(b.path)},{"title",utf8(b.title)},{"position",b.position},{"length",b.length},{"opened",b.opened},{"bookmarks",json::array()},{"sourceRule",b.sourceRule},{"bookUrl",utf8(b.bookUrl)},{"chapterIndex",b.chapterIndex},{"onlineChapters",json::array()}};
        v["author"]=utf8(b.author);v["editions"]=json::array();for(auto& e:b.editions){json item={{"name",utf8(e.name)},{"sourceUrl",utf8(e.sourceUrl)},{"bookUrl",utf8(e.bookUrl)},{"tocUrl",utf8(e.tocUrl)},{"rules",e.rules},{"chapterIndex",e.chapterIndex},{"position",e.position},{"visited",e.visited},{"chapters",json::array()}};for(auto& c:e.chapters)item["chapters"].push_back({{"title",utf8(c.title)},{"url",utf8(c.url)}});v["editions"].push_back(item);}
        for(auto& c:b.onlineChapters)v["onlineChapters"].push_back({{"title",utf8(c.title)},{"url",utf8(c.url)}});
        for(auto& m:b.bookmarks) v["bookmarks"].push_back({{"title",utf8(m.title)},{"position",m.position},{"chapterIndex",m.chapterIndex}});
        j["books"].push_back(v);
    }
    for(auto& v:s.sources) j["sources"].push_back({{"name",utf8(v.name)},{"url",utf8(v.url)},{"group",utf8(v.group)},{"enabled",v.enabled},{"rules",v.rules}});
    return j;
}
void saveState(const fs::path& path,const State& s) {
    auto j=stateToJson(s);
    auto bytes=j.dump(2);if(bytes.size()>32*1024*1024)throw std::runtime_error("Saved data exceeds 32 MB");
    fs::path backup=path;backup+=L".bak";fs::path older=path;older+=L".bak.2";
    std::string previous;
    if(fs::exists(path)){
        previous=readBytes(path,32*1024*1024);
        if(previous==bytes&&fs::exists(backup)){bool same=false;try{same=readBytes(backup,32*1024*1024)==bytes;}catch(const std::exception&){}if(same)return;}
        loadState(path); // Never replace an unreadable primary with a new empty session.
    }
    if(fs::exists(backup)){
        bool valid=false;try{loadState(backup);valid=true;}catch(const std::exception&){}
        if(valid)durableReplace(older,readBytes(backup,32*1024*1024));
    }else if(!previous.empty())durableReplace(older,previous);
    durableReplace(backup,bytes); // Flush a recovery copy before publishing the new primary.
    durableReplace(path,bytes);
}
}
