#include "recorder.h"

#include <cstddef>
#include <share.h>

#include "log.h"

using pitmod::Recorder;

namespace
{
    struct FileHeader
    {
        char magic[8];
        uint32_t format;
        uint32_t struct_size;
        uint32_t shm_version;
        uint32_t period_ms;
    };
    struct RecordHeader
    {
        uint64_t ms;
        uint32_t reason;
        uint32_t reserved;
    };
    static_assert(sizeof(FileHeader) == 24 && sizeof(RecordHeader) == 16);

    std::string narrow(const std::wstring &w)
    {
        std::string s;
        for (wchar_t c : w)
            s += (c < 128) ? static_cast<char>(c) : '?';
        return s;
    }
}

bool Recorder::start(const std::wstring &folder)
{
    stop();
    CreateDirectoryW(folder.c_str(), nullptr); // fine if it already exists

    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t stem[64];
    swprintf_s(stem, L"shm_%04u%02u%02u_%02u%02u%02u", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::wstring base = folder + L"\\" + stem;

    m_file = _wfsopen((base + L".bin").c_str(), L"wb", _SH_DENYWR);
    if (m_file == nullptr)
    {
        log::line("Recorder: cannot create %s.bin", narrow(base).c_str());
        return false;
    }
    m_buffer = new char[1 << 20];
    setvbuf(m_file, m_buffer, _IOFBF, 1 << 20);

    const FileHeader h = { { 'A', 'M', 'S', '2', 'S', 'H', 'M', '1' }, 1, static_cast<uint32_t>(sizeof(ams2::SharedMemory)),
        static_cast<uint32_t>(ams2::SHARED_MEMORY_VERSION), kPeriodMs };
    std::fwrite(&h, sizeof(h), 1, m_file);
    m_bytes = sizeof(h);
    m_records = 0;
    m_start_ms = m_last_flush_ms = GetTickCount64();
    m_last_ms = 0;
    m_name = narrow(std::wstring(stem)) + ".bin";
    write_sidecar(base + L".json");
    log::line("Recorder: started %s (%zu bytes per record, every %u ms + on changes)", m_name.c_str(),
        sizeof(ams2::SharedMemory) + sizeof(RecordHeader), kPeriodMs);
    return true;
}

void Recorder::stop()
{
    if (m_file != nullptr)
    {
        std::fclose(m_file);
        log::line("Recorder: stopped %s, %llu records, %.1f MB", m_name.c_str(),
            static_cast<unsigned long long>(m_records), static_cast<double>(m_bytes) / (1024.0 * 1024.0));
    }
    m_file = nullptr;
    delete[] m_buffer;
    m_buffer = nullptr;
}

void Recorder::sample(const ams2::SharedMemory &sm, bool force)
{
    if (m_file == nullptr)
        return;
    const ULONGLONG now = GetTickCount64();
    if (!force && m_records != 0 && now - m_last_ms < kPeriodMs)
        return;
    m_last_ms = now;

    const RecordHeader r = { now - m_start_ms, force ? 2u : 1u, 0u };
    if (std::fwrite(&r, sizeof(r), 1, m_file) != 1 || std::fwrite(&sm, sizeof(sm), 1, m_file) != 1)
    {
        log::line("Recorder: write failed (disk full?), stopping");
        stop();
        return;
    }
    ++m_records;
    m_bytes += sizeof(r) + sizeof(sm);

    if (now - m_last_flush_ms >= 1000)
    {
        m_last_flush_ms = now;
        std::fflush(m_file);
    }
}

void Recorder::write_sidecar(const std::wstring &path)
{
    FILE *f = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
    if (f == nullptr)
        return;
    using ams2::SharedMemory;
#define PITMOD_OFF(field) std::fprintf(f, "    \"%s\": %zu,\n", #field, offsetof(SharedMemory, field))
    std::fprintf(f, "{\n  \"format\": 1,\n  \"struct_size\": %zu,\n  \"shm_version\": %d,\n  \"period_ms\": %u,\n",
        sizeof(SharedMemory), static_cast<int>(ams2::SHARED_MEMORY_VERSION), kPeriodMs);
    std::fprintf(f, "  \"participant_info_size\": %zu,\n  \"participant_laps_completed\": %zu,\n  \"participant_current_lap\": %zu,\n",
        sizeof(ams2::ParticipantInfo), offsetof(ams2::ParticipantInfo, mLapsCompleted), offsetof(ams2::ParticipantInfo, mCurrentLap));
    std::fprintf(f, "  \"offsets\": {\n");
    PITMOD_OFF(mVersion);
    PITMOD_OFF(mGameState);
    PITMOD_OFF(mSessionState);
    PITMOD_OFF(mRaceState);
    PITMOD_OFF(mViewedParticipantIndex);
    PITMOD_OFF(mNumParticipants);
    PITMOD_OFF(mParticipantInfo);
    PITMOD_OFF(mCarName);
    PITMOD_OFF(mLapsInEvent);
    PITMOD_OFF(mTrackLocation);
    PITMOD_OFF(mLastLapTime);
    PITMOD_OFF(mCurrentTime);
    PITMOD_OFF(mEventTimeRemaining);
    PITMOD_OFF(mPitMode);
    PITMOD_OFF(mPitSchedule);
    PITMOD_OFF(mFuelLevel);
    PITMOD_OFF(mFuelCapacity);
    PITMOD_OFF(mSpeed);
    PITMOD_OFF(mRainDensity);
    PITMOD_OFF(mSequenceNumber);
    PITMOD_OFF(mNationalities);
    PITMOD_OFF(mTyreCompound);
    PITMOD_OFF(mSessionDuration);
    PITMOD_OFF(mSessionAdditionalLaps);
    PITMOD_OFF(mJoyPad0);
    PITMOD_OFF(mDPad);
    std::fprintf(f, "    \"mSessionIsPrivate\": %zu\n  }\n}\n", offsetof(SharedMemory, mSessionIsPrivate));
#undef PITMOD_OFF
    std::fclose(f);
}
