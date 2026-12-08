// win32_file.cpp - files, directories and path handling for the Win32 compatibility layer (win32_compat.h).
//
// Paths: the engine builds Windows-style names (backslashes) and relies on case-insensitive file systems. HostPath()
// converts to the host's spelling: separators become '/', and a component that exists only with different letter case
// is replaced by the real name (directory listings are cached and revalidated against directory metadata).
//
// I/O: every read and write completes before the call returns. ReadFile/WriteFile with an OVERLAPPED use its offset
// (pread/pwrite), signal its event and report ERROR_HANDLE_EOF through GetOverlappedResult; ReadFileEx queues its
// completion routine for the calling thread, which runs it from the next alertable wait (SleepEx and friends).
#include "win32_internal.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/sendfile.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <algorithm>
#include <limits>
#include <map>
#include <unordered_map>

namespace w32
{
void QueueCompletion(LPOVERLAPPED_COMPLETION_ROUTINE routine, DWORD error, DWORD bytes, LPOVERLAPPED overlapped);

// ---- paths --------------------------------------------------------------------------------------------------------
namespace
{
struct DirIndex
{
    dev_t device{};
    ino_t inode{};
    timespec mtime{};
    timespec ctime{};
    std::unordered_map<std::string, std::string> byLower; // lower-case name -> real name
};
std::mutex g_dirLock;
Immortal<std::map<std::string, DirIndex>> g_dirsStorage; // never destroyed: see Immortal
std::map<std::string, DirIndex> &g_dirs = g_dirsStorage.get();

std::string Lower(const std::string &s)
{
    std::string out = s;
    for (char &c : out)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return out;
}

// The real spelling of `name` inside directory `dir` ("" if there is none), via the cached index of that directory.
std::string FindInsensitive(const std::string &dir, const std::string &name)
{
    struct stat st;
    const std::string dirPath = dir.empty() ? "." : dir;
    if (stat(dirPath.c_str(), &st) != 0)
        return std::string();
    std::lock_guard<std::mutex> lock(g_dirLock);
    DirIndex &index = g_dirs[dirPath];
    if (index.byLower.empty() || index.device != st.st_dev || index.inode != st.st_ino ||
        index.mtime.tv_sec != st.st_mtim.tv_sec || index.mtime.tv_nsec != st.st_mtim.tv_nsec ||
        index.ctime.tv_sec != st.st_ctim.tv_sec || index.ctime.tv_nsec != st.st_ctim.tv_nsec)
    {
        index.byLower.clear();
        index.device = st.st_dev;
        index.inode = st.st_ino;
        index.mtime = st.st_mtim;
        index.ctime = st.st_ctim;
        if (DIR *d = opendir(dirPath.c_str()))
        {
            while (dirent *e = readdir(d))
                index.byLower.emplace(Lower(e->d_name), e->d_name);
            closedir(d);
        }
    }
    auto it = index.byLower.find(Lower(name));
    return it == index.byLower.end() ? std::string() : it->second;
}
} // namespace

std::string HostPath(const char *path)
{
    if (!path)
        return std::string();
    std::string p(path);
    for (char &c : p)
        if (c == '\\')
            c = '/';
    struct stat st;
    if (stat(p.c_str(), &st) == 0 || lstat(p.c_str(), &st) == 0)
        return p; // exists as written
    // Rebuild component by component, swapping in the existing spelling wherever only the case differs.
    std::string out;
    size_t pos = 0;
    if (!p.empty() && p[0] == '/')
    {
        out = "/";
        pos = 1;
    }
    bool resolving = true;
    while (pos <= p.size())
    {
        size_t end = p.find('/', pos);
        if (end == std::string::npos)
            end = p.size();
        const std::string comp = p.substr(pos, end - pos);
        if (!comp.empty())
        {
            std::string real = comp;
            if (resolving && comp != "." && comp != "..")
            {
                std::string candidate = out + comp;
                struct stat cs;
                if (lstat(candidate.c_str(), &cs) != 0)
                {
                    const std::string found = FindInsensitive(out, comp);
                    if (found.empty())
                        resolving = false; // the rest does not exist yet: keep it as written
                    else
                        real = found;
                }
            }
            out += real;
            if (end < p.size())
                out += '/';
        }
        else if (end < p.size() && !out.empty() && out.back() != '/')
            out += '/';
        pos = end + 1;
        if (end == p.size())
            break;
    }
    return out;
}

// ---- file objects -------------------------------------------------------------------------------------------------
struct File : Object
{
    File(int f, bool ov) : Object(Kind::File), fd(f), overlapped(ov) {}
    ~File() override
    {
        if (deleteDirectory >= 0)
        {
            struct stat entry;
            if (fstatat(deleteDirectory, deleteName.c_str(), &entry, AT_SYMLINK_NOFOLLOW) == 0 &&
                entry.st_dev == deleteDevice && entry.st_ino == deleteInode)
                unlinkat(deleteDirectory, deleteName.c_str(), 0);
            close(deleteDirectory);
        }
        if (fd >= 0)
            close(fd);
    }
    int fd;
    bool overlapped;
    int deleteDirectory = -1;
    std::string deleteName;
    dev_t deleteDevice{};
    ino_t deleteInode{};
};

static File *AcquireFile(HANDLE h) { return static_cast<File *>(AcquireKind(h, Kind::File)); }

struct FindEntry
{
    std::string name;
    DWORD attributes;
    uint64_t size;
    FILETIME created, accessed, written;
    int64_t timeCreate, timeAccess, timeWrite;
};

struct Find : Object
{
    Find() : Object(Kind::Find) {}
    std::vector<FindEntry> entries;
    size_t next = 0;
};

static DWORD AttributesFromStat(const struct stat &st)
{
    DWORD a = 0;
    if (S_ISDIR(st.st_mode))
        a |= FILE_ATTRIBUTE_DIRECTORY;
    if (!(st.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)))
        a |= FILE_ATTRIBUTE_READONLY;
    return a ? a : FILE_ATTRIBUTE_NORMAL;
}

static FILETIME FileTimeOf(const timespec &ts) { return UnixToFileTime(ts.tv_sec, ts.tv_nsec); }

static FindEntry EntryFromStat(const std::string &name, const struct stat &st)
{
    FindEntry e;
    e.name = name;
    e.attributes = AttributesFromStat(st);
    e.size = S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size;
    e.written = FileTimeOf(st.st_mtim);
    e.accessed = FileTimeOf(st.st_atim);
    e.created = FileTimeOf(st.st_ctim); // no portable birth time through stat(); status-change time is the closest
    e.timeWrite = st.st_mtim.tv_sec;
    e.timeAccess = st.st_atim.tv_sec;
    e.timeCreate = st.st_ctim.tv_sec;
    return e;
}

// ---- files --------------------------------------------------------------------------------------------------------
} // namespace w32

using namespace w32;

HANDLE CreateFileA(LPCSTR name, DWORD access, DWORD, LPSECURITY_ATTRIBUTES, DWORD disposition, DWORD flags, HANDLE)
{
    if (!name || !*name)
    {
        SetError(w32::kErrorInvalidParameter);
        return INVALID_HANDLE_VALUE;
    }
    const std::string path = HostPath(name);
    int oflag = O_CLOEXEC;
    const bool read = (access & GENERIC_READ) != 0;
    const bool write = (access & (GENERIC_WRITE | GENERIC_ALL | FILE_APPEND_DATA)) != 0;
    oflag |= (read && write) ? O_RDWR : (write ? O_WRONLY : O_RDONLY);
    if ((access & FILE_APPEND_DATA) && !(access & GENERIC_WRITE))
        oflag |= O_APPEND;
    switch (disposition)
    {
    case CREATE_NEW: oflag |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: oflag |= O_CREAT | O_TRUNC; break;
    case OPEN_EXISTING: break;
    case OPEN_ALWAYS: oflag |= O_CREAT; break;
    case TRUNCATE_EXISTING: oflag |= O_TRUNC; break;
    default:
        SetError(w32::kErrorInvalidParameter);
        return INVALID_HANDLE_VALUE;
    }
    int directory = AT_FDCWD;
    const char *nameInDirectory = path.c_str();
    if (flags & FILE_FLAG_DELETE_ON_CLOSE)
    {
        const size_t slash = path.find_last_of('/');
        const std::string parent = slash == std::string::npos ? "." : path.substr(0, slash == 0 ? 1 : slash);
        if (slash != std::string::npos)
            nameInDirectory += slash + 1;
        directory = open(parent.c_str(), O_PATH | O_DIRECTORY | O_CLOEXEC);
        if (directory < 0)
        {
            SetErrnoError();
            return INVALID_HANDLE_VALUE;
        }
    }
    struct stat before;
    const bool existed = fstatat(directory, nameInDirectory, &before, 0) == 0;
    const int fd = openat(directory, nameInDirectory, oflag, 0666);
    if (fd < 0)
    {
        if (errno == EEXIST)
            SetError(80); // ERROR_FILE_EXISTS
        else if (errno == EISDIR && !write)
            SetError(5);
        else
            SetErrnoError();
        if (directory != AT_FDCWD)
            close(directory);
        return INVALID_HANDLE_VALUE;
    }
    auto *f = new File(fd, (flags & FILE_FLAG_OVERLAPPED) != 0);
    if (directory != AT_FDCWD)
    {
        struct stat entry;
        if (fstatat(directory, nameInDirectory, &entry, AT_SYMLINK_NOFOLLOW) != 0)
        {
            SetErrnoError();
            close(directory);
            delete f;
            return INVALID_HANDLE_VALUE;
        }
        f->deleteDirectory = directory;
        f->deleteName = nameInDirectory;
        f->deleteDevice = entry.st_dev;
        f->deleteInode = entry.st_ino;
    }
    SetError((existed && (disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS)) ? 183 : 0); // ERROR_ALREADY_EXISTS
    return Publish(f);
}

HANDLE CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa, DWORD disposition, DWORD flags, HANDLE templ)
{
    char utf8[4096];
    if (!WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof(utf8), nullptr, nullptr))
        return INVALID_HANDLE_VALUE;
    return CreateFileA(utf8, access, share, sa, disposition, flags, templ);
}

static uint64_t OverlappedOffset(const OVERLAPPED *ov) { return ((uint64_t)ov->OffsetHigh << 32) | ov->Offset; }

static bool ValidFileRange(uint64_t offset, DWORD count)
{
    constexpr uint64_t maxOffset = std::numeric_limits<off_t>::max();
    return count == 0 || (offset <= maxOffset && count - 1 <= maxOffset - offset);
}

static BOOL DoRead(HANDLE h, LPVOID buf, DWORD toRead, LPDWORD read, LPOVERLAPPED ov, bool queueCompletion,
                   LPOVERLAPPED_COMPLETION_ROUTINE routine)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    const auto *file = static_cast<File *>(ref.object);
    if ((toRead && !buf) || (queueCompletion && !file->overlapped))
    {
        SetError(w32::kErrorInvalidParameter);
        return FALSE;
    }
    const int fd = file->fd;
    DWORD total = 0;
    const uint64_t offset = ov ? OverlappedOffset(ov) : 0;
    DWORD error = ValidFileRange(offset, toRead) ? 0 : w32::kErrorInvalidParameter;
    char *out = static_cast<char *>(buf);
    while (!error && total < toRead)
    {
        const ssize_t n = ov ? pread(fd, out + total, toRead - total, static_cast<off_t>(offset + total))
                             : ::read(fd, out + total, toRead - total);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            error = ErrnoToWin32(errno);
            break;
        }
        if (n == 0)
            break;
        total += (DWORD)n;
    }
    if (ov)
    {
        ov->Internal = error ? error : (total == 0 && toRead != 0 ? 38 /*ERROR_HANDLE_EOF*/ : 0);
        ov->InternalHigh = total;
        if (ov->hEvent)
            SetEvent(ov->hEvent);
        if (queueCompletion && !error)
            QueueCompletion(routine, (DWORD)ov->Internal, total, ov);
    }
    if (read)
        *read = total;
    if (error)
    {
        SetError(error);
        return FALSE;
    }
    if (ov && total == 0 && toRead != 0)
    {
        SetError(38);
        return FALSE; // Windows reports the end of file for an overlapped read through the error
    }
    return TRUE;
}

BOOL ReadFile(HANDLE h, LPVOID buf, DWORD toRead, LPDWORD read, LPOVERLAPPED ov)
{
    return DoRead(h, buf, toRead, read, ov, false, nullptr);
}

BOOL ReadFileEx(HANDLE h, LPVOID buf, DWORD toRead, LPOVERLAPPED ov, LPOVERLAPPED_COMPLETION_ROUTINE done)
{
    if (!ov || !done)
    {
        SetError(w32::kErrorInvalidParameter);
        return FALSE;
    }
    DWORD read = 0;
    const BOOL ok = DoRead(h, buf, toRead, &read, ov, true, done);
    return ok || GetLastError() == 38; // an end of file is a completed (empty) read, delivered to the routine
}

BOOL WriteFile(HANDLE h, LPCVOID buf, DWORD toWrite, LPDWORD written, LPOVERLAPPED ov)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    if (toWrite && !buf)
    {
        SetError(w32::kErrorInvalidParameter);
        return FALSE;
    }
    const int fd = static_cast<File *>(ref.object)->fd;
    DWORD total = 0;
    const uint64_t offset = ov ? OverlappedOffset(ov) : 0;
    DWORD error = ValidFileRange(offset, toWrite) ? 0 : w32::kErrorInvalidParameter;
    const char *in = static_cast<const char *>(buf);
    while (!error && total < toWrite)
    {
        const ssize_t n = ov ? pwrite(fd, in + total, toWrite - total, static_cast<off_t>(offset + total))
                             : ::write(fd, in + total, toWrite - total);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            error = ErrnoToWin32(errno);
            break;
        }
        if (n == 0)
        {
            error = w32::kErrorGenFailure;
            break;
        }
        total += (DWORD)n;
    }
    if (written)
        *written = total;
    if (ov)
    {
        ov->Internal = error;
        ov->InternalHigh = total;
        if (ov->hEvent)
            SetEvent(ov->hEvent);
    }
    if (error)
        SetError(error);
    return error == 0;
}

BOOL GetOverlappedResult(HANDLE, LPOVERLAPPED ov, LPDWORD transferred, BOOL)
{
    if (!ov)
    {
        SetError(w32::kErrorInvalidParameter);
        return FALSE;
    }
    if (transferred)
        *transferred = (DWORD)ov->InternalHigh;
    if (ov->Internal != 0)
    {
        SetError((DWORD)ov->Internal);
        return FALSE;
    }
    return TRUE;
}

BOOL CancelIo(HANDLE h)
{
    Ref ref(h, Kind::File);
    return ref.object != nullptr; // nothing is ever pending: each request completed before it returned
}

BOOL FlushFileBuffers(HANDLE h)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    if (fsync(static_cast<File *>(ref.object)->fd) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL GetFileSizeEx(HANDLE h, PLARGE_INTEGER size)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    struct stat st;
    if (fstat(static_cast<File *>(ref.object)->fd, &st) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    size->QuadPart = st.st_size;
    return TRUE;
}

DWORD GetFileSize(HANDLE h, LPDWORD high)
{
    LARGE_INTEGER size;
    if (!GetFileSizeEx(h, &size))
        return INVALID_FILE_SIZE;
    if (high)
        *high = (DWORD)((uint64_t)size.QuadPart >> 32);
    SetError(0);
    return (DWORD)((uint64_t)size.QuadPart & 0xFFFFFFFFu);
}

static BOOL SeekFile(HANDLE h, int64_t distance, PLARGE_INTEGER newPos, DWORD method, bool narrow)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    int whence = method == FILE_BEGIN ? SEEK_SET : (method == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (method > FILE_END || distance < std::numeric_limits<off_t>::min()
        || distance > std::numeric_limits<off_t>::max())
    {
        SetError(w32::kErrorInvalidParameter);
        return FALSE;
    }
    const int fd = static_cast<File *>(ref.object)->fd;
    if (narrow)
    {
        off_t base = 0;
        if (method == FILE_CURRENT)
            base = lseek(fd, 0, SEEK_CUR);
        else if (method == FILE_END)
        {
            struct stat info;
            base = fstat(fd, &info) == 0 ? info.st_size : -1;
        }
        if (base < 0)
        {
            SetErrnoError();
            return FALSE;
        }
        // Check the 32-bit result before lseek changes the file position. Here distance is a LONG.
        if (base > int64_t(std::numeric_limits<DWORD>::max()) - distance)
        {
            SetError(w32::kErrorInvalidParameter);
            return FALSE;
        }
        distance += base;
        whence = SEEK_SET;
    }
    const off_t pos = lseek(fd, static_cast<off_t>(distance), whence);
    if (pos < 0)
    {
        constexpr DWORD errorNegativeSeek = 131;
        if (errno == EINVAL && distance < 0)
            SetError(errorNegativeSeek);
        else
            SetErrnoError();
        return FALSE;
    }
    if (newPos)
        newPos->QuadPart = pos;
    return TRUE;
}

BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER distance, PLARGE_INTEGER newPos, DWORD method)
{
    return SeekFile(h, distance.QuadPart, newPos, method, false);
}

DWORD SetFilePointer(HANDLE h, LONG distance, PLONG distanceHigh, DWORD method)
{
    const int64_t d = distanceHigh
        ? int64_t(*distanceHigh) * (int64_t{1} << 32) + uint32_t(distance)
        : distance;
    LARGE_INTEGER pos;
    if (!SeekFile(h, d, &pos, method, !distanceHigh))
        return INVALID_SET_FILE_POINTER;
    if (distanceHigh)
        *distanceHigh = (LONG)(pos.QuadPart >> 32);
    SetError(0);
    return (DWORD)(pos.QuadPart & 0xFFFFFFFF);
}

BOOL SetEndOfFile(HANDLE h)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    const int fd = static_cast<File *>(ref.object)->fd;
    const off_t pos = lseek(fd, 0, SEEK_CUR);
    if (pos < 0 || ftruncate(fd, pos) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL GetFileTime(HANDLE h, LPFILETIME creation, LPFILETIME access, LPFILETIME write)
{
    Ref ref(h, Kind::File);
    if (!ref.object)
        return FALSE;
    struct stat st;
    if (fstat(static_cast<File *>(ref.object)->fd, &st) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    if (creation)
        *creation = FileTimeOf(st.st_ctim);
    if (access)
        *access = FileTimeOf(st.st_atim);
    if (write)
        *write = FileTimeOf(st.st_mtim);
    return TRUE;
}

DWORD GetFileAttributesA(LPCSTR name)
{
    struct stat st;
    if (!name || stat(HostPath(name).c_str(), &st) != 0)
    {
        SetErrnoError();
        return INVALID_FILE_ATTRIBUTES;
    }
    return AttributesFromStat(st);
}

BOOL GetFileAttributesExA(LPCSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID info)
{
    struct stat st;
    if (level != GetFileExInfoStandard || !info || !name || stat(HostPath(name).c_str(), &st) != 0)
    {
        if (level != GetFileExInfoStandard)
            SetError(w32::kErrorInvalidParameter);
        else
            SetErrnoError();
        return FALSE;
    }
    auto *data = static_cast<LPWIN32_FILE_ATTRIBUTE_DATA>(info);
    data->dwFileAttributes = AttributesFromStat(st);
    data->ftCreationTime = FileTimeOf(st.st_ctim);
    data->ftLastAccessTime = FileTimeOf(st.st_atim);
    data->ftLastWriteTime = FileTimeOf(st.st_mtim);
    const uint64_t size = S_ISDIR(st.st_mode) ? 0 : (uint64_t)st.st_size;
    data->nFileSizeHigh = (DWORD)(size >> 32);
    data->nFileSizeLow = (DWORD)(size & 0xFFFFFFFFu);
    return TRUE;
}

// Only the read-only attribute exists on POSIX file systems (as the absence of write permission). The other
// attribute bits (hidden, archive, system, temporary) have nowhere to be stored and are accepted without effect.
BOOL SetFileAttributesA(LPCSTR name, DWORD attrs)
{
    const std::string path = HostPath(name);
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    mode_t mode = st.st_mode & 07777;
    if (attrs & FILE_ATTRIBUTE_READONLY)
        mode &= ~(mode_t)(S_IWUSR | S_IWGRP | S_IWOTH);
    else
        mode |= S_IWUSR;
    if (chmod(path.c_str(), mode) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL DeleteFileA(LPCSTR name)
{
    if (unlink(HostPath(name).c_str()) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

static bool CopyContents(const char *from, const char *to, bool failIfExists)
{
    const int in = open(from, O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (in < 0)
        return false;
    struct stat source;
    int error = 0;
    int out = -1;
    if (fstat(in, &source) != 0)
        error = errno;
    else if (!S_ISREG(source.st_mode))
        error = EACCES;
    else
    {
        const int flags = O_WRONLY | O_CREAT | O_CLOEXEC | O_NONBLOCK | (failIfExists ? O_EXCL : 0);
        out = open(to, flags, source.st_mode & 0777);
        struct stat destination;
        if (out < 0 || fstat(out, &destination) != 0)
            error = errno;
        else if (!S_ISREG(destination.st_mode))
            error = EACCES;
        else if (source.st_dev == destination.st_dev && source.st_ino == destination.st_ino)
            error = EINVAL; // the same file, including paths that differ in case or link name
    }
    off_t offset = 0;
    while (!error && offset < source.st_size)
    {
        const ssize_t n = sendfile(out, in, &offset, static_cast<size_t>(source.st_size - offset));
        if (n == 0)
            error = EIO; // the source shrank during the copy
        else if (n < 0 && errno != EINTR)
            error = errno;
    }
    if (!error && ftruncate(out, source.st_size) != 0)
        error = errno;
    close(in);
    if (out >= 0 && close(out) != 0 && !error)
        error = errno;
    errno = error;
    return error == 0;
}

BOOL CopyFileA(LPCSTR from, LPCSTR to, BOOL failIfExists)
{
    if (!CopyContents(HostPath(from).c_str(), HostPath(to).c_str(), failIfExists != 0))
    {
        if (errno == EEXIST)
            SetError(80);
        else
            SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL MoveFileExA(LPCSTR from, LPCSTR to, DWORD flags)
{
    const std::string src = HostPath(from), dst = HostPath(to);
    struct stat st;
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && lstat(dst.c_str(), &st) == 0)
    {
        SetError(183); // ERROR_ALREADY_EXISTS
        return FALSE;
    }
    if (rename(src.c_str(), dst.c_str()) == 0)
        return TRUE;
    if (errno == EXDEV && CopyContents(src.c_str(), dst.c_str(), false))
    {
        unlink(src.c_str());
        return TRUE;
    }
    SetErrnoError();
    return FALSE;
}

BOOL MoveFileA(LPCSTR from, LPCSTR to) { return MoveFileExA(from, to, 0); }

BOOL CreateDirectoryA(LPCSTR path, LPSECURITY_ATTRIBUTES)
{
    if (mkdir(HostPath(path).c_str(), 0777) != 0)
    {
        if (errno == EEXIST)
            SetError(183);
        else
            SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

BOOL RemoveDirectoryA(LPCSTR path)
{
    if (rmdir(HostPath(path).c_str()) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

// ---- directory enumeration ----------------------------------------------------------------------------------------
// Windows wildcard matching: '*' any run, '?' one character, case-insensitive; "*.*" matches every name.
static bool WildcardMatch(const char *pat, const char *name)
{
    for (;; ++pat, ++name)
    {
        switch (*pat)
        {
        case 0:
            return *name == 0;
        case '*':
            while (pat[1] == '*')
                ++pat;
            if (pat[1] == 0)
                return true;
            for (const char *n = name;; ++n)
            {
                if (WildcardMatch(pat + 1, n))
                    return true;
                if (!*n)
                    return false;
            }
        case '?':
            if (!*name)
                return false;
            break;
        default:
        {
            auto fold = [](char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; };
            if (fold(*pat) != fold(*name))
                return false;
        }
        }
    }
}

static bool EnumerateInto(Find &find, const char *pattern)
{
    std::string host(pattern);
    for (char &c : host)
        if (c == '\\')
            c = '/';
    const size_t slash = host.find_last_of('/');
    std::string dir = slash == std::string::npos ? "." : host.substr(0, slash == 0 ? 1 : slash);
    std::string mask = slash == std::string::npos ? host : host.substr(slash + 1);
    if (mask == "*.*" || mask.empty())
        mask = "*";
    dir = HostPath(dir.c_str());
    DIR *d = opendir(dir.c_str());
    if (!d)
    {
        SetError(errno == ENOENT || errno == ENOTDIR ? 3 : ErrnoToWin32(errno)); // ERROR_PATH_NOT_FOUND
        return false;
    }
    const std::string prefix = dir == "/" ? dir : dir + "/";
    while (dirent *e = readdir(d))
    {
        if (!WildcardMatch(mask.c_str(), e->d_name))
            continue;
        struct stat st;
        if (stat((prefix + e->d_name).c_str(), &st) != 0 && lstat((prefix + e->d_name).c_str(), &st) != 0)
            continue;
        find.entries.push_back(EntryFromStat(e->d_name, st));
    }
    closedir(d);
    // NTFS lists in name order; keep that determinism ("." and ".." first).
    std::sort(find.entries.begin(), find.entries.end(), [](const FindEntry &a, const FindEntry &b) {
        const bool da = a.name[0] == '.' && (a.name == "." || a.name == "..");
        const bool db = b.name[0] == '.' && (b.name == "." || b.name == "..");
        if (da != db)
            return da;
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    if (find.entries.empty())
    {
        SetError(2); // ERROR_FILE_NOT_FOUND
        return false;
    }
    return true;
}

static void FillFindData(const FindEntry &e, LPWIN32_FIND_DATAA data)
{
    memset(data, 0, sizeof(*data));
    data->dwFileAttributes = e.attributes;
    data->ftCreationTime = e.created;
    data->ftLastAccessTime = e.accessed;
    data->ftLastWriteTime = e.written;
    data->nFileSizeHigh = (DWORD)(e.size >> 32);
    data->nFileSizeLow = (DWORD)(e.size & 0xFFFFFFFFu);
    snprintf(data->cFileName, sizeof(data->cFileName), "%s", e.name.c_str());
}

HANDLE FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA data)
{
    if (!pattern || !data)
    {
        SetError(w32::kErrorInvalidParameter);
        return INVALID_HANDLE_VALUE;
    }
    auto *find = new Find();
    if (!EnumerateInto(*find, pattern))
    {
        delete find;
        return INVALID_HANDLE_VALUE;
    }
    FillFindData(find->entries[find->next++], data);
    return Publish(find);
}

BOOL FindNextFileA(HANDLE h, LPWIN32_FIND_DATAA data)
{
    Ref ref(h, Kind::Find);
    if (!ref.object)
        return FALSE;
    auto *find = static_cast<Find *>(ref.object);
    if (find->next >= find->entries.size())
    {
        SetError(18); // ERROR_NO_MORE_FILES
        return FALSE;
    }
    FillFindData(find->entries[find->next++], data);
    return TRUE;
}

BOOL FindClose(HANDLE h)
{
    Ref ref(h, Kind::Find);
    if (!ref.object)
        return FALSE;
    return CloseHandle(h);
}

intptr_t _findfirst(const char *pattern, struct _finddata_t *data)
{
    auto *find = new Find();
    if (!pattern || !data || !EnumerateInto(*find, pattern))
    {
        delete find;
        errno = ENOENT;
        return -1;
    }
    HANDLE h = Publish(find);
    if (_findnext((intptr_t)h, data) != 0)
    {
        CloseHandle(h);
        errno = ENOENT;
        return -1;
    }
    return (intptr_t)h;
}

int _findnext(intptr_t handle, struct _finddata_t *data)
{
    Ref ref((HANDLE)handle, Kind::Find);
    if (!ref.object)
    {
        errno = EINVAL;
        return -1;
    }
    auto *find = static_cast<Find *>(ref.object);
    if (find->next >= find->entries.size())
    {
        errno = ENOENT;
        return -1;
    }
    const FindEntry &e = find->entries[find->next++];
    memset(data, 0, sizeof(*data));
    data->attrib = (e.attributes & FILE_ATTRIBUTE_DIRECTORY ? _A_SUBDIR : 0) | (e.attributes & FILE_ATTRIBUTE_READONLY ? _A_RDONLY : 0);
    data->time_create = e.timeCreate;
    data->time_access = e.timeAccess;
    data->time_write = e.timeWrite;
    data->size = (uint32_t)e.size;
    snprintf(data->name, sizeof(data->name), "%s", e.name.c_str());
    return 0;
}

int _findclose(intptr_t handle) { return CloseHandle((HANDLE)handle) ? 0 : -1; }

int _mkdir(const char *path) { return mkdir(HostPath(path).c_str(), 0777); }

long _filelength(int fd)
{
    struct stat st;
    return fstat(fd, &st) == 0 ? (long)st.st_size : -1;
}

int _chsize(int fd, long size) { return ftruncate(fd, size); }

// ---- paths and folders --------------------------------------------------------------------------------------------
DWORD GetCurrentDirectoryA(DWORD size, LPSTR buf)
{
    char cwd[4096];
    if (!getcwd(cwd, sizeof(cwd)))
    {
        SetErrnoError();
        return 0;
    }
    const DWORD n = (DWORD)strlen(cwd);
    if (!buf || size <= n)
        return n + 1;
    memcpy(buf, cwd, n + 1);
    return n;
}

BOOL SetCurrentDirectoryA(LPCSTR path)
{
    if (chdir(HostPath(path).c_str()) != 0)
    {
        SetErrnoError();
        return FALSE;
    }
    return TRUE;
}

DWORD GetTempPathA(DWORD size, LPSTR buf)
{
    const char *tmp = getenv("TMPDIR");
    std::string path = (tmp && *tmp) ? tmp : "/tmp";
    if (path.back() != '/')
        path += '/';
    if (!buf || size <= path.size())
        return (DWORD)path.size() + 1;
    memcpy(buf, path.c_str(), path.size() + 1);
    return (DWORD)path.size();
}

DWORD GetFullPathNameA(LPCSTR name, DWORD size, LPSTR buf, LPSTR *filePart)
{
    if (!name || !*name)
    {
        SetError(w32::kErrorInvalidParameter);
        return 0;
    }
    std::string in(name);
    for (char &c : in)
        if (c == '\\')
            c = '/';
    std::string absolute;
    if (in[0] != '/')
    {
        char cwd[4096];
        if (!getcwd(cwd, sizeof(cwd)))
        {
            SetErrnoError();
            return 0;
        }
        absolute = std::string(cwd) + "/" + in;
    }
    else
        absolute = in;
    // collapse "." and ".." and repeated separators without touching the file system
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= absolute.size())
    {
        size_t end = absolute.find('/', pos);
        if (end == std::string::npos)
            end = absolute.size();
        const std::string comp = absolute.substr(pos, end - pos);
        if (comp == "..")
        {
            if (!parts.empty())
                parts.pop_back();
        }
        else if (!comp.empty() && comp != ".")
            parts.push_back(comp);
        pos = end + 1;
    }
    std::string out;
    for (const std::string &p : parts)
        out += "/" + p;
    if (out.empty())
        out = "/";
    if (in.back() == '/' && out.back() != '/')
        out += '/';
    if (!buf || size <= out.size())
        return (DWORD)out.size() + 1;
    memcpy(buf, out.c_str(), out.size() + 1);
    if (filePart)
    {
        const size_t slash = out.find_last_of('/');
        *filePart = (slash == std::string::npos || slash + 1 >= out.size()) ? nullptr : buf + slash + 1;
    }
    return (DWORD)out.size();
}

static bool MakeDirectories(const std::string &path)
{
    std::string partial;
    size_t pos = 0;
    while (pos <= path.size())
    {
        size_t end = path.find('/', pos);
        if (end == std::string::npos)
            end = path.size();
        partial = path.substr(0, end);
        if (!partial.empty() && mkdir(partial.c_str(), 0777) != 0)
        {
            struct stat entry;
            if (errno != EEXIST || stat(partial.c_str(), &entry) != 0 || !S_ISDIR(entry.st_mode))
                return false;
        }
        pos = end + 1;
    }
    return true;
}

// CSIDL_PERSONAL -> the XDG documents directory, CSIDL_APPDATA / CSIDL_LOCAL_APPDATA -> the XDG data directory.
HRESULT SHGetFolderPathA(HWND, int csidl, HANDLE, DWORD, LPSTR path)
{
    const char *home = getenv("HOME");
    std::string folder;
    switch (csidl & ~CSIDL_FLAG_CREATE)
    {
    case CSIDL_PERSONAL:
    {
        const char *xdg = getenv("XDG_DOCUMENTS_DIR");
        if (xdg && *xdg)
            folder = xdg;
        else if (home)
        {
            // ~/.config/user-dirs.dirs: XDG_DOCUMENTS_DIR="$HOME/Documents"
            const std::string file = std::string(getenv("XDG_CONFIG_HOME") ? getenv("XDG_CONFIG_HOME") : (std::string(home) + "/.config")) + "/user-dirs.dirs";
            if (FILE *f = fopen(file.c_str(), "r"))
            {
                char line[1024];
                while (fgets(line, sizeof(line), f))
                {
                    char value[900];
                    if (sscanf(line, "XDG_DOCUMENTS_DIR=\"%899[^\"]\"", value) == 1)
                    {
                        folder = value;
                        const size_t at = folder.find("$HOME");
                        if (at != std::string::npos)
                            folder.replace(at, 5, home);
                        break;
                    }
                }
                fclose(f);
            }
            if (folder.empty())
                folder = std::string(home) + "/Documents";
        }
        break;
    }
    case CSIDL_APPDATA:
    case CSIDL_LOCAL_APPDATA:
    {
        const char *xdg = getenv("XDG_DATA_HOME");
        if (xdg && *xdg)
            folder = xdg;
        else if (home)
            folder = std::string(home) + "/.local/share";
        break;
    }
    default:
        return E_INVALIDARG;
    }
    if (folder.empty() || folder.size() >= MAX_PATH)
        return E_FAIL;
    if ((csidl & CSIDL_FLAG_CREATE) && !MakeDirectories(folder))
        return E_FAIL;
    memcpy(path, folder.c_str(), folder.size() + 1);
    return S_OK;
}

// ---- CRT calls on engine paths (platform/pcompat_paths.h) ----------------------------------------------------------------
FILE *Sys_PlatFopen(const char *path, const char *mode)
{
    // "t" / "b" mode letters are Windows text/binary selectors; C on this platform has one stream kind
    return fopen(w32::HostPath(path).c_str(), mode);
}

int Sys_PlatRemove(const char *path) { return remove(w32::HostPath(path).c_str()); }

int Sys_PlatRename(const char *from, const char *to) { return rename(w32::HostPath(from).c_str(), w32::HostPath(to).c_str()); }
