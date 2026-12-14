#include "core/Profiler.h"

#include <float.h>
#include <windows.h>
#include <mmsystem.h>

Profiler* Profiler::ms_pInstance;

Profiler::Profiler() {
    m_records.reserve(64);
    m_unused44.reserve(64);
#ifdef PIRATES_BUGFIX
    // SetEnabled compares with m_enabled, which nothing has set yet: an optimiser may treat the read as undefined and
    // drop the allocation in Get (found with link-time inlining). Either way the result is disabled.
    m_enabled = false;
#endif
    SetEnabled(false);
    m_paused = false;
    m_unused20 = false;
    m_unused28 = 0;
    m_unused1C = -1.0f;
    m_unused24 = 40.0f;
    m_unused2C = FLT_MAX;
    m_unused30 = -FLT_MAX;
}

void Profiler::Destroy() {
    delete ms_pInstance;
#ifdef PIRATES_BUGFIX
    // Get would hand out the deleted profiler to a section timed after this.
    ms_pInstance = NULL;
#endif
}

void Profiler::Begin(ProfileRecord* record) {
    if (!m_enabled || m_paused) {
        return;
    }
    if (record->m_registered) {
        ++record->m_depth;
        ++record->m_calls;
        if (record->m_depth == 1) {
            record->m_start = (double)timeGetTime();
        }
        return;
    }
    record->m_depth = 1;
    record->m_calls = 1;
    record->m_total = 0.0;
    record->m_start = (double)timeGetTime();
    record->m_childTime = 0.0;
    record->m_openRecords = 0;
    record->m_registered = true;
    m_records.push_back(record);
}

void Profiler::End(ProfileRecord* record) {
    if (!m_enabled || m_paused) {
        return;
    }
    int open = 0;
    if (!record->m_registered) {
        return;
    }
    int parent = -1;
    double now = (double)timeGetTime();
    --record->m_depth;
    if (record->m_parent == -1) {
        for (unsigned int i = 0; i < m_records.size(); i++) {
            if (m_records[i]->m_depth > 0) {
                open++;
                if (parent < 0 || m_records[i]->m_start >= m_records[parent]->m_start) {
                    parent = i;
                }
            }
        }
        record->m_parent = parent;
        record->m_openRecords = open;
        if (parent >= 0) {
            m_records[parent]->m_childTime += now - record->m_start;
        }
    }
    record->m_total += now - record->m_start;
}
