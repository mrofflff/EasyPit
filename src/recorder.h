// EasyPit: records shared-memory snapshots to a file for offline tests (Step 7 fuel model, Step 4 menu).
//
// One file per on-track session: <add-on folder>\EasyPit_recordings\shm_YYYYMMDD_HHMMSS.bin
// plus a .json sidecar with the struct size and the offsets of the fields the tools read.
// Format (little endian):
//   header  : char magic[8] = "AMS2SHM1", uint32 format = 1, uint32 struct_size, uint32 shm_version, uint32 period_ms
//   records : uint64 ms_since_start, uint32 reason (1 = periodic, 2 = state change), uint32 reserved,
//             then struct_size bytes = one ams2::SharedMemory copy
// Written at 5 Hz plus one record on every game/session/pit/D-pad change (about 6 MB per minute).
#pragma once

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <string>

#include "ams2_shm.h"

namespace pitmod
{
    class Recorder
    {
    public:
        ~Recorder() { stop(); }

        bool start(const std::wstring &folder);
        void stop();
        // Writes a record if the period elapsed or force is set (state change).
        void sample(const ams2::SharedMemory &sm, bool force);

        bool recording() const { return m_file != nullptr; }
        const std::string &file_name() const { return m_name; }
        uint64_t records() const { return m_records; }
        uint64_t bytes() const { return m_bytes; }

        static constexpr uint32_t kPeriodMs = 200;

    private:
        void write_sidecar(const std::wstring &path);

        FILE *m_file = nullptr;
        char *m_buffer = nullptr;
        std::string m_name;
        ULONGLONG m_start_ms = 0, m_last_ms = 0, m_last_flush_ms = 0;
        uint64_t m_records = 0, m_bytes = 0;
    };
}
