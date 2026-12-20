#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include <filesystem>
#include <cstdint>

namespace reader {
namespace fs = std::filesystem;
struct Chapter { std::wstring title; long position = 0; };
struct Bookmark { std::wstring title; long position = 0; int chapterIndex = -1; };
struct OnlineChapter { std::wstring title, url; };
struct BookEdition {
    std::wstring name,sourceUrl,bookUrl,tocUrl;
    std::string rules;
    std::vector<OnlineChapter> chapters;
    int chapterIndex=0;long position=0;bool visited=false;
};
struct Book {
    std::wstring path, title;
    long position = 0, length = 0;
    std::int64_t opened = 0;
    std::vector<Bookmark> bookmarks;
    std::string sourceRule;
    std::wstring bookUrl;
    std::vector<OnlineChapter> onlineChapters;
    int chapterIndex = 0;
    std::wstring author;
    std::vector<BookEdition> editions;
};
struct Source { std::wstring name, url, group; bool enabled = true; std::string rules; };
struct ReplaceRule {std::wstring name,pattern,replacement,scope;bool enabled=true,regex=true;bool scopeTitle=true,scopeContent=true;std::string metadata;};
struct WindowBounds {int x=0,y=0,width=0,height=0,dpi=96;bool maximized=false;};
struct Settings {
    int theme = 0, fontSize = 20;
    std::wstring font = L"Microsoft YaHei UI";
    int fontWeight = 400;
    COLORREF readerTextColor=CLR_INVALID;
    WindowBounds mainBounds,readerBounds;
    int lineSpacing = 140, paragraphSpacing = 7, horizontalMargin = 48, maxWidth = 1000;
    bool hoverHide = false;
    COLORREF customBackground = RGB(242,233,214), customText = RGB(67,54,39);
    std::vector<COLORREF> accentColors=std::vector<COLORREF>(7,CLR_INVALID);
    std::wstring webdavUrl, webdavUser;
};
struct ThemePreset { std::wstring name; COLORREF bg, panel, ink, muted, line, accent, selected; };
const std::vector<ThemePreset>& themes();
ThemePreset resolveTheme(const Settings& settings);
struct Document { std::wstring text; std::vector<Chapter> chapters; };
Document loadDocument(const fs::path& path);
Document readEpub(const fs::path& path);
std::wstring htmlText(const std::string& html);
std::string htmlXml(const std::string& html);
std::string readBytes(const fs::path& path, std::uintmax_t limit = 64*1024*1024);
struct State { std::vector<Book> books; std::vector<Source> sources; Settings settings; std::wstring lastBook; std::vector<std::wstring> feeds; std::vector<ReplaceRule> replaceRules; std::vector<fs::path> unavailableFiles; };
std::vector<ReplaceRule> parseReplaceRules(const std::string& input);
std::string exportReplaceRules(const std::vector<ReplaceRule>& rules);
void validateReplaceRule(const ReplaceRule& rule);
std::wstring applyReplaceRules(std::wstring text,const std::vector<ReplaceRule>& rules,const std::wstring& title,bool titleField=false);
std::string utf8(const std::wstring& text);
std::wstring wide(const std::string& text);
std::wstring decode(const std::string& bytes);
std::wstring loadText(const fs::path& path);
std::vector<Chapter> chapters(const std::wstring& text);
std::vector<Source> parseSources(const std::string& jsonText);
fs::path dataDirectory();
State loadState(const fs::path& path);
State loadStateRecovering(const fs::path& path, bool& recovered);
State loadLibrary(const fs::path& directory, std::vector<std::wstring>& notices);
void saveLibrary(const fs::path& directory, const State& state);
void removeLibraryBook(const fs::path& directory, State& state, size_t index, std::vector<std::wstring>& notices);
void saveState(const fs::path& path, const State& state);
std::int64_t now();
}
