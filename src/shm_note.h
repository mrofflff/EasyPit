// EasyPit, v1.1.27: when our page says that the game can't be read (Shared Memory is off in its options, or set to another game).
// Only the rule; tests/test_shm_note.cpp. The text is in tab_draw.h.
#pragma once

#include <cstdint>

namespace pitmod
{
    class ShmNote
    {
    public:
        enum class Look { missing, wrong, readable };        // wrong: another version, or too small
        // The game makes its shared memory 18 to 28 s after we are loaded, so a missing one says nothing before this.
        static constexpr uint64_t kStartMs = 45000;
        static constexpr uint64_t kBadMs = 5000;             // so long without a break, then too
        // Each time the monitor looks. Whether a session is loaded does not matter: the main menu can be read too.
        void update(Look look, uint64_t now)
        {
            if (m_first == 0)
                m_first = now;
            if (look == Look::readable)
            {
                m_bad_since = 0;
                m_seen = true;
            }
            else if (m_bad_since == 0)
                m_bad_since = now;
            m_show = m_bad_since != 0 && now >= m_bad_since + kBadMs && (m_seen || look == Look::wrong || now >= m_first + kStartMs);
        }
        bool show() const { return m_show; }

    private:
        uint64_t m_first = 0, m_bad_since = 0;
        bool m_seen = false, m_show = false;
    };

    // The one yellow line above the tabs. Shared Memory goes first: nothing works without it.
    enum class TopNote { none, shared_memory, no_pit_button };
    constexpr TopNote top_note(bool cant_read, bool leave_early, bool has_pit_button)
    {
        return cant_read ? TopNote::shared_memory : leave_early && !has_pit_button ? TopNote::no_pit_button : TopNote::none;
    }
}
