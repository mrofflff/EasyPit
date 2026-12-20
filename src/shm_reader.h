// EasyPit: read-only access to the game's "$pcars2$" shared memory.
//
// The game writes the block once per graphics frame and bumps mSequenceNumber before and after (odd = mid-write).
// read() copies the whole block and only accepts the copy when the sequence number was even and unchanged.
#pragma once

#include <windows.h>
#include <cstdint>

#include "ams2_shm.h"

namespace pitmod
{
    class ShmReader
    {
    public:
        enum class Status { no_map, version_mismatch, torn, ok };

        ShmReader() = default;
        ShmReader(const ShmReader &) = delete;
        ShmReader &operator=(const ShmReader &) = delete;
        ~ShmReader() { close(); }

        // Call once per frame. Opens the mapping lazily (retries every 2 s while the game hasn't created it).
        // On ok, snapshot() holds a consistent copy. On torn, snapshot() keeps the previous good copy.
        Status read();

        const ams2::SharedMemory &snapshot() const { return *m_snap; }
        bool has_snapshot() const { return m_have_snap; }
        Status last_status() const { return m_status; }
        bool too_small() const { return m_too_small; }   // the mapping is smaller than the struct: never read

        // Counters for the debug panel.
        uint64_t reads_ok() const { return m_reads_ok; }
        uint64_t reads_torn() const { return m_reads_torn; }
        uint64_t retries() const { return m_retries; }

        void close();

    private:
        bool try_open();

        HANDLE m_map = nullptr;
        const ams2::SharedMemory *m_view = nullptr;
        ams2::SharedMemory *m_snap = nullptr;   // heap copy (the struct is ~20 KB)
        bool m_have_snap = false;
        Status m_status = Status::no_map;
        ULONGLONG m_next_open_ms = 0;
        bool m_logged_missing = false;
        bool m_logged_version = false;
        bool m_too_small = false;
        uint64_t m_reads_ok = 0, m_reads_torn = 0, m_retries = 0;
    };
}
