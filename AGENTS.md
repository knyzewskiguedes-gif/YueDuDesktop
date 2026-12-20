# Project conventions

- Use C++17 and native Win32 controls. Do not introduce a web frontend.
- Frontend text is limited to functional names, control labels, content data and essential states/errors. No explanatory prose, slogans, implementation details, instructional captions or comments in the UI.
- Convey feature relationships through navigation, pages, reading menus and subpanels. Put implementation comments in source code.
- Reading opens in immersion. A body click toggles the reading menu without changing the saved location.
- Hover visibility is geometric: leaving the reader rectangle hides it; returning to that same rectangle restores it without stealing focus. Preserve the rectangle while hidden. Keep an independent recovery entry.
- Run the meaningful native window regression tests when changing visibility, focus, reading menus or window styles.
