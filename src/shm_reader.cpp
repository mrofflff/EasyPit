#include "shm_reader.h"

#include <atomic>
#include <cstring>
#include <new>

#include "log.h"

using pitmod::ShmReader;

bool ShmReader::try_open()
{
    const ULONGLONG now = GetTickCount64();
    if (now < m_next_open_ms)
        return false;
    m_next_open_ms = now + 2000;

    HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, ams2::kMapName);
    if (map == nullptr)
    {
        if (!m_logged_missing)
        {
            m_logged_missing = true;
            log::line("Shared memory: $pcars2$ not available yet (error %lu); is Shared Memory set to Project CARS 2 in the game options? Retrying every 2 s.",
                GetLastError());
        }
        return false;
    }

    auto *view = static_cast<const ams2::SharedMemory *>(MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0));
    if (view == nullptr)
    {
        log::line("Shared memory: MapViewOfFile failed (error %lu)", GetLastError());
        CloseHandle(map);
        return false;
    }

    // The mapping must be at least as large as the struct we copy, or we would read past its end.
    MEMORY_BASIC_INFORMATION mbi = {};
    if (VirtualQuery(view, &mbi, sizeof(mbi)) == 0 || mbi.RegionSize < sizeof(ams2::SharedMemory))
    {
        log::line("Shared memory: mapping is %zu bytes, smaller than SharedMemory (%zu); not reading it",
            static_cast<size_t>(mbi.RegionSize), sizeof(ams2::SharedMemory));
        UnmapViewOfFile(view);
        CloseHandle(map);
        m_next_open_ms = now + 30000;
        m_too_small = true;
        return false;
    }

    if (m_snap == nullptr)
        m_snap = new (std::nothrow) ams2::SharedMemory();
    if (m_snap == nullptr)
    {
        UnmapViewOfFile(view);
        CloseHandle(map);
        return false;
    }

    m_map = map;
    m_view = view;
    m_too_small = false;
    log::line("Shared memory: opened $pcars2$ (region %zu bytes, SharedMemory %zu bytes, header v%d)",
        static_cast<size_t>(mbi.RegionSize), sizeof(ams2::SharedMemory), static_cast<int>(ams2::SHARED_MEMORY_VERSION));
    return true;
}

ShmReader::Status ShmReader::read()
{
    if (m_view == nullptr && !try_open())
        return m_status = Status::no_map;

    const volatile unsigned int *seq = &m_view->mSequenceNumber;
    for (int attempt = 0; attempt < 16; ++attempt)
    {
        const unsigned int s1 = *seq;
        if (s1 & 1u)
        {
            ++m_retries;
            YieldProcessor();
            continue;
        }
        std::atomic_thread_fence(std::memory_order_acquire);
        std::memcpy(m_snap, m_view, sizeof(ams2::SharedMemory));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (*seq != s1)
        {
            ++m_retries;
            continue;
        }

        m_have_snap = true;
        ++m_reads_ok;
        if (m_snap->mVersion != ams2::SHARED_MEMORY_VERSION)
        {
            if (!m_logged_version)
            {
                m_logged_version = true;
                log::line("Shared memory: game reports version %u, mod was built for %d; mod stays passive",
                    m_snap->mVersion, static_cast<int>(ams2::SHARED_MEMORY_VERSION));
            }
            return m_status = Status::version_mismatch;
        }
        return m_status = Status::ok;
    }

    ++m_reads_torn;
    return m_status = Status::torn;
}

void ShmReader::close()
{
    if (m_view != nullptr)
        UnmapViewOfFile(m_view);
    if (m_map != nullptr)
        CloseHandle(m_map);
    m_view = nullptr;
    m_map = nullptr;
    delete m_snap;
    m_snap = nullptr;
    m_have_snap = false;
}
