#include "terrain/LandscapeStreaming.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>

#include "core/Remarks.h"
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
#include "platform/SdlHost.h"
#endif

Mutex g_landscapeMutex;

static FLandscapeStreamController* s_pStreamController;

// The controller's messages go to the background loader's remark group, through a pointer of this file's own.
static const char* s_streamRemarkGroup = "BackgroundLoader";
// Registered when the program starts, as the original's static initialiser does (the id is not used).
static const char* s_streamRemarkGroupId = RegisterRemarkGroup(s_streamRemarkGroup);

static bool OutputStreamRemarksF(int level, const char* format, ...) {
    if (!g_bOutputRemarks || (level != RL_Always && g_remarkLevels == 0)) {
        return false;
    }
    va_list args;
    va_start(args, format);
    return OutputRemarksVF(s_streamRemarkGroup, level, format, args);
}

enum {
    STREAM_UPDATE_SLOW_MS = 35,  // an Update longer than this reports where the time went
    STREAM_MAPS_RETRY_MS = 10,
    STREAM_CELLS_MAPS_WAIT_MS = 30,
    STREAM_THREAD_IDLE_MS = 100,
    STREAM_CELL_POOL_SIZE = 100,
};

#ifdef PIRATES_BUGFIX
// The cell pool's lock. The thread takes entries (NewStreamedCell, under g_landscapeMutex and m_attachMutex); the
// foreground's Update and UnloadAllCells and the thread's Recalculate give them back under other mutexes, so every
// read or write of m_bInUse and of m_cellPool is under this lock. It is the innermost lock: nothing else is taken
// while it is held. A give-back comes after the giver's last use of the entry.
static SRWLOCK s_cellPoolLock = SRWLOCK_INIT;

struct CellPoolLock {
    CellPoolLock() {
        AcquireSRWLockExclusive(&s_cellPoolLock);
    }
    ~CellPoolLock() {
        ReleaseSRWLockExclusive(&s_cellPoolLock);
    }
};

static void FreeStreamedCell(StreamedCell* entry) {
    CellPoolLock lock;
    entry->m_bInUse = false;
}
#endif

__declspec(noinline) int FLandscapeStreamController::GetControlMode()
{
    m_mutex.Lock();
    int mode = m_controlMode;
    ReleaseMutex(m_mutex.m_handle);
    return mode;
}

void FLandscapeStreamController::SetControlMode(int mode)
{
    m_mutex.Lock();
    m_controlMode = mode;
    ReleaseMutex(m_mutex.m_handle);
}

void FLandscapeStreamController::AddLandscape(FLandscape* landscape)
{
    g_landscapeMutex.Lock();
    m_landscapes.AddFirstEmpty(landscape);
    ReleaseMutex(g_landscapeMutex.m_handle);
}

void StopLandscapeStreaming()
{
#ifdef PIRATES_BUGFIX
    // The original takes g_landscapeMutex first and asks the thread to stop after. The thread holds the mutex for a
    // whole pass, and LoadNextCells waits in it for a landscape's maps to be taken in, which only this thread's Update
    // does: a quit while a cell waits for its maps (always, when a message box was up at sea) waited forever. The stop
    // is asked for first; the thread's wait gives up on it and the pass ends, releasing the mutex. The thread is waited
    // for after the last pass, so it cannot run another one while the landscapes are destroyed. Lock order: this
    // thread takes g_landscapeMutex holding none of the controller's mutexes, and waits for the thread holding none.
    FLandscapeStreamController* running = s_pStreamController;
    if (running != NULL) {
        running->RequestStop();
    }
#endif
    g_landscapeMutex.Lock();
    FLandscapeStreamController* controller = FLandscapeStreamController::GetStreamController();
    controller->m_landscapes.RemoveAll();
    controller->RequestStop();
    controller->m_bFullPassPending = false;
    controller->Update(NULL);
    ReleaseMutex(g_landscapeMutex.m_handle);
#ifdef PIRATES_BUGFIX
    // Started (m_resumed, cleared again only by the thread's Exit, after m_exited is set) and not this thread.
    if (controller->m_handle != NULL && (controller->m_resumed || controller->m_exited) && !controller->IsCurrent()) {
        WaitForSingleObject(controller->m_handle, INFINITE);
    }
#endif
}

// ---- The controller

FLandscapeStreamController::~FLandscapeStreamController() {
    g_landscapeMutex.Lock();
    m_loadedCellsMutex.Lock();
    m_mutex.Lock();
    m_attachMutex.Lock();
    m_mapsLoadedMutex.Lock();
    m_unloadCellsMutex.Lock();
    m_unloadMapsMutex.Lock();
    m_cellsToAttach.RemoveAll();
    m_mapsLoaded.RemoveAll();
    m_cellsToUnload.RemoveAll();
    m_mapsToUnload.RemoveAll();
    m_loadedCells.RemoveAll();
    for (unsigned int i = 0; i < m_cellPool.GetSize(); i++) {
        delete m_cellPool.GetAt(i);
    }
    m_cellPool.RemoveAll();
    NiTMapIterator pos = m_cellContexts.GetFirstPos();
    while (pos != NULL) {
        FLandscape* landscape;
        CellLoadContext* context;
        m_cellContexts.GetNext(pos, landscape, context);
        delete context;
    }
    m_cellContexts.RemoveAll();
}

FLandscapeStreamController* FLandscapeStreamController::GetStreamController() {
    g_landscapeMutex.Lock();
    if (s_pStreamController == NULL) {
        s_pStreamController = new FLandscapeStreamController;
    }
    s_pStreamController->m_bFullPassPending = true;
    ReleaseMutex(g_landscapeMutex.m_handle);
    return s_pStreamController;
}

#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
// Takes in the landscapes whose maps have loaded (the foreground's part of Update, for a /seed= run's inline pass).
static void TakeInLoadedMaps(FLandscapeStreamController* controller) {
    controller->m_mapsLoadedMutex.Lock();
    while (controller->m_mapsLoaded.GetSize() != 0) {
        FLandscape* landscape = controller->m_mapsLoaded.RemoveHead();
        landscape->OnContextLoaded();
        OutputStreamRemarksF(RL_Detail, "Streaming maps from landscape (%s)", landscape->m_name);
    }
    ReleaseMutex(controller->m_mapsLoadedMutex.m_handle);
}
#endif

bool FLandscapeStreamController::Update(const NiPoint3* position) {
    DWORD unloadMapsEnd = 0;
    DWORD unloadCellsEnd = 0;
    DWORD start = timeGetTime();
    if (position != NULL) {
        m_mutex.Lock();
        switch (m_controlMode) {
        case LSC_MODE_POSITION:
            m_position = *position;
            break;
        default:
            OutputStreamRemarksF(RL_Info, "Unknown control mode: %d", m_controlMode);
            break;
        }
        ReleaseMutex(m_mutex.m_handle);
    }
    DWORD notifyEnd = timeGetTime();

    m_loadedCellsMutex.Lock();
    if (m_unloadCellsMutex.Lock(0) == WAIT_OBJECT_0) {
        if (m_unloadMapsMutex.Lock(0) == WAIT_OBJECT_0) {
            while (m_cellsToUnload.GetSize() != 0) {
                StreamedCell* entry = m_cellsToUnload.RemoveHead();
                FLandscape* landscape = entry->m_pLandscape;
                FLandscapeCell* cell = entry->m_pCell;
#ifdef PIRATES_BUGFIX
                FreeStreamedCell(entry);
#else
                entry->m_bInUse = false;
#endif
                if (landscape->m_bLoaded) {
                    OutputStreamRemarksF(RL_Detail, "Unloading cell %dx%d from landscape (%s)",
                                         cell->m_x / (landscape->m_cellWidth - 1),
                                         cell->m_y / (landscape->m_cellHeight - 1), cell->m_pLandscape->m_name);
                    landscape->UnloadCell(cell->m_x / (landscape->m_cellWidth - 1),
                                          cell->m_y / (landscape->m_cellHeight - 1));
                }
            }
            ReleaseMutex(m_unloadCellsMutex.m_handle);
            unloadCellsEnd = timeGetTime();
            while (m_mapsToUnload.GetSize() != 0) {
                FLandscape* landscape = m_mapsToUnload.RemoveHead();
                OutputStreamRemarksF(RL_Detail, "Unloading maps from landscape (%s)", landscape->m_name);
                NiTListIterator pos = m_loadedCells.GetHeadPos();
                while (pos != NULL) {
                    StreamedCell* entry = m_loadedCells.Get(pos);
                    if (entry->m_pLandscape == landscape) {
#ifdef PIRATES_BUGFIX
                        FreeStreamedCell(entry);
#else
                        entry->m_bInUse = false;
#endif
                        m_loadedCells.RemovePos(pos);
                    } else {
                        pos = m_loadedCells.GetNextPos(pos);
                    }
                }
                landscape->UnloadMaps();
            }
            ReleaseMutex(m_unloadMapsMutex.m_handle);
            unloadMapsEnd = timeGetTime();
        }
        // A second release of the unload mutex after the path above; it fails harmlessly (not owned).
        ReleaseMutex(m_unloadCellsMutex.m_handle);
    }
    ReleaseMutex(m_loadedCellsMutex.m_handle);

#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
    // A /seed= run streams in this thread (Run does nothing), a whole pass at a time, so which frame a landscape's maps
    // and cells arrive on does not depend on how fast the thread was.
    if (SimClockEnabled() && !m_stopRequested) {
        g_landscapeMutex.Lock();
        Recalculate();
        bool worked;
        do {
            worked = false;
            while (LoadNextContext()) {
                worked = true;
            }
            TakeInLoadedMaps(this);
            while (LoadNextCells()) {
                worked = true;
            }
        } while (worked && !m_stopRequested);
        if (m_bRequiring) {
            ReleaseMutex(m_requireMutex.m_handle);
            m_bRequiring = false;
        }
        m_bFullPassPending = false;
        ReleaseMutex(g_landscapeMutex.m_handle);
    }
#endif

    unsigned int mapPasses = 0;
    bool first = true;
    do {
        if (!first) {
            Thread::Pause(STREAM_MAPS_RETRY_MS);
        }
        m_mapsLoadedMutex.Lock();
        while (m_mapsLoaded.GetSize() != 0) {
            FLandscape* landscape = m_mapsLoaded.RemoveHead();
            landscape->OnContextLoaded();
            OutputStreamRemarksF(RL_Detail, "Streaming maps from landscape (%s)", landscape->m_name);
        }
        mapPasses++;
        ReleaseMutex(m_mapsLoadedMutex.m_handle);
        first = false;
    } while (m_requireMutex.Lock(0) != WAIT_OBJECT_0);
    ReleaseMutex(m_requireMutex.m_handle);
    DWORD mapsEnd = timeGetTime();

    m_attachMutex.Lock();
    while (m_cellsToAttach.GetSize() != 0) {
        StreamedCell* entry = m_cellsToAttach.RemoveHead();
        FLandscape* landscape = entry->m_pLandscape;
        FLandscapeCell* cell = entry->m_pCell;
        if (!landscape->m_bLoaded) {
            OutputStreamRemarksF(RL_Info, "Attempt to stream cell for landscape that is not loaded (landscape=%s)",
                                 landscape->m_name);
#ifdef PIRATES_BUGFIX
            FreeStreamedCell(entry);
#else
            entry->m_bInUse = false;
#endif
        } else {
            unsigned int column = cell->m_x / (landscape->m_cellWidth - 1);
            unsigned int row = cell->m_y / (landscape->m_cellHeight - 1);
            OutputStreamRemarksF(RL_Detail, "Streaming cell %dx%d from landscape (%s)", column, row,
                                 cell->m_pLandscape->m_name);
            if (landscape->m_cells == NULL) {
                landscape->AllocateTerrainCells();
            }
            landscape->m_cells[column][row] = cell;
            landscape->OnCellLoaded(cell);
            landscape->AttachCell(column, row);
            m_loadedCellsMutex.Lock();
            m_loadedCells.AddTail(entry);
            ReleaseMutex(m_loadedCellsMutex.m_handle);
        }
    }
    ReleaseMutex(m_attachMutex.m_handle);

    DWORD end = timeGetTime();
    DWORD total = end - start;
    OutputStreamRemarksF(RL_Warning, "FLandscapeStreamController::Update took %d ms", total);
    if (total > STREAM_UPDATE_SLOW_MS) {
        if (unloadMapsEnd == 0 && unloadCellsEnd == 0) {
#ifdef PIRATES_BUGFIX
            // The format has five numbers; the original passes four (no map pass count).
            OutputStreamRemarksF(RL_Info,
                                 "\tLandscape Update Breakdown\n\t--------------------------\n\tTotal update = %d ms\n"
                                 "\tNotify time = %d\n\tUnload maps/cells = N/A (foreground held the mutex)\n"
                                 "\tStream maps =%d ms (%d times)\n\tStream cells = %d ms",
                                 total, notifyEnd - start, mapsEnd - notifyEnd, mapPasses, end - mapsEnd);
#else
            OutputStreamRemarksF(RL_Info,
                                 "\tLandscape Update Breakdown\n\t--------------------------\n\tTotal update = %d ms\n"
                                 "\tNotify time = %d\n\tUnload maps/cells = N/A (foreground held the mutex)\n"
                                 "\tStream maps =%d ms (%d times)\n\tStream cells = %d ms",
                                 total, notifyEnd - start, mapsEnd - notifyEnd, end - mapsEnd);
#endif
        } else {
#ifdef PIRATES_BUGFIX
            // The map streaming time is measured from the end of the map unloading, not of the cell unloading.
            DWORD mapsStart = unloadMapsEnd;
#else
            DWORD mapsStart = unloadCellsEnd;
#endif
            OutputStreamRemarksF(RL_Info,
                                 "\tLandscape Update Breakdown\n\t--------------------------\n\tTotal update = %d ms\n"
                                 "\tNotify time = %d\n\tUnload cells = %d ms\n\tUnload maps = %d ms\n"
                                 "\tStream maps = %d ms (%d times)\n\tStream cells = %d ms",
                                 total, notifyEnd - start, unloadCellsEnd - notifyEnd, unloadMapsEnd - unloadCellsEnd,
                                 mapsEnd - mapsStart, mapPasses, end - mapsEnd);
        }
    }
    return !m_bFullPassPending;
}

void FLandscapeStreamController::Recalculate() {
    int mode = GetControlMode();
    if ((m_position != m_lastPosition && !IsNearLastPosition(mode, TP_Recalc)) || m_bFullPassPending) {
        m_loadedCellsMutex.Lock();
        m_unloadMapsMutex.Lock();
        NiTListIterator pos = m_loadedCells.GetHeadPos();
        while (pos != NULL) {
            if (!IsCellInRange(m_loadedCells.Get(pos)->m_pCell, TP_UnstreamCell, mode)) {
                StreamedCell* entry = m_loadedCells.RemovePos(pos);
                FLandscape* landscape = entry->m_pLandscape;
                unsigned int column = entry->m_pCell->m_x / (landscape->m_cellWidth - 1);
                unsigned int row = entry->m_pCell->m_y / (landscape->m_cellHeight - 1);
                OutputStreamRemarksF(RL_Detail, "Queueing cell (landscape=%s, x=%d, y=%d) for unloading",
                                     landscape->m_name, column, row);
                m_unloadCellsMutex.Lock();
                m_cellsToUnload.AddTail(entry);
                CellLoadContext* context = GetCellContext(entry->m_pLandscape, false, true);
                context->m_cells.RemoveAt(CellLoadContext::MakeKey(column, row));
                ReleaseMutex(context->m_pContext->m_mutex.m_handle);
                ReleaseMutex(m_unloadCellsMutex.m_handle);
            } else {
                pos = m_loadedCells.GetNextPos(pos);
            }
        }
        ReleaseMutex(m_unloadMapsMutex.m_handle);
        ReleaseMutex(m_loadedCellsMutex.m_handle);

        for (unsigned int i = 0; i < m_landscapes.GetSize(); i++) {
            FLandscape* landscape = m_landscapes.GetAt(i);
            if (landscape == NULL) {
                continue;
            }
            if (landscape->m_bLoaded && !IsLandscapeInRange(landscape, TP_UnstreamMap, mode)) {
                m_unloadMapsMutex.Lock();
                m_mapsToUnload.AddTail(landscape);
                m_unloadCellsMutex.Lock();
                NiTListIterator pos = m_cellsToUnload.GetHeadPos();
                while (pos != NULL) {
                    StreamedCell* entry = m_cellsToUnload.Get(pos);
                    if (entry->m_pCell != NULL && entry->m_pLandscape == landscape) {
#ifdef PIRATES_BUGFIX
                        // Back to the pool: the map unloading drops the cell, and nothing else frees the entry.
                        FreeStreamedCell(entry);
#endif
                        m_cellsToUnload.RemovePos(pos);
                    } else {
                        pos = m_cellsToUnload.GetNextPos(pos);
                    }
                }
                m_loadedCellsMutex.Lock();
                pos = m_loadedCells.GetHeadPos();
                while (pos != NULL) {
                    StreamedCell* entry = m_loadedCells.Get(pos);
                    if (entry->m_pCell != NULL && entry->m_pLandscape == landscape) {
#ifdef PIRATES_BUGFIX
                        FreeStreamedCell(entry);
#endif
                        m_loadedCells.RemovePos(pos);
                    } else {
                        pos = m_loadedCells.GetNextPos(pos);
                    }
                }
                ReleaseMutex(m_loadedCellsMutex.m_handle);
                ReleaseMutex(m_unloadCellsMutex.m_handle);
                ReleaseMutex(m_unloadMapsMutex.m_handle);
            } else {
                if (!landscape->m_bLoaded) {
                    if (IsLandscapeInRange(landscape, TP_StreamMap, mode) != true) {
                        continue;
                    }
                    if (!IsContextLoaded(landscape)) {
                        StartLoadingContext(landscape);
                    }
                }
                RequestCells(landscape, mode);
            }
        }
        switch (m_controlMode) {
        case LSC_MODE_POSITION:
            m_lastPosition = m_position;
            break;
        }
    }
}

void FLandscapeStreamController::RequestCells(FLandscape* landscape, int mode) {
    bool requested = false;
    for (unsigned int row = 0; row < landscape->m_cellsY; row++) {
        bool rowRequested = false;
        for (unsigned int column = 0; column < landscape->m_cellsX; column++) {
            if (landscape->m_cells != NULL && landscape->m_cells[column][row] != NULL) {
                continue;
            }
            CellLoadContext* context = GetCellContext(landscape, true, false);
            FLandscapeCell* cell;
            if (context->m_cells.GetAt(CellLoadContext::MakeKey(column, row), cell)) {
                continue;
            }
            if (IsCellAreaInRange(landscape, TP_StreamCell, column, row, mode) == true) {
                if (!m_bRequiring) {
                    OutputStreamRemarksF(RL_Warning, "Requiring cell (%dx%d : %s)", column, row, landscape->m_name);
                    m_requireMutex.Lock();
                    m_bRequiring = true;
                }
                QueueCell(landscape, column, row);
                if (landscape->m_cells != NULL && landscape->m_cells[column][row] != NULL) {
                    m_attachMutex.Lock();
                    StreamedCell* entry = NewStreamedCell();
                    entry->m_pLandscape = landscape;
                    entry->m_pCell = landscape->m_cells != NULL ? landscape->m_cells[column][row] : NULL;
                    m_cellsToAttach.AddHead(entry);
                    ReleaseMutex(m_attachMutex.m_handle);
                }
                rowRequested = true;
            } else if (IsCellAreaInRange(landscape, TP_CreateCell, column, row, mode) == true) {
                QueueCell(landscape, column, row);
                if (landscape->m_cells != NULL && landscape->m_cells[column][row] != NULL) {
                    m_attachMutex.Lock();
                    StreamedCell* entry = NewStreamedCell();
                    entry->m_pLandscape = landscape;
                    entry->m_pCell = landscape->m_cells != NULL ? landscape->m_cells[column][row] : NULL;
                    m_cellsToAttach.AddTail(entry);
                    ReleaseMutex(m_attachMutex.m_handle);
                }
                rowRequested = true;
            } else if (rowRequested) {
                break;
            }
        }
        if (rowRequested) {
            requested = true;
        } else if (requested) {
            break;
        }
    }
}

void FLandscapeStreamController::Run() {
    FLandscapeStreamController* controller = GetStreamController();
    while (!m_stopRequested) {
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
        if (SimClockEnabled()) {  // Update streams, in the game's thread
            Thread::Pause(STREAM_THREAD_IDLE_MS);
            continue;
        }
#endif
        if (g_landscapeMutex.Lock(0) == WAIT_OBJECT_0) {
            if (m_bFullPassPending) {
                m_requireMutex.Lock();
                m_bRequiring = true;
            }
            controller->Recalculate();
            while (LoadNextContext()) {
            }
            while (LoadNextCells()) {
            }
            if (m_bRequiring) {
                ReleaseMutex(m_requireMutex.m_handle);
                m_bRequiring = false;
                m_bFullPassPending = false;
            }
            ReleaseMutex(g_landscapeMutex.m_handle);
        }
        if (!m_bFullPassPending) {
            Thread::Pause(STREAM_THREAD_IDLE_MS);
        }
    }
}

bool FLandscapeStreamController::RefreshLandscape(FLandscape* landscape) {
    m_bFullPassPending = true;
    while (g_landscapeMutex.Lock(0) != WAIT_OBJECT_0) {
        Update(NULL);
    }
    m_loadedCellsMutex.Lock();
    m_unloadCellsMutex.Lock();
    CellLoadContext* context = GetCellContext(landscape, true, true);
    NiTListIterator pos = m_loadedCells.GetHeadPos();
    while (pos != NULL) {
        StreamedCell* entry = m_loadedCells.Get(pos);
        if (entry->m_pLandscape == landscape) {
            landscape->UnloadCell(entry->m_pCell->m_x / (landscape->m_cellWidth - 1),
                                  entry->m_pCell->m_y / (landscape->m_cellHeight - 1));
#ifdef PIRATES_BUGFIX
            FreeStreamedCell(entry);
#else
            entry->m_bInUse = false;
#endif
            m_loadedCells.RemovePos(pos);
        } else {
            pos = m_loadedCells.GetNextPos(pos);
        }
    }
    context->m_cells.RemoveAll();
    context->m_requested.RemoveAll();
    pos = m_cellsToUnload.GetHeadPos();
    while (pos != NULL) {
        StreamedCell* entry = m_cellsToUnload.Get(pos);
        if (entry->m_pLandscape == landscape) {
#ifdef PIRATES_BUGFIX
            FreeStreamedCell(entry);
#else
            entry->m_bInUse = false;
#endif
            m_cellsToUnload.RemovePos(pos);
        } else {
            pos = m_cellsToUnload.GetNextPos(pos);
        }
    }
    ReleaseMutex(context->m_pContext->m_mutex.m_handle);
    ReleaseMutex(m_unloadCellsMutex.m_handle);
    ReleaseMutex(m_loadedCellsMutex.m_handle);
    ReleaseMutex(g_landscapeMutex.m_handle);
    return Update(NULL);
}

void FLandscapeStreamController::RefreshAllLandscapes() {
    m_bFullPassPending = true;
    for (unsigned int i = 0; i < m_landscapes.GetSize(); i++) {
        FLandscape* landscape = m_landscapes.GetAt(i);
        if (landscape != NULL) {
            RefreshLandscape(landscape);
        }
    }
}

void FLandscapeStreamController::UnloadAllCells() {
    m_loadedCellsMutex.Lock();
    NiTListIterator pos = m_loadedCells.GetHeadPos();
    while (pos != NULL) {
        StreamedCell* entry = m_loadedCells.GetNext(pos);
        FLandscape* landscape = entry->m_pLandscape;
        landscape->UnloadCell(entry->m_pCell->m_x / (landscape->m_cellWidth - 1),
                              entry->m_pCell->m_y / (landscape->m_cellHeight - 1));
#ifdef PIRATES_BUGFIX
        FreeStreamedCell(entry);
#else
        entry->m_bInUse = false;
#endif
    }
    m_loadedCells.RemoveAll();
    ReleaseMutex(m_loadedCellsMutex.m_handle);
}

bool FLandscapeStreamController::IsNearLastPosition(int mode, int paging) {
    switch (mode) {
    case LSC_MODE_POSITION: {
        NiPoint3 moved = m_position - m_lastPosition;
        return moved.SqrLength() < m_pagingParams[paging][TPP_Radius];
    }
    default:
        OutputStreamRemarksF(RL_Info, "Unknown operation mode (%d)", m_controlMode);
        return false;
    }
}

bool FLandscapeStreamController::IsLandscapeInRange(FLandscape* landscape, int paging, int mode) {
    switch (mode) {
    case LSC_MODE_POSITION: {
        float width = ((float)landscape->m_width - 1.0f) * landscape->m_scaleX;
        float height = ((float)landscape->m_height - 1.0f) * landscape->m_scaleY;
        const NiPoint3& origin = landscape->m_spNode->GetWorldTranslate();
        NiPoint3 center(width * 0.5f + origin.x, origin.y - height * 0.5f, 0.0f);
        float radiusSquared = (height * height + width * width) * 0.25f;
        if ((center - m_position).SqrLength() < radiusSquared) {
            return true;
        }
        return (center - m_position).Length() - sqrtf(radiusSquared) < m_pagingParams[paging][TPP_Radius];
    }
    default:
        OutputStreamRemarksF(RL_Info, "Unknown operation mode (%d)", m_controlMode);
        return false;
    }
}

bool FLandscapeStreamController::IsCellInRange(FLandscapeCell* cell, int paging, int mode) {
    if (cell->GetNode() != NULL) {
        switch (mode) {
        case LSC_MODE_POSITION: {
            const NiPoint3& origin = cell->GetNode()->GetWorldTranslate();
            FLandscape* landscape = cell->m_pLandscape;
            float scale = landscape->m_scaleX == landscape->m_scaleY ? landscape->m_scaleX : 0.0f;
            float height = (float)(landscape->m_cellHeight - 1) * scale;
            scale = landscape->m_scaleX == landscape->m_scaleY ? landscape->m_scaleX : 0.0f;
            float width = (float)(landscape->m_cellWidth - 1) * scale;
            NiPoint3 center(width * 0.5f + origin.x, origin.y - height * 0.5f, 0.0f);
            float radiusSquared = (height * height + width * width) * 0.25f;
            if ((center - m_position).SqrLength() < radiusSquared) {
                return true;
            }
            return (center - m_position).Length() - sqrtf(radiusSquared) < m_pagingParams[paging][TPP_Radius];
        }
        default:
            OutputStreamRemarksF(RL_Info, "Unknown operation mode (%d)", m_controlMode);
            return false;
        }
    }
    return true;
}

bool FLandscapeStreamController::IsCellAreaInRange(FLandscape* landscape, int paging, unsigned int column,
                                                   unsigned int row, int mode) {
    switch (mode) {
    case LSC_MODE_POSITION: {
        float scale = landscape->m_scaleX == landscape->m_scaleY ? landscape->m_scaleX : 0.0f;
        float height = (float)(landscape->m_cellHeight - 1) * scale;
        scale = landscape->m_scaleX == landscape->m_scaleY ? landscape->m_scaleX : 0.0f;
        float width = (float)(landscape->m_cellWidth - 1) * scale;
        const NiPoint3& origin = landscape->m_spNode->GetWorldTranslate();
        NiPoint3 center(width * 0.5f + (float)column * width + origin.x,
                        -((float)row * height) + origin.y - height * 0.5f, 0.0f);
        float radiusSquared = (height * height + width * width) * 0.25f;
        if ((center - m_position).SqrLength() < radiusSquared) {
            return true;
        }
        return (center - m_position).Length() - sqrtf(radiusSquared) < m_pagingParams[paging][TPP_Radius];
    }
    default:
        OutputStreamRemarksF(RL_Info, "Unknown operation mode (%d)", m_controlMode);
        return false;
    }
}

CellLoadContext* FLandscapeStreamController::GetCellContext(FLandscape* landscape, bool create, bool lock) {
    CellLoadContext* context;
    if (m_cellContexts.GetAt(landscape, context) && context != NULL) {
        if (lock) {
            context->m_pContext->m_mutex.Lock();
        }
        return context;
    }
    if (create) {
        OutputStreamRemarksF(RL_Detail, "Creating cell context for 0x%x", landscape);
        context = new CellLoadContext;
        context->m_pContext = GetContext(landscape, true, lock);
        m_cellContexts.SetAt(landscape, context);
        return context;
    }
    OutputStreamRemarksF(RL_Warning, "Context expected, but not found for 0x%x", landscape);
    return NULL;
}

void FLandscapeStreamController::QueueCell(FLandscape* landscape, unsigned short column, unsigned short row) {
    unsigned int key = CellLoadContext::MakeKey(column, row);
    CellLoadContext* context = GetCellContext(landscape, true, true);
    if (!landscape->m_bLoaded) {
        if (!context->m_pContext->m_bLoaded) {
            StartLoadingContext(landscape);
        }
        ReleaseMutex(context->m_pContext->m_mutex.m_handle);
        context->m_pContext->m_mutex.Lock();
    }
    FLandscapeCell* cell;
    if (!context->m_cells.GetAt(key, cell)) {
        FFileBackgroundLoader::m_mutex.Lock();
        m_cellQueue.AddHead(context);
        ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
        context->m_requested.AddTail(key);
        context->m_cells.SetAt(key, NULL);
    }
    ReleaseMutex(context->m_pContext->m_mutex.m_handle);
}

bool FLandscapeStreamController::LoadNextContext() {
    FFileBackgroundLoader::m_mutex.Lock();
    if (m_queue.GetSize() == 0) {
        ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
        return false;
    }
    BackgroundContext* context = m_queue.RemoveHead();
    ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
    context->m_mutex.Lock();
    context->m_bQueued = false;
    context->m_bLoaded = true;
    for (unsigned int i = 0; i < context->m_paths.GetSize(); i++) {
        char* path = context->m_paths.GetAt(i);
        if (path != NULL) {
            FFileLoader* loader = m_pFactory->Create(path);
            loader->Load();
            context->m_loaders.SetAtGrow(i, loader);
        }
    }
    m_mapsLoadedMutex.Lock();
    FLandscape* landscape = static_cast<FLandscape*>(context->m_key);
    OutputStreamRemarksF(RL_Detail, "Landscape (%s) maps are loaded, waiting for aquisition", landscape->m_name);
    m_mapsLoaded.AddTail(static_cast<FLandscape*>(context->m_key));
    ReleaseMutex(m_mapsLoadedMutex.m_handle);
    ReleaseMutex(context->m_mutex.m_handle);
    return true;
}

bool FLandscapeStreamController::LoadNextCells() {
    FFileBackgroundLoader::m_mutex.Lock();
    if (m_cellQueue.GetSize() == 0) {
        ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
        return false;
    }
    CellLoadContext* context = m_cellQueue.RemoveHead();
    ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
    context->m_pContext->m_mutex.Lock();
    while (context->m_requested.GetSize() != 0) {
        unsigned int key = context->m_requested.RemoveHead();
        unsigned short column = (unsigned short)(key >> 16);
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
        int simWaits = 0;
#endif
        while (!static_cast<FLandscape*>(context->m_pContext->m_key)->m_bLoaded) {
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
            // A /seed= run takes the maps in on this thread (below); if they never come in it must not spin for ever.
            // Every pass is a sleep (a step of the simulated clock and 30 ms of real time); the maps are taken in
            // inline, so if they are not in after a few passes they will not come.
            if (SimClockEnabled() && ++simWaits > 200) {
                static bool s_logged;
                if (!s_logged) {
                    s_logged = true;
                    fprintf(stderr, "landscape streaming: the maps did not load in %d waits; the pass ends\n", simWaits - 1);
                }
                context->m_requested.AddHead(key);
                ReleaseMutex(context->m_pContext->m_mutex.m_handle);
                // The context was taken off the queue and its keys are already marked requested (QueueCell does not
                // queue it again), so put it back or the rest of its cells would never load.
                FFileBackgroundLoader::m_mutex.Lock();
                m_cellQueue.AddTail(context);
                ReleaseMutex(FFileBackgroundLoader::m_mutex.m_handle);
                return false;
            }
#endif
#ifdef PIRATES_BUGFIX
            // Only the foreground's Update takes the maps in; once StopLandscapeStreaming has asked for the stop it
            // waits for this pass to end instead. The cell stays asked for and is not loaded; the pass ends.
            if (m_stopRequested) {
                context->m_requested.AddHead(key);
                ReleaseMutex(context->m_pContext->m_mutex.m_handle);
                return false;
            }
#endif
            ReleaseMutex(context->m_pContext->m_mutex.m_handle);
            LoadNextContext();
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)
            if (SimClockEnabled()) {  // the game's thread is the one that takes the maps in, and it is here
                TakeInLoadedMaps(this);
            }
#endif
            Thread::Pause(STREAM_CELLS_MAPS_WAIT_MS);
            context->m_pContext->m_mutex.Lock();
        }
        unsigned short row = (unsigned short)key;
        FLandscapeCell* cell = static_cast<FLandscape*>(context->m_pContext->m_key)->LoadCell(column, row);
        OutputStreamRemarksF(RL_Detail, "Landscape (%s) cell (%dx%d) loaded, waiting for aquisition",
                             static_cast<FLandscape*>(context->m_pContext->m_key)->m_name, column, row);
        context->m_cells.SetAt(key, cell);
        m_attachMutex.Lock();
        StreamedCell* entry = NewStreamedCell();
        entry->m_pLandscape = static_cast<FLandscape*>(context->m_pContext->m_key);
        entry->m_pCell = cell;
        m_cellsToAttach.AddHead(entry);
        ReleaseMutex(m_attachMutex.m_handle);
    }
    ReleaseMutex(context->m_pContext->m_mutex.m_handle);
    return true;
}

StreamedCell* FLandscapeStreamController::NewStreamedCell() {
#ifdef PIRATES_BUGFIX
    CellPoolLock lock;
#endif
    for (unsigned int i = 0; i < m_cellPool.GetSize(); i++) {
        StreamedCell* entry = m_cellPool.GetAt(i);
        if (entry == NULL) {
            entry = new StreamedCell;
            m_cellPool.SetAt(i, entry);
            return entry;
        }
        if (!entry->m_bInUse) {
            entry->m_bInUse = true;
            entry->m_pLandscape = NULL;
            entry->m_pCell = NULL;
#ifdef PIRATES_BUGFIX
            // The original marks the free entry in use and goes on: every free entry is lost and a new one added.
            return entry;
#endif
        }
    }
    StreamedCell* entry = new StreamedCell;
    m_cellPool.Add(entry);
    return entry;
}

FLandscapeStreamController::FLandscapeStreamController() : FFileBackgroundLoader(new FFileLoaderFactory) {
    m_mutex.Lock();
    m_controlMode = LSC_MODE_POSITION;
    m_lastPosition = NiPoint3::ZERO;
    m_position = m_lastPosition;
    ReleaseMutex(m_mutex.m_handle);
    m_cellPool.SetSize(STREAM_CELL_POOL_SIZE);
    m_cellPool.SetGrowBy(STREAM_CELL_POOL_SIZE);
}
