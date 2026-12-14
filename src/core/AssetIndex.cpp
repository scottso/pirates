// CopyFileExA and its progress codes need NT 4 or later.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0400
#endif

#include "core/AssetIndex.h"

#include <new>
#include <string.h>
#include <wchar.h>

#include "core/Crc32Table.h"
#include "core/FileStream.h"
#include "core/Remarks.h"
#include "core/String.h"
#include "core/StringTable.h"
#include "core/Thread.h"
#include "game/GameGlobals.h"

enum {
    ASSET_ARCHIVE_EXTENSION_LENGTH = 4,  // ".FPK"
    ASSET_MAP_HASH_SIZE = 0x1fff,
    FPK_MAX_VERSION = 2,
};

// ---- The asset index

AssetMap::AssetMap(unsigned int hashSize) : m_entries(hashSize) {
}

void AssetMap::Clear(bool deleteAll) {
    if (deleteAll) {
        NiTMapIterator pos = m_entries.GetFirstPos();
        while (pos != NULL) {
            unsigned int key;
            AssetEntry* entry;
            m_entries.GetNext(pos, key, entry);
            if (entry != NULL) {
                delete entry;
            }
        }
    }
    m_entries.RemoveAll();
    if (deleteAll) {
        NiTListIterator pos = m_folders.GetHeadPos();
        while (pos != NULL) {
            String* folder = m_folders.RemovePos(pos);
            if (folder != NULL) {
                delete folder;
            }
        }
    }
    m_folders.RemoveAll();
}

// The entry for a file name (or, with g_assetsByPath, a path under the virtual root); NULL when there is none.
AssetEntry* AssetMap::Find(const char* path) {
    String name;
    name = path;
    for (char* c = name.m_chars; c < name.m_chars + name.Length(); c++) {
        if (*c == '/') {
            *c = '\\';
        }
    }
    if (!g_assetsByPath) {
        int separator = name.ReverseFind('\\');
        if (separator >= 0) {
            String fileName = name.Mid(separator + 1, name.Length() - (separator + 1));
            name = fileName;
        }
    } else if (name.m_chars[0] == '.' && name.m_chars[1] == '\\') {
        int length = name.Length() - 2;
        if (length < 0) {
            length = 0;
        }
        if (length + 2 > name.Length()) {
            length = name.Length() - 2;
        }
        if (name.Length() < 2) {
            length = 0;
        }
        String copy;
        {
            String rest;
            rest.AssignSub(name.m_chars, 2, length);
            copy = rest;
        }
        name = copy;
    }
    _strlwr(name.m_chars);
    unsigned int crc = 0xffffffff;
    const unsigned char* next = (const unsigned char*)name.m_chars;
    for (int n = name.Length(); n != 0; n--) {
        crc = crc >> 8 ^ g_assetNameCrc.table[(*next ^ crc) & 0xff];
        next++;
    }
    AssetEntry* entry = NULL;
    m_entries.GetAt(crc, entry);
    return entry;
}

// Adds the files of dir and its subfolders (not hidden or system ones); with mountArchives the FPK archives in
// them too. Returns the number of entries added.
int AssetMap::ScanFolder(const char* dir, bool mountArchives, const char* virtualRoot) {
    int added = 0;
    if (dir == NULL || *dir == '\0') {
        return 0;
    }
    String path;
    path = dir;
    for (char* c = path.m_chars; c < path.m_chars + path.Length(); c++) {
        if (*c == '/') {
            *c = '\\';
        }
    }
    if (path.m_chars[path.Length() - 1] != '\\') {
        path += "\\";
    }
    String root;
    if (virtualRoot != NULL && *virtualRoot != '\0') {
        root = virtualRoot;
        root.Replace('/', '\\');
    }
    String* folder = new String(path);
    AddFolder(folder);
    int dirLength = path.Length();
    path += "*.*";
    WIN32_FIND_DATAA found;
    HANDLE search = FindFirstFileA(path.m_chars, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return 0;
    }
    do {
        if ((found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0) {
            continue;
        }
        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (strcmp(found.cFileName, ".") != 0 && strcmp(found.cFileName, "..") != 0) {
                String parent = path.Left(dirLength);
                path = parent;
                parent.Free();
                path += found.cFileName;
                added += ScanFolder(path.m_chars, mountArchives, root.m_chars);
            }
            continue;
        }
        if (mountArchives
            && _strnicmp(found.cFileName + strlen(found.cFileName) - ASSET_ARCHIVE_EXTENSION_LENGTH, ".FPK",
                         ASSET_ARCHIVE_EXTENSION_LENGTH) == 0) {
            FpkArchive archive;
            added += archive.OpenArchive(found.cFileName, this, false);
            archive.CloseArchive();
        }
        AssetEntry* entry;
        if (g_assetsByPath) {
            if (root.Length() != 0 && _strnicmp(folder->m_chars, root.m_chars, root.Length()) == 0) {
                folder->Delete(0, root.Length());
            }
            entry = new AssetEntry(NULL, (*folder + found.cFileName).m_chars, &found.ftLastWriteTime,
                                   found.nFileSizeLow, root.m_chars);
        } else {
            entry = new AssetEntry(folder, found.cFileName, &found.ftLastWriteTime, found.nFileSizeLow, NULL);
        }
        if (Add(entry, false)) {
            added++;
        }
    } while (FindNextFileA(search, &found));
    FindClose(search);
    return added;
}

// Takes the entry: adds it, or replaces an entry of the same name when replace is set or the new file is newer, or
// deletes it. True when it was added under a new name.
bool AssetMap::Add(AssetEntry* entry, bool replace) {
    if (entry->size == 0) {
        delete entry;
        return false;
    }
    if (replace && entry->container != NULL) {
        if (m_folders.FindPos(entry->container) == NULL) {
            AddFolder(entry->container);
        }
    }
    AssetEntry* existing;
    if (m_entries.GetAt(entry->nameCrc, existing)) {
        AssetEntry* dropped = entry;
        if (existing->name == entry->name
            && (replace || CompareFileTime(&entry->time, &existing->time) == 1)) {
            m_entries.SetAt(entry->nameCrc, entry);
            dropped = existing;
        }
        if (dropped != NULL) {
            delete dropped;
        }
        return false;
    }
    m_entries.SetAt(entry->nameCrc, entry);
    return true;
}

void AssetMap::AddFolder(String* folder) {
    m_folders.AddTail(folder);
}

// An entry owns its container string when that is an archive name; folder names (ending in a backslash) belong
// to the map's folder list.
AssetEntry::~AssetEntry() {
    if (container != NULL && container->m_chars[container->Length() - 1] != '\\') {
        delete container;
        container = NULL;
    }
}

FpkArchive::~FpkArchive() {
    CloseArchive();
}

AssetIndex::AssetIndex(const char* sourceDir, const char* virtualRoot, const char* dir, const char* patterns,
                       Thread** copyJob)
    : AssetMap(ASSET_MAP_HASH_SIZE) {
    Mount(dir, virtualRoot, sourceDir, patterns, copyJob);
}

// Scans dir (when given) and sourceDir into the index, then (when there is a destination and patterns) starts the
// job that copies matching files from sourceDir into dir; *copyJob gets the job. sourceDir is scanned unguarded: the
// game always passes one.
void AssetIndex::Mount(const char* dir, const char* virtualRoot, const char* sourceDir, const char* patterns,
                       Thread** copyJob) {
    if (dir != NULL && *dir != '\0') {
        String path;
        path = dir;
        ScanArchives(path.m_chars, virtualRoot);
    }
    ScanArchives(sourceDir, virtualRoot);
    if (dir != NULL && *dir != '\0' && patterns != NULL && *patterns != '\0') {
        Thread* job = new FileCopyJob(this, sourceDir, dir, patterns, virtualRoot, copyJob == NULL);
        job->Start(NULL);
        if (copyJob != NULL) {
            *copyJob = job;
        }
    }
}

void AssetIndex::UnmountAll() {
    Clear(true);
    NiTMapIterator pos = m_archives.GetFirstPos();
    while (pos != NULL) {
        const char* name;
        FpkArchive* archive;
        m_archives.GetNext(pos, name, archive);
        archive->CloseArchive();
        delete archive;
    }
    m_archives.RemoveAll();
}

// Adds the loose files under dir, then mounts each FPK archive directly in dir.
void AssetIndex::ScanArchives(const char* dir, const char* virtualRoot) {
    String name;
    String path;
    path = dir;
    for (char* c = path.m_chars; c < path.m_chars + path.Length(); c++) {
        if (*c == '/') {
            *c = '\\';
        }
    }
    if (path.m_chars[path.Length() - 1] != '\\') {
        path += "\\";
    }
    ScanFolder(path.m_chars, false, virtualRoot);
    int dirLength = path.Length();
    path += "*.";
    path += "FPK";
    WIN32_FIND_DATAA found;
    HANDLE search = FindFirstFileA(path.m_chars, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            String parent = path.Left(dirLength);
            name = parent;
            parent.Free();
            name.Append(found.cFileName, (int)strlen(found.cFileName));
            OpenArchive(name.m_chars, false);
        } while (FindNextFileA(search, &found));
        FindClose(search);
    }
}

// Mounts the archive at path under its upper-case file name and adds its files; returns how many were added.
int AssetIndex::OpenArchive(const char* path, bool replaceNewer) {
    String upper;
    upper = path;
    _strupr(upper.m_chars);
    FpkArchive* archive = new FpkArchive;
    int separator = upper.ReverseFind('\\');
    if (separator >= 0) {
        String fileName = upper.Mid(separator + 1, upper.Length() - (separator + 1));
        m_archives.SetAt(fileName.m_chars, archive);
    } else {
        m_archives.SetAt(upper.m_chars, archive);
    }
    return archive->OpenArchive(upper.m_chars, this, replaceNewer);
}

// A file of the index changed on disk: replaces its entry, and remounts it when it is an archive.
void AssetIndex::Refresh(AssetEntry* entry) {
    Add(entry, true);
    String* name = &entry->name;
    bool isArchive = name->Length() > 3
        && _stricmp(name->Mid(name->Length() - ASSET_ARCHIVE_EXTENSION_LENGTH,
                              ASSET_ARCHIVE_EXTENSION_LENGTH).m_chars, ".FPK") == 0;
    if (isArchive) {
        String upper;
        upper = *name;
        int separator = upper.ReverseFind('\\');
        if (separator >= 0) {
            upper.Delete(0, separator + 1);
        }
        _strupr(upper.m_chars);
        FpkArchive* archive;
        if (m_archives.GetAt(upper.m_chars, archive)) {
            archive->CloseArchive();
            if (archive != NULL) {
                delete archive;
            }
        }
        String* container = entry->container != NULL ? entry->container : &g_emptyString;
        upper = container->m_chars + *name;
        OpenArchive(upper.m_chars, true);
    }
}

// The archive an entry was read from; NULL for a loose file.
FpkArchive* AssetIndex::FindArchive(AssetEntry* entry) {
    FpkArchive* archive = NULL;
    if (entry == NULL || entry->container == NULL) {
        return NULL;
    }
    String* container = entry->container;
    if (container->m_chars[container->Length() - 1] == '\\') {
        return NULL;
    }
    String name;
    name = *container;
    int separator = name.ReverseFind('\\');
    if (separator >= 0) {
        String fileName = name.Mid(separator + 1, name.Length() - (separator + 1));
        name = fileName;
    }
    _strupr(name.m_chars);
    if (!m_archives.GetAt(name.m_chars, archive)) {
        archive = NULL;
    }
    return archive;
}

// Gamebryo's existence test for the files it loads, answered from the asset index (true when missing).
bool AssetMissing(const char* path) {
    return !AssetExists(path);
}

// ---- AssetFile

#ifdef PIRATES_MODERN
bool g_bHighResAssets;

static bool IsTextureName(const char* name) {
    const char* extension = strrchr(name, '.');
    return extension != NULL && (_stricmp(extension, ".dds") == 0 || _stricmp(extension, ".tga") == 0 ||
                                 _stricmp(extension, ".bmp") == 0 || _stricmp(extension, ".jpg") == 0);
}

static int CountTextures(AssetMap* map) {
    int textures = 0;
    NiTMapIterator pos = map->m_entries.GetFirstPos();
    while (pos != NULL) {
        unsigned int key;
        AssetEntry* entry;
        map->m_entries.GetNext(pos, key, entry);
        if (IsTextureName(entry->name.m_chars)) {
            textures++;
        }
    }
    return textures;
}

bool HasHighResAssets() {
    static int s_has = -1;
    if (s_has < 0) {
        AssetMap map(ASSET_MAP_HASH_SIZE);
        map.ScanFolder("High Res Assets", false, NULL);
        s_has = CountTextures(&map) > 0;
    }
    return s_has != 0;
}

void MountHighResAssets(const char* dir) {
    if (g_pHighResAssetIndex != NULL) {
        return;
    }
    g_pHighResAssetIndex = new AssetMap(ASSET_MAP_HASH_SIZE);
    g_pHighResAssetIndex->ScanFolder(dir, false, NULL);
    int textures = CountTextures(g_pHighResAssetIndex);
    String full;
    GetCurrentDirectoryA(MAX_PATH, full.GetBuffer(MAX_PATH));
    full.ReleaseBuffer();
    OutputMainRemarksF(RL_Info, "High Res Assets: %d textures from %s\\%s", textures, full.m_chars, dir);
}

// The High Res Assets entry that would be served for a texture name, whatever thread asks: NULL when the option is
// off, the file is not a texture, the folder has no file of that name, or the name resolves to a loose file elsewhere
// (custom/ wins).
static AssetEntry* HighResEntryFor(const char* path) {
    if (g_pHighResAssetIndex == NULL || path == NULL || !IsTextureName(path)) {
        return NULL;
    }
    String name = path;
    int separator = name.ReverseFind('\\');
    if (separator < 0) {
        separator = name.ReverseFind('/');
    }
    if (separator >= 0) {
        String bare = name.Mid(separator + 1, name.Length() - (separator + 1));
        name = bare;
    }
    _strlwr(name.m_chars);
    AssetEntry* entry = g_pHighResAssetIndex->Find(path);
    if (entry == NULL || !(entry->name == name)) {
        return NULL;
    }
    g_assetMutex.Lock();
    FpkArchive* archive = NULL;
    AssetEntry* other = FindAsset(path, &archive);
    ReleaseMutex(g_assetMutex.m_handle);
    if (other != NULL && archive == NULL) {
        return NULL;
    }
    return entry;
}

bool IsHighResAsset(const char* path) {
    return HighResEntryFor(path) != NULL;
}

// The entry to serve to a texture read, only while the engine makes a texture for the GPU on this thread
// (NiFile::InTextureUpload; the engine port sets it around the file read in NiDX9SourceTextureData::Create), so no
// other reader of an image (terrain maps, lookup tables, interface art) is given one.
static AssetEntry* FindHighResAsset(const char* path) {
    if (!NiFile::InTextureUpload()) {
        return NULL;
    }
    AssetEntry* entry = HighResEntryFor(path);
    if (entry != NULL) {
        OutputMainRemarksF(RL_Detail, "High Res Assets: %s", entry->name.m_chars);
    }
    return entry;
}

NiFile* AssetFile::Create(const char* path, NiFile::OpenMode niFileMode, unsigned int bufferSize) {
    return new AssetFile(path, niFileMode, bufferSize);
}

bool AssetFile::Accessible(const char* path, NiFile::OpenMode niFileMode) {
    return !AssetMissing(path);
}

unsigned int AssetFile::GetFileSize() const {
    return m_stream != NULL ? m_stream->GetLength() : 0;
}

// The original's engine was built with these as NiFile's callbacks (statically initialised: docs/engine_changes.md,
// 9); 1.2.2 takes them at run time, before anything is loaded.
static struct AssetFileRegistration {
    AssetFileRegistration() {
        NiFile::SetFileCreateFunc(AssetFile::Create);
        NiFile::SetFileAccessFunc(AssetFile::Accessible);
    }
} s_assetFileRegistration;
#else
AssetFile* AssetFile::Create(const char* path, int niFileMode, unsigned int bufferSize) {
    return new AssetFile(path, niFileMode, bufferSize);
}
#endif

AssetFile::AssetFile(const char* path, int niFileMode, unsigned int bufferSize) {
#ifdef PIRATES_MODERN
    // NiFile's own buffer and FILE are unused; its destructor sees them empty.
    m_uiBufferAllocSize = 0;
    m_uiBufferReadSize = 0;
    m_uiPos = 0;
    m_pBuffer = NULL;
    m_pFile = NULL;
    m_eMode = (NiFile::OpenMode)niFileMode;
    m_bGood = false;
#endif
    m_stream = NULL;
    AssetStream* stream = new AssetStream;
    if (stream != NULL) {
#ifdef PIRATES_MODERN
        AssetEntry* highRes = niFileMode == NiFile::READ_ONLY ? FindHighResAsset(path) : NULL;
        if (highRes != NULL && stream->OpenEntry(highRes, NULL, FM_Read, FF_None, bufferSize, true) == FR_Ok) {
            m_stream = stream;
            return;
        }
#endif
        if (path != NULL) {
            stream->Open(path, (eFileMode)(niFileMode + 1), FF_None, bufferSize);
        }
        m_stream = stream;
        return;
    }
    m_stream = NULL;
}

AssetFile::~AssetFile() {
    m_stream->Close();
    if (m_stream != NULL) {
        delete m_stream;
        m_stream = NULL;
    }
}

AssetFile::operator bool() const {
    return m_stream->IsOpen();
}

unsigned int AssetFile::Read(void* buffer, unsigned int bytes) {
    return m_stream->Read(buffer, bytes);
}

unsigned int AssetFile::Write(const void* buffer, unsigned int bytes) {
    return m_stream->Write(buffer, bytes);
}

void AssetFile::Seek(int offset, int whence) {
    m_stream->Seek(offset, whence);
}


// ---- Assets

// The folder (ending in a backslash) or the archive the entry is in.
static const String* EntryContainer(const AssetEntry* entry) {
    return entry->container != NULL ? entry->container : &g_emptyString;
}

int AssetStream::OpenWide(const wchar_t* path, eFileMode mode, eFileFlags flags, int bufferSize) {
    String narrowPath;
    narrowPath.AssignWide(path, 0, path != NULL ? (int)wcslen(path) : 0);
    return Open(narrowPath.m_chars, mode, flags, bufferSize);
}

// A path with a directory in it is looked for on disk before the asset indexes, unless they come first.
static bool AssetPathIsOnDisk(const char* path) {
    return !g_assetsByPath && (strchr(path, '\\') != NULL || strchr(path, '/') != NULL);
}

int AssetStream::Open(const char* path, eFileMode mode, eFileFlags flags, int bufferSize) {
    g_assetMutex.Lock();
    int result = FR_OpenFailed;
    if (path != NULL) {
        bool triedDisk = false;
        if (AssetPathIsOnDisk(path)) {
            result = FileStream::Open(path, mode, flags | FF_TriedOnDisk, bufferSize);
            triedDisk = true;
        }
        if (result != FR_Ok) {
            AssetEntry* entry;
            if (g_pBaseAssetIndex != NULL && (entry = FindAsset(path, &m_archive)) != NULL) {
                result = OpenEntry(entry, m_archive, mode, flags, bufferSize, false);
                if (m_archive != NULL) {
                    SetPath(path);
                    if (triedDisk && result != FR_Ok) {
                        SetLastError(ERROR_FILE_NOT_FOUND);
                    }
                }
            } else if (!triedDisk) {
                result = FileStream::Open(path, mode, flags, bufferSize);
            } else {
                SetLastError(ERROR_FILE_NOT_FOUND);
            }
        }
        if (result == FR_Ok) {
            g_openAssetStreams++;
        }
    }
    ReleaseMutex(g_assetMutex.m_handle);
    return result;
}

int AssetStream::OpenEntry(AssetEntry* entry, FpkArchive* archive, eFileMode mode, eFileFlags flags,
                           int bufferSize, bool lock) {
    if (lock) {
        g_assetMutex.Lock();
    }
    m_archive = archive;
    if (archive == NULL) {
        m_archive = FindAssetArchive(entry);
    }
    int result;
    if (m_archive != NULL) {
        if (mode != FM_Read) {
            result = FR_BadMode;
            goto done;
        }
        m_mode = FM_Read;
        SetPath(entry->name.m_chars);
        m_entry = entry;
        result = FR_Ok;
    } else {
        // A loose file: its path is the folder's root, the folder and the name.
        String path;
        path = entry->path.m_chars + *EntryContainer(entry) + entry->name;
        result = FileStream::Open(path.m_chars, mode, flags, bufferSize);
        if (result != FR_Ok) {
            goto done;
        }
    }
    entry->openCount++;
done:
    if (lock) {
        if (result == FR_Ok) {
            g_openAssetStreams++;
        }
        ReleaseMutex(g_assetMutex.m_handle);
    }
    return result;
}

int AssetStream::Close() {
    int result = 0;
    if (!IsOpen()) {
        return 0;
    }
    AssetEntry* entry = m_entry;
    if (entry != NULL) {
        entry->position = 0;
        m_entry = NULL;
        m_archive = NULL;
        m_path.Clear();
    } else {
        result = FileStream::Close();
    }
    InterlockedDecrement(&g_openAssetStreams);
    return result;
}

DWORD AssetStream::GetLength() {
    if (m_entry != NULL) {
        return m_entry->size;
    }
    return FileStream::GetLength();
}

bool AssetStream::IsOpen() {
    if (m_entry != NULL) {
        return true;
    }
    return GetHandle() != NULL;
}

DWORD AssetStream::Seek(LONG distance, DWORD method) {
    if (m_entry != NULL) {
        return m_entry->Seek(distance, method);
    }
    return FileStream::Seek(distance, method);
}

DWORD AssetStream::Read(void* dest, DWORD count) {
    if (m_entry != NULL) {
        return m_archive->ReadEntry(count, m_entry, dest);
    }
    return FileStream::Read(dest, count);
}

bool AssetExists(const char* path) {
    bool triedDisk = false;
    if (AssetPathIsOnDisk(path)) {
        triedDisk = true;
        if (DoesPathExist(path)) {
            return true;
        }
    }
    if (g_pBaseAssetIndex != NULL && FindAsset(path, NULL) != NULL) {
        return true;
    }
    if (triedDisk) {
        return false;
    }
    return DoesPathExist(path);
}

unsigned long* ReadAssetFile(const char* path, eFileFlags flags) {
    bool triedDisk = false;
    unsigned long* data = NULL;
    if (AssetPathIsOnDisk(path)) {
        triedDisk = true;
        data = ReadAllBytes(path, flags);
        if (data != NULL) {
            return data;
        }
    }
    if (g_pBaseAssetIndex != NULL && FindAsset(path, NULL) != NULL) {
        AssetStream file;
        file.Open(path, FM_Read, FF_None, FILE_STREAM_BUFFER_SIZE);
        if (file.AssetStream::IsOpen()) {
            unsigned long read = 0;
            unsigned long length = file.GetLength();
            if (length != 0) {
                data = (unsigned long*)operator new(length + sizeof(unsigned long));
                if (data != NULL) {
                    *data = length;
                    read = file.AssetStream::Read(data + 1, length);
                }
            }
            file.Close();
            if (read == 0 && data != NULL) {
                operator delete[](data);
                data = NULL;
            }
        }
        return data;
    }
    if (!triedDisk) {
        return ReadAllBytes(path, flags);
    }
    return data;
}

int CopyAssetFile(const char* srcPath, const char* destPath, bool overwrite) {
    if (!overwrite && DoesPathExist(destPath)) {
        SetLastError(ERROR_FILE_EXISTS);
        return 2;
    }
    bool triedDisk = false;
    if (AssetPathIsOnDisk(srcPath)) {
        triedDisk = true;
        if (CopyFileA(srcPath, destPath, !overwrite)) {
            return 0;
        }
    }
    if (g_pBaseAssetIndex == NULL) {
        if (!triedDisk) {
            return CopyFileA(srcPath, destPath, !overwrite) ? 0 : 1;
        }
        return 1;
    }
    AssetEntry* entry = FindAsset(srcPath, NULL);
    if (entry != NULL && entry->container != NULL &&
        EntryContainer(entry)->m_chars[EntryContainer(entry)->Length() - 1] != '\\') {
        // In an archive: read it whole and write it out.
        FileStream file;
        int result = file.Open(destPath, FM_Write, FF_None, FILE_STREAM_BUFFER_SIZE);
        if (result == FR_Ok) {
            result = 1;
            unsigned long* data = ReadAssetFile(srcPath, FF_None);
            if (data != NULL) {
                if (file.Write(data + 1, *data) == *data) {
                    result = 0;
                }
                operator delete[](data);
            }
            file.Close();
        }
        return result;
    }
    if (triedDisk) {
        return 1;
    }
    if (entry != NULL) {
        String path = EntryContainer(entry)->m_chars + entry->name;
        return CopyFileOnDisk(path.m_chars, destPath, overwrite);
    }
    return CopyFileOnDisk(srcPath, destPath, overwrite);
}

AssetIndex* MountAssetIndex(const char* dir, const char* virtualRoot) {
    AssetIndex* index = NULL;
    if (g_pAssetIndexes == NULL) {
        g_pAssetIndexes = new NiTArray<AssetIndex*>;
    }
    index = new AssetIndex(dir, virtualRoot, NULL, NULL, NULL);
    g_pAssetIndexes->Add(index);
    return index;
}

void UnmountAssetIndex(AssetIndex* index) {
    NiTArray<AssetIndex*>* indexes = g_pAssetIndexes;
    if (indexes == NULL) {
        return;
    }
    for (unsigned int i = 0; i < indexes->GetAllocatedSize(); i++) {
        if (indexes->GetAt(i) == index) {
            indexes->RemoveAt(i);
            delete index;
            g_pAssetIndexes->Compact();
            return;
        }
    }
}

void UnmountAllAssetIndexes(bool freeList) {
    if (g_pAssetIndexes != NULL) {
        for (unsigned int i = 0; i < g_pAssetIndexes->GetSize(); i++) {
            AssetIndex* index = g_pAssetIndexes->GetAt(i);
            if (index != NULL) {
                delete index;
            }
        }
        g_pAssetIndexes->RemoveAll();
    }
    if (freeList && g_pAssetIndexes != NULL) {
        delete g_pAssetIndexes;
        g_pAssetIndexes = NULL;
    }
}

void ShutdownAssetIndexes() {
#ifdef PIRATES_MODERN
    if (g_pHighResAssetIndex != NULL) {
        delete g_pHighResAssetIndex;
        g_pHighResAssetIndex = NULL;
    }
#endif
    if (g_pBaseAssetIndex != NULL) {
        delete g_pBaseAssetIndex;
        g_pBaseAssetIndex = NULL;
    }
    UnmountAllAssetIndexes(true);
}

static AssetEntry* FindAssetIn(AssetIndex* index, const char* path, FpkArchive** archive) {
    AssetEntry* entry = NULL;
    if (*path != '\0') {
        entry = index->Find(path);
    }
    if (archive != NULL) {
        *archive = index->FindArchive(entry);
    }
    return entry;
}

// The mounted indexes are searched last mounted first, then the base index.
AssetEntry* FindAsset(const char* path, FpkArchive** archive) {
    if (path != NULL && *path != '\0') {
        if (g_pAssetIndexes != NULL) {
            for (int i = (int)g_pAssetIndexes->GetSize() - 1; i >= 0; i--) {
                AssetEntry* entry = FindAssetIn(g_pAssetIndexes->GetAt(i), path, archive);
                if (entry != NULL) {
                    return entry;
                }
            }
        }
        if (g_pBaseAssetIndex != NULL) {
            AssetEntry* entry = FindAssetIn(g_pBaseAssetIndex, path, archive);
            if (entry != NULL) {
                return entry;
            }
        }
    }
    if (archive != NULL) {
        *archive = NULL;
    }
    return NULL;
}

FpkArchive* FindAssetArchive(AssetEntry* entry) {
    if (g_pAssetIndexes != NULL) {
        for (int i = (int)g_pAssetIndexes->GetSize() - 1; i >= 0; i--) {
            FpkArchive* archive = g_pAssetIndexes->GetAt(i)->FindArchive(entry);
            if (archive != NULL) {
                return archive;
            }
        }
    }
    return g_pBaseAssetIndex->FindArchive(entry);
}

// Opens an FPK archive (".FPK" is added to a name without an extension) and reads its directory into entries,
// which is created if NULL; returns the number of entries added.
int FpkArchive::OpenArchive(const char* path, AssetMap* entries, bool replaceNewer) {
    int added = 0;
    String name;
    name = path;
    if (name.ReverseFind('.', name.Length() - 1) < 0) {
        name += ".";
        name += "FPK";
    }
    if (Open(name.m_chars, FM_Read, FF_None, 0) == 0) {
        MapIntoMemory();
        if (entries == NULL) {
            entries = new AssetMap(ASSET_MAP_HASH_SIZE);
            m_entries = entries;
        }
        added = ReadDirectory(entries, replaceNewer);
    }
    return added;
}

void FpkArchive::CloseArchive() {
    Close();
    if (m_entries != NULL) {
        delete m_entries;
        m_entries = NULL;
    }
}

int FpkArchive::ReadDirectory(AssetMap* entries, bool replaceNewer) {
    int added = 0;
    if (entries == NULL || !IsOpen()) {
        return added;
    }
    if (Read(&m_version, 4) != 4 || m_version > FPK_MAX_VERSION) {
        return added;
    }
    unsigned int count;
    if (Read(&count, 4) != 4) {
        return added;
    }
    for (unsigned int i = 0; i < count; i++) {
        AssetEntry* entry = new AssetEntry;
        if (entry != NULL && ReadEntryHeader(entry) && entries->Add(entry, replaceNewer)) {
            added++;
        }
    }
    return added;
}

// Reads from an archive member at its position; a count of 0 reads the whole member.
DWORD FpkArchive::ReadEntry(DWORD count, AssetEntry* entry, void* dest) {
    m_lock.Lock();
    DWORD done = 0;
    if (entry != NULL && dest != NULL) {
        if (count == 0) {
            count = entry->size;
        }
        if (entry->position + count > entry->size) {
            count = entry->size - entry->position;
        }
        if (count > 0) {
            Seek(entry->offset + entry->position, FILE_BEGIN);
            done = Read(dest, count);
            entry->position += done;
        }
    }
    ReleaseMutex(m_lock.m_handle);
    return done;
}

unsigned int AssetEntry::Seek(LONG distance, DWORD method) {
    AssetEntry* entry = this;
    unsigned int target = 0;
    if (entry == NULL) {
        return target;
    }
    if (distance == 0 && method == FILE_CURRENT) {
        return entry->position;
    }
    switch (method) {
    case FILE_BEGIN:
        if (distance > 0) {
            target = entry->size;
            if ((unsigned int)distance <= target) {
                entry->position = distance;
                return distance;
            }
        }
        break;
    case FILE_CURRENT:
        target = entry->position;
        if (distance < 0) {
            if ((unsigned int)-distance >= target) {
                target = 0;
            } else {
                target += distance;
            }
        } else {
            target += distance;
            if (target > entry->size) {
                target = entry->size;
            }
        }
        break;
    case FILE_END:
        target = entry->size;
        if (distance < 0) {
            if ((unsigned int)-distance > target) {
                target = 0;
            } else {
                target += distance;
            }
        }
        break;
    }
    entry->position = target;
    return target;
}

void AssetEntry::Set(String* container, const char* name, const FILETIME* time, unsigned int size,
                     const char* path) {
    this->container = container;
    this->name = name;
    _strlwr(this->name.m_chars);
    this->time = *time;
    this->size = size;
    if (path != NULL && *path != '\0') {
        this->path = path;
    } else {
        this->path.Clear();
    }
    offset = 0;
    position = 0;
    HashName();
}

void AssetEntry::HashName() {
    const unsigned char* p = (const unsigned char*)name.m_chars;
    unsigned int crc = 0xffffffff;
    for (int n = name.Length(); n != 0; n--) {
        crc = (crc >> 8) ^ g_assetNameCrc.table[(*p ^ crc) & 0xff];
        p++;
    }
    nameCrc = crc;
}

// An FPK directory entry: the name's length, the name (each byte stored plus one, padded to four bytes), the
// file time, the size and the offset.
bool FpkArchive::ReadEntryHeader(AssetEntry* entry) {
    bool ok = IsOpen();
    int nameLength;
    ok &= Read(&nameLength, 4) == 4;
    if (nameLength > 0) {
        ok &= Read(entry->name.GetBuffer(nameLength), nameLength) == (DWORD)nameLength;
        entry->name.ReleaseBuffer(nameLength);
        entry->name.Decrypt();
    } else {
        ok = false;
    }
    entry->container = new String(m_path.m_chars);
    int length = entry->name.Length();
    Seek(((length + 3) & ~3) - length, FILE_CURRENT);
    ok &= Read(&entry->time, 8) == 8;
    ok &= Read(&entry->size, 4) == 4;
    ok &= Read(&entry->offset, 4) == 4;
    entry->position = 0;
    entry->HashName();
    return ok;
}

FileCopyJob::FileCopyJob(AssetIndex* assetIndex, const char* sourceDir, const char* destDir, const char* patterns,
                         const char* virtualRoot, bool deleteWhenDone)
    : Thread(4, 0) {
    m_assetIndex = assetIndex;
    m_patterns = patterns;
    m_destDir = destDir;
    PathToBackslashes(m_destDir);
    PathAppendBackslash(m_destDir);
    m_sourceDir = sourceDir;
    PathToBackslashes(m_sourceDir);
    PathAppendBackslash(m_sourceDir);
    if (virtualRoot != NULL && *virtualRoot != '\0') {
        m_virtualRoot = virtualRoot;
        PathToBackslashes(m_virtualRoot);
    } else {
        m_virtualRoot.Clear();
    }
    m_deleteWhenDone = deleteWhenDone;
}

void FileCopyJob::Run() {
    g_fileMutex.Lock();
    int start = 0;
    do {
        int end = m_patterns.Find(';', start);
        int count;
        if (end < 0) {
            count = m_patterns.Length() - start;
        } else {
            count = end - start;
            end++;
        }
        CopyMatching(m_sourceDir.m_chars, m_patterns.Mid(start, count).m_chars);
        start = end;
    } while (start >= 0);
    ReleaseMutex(g_fileMutex.m_handle);
}

// Copies the files of dir that match pattern, then recurses into its subfolders.
void FileCopyJob::CopyMatching(const char* dir, const char* pattern) {
    String path;
    if (*pattern == '\0') {
        return;
    }
    WIN32_FIND_DATAA found;
    path = dir;
    PathAppendBackslash(path);
    path += pattern;
    HANDLE search = FindFirstFileA(path.m_chars, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if ((found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_DIRECTORY))
                == 0) {
                Thread::Idle();
                CopyOneFile(dir, &found);
            }
        } while (FindNextFileA(search, &found));
        FindClose(search);
    }
    path = dir;
    PathAppendBackslash(path);
    path += "*.*";
    search = FindFirstFileA(path.m_chars, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if ((found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == 0
                && (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && strcmp(found.cFileName, ".") != 0
                && strcmp(found.cFileName, "..") != 0) {
                path = dir;
                PathAppendBackslash(path);
                path += found.cFileName;
                CopyMatching(path.m_chars, pattern);
            }
        } while (FindNextFileA(search, &found));
        FindClose(search);
    }
}

// Copies one file into the same relative folder under destDir and adds it to the asset index, unless the copy there
// is current, the copy fails or the job is told to stop.
void FileCopyJob::CopyOneFile(const char* dir, const WIN32_FIND_DATAA* found) {
    String drive;
    String relative;
    relative = dir;
    PathAppendBackslash(relative);
    if (relative.m_chars[1] == ':') {
        if (relative.m_chars[2] == '\\') {
            drive = relative.Left(3);
            relative.Delete(0, 3);
        } else {
            drive = relative.Left(2);
            relative.Delete(0, 2);
        }
    } else if (relative.m_chars[0] == '\\') {
        if (relative.m_chars[1] == '\\') {
            drive = relative.Left(2);
            relative.Delete(0, 2);
        } else {
            drive = relative.Left(1);
            relative.Delete(0, 1);
        }
    } else {
        drive.Clear();
    }
    CreateDirs(relative.m_chars);
    String* container = new String(m_destDir + relative);
    AssetEntry* entry;
    if (!g_assetsByPath) {
        entry = new AssetEntry(container, found->cFileName, &found->ftLastWriteTime, found->nFileSizeLow, NULL);
    } else {
        int rootLength = m_virtualRoot.Length();
        if (rootLength != 0 && _strnicmp(container->m_chars, m_virtualRoot.m_chars, rootLength) == 0) {
            container->Delete(0, rootLength);
        }
        entry = new AssetEntry(NULL, (*container + found->cFileName).m_chars, &found->ftLastWriteTime,
                               found->nFileSizeLow, m_virtualRoot.m_chars);
    }
    relative += found->cFileName;
    bool skipped;
    {
        String destPath = m_destDir + relative;
        String srcPath = drive + relative;
        skipped = IsFileCopyCurrent(srcPath.m_chars, destPath.m_chars)
                  || !CopyFileExA(srcPath.m_chars, destPath.m_chars, ProgressRoutine, this, NULL,
                                  COPY_FILE_FAIL_IF_EXISTS)
                  || m_stopRequested;
    }
    if (skipped) {
        if (entry != NULL) {
            delete entry;
        }
        delete container;
    } else {
        SuspendStringTables();
        bool streamsClosed;
        do {
            g_assetMutex.Lock();
            streamsClosed = true;
            if (g_openAssetStreams != 0) {
                ReleaseMutex(g_assetMutex.m_handle);
                streamsClosed = false;
            }
            Thread::Idle();
        } while (!streamsClosed);
        m_assetIndex->Refresh(entry);
        ReleaseMutex(g_assetMutex.m_handle);
        ResumeStringTables();
    }
}

// True if dest exists with src's size and write time; a dest that differs is deleted.
bool IsFileCopyCurrent(const char* src, const char* dest) {
    bool current = false;
    if (DoesPathExist(dest)) {
        WIN32_FIND_DATAA srcData;
        HANDLE srcSearch = FindFirstFileA(src, &srcData);
        if (srcSearch != INVALID_HANDLE_VALUE) {
            WIN32_FIND_DATAA destData;
            HANDLE destSearch = FindFirstFileA(dest, &destData);
            if (destSearch != INVALID_HANDLE_VALUE) {
                if (destData.nFileSizeLow == srcData.nFileSizeLow
                    && CompareFileTime(&destData.ftLastWriteTime, &srcData.ftLastWriteTime) == 0) {
                    current = true;
                }
                FindClose(destSearch);
                if (!current) {
                    DeleteFileA(dest);
                }
            }
            FindClose(srcSearch);
        }
    }
    return current;
}

// Creates each folder of relativeDir under destDir.
void FileCopyJob::CreateDirs(const char* relativeDir) {
    String path;
    String relative;
    relative = relativeDir;
    path.Assign(m_destDir.m_chars, m_destDir.Length());
    int start = 0;
    int end = relative.Find('\\', 0);
    while (end != -1) {
        end++;
        path += relative.Mid(start, end - start);
        CreateDirectoryA(path.m_chars, NULL);
        start = end;
        end = relative.Find('\\', end);
    }
}

DWORD CALLBACK ProgressRoutine(LARGE_INTEGER totalSize, LARGE_INTEGER transferred, LARGE_INTEGER streamSize,
                               LARGE_INTEGER streamTransferred, DWORD streamNumber, DWORD reason, HANDLE src,
                               HANDLE dest, LPVOID data) {
    if (static_cast<FileCopyJob*>(data)->m_stopRequested) {
        return PROGRESS_CANCEL;
    }
    Thread::Idle();
    return PROGRESS_CONTINUE;
}

FileCopyJob::~FileCopyJob() {
    StopAndWait();
}

void FileCopyJob::OnExit() {
    if (m_deleteWhenDone) {
        delete this;
    }
}
