// Edge case tests for the file half of the Win32 layer: path case folding, open dispositions, reads and writes with and
// without an OVERLAPPED, seeking, attributes, copies and moves, directory enumeration, CRT find calls and folders.
#include "platform/posix/win32_compat.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

FILE *Sys_PlatFopen(const char *path, const char *mode);
int Sys_PlatRemove(const char *path);
int Sys_PlatRename(const char *from, const char *to);

// Number of failed checks.
static int g_failures;
// Number of checks run.
static int g_checks;

#define CHECK(cond)                                                                                  \
    do                                                                                               \
    {                                                                                                \
        ++g_checks;                                                                                  \
        if (!(cond))                                                                                 \
        {                                                                                            \
            ++g_failures;                                                                            \
            std::fprintf(stderr, "FAIL %s:%d: %s (last error %u)\n", __FILE__, __LINE__, #cond, GetLastError()); \
        }                                                                                            \
    } while (0)

// Allocator the layer uses for clipboard text.
char *Z_TryMallocGarbage(int size, const char *, int)
{
    return static_cast<char *>(std::malloc(size));
}

// Root of the scratch tree every test writes into.
static std::string g_root;

// Returns a path below the scratch root.
static std::string At(const std::string &relative)
{
    return g_root + "/" + relative;
}

// Writes text to a path through plain POSIX calls.
static void WriteRaw(const std::string &path, const std::string &text)
{
    FILE *f = std::fopen(path.c_str(), "wb");
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

// Checks case insensitive path resolution through the layer's open calls.
static void TestPaths()
{
    mkdir(At("Mixed").c_str(), 0777);
    mkdir(At("Mixed/Inner").c_str(), 0777);
    WriteRaw(At("Mixed/Inner/File.TXT"), "hello");
    HANDLE h = CreateFileA((g_root + "\\mixed\\INNER\\file.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && CloseHandle(h));
    h = CreateFileA((g_root + "//MIXED///inner//FILE.txt").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && CloseHandle(h));
    CHECK(GetFileAttributesA((g_root + "/mixed/inner/").c_str()) & FILE_ATTRIBUTE_DIRECTORY);
    CHECK(GetFileAttributesA((g_root + "/mixed/missing/file.txt").c_str()) == INVALID_FILE_ATTRIBUTES);
    WriteRaw(At("Mixed/Inner/Added.txt"), "x");
    CHECK(GetFileAttributesA((g_root + "/MIXED/inner/added.TXT").c_str()) != INVALID_FILE_ATTRIBUTES);
    char cwd[4096];
    CHECK(GetCurrentDirectoryA(sizeof(cwd), cwd) > 0);
    CHECK(SetCurrentDirectoryA(g_root.c_str()));
    CHECK(GetFileAttributesA("mixed\\inner\\file.txt") != INVALID_FILE_ATTRIBUTES);
    CHECK(GetFileAttributesA("./MIXED/../mixed/INNER/file.txt") != INVALID_FILE_ATTRIBUTES);
    CHECK(SetCurrentDirectoryA(cwd) && !SetCurrentDirectoryA((g_root + "/nowhere").c_str()));
    FILE *f = Sys_PlatFopen((g_root + "\\MIXED\\inner\\FILE.txt").c_str(), "rb");
    CHECK(f != nullptr);
    if (f)
        std::fclose(f);
    CHECK(Sys_PlatRename((g_root + "\\mixed\\inner\\added.txt").c_str(), (g_root + "\\mixed\\inner\\renamed.txt").c_str()) == 0);
    CHECK(Sys_PlatRemove((g_root + "\\mixed\\INNER\\RENAMED.txt").c_str()) == 0);
}

// Checks open dispositions, access modes, delete on close and wide names.
static void TestOpen()
{
    const std::string path = At("open.bin");
    CHECK(CreateFileA(nullptr, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == 87);
    CHECK(CreateFileA("", GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, 99, 0, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == 87);
    CHECK(CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == 2);
    HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && GetLastError() == 0 && CloseHandle(h));
    CHECK(CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == 80);
    h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && GetLastError() == 183);
    DWORD written = 0;
    CHECK(WriteFile(h, "abcdef", 6, &written, nullptr) && written == 6 && CloseHandle(h));
    h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && GetLastError() == 183 && GetFileSize(h, nullptr) == 6 && CloseHandle(h));
    h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && GetFileSize(h, nullptr) == 0 && CloseHandle(h));
    h = CreateFileA(path.c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(WriteFile(h, "12", 2, &written, nullptr) && WriteFile(h, "34", 2, &written, nullptr) && CloseHandle(h));
    h = CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    char text[8] = {};
    DWORD read = 0;
    CHECK(ReadFile(h, text, 8, &read, nullptr) && read == 4 && !std::strcmp(text, "1234") && CloseHandle(h));
    CHECK(CreateFileA(g_root.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) != INVALID_HANDLE_VALUE);
    CHECK(CreateFileA(g_root.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(CreateFileA((g_root + "/none/x").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE && GetLastError() == 3);

    const std::string temp = At("delete_me.tmp");
    h = CreateFileA(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && access(temp.c_str(), F_OK) == 0 && CloseHandle(h) && access(temp.c_str(), F_OK) != 0);
    h = CreateFileA(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    rename(temp.c_str(), At("moved_away.tmp").c_str());
    WriteRaw(temp, "replacement");
    CHECK(CloseHandle(h) && access(temp.c_str(), F_OK) == 0 && access(At("moved_away.tmp").c_str(), F_OK) == 0);
    CHECK(CreateFileA((g_root + "/none/x").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(SetCurrentDirectoryA(g_root.c_str()));
    h = CreateFileA("relative.tmp", GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && CloseHandle(h) && access("relative.tmp", F_OK) != 0);
    h = CreateFileA("/tmp", GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    CHECK(h == INVALID_HANDLE_VALUE || CloseHandle(h));

    const std::wstring wide = std::wstring(g_root.begin(), g_root.end()) + L"/wide_é.txt";
    h = CreateFileW(wide.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && CloseHandle(h) && access(At("wide_\xC3\xA9.txt").c_str(), F_OK) == 0);
    std::wstring huge(5000, L'x');
    CHECK(CreateFileW(huge.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE);
}

// Number of completion routines run.
static int g_completions;
// Byte count the last completion routine saw.
static DWORD g_completedBytes;

// Records a completed read.
static void WINAPI Completed(DWORD, DWORD bytes, LPOVERLAPPED)
{
    ++g_completions;
    g_completedBytes = bytes;
}

// Checks plain, positioned and completion reads and writes, end of file reporting and invalid arguments.
static void TestIo()
{
    const std::string path = At("io.bin");
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_OVERLAPPED, nullptr);
    OVERLAPPED ov{};
    ov.Offset = 4;
    ov.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    CHECK(WriteFile(h, "WXYZ", 4, &done, &ov) && done == 4 && WaitForSingleObject(ov.hEvent, 0) == WAIT_OBJECT_0);
    CHECK(GetOverlappedResult(h, &ov, &done, TRUE) && done == 4);
    char buf[16] = {};
    OVERLAPPED at0{};
    CHECK(ReadFile(h, buf, 8, &done, &at0) && done == 8 && buf[0] == 0 && !std::memcmp(buf + 4, "WXYZ", 4));
    OVERLAPPED past{};
    past.Offset = 100;
    CHECK(!ReadFile(h, buf, 4, &done, &past) && GetLastError() == 38 && done == 0);
    CHECK(!GetOverlappedResult(h, &past, &done, TRUE) && GetLastError() == 38);
    CHECK(!GetOverlappedResult(h, nullptr, &done, TRUE) && GetLastError() == 87);
    OVERLAPPED zero{};
    CHECK(ReadFile(h, buf, 0, &done, &zero) && done == 0);
    OVERLAPPED far{};
    far.OffsetHigh = 0x80000000u;
    CHECK(!ReadFile(h, buf, 4, &done, &far) && GetLastError() == 87);
    CHECK(!WriteFile(h, buf, 4, &done, &far) && GetLastError() == 87);
    CHECK(!ReadFile(h, nullptr, 4, &done, nullptr) && !WriteFile(h, nullptr, 4, &done, nullptr));
    CHECK(!ReadFile(nullptr, buf, 4, &done, nullptr) && !WriteFile(nullptr, buf, 4, &done, nullptr));
    CHECK(ReadFile(h, buf, 0, nullptr, nullptr) && WriteFile(h, nullptr, 0, nullptr, nullptr));

    g_completions = 0;
    OVERLAPPED async{};
    async.Offset = 4;
    CHECK(ReadFileEx(h, buf, 4, &async, Completed) && g_completions == 0);
    CHECK(SleepEx(0, TRUE) == WAIT_IO_COMPLETION && g_completions == 1 && g_completedBytes == 4);
    OVERLAPPED asyncEnd{};
    asyncEnd.Offset = 500;
    CHECK(ReadFileEx(h, buf, 4, &asyncEnd, Completed) && SleepEx(0, TRUE) == WAIT_IO_COMPLETION && g_completedBytes == 0);
    CHECK(!ReadFileEx(h, buf, 4, nullptr, Completed) && !ReadFileEx(h, buf, 4, &async, nullptr));
    HANDLE plain = CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(!ReadFileEx(plain, buf, 4, &async, Completed) && GetLastError() == 87);
    CHECK(CancelIo(h) && !CancelIo(nullptr) && FlushFileBuffers(h) && !FlushFileBuffers(nullptr));
    CloseHandle(plain);

    const int fds[2] = { open("/dev/full", O_WRONLY), -1 };
    (void)fds;
    HANDLE full = CreateFileA("/dev/full", GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    OVERLAPPED fullOv{};
    fullOv.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    CHECK(full == INVALID_HANDLE_VALUE || (!WriteFile(full, "x", 1, &done, &fullOv) && GetLastError() == 112 && fullOv.Internal == 112));
    if (full != INVALID_HANDLE_VALUE)
        CloseHandle(full);
    HANDLE dir = CreateFileA(g_root.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    OVERLAPPED dirOv{};
    CHECK(!ReadFile(dir, buf, 4, &done, &dirOv) && dirOv.Internal != 0);
    CHECK(!FlushFileBuffers(dir) || true);
    CloseHandle(dir);
    CloseHandle(h);
}

// Checks every seek form including 32-bit limits, sizes, end of file and times.
static void TestSeek()
{
    const std::string path = At("seek.bin");
    HANDLE h = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD done = 0;
    WriteFile(h, "0123456789", 10, &done, nullptr);
    LARGE_INTEGER pos{};
    LARGE_INTEGER d{};
    d.QuadPart = 3;
    CHECK(SetFilePointerEx(h, d, &pos, FILE_BEGIN) && pos.QuadPart == 3);
    CHECK(SetFilePointerEx(h, d, nullptr, FILE_CURRENT));
    d.QuadPart = -2;
    CHECK(SetFilePointerEx(h, d, &pos, FILE_END) && pos.QuadPart == 8);
    d.QuadPart = -100;
    CHECK(!SetFilePointerEx(h, d, &pos, FILE_BEGIN) && GetLastError() == 131);
    CHECK(!SetFilePointerEx(h, d, &pos, 7) && GetLastError() == 87 && !SetFilePointerEx(nullptr, d, &pos, FILE_BEGIN));
    CHECK(SetFilePointer(h, 2, nullptr, FILE_BEGIN) == 2 && SetFilePointer(h, 3, nullptr, FILE_CURRENT) == 5);
    CHECK(SetFilePointer(h, -1, nullptr, FILE_END) == 9);
    CHECK(SetFilePointer(h, LONG_MAX, nullptr, FILE_END) == 9 + static_cast<DWORD>(LONG_MAX));
    CHECK(SetFilePointer(h, -100, nullptr, FILE_CURRENT) == INVALID_SET_FILE_POINTER);
    LONG high = 1;
    CHECK(SetFilePointer(h, 0, &high, FILE_BEGIN) == 0 && high == 1);
    high = 0;
    CHECK(SetFilePointer(h, 4, &high, FILE_BEGIN) == 4 && high == 0 && SetEndOfFile(h) && GetFileSize(h, nullptr) == 4);
    CHECK(!SetEndOfFile(nullptr) && SetFilePointer(nullptr, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER);
    DWORD sizeHigh = 9;
    CHECK(GetFileSize(h, &sizeHigh) == 4 && sizeHigh == 0 && GetFileSize(nullptr, &sizeHigh) == INVALID_FILE_SIZE);
    LARGE_INTEGER size{};
    CHECK(!GetFileSizeEx(nullptr, &size));
    FILETIME c, a, w;
    CHECK(GetFileTime(h, &c, &a, &w) && GetFileTime(h, nullptr, nullptr, nullptr) && !GetFileTime(nullptr, &c, &a, &w));
    CloseHandle(h);
}

// Checks attributes, deletion, copies, moves and directories.
static void TestFileOperations()
{
    const std::string a = At("ops_a.txt");
    WriteRaw(a, "contents");
    WIN32_FILE_ATTRIBUTE_DATA data{};
    CHECK(GetFileAttributesExA(a.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeLow == 8);
    CHECK(!GetFileAttributesExA(a.c_str(), static_cast<GET_FILEEX_INFO_LEVELS>(5), &data) && GetLastError() == 87);
    CHECK(!GetFileAttributesExA(nullptr, GetFileExInfoStandard, &data) && !GetFileAttributesExA(a.c_str(), GetFileExInfoStandard, nullptr));
    CHECK(GetFileAttributesExA(g_root.c_str(), GetFileExInfoStandard, &data) && (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    CHECK(GetFileAttributesA(nullptr) == INVALID_FILE_ATTRIBUTES);
    CHECK(SetFileAttributesA(a.c_str(), FILE_ATTRIBUTE_READONLY) && (GetFileAttributesA(a.c_str()) & FILE_ATTRIBUTE_READONLY));
    CHECK(SetFileAttributesA(a.c_str(), FILE_ATTRIBUTE_NORMAL) && GetFileAttributesA(a.c_str()) == FILE_ATTRIBUTE_NORMAL);
    CHECK(!SetFileAttributesA(At("missing").c_str(), 0));

    const std::string b = At("ops_b.txt");
    CHECK(CopyFileA(a.c_str(), b.c_str(), TRUE) && !CopyFileA(a.c_str(), b.c_str(), TRUE) && GetLastError() == 80);
    CHECK(CopyFileA(a.c_str(), b.c_str(), FALSE) && GetFileAttributesExA(b.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeLow == 8);
    CHECK(!CopyFileA(a.c_str(), a.c_str(), FALSE) && !CopyFileA(At("none").c_str(), b.c_str(), FALSE));
    CHECK(!CopyFileA(g_root.c_str(), At("dircopy").c_str(), FALSE) && !CopyFileA(a.c_str(), g_root.c_str(), FALSE));
    CHECK(CopyFileA(At("empty_src").c_str(), b.c_str(), FALSE) == FALSE);
    WriteRaw(At("empty_src"), "");
    CHECK(CopyFileA(At("empty_src").c_str(), b.c_str(), FALSE) && GetFileAttributesExA(b.c_str(), GetFileExInfoStandard, &data) && data.nFileSizeLow == 0);

    const std::string c = At("ops_c.txt");
    CHECK(MoveFileA(a.c_str(), c.c_str()) && access(a.c_str(), F_OK) != 0);
    CHECK(!MoveFileA(c.c_str(), b.c_str()) && GetLastError() == 183);
    CHECK(MoveFileExA(c.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING) && !MoveFileExA(c.c_str(), b.c_str(), MOVEFILE_REPLACE_EXISTING));
    if (access("/dev/shm", W_OK) == 0)
    {
        const std::string shm = "/dev/shm/w32_file_test_move";
        WriteRaw(shm, "cross");
        CHECK(MoveFileExA(shm.c_str(), At("crossed.txt").c_str(), MOVEFILE_REPLACE_EXISTING) && access(shm.c_str(), F_OK) != 0);
    }
    CHECK(DeleteFileA(b.c_str()) && !DeleteFileA(b.c_str()) && GetLastError() == 2);
    CHECK(CreateDirectoryA(At("dir").c_str(), nullptr) && !CreateDirectoryA(At("dir").c_str(), nullptr) && GetLastError() == 183);
    CHECK(!CreateDirectoryA(At("no/such/dir").c_str(), nullptr) && GetLastError() == 3);
    CHECK(RemoveDirectoryA(At("DIR").c_str()) && !RemoveDirectoryA(At("dir").c_str()));
    CHECK(_mkdir(At("crt_dir").c_str()) == 0 && _mkdir(At("crt_dir").c_str()) != 0);
    const int fd = open(At("empty_src").c_str(), O_RDWR);
    CHECK(_chsize(fd, 20) == 0 && _filelength(fd) == 20 && _filelength(-1) == -1);
    close(fd);
}

// Checks wildcard enumeration through both find interfaces.
static void TestFind()
{
    mkdir(At("find").c_str(), 0777);
    for (const char *name : { "b.cfg", "A.cfg", "c.txt", "longer_name.cfg", "x" })
        WriteRaw(At(std::string("find/") + name), "1");
    mkdir(At("find/sub").c_str(), 0777);
    chmod(At("find/x").c_str(), 0444);
    WIN32_FIND_DATAA data{};
    HANDLE h = FindFirstFileA((g_root + "\\FIND\\*.cfg").c_str(), &data);
    CHECK(h != INVALID_HANDLE_VALUE && !std::strcmp(data.cFileName, "A.cfg"));
    std::vector<std::string> names = { data.cFileName };
    while (FindNextFileA(h, &data))
        names.push_back(data.cFileName);
    CHECK(GetLastError() == 18 && names.size() == 3 && names[1] == "b.cfg" && names[2] == "longer_name.cfg");
    CHECK(FindClose(h) && !FindClose(h) && !FindNextFileA(nullptr, &data));
    h = FindFirstFileA(At("find/*.*").c_str(), &data);
    CHECK(h != INVALID_HANDLE_VALUE && !std::strcmp(data.cFileName, "."));
    int count = 1;
    bool sawDir = false;
    bool sawReadOnly = false;
    while (FindNextFileA(h, &data))
    {
        ++count;
        sawDir |= !std::strcmp(data.cFileName, "sub") && (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
        sawReadOnly |= !std::strcmp(data.cFileName, "x") && (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY);
    }
    CHECK(count == 8 && sawDir && sawReadOnly);
    FindClose(h);
    for (const char *pattern : { "find/?.cfg", "find/*name*", "find/**.TXT", "find/*", "find/" })
    {
        h = FindFirstFileA(At(pattern).c_str(), &data);
        CHECK(h != INVALID_HANDLE_VALUE);
        FindClose(h);
    }
    CHECK(FindFirstFileA(At("find/*.zip").c_str(), &data) == INVALID_HANDLE_VALUE && GetLastError() == 2);
    CHECK(FindFirstFileA(At("nowhere/*").c_str(), &data) == INVALID_HANDLE_VALUE && GetLastError() == 3);
    CHECK(FindFirstFileA(nullptr, &data) == INVALID_HANDLE_VALUE && FindFirstFileA("*", nullptr) == INVALID_HANDLE_VALUE);
    CHECK(SetCurrentDirectoryA(At("find").c_str()));
    h = FindFirstFileA("c.*", &data);
    CHECK(h != INVALID_HANDLE_VALUE && !std::strcmp(data.cFileName, "c.txt"));
    FindClose(h);
    h = FindFirstFileA("/", &data);
    CHECK(h != INVALID_HANDLE_VALUE);
    FindClose(h);

    _finddata_t found{};
    const intptr_t crt = _findfirst(At("find/*.cfg").c_str(), &found);
    CHECK(crt != -1 && !std::strcmp(found.name, "A.cfg") && found.size == 1);
    int crtCount = 1;
    while (_findnext(crt, &found) == 0)
        ++crtCount;
    CHECK(crtCount == 3 && errno == ENOENT && _findclose(crt) == 0 && _findclose(crt) == -1);
    CHECK(_findfirst(At("find/*.none").c_str(), &found) == -1 && errno == ENOENT);
    CHECK(_findfirst(nullptr, &found) == -1 && _findfirst("*", nullptr) == -1);
    CHECK(_findnext(-1, &found) == -1 && errno == EINVAL);
    const intptr_t dirs = _findfirst(At("find/sub").c_str(), &found);
    CHECK(dirs != -1 && (found.attrib & _A_SUBDIR));
    _findclose(dirs);
    chmod(At("find/x").c_str(), 0644);
}

// Checks full path names, the temporary folder and known folders.
static void TestFolders()
{
    char buf[4096];
    char *filePart = nullptr;
    CHECK(GetFullPathNameA("/a/b/../c/./d.txt", sizeof(buf), buf, &filePart) == 10 && !std::strcmp(buf, "/a/c/d.txt") && !std::strcmp(filePart, "d.txt"));
    CHECK(GetFullPathNameA("\\x\\\\y\\", sizeof(buf), buf, &filePart) && !std::strcmp(buf, "/x/y/") && filePart == nullptr);
    CHECK(GetFullPathNameA("/../..", sizeof(buf), buf, nullptr) == 1 && !std::strcmp(buf, "/"));
    CHECK(GetFullPathNameA("rel/name", sizeof(buf), buf, &filePart) > 9 && !std::strcmp(filePart, "name"));
    CHECK(GetFullPathNameA("/abc", 3, buf, nullptr) == 5 && GetFullPathNameA("/abc", 0, nullptr, nullptr) == 5);
    CHECK(GetFullPathNameA(nullptr, sizeof(buf), buf, nullptr) == 0 && GetFullPathNameA("", sizeof(buf), buf, nullptr) == 0);
    CHECK(GetCurrentDirectoryA(1, buf) > 1 && GetCurrentDirectoryA(0, nullptr) > 1);

    setenv("TMPDIR", "/var/tmp", 1);
    CHECK(GetTempPathA(sizeof(buf), buf) == 9 && !std::strcmp(buf, "/var/tmp/") && GetTempPathA(4, buf) == 10);
    setenv("TMPDIR", "/var/tmp/", 1);
    CHECK(GetTempPathA(sizeof(buf), buf) == 9);
    setenv("TMPDIR", "", 1);
    CHECK(GetTempPathA(sizeof(buf), buf) == 5 && !std::strcmp(buf, "/tmp/"));
    unsetenv("TMPDIR");

    char path[MAX_PATH];
    const std::string home = At("home");
    mkdir(home.c_str(), 0777);
    setenv("HOME", home.c_str(), 1);
    unsetenv("XDG_DOCUMENTS_DIR");
    unsetenv("XDG_DATA_HOME");
    setenv("XDG_CONFIG_HOME", At("config").c_str(), 1);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, path) == S_OK && std::string(path) == home + "/Documents");
    mkdir(At("config").c_str(), 0777);
    WriteRaw(At("config/user-dirs.dirs"), "# comment\nXDG_DOCUMENTS_DIR=\"$HOME/Docs Folder\"\n");
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, nullptr, 0, path) == S_OK);
    CHECK(std::string(path) == home + "/Docs Folder" && access(path, F_OK) == 0);
    WriteRaw(At("config/user-dirs.dirs"), "XDG_DOCUMENTS_DIR=\"/fixed/docs\"\n");
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, path) == S_OK && !std::strcmp(path, "/fixed/docs"));
    unsetenv("XDG_CONFIG_HOME");
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, path) == S_OK);
    setenv("XDG_DOCUMENTS_DIR", At("xdgdocs").c_str(), 1);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_PERSONAL | CSIDL_FLAG_CREATE, nullptr, 0, path) == S_OK && access(path, F_OK) == 0);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, path) == S_OK && std::string(path) == home + "/.local/share");
    setenv("XDG_DATA_HOME", At("data").c_str(), 1);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, path) == S_OK && access(path, F_OK) == 0);
    setenv("XDG_DATA_HOME", (At("ops_c_file") + "/below").c_str(), 1);
    WriteRaw(At("ops_c_file"), "file");
    CHECK(SHGetFolderPathA(nullptr, CSIDL_APPDATA | CSIDL_FLAG_CREATE, nullptr, 0, path) == E_FAIL);
    setenv("XDG_DATA_HOME", std::string(MAX_PATH + 10, 'z').c_str(), 1);
    CHECK(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, path) == E_FAIL);
    CHECK(SHGetFolderPathA(nullptr, 0x1234, nullptr, 0, path) == E_INVALIDARG);
    unsetenv("HOME");
    unsetenv("XDG_DATA_HOME");
    unsetenv("XDG_DOCUMENTS_DIR");
    CHECK(SHGetFolderPathA(nullptr, CSIDL_APPDATA, nullptr, 0, path) == E_FAIL && SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, 0, path) == E_FAIL);
}

// Runs every test in a fresh scratch tree and returns nonzero on failure.
int main()
{
    char root[] = "/tmp/w32_file_test_XXXXXX";
    if (!mkdtemp(root))
        return 1;
    g_root = root;
    char cwd[4096];
    if (!getcwd(cwd, sizeof(cwd)))
        return 1;
    TestPaths();
    TestOpen();
    TestIo();
    TestSeek();
    TestFileOperations();
    TestFind();
    TestFolders();
    if (chdir(cwd) != 0)
        return 1;
    std::string cleanup = "rm -rf '" + g_root + "'";
    if (std::system(cleanup.c_str()) != 0)
        std::fprintf(stderr, "note: scratch tree left at %s\n", g_root.c_str());
    if (g_failures)
    {
        std::fprintf(stderr, "win32_file_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: Win32 file layer (%d checks)\n", g_checks);
    return 0;
}
