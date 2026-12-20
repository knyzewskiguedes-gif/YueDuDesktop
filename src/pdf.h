#pragma once
#include "core.h"
#include <memory>
namespace reader {
class PdfDocument {
    struct Impl;std::unique_ptr<Impl> impl;
public:
    PdfDocument();~PdfDocument();
    PdfDocument(const PdfDocument&)=delete;PdfDocument& operator=(const PdfDocument&)=delete;
    void open(const fs::path& path);
    int pages() const;
    std::wstring text(int page) const;
    HBITMAP render(int page,int maxWidth,int maxHeight) const;
};
}
