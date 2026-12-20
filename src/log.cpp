#include "log.h"

#include <cstdarg>
#include <cstdio>
#include <share.h>
#include <mutex>
#include <string>

namespace
{
    FILE *g_file = nullptr;
    std::mutex g_mutex;
    std::wstring g_dir;

#if !PITMOD_DEV
    constexpr long kMaxBytes = 2L * 1024 * 1024;   // release: then EasyPit.log becomes EasyPit.log.1 and a new one starts
#endif

    std::wstring log_path() { return g_dir + L"\\EasyPit.log"; }
    FILE *open_file() { return _wfsopen(log_path().c_str(), L"a", _SH_DENYWR); }   // others may read it while the game runs

    // Under g_mutex.
    void rotate_if_big()
    {
#if !PITMOD_DEV                            // dev: the whole log is kept
        if (g_file == nullptr || std::ftell(g_file) < kMaxBytes)
            return;
        std::fclose(g_file);
        const std::wstring old = log_path() + L".1";
        MoveFileExW(log_path().c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING);
        g_file = open_file();
#endif
    }
}

void pitmod::log::open(HMODULE module)
{
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(module, path, MAX_PATH);
    std::wstring p(path);
    const size_t slash = p.find_last_of(L"\\/");
    g_dir = slash == std::wstring::npos ? std::wstring(L".") : p.substr(0, slash);

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file == nullptr)
        g_file = open_file();
    if (g_file != nullptr)
        std::fseek(g_file, 0, SEEK_END);   // append mode: ftell is only right after a seek or a write
    rotate_if_big();                       // a big log from an older version
}

void pitmod::log::close()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file != nullptr)
        std::fclose(g_file);
    g_file = nullptr;
}

const std::wstring &pitmod::log::module_dir()
{
    return g_dir;
}

void pitmod::log::line(const char *fmt, ...)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_file == nullptr)
        return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(g_file, "%04u-%02u-%02u %02u:%02u:%02u.%03u  ",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list args;
    va_start(args, fmt);
    std::vfprintf(g_file, fmt, args);
    va_end(args);
    std::fputc('\n', g_file);
    std::fflush(g_file);
    rotate_if_big();
}
