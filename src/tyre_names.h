// EasyPit: checks the game's tyre numbers by their names (U5 of the update plan).
//
// The mod tells the game a tyre by its number: 1 Hard, 2 Medium, 3 Soft, 4 Intermediate, 5 Wet, 6 Extreme (dev notes, Step 5). A game
// update could change those numbers. The game's tyre table has the names: every tyre file has tags, the car's tyre family, "front"
// or "rear", and the kind ("soft", "wet", ...). A number is right for this car if the game allows it (its own mask) exactly when the
// table has a front tyre of the car's family with that name. So, once per car:
//   match       the numbers are right, the mod sets tyres by number as before;
//   mismatch    the table was read and the names say other numbers: the tyre pick is switched off (build guard), the menu says so;
//   unreadable  the table could not be read the way we know it: in a known build the numbers are used (they were checked for it),
//               in any other build nothing is set anyway.
// Where it is (AMS2AVX.exe 1.6.9.96, dev notes 2026-12-12): family name char* at [exe+0x27175D0]; table T = [exe+0x2681990], count at
// T+0, entries at [T+8], 0x80 bytes each, tag count at +0x18, tags (16 bytes, hash first) at +0x20. Tag hash: the game's 0xC5E920.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace pitmod::tyre_names
{
    // The game's tag hash: Bob Jenkins' lookup2, initval 0, lower case, 12-byte blocks big-endian, the rest little-endian.
    uint32_t tag_hash(std::string_view text);
    const char *type_name(int id);           // "hard" .. "extreme" for 1 .. 6, else ""

    struct Entry
    {
        static constexpr int kMaxTags = 16;
        int tags = 0;
        uint32_t tag[kMaxTags] = {};
    };

    enum class Result : uint8_t { unreadable, match, mismatch };
    const char *result_name(Result r);

    // game_mask: bit (id - 1) for every tyre the game allows this car (None and Auto left out). names_mask: the same from the names.
    Result check(uint32_t family, const Entry *entries, size_t count, uint32_t game_mask, uint32_t *names_mask);

    // Live game: reads the car's tyre family and the table (guarded), and checks. Only call when the build guard allows tyre_names.
    Result live_check(uint32_t game_mask, uint32_t *names_mask, char *family, size_t family_size);
}
