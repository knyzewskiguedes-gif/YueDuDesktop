#include "core.h"
#include "online.h"
#include "prefetch.h"
#include "book_tasks.h"
#include <future>
#include "pdf.h"
#include "interaction.h"
#include "json.hpp"
#include "miniz.h"
#include <iostream>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
using namespace reader;using nlohmann::json;
static void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
static void writeFile(const fs::path& p,const std::string& text){std::ofstream out(p,std::ios::binary);out.write(text.data(),text.size());if(!out)throw std::runtime_error("fixture write failed");}
static void createEpub(const fs::path& path){
    mz_zip_archive zip{};require(mz_zip_writer_init_heap(&zip,0,0)!=0,"Create EPUB ZIP fixture");
    std::vector<std::pair<std::string,std::string>> entries={
        {"mimetype","application/epub+zip"},
        {"META-INF/container.xml",R"(<container xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/book.opf"/></rootfiles></container>)"},
        {"OEBPS/book.opf",R"(<package xmlns="http://www.idpf.org/2007/opf"><manifest><item id="one" href="text/one.xhtml"/><item id="two" href="text/two.xhtml"/></manifest><spine><itemref idref="one"/><itemref idref="two"/></spine></package>)"},
        {"OEBPS/text/one.xhtml",u8"<html><head><title>书籍标题</title><style>hidden</style></head><body><h1>第一章 开始</h1><p>中文 &amp; EPUB。</p><script>hidden</script></body></html>"},
        {"OEBPS/text/two.xhtml",u8"<html><body><h1>第二章 <span>结束</span></h1><p>第二段。</p></body></html>"}
    };
    for(auto& e:entries)require(mz_zip_writer_add_mem(&zip,e.first.c_str(),e.second.data(),e.second.size(),MZ_BEST_SPEED)!=0,"Add EPUB entry");
    void* bytes=nullptr;size_t size=0;require(mz_zip_writer_finalize_heap_archive(&zip,&bytes,&size)!=0,"Finalize EPUB fixture");writeFile(path,std::string((char*)bytes,size));mz_free(bytes);mz_zip_writer_end(&zip);
}
static void createPdf(const fs::path& path){
    std::string first="BT /F1 18 Tf 50 200 Td (First page) Tj ET",second="BT /F1 18 Tf 50 200 Td (Second page) Tj ET";
    std::vector<std::string> objects={"<< /Type /Catalog /Pages 2 0 R >>","<< /Type /Pages /Kids [3 0 R 5 0 R] /Count 2 >>","<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 300] /Resources << /Font << /F1 7 0 R >> >> /Contents 4 0 R >>","<< /Length "+std::to_string(first.size())+" >>\nstream\n"+first+"\nendstream","<< /Type /Page /Parent 2 0 R /MediaBox [0 0 300 400] /Resources << /Font << /F1 7 0 R >> >> /Contents 6 0 R >>","<< /Length "+std::to_string(second.size())+" >>\nstream\n"+second+"\nendstream","<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>"};
    std::string pdf="%PDF-1.4\n";std::vector<size_t> offsets{0};for(size_t i=0;i<objects.size();++i){offsets.push_back(pdf.size());pdf+=std::to_string(i+1)+" 0 obj\n"+objects[i]+"\nendobj\n";}
    size_t xref=pdf.size();std::ostringstream out;out<<"xref\n0 8\n0000000000 65535 f \n";for(size_t i=1;i<offsets.size();++i)out<<std::setfill('0')<<std::setw(10)<<offsets[i]<<" 00000 n \n";out<<"trailer\n<< /Size 8 /Root 1 0 R >>\nstartxref\n"<<xref<<"\n%%EOF\n";pdf+=out.str();writeFile(path,pdf);
}
static void testInteraction(){
    HoverState h;using A=HoverState::Action;
    require(h.tick(true,true,false,false)==A::None,"Hover: inside remains visible");
    require(h.tick(true,false,false,false)==A::Hide&&h.hidden,"Hover: first outside sample hides immediately");
    require(h.tick(true,true,false,false)==A::Show&&!h.hidden,"Hover: original rectangle restores immediately");
    require(h.tick(true,false,false,false)==A::Hide,"Hover: no grace after geometric restore");
    h.hidden=false;
    require(h.tick(true,false,true,false)==A::None&&!h.hidden,"Hover: modal suppresses hide");
    require(h.tick(true,false,false,true)==A::None&&!h.hidden,"Hover: minimized suppresses hide");
    h.hidden=true;require(h.tick(false,false,false,false)==A::Show&&!h.hidden,"Hover: disable restores hidden window");
    Settings s;s.theme=6;s.customBackground=RGB(10,20,30);s.customText=RGB(230,220,210);auto theme=resolveTheme(s);require(theme.bg==s.customBackground&&theme.ink==s.customText,"Custom theme colors");require(themes().size()==7,"Selectable theme presets");
}
static void testRules(){
    Rules r;std::string html=u8"<html><body><div class='books'><div class='book extra'><a href='/b/1'><b>春天</b></a><span class='author'>甲</span></div><div class='book'><a href='/b/2'>夏天</a><span>乙</span></div></div><script>hidden</script></body></html>";
    require(r.list(html,".book").size()==2,"CSS lists");
    require(r.value(html,".book:first-child a@text")==u8"春天","CSS first child and nested text");
    require(r.value(html,".book > a[href^='/b/1']@href")=="/b/1","CSS attributes and child combinator");
    require(r.list(html,"class.book.0").size()==1,"Legado legacy selector position");
    require(r.value(html,"@xpath://a/@href")=="/b/1\n/b/2","XPath attributes");
    require(r.value("<a>A &amp; B</a>","@xpath://a/text()")=="A & B","XPath text entities");
    require(r.value(html,"@xpath:string(//span[@class='author'])")==u8"甲","XPath scalar expressions");
    require(r.value("<p>A<b>B</b>C</p>","p@ownText")=="A C","Own-text extraction");
    require(r.value("<p><b>B</b></p>","p@html")=="<b>B</b>","Inner HTML extraction");
    require(r.value(html,".author")==u8"甲","Default scalar CSS extraction");
    require(r.value(html,".missing@text||.author@text")==u8"甲","Rule fallback");
    require(r.value(u8"正文广告末尾","text##广告.*##")==u8"正文","Unicode regex replacement");
    std::string j=R"({"data":{"books":[{"name":"One"},{"name":"Two"}]}})";
    auto nodes=r.list(j,"$.data.books");require(nodes.size()==2&&r.value(nodes[1],"$.name")=="Two","JSONPath array and field");
    require(r.value(j,"@js:JSON.parse(result).data.books[0].name")=="One","QuickJS JSON evaluation");
    require(r.value(html,"@js:java.getString('.author@text')")==u8"甲","QuickJS rule bridge");
    require(r.value("abc","@js:java.base64Decode(java.base64Encode(result))")=="abc","QuickJS Base64 bridge");
    require(r.value("<div><a>A</a></div><div><a>B</a><a>C</a></div>","tag.a.1@text")=="B","Legacy index applies across all parents");
    require(r.value("<a>A</a><a>B</a>","tag.a.-1@text")=="B","Legacy negative index");
    require(r.list("<li>A</li><li>B</li>","li!0").size()==1,"Legacy excluded index");
    require(r.value("<div class='one two'>A</div>","class.one two@text")=="A","Legacy multiple class names");
    require(r.javascript("java.encodeURI('测试','GBK')",{})=="%B2%E2%CA%D4","Java charset-aware URI encoder");
    bool bad=false;try{r.javascript("throw new Error('fixture error')",{});}catch(...){bad=true;}require(bad,"JavaScript error propagation");
    bad=false;try{r.javascript("while(true){}",{});}catch(...){bad=true;}require(bad,"JavaScript execution deadline");
    require(htmlText("<p>A&nbsp;&amp; B<br>C<p>D<script>ignored</script>")==L"A & B\rC\rD","Loose HTML, entities, block breaks and script exclusion");
    require(resolveUrl(L"https://example.org/dir/book",L"../chapter")==L"https://example.org/chapter","Relative URL resolution");
}
static void testDocuments(const fs::path& dir){
    auto epub=dir/L"中文.epub";createEpub(epub);auto doc=readEpub(epub);require(doc.chapters.size()==2&&doc.chapters[0].title==L"第一章 开始"&&doc.chapters[1].title==L"第二章 结束","EPUB spine order and headings");require(doc.text.find(L"中文 & EPUB。")!=std::wstring::npos&&doc.text.find(L"hidden")==std::wstring::npos,"EPUB entities and excluded scripts");require(doc.text.substr(doc.chapters[1].position,3)==L"第二章","EPUB character offsets");
    auto file=dir/L"原版面.pdf";createPdf(file);PdfDocument pdf;pdf.open(file);require(pdf.pages()==2,"PDF page count");require(pdf.text(0).find(L"First page")!=std::wstring::npos&&pdf.text(1).find(L"Second page")!=std::wstring::npos,"PDF Unicode text extraction");HBITMAP bitmap=pdf.render(1,600,500);require(bitmap!=nullptr,"PDF native rendering");BITMAP info{};GetObjectW(bitmap,sizeof(info),&info);require(info.bmWidth==375&&info.bmHeight==500,"PDF page fit dimensions");DeleteObject(bitmap);
    auto sampleDir=fs::current_path()/L"samples";if(fs::exists(sampleDir)){fs::copy_file(epub,sampleDir/L"示例书.epub",fs::copy_options::overwrite_existing);fs::copy_file(file,sampleDir/L"示例文档.pdf",fs::copy_options::overwrite_existing);}
}
static void testReplacements(){
    std::vector<ReplaceRule> rules={{L"广告",L"广告[^。]*。",L"",L"",true,true},{L"文字",L"测试",L"阅读",L"示例",true,false}};
    require(applyReplaceRules(L"测试。广告链接。正文。",rules,L"示例")==L"阅读。正文。","Ordered regex and literal replacement");
    require(applyReplaceRules(L"测试。广告链接。",rules,L"其他")==L"测试。","Book scope limits replacement");
    rules[0].enabled=false;require(applyReplaceRules(L"广告链接。",rules,L"其他")==L"广告链接。","Disabled rules do not change text");
    auto loaded=parseReplaceRules(exportReplaceRules(rules));require(loaded.size()==2&&!loaded[0].enabled&&!loaded[1].regex,"Rule import/export preserves flags");
    bool bad=false;try{parseReplaceRules(R"({"name":"bad","pattern":"["})");}catch(...){bad=true;}require(bad,"Invalid regex rejected before save");
    auto advanced=parseReplaceRules(R"json([{"name":"lookbehind","pattern":"(?i)(?<=a)b","replacement":"X","scopeTitle":false,"scopeContent":true},{"name":"script","pattern":"[Ａ-Ｚ]","replacement":"@js:result=String.fromCharCode(result.charCodeAt()-65248)","scopeTitle":true,"scopeContent":true}])json");
    require(applyReplaceRules(L"ab Ａ",advanced,L"x")==L"aX A","Lookbehind, inline flags and JavaScript replacement execute");require(applyReplaceRules(L"ab Ａ",advanced,L"x",true)==L"ab A","Title-only and content-only scopes stay separate");
    auto spaces=parseReplaceRules(R"json({"name":"horizontal","pattern":"[\\h]+","replacement":"_"})json");require(applyReplaceRules(L"a　 b",spaces,L"x")==L"a_b","Java horizontal whitespace works inside character classes");
    require(applyReplaceRules(L"x",{{L"literal",L"x",L"$&",L"",true,false}},L"x")==L"$&","Literal replacement does not expand regex captures");
    auto userFile=fs::current_path()/L"releases"/L"YueDu-0.8.0-Windows-x64"/L"exportReplaceRule.json";if(fs::exists(userFile)){auto original=json::parse(utf8(decode(readBytes(userFile))));auto imported=parseReplaceRules(original.dump());require(imported.size()==original.size(),"User's full Legado rule file imports without losing entries");auto exported=json::parse(exportReplaceRules(imported));for(size_t n=0;n<original.size();++n)for(auto& field:original[n].items())require(exported[n].at(field.key())==field.value(),"User rule metadata survives export");auto body=applyReplaceRules(L"ＡＢＣ，测试正文。\r这是另一段。",imported,L"示例");require(!body.empty(),"Imported enabled rules execute on real paragraph text");auto title=applyReplaceRules(L"第一章 测试标题",imported,L"示例",true);require(!title.empty(),"Imported title rules execute separately");std::cout<<"PASS: actual user rule file ("<<imported.size()<<" rules)\n";}
    Settings settings;settings.accentColors[0]=RGB(210,20,80);settings.accentColors[2]=RGB(30,100,240);require(resolveTheme(settings).accent==settings.accentColors[0],"White theme custom accent");settings.theme=2;require(resolveTheme(settings).accent==settings.accentColors[2],"Dark theme keeps independent custom accent");
}
static void testSearchRanking(){
    SearchHit similar,exact,another;similar.title=L"赛博英雄传外传";similar.url=L"similar";exact.title=L"赛博英雄传";exact.url=L"exact";exact.author=L"作者";another=exact;another.url=L"another";
    std::vector<SearchHit> list={similar,exact,another};rankSearchHits(list,L" 赛博英雄传 ");require(list[0].url==L"exact"&&list[1].url==L"another"&&list[2].url==L"similar","Exact title matches precede fuzzy results with stable source order");
    similar=exact;similar.author=L"另一作者";require(!sameBook(exact,similar),"Different known authors never merge editions");
    Book old,replacement;old.onlineChapters={{L"第一章",L"one"},{L"第二章",L"two"}};old.chapterIndex=1;replacement.onlineChapters={{L"序章",L"zero"},{L"第一章",L"one2"},{L"第二章",L"two2"}};require(matchedChapter(old,replacement)==2,"Source switching aligns chapter titles rather than raw indices");
}
static void testPersistence(const fs::path& dir){
    State s;s.replaceRules={{L"测试",L"广告",L"",L"",true,false}};s.settings.accentColors[0]=RGB(200,40,80);s.settings.theme=6;s.settings.lineSpacing=175;s.settings.paragraphSpacing=12;s.settings.horizontalMargin=68;s.settings.maxWidth=820;s.settings.hoverHide=true;s.settings.customBackground=RGB(22,33,44);s.feeds={L"https://example.org/rss"};
    auto source=parseSources(R"({"bookSourceName":"Test","bookSourceUrl":"https://example.org","ruleSearch":{"bookList":".book"},"customField":"preserved"})");s.sources=source;Book b;b.path=L"fixture.online";b.sourceRule=source[0].rules;b.bookUrl=L"https://example.org/book";b.onlineChapters={{L"第一章",L"https://example.org/1"},{L"第二章",L"https://example.org/2"}};b.chapterIndex=1;b.author=L"作者";rememberBookEdition(b);b.bookmarks={{L"第二章书签",5,1}};s.books={b};auto path=dir/L"state.json";saveState(path,s);auto loaded=loadState(path);
    require(loaded.books[0].author==L"作者"&&loaded.books[0].editions.size()==1&&loaded.books[0].editions[0].chapters.size()==2&&loaded.books[0].editions[0].chapterIndex==1,"Book editions and source progress survive restart");
    require(loaded.replaceRules.size()==1&&!loaded.replaceRules[0].regex&&loaded.settings.accentColors[0]==s.settings.accentColors[0],"Replacement rules and accents persist");
    require(loaded.settings.theme==6&&loaded.settings.lineSpacing==175&&loaded.settings.hoverHide&&loaded.settings.customBackground==s.settings.customBackground,"Appearance and hover persistence");require(loaded.sources[0].rules.find("customField")!=std::string::npos,"Complete source rules survive backup");require(loaded.books[0].chapterIndex==1&&loaded.books[0].bookmarks[0].chapterIndex==1&&loaded.feeds==s.feeds,"Online bookmarks and RSS persistence");
}
static void testNetwork(const std::wstring& base){
    json source={{"bookSourceName","Fixture"},{"bookSourceUrl",utf8(base)},{"searchUrl","/search?q={{key}}&page={{page}}"},{"ruleSearch",{{"bookList",".book"},{"name","a@text"},{"author",".author@text"},{"bookUrl","a@href"}}},{"ruleBookInfo",{{"tocUrl",".toc@href"}}},{"ruleToc",{{"chapterList",".chapters a"},{"chapterName","text"},{"chapterUrl","a@href"},{"nextTocUrl",".next@href"}}},{"ruleContent",{{"content",".content@text"},{"nextContentUrl",".next@href"}}}};
    // A fragment root must also be selectable by its tag, as Android book rules expect.
    auto s=parseSources(source.dump())[0];auto hits=searchSource(s,L"测试",1);require(hits.size()==1&&hits[0].title==L"测试书籍"&&hits[0].author==L"作者","HTTP HTML search pipeline");
    auto post=source;post["searchUrl"]=R"(/api/search,{"method":"post","body":"q={{key}}&page={{page+1}}","headers":{"X-Test":"yes"}})";post["header"]="@js:({'X-Source':'fixture'})";post["ruleSearch"]={{"bookList","$.items"},{"name","$.name"},{"author","$.author"},{"bookUrl","$.url"}};auto postHits=searchSource(parseSources(post.dump())[0],L"测试",1);require(postHits.size()==1&&postHits[0].title==L"JSON书籍","POST options, JS headers and URL templates, JSON search");
    auto imported=downloadSources(base+L"/sources");require(imported.size()==1&&searchSource(imported[0],L"测试",1).size()==1,"URL import preserves searchable source rules");
    auto gbk=source;gbk["searchUrl"]="/gbk,\n{\"method\":\"POST\",\"body\":\"q={{key}}\",\"charset\":\"gbk\"}";require(searchSource(parseSources(gbk.dump())[0],L"测试",1)[0].title==L"GBK测试","GBK keyword, newline request options and POST content type");
    gbk["searchUrl"]="/gbk,{'method':'POST','body':'q={{key}}','charset':'GBK'}";require(searchSource(parseSources(gbk.dump())[0],L"测试",1)[0].title==L"GBK测试","Legacy single-quoted request options");
    auto jsoup=source;jsoup["ruleSearch"]={{"bookList","@js:var rows=org.jsoup.Jsoup.parse(result).select('.book');var books=[];for(var i=0;i<rows.size();i++){var a=rows.get(i).selectFirst('a');books.push({name:a.text(),url:a.attr('href')});}books;"},{"name","name"},{"bookUrl","url"}};require(searchSource(parseSources(jsoup.dump())[0],L"测试",1)[0].title==L"测试书籍","Jsoup-style script results flow into JSON field rules");
    auto duplicate=source;duplicate["searchUrl"]="/search-duplicate";duplicate["ruleSearch"]["name"]="h4 a@text";duplicate["ruleToc"]["chapterUrl"]="href";auto duplicated=searchSource(parseSources(duplicate.dump())[0],L"测试",1);require(duplicated[0].url==base+L"/book","Multiple matching anchors never concatenate book URLs");require(loadOnlineBook(duplicated[0]).onlineChapters.size()==2,"Standalone href extracts TOC chapter links");
    auto book=loadOnlineBook(hits[0]);require(book.onlineChapters.size()==2&&book.onlineChapters[1].title==L"第二章","Book detail and paginated TOC");auto text=onlineChapter(book,0);require(text.find(L"第一段")!=std::wstring::npos&&text.find(L"第二段")!=std::wstring::npos,"Paginated chapter content");require(onlineChapter(book,0)==text,"Offline chapter cache");
    Book links=book;links.bookUrl=base+L"/chapter-links-book";links.onlineChapters={{L"第一章",base+L"/chapter-links"},{L"第二章",base+L"/chapter/2"}};auto linkRules=source;linkRules["ruleContent"]={{"content",".content@text"},{"nextContentUrl","text.下一章@href"}};links.sourceRule=linkRules.dump();auto currentOnly=onlineChapter(links,0);require(currentOnly.find(L"当前章")!=std::wstring::npos&&currentOnly.find(L"终章")==std::wstring::npos,"Chapter pagination never consumes a next-chapter URL from the TOC");
    Book warm;warm.title=L"预加载";warm.bookUrl=base+L"/prefetch-book";warm.sourceRule=source.dump();for(int i=0;i<4;++i)warm.onlineChapters.push_back({L"章"+std::to_wstring(i),base+L"/preload/"+std::to_wstring(i)});
    ChapterPrefetch prefetch;prefetch.schedule(warm,0);auto demand=std::async(std::launch::async,[&]{return onlineChapter(warm,1);});require(!demand.get().empty()&&prefetch.waitIdle(std::chrono::seconds(5)),"Prefetch and foreground reading complete independently");
    require(fs::exists(chapterCachePath(warm,1))&&fs::exists(chapterCachePath(warm,2)),"Next two chapters are cached before navigating");
    auto count=json::parse(httpRequest(base+L"/stats?path=/preload/1").body);require(count["count"]==1,"Prefetch and foreground demand share one network fetch");
    auto before=count["count"];onlineChapter(warm,1);require(json::parse(httpRequest(base+L"/stats?path=/preload/1").body)["count"]==before,"Cached chapter reading performs no extra HTTP request");
    prefetch.schedule(warm,2);require(prefetch.cancelAndWait()&&!fs::exists(chapterCachePath(warm,3)),"Stopping prefetch before deletion prevents stale cache publication");
    Book other=warm;other.bookUrl=base+L"/other-prefetch-book";for(int i=0;i<4;++i)other.onlineChapters[i].url=base+L"/preload-other/"+std::to_wstring(i);prefetch.schedule(other,0);require(prefetch.waitIdle(std::chrono::seconds(5))&&fs::exists(chapterCachePath(other,1)),"Changing books replaces the prefetch queue");
    Book broken=warm;broken.bookUrl=base+L"/failed-prefetch";broken.onlineChapters[1].url=base+L"/404";broken.onlineChapters.resize(2);prefetch.schedule(broken,0);require(prefetch.waitIdle(std::chrono::seconds(5))&&!fs::exists(chapterCachePath(broken,1)),"Failed prefetch is silent and leaves no fake cache file");prefetch.shutdown();
    {
        BookTasks jobs;BookTaskEvent done;Book exportBook=warm;exportBook.bookUrl=base+L"/bulk-export-"+std::to_wstring(GetCurrentProcessId());exportBook.onlineChapters={{L"第一章",base+L"/preload/export/0"},{L"第二章",base+L"/preload/export/1"}};exportBook.path=L"bulk-export";auto destination=fs::temp_directory_path()/(L"yuedu-export-"+std::to_wstring(GetCurrentProcessId())+L".txt");std::atomic_int completed{0};
        jobs.enqueue(exportBook,destination,{},[&](BookTaskEvent e){if(e.finished){done=e;++completed;}});require(jobs.waitIdle(std::chrono::seconds(8)),"Book export finishes independently");while(!completed.load())std::this_thread::yield();require(!done.failed&&loadText(destination).find(L"第二章")!=std::wstring::npos,"Export writes every online chapter as UTF-8");
        auto local=fs::temp_directory_path()/(L"yuedu-local-"+std::to_wstring(GetCurrentProcessId())+L".txt");Book localBook;localBook.path=destination.wstring();jobs.enqueue(localBook,local,{},{});require(jobs.waitIdle(std::chrono::seconds(5))&&readBytes(local)==readBytes(destination),"Local export preserves original bytes");
        writeFile(destination,"keep-existing");Book slow=exportBook;slow.bookUrl+=L"-cancel";slow.onlineChapters[0].url=base+L"/slow";jobs.enqueue(slow,destination,{},{});require(jobs.cancelAndWait()&&readBytes(destination)=="keep-existing","Cancelled export preserves an existing destination");Book brokenExport=exportBook;brokenExport.bookUrl+=L"-broken";brokenExport.onlineChapters[1].url=base+L"/404";completed=0;jobs.enqueue(brokenExport,destination,{},[&](BookTaskEvent e){if(e.finished){done=e;++completed;}});require(jobs.waitIdle(std::chrono::seconds(8)),"Failed export stops");while(!completed.load())std::this_thread::yield();require(done.failed&&readBytes(destination)=="keep-existing","Failed export never publishes a partial book");jobs.shutdown();fs::remove(destination);fs::remove(local);
    }
    auto rss=readFeed(base+L"/rss");require(rss.size()==1&&rss[0].title==L"订阅文章"&&htmlText(rss[0].html)==L"订阅正文","RSS parsing");auto atom=readFeed(base+L"/atom");require(atom.size()==1&&atom[0].url==base+L"/article","Atom alternate links");
    httpRequest(base+L"/backup",L"PUT","{\"version\":1}",{{L"Content-Type",L"application/json"}},nullptr,L"reader",L"password");auto restored=httpRequest(base+L"/backup",L"GET",{},{},nullptr,L"reader",L"password");require(restored.body=="{\"version\":1}","Authenticated WebDAV PUT / GET");
    bool bad=false;try{httpRequest(base+L"/404");}catch(...){bad=true;}require(bad,"HTTP error reporting");std::atomic_bool cancel{true};bad=false;try{httpRequest(base+L"/search",L"GET",{},{},&cancel);}catch(...){bad=true;}require(bad,"Request cancellation");
}
int main(int argc,char** argv){
    fs::path dir=fs::temp_directory_path()/(L"yuedu-features-"+std::to_wstring(GetCurrentProcessId()));
    try{fs::create_directories(dir);testInteraction();testSearchRanking();testReplacements();testRules();testDocuments(dir);testPersistence(dir);if(argc>1)testNetwork(wide(argv[1]));std::cout<<"PASS: themes, hover lifecycle, CSS/XPath/JSON/JavaScript, EPUB, PDF, persistence"<<(argc>1?", HTTP search/TOC/content, cache, RSS/Atom, WebDAV":"")<<"\n";return 0;}
    catch(const std::exception& e){std::cerr<<"FAIL: "<<e.what()<<"\n";return 1;}
}
