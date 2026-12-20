#pragma once
#include "core.h"
#include <atomic>
#include <map>
namespace reader {
struct HttpResponse { std::string body; std::wstring url; int status=0; };
HttpResponse httpRequest(const std::wstring& url,const std::wstring& method=L"GET",const std::string& body={},const std::map<std::wstring,std::wstring>& headers={},std::atomic_bool* cancel=nullptr,const std::wstring& user={},const std::wstring& password={});
std::wstring resolveUrl(const std::wstring& base,const std::wstring& relative);
std::string urlEncode(const std::string& value);
struct RuleContext { std::wstring baseUrl,key;int page=1;std::atomic_bool* cancel=nullptr;std::string sourceJson; };
class Rules {
    RuleContext context;
public:
    explicit Rules(RuleContext ctx={}):context(std::move(ctx)){}
    std::vector<std::string> list(const std::string& input,const std::string& rule) const;
    std::string value(const std::string& input,const std::string& rule) const;
    std::string javascript(const std::string& code,const std::string& input) const;
};
struct SearchHit { std::wstring title,author,url,tocUrl,intro;Source source; };
std::wstring titleKey(std::wstring title);
bool sameBook(const SearchHit& a,const SearchHit& b);
void rankSearchHits(std::vector<SearchHit>& hits,const std::wstring& key);
void addBookEdition(Book& book,const SearchHit& hit);
void rememberBookEdition(Book& book);
int matchedChapter(const Book& previous,const Book& replacement);
std::vector<SearchHit> searchSource(const Source& source,const std::wstring& key,int page,std::atomic_bool* cancel=nullptr,bool explore=false);
std::vector<Source> downloadSources(const std::wstring& url,std::atomic_bool* cancel=nullptr);
Book loadOnlineBook(const SearchHit& hit,std::atomic_bool* cancel=nullptr);
fs::path chapterCachePath(const Book& book,int index);
std::wstring onlineChapter(const Book& book,int index,std::atomic_bool* cancel=nullptr);
struct FeedArticle {std::wstring title,url;std::string html;};
std::vector<FeedArticle> readFeed(const std::wstring& url,std::atomic_bool* cancel=nullptr);
}
