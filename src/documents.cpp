#include "core.h"
#include "pugixml.hpp"
#include "miniz.h"
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
namespace reader {
namespace {
std::string lower(std::string s){for(char& c:s)c=(char)std::tolower((unsigned char)c);return s;}
std::string unescape(const std::string& s){
    std::string out;
    static const std::map<std::string,std::string> entities={{"amp","&"},{"lt","<"},{"gt",">"},{"quot","\""},{"apos","'"},{"nbsp"," "},{"ensp"," "},{"emsp","　"},{"mdash","—"},{"ndash","–"},{"hellip","…"},{"ldquo","“"},{"rdquo","”"},{"lsquo","‘"},{"rsquo","’"}};
    for(size_t i=0;i<s.size();++i){
        if(s[i]=='&'){auto end=s.find(';',i+1);if(end!=std::string::npos&&end-i<16){auto key=s.substr(i+1,end-i-1);auto it=entities.find(key);if(it!=entities.end()){out+=it->second;i=end;continue;}
            if(key.size()>1&&key[0]=='#'){try{unsigned long n=std::stoul(key.substr(key[1]=='x'||key[1]=='X'?2:1),nullptr,key[1]=='x'||key[1]=='X'?16:10);if(n>0&&n<=0x10ffff&&!(n>=0xd800&&n<=0xdfff)){std::wstring w;if(n>0xffff){n-=0x10000;w+=(wchar_t)(0xd800+(n>>10));w+=(wchar_t)(0xdc00+(n&1023));}else w+=(wchar_t)n;out+=utf8(w);i=end;continue;}}catch(...){}}
        }}out+=s[i];
    }return out;
}
bool block(const std::string& name){static const std::set<std::string> tags={"p","div","br","hr","li","section","article","header","footer","h1","h2","h3","h4","h5","h6","blockquote","tr","pre","dd","dt"};return tags.count(name)>0;}
void collectText(pugi::xml_node node,std::string& out){
    auto name=lower(node.name());if(name=="script"||name=="style"||name=="head"||name=="nav")return;
    if(node.type()==pugi::node_pcdata||node.type()==pugi::node_cdata){out+=node.value();return;}
    bool b=block(name);if(b&&!out.empty()&&out.back()!='\n')out+='\n';
    for(auto c:node.children())collectText(c,out);
    if(b&&!out.empty()&&out.back()!='\n')out+='\n';
}
std::wstring cleanText(const std::string& raw){
    auto input=decode(raw);std::wstring out;bool space=false;
    for(wchar_t c:input){if(c==L'\r'){while(!out.empty()&&out.back()==L' ')out.pop_back();if(!out.empty()&&out.back()!=L'\r')out+=L'\r';space=false;}
        else if(c==L'\t'||c==L' '||c==0xa0){space=!out.empty()&&out.back()!=L'\r';}
        else {if(space){out+=L' ';space=false;}out+=c;}}
    while(!out.empty()&&(out.back()==L'\r'||out.back()==L' '))out.pop_back();return out;
}
struct Zip {
    std::string bytes; mz_zip_archive archive{};size_t extracted=0;
    explicit Zip(const fs::path& path):bytes(readBytes(path,256*1024*1024)){
        if(!mz_zip_reader_init_mem(&archive,bytes.data(),bytes.size(),0))throw std::runtime_error("Invalid EPUB ZIP archive");
        if(mz_zip_reader_get_num_files(&archive)>20000){mz_zip_reader_end(&archive);throw std::runtime_error("EPUB has too many entries");}
    }
    ~Zip(){mz_zip_reader_end(&archive);}
    std::string get(const std::string& name){
        int i=mz_zip_reader_locate_file(&archive,name.c_str(),nullptr,0);mz_zip_archive_file_stat stat{};
        if(i<0||!mz_zip_reader_file_stat(&archive,i,&stat))throw std::runtime_error("EPUB entry missing: "+name);
        if(stat.m_uncomp_size>16*1024*1024||extracted+stat.m_uncomp_size>128*1024*1024)throw std::runtime_error("EPUB expanded content is too large");
        size_t size=0;void* data=mz_zip_reader_extract_to_heap(&archive,i,&size,0);if(!data)throw std::runtime_error("Cannot decompress EPUB entry: "+name);
        std::string value((char*)data,size);mz_free(data);extracted+=size;return value;
    }
};
std::string entryPath(const std::string& base,const std::string& href){
    std::string clean=href.substr(0,href.find_first_of("?#"));
    std::string decoded;for(size_t i=0;i<clean.size();++i){if(clean[i]=='%'&&i+2<clean.size()){char hex[3]{clean[i+1],clean[i+2],0};char* end=nullptr;long n=strtol(hex,&end,16);if(end==hex+2){decoded+=(char)n;i+=2;continue;}}decoded+=clean[i];}
    auto normalized=(fs::u8path(base).parent_path()/fs::u8path(decoded)).lexically_normal().generic_u8string();
    if(normalized.empty()||normalized[0]=='/'||normalized.rfind("..",0)==0||normalized.find(':')!=std::string::npos||normalized.find('\\')!=std::string::npos)throw std::runtime_error("Invalid EPUB internal path");
    return normalized;
}
}
std::string htmlXml(const std::string& html){
    pugi::xml_document doc;auto root=doc.append_child("document");std::vector<pugi::xml_node> stack{root};
    static const std::set<std::string> voids={"area","base","br","col","embed","hr","img","input","link","meta","param","source","track","wbr"};
    size_t at=0;
    auto whitespace=[](char c){return std::isspace((unsigned char)c)!=0;};
    while(at<html.size()){
        if(html.compare(at,4,"<!--")==0){auto end=html.find("-->",at+4);at=end==std::string::npos?html.size():end+3;continue;}
        if(html[at]!='<'){auto end=html.find('<',at);if(end==std::string::npos)end=html.size();auto value=unescape(html.substr(at,end-at));stack.back().append_child(pugi::node_pcdata).set_value(value.c_str());at=end;continue;}
        size_t cursor=at+1;bool closing=cursor<html.size()&&html[cursor]=='/';if(closing)++cursor;
        if(cursor>=html.size())break;
        if(html[cursor]=='!'||html[cursor]=='?'){auto end=html.find('>',cursor);at=end==std::string::npos?html.size():end+1;continue;}
        size_t start=cursor;while(cursor<html.size()&&(std::isalnum((unsigned char)html[cursor])||html[cursor]=='-'||html[cursor]==':'||html[cursor]=='_'))++cursor;
        if(cursor==start){stack.back().append_child(pugi::node_pcdata).set_value("<");++at;continue;}
        std::string name=lower(html.substr(start,cursor-start));
        if(closing){auto end=html.find('>',cursor);at=end==std::string::npos?html.size():end+1;for(size_t i=stack.size();i>1;--i)if(name==stack[i-1].name()){stack.resize(i-1);break;}continue;}
        if(stack.size()>1&&((name=="li"&&std::string(stack.back().name())=="li")||(block(name)&&std::string(stack.back().name())=="p")))stack.pop_back();
        auto node=stack.back().append_child(name.c_str());bool selfClosing=false;
        while(cursor<html.size()){
            while(cursor<html.size()&&whitespace(html[cursor]))++cursor;
            if(cursor>=html.size())break;
            if(html[cursor]=='>'){++cursor;break;}
            if(html[cursor]=='/'&&cursor+1<html.size()&&html[cursor+1]=='>'){cursor+=2;selfClosing=true;break;}
            size_t begin=cursor;while(cursor<html.size()&&!whitespace(html[cursor])&&html[cursor]!='='&&html[cursor]!='>'&&html[cursor]!='/')++cursor;
            if(cursor==begin){++cursor;continue;}
            auto attr=lower(html.substr(begin,cursor-begin));while(cursor<html.size()&&whitespace(html[cursor]))++cursor;std::string value;
            if(cursor<html.size()&&html[cursor]=='='){++cursor;while(cursor<html.size()&&whitespace(html[cursor]))++cursor;if(cursor<html.size()&&(html[cursor]=='\''||html[cursor]=='"')){char q=html[cursor++];begin=cursor;while(cursor<html.size()&&html[cursor]!=q)++cursor;value=html.substr(begin,cursor-begin);if(cursor<html.size())++cursor;}else{begin=cursor;while(cursor<html.size()&&!whitespace(html[cursor])&&html[cursor]!='>')++cursor;value=html.substr(begin,cursor-begin);}}
            if(!attr.empty())node.append_attribute(attr.c_str()).set_value(unescape(value).c_str());
        }
        at=cursor;
        if((name=="script"||name=="style")&&!selfClosing){auto rest=lower(html.substr(at));auto end=rest.find("</"+name);if(end!=std::string::npos){node.append_child(pugi::node_pcdata).set_value(html.substr(at,end).c_str());auto close=html.find('>',at+end);at=close==std::string::npos?html.size():close+1;}else at=html.size();continue;}
        if(!selfClosing&&!voids.count(name)){if(stack.size()>256)throw std::runtime_error("HTML nesting exceeds limit");stack.push_back(node);}
    }
    std::ostringstream out;doc.save(out,"",pugi::format_raw|pugi::format_no_declaration);return out.str();
}
std::wstring htmlText(const std::string& html){
    pugi::xml_document doc;auto xml=htmlXml(html);if(!doc.load_buffer(xml.data(),xml.size()))throw std::runtime_error("Invalid HTML");
    std::string out;collectText(doc,out);return cleanText(out);
}
Document readEpub(const fs::path& path){
    Zip zip(path);auto container=zip.get("META-INF/container.xml");pugi::xml_document c;
    if(!c.load_buffer(container.data(),container.size()))throw std::runtime_error("Invalid EPUB container");
    auto rootfile=c.select_node("//*[local-name()='rootfile']");std::string opf=rootfile.node().attribute("full-path").value();if(opf.empty())throw std::runtime_error("EPUB package path missing");
    opf=entryPath("root",opf);auto package=zip.get(opf);pugi::xml_document p;if(!p.load_buffer(package.data(),package.size()))throw std::runtime_error("Invalid EPUB package");
    std::map<std::string,std::string> manifest;
    for(auto i:p.select_nodes("//*[local-name()='manifest']/*[local-name()='item']"))manifest[i.node().attribute("id").value()]=i.node().attribute("href").value();
    Document out;size_t count=0;
    for(auto i:p.select_nodes("//*[local-name()='spine']/*[local-name()='itemref']")){
        if(i.node().attribute("linear").as_string()==std::string("no"))continue;
        if(++count>2000)throw std::runtime_error("EPUB has too many spine items");
        auto it=manifest.find(i.node().attribute("idref").value());if(it==manifest.end())throw std::runtime_error("EPUB spine references missing item");
        auto html=zip.get(entryPath(opf,it->second));auto body=htmlText(html);if(body.empty())continue;
        pugi::xml_document section;auto xml=htmlXml(html);section.load_buffer(xml.data(),xml.size());std::wstring title;
        auto heading=section.select_node("//h1|//h2|//h3");if(!heading)heading=section.select_node("//title");if(heading){std::ostringstream headingHtml;heading.node().print(headingHtml,"",pugi::format_raw);title=htmlText(headingHtml.str());}
        if(title.empty()){auto end=body.find(L'\r');title=body.substr(0,std::min<size_t>(60,end==std::wstring::npos?body.size():end));}
        out.chapters.push_back({title,(long)out.text.size()});out.text+=body+L"\r\r";
        if(out.text.size()>32*1024*1024)throw std::runtime_error("EPUB text exceeds limit");
    }
    if(out.text.empty())throw std::runtime_error("EPUB has no readable text; DRM or image-only books are unsupported");
    return out;
}
Document loadDocument(const fs::path& path){
    auto ext=path.extension().wstring();for(auto& c:ext)c=(wchar_t)towlower(c);
    if(ext==L".epub")return readEpub(path);
    Document d;if(ext==L".html"||ext==L".htm")d.text=htmlText(utf8(loadText(path)));else d.text=loadText(path);d.chapters=chapters(d.text);return d;
}
}
