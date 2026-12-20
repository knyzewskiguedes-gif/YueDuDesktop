#include "online.h"
#include "json.hpp"
#include "pugixml.hpp"
#include "quickjs.h"
#include <winhttp.h>
#include <shlwapi.h>
#include <wincrypt.h>
#include <algorithm>
#include <chrono>
#include <regex>
#include <sstream>
#include <fstream>
#include <set>
#include <stdexcept>
#include <cctype>
#include <cwctype>
#include <memory>
#include <mutex>
using nlohmann::json;
namespace reader {
namespace {
struct Internet {HINTERNET h{};Internet()=default;explicit Internet(HINTERNET v):h(v){}~Internet(){if(h)WinHttpCloseHandle(h);}operator HINTERNET()const{return h;}};
void checkCancel(std::atomic_bool* c){if(c&&c->load())throw std::runtime_error("Operation cancelled");}
std::string trim(std::string s){auto first=s.find_first_not_of(" \t\r\n");if(first==std::string::npos)return {};auto last=s.find_last_not_of(" \t\r\n");return s.substr(first,last-first+1);}
std::vector<std::string> split(const std::string& s,const std::string& delim){
    std::vector<std::string> out;size_t start=0;int level=0;char quote=0;
    for(size_t i=0;i<s.size();++i){char c=s[i];if(quote){if(c=='\\')++i;else if(c==quote)quote=0;continue;}if(c=='"'||c=='\''){quote=c;continue;}if(c=='['||c=='('||c=='{')++level;else if(c==']'||c==')'||c=='}')--level;
        if(level==0&&s.compare(i,delim.size(),delim)==0){out.push_back(trim(s.substr(start,i-start)));start=i+delim.size();i+=delim.size()-1;}}
    out.push_back(trim(s.substr(start)));return out;
}
std::string serialize(pugi::xml_node node){std::ostringstream out;node.print(out,"",pugi::format_raw);return out.str();}
std::string literal(const std::string& value){
    if(value.find('\'')==std::string::npos)return "'"+value+"'";
    if(value.find('"')==std::string::npos)return "\""+value+"\"";
    throw std::runtime_error("CSS attribute contains unsupported mixed quotes");
}
std::string cssPart(std::string part){
    std::string position;
    for(auto prefix:{std::string("class."),std::string("id."),std::string("tag.")})if(part.rfind(prefix,0)==0){
        auto name=part.substr(prefix.size());auto dot=name.find_last_of('.');if(dot!=std::string::npos&&dot+1<name.size()&&std::all_of(name.begin()+dot+1,name.end(),[](char c){return std::isdigit((unsigned char)c)!=0;})){position="["+std::to_string(std::stoi(name.substr(dot+1))+1)+"]";name=name.substr(0,dot);}
        if(prefix=="class.")for(auto& c:name)if(c==' ')c='.';part=(prefix=="class."?".":prefix=="id."?"#":"")+name;break;
    }
    size_t at=0;while(at<part.size()&&(std::isalnum((unsigned char)part[at])||part[at]=='*'||part[at]=='_'||part[at]=='-'))++at;
    std::string xpath=at?part.substr(0,at):"*";
    while(at<part.size()){
        char kind=part[at++];
        if(kind=='.'||kind=='#'){size_t start=at;while(at<part.size()&&(std::isalnum((unsigned char)part[at])||part[at]=='_'||part[at]=='-'||(unsigned char)part[at]>=128))++at;if(start==at)throw std::runtime_error("Invalid CSS selector");auto name=part.substr(start,at-start);xpath+=kind=='#'?"[@id="+literal(name)+"]":"[contains(concat(' ',normalize-space(@class),' '),"+literal(" "+name+" ")+")]";}
        else if(kind=='['){size_t end=part.find(']',at);if(end==std::string::npos)throw std::runtime_error("Unclosed CSS attribute");auto attr=trim(part.substr(at,end-at));at=end+1;std::smatch m;static const std::regex re(R"(^([\w:-]+)\s*([*^$|~]?=)\s*['"]?(.*?)['"]?$)");
            if(std::regex_match(attr,m,re)){auto key=m[1].str(),op=m[2].str(),val=m[3].str();if(op=="=")xpath+="[@"+key+"="+literal(val)+"]";else if(op=="*=")xpath+="[contains(@"+key+","+literal(val)+")]";else if(op=="^=")xpath+="[starts-with(@"+key+","+literal(val)+")]";else if(op=="~=")xpath+="[contains(concat(' ',@"+key+",' '),"+literal(" "+val+" ")+")]";else if(op=="$=")xpath+="[substring(@"+key+",string-length(@"+key+")-"+std::to_string(val.size()-1)+")="+literal(val)+"]";else throw std::runtime_error("Unsupported CSS attribute operator");}
            else {if(attr.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_:-")!=std::string::npos)throw std::runtime_error("Unsupported CSS attribute");xpath+="[@"+attr+"]";}}
        else if(kind==':'){size_t start=at;while(at<part.size()&&(std::isalpha((unsigned char)part[at])||part[at]=='-'))++at;auto name=part.substr(start,at-start);std::string arg;if(at<part.size()&&part[at]=='('){auto end=part.find(')',++at);if(end==std::string::npos)throw std::runtime_error("Unclosed CSS pseudo selector");arg=trim(part.substr(at,end-at));at=end+1;}
            if(name=="first-child")xpath+="[not(preceding-sibling::*)]";else if(name=="last-child")xpath+="[not(following-sibling::*)]";else if(name=="first-of-type")xpath+="[1]";else if(name=="last-of-type")xpath+="[last()]";
            else if(name=="nth-child"||name=="nth-of-type"||name=="eq"){if(arg.empty()||!std::all_of(arg.begin(),arg.end(),[](char c){return std::isdigit((unsigned char)c)!=0;}))throw std::runtime_error("Only numeric CSS positions are supported");int n=std::stoi(arg);if(name=="eq")++n;xpath+=name=="nth-child"?"[count(preceding-sibling::*)="+std::to_string(n-1)+"]":"["+std::to_string(n)+"]";}
            else if(name=="contains"){if(arg.size()>=2&&(arg.front()=='\''||arg.front()=='"'))arg=arg.substr(1,arg.size()-2);xpath+="[contains(string(.),"+literal(arg)+")]";}
            else throw std::runtime_error("Unsupported CSS pseudo selector: "+name);
        }else throw std::runtime_error("Unsupported CSS syntax: "+part);
    }return xpath+position;
}
std::string cssXPath(const std::string& css){
    auto groups=split(css,",");std::string result;
    for(auto& group:groups){std::string xpath=".//",token;int bracket=0;char quote=0;bool child=false;
        auto flush=[&]{if(token.empty())return;if(xpath!=".//")xpath+=child?"/":"//";xpath+=cssPart(token);token.clear();child=false;};
        for(size_t i=0;i<group.size();++i){char c=group[i];if(quote){token+=c;if(c==quote&&(i==0||group[i-1]!='\\'))quote=0;continue;}if(c=='\''||c=='"'){quote=c;token+=c;continue;}if(c=='['||c=='(')++bracket;else if(c==']'||c==')')--bracket;
            if(bracket==0&&(c=='>'||std::isspace((unsigned char)c))){flush();if(c=='>')child=true;continue;}if(bracket==0&&(c=='+'||c=='~'))throw std::runtime_error("CSS sibling combinators are not yet supported");token+=c;}
        flush();if(xpath==".//")throw std::runtime_error("Empty CSS selector");if(!result.empty())result+='|';result+=xpath;
    }return result;
}
void recursiveKey(const json& j,const std::string& key,std::vector<json>& out){if(j.is_object()){auto it=j.find(key);if(it!=j.end())out.push_back(*it);for(auto& v:j.items())recursiveKey(v.value(),key,out);}else if(j.is_array())for(auto& v:j)recursiveKey(v,key,out);}
std::vector<json> jsonPath(const std::string& input,std::string path){
    std::vector<json> nodes{json::parse(input)};size_t at=0;if(!path.empty()&&path[0]=='$')++at;
    while(at<path.size()){
        if(path[at]=='.'){++at;if(at<path.size()&&path[at]=='.'){++at;size_t start=at;while(at<path.size()&&path[at]!='.'&&path[at]!='[')++at;std::vector<json> next;for(auto& n:nodes)recursiveKey(n,path.substr(start,at-start),next);nodes=std::move(next);continue;}}
        std::vector<json> next;
        if(at<path.size()&&path[at]=='['){auto end=path.find(']',at);if(end==std::string::npos)throw std::runtime_error("Unclosed JSONPath index");auto index=trim(path.substr(at+1,end-at-1));at=end+1;
            if(index=="*"){for(auto& n:nodes)if(n.is_array()||n.is_object())for(auto& v:n)next.push_back(v);}
            else if(index.size()>=2&&(index.front()=='\''||index.front()=='"')){auto key=index.substr(1,index.size()-2);for(auto& n:nodes)if(n.is_object()&&n.contains(key))next.push_back(n[key]);}
            else if(!index.empty()&&std::all_of(index.begin(),index.end(),[](char c){return std::isdigit((unsigned char)c)||c=='-';})){int i=std::stoi(index);for(auto& n:nodes)if(n.is_array()){int resolved=i<0?(int)n.size()+i:i;if(resolved>=0&&resolved<(int)n.size())next.push_back(n[resolved]);}}
            else throw std::runtime_error("Unsupported JSONPath filter: "+index);
        }else{size_t start=at;while(at<path.size()&&path[at]!='.'&&path[at]!='[')++at;auto key=path.substr(start,at-start);if(key.empty())throw std::runtime_error("Invalid JSONPath");for(auto& n:nodes)if(n.is_object()&&n.contains(key))next.push_back(n[key]);}
        nodes=std::move(next);
    }
    return nodes;
}
std::string jsonString(const json& j){if(j.is_string())return j.get<std::string>();if(j.is_null())return {};return j.dump();}
struct JsData { const Rules* rules;RuleContext context;std::string input;std::chrono::steady_clock::time_point deadline;int requests=0; };
int interrupt(JSContext*,void* opaque){auto d=(JsData*)opaque;return (d->context.cancel&&d->context.cancel->load())||std::chrono::steady_clock::now()>d->deadline;}
std::string jsString(JSContext* ctx,JSValueConst value){const char* p=JS_ToCString(ctx,value);if(!p)throw std::runtime_error("Cannot convert JavaScript value");std::string s=p;JS_FreeCString(ctx,p);return s;}
UINT codePage(std::string charset);
std::string encodeCharset(const std::wstring& s,UINT cp);
JSValue javaCall(JSContext* ctx,JSValueConst,int argc,JSValueConst* argv,int method){
    auto d=(JsData*)JS_GetContextOpaque(ctx);
    try{
        auto arg=argc?jsString(ctx,argv[0]):std::string{};
        if(method==0){if(++d->requests>8)throw std::runtime_error("JavaScript request limit reached");auto res=httpRequest(resolveUrl(d->context.baseUrl,wide(arg)),L"GET",{},{},d->context.cancel);auto body=utf8(decode(res.body));return JS_NewStringLen(ctx,body.data(),body.size());}
        if(method==1){auto value=d->rules->value(d->input,arg);return JS_NewStringLen(ctx,value.data(),value.size());}
        if(method==2){auto values=d->rules->list(d->input,arg);JSValue array=JS_NewArray(ctx);for(uint32_t i=0;i<values.size();++i)JS_SetPropertyUint32(ctx,array,i,JS_NewStringLen(ctx,values[i].data(),values[i].size()));return array;}
        if(method==3){DWORD n=0;if(!CryptStringToBinaryA(arg.c_str(),(DWORD)arg.size(),CRYPT_STRING_BASE64,nullptr,&n,nullptr,nullptr))throw std::runtime_error("Invalid Base64");std::string out(n,'\0');CryptStringToBinaryA(arg.c_str(),(DWORD)arg.size(),CRYPT_STRING_BASE64,(BYTE*)out.data(),&n,nullptr,nullptr);return JS_NewStringLen(ctx,out.data(),n);}
        if(method==4){DWORD n=0;CryptBinaryToStringA((const BYTE*)arg.data(),(DWORD)arg.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,nullptr,&n);std::string out(n,'\0');CryptBinaryToStringA((const BYTE*)arg.data(),(DWORD)arg.size(),CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,out.data(),&n);if(!out.empty()&&out.back()=='\0')out.pop_back();return JS_NewStringLen(ctx,out.data(),out.size());}
        if(method==6){auto charset=argc>1?jsString(ctx,argv[1]):"UTF-8";auto value=urlEncode(encodeCharset(wide(arg),codePage(charset)));return JS_NewStringLen(ctx,value.data(),value.size());}
        if(method==7||method==8){auto selector=argc>1?jsString(ctx,argv[1]):std::string{};if(method==7){auto values=d->rules->list(arg,selector);JSValue array=JS_NewArray(ctx);for(uint32_t i=0;i<values.size();++i)JS_SetPropertyUint32(ctx,array,i,JS_NewStringLen(ctx,values[i].data(),values[i].size()));return array;}auto value=d->rules->value(arg,selector);return JS_NewStringLen(ctx,value.data(),value.size());}
        return JS_UNDEFINED;
    }catch(const std::exception& e){return JS_ThrowInternalError(ctx,"%s",e.what());}
}
json requestObject(const std::string& text){
    try{return json::parse(text);}catch(const json::parse_error&){return json::parse(Rules().javascript("("+text+")",{}));}
}
std::map<std::wstring,std::wstring> sourceHeaders(const json& j){
    std::map<std::wstring,std::wstring> out;json h=j.value("header",json{});if(h.is_null())return out;if(h.is_string()){auto s=trim(h.get<std::string>());if(s.empty())return out;if(s.rfind("@js:",0)==0)s=Rules({wide(j.value("bookSourceUrl",std::string{})),{},1,nullptr,j.dump()}).javascript(s.substr(4),{});h=requestObject(s);}if(!h.is_object())throw std::runtime_error("Source header must be an object");for(auto& it:h.items())out[wide(it.key())]=wide(it.value().get<std::string>());return out;
}
size_t requestOptions(const std::string& s){for(size_t i=0;i<s.size();++i)if(s[i]==','){size_t p=i+1;while(p<s.size()&&std::isspace((unsigned char)s[p]))++p;if(p<s.size()&&s[p]=='{')return i;}return std::string::npos;}
UINT codePage(std::string charset){for(auto& c:charset)c=(char)std::toupper((unsigned char)c);if(charset.empty()||charset=="UTF-8"||charset=="UTF8")return CP_UTF8;if(charset=="GBK"||charset=="GB2312")return 936;if(charset=="GB18030")return 54936;throw std::runtime_error("不支持的请求字符集: "+charset);}
std::string encodeCharset(const std::wstring& s,UINT cp){if(cp==CP_UTF8)return utf8(s);int n=WideCharToMultiByte(cp,0,s.data(),(int)s.size(),nullptr,0,nullptr,nullptr);if(!n&&!s.empty())throw std::runtime_error("请求字符集转换失败");std::string out(n,'\0');WideCharToMultiByte(cp,0,s.data(),(int)s.size(),out.data(),n,nullptr,nullptr);return out;}
HttpResponse sourceRequest(const json& source,std::wstring url,std::atomic_bool* cancel){
    auto headers=sourceHeaders(source);std::wstring method=L"GET";std::string body;auto raw=utf8(url);auto options=requestOptions(raw);
    if(options!=std::string::npos){auto opt=requestObject(raw.substr(options+1));raw=raw.substr(0,options);method=wide(opt.value("method",std::string("GET")));for(auto& c:method)c=(wchar_t)towupper(c);if(opt.contains("body"))body=opt["body"].is_string()?opt["body"].get<std::string>():opt["body"].dump();if(opt.contains("headers"))for(auto& it:opt["headers"].items())headers[wide(it.key())]=wide(it.value().get<std::string>());auto cp=codePage(opt.value("charset",std::string{}));if(cp!=CP_UTF8)body=encodeCharset(wide(body),cp);}
    if(method==L"POST"&&std::none_of(headers.begin(),headers.end(),[](const auto& h){return _wcsicmp(h.first.c_str(),L"Content-Type")==0;}))headers[L"Content-Type"]=L"application/x-www-form-urlencoded";
    return httpRequest(wide(raw),method,body,headers,cancel);
}
std::string rule(const json& source,const char* group,const char* key){auto it=source.find(group);if(it==source.end()||!it->is_object())return {};auto v=it->find(key);if(v==it->end()||v->is_null())return {};if(!v->is_string())throw std::runtime_error(std::string("Invalid source rule: ")+group+"."+key);return v->get<std::string>();}
std::string field(const Rules& r,const std::string& input,const json& source,const char* group,const char* key){auto value=rule(source,group,key);return value.empty()?std::string{}:r.value(input,value);}
std::string urlField(const Rules& r,const std::string& input,const json& source,const char* group,const char* key){
    auto value=rule(source,group,key);if(value.empty())return {};
    for(auto& item:r.list(input,value)){auto url=trim(item);if(!url.empty())return url;}return {};
}
std::string hashName(const std::string& s){uint64_t hash=14695981039346656037ULL;for(unsigned char c:s){hash^=c;hash*=1099511628211ULL;}std::ostringstream out;out<<std::hex<<hash;return out.str();}
}
HttpResponse httpRequest(const std::wstring& url,const std::wstring& method,const std::string& body,const std::map<std::wstring,std::wstring>& headers,std::atomic_bool* cancel,const std::wstring& user,const std::wstring& password){
    checkCancel(cancel);URL_COMPONENTS parts{sizeof(parts)};parts.dwSchemeLength=parts.dwHostNameLength=parts.dwUrlPathLength=parts.dwExtraInfoLength=(DWORD)-1;
    if(!WinHttpCrackUrl(url.c_str(),0,0,&parts)||(parts.nScheme!=INTERNET_SCHEME_HTTP&&parts.nScheme!=INTERNET_SCHEME_HTTPS))throw std::runtime_error("Only valid HTTP/HTTPS URLs are supported");
    if(parts.dwUserNameLength||parts.dwPasswordLength)throw std::runtime_error("Credentials embedded in URLs are not supported");
    Internet session(WinHttpOpen(L"YueDuDesktop/0.3",WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));if(!session.h)throw std::runtime_error("Cannot initialize WinHTTP");WinHttpSetTimeouts(session,5000,5000,7000,7000);
    DWORD decompress=WINHTTP_DECOMPRESSION_FLAG_GZIP|WINHTTP_DECOMPRESSION_FLAG_DEFLATE;WinHttpSetOption(session,WINHTTP_OPTION_DECOMPRESSION,&decompress,sizeof(decompress));
    std::wstring host(parts.lpszHostName,parts.dwHostNameLength),path(parts.lpszUrlPath,parts.dwUrlPathLength);if(parts.dwExtraInfoLength)path.append(parts.lpszExtraInfo,parts.dwExtraInfoLength);if(path.empty())path=L"/";
    Internet connection(WinHttpConnect(session,host.c_str(),parts.nPort,0));Internet request(WinHttpOpenRequest(connection,method.c_str(),path.c_str(),nullptr,WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,parts.nScheme==INTERNET_SCHEME_HTTPS?WINHTTP_FLAG_SECURE:0));if(!request.h)throw std::runtime_error("Cannot create HTTP request");
    std::wstring header;for(auto& h:headers){if(h.first.find_first_of(L"\r\n:")!=std::wstring::npos||h.second.find_first_of(L"\r\n")!=std::wstring::npos)throw std::runtime_error("Invalid HTTP header");header+=h.first+L": "+h.second+L"\r\n";}
    if(!user.empty())WinHttpSetCredentials(request,WINHTTP_AUTH_TARGET_SERVER,WINHTTP_AUTH_SCHEME_BASIC,user.c_str(),password.c_str(),nullptr);
    checkCancel(cancel);
    if(!WinHttpSendRequest(request,header.empty()?WINHTTP_NO_ADDITIONAL_HEADERS:header.c_str(),(DWORD)header.size(),body.empty()?WINHTTP_NO_REQUEST_DATA:(void*)body.data(),(DWORD)body.size(),(DWORD)body.size(),0)||!WinHttpReceiveResponse(request,nullptr))throw std::runtime_error("HTTP request failed ("+std::to_string(GetLastError())+")");
    HttpResponse out;DWORD status=0,size=sizeof(status);WinHttpQueryHeaders(request,WINHTTP_QUERY_STATUS_CODE|WINHTTP_QUERY_FLAG_NUMBER,WINHTTP_HEADER_NAME_BY_INDEX,&status,&size,WINHTTP_NO_HEADER_INDEX);out.status=(int)status;
    if(status<200||status>=300)throw std::runtime_error("HTTP status "+std::to_string(status));
    wchar_t finalUrl[32768]{};size=sizeof(finalUrl);out.url=WinHttpQueryOption(request,WINHTTP_OPTION_URL,finalUrl,&size)?finalUrl:url;
    for(;;){checkCancel(cancel);DWORD available=0;if(!WinHttpQueryDataAvailable(request,&available))throw std::runtime_error("Cannot read HTTP response");if(!available)break;if(out.body.size()+available>32*1024*1024)throw std::runtime_error("HTTP response exceeds 32 MB");size_t start=out.body.size();out.body.resize(start+available);DWORD read=0;if(!WinHttpReadData(request,out.body.data()+start,available,&read))throw std::runtime_error("HTTP response interrupted");out.body.resize(start+read);}
    return out;
}
std::wstring resolveUrl(const std::wstring& base,const std::wstring& relative){
    auto rawRelative=utf8(relative);auto options=requestOptions(rawRelative);if(options!=std::string::npos)options=wide(rawRelative.substr(0,options)).size();if(options!=std::wstring::npos)return resolveUrl(base,relative.substr(0,options))+relative.substr(options);
    if(relative.empty())return base;DWORD size=32768;std::wstring out(size,L'\0');HRESULT hr=UrlCombineW(base.c_str(),relative.c_str(),out.data(),&size,URL_DONT_ESCAPE_EXTRA_INFO);if(FAILED(hr))throw std::runtime_error("Cannot resolve relative URL");out.resize(size);return out;
}
std::string urlEncode(const std::string& value){std::string out;const char* digits="0123456789ABCDEF";for(unsigned char c:value){if(std::isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~')out+=(char)c;else {out+='%';out+=digits[c>>4];out+=digits[c&15];}}return out;}
std::string Rules::javascript(const std::string& code,const std::string& input)const{
    static thread_local int depth=0;if(depth>=6)throw std::runtime_error("JavaScript rule recursion limit reached");struct Guard{int& d;Guard(int&v):d(v){++d;}~Guard(){--d;}} guard(depth);
    JSRuntime* runtime=JS_NewRuntime();if(!runtime)throw std::runtime_error("Cannot create JavaScript runtime");JS_SetMemoryLimit(runtime,64*1024*1024);JS_SetMaxStackSize(runtime,1024*1024);JsData data{this,context,input,std::chrono::steady_clock::now()+std::chrono::seconds(3)};JS_SetInterruptHandler(runtime,interrupt,&data);JSContext* ctx=JS_NewContext(runtime);if(!ctx){JS_FreeRuntime(runtime);throw std::runtime_error("Cannot create JavaScript context");}JS_SetContextOpaque(ctx,&data);
    auto global=JS_GetGlobalObject(ctx);JS_SetPropertyStr(ctx,global,"result",JS_NewStringLen(ctx,input.data(),input.size()));auto base=utf8(context.baseUrl),key=utf8(context.key);JS_SetPropertyStr(ctx,global,"baseUrl",JS_NewString(ctx,base.c_str()));JS_SetPropertyStr(ctx,global,"url",JS_NewString(ctx,base.c_str()));JS_SetPropertyStr(ctx,global,"key",JS_NewString(ctx,key.c_str()));JS_SetPropertyStr(ctx,global,"page",JS_NewInt32(ctx,context.page));
    auto java=JS_NewObject(ctx);const char* names[]={"ajax","getString","getElements","base64Decode","base64Encode","log","encodeURI","_select","_value"};for(int i=0;i<9;++i)JS_SetPropertyStr(ctx,java,names[i],JS_NewCFunctionMagic(ctx,javaCall,names[i],1,JS_CFUNC_generic_magic,i));JS_SetPropertyStr(ctx,global,"java",java);
    const char* setup=R"JS(
        java.decodeURI=decodeURIComponent;java.getElement=java.getElements;
        java.getStringList=function(rule){return java.getElements(rule)};
        java.get=function(k){return k==='url'?url:undefined};
        function node(html){return {outerHtml:()=>html,toString:()=>html,html:()=>java._value(html,'html'),text:()=>java._value(html,'text'),ownText:()=>java._value(html,'ownText'),attr:k=>java._value(html,'@'+k),select:q=>nodes(java._select(html,q)),selectFirst:function(q){return this.select(q)[0]||null}}}
        function nodes(items){let a=items.map(node);a.size=()=>a.length;a.get=i=>a[i];a.first=()=>a[0]||null;a.text=()=>a.map(n=>n.text()).join(' ');a.attr=k=>a.length?a[0].attr(k):'';return a}
        var org={jsoup:{Jsoup:{parse:html=>node(String(html))}}};
    )JS";auto setupResult=JS_Eval(ctx,setup,strlen(setup),"bootstrap",JS_EVAL_TYPE_GLOBAL);JS_FreeValue(ctx,setupResult);
    if(!context.sourceJson.empty()){
        auto metadata=JS_ParseJSON(ctx,context.sourceJson.data(),context.sourceJson.size(),"source");JS_SetPropertyStr(ctx,global,"source",metadata);
        auto source=json::parse(context.sourceJson);auto library=source.contains("jsLib")&&source["jsLib"].is_string()?source["jsLib"].get<std::string>():std::string{};
        if(!library.empty()){auto result=JS_Eval(ctx,library.data(),library.size(),"source-library",JS_EVAL_TYPE_GLOBAL);if(JS_IsException(result)){JS_FreeValue(ctx,result);JS_FreeValue(ctx,global);JS_FreeContext(ctx);JS_FreeRuntime(runtime);throw std::runtime_error("书源脚本库执行失败");}JS_FreeValue(ctx,result);}
    }
    auto value=JS_Eval(ctx,code.data(),code.size(),"book-source",JS_EVAL_TYPE_GLOBAL);std::string out,error;
    try{if(JS_IsException(value)){auto exception=JS_GetException(ctx);error=jsString(ctx,exception);JS_FreeValue(ctx,exception);}else {if(JS_IsUndefined(value)){JS_FreeValue(ctx,value);value=JS_GetPropertyStr(ctx,global,"result");}if(JS_IsObject(value)){auto encoded=JS_JSONStringify(ctx,value,JS_UNDEFINED,JS_UNDEFINED);if(JS_IsException(encoded)){JS_FreeValue(ctx,encoded);throw std::runtime_error("Cannot serialize JavaScript result");}out=jsString(ctx,encoded);JS_FreeValue(ctx,encoded);}else if(!JS_IsNull(value))out=jsString(ctx,value);}}
    catch(const std::exception& e){error=e.what();}
    JS_FreeValue(ctx,value);JS_FreeValue(ctx,global);JS_FreeContext(ctx);JS_FreeRuntime(runtime);if(!error.empty())throw std::runtime_error("JavaScript: "+error);return out;
}
std::vector<std::string> Rules::list(const std::string& input,const std::string& raw)const{
    checkCancel(context.cancel);std::string ruleText=trim(raw);if(ruleText.empty())return {input};
    if(ruleText.rfind("-@",0)==0||ruleText.rfind("-class.",0)==0||ruleText.rfind("-tag.",0)==0||ruleText.rfind("-id.",0)==0){auto items=list(input,ruleText.substr(1));std::reverse(items.begin(),items.end());return items;}
    auto alternatives=split(ruleText,"||");if(alternatives.size()>1){for(auto& alt:alternatives){auto found=list(input,alt);if(!found.empty()&&!(found.size()==1&&found[0].empty()))return found;}return {};}
    auto combined=split(ruleText,"&&");if(combined.size()>1){std::vector<std::string> out;for(auto& r:combined){auto v=list(input,r);out.insert(out.end(),v.begin(),v.end());}return out;}
    auto js=ruleText.find("@js:");if(js!=std::string::npos){auto before=ruleText.substr(0,js);auto code=ruleText.substr(js+4);std::vector<std::string> out;for(auto& item:before.empty()?std::vector<std::string>{input}:list(input,before)){auto value=javascript(code,item);try{auto j=json::parse(value);if(j.is_array()){for(auto& v:j)out.push_back(jsonString(v));continue;}}catch(...){}out.push_back(value);}return out;}
    if(ruleText.rfind("<js>",0)==0){auto end=ruleText.rfind("</js>");return list(input,"@js:"+ruleText.substr(4,end==std::string::npos?std::string::npos:end-4));}
    auto replace=ruleText.find("##");if(replace!=std::string::npos){auto before=ruleText.substr(0,replace);auto end=ruleText.find("##",replace+2);auto pattern=ruleText.substr(replace+2,end==std::string::npos?std::string::npos:end-replace-2);auto replacement=end==std::string::npos?std::string{}:ruleText.substr(end+2);std::vector<std::string> out;std::wregex re(wide(pattern));for(auto& item:list(input,before))out.push_back(utf8(std::regex_replace(wide(item),re,wide(replacement))));return out;}
    bool xpath=false;if(ruleText.rfind("@xpath:",0)==0){xpath=true;ruleText.erase(0,7);}else if(ruleText.rfind("@css:",0)==0)ruleText.erase(0,5);else if(ruleText.rfind("@json:",0)==0)ruleText.erase(0,6);
    auto trimmed=trim(input);if(!ruleText.empty()&&(ruleText[0]=='$'||((!trimmed.empty()&&(trimmed[0]=='{'||trimmed[0]=='['))&&!xpath))){auto nodes=jsonPath(input,ruleText);std::vector<std::string> out;for(auto& n:nodes){if(n.is_array())for(auto& item:n)out.push_back(jsonString(item));else out.push_back(jsonString(n));}return out;}
    xpath=xpath||ruleText.rfind("//",0)==0||ruleText.rfind("./",0)==0||ruleText.rfind("(//",0)==0||ruleText.rfind("/",0)==0;
    auto steps=xpath?std::vector<std::string>{ruleText}:split(ruleText,"@");std::vector<std::string> current{input};
    for(auto& step:steps){if(step.empty())continue;std::vector<std::string> next;std::string selector=step;std::smatch indexed;int nodeIndex=0;bool hasIndex=false,excludeIndex=false;
        static const std::regex indexRule(R"(^((?:class|tag|id)\..+)\.(-?\d+)$)"),excludeRule(R"(^(.+)!(-?\d+)$)");
        if(!xpath&&std::regex_match(selector,indexed,indexRule)){hasIndex=true;nodeIndex=std::stoi(indexed[2]);selector=indexed[1];}
        else if(!xpath&&std::regex_match(selector,indexed,excludeRule)){hasIndex=true;excludeIndex=true;nodeIndex=std::stoi(indexed[2]);selector=indexed[1];}
        if(selector.rfind("class.",0)==0)for(auto& c:selector)if(c==' ')c='.';
        for(auto& item:current){if(step=="text"){next.push_back(utf8(htmlText(item)));continue;}if(step=="all"){next.push_back(item);continue;}
            pugi::xml_document doc;auto xml=htmlXml(item);if(!doc.load_buffer(xml.data(),xml.size()))throw std::runtime_error("Cannot parse rule input");
            if(step=="html"||step=="ownText"||step=="textNodes"){auto first=doc.child("document").first_child();while(first&&first.type()!=pugi::node_element)first=first.next_sibling();std::string value;for(auto child:first.children()){if(step=="html")value+=serialize(child);else if(child.type()==pugi::node_pcdata||child.type()==pugi::node_cdata){if(step=="textNodes"){if(!trim(child.value()).empty())next.push_back(trim(child.value()));}else {if(!value.empty())value+=' ';value+=child.value();}}}if(step!="textNodes")next.push_back(trim(value));continue;}
            if(&step==&steps.back()){auto first=doc.child("document").first_child();while(first&&first.type()!=pugi::node_element)first=first.next_sibling();auto attribute=first.attribute(step.c_str());if(attribute){next.push_back(attribute.value());continue;}if(step=="href"||step=="src"||step=="content"||step=="title"||step=="alt"||step=="value"||step.rfind("data-",0)==0)continue;}
            try{auto expression=xpath?step:selector.rfind("text.",0)==0?".//*[contains(text(),"+literal(selector.substr(5))+")]":cssXPath(selector);pugi::xpath_query query(expression.c_str());if(query.return_type()!=pugi::xpath_type_node_set){next.push_back(query.evaluate_string(doc));continue;}auto selected=query.evaluate_node_set(doc);selected.sort();int ordinal=0,chosen=nodeIndex<0?(int)selected.size()+nodeIndex:nodeIndex;for(auto node:selected){int position=ordinal++;if(hasIndex&&(excludeIndex?position==chosen:position!=chosen))continue;if(node.attribute())next.push_back(node.attribute().value());else if(node.node().type()==pugi::node_pcdata||node.node().type()==pugi::node_cdata)next.push_back(node.node().value());else next.push_back(serialize(node.node()));}}
            catch(const pugi::xpath_exception& e){throw std::runtime_error(std::string("XPath: ")+e.what());}
        }current=std::move(next);
    }return current;
}
std::string Rules::value(const std::string& input,const std::string& ruleText)const{auto values=list(input,ruleText);std::string out;bool raw=ruleText.find("@js:")!=std::string::npos||ruleText.find("@html")!=std::string::npos||ruleText=="html"||ruleText=="all"||ruleText.empty();for(auto& v:values){if(!out.empty())out+='\n';auto clean=trim(v);out+=!raw&&!clean.empty()&&clean[0]=='<'?utf8(htmlText(v)):v;}return trim(out);}
std::wstring titleKey(std::wstring title){auto first=title.find_first_not_of(L" \t\r\n　");if(first==std::wstring::npos)return {};auto last=title.find_last_not_of(L" \t\r\n　");title=title.substr(first,last-first+1);for(auto& c:title)if(c>=L'A'&&c<=L'Z')c+=L'a'-L'A';return title;}
bool sameBook(const SearchHit& a,const SearchHit& b){auto author=[](std::wstring value){value=titleKey(value);for(auto prefix:{std::wstring(L"作者："),std::wstring(L"作者:")})if(value.rfind(prefix,0)==0)value=titleKey(value.substr(prefix.size()));return value;};auto left=author(a.author),right=author(b.author);return titleKey(a.title)==titleKey(b.title)&&(left.empty()||right.empty()||left==right);}
void rankSearchHits(std::vector<SearchHit>& hits,const std::wstring& key){auto target=titleKey(key);std::stable_partition(hits.begin(),hits.end(),[&](const SearchHit& h){return !target.empty()&&titleKey(h.title)==target;});}
void addBookEdition(Book& book,const SearchHit& hit){for(auto& e:book.editions)if(e.bookUrl==hit.url&&e.sourceUrl==hit.source.url)return;BookEdition e;e.name=hit.source.name;e.sourceUrl=hit.source.url;e.bookUrl=hit.url;e.tocUrl=hit.tocUrl;e.rules=hit.source.rules;book.editions.push_back(std::move(e));}
void rememberBookEdition(Book& book){
    if(book.sourceRule.empty()||book.bookUrl.empty())return;auto j=json::parse(book.sourceRule);SearchHit hit;hit.title=book.title;hit.url=book.bookUrl;hit.source={wide(j.value("bookSourceName",std::string{})),wide(j.value("bookSourceUrl",std::string{})),{},true,book.sourceRule};addBookEdition(book,hit);
    for(auto& e:book.editions)if(e.bookUrl==book.bookUrl&&e.sourceUrl==hit.source.url){e.chapters=book.onlineChapters;e.chapterIndex=book.chapterIndex;e.position=book.position;e.visited=true;break;}
}
int matchedChapter(const Book& previous,const Book& replacement){if(replacement.onlineChapters.empty())return 0;if(previous.chapterIndex>=0&&previous.chapterIndex<(int)previous.onlineChapters.size()){auto name=titleKey(previous.onlineChapters[previous.chapterIndex].title);for(int i=0;i<(int)replacement.onlineChapters.size();++i)if(titleKey(replacement.onlineChapters[i].title)==name)return i;}return std::clamp(previous.chapterIndex,0,(int)replacement.onlineChapters.size()-1);}
std::vector<SearchHit> searchSource(const Source& source,const std::wstring& key,int page,std::atomic_bool* cancel,bool explore){
    if(source.rules.empty())throw std::runtime_error("This source has metadata only");auto j=json::parse(source.rules);if(j.value("bookSourceType",0)!=0)throw std::runtime_error("Only text book sources are supported");std::string url;
    if(explore){auto value=j.value("exploreUrl",json{});if(value.is_array()&&!value.empty())url=value[0].is_object()?value[0].value("url",std::string{}):value[0].get<std::string>();else if(value.is_string())url=value.get<std::string>();if(url.rfind("@js:",0)==0)url=Rules({source.url,key,page,cancel}).javascript(url.substr(4),{});if(!url.empty()&&url.front()=='['){auto items=json::parse(url);if(!items.empty())url=items[0].is_object()?items[0].value("url",std::string{}):items[0].get<std::string>();}auto separator=url.find("::");if(separator!=std::string::npos)url=url.substr(separator+2);auto line=url.find('\n');if(line!=std::string::npos)url=url.substr(0,line);}
    else url=j.value("searchUrl",std::string{});
    if(url.empty())throw std::runtime_error(explore?"Source has no discovery URL":"Source has no search URL");
    if(url.rfind("@js:",0)==0)url=Rules({source.url,key,page,cancel,source.rules}).javascript(url.substr(4),{});
    UINT charset=CP_UTF8;auto opts=requestOptions(url);if(opts!=std::string::npos){auto option=requestObject(url.substr(opts+1));charset=codePage(option.value("charset",std::string{}));}
    size_t at=0;while((at=url.find("{{",at))!=std::string::npos){auto end=url.find("}}",at+2);if(end==std::string::npos)throw std::runtime_error("Unclosed URL template");auto expression=trim(url.substr(at+2,end-at-2));auto value=expression=="key"?urlEncode(encodeCharset(key,charset)):expression=="page"?std::to_string(page):Rules({source.url,key,page,cancel,source.rules}).javascript(expression,{});url.replace(at,end+2-at,value);at+=value.size();}
    auto response=sourceRequest(j,resolveUrl(source.url,wide(url)),cancel);auto input=utf8(decode(response.body));Rules rules({response.url,key,page,cancel,source.rules});const char* group=explore&&j.contains("ruleExplore")?"ruleExplore":"ruleSearch";auto listRule=rule(j,group,"bookList");if(listRule.empty())throw std::runtime_error("Source has no bookList rule");
    auto items=rules.list(input,listRule);
    if(items.empty())throw std::runtime_error("搜索列表未匹配，可能是书源失效、验证码或规则不兼容");
    std::vector<SearchHit> hits;for(auto& item:items){
        auto title=field(rules,item,j,group,"name"),target=urlField(rules,item,j,group,"bookUrl");if(title.empty()||target.empty())continue;SearchHit hit;hit.title=wide(title);hit.author=wide(field(rules,item,j,group,"author"));hit.intro=wide(field(rules,item,j,group,"intro"));hit.url=resolveUrl(response.url,wide(target));auto toc=urlField(rules,item,j,group,"tocUrl");if(!toc.empty())hit.tocUrl=resolveUrl(response.url,wide(toc));hit.source=source;hits.push_back(std::move(hit));if(hits.size()>=300)break;
    }if(hits.empty())throw std::runtime_error("搜索条目缺少书名或书籍地址");return hits;
}
std::vector<Source> downloadSources(const std::wstring& url,std::atomic_bool* cancel){auto response=httpRequest(url,L"GET",{},{},cancel);return parseSources(utf8(decode(response.body)));}
Book loadOnlineBook(const SearchHit& hit,std::atomic_bool* cancel){
    auto j=json::parse(hit.source.rules);std::wstring url=hit.tocUrl;
    if(url.empty()){auto response=sourceRequest(j,hit.url,cancel);auto input=utf8(decode(response.body));Rules r({response.url,{},1,cancel,j.dump()});auto toc=urlField(r,input,j,"ruleBookInfo","tocUrl");url=toc.empty()?response.url:resolveUrl(response.url,wide(toc));}
    Book book;book.title=hit.title;book.author=hit.author;book.bookUrl=hit.url;book.sourceRule=hit.source.rules;book.path=(dataDirectory()/L"online"/fs::u8path(hashName(utf8(hit.url))+".online")).wstring();std::set<std::wstring> pages,chapterUrls;
    auto chapterList=rule(j,"ruleToc","chapterList");if(chapterList.empty())throw std::runtime_error("Source has no chapterList rule");
    while(!url.empty()){
        if(!pages.insert(url).second)break;if(pages.size()>30)throw std::runtime_error("TOC pagination exceeds 30 pages");auto response=sourceRequest(j,url,cancel);auto input=utf8(decode(response.body));Rules r({response.url,{},1,cancel,j.dump()});
        for(auto& item:r.list(input,chapterList)){auto name=field(r,item,j,"ruleToc","chapterName"),link=urlField(r,item,j,"ruleToc","chapterUrl");if(name.empty()||link.empty())continue;auto target=resolveUrl(response.url,wide(link));if(chapterUrls.insert(target).second)book.onlineChapters.push_back({wide(name),target});if(book.onlineChapters.size()>20000)throw std::runtime_error("Book exceeds 20000 chapters");}
        auto next=urlField(r,input,j,"ruleToc","nextTocUrl");url=next.empty()?std::wstring{}:resolveUrl(response.url,wide(next));
    }
    if(book.onlineChapters.empty())throw std::runtime_error("目录为空：未匹配到章节名称或链接");addBookEdition(book,hit);rememberBookEdition(book);return book;
}
fs::path chapterCachePath(const Book& book,int index){if(index<0||index>=(int)book.onlineChapters.size())throw std::runtime_error("Invalid chapter index");auto dir=dataDirectory()/L"cache"/fs::u8path(hashName(utf8(book.bookUrl)));fs::create_directories(dir);return dir/fs::u8path(hashName(utf8(book.onlineChapters[index].url))+".txt");}
std::wstring onlineChapter(const Book& book,int index,std::atomic_bool* cancel){
    auto cache=chapterCachePath(book,index);
    // Foreground reads, prefetch and full-book caching share one download per cache file.
    static std::mutex cacheMapMutex;static std::map<std::wstring,std::weak_ptr<std::timed_mutex>> cacheLocks;static unsigned lookups=0;std::shared_ptr<std::timed_mutex> fileMutex;
    {
        std::lock_guard<std::mutex> guard(cacheMapMutex);
        if(++lookups%256==0){for(auto it=cacheLocks.begin();it!=cacheLocks.end();){if(it->second.expired())it=cacheLocks.erase(it);else ++it;}}
        auto& entry=cacheLocks[cache.wstring()];fileMutex=entry.lock();
        if(!fileMutex){fileMutex=std::make_shared<std::timed_mutex>();entry=fileMutex;}
    }
    std::unique_lock<std::timed_mutex> lock(*fileMutex,std::defer_lock);
    while(!lock.try_lock_for(std::chrono::milliseconds(20)))checkCancel(cancel);
    checkCancel(cancel);if(fs::exists(cache))return loadText(cache);auto j=json::parse(book.sourceRule);auto contentRule=rule(j,"ruleContent","content");if(contentRule.empty())throw std::runtime_error("Source has no content rule");std::wstring url=book.onlineChapters[index].url;std::set<std::wstring> seen;std::wstring text=book.onlineChapters[index].title+L"\r\r";
    while(!url.empty()){
        if(!seen.insert(url).second)break;if(seen.size()>20)throw std::runtime_error("Chapter pagination exceeds 20 pages");auto response=sourceRequest(j,url,cancel);auto input=utf8(decode(response.body));Rules r({response.url,{},1,cancel,j.dump()});auto content=r.value(input,contentRule);auto cleaned=content.find('<')!=std::string::npos?htmlText(content):decode(content);if(cleaned.empty())throw std::runtime_error("No chapter content matched this source's rules");
        auto replace=rule(j,"ruleContent","replaceRegex");
        if(!replace.empty()){auto parts=split(replace,"##");if(parts.size()>=2){size_t p=parts[0].empty()?1:0;auto pattern=parts[p],replacement=parts.size()>p+1?parts[p+1]:std::string{};cleaned=std::regex_replace(cleaned,std::wregex(wide(pattern)),wide(replacement));}else cleaned=std::regex_replace(cleaned,std::wregex(wide(replace)),L"");}
        text+=cleaned+L"\r\r";if(text.size()>16*1024*1024)throw std::runtime_error("Chapter content is too large");auto next=urlField(r,input,j,"ruleContent","nextContentUrl");url=next.empty()?std::wstring{}:resolveUrl(response.url,wide(next));
        if(!url.empty()&&std::any_of(book.onlineChapters.begin(),book.onlineChapters.end(),[&](const OnlineChapter& c){return c.url==url&&c.url!=book.onlineChapters[index].url;}))url.clear();
    }
    checkCancel(cancel);auto temp=cache;temp+=L".tmp";{std::ofstream out(temp,std::ios::binary);auto bytes=utf8(text);out.write(bytes.data(),bytes.size());if(!out)throw std::runtime_error("Cannot cache chapter");}if(!MoveFileExW(temp.c_str(),cache.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))throw std::runtime_error("Cannot save chapter cache");return text;
}
std::vector<FeedArticle> readFeed(const std::wstring& url,std::atomic_bool* cancel){
    auto response=httpRequest(url,L"GET",{},{},cancel);pugi::xml_document doc;auto input=utf8(decode(response.body));if(!doc.load_buffer(input.data(),input.size()))throw std::runtime_error("Invalid RSS/Atom XML");std::vector<FeedArticle> out;
    for(auto selected:doc.select_nodes("//*[local-name()='item']|//*[local-name()='entry']")){auto node=selected.node();FeedArticle a;auto title=node.select_node("*[local-name()='title']");a.title=wide(title.node().child_value());auto link=node.select_node("*[local-name()='link' and (not(@rel) or @rel='alternate')]").node();auto target=link.attribute("href")?link.attribute("href").value():link.child_value();a.url=resolveUrl(response.url,wide(target));auto body=node.select_node("*[local-name()='encoded']|*[local-name()='content']").node();if(!body)body=node.select_node("*[local-name()='description']|*[local-name()='summary']").node();a.html=body.child_value();if(a.html.empty())for(auto c:body.children())a.html+=serialize(c);if(!a.title.empty())out.push_back(std::move(a));if(out.size()>=1000)break;
    }return out;
}
}
