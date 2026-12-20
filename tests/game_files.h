// Offline tests: the game files on this PC, read only. The installed AMS2AVX.exe (whatever build it is) and, if you have them, copies
// of older builds so their tables stay checked after the next update: one path per line in tests/local_game_files.txt (not in git)
// or in the environment variable EASYPIT_OLD_EXES (paths split by ';'). Each comes with the table build_guard would pick for it (by
// its SHA-256), or nullptr for a build the mod does not know. Without any game file the file checks are skipped.
#pragma once

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "build_guard.h"
#include "game_build.h"

namespace test_game_files
{
    struct GameFile
    {
        std::wstring path;
        const pitmod::game_build::Addresses *addresses = nullptr;
        std::string version;
    };

    inline std::vector<GameFile> game_files()
    {
        std::vector<GameFile> out;
        std::vector<std::wstring> paths = {L"C:\\Program Files (x86)\\Steam\\steamapps\\common\\Automobilista 2\\AMS2AVX.exe"};
        auto add = [&paths](std::wstring list, wchar_t split) {
            size_t at = 0;
            while (at <= list.size())
            {
                size_t end = list.find(split, at);
                if (end == std::wstring::npos)
                    end = list.size();
                std::wstring p = list.substr(at, end - at);
                while (!p.empty() && (p.back() == L'\r' || p.back() == L' '))
                    p.pop_back();
                if (!p.empty() && p[0] != L'#')
                    paths.push_back(p);
                at = end + 1;
            }
        };
        wchar_t env[4096] = L"";
        if (GetEnvironmentVariableW(L"EASYPIT_OLD_EXES", env, 4096) > 0)
            add(env, L';');
#ifdef TEST_LOCAL_GAME_FILES
        std::ifstream local(TEST_LOCAL_GAME_FILES, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(local)), std::istreambuf_iterator<char>());
        add(std::wstring(bytes.begin(), bytes.end()), L'\n');   // plain ASCII paths
#endif
        for (const std::wstring &p : paths)
        {
            using namespace pitmod::build_guard;
            Identity id;
            if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES || !read_identity(p.c_str(), &id) || !hash_file(p.c_str(), id.sha256))
                continue;
            const char *why = "";
            const KnownBuild *k = match(id, kKnown, kKnownCount, &why);
            bool seen = false;
            for (const GameFile &f : out)
                seen = seen || f.version == id.version;
            if (!seen)
                out.push_back({p, k != nullptr ? k->addresses : nullptr, id.version});
        }
        if (out.empty())
            std::printf("  (no game file here, file checks skipped)\n");
        return out;
    }

    // The file laid out as the loader would (sections at their RVAs), without starting anything.
    inline std::vector<uint8_t> image_of(const std::wstring &path, uint64_t *base)
    {
        std::ifstream in(path, std::ios::binary);
        const std::vector<char> file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(file.data() + reinterpret_cast<const IMAGE_DOS_HEADER *>(file.data())->e_lfanew);
        std::vector<uint8_t> image(nt->OptionalHeader.SizeOfImage);
        std::memcpy(image.data(), file.data(), std::min<size_t>({file.size(), image.size(), nt->OptionalHeader.SizeOfHeaders}));   // the headers, as the loader maps them
        const IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
        for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
            if (sec[i].PointerToRawData + static_cast<size_t>(sec[i].SizeOfRawData) <= file.size() &&
                sec[i].VirtualAddress + static_cast<size_t>(sec[i].SizeOfRawData) <= image.size())
                std::memcpy(image.data() + sec[i].VirtualAddress, file.data() + sec[i].PointerToRawData, sec[i].SizeOfRawData);
        *base = nt->OptionalHeader.ImageBase;
        return image;
    }
}
