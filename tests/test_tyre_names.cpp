// Offline tests for the tyre number check by name (src/tyre_names.h).
#include "tyre_names.h"

#include <cstdio>
#include <vector>

namespace
{
    int g_checks = 0, g_failed = 0;
#define CHECK(cond)                                                                    \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
        if (!(cond))                                                                   \
        {                                                                              \
            ++g_failed;                                                                \
            std::printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);              \
        }                                                                              \
    } while (0)

    using namespace pitmod::tyre_names;

    Entry entry(std::initializer_list<const char *> tags)
    {
        Entry e;
        for (const char *t : tags)
            e.tag[e.tags++] = tag_hash(t);
        return e;
    }

    // The hashes read from the game's table (dev notes, Step 5).
    void hashes()
    {
        CHECK(tag_hash("soft") == 0xC0BB449Bu && tag_hash("medium") == 0x4110C26Bu && tag_hash("hard") == 0x4EAC9FAEu);
        CHECK(tag_hash("wet") == 0xF5A3FA05u && tag_hash("front") == 0x9657F82Au && tag_hash("rear") == 0x6C96A366u);
        CHECK(tag_hash("gte_standard") == 0xC7159FD6u);           // 12 bytes: one full block, read big-endian
        CHECK(tag_hash("GTE_Standard") == tag_hash("gte_standard"));   // lower case
        CHECK(tag_hash("GT3_GEN2_STANDARD") == tag_hash("gt3_gen2_standard") && tag_hash("gt3_gen2_standard") != tag_hash("gte_standard"));
        CHECK(std::string_view(type_name(1)) == "hard" && std::string_view(type_name(6)) == "extreme" && *type_name(0) == '\0' && *type_name(7) == '\0');
    }

    void checks()
    {
        // The Porsche 911 RSR (gte_standard): Hard, Medium, Soft, Wet; game mask 0x17 (dev notes). The 992 GT3 R: Soft, Wet = 0x14.
        const std::vector<Entry> table = {
            entry({"gte_standard", "front", "hard"}), entry({"gte_standard", "rear", "hard"}),
            entry({"gte_standard", "front", "medium"}), entry({"gte_standard", "front", "soft"}),
            entry({"gte_standard", "front", "wet"}), entry({"gte_standard", "rear", "intermediate"}),   // rear only: not offered
            entry({"gt3_gen2_standard", "front", "soft"}), entry({"gt3_gen2_standard", "front", "wet"}),
            entry({"formula", "front", "extreme"}),
        };
        uint32_t names = 0;
        CHECK(check(tag_hash("gte_standard"), table.data(), table.size(), 0x17, &names) == Result::match && names == 0x17);
        CHECK(check(tag_hash("GT3_GEN2_STANDARD"), table.data(), table.size(), 0x14, &names) == Result::match && names == 0x14);
        CHECK(check(tag_hash("gte_standard"), table.data(), table.size(), 0x17 | 0x40, &names) == Result::match);   // Auto's bit is left out

        // A game update moves the numbers: the names say Soft = 3, Wet = 5, the game now allows 3 and 4.
        CHECK(check(tag_hash("gt3_gen2_standard"), table.data(), table.size(), 0x0C, &names) == Result::mismatch && names == 0x14);
        CHECK(check(tag_hash("gte_standard"), table.data(), table.size(), 0x0F, &names) == Result::mismatch);

        // The table could not be read the way we know it: never a mismatch, the build decides.
        CHECK(check(tag_hash("some_other_family"), table.data(), table.size(), 0x14, &names) == Result::unreadable && names == 0);
        CHECK(check(tag_hash("gte_standard"), nullptr, 0, 0x17, &names) == Result::unreadable);
        const std::vector<Entry> no_kinds = {entry({"gte_standard", "front"})};
        CHECK(check(tag_hash("gte_standard"), no_kinds.data(), no_kinds.size(), 0x17, &names) == Result::unreadable);
    }
}

int main()
{
    hashes();
    checks();
    std::printf("tyre_names: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
