# Third-party components

项目作者：Mx 和 ChatGPT。下列第三方组件和图标的作者及许可单独保留。

本项目借鉴了 [开源阅读（Legado / 阅读 3.0）](https://github.com/gedoor/legado) 的产品理念、书源规则格式和阅读工作流程。感谢 gedoor 及 Legado 项目的贡献者。它是以 C++17 / Win32 独立实现的 Windows 桌面阅读器，并非 Legado 官方发行版，未包含 Legado Android 应用代码。

Project-owned code is licensed under GPL-3.0-only; see `LICENSE`. Third-party components retain their respective licenses below. The Legado launcher icon is included with its own attribution and license.

The original “阅读 Read 3.0” launcher icon (`assets/legado.png`) is preserved in the upstream fork at https://github.com/hectorqin/legado/blob/da17bb2bed44f30b12a524c2457e32a20b16fa41/app/src/main/res/mipmap-xxxhdpi/ic_launcher.png (gedoor/Legado contributors, GPL-3.0). `assets/legado-hires.png` is a 1024-pixel reconstruction of that design; `assets/generate_icon.py` contains the editable drawing source. `assets/legado.ico` contains independently rasterized sizes and simplified book marks at 16/24 pixels. These derivative icon assets retain the upstream GPL-3.0 license. The upstream license is included as `licenses/legado-icon.txt`; the source PNG and this attribution remain in the source distribution.

| Component | Version | License / source |
| --- | --- | --- |
| nlohmann/json | 3.11.3 | MIT — https://github.com/nlohmann/json |
| pugixml | 1.15 | MIT — https://github.com/zeux/pugixml |
| miniz | 3.1.0 | MIT — https://github.com/richgel999/miniz |
| QuickJS-NG amalgamation | 0.18.0 | MIT — https://github.com/quickjs-ng/quickjs |
| PDFium | 160.0.8179.0 | BSD-style and component licenses — https://pdfium.googlesource.com/pdfium/ |

PDFium binary distribution: https://github.com/bblanchon/pdfium-binaries/releases/tag/chromium%2F8179

The portable package includes complete license texts under `licenses/`, including PDFium's bundled component licenses. The repository retains upstream licenses beside the vendored sources.

Windows Win32, Rich Edit, WinHTTP and SAPI are operating-system components. Zig is a build tool; it is not required to run the reader.
