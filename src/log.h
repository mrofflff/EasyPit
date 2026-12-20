// EasyPit: plain-text log file (EasyPit.log, next to the .addon64).
// Release: only the normal lines (load, version guard, stops, errors), and the file is kept under about 2 MB
// (EasyPit.log -> EasyPit.log.1). Dev: every line, no limit.
#pragma once

#ifndef PITMOD_DEV
#define PITMOD_DEV 0
#endif

// A line only the dev build writes. In the release the call and its text are not compiled in at all.
#if PITMOD_DEV
#define PITMOD_DLOG(...) ::pitmod::log::line(__VA_ARGS__)
#else
#define PITMOD_DLOG(...) ((void)0)
#endif

#include <windows.h>
#include <string>

namespace pitmod::log
{
    // Opens EasyPit.log in the folder of the given module (append mode).
    void open(HMODULE module);
    void close();
    // printf-style; adds a local timestamp and a newline, flushes every line.
    void line(const char *fmt, ...);
    // Folder of the add-on module (with no trailing backslash), known after open().
    const std::wstring &module_dir();
}
