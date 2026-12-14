#ifndef CORE_ASSETINDEX_H
#define CORE_ASSETINDEX_H

#include <NiFile.h>
#include <NiTPointerList.h>
#include <NiTPointerMap.h>
#include <NiTStringMap.h>

#include "core/FileStream.h"
#include "core/String.h"
#include "core/Thread.h"
#include "game/GameTypes.h"

// The asset index: every file of the game's folders and FPK archives by name, the archives, and the stream that
// reads a file from either.

// One file of the asset index: a member of an FPK archive, or a loose file.
struct AssetEntry {
    FILETIME time;
    String name;  // lower case
    String path;
    String* container;  // the archive or folder the entry is in
    unsigned int position;
    unsigned int size;
    unsigned int offset;
    unsigned int nameCrc;
    int openCount;  // incremented by every open; never read

    AssetEntry() : container(NULL), position(0), size(0), offset(0), nameCrc(0), openCount(0) {
        time.dwLowDateTime = 0;
        time.dwHighDateTime = 0;
    }
    AssetEntry(String* container, const char* name, const FILETIME* time, unsigned int size, const char* path)
        : openCount(0) {
        Set(container, name, time, size, path);
    }
    ~AssetEntry();

    void Set(String* container, const char* name, const FILETIME* time, unsigned int size, const char* path);
    void HashName();
    // Moves an archive member's read position, clamped to the member.
    unsigned int Seek(LONG distance, DWORD method);
};

struct AssetMap;

// An FPK archive: the stream over the archive file and its directory. It adds no virtual function of its own, so
// its vtable is FileStream's (the linker merged the two).
class FpkArchive : public FileStream {
public:
    FpkArchive() : m_entries(NULL), m_version(2) {}
    virtual ~FpkArchive();

    int OpenArchive(const char* path, AssetMap* entries, bool replaceNewer);
    void CloseArchive();
    int ReadDirectory(AssetMap* entries, bool replaceNewer);
    bool ReadEntryHeader(AssetEntry* entry);
    DWORD ReadEntry(DWORD count, AssetEntry* entry, void* dest);

    AssetMap* m_entries;
    Mutex m_lock;
    unsigned int m_version;
};

// The files of one source by the CRC of their lower-case names, and the folder strings the entries point into.
struct AssetMap {
    explicit AssetMap(unsigned int hashSize);
    ~AssetMap() {
        Clear(true);
    }

    void Clear(bool deleteAll);
    AssetEntry* Find(const char* path);
    int ScanFolder(const char* dir, bool mountArchives, const char* virtualRoot);
    bool Add(AssetEntry* entry, bool replace);
    void AddFolder(String* folder);

    NiTPointerMap<unsigned int, AssetEntry*> m_entries;
    NiTPointerList<String*> m_folders;
};

// All the game's assets: the loose files, and each mounted FPK archive by its upper-case file name.
struct AssetIndex : AssetMap {
    // Mounts sourceDir (and dir, the copy destination, when there is one): Mount with the folders in this order.
    AssetIndex(const char* sourceDir, const char* virtualRoot, const char* dir, const char* patterns,
               Thread** copyJob);
    ~AssetIndex() {
        UnmountAll();
    }

    void Mount(const char* dir, const char* virtualRoot, const char* sourceDir, const char* patterns,
               Thread** copyJob);
    void UnmountAll();
    void ScanArchives(const char* dir, const char* virtualRoot);
    int OpenArchive(const char* path, bool replaceNewer);
    void Refresh(AssetEntry* entry);
    FpkArchive* FindArchive(AssetEntry* entry);

    NiTStringPointerMap<FpkArchive*> m_archives;
};

// A file stream that also opens files packed in the game's archives.
class AssetStream : public FileStream {
public:
    AssetStream() : m_archive(NULL), m_entry(NULL) {}
    virtual ~AssetStream() {
        Close();
    }

    virtual int OpenWide(const wchar_t* path, eFileMode mode, eFileFlags flags, int bufferSize);
    virtual int Open(const char* path, eFileMode mode, eFileFlags flags, int bufferSize);
    virtual int Close();
    virtual DWORD GetLength();
    virtual bool IsOpen();
    virtual DWORD Seek(LONG distance, DWORD method);
    virtual DWORD Read(void* dest, DWORD count);

    // The archive half of Open: an entry already found (its archive too, or NULL to look it up).
    int OpenEntry(AssetEntry* entry, FpkArchive* archive, eFileMode mode, eFileFlags flags, int bufferSize,
                  bool lock);

    FpkArchive* m_archive;
    AssetEntry* m_entry;  // NULL for a loose file
};

// A worker thread that copies the files of a folder that match a list of patterns into a destination folder and
// adds each copied file to the asset index.
class FileCopyJob : public Thread {
public:
    FileCopyJob(AssetIndex* assetIndex, const char* sourceDir, const char* destDir, const char* patterns,
                const char* virtualRoot, bool deleteWhenDone);
    virtual ~FileCopyJob();
    virtual void Run();
    virtual void OnExit();

    void CopyMatching(const char* dir, const char* pattern);
    void CopyOneFile(const char* dir, const WIN32_FIND_DATAA* found);
    void CreateDirs(const char* relativeDir);

    bool m_deleteWhenDone;
    AssetIndex* m_assetIndex;
    String m_patterns;  // ';'-separated
    String m_destDir;
    String m_sourceDir;
    String m_virtualRoot;  // stripped from the destination folder to make the asset name, if not empty
};

bool IsFileCopyCurrent(const char* src, const char* dest);
DWORD CALLBACK ProgressRoutine(LARGE_INTEGER totalSize, LARGE_INTEGER transferred, LARGE_INTEGER streamSize,
                               LARGE_INTEGER streamTransferred, DWORD streamNumber, DWORD reason, HANDLE src,
                               HANDLE dest, LPVOID data);

#ifdef PIRATES_MODERN
// Config.ini [Modern] HighResAssets (or /HIGHRES): denser textures from the High Res Assets folder, for the textures
// the engine makes for the GPU only (see FindHighResAsset); everything else reads the normal files.
extern bool g_bHighResAssets;
// Scans dir into g_pHighResAssetIndex and logs how many textures it holds. Does nothing when it is already mounted.
void MountHighResAssets(const char* dir);
// True when the High Res Assets folder in the game folder holds a texture (the options page's row; scanned once).
bool HasHighResAssets();
// True when the High Res Assets folder would serve this texture name to the engine (the option is on, the folder holds
// the file and nothing else overrides it): the texture is then denser than the original and wants mipmaps.
bool IsHighResAsset(const char* path);
#endif

bool AssetExists(const char* path);
// The whole file: a length word, then the bytes; NULL when it cannot be read. Freed with operator delete[].
unsigned long* ReadAssetFile(const char* path, eFileFlags flags);
// 0 when copied; 2 when the destination exists and overwrite is false; else 1.
int CopyAssetFile(const char* srcPath, const char* destPath, bool overwrite);

AssetIndex* MountAssetIndex(const char* dir, const char* virtualRoot);
void UnmountAssetIndex(AssetIndex* index);
void UnmountAllAssetIndexes(bool freeList);
// Deletes g_pBaseAssetIndex and unmounts every other asset index.
void ShutdownAssetIndexes();
AssetEntry* FindAsset(const char* path, FpkArchive** archive);
FpkArchive* FindAssetArchive(AssetEntry* entry);
// Gamebryo's existence test for the files it loads, answered from the asset index (true when missing).
bool AssetMissing(const char* path);

// Gamebryo's file interface over an asset stream (the class NiFile's create callback makes). The engine opens every
// file it loads (NIF, KF, KFM, textures, shaders) through it, so they come from the asset index and the FPKs.
#ifdef PIRATES_MODERN
// Gamebryo 1.2.2's NiFile: the same virtuals as the original's (destructor, bool, Seek, Read, Write), plus the file
// size, virtual in our engine port (the texture loader asks for it).
class AssetFile : public NiFile {
public:
    AssetFile(const char* path, int niFileMode, unsigned int bufferSize);
    virtual ~AssetFile();
    virtual operator bool() const;
    virtual unsigned int Read(void* buffer, unsigned int bytes);
    virtual unsigned int Write(const void* buffer, unsigned int bytes);
    virtual void Seek(int offset, int whence);
    virtual unsigned int GetFileSize() const;

    static NiFile* Create(const char* path, NiFile::OpenMode niFileMode, unsigned int bufferSize);
    // NiFile's existence test: the asset index's answer (AssetMissing's, the other way round).
    static bool Accessible(const char* path, NiFile::OpenMode niFileMode);

    AssetStream* m_stream;
};
#else
class AssetFile {
public:
    AssetFile(const char* path, int niFileMode, unsigned int bufferSize);
    virtual ~AssetFile();
    virtual operator bool() const;
    virtual unsigned int Read(void* buffer, unsigned int bytes);
    virtual unsigned int Write(const void* buffer, unsigned int bytes);
    virtual void Seek(int offset, int whence);

    static AssetFile* Create(const char* path, int niFileMode, unsigned int bufferSize);

    AssetStream* m_stream;
};
#endif

#endif
