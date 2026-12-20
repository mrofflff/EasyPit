#include "tyre_names.h"

#include <windows.h>

#include <cctype>
#include <cstring>
#include <vector>

#include "build_guard.h"

using namespace pitmod::tyre_names;

namespace
{
    constexpr uint32_t kGolden = 0x9E3779B9u;

    void mix(uint32_t &a, uint32_t &b, uint32_t &c)
    {
        a -= b; a -= c; a ^= (c >> 13);
        b -= c; b -= a; b ^= (a << 8);
        c -= a; c -= b; c ^= (b >> 13);
        a -= b; a -= c; a ^= (c >> 12);
        b -= c; b -= a; b ^= (a << 16);
        c -= a; c -= b; c ^= (b >> 5);
        a -= b; a -= c; a ^= (c >> 3);
        b -= c; b -= a; b ^= (a << 10);
        c -= a; c -= b; c ^= (b >> 15);
    }

    uint8_t lower(char ch) { return static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(ch))); }

    uint32_t big(std::string_view s, size_t i)
    {
        return (static_cast<uint32_t>(lower(s[i])) << 24) | (static_cast<uint32_t>(lower(s[i + 1])) << 16) | (static_cast<uint32_t>(lower(s[i + 2])) << 8) |
               lower(s[i + 3]);
    }

    constexpr const char *kTypes[] = {"", "hard", "medium", "soft", "intermediate", "wet", "extreme"};

    // The family name pointer and the table: game_build.h (0x27175D0 and 0x2681990 in AMS2AVX.exe 1.6.9.96).
    constexpr size_t kEntrySize = 0x80, kEntryTagCount = 0x18, kEntryTags = 0x20, kTagSize = 16;
    constexpr uint32_t kMaxEntries = 4096;

    int filter(unsigned long code)
    {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR || code == STATUS_GUARD_PAGE_VIOLATION
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    bool copy(void *to, const void *from, size_t n)
    {
        if (reinterpret_cast<uintptr_t>(from) < 0x10000)
            return false;
        __try
        {
            std::memcpy(to, from, n);
            return true;
        }
        __except (filter(GetExceptionCode()))
        {
            pitmod::build_guard::fault(pitmod::build_guard::Feature::tyre_names);
            return false;
        }
    }
    template <class T>
    bool get(const uint8_t *p, size_t off, T *v) { return p != nullptr && copy(v, p + off, sizeof(T)); }

    bool read_text(const char *p, char *out, size_t n)
    {
        if (n == 0)
            return false;
        for (size_t i = 0; i + 1 < n; ++i)
        {
            char ch = 0;
            if (!copy(&ch, p + i, 1))
                return false;
            out[i] = ch;
            if (ch == '\0')
                return i > 0;
        }
        out[n - 1] = '\0';
        return false;   // too long: not a name
    }

    // inline_tags: the tags are in the entry itself (at most 6 fit), else +0x20 points to them.
    bool read_table(const uint8_t *table, bool inline_tags, std::vector<Entry> *out)
    {
        uint32_t count = 0;
        const uint8_t *entries = nullptr;
        if (!get(table, 0, &count) || count == 0 || count > kMaxEntries || !get(table, 8, &entries) || entries == nullptr)
            return false;
        out->assign(count, Entry{});
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t *e = entries + static_cast<size_t>(i) * kEntrySize;
            uint32_t tags = 0;
            if (!get(e, kEntryTagCount, &tags))
                return false;
            if (tags > static_cast<uint32_t>(Entry::kMaxTags) || (inline_tags && kEntryTags + tags * kTagSize > kEntrySize))
                return false;
            const uint8_t *at = e + kEntryTags;
            if (!inline_tags && tags > 0 && (!get(e, kEntryTags, &at) || at == nullptr))
                return false;
            Entry &x = (*out)[i];
            x.tags = static_cast<int>(tags);
            for (uint32_t t = 0; t < tags; ++t)
                if (!get(at, t * kTagSize, &x.tag[t]))
                    return false;
        }
        return true;
    }

    bool has(const Entry &e, uint32_t tag)
    {
        for (int i = 0; i < e.tags; ++i)
            if (e.tag[i] == tag)
                return true;
        return false;
    }
}

uint32_t pitmod::tyre_names::tag_hash(std::string_view s)
{
    uint32_t a = kGolden, b = kGolden, c = 0;
    size_t i = 0, left = s.size();
    for (; left >= 12; i += 12, left -= 12)
    {
        a += big(s, i);
        b += big(s, i + 4);
        c += big(s, i + 8);
        mix(a, b, c);
    }
    c += static_cast<uint32_t>(s.size());
    for (size_t j = 0; j < left; ++j)
    {
        const uint32_t v = lower(s[i + j]);
        if (j < 4)
            a += v << (8 * j);
        else if (j < 8)
            b += v << (8 * (j - 4));
        else
            c += v << (8 * (j - 7));    // the low byte of c holds the length
    }
    mix(a, b, c);
    return c;
}

const char *pitmod::tyre_names::type_name(int id) { return id >= 1 && id <= 6 ? kTypes[id] : ""; }

const char *pitmod::tyre_names::result_name(Result r)
{
    switch (r)
    {
    case Result::unreadable: return "not readable";
    case Result::match: return "the numbers match the names";
    case Result::mismatch: return "the numbers do NOT match the names";
    }
    return "?";
}

Result pitmod::tyre_names::check(uint32_t family, const Entry *entries, size_t count, uint32_t game_mask, uint32_t *names_mask)
{
    *names_mask = 0;
    const uint32_t front = tag_hash("front");
    bool seen = false;            // the car's family has front tyres at all: else the table was not read the way we know it
    for (size_t i = 0; i < count; ++i)
    {
        const Entry &e = entries[i];
        if (!has(e, family) || !has(e, front))
            continue;
        seen = true;
        for (int id = 1; id <= 6; ++id)
            if (has(e, tag_hash(kTypes[id])))
                *names_mask |= 1u << (id - 1);
    }
    if (!seen || *names_mask == 0)
        return Result::unreadable;
    return (game_mask & 0x3Fu) == *names_mask ? Result::match : Result::mismatch;
}

Result pitmod::tyre_names::live_check(uint32_t game_mask, uint32_t *names_mask, char *family, size_t family_size)
{
    *names_mask = 0;
    if (family_size > 0)
        family[0] = '\0';
    if (!build_guard::allows(build_guard::Feature::tyre_names) || std::strcmp(build_guard::identity().exe, "ams2avx.exe") != 0 ||
        !game_build::current().known())
        return Result::unreadable;          // the addresses are those of AMS2AVX.exe
    const auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
    const char *name = nullptr;
    const uint8_t *table = nullptr;
    if (!get(base, game_build::current().family_ptr, &name) || !read_text(name, family, family_size) || !get(base, game_build::current().table_ptr, &table))
        return Result::unreadable;
    const uint32_t fam = tag_hash(family);
    std::vector<Entry> entries;
    for (bool inline_tags : {true, false})
        if (read_table(table, inline_tags, &entries))
        {
            const Result r = check(fam, entries.data(), entries.size(), game_mask, names_mask);
            if (r != Result::unreadable)
                return r;
        }
    return Result::unreadable;
}
