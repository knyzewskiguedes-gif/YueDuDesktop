#include "pdf.h"
#include "fpdfview.h"
#include "fpdf_text.h"
#include <stdexcept>
#include <mutex>
#include <cmath>
#include <algorithm>
namespace reader {
namespace {
struct Api {
    HMODULE module{};std::recursive_mutex mutex;
    decltype(&FPDF_InitLibrary) init{};decltype(&FPDF_DestroyLibrary) destroy{};
    decltype(&FPDF_LoadMemDocument64) load{};decltype(&FPDF_CloseDocument) close{};
    decltype(&FPDF_GetPageCount) count{};decltype(&FPDF_LoadPage) page{};decltype(&FPDF_ClosePage) closePage{};
    decltype(&FPDF_GetPageWidthF) width{};decltype(&FPDF_GetPageHeightF) height{};
    decltype(&FPDFBitmap_CreateEx) bitmap{};decltype(&FPDFBitmap_Destroy) closeBitmap{};decltype(&FPDFBitmap_FillRect) fill{};decltype(&FPDF_RenderPageBitmap) render{};
    decltype(&FPDFText_LoadPage) loadText{};decltype(&FPDFText_ClosePage) closeText{};decltype(&FPDFText_CountChars) chars{};decltype(&FPDFText_GetText) text{};
    void ensure(){std::lock_guard<std::recursive_mutex> lock(mutex);if(module)return;
        wchar_t exe[32768]{};GetModuleFileNameW(nullptr,exe,32768);auto path=fs::path(exe).parent_path()/L"pdfium.dll";
        module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!module)throw std::runtime_error("pdfium.dll is missing");
        try{
#define LOAD(field,name) field=reinterpret_cast<decltype(field)>(GetProcAddress(module,#name));if(!field)throw std::runtime_error("Incompatible pdfium.dll: " #name)
            LOAD(init,FPDF_InitLibrary);LOAD(destroy,FPDF_DestroyLibrary);LOAD(load,FPDF_LoadMemDocument64);LOAD(close,FPDF_CloseDocument);LOAD(count,FPDF_GetPageCount);LOAD(page,FPDF_LoadPage);LOAD(closePage,FPDF_ClosePage);LOAD(width,FPDF_GetPageWidthF);LOAD(height,FPDF_GetPageHeightF);LOAD(bitmap,FPDFBitmap_CreateEx);LOAD(closeBitmap,FPDFBitmap_Destroy);LOAD(fill,FPDFBitmap_FillRect);LOAD(render,FPDF_RenderPageBitmap);LOAD(loadText,FPDFText_LoadPage);LOAD(closeText,FPDFText_ClosePage);LOAD(chars,FPDFText_CountChars);LOAD(text,FPDFText_GetText);
#undef LOAD
            init();
        }catch(...){FreeLibrary(module);module=nullptr;throw;}
    }
    ~Api(){if(module){destroy();FreeLibrary(module);}}
};
Api& api(){static Api value;value.ensure();return value;}
}
struct PdfDocument::Impl {std::string bytes;FPDF_DOCUMENT doc{};~Impl(){if(doc){auto& a=api();std::lock_guard<std::recursive_mutex> lock(a.mutex);a.close(doc);}}};
PdfDocument::PdfDocument():impl(std::make_unique<Impl>()){}
PdfDocument::~PdfDocument()=default;
void PdfDocument::open(const fs::path& path){auto& a=api();std::lock_guard<std::recursive_mutex> lock(a.mutex);auto bytes=readBytes(path,256*1024*1024);auto next=std::make_unique<Impl>();next->bytes=std::move(bytes);next->doc=a.load(next->bytes.data(),next->bytes.size(),nullptr);if(!next->doc)throw std::runtime_error("Cannot open PDF: invalid, encrypted, or password-protected file");if(a.count(next->doc)<=0)throw std::runtime_error("PDF has no pages");impl=std::move(next);}
int PdfDocument::pages()const{auto& a=api();std::lock_guard<std::recursive_mutex> lock(a.mutex);return impl->doc?a.count(impl->doc):0;}
std::wstring PdfDocument::text(int index)const{auto& a=api();std::lock_guard<std::recursive_mutex> lock(a.mutex);auto p=a.page(impl->doc,index);if(!p)throw std::runtime_error("Cannot load PDF page");auto t=a.loadText(p);if(!t){a.closePage(p);return {};}
    int n=a.chars(t);if(n>16*1024*1024){a.closeText(t);a.closePage(p);throw std::runtime_error("PDF page text is too large");}std::wstring out(n+1,L'\0');int written=a.text(t,0,n,(unsigned short*)out.data());out.resize(written>0?written-1:0);a.closeText(t);a.closePage(p);return decode(utf8(out));}
HBITMAP PdfDocument::render(int index,int maxW,int maxH)const{auto& a=api();std::lock_guard<std::recursive_mutex> lock(a.mutex);auto p=a.page(impl->doc,index);if(!p)throw std::runtime_error("Cannot load PDF page");double w=a.width(p),h=a.height(p);if(w<=0||h<=0){a.closePage(p);throw std::runtime_error("Invalid PDF page dimensions");}
    double scale=std::min(maxW/w,maxH/h);int width=std::clamp((int)std::ceil(w*scale),1,8192),height=std::clamp((int)std::ceil(h*scale),1,8192);
    BITMAPINFO info{};info.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);info.bmiHeader.biWidth=width;info.bmiHeader.biHeight=-height;info.bmiHeader.biPlanes=1;info.bmiHeader.biBitCount=32;info.bmiHeader.biCompression=BI_RGB;void* pixels=nullptr;
    HBITMAP image=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&pixels,nullptr,0);if(!image){a.closePage(p);throw std::runtime_error("Cannot allocate PDF bitmap");}auto bitmap=a.bitmap(width,height,FPDFBitmap_BGRA,pixels,width*4);if(!bitmap){DeleteObject(image);a.closePage(p);throw std::runtime_error("Cannot create PDF bitmap");}a.fill(bitmap,0,0,width,height,0xffffffff);a.render(bitmap,p,0,0,width,height,0,FPDF_ANNOT|FPDF_LCD_TEXT);a.closeBitmap(bitmap);a.closePage(p);return image;}
}
