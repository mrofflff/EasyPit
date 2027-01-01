#include "pit_signals.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "build_guard.h"
#include "game_build.h"
#include "log.h"

using namespace pitmod::pit_signals;

namespace
{
    // The game builds this was checked on, each with its code bytes (read from the file, not typed) and the track map's place.
    struct Build
    {
        const char *name;
        size_t track;
        pitmod::game_build::Check checks[12];
    };
    const Build kBuilds[] = {
        {"1.7.0.25", 0x27C0A40, {
            {0x66A6D0, 24, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0x81, 0x24, 0x2C, 0x00, 0x00, 0x48, 0x8B, 0xF9}},   // state +0x2C24
            {0x66623D, 24, {0x48, 0x8D, 0x4C, 0x24, 0x70, 0xE8, 0x19, 0x5F, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2A, 0x00, 0x00, 0xE8, 0x0A, 0x06, 0x00}},   // copy B +0x2A20
            {0x66626C, 24, {0xE8, 0xEF, 0x5E, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2B, 0x00, 0x00, 0xE8, 0xE0, 0x05, 0x00, 0x00, 0x83, 0xCD, 0xFF, 0x41}},   // copy A +0x2B20
            {0x102C2EB, 24, {0xC6, 0x83, 0x80, 0x00, 0x00, 0x00, 0x01, 0x41, 0x8B, 0x4F, 0x70, 0xE8, 0xE5, 0xFC, 0xFF, 0xFF, 0x85, 0xC0, 0x41, 0x0F, 0x94, 0xC1, 0x3D, 0xE8}},  // valid +0x80
            {0x102C301, 24, {0x3D, 0xE8, 0x03, 0x00, 0x00, 0x44, 0x88, 0x8B, 0x81, 0x00, 0x00, 0x00, 0x0F, 0x9D, 0xC1, 0x3D, 0xE7, 0x03, 0x00, 0x00, 0x88, 0x8B, 0x82, 0x00}},  // main +0x81
            {0x102C31E, 24, {0x83, 0xF8, 0x01, 0x88, 0x93, 0x83, 0x00, 0x00, 0x00, 0x41, 0x0F, 0x94, 0xC0, 0x44, 0x88, 0x83, 0x84, 0x00, 0x00, 0x00, 0x45, 0x84, 0xC9, 0x75}},  // path 1 = pit lane +0x84
            {0x666882, 24, {0x8B, 0x42, 0x70, 0x39, 0x41, 0x70, 0x74, 0x03, 0x89, 0x41, 0x70, 0x8B, 0x42, 0x78, 0xC5, 0xFA, 0x10, 0x42, 0x7C, 0x39, 0x41, 0x78, 0x74, 0x03}},   // path +0x70, segment +0x78
            {0x67B114, 24, {0xF0, 0x83, 0x89, 0xA0, 0x12, 0x00, 0x00, 0x10, 0x83, 0x89, 0x24, 0x5A, 0x00, 0x00, 0x02, 0xC3, 0xF0, 0x83, 0xA1, 0xA0, 0x12, 0x00, 0x00, 0xEF}},   // in pits +0x12A0
            {0xA82EAE, 24, {0x80, 0xBE, 0x8D, 0x0B, 0x00, 0x00, 0x00, 0x74, 0x07, 0xBB, 0x05, 0x00, 0x00, 0x00, 0xEB, 0x30, 0x49, 0x8B, 0x07, 0xF6, 0x80, 0xE8, 0x45, 0x00}},   // limiter, too fast +0x45E8
            // The track map: its getter, the pit nodes, the node count and list, and the walk back along the pit road.
            {0x67B515, 24, {0x8B, 0x04, 0x0A, 0x39, 0x05, 0xE6, 0x54, 0x14, 0x02, 0x7F, 0x0C, 0x48, 0x8D, 0x05, 0x19, 0x55, 0x14, 0x02, 0x48, 0x83, 0xC4, 0x28, 0xC3, 0x48}},
            {0xA84EBE, 24, {0x48, 0x8D, 0x1D, 0x23, 0xC6, 0xD3, 0x01, 0x41, 0xBE, 0x04, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x3D, 0x1E, 0xC6, 0xD3, 0x01, 0x0F, 0x1F, 0x40, 0x00}},
            {0x105E0EB, 24, {0x3B, 0xB0, 0x14, 0x01, 0x00, 0x00, 0x7D, 0x0E, 0x48, 0x69, 0xDE, 0x60, 0x01, 0x00, 0x00, 0x48, 0x03, 0x98, 0x20, 0x01, 0x00, 0x00, 0x48, 0x85}},
        }},
        {"1.7.1.0", 0x27C2A40, {
            {0x66C040, 24, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0x81, 0x24, 0x2C, 0x00, 0x00, 0x48, 0x8B, 0xF9}},   // state +0x2C24
            {0x667BAD, 24, {0x48, 0x8D, 0x4C, 0x24, 0x70, 0xE8, 0x99, 0x65, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2A, 0x00, 0x00, 0xE8, 0x0A, 0x06, 0x00}},   // copy B +0x2A20
            {0x667BDC, 24, {0xE8, 0x6F, 0x65, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2B, 0x00, 0x00, 0xE8, 0xE0, 0x05, 0x00, 0x00, 0x83, 0xCD, 0xFF, 0x41}},   // copy A +0x2B20
            {0x102E2DB, 24, {0xC6, 0x83, 0x80, 0x00, 0x00, 0x00, 0x01, 0x41, 0x8B, 0x4F, 0x70, 0xE8, 0xE5, 0xFC, 0xFF, 0xFF, 0x85, 0xC0, 0x41, 0x0F, 0x94, 0xC1, 0x3D, 0xE8}},  // valid +0x80
            {0x102E2F1, 24, {0x3D, 0xE8, 0x03, 0x00, 0x00, 0x44, 0x88, 0x8B, 0x81, 0x00, 0x00, 0x00, 0x0F, 0x9D, 0xC1, 0x3D, 0xE7, 0x03, 0x00, 0x00, 0x88, 0x8B, 0x82, 0x00}},  // main +0x81
            {0x102E30E, 24, {0x83, 0xF8, 0x01, 0x88, 0x93, 0x83, 0x00, 0x00, 0x00, 0x41, 0x0F, 0x94, 0xC0, 0x44, 0x88, 0x83, 0x84, 0x00, 0x00, 0x00, 0x45, 0x84, 0xC9, 0x75}},  // path 1 = pit lane +0x84
            {0x6681F2, 24, {0x8B, 0x42, 0x70, 0x39, 0x41, 0x70, 0x74, 0x03, 0x89, 0x41, 0x70, 0x8B, 0x42, 0x78, 0xC5, 0xFA, 0x10, 0x42, 0x7C, 0x39, 0x41, 0x78, 0x74, 0x03}},   // path +0x70, segment +0x78
            {0x67CA84, 24, {0xF0, 0x83, 0x89, 0xA0, 0x12, 0x00, 0x00, 0x10, 0x83, 0x89, 0x24, 0x5A, 0x00, 0x00, 0x02, 0xC3, 0xF0, 0x83, 0xA1, 0xA0, 0x12, 0x00, 0x00, 0xEF}},   // in pits +0x12A0
            {0xA84BBE, 24, {0x80, 0xBE, 0x8D, 0x0B, 0x00, 0x00, 0x00, 0x74, 0x07, 0xBB, 0x05, 0x00, 0x00, 0x00, 0xEB, 0x30, 0x49, 0x8B, 0x07, 0xF6, 0x80, 0xE8, 0x45, 0x00}},   // limiter, too fast +0x45E8
            // The track map: its getter, the pit nodes, the node count and list, and the walk back along the pit road.
            {0x67CE85, 24, {0x8B, 0x04, 0x0A, 0x39, 0x05, 0x72, 0x68, 0x14, 0x02, 0x7F, 0x0C, 0x48, 0x8D, 0x05, 0xA9, 0x5B, 0x14, 0x02, 0x48, 0x83, 0xC4, 0x28, 0xC3, 0x48}},
            {0xA86BCE, 24, {0x48, 0x8D, 0x1D, 0x13, 0xC9, 0xD3, 0x01, 0x41, 0xBE, 0x04, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x3D, 0x0E, 0xC9, 0xD3, 0x01, 0x0F, 0x1F, 0x40, 0x00}},
            {0x10600DB, 24, {0x3B, 0xB0, 0x14, 0x01, 0x00, 0x00, 0x7D, 0x0E, 0x48, 0x69, 0xDE, 0x60, 0x01, 0x00, 0x00, 0x48, 0x03, 0x98, 0x20, 0x01, 0x00, 0x00, 0x48, 0x85}},
        }},
        {"1.7.1.1", 0x27C2A40, {
            {0x66C060, 24, {0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x8B, 0x81, 0x24, 0x2C, 0x00, 0x00, 0x48, 0x8B, 0xF9}},   // state +0x2C24
            {0x667BCD, 24, {0x48, 0x8D, 0x4C, 0x24, 0x70, 0xE8, 0x99, 0x65, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2A, 0x00, 0x00, 0xE8, 0x0A, 0x06, 0x00}},   // copy B +0x2A20
            {0x667BFC, 24, {0xE8, 0x6F, 0x65, 0x9C, 0x00, 0x48, 0x8B, 0xD0, 0x48, 0x8D, 0x8F, 0x20, 0x2B, 0x00, 0x00, 0xE8, 0xE0, 0x05, 0x00, 0x00, 0x83, 0xCD, 0xFF, 0x41}},   // copy A +0x2B20
            {0x102E2FB, 24, {0xC6, 0x83, 0x80, 0x00, 0x00, 0x00, 0x01, 0x41, 0x8B, 0x4F, 0x70, 0xE8, 0xE5, 0xFC, 0xFF, 0xFF, 0x85, 0xC0, 0x41, 0x0F, 0x94, 0xC1, 0x3D, 0xE8}},  // valid +0x80
            {0x102E311, 24, {0x3D, 0xE8, 0x03, 0x00, 0x00, 0x44, 0x88, 0x8B, 0x81, 0x00, 0x00, 0x00, 0x0F, 0x9D, 0xC1, 0x3D, 0xE7, 0x03, 0x00, 0x00, 0x88, 0x8B, 0x82, 0x00}},  // main +0x81
            {0x102E32E, 24, {0x83, 0xF8, 0x01, 0x88, 0x93, 0x83, 0x00, 0x00, 0x00, 0x41, 0x0F, 0x94, 0xC0, 0x44, 0x88, 0x83, 0x84, 0x00, 0x00, 0x00, 0x45, 0x84, 0xC9, 0x75}},  // path 1 = pit lane +0x84
            {0x668212, 24, {0x8B, 0x42, 0x70, 0x39, 0x41, 0x70, 0x74, 0x03, 0x89, 0x41, 0x70, 0x8B, 0x42, 0x78, 0xC5, 0xFA, 0x10, 0x42, 0x7C, 0x39, 0x41, 0x78, 0x74, 0x03}},   // path +0x70, segment +0x78
            {0x67CAA4, 24, {0xF0, 0x83, 0x89, 0xA0, 0x12, 0x00, 0x00, 0x10, 0x83, 0x89, 0x24, 0x5A, 0x00, 0x00, 0x02, 0xC3, 0xF0, 0x83, 0xA1, 0xA0, 0x12, 0x00, 0x00, 0xEF}},   // in pits +0x12A0
            {0xA84BDE, 24, {0x80, 0xBE, 0x8D, 0x0B, 0x00, 0x00, 0x00, 0x74, 0x07, 0xBB, 0x05, 0x00, 0x00, 0x00, 0xEB, 0x30, 0x49, 0x8B, 0x07, 0xF6, 0x80, 0xE8, 0x45, 0x00}},   // limiter, too fast +0x45E8
            // The track map: its getter, the pit nodes, the node count and list, and the walk back along the pit road.
            {0x67CEA5, 24, {0x8B, 0x04, 0x0A, 0x39, 0x05, 0x52, 0x68, 0x14, 0x02, 0x7F, 0x0C, 0x48, 0x8D, 0x05, 0x89, 0x5B, 0x14, 0x02, 0x48, 0x83, 0xC4, 0x28, 0xC3, 0x48}},
            {0xA86BEE, 24, {0x48, 0x8D, 0x1D, 0xF3, 0xC8, 0xD3, 0x01, 0x41, 0xBE, 0x04, 0x00, 0x00, 0x00, 0x4C, 0x8D, 0x3D, 0xEE, 0xC8, 0xD3, 0x01, 0x0F, 0x1F, 0x40, 0x00}},
            {0x10600FB, 24, {0x3B, 0xB0, 0x14, 0x01, 0x00, 0x00, 0x7D, 0x0E, 0x48, 0x69, 0xDE, 0x60, 0x01, 0x00, 0x00, 0x48, 0x03, 0x98, 0x20, 0x01, 0x00, 0x00, 0x48, 0x85}},
        }},
    };

    // The running build's; nullptr on any other.
    const Build *build()
    {
        const pitmod::game_build::Addresses &a = pitmod::game_build::current();
        for (const Build &b : kBuilds)
            if (a.known() && std::strcmp(a.build, b.name) == 0)
                return &b;
        return nullptr;
    }
    // The track map of the running build; nullptr (every guarded read fails) on any other.
    const uint8_t *track_of(const uint8_t *base)
    {
        const Build *b = build();
        return b != nullptr ? base + b->track : nullptr;
    }

    constexpr size_t kCarA = 0x2B20, kCarB = 0x2A20, kCarState = 0x2C24, kCarFlags = 0x12A0, kCarWarning = 0x45E8, kCarLimiter = 0x254D, kCarPhysicsOk = 0x19B0;
    constexpr size_t kTrackNodes = 0x114, kTrackList = 0x120, kTrackOther = 0xAA8, kTrackLine = 0xAB0;
    constexpr size_t kNodeSize = 0x160, kNodeBranch = 0x54, kNodeIndex = 0x68, kNodePrevious = 0x120;

    int g_state = 0;             // 0 = not checked, 1 = known version, -1 = another version
    int g_faults = 0;            // own count: a mistake here must not switch the rain forecast off

    int filter(unsigned long code)
    {
        return code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR || code == STATUS_GUARD_PAGE_VIOLATION
            ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH;
    }

    bool copy(void *to, const uint8_t *from, size_t n)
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
            ++g_faults;
            return false;
        }
    }
    template <class T>
    bool get(const uint8_t *p, size_t off, T *v) { return p != nullptr && copy(v, p + off, sizeof(T)); }

    bool read_path(const uint8_t *car, size_t off, int *v, int *segment)
    {
        uint8_t flags[9] = {};
        int path = 0, seg = 0;
        if (!copy(flags, car + off + 0x80, sizeof(flags)) || !get(car, off + 0x70, &path) || !get(car, off + 0x78, &seg))
            return false;
        // +0x80 valid, +0x81 main, +0x82 1000 and up, +0x83 999, +0x84 pit lane, +0x85 pit spot, +0x86 to +0x88 from the track's node
        const int order[9] = {0, 1, 4, 5, 2, 3, 6, 7, 8};
        for (int i = 0; i < 9; ++i)
            v[i] = flags[order[i]];
        v[9] = path;
        if (segment != nullptr)
            *segment = seg;
        return true;
    }

}

bool pitmod::pit_signals::verify(const uint8_t *image, size_t image_size)
{
    const Build *b = build();
    if (b == nullptr)
        return false;
    for (const pitmod::game_build::Check &c : b->checks)
        if (c.rva + size_t{24} > image_size || !pitmod::build_guard::same_bytes(image + c.rva, c.bytes, c.size))
            return false;
    return true;
}

Values pitmod::pit_signals::read(const uint8_t *base)
{
    Values r;
    const uint8_t *car = nullptr;
    uint8_t physics = 0, limiter_on = 0;
    uint32_t flags = 0, warning = 0;
    if (!get(base + pitmod::game_build::current().drivers, 0xF40, &car) || car == nullptr || !get(car, kCarPhysicsOk, &physics) || physics == 0)
        return r;
    if (!read_path(car, kCarA, r.v + a_valid, &r.segment) || !read_path(car, kCarB, r.v + b_valid, nullptr) || !get(car, kCarState, &r.v[state]) ||
        !get(car, kCarFlags, &flags) || !get(car, kCarWarning, &warning) || !get(car, kCarLimiter, &limiter_on))
        return r;
    r.v[in_pits] = (flags & 0x10) != 0;
    r.v[too_fast] = (warning & 2) != 0;
    r.v[limiter] = limiter_on;
    r.ok = true;
    return r;
}

Road pitmod::pit_signals::read_road(const uint8_t *base)
{
    Road r;
    const uint8_t *track = track_of(base), *list = nullptr;
    if (track == nullptr)
        return r;
    int other[2] = {-1, -1}, line[2] = {-1, -1};
    if (!get(track, kTrackNodes, &r.nodes) || !get(track, kTrackList, &list) || !copy(other, track + kTrackOther, sizeof(other)) || !copy(line, track + kTrackLine, sizeof(line)))
        return r;
    for (int i = 0; i < 2; ++i)                     // as the HUD does: the last one that is set
    {
        r.other = other[i] != -1 ? other[i] : r.other;
        r.line = line[i] != -1 ? line[i] : r.line;
    }
    if (list == nullptr || r.nodes <= 0 || r.nodes > 1000000 || r.line < 0 || r.line >= r.nodes)
        return r;
    const uint8_t *node = list + kNodeSize * static_cast<size_t>(r.line);
    if (!get(node, kNodeBranch, &r.branch) || !copy(r.line_at, node, sizeof(r.line_at)))
        return r;
    std::memcpy(r.start_at, r.line_at, sizeof(r.start_at));
    while (r.branch != 0 && r.steps < r.nodes)
    {
        const uint8_t *previous = nullptr;
        int index = 0, branch = 0;
        float at[3] = {};
        if (!get(node, kNodePrevious, &previous))
            return r;
        if (previous == nullptr)
            break;
        if (!get(previous, kNodeIndex, &index) || !get(previous, kNodeBranch, &branch) || !copy(at, previous, sizeof(at)))
            return r;
        if (index == r.line || index == r.other || branch != r.branch)
            break;
        const float dx = at[0] - r.start_at[0], dy = at[1] - r.start_at[1], dz = at[2] - r.start_at[2];
        r.length += std::sqrt(dx * dx + dy * dy + dz * dz);
        std::memcpy(r.start_at, at, sizeof(at));
        node = previous;
        ++r.steps;
    }
    r.ok = std::isfinite(r.length);
    return r;
}

Map pitmod::pit_signals::read_map(const uint8_t *base)
{
    Map m;
    const Road r = read_road(base);
    const uint8_t *list = nullptr;
    if (!r.ok || r.nodes > 100000 || !get(track_of(base), kTrackList, &list))
        return m;
    m.nodes.resize(static_cast<size_t>(r.nodes));
    for (size_t i = 0; i < m.nodes.size(); ++i)
    {
        const uint8_t *node = list + kNodeSize * i, *previous = nullptr;
        Node &n = m.nodes[i];
        if (!get(node, kNodeBranch, &n.id) || !copy(n.at, node, sizeof(n.at)) || !get(node, kNodePrevious, &previous))
            return m;
        if (previous >= list && previous < list + kNodeSize * m.nodes.size())
            n.previous = static_cast<int>(static_cast<size_t>(previous - list) / kNodeSize);
        if (!std::isfinite(n.at[0]) || !std::isfinite(n.at[2]))
            return m;
    }
    m.line = r.line;
    m.branch = r.branch;
    m.ok = true;
    return m;
}

std::string pitmod::pit_signals::read_paths(const uint8_t *base)
{
    struct Path
    {
        int id = 0, nodes = 0;
        float from[3] = {}, to[3] = {};
    };
    constexpr size_t kMost = 60;
    std::vector<Path> paths;
    const uint8_t *list = nullptr;
    int nodes = 0;
    if (!get(track_of(base), kTrackNodes, &nodes) || !get(track_of(base), kTrackList, &list) || list == nullptr || nodes <= 0 || nodes > 100000)
        return "no track map";
    for (int i = 0; i < nodes; ++i)
    {
        const uint8_t *node = list + kNodeSize * static_cast<size_t>(i);
        int id = 0;
        float at[3] = {};
        if (!get(node, kNodeBranch, &id) || !copy(at, node, sizeof(at)))
            return "track map not readable";
        size_t k = 0;
        while (k < paths.size() && paths[k].id != id)
            ++k;
        if (k == paths.size())
        {
            if (k == kMost)
                break;
            paths.emplace_back();
            paths[k].id = id;
            std::memcpy(paths[k].from, at, sizeof(at));
        }
        ++paths[k].nodes;
        std::memcpy(paths[k].to, at, sizeof(at));
    }
    std::string s;
    for (const Path &p : paths)
    {
        char t[120];
        std::snprintf(t, sizeof(t), "%sid %d: %d (x %.0f z %.0f to x %.0f z %.0f)", s.empty() ? "" : ", ", p.id, p.nodes, p.from[0], p.from[2], p.to[0], p.to[2]);
        s += t;
    }
    return s;
}

bool pitmod::pit_signals::live_ready()
{
    if (!pitmod::build_guard::allows(pitmod::build_guard::Feature::game_reads) || g_faults >= kMaxFaults)
        return false;
    if (g_state == 0)
    {
        const auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
        g_state = verify(base, nt->OptionalHeader.SizeOfImage) ? 1 : -1;
        pitmod::log::line("Pit road: %s", g_state > 0 ? "game version known, can be read (read only)" : "not the game version this was made for: the repair box waits for the pit entry line");
    }
    return g_state > 0;
}

Values pitmod::pit_signals::live()
{
    if (!live_ready())
        return {};
    const Values v = read(reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr)));
    if (g_faults >= kMaxFaults)
        pitmod::log::line("Pit road: %d unreadable addresses, off until the game is started again", g_faults);
    return v;
}

Road pitmod::pit_signals::live_road()
{
    return live_ready() ? read_road(reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr))) : Road{};
}

Map pitmod::pit_signals::live_map()
{
    return live_ready() ? read_map(reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr))) : Map{};
}

std::string pitmod::pit_signals::live_paths()
{
    return live_ready() ? read_paths(reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr))) : std::string("not known");
}

// ---- RoadMap

namespace
{
    constexpr float kLongestM = 100;                        // nodes further from each other are not one piece of road

    float to_piece(float x, float z, float ax, float az, float bx, float bz, float *t_out = nullptr)
    {
        const float dx = bx - ax, dz = bz - az, n = dx * dx + dz * dz;
        const float t = n > 0 ? std::fmin(1.0f, std::fmax(0.0f, ((x - ax) * dx + (z - az) * dz) / n)) : 0.0f;
        if (t_out != nullptr)
            *t_out = t;
        return std::hypot(x - (ax + t * dx), z - (az + t * dz));
    }
}

const char *pitmod::pit_signals::map_fault(const Map &m)
{
    constexpr float kShortestRoadM = 10, kLongestRoadM = 10000;
    const int count = static_cast<int>(m.nodes.size());
    if (!m.ok)
        return "it can't be read";
    if (m.line < 0 || m.line >= count || m.branch == 0 || m.nodes[static_cast<size_t>(m.line)].id != m.branch)
        return "the pit line is not on a pit road";
    float length = 0;
    int i = m.line, steps = 0;
    for (;; ++steps)
    {
        const Node &n = m.nodes[static_cast<size_t>(i)];
        if (n.previous < 0 || n.previous >= count || n.previous == m.line || m.nodes[static_cast<size_t>(n.previous)].id != m.branch)
            break;                                          // the start of the pit road, or once round to the line (a pit lane may be a loop)
        if (steps >= count)
            return "the pit road never ends";
        const Node &p = m.nodes[static_cast<size_t>(n.previous)];
        const float piece = std::hypot(n.at[0] - p.at[0], n.at[2] - p.at[2]);
        if (!(piece <= kLongestM))
            return "the pit road has a gap";
        length += piece;
        i = n.previous;
    }
    if (length < kShortestRoadM)
        return "no pit road leads to the pit line";
    if (length > kLongestRoadM)
        return "the pit road is far too long";
    for (const Node &n : m.nodes)
        if (n.id == 0 || n.id >= 999)
            return nullptr;
    return "it has no main track";
}

void RoadMap::set(const Map &m)
{
    *this = RoadMap{};
    if (map_fault(m) != nullptr)
        return;
    const int count = static_cast<int>(m.nodes.size());
    std::vector<Piece> track;
    for (const Node &n : m.nodes)
    {
        if (n.id != 0 && n.id < 999)
            continue;
        const Node &p = n.previous >= 0 && n.previous < count ? m.nodes[static_cast<size_t>(n.previous)] : n;
        const bool joined = (p.id == 0 || p.id >= 999) && std::hypot(n.at[0] - p.at[0], n.at[2] - p.at[2]) <= kLongestM;
        const Node &from = joined ? p : n;
        track.push_back({from.at[0], from.at[2], n.at[0], n.at[2], 0});
    }
    m_line_x = m.nodes[static_cast<size_t>(m.line)].at[0];
    m_line_z = m.nodes[static_cast<size_t>(m.line)].at[2];
    const auto apart = [&track](const Node &n) {
        for (const Piece &p : track)
            if (to_piece(n.at[0], n.at[2], p.ax, p.az, p.bx, p.bz) < kApartM)
                return false;
        return true;
    };
    // Back from the line along the pit road.
    float along = 0;
    int i = m.line;
    bool here = apart(m.nodes[static_cast<size_t>(i)]);
    for (int steps = 0; steps < count && along < kZoneM; ++steps)
    {
        const Node &n = m.nodes[static_cast<size_t>(i)];
        if (n.previous < 0 || n.previous >= count || n.previous == m.line)
            break;
        const Node &p = m.nodes[static_cast<size_t>(n.previous)];
        const float length = std::hypot(n.at[0] - p.at[0], n.at[2] - p.at[2]);
        if (p.id != m.branch || length > kLongestM)
            break;
        const bool there = apart(p);
        if (here && there)
        {
            m_road.push_back({p.at[0], p.at[2], n.at[0], n.at[2], along});
            m_length = along + length;
        }
        along += length;
        here = there;
        i = n.previous;
    }
    if (!m_road.empty())
        m_track = std::move(track);
}

bool RoadMap::wrong_at_entry(uint64_t ms, unsigned pit_mode, float x, float z)
{
    if (pit_mode == 0)
    {
        if (m_no_mode_since == 0)
            m_no_mode_since = ms;
        return false;
    }
    const bool entry = pit_mode == 1 && m_no_mode_since != 0 && ms - m_no_mode_since >= kOnTrackMs;
    m_no_mode_since = 0;
    if (!entry || m_road.empty() || std::hypot(x - m_line_x, z - m_line_z) <= kLineOffM)
        return false;
    *this = RoadMap{};
    return true;
}

RoadMap::Near RoadMap::look(float x, float z) const
{
    Near r;
    float t = 0;
    for (const Piece &p : m_road)
    {
        const float d = to_piece(x, z, p.ax, p.az, p.bx, p.bz, &t);
        if (r.road < 0 || d < r.road)
        {
            r.road = d;
            r.to_line = p.to_line + (1 - t) * std::hypot(p.bx - p.ax, p.bz - p.az);
        }
    }
    if (r.road < 0 || r.road > kNearM)
        return {};
    for (const Piece &p : m_track)
    {
        const float d = to_piece(x, z, p.ax, p.az, p.bx, p.bz);
        if (r.track < 0 || d < r.track)
            r.track = d;
    }
    r.on = r.track - r.road >= kNearerM;
    return r;
}

// ---- PitRoad

void PitRoad::start_again()
{
    PitRoad fresh;
    fresh.m_line = m_line;
    fresh.m_mode = m_mode;
    *this = fresh;
}

PitRoad::Place PitRoad::place(const Values &v, bool by_map) const
{
    if (v.v[a_main] != 0)
        return by_map ? Place::way_in : Place::track;
    if (v.v[a_pit_spot] != 0)
        return Place::spot;
    if (v.v[a_pit_lane] == 0)
        return Place::other;
    return m_line >= 0 && v.segment >= 0 && v.segment <= m_line ? Place::way_in : Place::way_out;
}

bool PitRoad::update(uint64_t ms, const Values &v, unsigned pit_mode, bool by_map)
{
    const unsigned mode_before = m_mode;
    m_mode = pit_mode;
    const bool known = v.ok && v.v[a_valid] != 0;
    if (pit_mode > 1)                               // in the box, driving out, garage
    {
        start_again();
        return false;
    }
    if (mode_before > 1)
        start_again();
    if (mode_before == 1 && pit_mode == 0)          // out of the pit lane
        start_again();
    if (!known)
    {
        if (ms - m_known_ms >= kUnknownMs)
            start_again();
        return m_on || pit_mode == 1;
    }
    m_known_ms = ms;
    if (mode_before == 0 && pit_mode == 1 && v.v[a_pit_lane] != 0 && v.segment >= 0 && (m_line < 0 || std::abs(v.segment - m_line) > kLineOff))
        m_line = v.segment;
    if (pit_mode == 1 && (v.v[a_pit_lane] != 0 || v.v[a_pit_spot] != 0))
        m_lane_seen = true;

    const Place now = place(v, by_map && pit_mode == 0);
    if (now != m_place)
    {
        m_place = now;
        m_since_ms = ms;
    }
    if (ms - m_since_ms >= kSettleMs)
    {
        if (now == Place::track)
            m_on = false;
        m_left = now == Place::track && m_lane_seen;
        if (now == Place::way_in && m_armed)
        {
            m_armed = false;
            m_on = true;
            m_from_map = v.v[a_main] != 0;
        }
        else if (now == Place::track || now == Place::way_out || now == Place::other)
            m_armed = true;                         // from anywhere but the way in itself: an oval's track may not be the "main" path
    }
    return m_on || (pit_mode == 1 && !m_left);
}
