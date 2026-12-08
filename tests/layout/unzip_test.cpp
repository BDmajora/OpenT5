// Edge case tests for the ZIP reader: archive discovery, catalog walking, member headers, reads and seeks.
#include <qcommon/unzip.h>
#include <zlib/zlib.h>

#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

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
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                     \
        }                                                                                            \
    } while (0)

using Bytes = std::vector<unsigned char>;

// Archives the stub file system serves by path.
static std::map<std::string, Bytes> g_files;
// Bytes the stub reader still delivers before it fails, or negative for no limit.
static long g_readBudget = -1;
// Number of seeks the stub still performs before it fails, or negative for no limit.
static int g_seekBudget = -1;
// Number of allocations left before malloc and calloc fail, or negative for no limit.
static int g_allocBudget = -1;

extern "C" void *__real_malloc(size_t);
extern "C" void *__real_calloc(size_t, size_t);

// Returns null once the allocation budget runs out.
extern "C" void *__wrap_malloc(size_t size)
{
    if (g_allocBudget == 0)
        return nullptr;
    if (g_allocBudget > 0)
        --g_allocBudget;
    return __real_malloc(size);
}

// Returns null once the allocation budget runs out.
extern "C" void *__wrap_calloc(size_t count, size_t size)
{
    if (g_allocBudget == 0)
        return nullptr;
    if (g_allocBudget > 0)
        --g_allocBudget;
    return __real_calloc(count, size);
}

// Opens an in memory archive registered under path.
FILE *FS_FileOpenReadBinary(const char *path)
{
    auto found = g_files.find(path);
    if (found == g_files.end())
        return nullptr;
    if (found->second.empty())
        return std::tmpfile();
    return fmemopen(found->second.data(), found->second.size(), "rb");
}

// Closes a stub file.
void FS_FileClose(FILE *file)
{
    std::fclose(file);
}

// Reads within the configured budget.
unsigned FS_FileRead(void *buffer, unsigned len, FILE *file)
{
    if (g_readBudget >= 0)
    {
        if (static_cast<long>(len) > g_readBudget)
            len = static_cast<unsigned>(g_readBudget);
        g_readBudget -= len;
    }
    return static_cast<unsigned>(std::fread(buffer, 1, len, file));
}

// Seeks with the engine origin order of current, end and set within the configured budget.
int FS_FileSeek(FILE *file, int offset, int origin)
{
    if (g_seekBudget == 0)
        return -1;
    if (g_seekBudget > 0)
        --g_seekBudget;
    const int origins[] = { SEEK_CUR, SEEK_END, SEEK_SET };
    return std::fseek(file, offset, origins[origin]);
}

// Returns the stub file size.
int FS_FileGetFileSize(FILE *file)
{
    const long position = std::ftell(file);
    std::fseek(file, 0, SEEK_END);
    const long bytes = std::ftell(file);
    std::fseek(file, position, SEEK_SET);
    return static_cast<int>(bytes);
}

// Appends value as width little endian bytes.
static void Put(Bytes &out, uint32_t value, int width)
{
    for (int i = 0; i < width; ++i)
        out.push_back(static_cast<unsigned char>(value >> (8 * i)));
}

// Appends text bytes.
static void Put(Bytes &out, const std::string &text)
{
    out.insert(out.end(), text.begin(), text.end());
}

// Overwrites width little endian bytes at offset.
static void Poke(Bytes &bytes, size_t offset, uint32_t value, int width)
{
    for (int i = 0; i < width; ++i)
        bytes[offset + i] = static_cast<unsigned char>(value >> (8 * i));
}

// Returns data compressed as a raw deflate stream.
static Bytes Deflate(const Bytes &data)
{
    z_stream stream{};
    deflateInit2_(&stream, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY, ZLIB_VERSION, sizeof(stream));
    Bytes out(data.size() + 1024);
    stream.next_in = const_cast<Bytef *>(data.data());
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = out.data();
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    return out;
}

// Description of one archive member.
struct Member
{
    // Member name.
    std::string name;
    // Uncompressed bytes.
    Bytes data;
    // Compression method stored in both headers.
    int method = 8;
    // Central directory extra field.
    std::string extra;
    // Central directory comment.
    std::string comment;
    // Local header extra field.
    std::string localExtra;
    // General purpose flags.
    int flags = 0;
};

// Byte offsets of the structures written for one member.
struct Layout
{
    // Offset of each local header within the archive bytes.
    std::vector<size_t> local;
    // Offset of each central directory record within the archive bytes.
    std::vector<size_t> central;
    // Offset of the end of central directory record.
    size_t end = 0;
};

// Builds an archive with an optional prefix and archive comment.
static Bytes BuildZip(const std::vector<Member> &members, Layout *layout = nullptr, const std::string &prefix = "",
                      const std::string &archiveComment = "")
{
    Bytes out(prefix.begin(), prefix.end());
    const size_t base = out.size();
    std::vector<Bytes> packed;
    std::vector<uint32_t> crcs;
    Layout local;
    for (const Member &member : members)
    {
        packed.push_back(member.method == 8 ? Deflate(member.data) : member.data);
        crcs.push_back(static_cast<uint32_t>(crc32(0, member.data.data(), static_cast<uInt>(member.data.size()))));
        local.local.push_back(out.size());
        Put(out, 0x04034b50, 4);
        Put(out, 20, 2);
        Put(out, member.flags, 2);
        Put(out, member.method, 2);
        Put(out, 0x5A2C6B40, 4);
        Put(out, crcs.back(), 4);
        Put(out, static_cast<uint32_t>(packed.back().size()), 4);
        Put(out, static_cast<uint32_t>(member.data.size()), 4);
        Put(out, static_cast<uint32_t>(member.name.size()), 2);
        Put(out, static_cast<uint32_t>(member.localExtra.size()), 2);
        Put(out, member.name);
        Put(out, member.localExtra);
        out.insert(out.end(), packed.back().begin(), packed.back().end());
    }
    const size_t directory = out.size();
    for (size_t i = 0; i < members.size(); ++i)
    {
        const Member &member = members[i];
        local.central.push_back(out.size());
        Put(out, 0x02014b50, 4);
        Put(out, 20, 2);
        Put(out, 20, 2);
        Put(out, member.flags, 2);
        Put(out, member.method, 2);
        Put(out, 0x5A2C6B40, 4);
        Put(out, crcs[i], 4);
        Put(out, static_cast<uint32_t>(packed[i].size()), 4);
        Put(out, static_cast<uint32_t>(member.data.size()), 4);
        Put(out, static_cast<uint32_t>(member.name.size()), 2);
        Put(out, static_cast<uint32_t>(member.extra.size()), 2);
        Put(out, static_cast<uint32_t>(member.comment.size()), 2);
        Put(out, 0, 2);
        Put(out, 0, 2);
        Put(out, 0, 4);
        Put(out, static_cast<uint32_t>(local.local[i] - base), 4);
        Put(out, member.name);
        Put(out, member.extra);
        Put(out, member.comment);
    }
    local.end = out.size();
    Put(out, 0x06054b50, 4);
    Put(out, 0, 2);
    Put(out, 0, 2);
    Put(out, static_cast<uint32_t>(members.size()), 2);
    Put(out, static_cast<uint32_t>(members.size()), 2);
    Put(out, static_cast<uint32_t>(local.end - directory), 4);
    Put(out, static_cast<uint32_t>(directory - base), 4);
    Put(out, static_cast<uint32_t>(archiveComment.size()), 2);
    Put(out, archiveComment);
    if (layout)
        *layout = local;
    return out;
}

// Returns size bytes of a pattern that is either compressible or noisy.
static Bytes Pattern(size_t size, bool noisy, uint32_t seed = 7)
{
    Bytes out(size);
    for (size_t i = 0; i < size; ++i)
    {
        seed = seed * 1103515245u + 12345u;
        out[i] = noisy ? static_cast<unsigned char>(seed >> 16) : static_cast<unsigned char>('a' + i % 26);
    }
    return out;
}

// Registers bytes as path and opens them as an archive.
static unzFile Open(const std::string &path, const Bytes &bytes)
{
    g_files[path] = bytes;
    return unzOpen(path.c_str());
}

// Reads the whole current member in pieces of step bytes.
static Bytes ReadAll(unzFile file, unsigned step)
{
    Bytes out;
    Bytes chunk(step);
    for (;;)
    {
        const int read = unzReadCurrentFile(file, chunk.data(), step);
        if (read <= 0)
            break;
        out.insert(out.end(), chunk.begin(), chunk.begin() + read);
    }
    return out;
}

// Checks archive discovery against missing, tiny, commented and malformed end records.
static void TestOpen()
{
    CHECK(unzOpen("missing.zip") == nullptr);
    CHECK(Open("empty.zip", Bytes()) == nullptr);
    CHECK(Open("tiny.zip", Bytes(21, 0)) == nullptr);
    CHECK(Open("noise.zip", Pattern(5000, true)) == nullptr);

    const std::vector<Member> members = { { "a.txt", Pattern(100, false) } };
    unzFile file = Open("plain.zip", BuildZip(members));
    CHECK(file != nullptr);
    unz_global_info info{};
    CHECK(unzGetGlobalInfo(file, &info) == UNZ_OK && info.number_entry == 1 && info.size_comment == 0);
    CHECK(unzClose(file) == UNZ_OK);

    std::string longComment(3000, 'c');
    file = Open("comment.zip", BuildZip(members, nullptr, "", longComment));
    CHECK(file && unzGetGlobalInfo(file, &info) == UNZ_OK && info.size_comment == 3000);
    unzClose(file);
    std::string maxComment(0xFFFF, 'm');
    file = Open("maxcomment.zip", BuildZip(members, nullptr, "", maxComment));
    CHECK(file != nullptr);
    unzClose(file);

    Layout layout;
    Bytes base = BuildZip(members, &layout);
    Bytes bad = base;
    Poke(bad, layout.end + 20, 5, 2);
    CHECK(Open("badcomment.zip", bad) == nullptr);
    const struct
    {
        // Field offset within the end record.
        size_t offset;
        // Field width.
        int width;
        // Value written.
        uint32_t value;
    } fields[] = {
        { 4, 2, 1 }, { 6, 2, 1 }, { 8, 2, 2 }, { 12, 4, 0x7FFFFFF }, { 16, 4, 0x7FFFFFF }, { 10, 2, 3 }, { 0, 4, 0x06054b51 },
    };
    for (const auto &field : fields)
    {
        bad = base;
        Poke(bad, layout.end + field.offset, field.value, field.width);
        CHECK(Open("badfield.zip", bad) == nullptr);
    }
    bad = base;
    Poke(bad, layout.end + 8, 5, 2);
    Poke(bad, layout.end + 10, 5, 2);
    CHECK(Open("toomany.zip", bad) == nullptr);

    for (long budget = 0; budget < 22; budget += 2)
    {
        g_readBudget = budget;
        g_files["budget.zip"] = base;
        const size_t before = g_files.size();
        unzFile partial = unzOpen("budget.zip");
        g_readBudget = -1;
        CHECK(partial == nullptr && g_files.size() == before);
    }
    g_seekBudget = 0;
    CHECK(Open("noseek.zip", base) == nullptr);
    g_seekBudget = 1;
    CHECK(Open("oneseek.zip", base) == nullptr);
    g_seekBudget = -1;
    g_allocBudget = 0;
    CHECK(Open("noalloc.zip", base) == nullptr);
    g_allocBudget = -1;

    CHECK(unzClose(nullptr) == UNZ_PARAMERROR && unzGetGlobalInfo(nullptr, &info) == UNZ_PARAMERROR);
}

// Checks walking the catalog, reading names, extra fields and comments into small and large buffers.
static void TestCatalog()
{
    std::vector<Member> members = {
        { "first.txt", Pattern(10, false), 0, "EX", "note" },
        { "second.bin", Pattern(5000, true), 8, "", "" },
        { "", Bytes(), 0, "", "" },
    };
    unzFile file = Open("catalog.zip", BuildZip(members, nullptr, "PREFIX-DATA"));
    CHECK(file != nullptr);
    CHECK(unzGoToFirstFile(file) == UNZ_OK);
    unz_file_info info{};
    char name[64];
    char extra[8];
    char comment[8];
    std::memset(name, 'x', sizeof(name));
    CHECK(unzGetCurrentFileInfo(file, &info, name, sizeof(name), extra, sizeof(extra), comment, sizeof(comment)) == UNZ_OK);
    CHECK(!std::strcmp(name, "first.txt") && !std::memcmp(extra, "EX", 2) && !std::strcmp(comment, "note"));
    CHECK(info.uncompressed_size == 10 && info.compression_method == 0 && info.tmu_date.tm_year == 2025);
    char shortName[4];
    char shortExtra[1];
    char shortComment[2];
    CHECK(unzGetCurrentFileInfo(file, nullptr, shortName, sizeof(shortName), shortExtra, sizeof(shortExtra), shortComment,
                                sizeof(shortComment)) == UNZ_OK);
    CHECK(!std::memcmp(shortName, "firs", 4) && shortExtra[0] == 'E' && !std::memcmp(shortComment, "no", 2));
    CHECK(unzGetCurrentFileInfo(file, nullptr, name, 0, extra, 0, comment, 0) == UNZ_OK);
    CHECK(unzGetCurrentFileInfo(file, nullptr, nullptr, 0, nullptr, 0, comment, sizeof(comment)) == UNZ_OK &&
          !std::strcmp(comment, "note"));
    CHECK(unzGetCurrentFileInfo(file, nullptr, nullptr, 0, extra, sizeof(extra), nullptr, 0) == UNZ_OK);
    unsigned long firstPosition = 0;
    CHECK(unzGetCurrentFileInfoPosition(file, &firstPosition) == UNZ_OK);

    CHECK(unzGoToNextFile(file) == UNZ_OK);
    CHECK(unzGetCurrentFileInfo(file, &info, name, sizeof(name), nullptr, 0, nullptr, 0) == UNZ_OK && !std::strcmp(name, "second.bin"));
    unsigned long secondPosition = 0;
    unzGetCurrentFileInfoPosition(file, &secondPosition);
    CHECK(unzGoToNextFile(file) == UNZ_OK);
    CHECK(unzGetCurrentFileInfo(file, &info, name, sizeof(name), nullptr, 0, nullptr, 0) == UNZ_OK && name[0] == 0);
    CHECK(unzGoToNextFile(file) == UNZ_END_OF_LIST_OF_FILE);

    CHECK(unzSetCurrentFileInfoPosition(file, secondPosition) == UNZ_OK);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && ReadAll(file, 333) == members[1].data);
    CHECK(unzSetCurrentFileInfoPosition(file, firstPosition) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(ReadAll(file, 3) == members[0].data);
    CHECK(unzSetCurrentFileInfoPosition(file, secondPosition + 1) == UNZ_BADZIPFILE);
    CHECK(unzGoToNextFile(file) == UNZ_END_OF_LIST_OF_FILE && unzOpenCurrentFile(file) == UNZ_PARAMERROR);
    CHECK(unzSetCurrentFileInfoPosition(file, 0x7FFFFFF0) != UNZ_OK);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzGoToNextFile(file) == UNZ_OK && unzGoToNextFile(file) == UNZ_OK);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && unzReadCurrentFile(file, name, 10) == UNZ_EOF);
    CHECK(unzClose(file) == UNZ_OK);

    unz_file_info dummy;
    unsigned long position;
    CHECK(unzGoToFirstFile(nullptr) == UNZ_PARAMERROR && unzGoToNextFile(nullptr) == UNZ_PARAMERROR);
    CHECK(unzGetCurrentFileInfoPosition(nullptr, &position) == UNZ_PARAMERROR);
    CHECK(unzSetCurrentFileInfoPosition(nullptr, 0) == UNZ_PARAMERROR);
    CHECK(unzGetCurrentFileInfo(nullptr, &dummy, nullptr, 0, nullptr, 0, nullptr, 0) == UNZ_PARAMERROR);

    Layout layout;
    Bytes bytes = BuildZip(members, &layout);
    for (long budget = 0; budget < 46; budget += 2)
    {
        unzFile partial = Open("partialdir.zip", bytes);
        g_readBudget = budget;
        CHECK(unzGoToFirstFile(partial) != UNZ_OK);
        g_readBudget = -1;
        unzClose(partial);
    }
    for (long budget : { 46L, 50L, 55L, 57L, 61L })
    {
        unzFile partial = Open("partialname.zip", bytes);
        unzGoToFirstFile(partial);
        g_readBudget = budget;
        char partName[64];
        char partExtra[8];
        char partComment[8];
        const int result = unzGetCurrentFileInfo(partial, nullptr, partName, sizeof(partName), partExtra, sizeof(partExtra),
                                                 partComment, sizeof(partComment));
        CHECK(budget == 61 ? result == UNZ_OK : result == UNZ_ERRNO);
        g_readBudget = -1;
        unzClose(partial);
    }
    unzFile seeks = Open("seekfail.zip", bytes);
    unzGoToFirstFile(seeks);
    g_seekBudget = 0;
    CHECK(unzGoToFirstFile(seeks) == UNZ_ERRNO);
    g_seekBudget = 1;
    char seekName[2];
    char seekExtra[8];
    CHECK(unzGetCurrentFileInfo(seeks, nullptr, seekName, sizeof(seekName), seekExtra, sizeof(seekExtra), nullptr, 0) == UNZ_ERRNO);
    g_seekBudget = 1;
    char seekComment[8];
    CHECK(unzGetCurrentFileInfo(seeks, nullptr, seekName, sizeof(seekName), nullptr, 0, seekComment, sizeof(seekComment)) == UNZ_ERRNO);
    g_seekBudget = -1;
    unzClose(seeks);

    Bytes magic = bytes;
    Poke(magic, layout.central[0], 0x12345678, 4);
    unzFile badMagic = Open("badmagic.zip", magic);
    CHECK(unzGoToFirstFile(badMagic) == UNZ_BADZIPFILE);
    unzClose(badMagic);
}

// Checks reading and seeking stored and deflated members.
static void TestReads()
{
    const Bytes stored = Pattern(70000, true);
    const Bytes text = Pattern(90000, false);
    std::vector<Member> members = { { "stored.bin", stored, 0 }, { "text.txt", text, 8 }, { "tiny", Bytes{ 42 }, 8 } };
    unzFile file = Open("reads.zip", BuildZip(members, nullptr, "XYZ"));
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unztell(file) == 0 && ReadAll(file, 16384) == stored && unztell(file) == 70000);
    CHECK(unzReadCurrentFile(file, nullptr, 10) == UNZ_EOF);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && unzReadCurrentFile(file, nullptr, 100) == 100 && unztell(file) == 100);
    unsigned char byte = 0;
    CHECK(unzReadCurrentFile(file, &byte, 1) == 1 && byte == stored[100]);
    CHECK(unzReadCurrentFile(file, &byte, 0) == UNZ_EOF);
    CHECK(unzReadCurrentFile(file, &byte, static_cast<unsigned>(INT_MAX) + 1u) == UNZ_PARAMERROR);
    CHECK(unzSeekCurrentFile(file, 60000, SEEK_SET) == UNZ_OK && unztell(file) == 60000);
    CHECK(unzReadCurrentFile(file, &byte, 1) == 1 && byte == stored[60000]);
    CHECK(unzSeekCurrentFile(file, -1, SEEK_END) == UNZ_OK && unzReadCurrentFile(file, &byte, 1) == 1 && byte == stored.back());
    CHECK(unzSeekCurrentFile(file, -50000, SEEK_CUR) == UNZ_OK && unztell(file) == 20000);
    CHECK(unzReadCurrentFile(file, &byte, 1) == 1 && byte == stored[20000]);
    CHECK(unzSeekCurrentFile(file, 0, SEEK_END) == UNZ_OK && unzReadCurrentFile(file, &byte, 1) == UNZ_EOF);
    CHECK(unzSeekCurrentFile(file, 1, SEEK_END) == UNZ_PARAMERROR && unzSeekCurrentFile(file, -70001, SEEK_END) == UNZ_PARAMERROR);
    CHECK(unzSeekCurrentFile(file, 0, 7) == UNZ_PARAMERROR);

    CHECK(unzGoToNextFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unzReadCurrentFile(file, nullptr, 10) == UNZ_PARAMERROR);
    CHECK(ReadAll(file, 1000) == text);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && ReadAll(file, 90000 * 2) == text);
    CHECK(unzSeekCurrentFile(file, 45000, SEEK_SET) == UNZ_OK && unzReadCurrentFile(file, &byte, 1) == 1 && byte == text[45000]);
    CHECK(unzSeekCurrentFile(file, 10, SEEK_SET) == UNZ_OK && unzReadCurrentFile(file, &byte, 1) == 1 && byte == text[10]);
    CHECK(unzGoToNextFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unzReadCurrentFile(file, &byte, 5) == 1 && byte == 42 && unzReadCurrentFile(file, &byte, 5) == UNZ_EOF);
    CHECK(unzCloseCurrentFile(file) == UNZ_OK && unzCloseCurrentFile(file) == UNZ_PARAMERROR);
    CHECK(unzReadCurrentFile(file, &byte, 1) == UNZ_PARAMERROR && unztell(file) == UNZ_PARAMERROR);
    CHECK(unzSeekCurrentFile(file, 0, SEEK_SET) == UNZ_PARAMERROR);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unzClose(file) == UNZ_OK);

    CHECK(unzReadCurrentFile(nullptr, &byte, 1) == UNZ_PARAMERROR && unztell(nullptr) == UNZ_PARAMERROR);
    CHECK(unzSeekCurrentFile(nullptr, 0, SEEK_SET) == UNZ_PARAMERROR && unzCloseCurrentFile(nullptr) == UNZ_PARAMERROR);

    file = Open("reopen.zip", BuildZip(members));
    unzGoToFirstFile(file);
    unzGoToNextFile(file);
    unsigned long position = 0;
    unzGetCurrentFileInfoPosition(file, &position);
    CHECK(unzReOpen("reopen.zip", nullptr) == nullptr && unzReOpen("nothere.zip", file) == nullptr);
    g_allocBudget = 0;
    CHECK(unzReOpen("reopen.zip", file) == nullptr);
    g_allocBudget = -1;
    unzFile clone = unzReOpen("reopen.zip", file);
    CHECK(clone && unzSetCurrentFileInfoPosition(clone, position) == UNZ_OK && unzOpenCurrentFile(clone) == UNZ_OK);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK);
    unsigned char a = 0;
    unsigned char b = 0;
    CHECK(unzSeekCurrentFile(clone, 500, SEEK_SET) == UNZ_OK && unzReadCurrentFile(file, &a, 1) == 1);
    CHECK(unzReadCurrentFile(clone, &b, 1) == 1 && a == text[0] && b == text[500]);
    unzClose(clone);
    unzClose(file);
}

// Checks local header coherence, data corruption, truncation and allocation failures.
static void TestCorruption()
{
    const Bytes text = Pattern(30000, false);
    std::vector<Member> members = { { "m.txt", text, 8, "", "", "LEXTRA" } };
    Layout layout;
    const Bytes good = BuildZip(members, &layout);
    unzFile file = Open("good.zip", good);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK && ReadAll(file, 7000) == text);
    unzClose(file);

    const size_t local = layout.local[0];
    const struct
    {
        // Offset within the local header.
        size_t offset;
        // Field width.
        int width;
        // Value written.
        uint32_t value;
    } localFields[] = {
        { 0, 4, 0 }, { 8, 2, 0 }, { 14, 4, 1 }, { 18, 4, 1 }, { 22, 4, 1 }, { 26, 2, 4 },
    };
    for (const auto &field : localFields)
    {
        Bytes bad = good;
        Poke(bad, local + field.offset, field.value, field.width);
        file = Open("badlocal.zip", bad);
        CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_BADZIPFILE);
        unzClose(file);
    }
    Bytes described = good;
    Poke(described, local + 6, 8, 2);
    Poke(described, layout.central[0] + 8, 8, 2);
    Poke(described, local + 14, 0, 4);
    Poke(described, local + 18, 0, 4);
    Poke(described, local + 22, 0, 4);
    file = Open("descriptor.zip", described);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK && ReadAll(file, 9999) == text);
    unzClose(file);

    Bytes method = good;
    Poke(method, local + 8, 12, 2);
    Poke(method, layout.central[0] + 10, 12, 2);
    file = Open("method.zip", method);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_BADZIPFILE);
    unzClose(file);

    for (long budget = 0; budget < 30; budget += 2)
    {
        file = Open("shortlocal.zip", good);
        unzGoToFirstFile(file);
        g_readBudget = budget;
        CHECK(unzOpenCurrentFile(file) == UNZ_BADZIPFILE);
        g_readBudget = -1;
        unzClose(file);
    }
    file = Open("seeklocal.zip", good);
    unzGoToFirstFile(file);
    g_seekBudget = 0;
    CHECK(unzOpenCurrentFile(file) == UNZ_BADZIPFILE);
    g_seekBudget = -1;
    CHECK(unzOpenCurrentFile(file) == UNZ_OK);
    g_seekBudget = 0;
    unsigned char byte;
    CHECK(unzReadCurrentFile(file, &byte, 1) == UNZ_ERRNO);
    g_seekBudget = -1;
    unzClose(file);

    std::vector<Member> storedMember = { { "s.bin", Pattern(100, true), 0 } };
    Layout storedLayout;
    Bytes stored = BuildZip(storedMember, &storedLayout);
    Poke(stored, storedLayout.local[0] + 18, 50, 4);
    Poke(stored, storedLayout.central[0] + 20, 50, 4);
    file = Open("storedsize.zip", stored);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_BADZIPFILE);
    unzClose(file);
    stored = BuildZip(storedMember, &storedLayout);
    Poke(stored, storedLayout.local[0] + 18, 0, 4);
    Poke(stored, storedLayout.local[0] + 22, 0, 4);
    Poke(stored, storedLayout.central[0] + 20, 0, 4);
    Poke(stored, storedLayout.central[0] + 24, 0, 4);
    Poke(stored, storedLayout.local[0] + 6, 8, 2);
    Poke(stored, storedLayout.central[0] + 8, 8, 2);
    file = Open("storedempty.zip", stored);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK && unzReadCurrentFile(file, &byte, 1) == UNZ_EOF);
    unzClose(file);
    stored = BuildZip(storedMember, &storedLayout);
    stored.resize(storedLayout.local[0] + 30 + 5 + 40);
    Bytes tail = BuildZip(storedMember);
    tail.erase(tail.begin(), tail.begin() + static_cast<long>(storedLayout.central[0]));
    file = Open("storedshort.zip", stored);
    CHECK(file == nullptr);

    Bytes data = good;
    const size_t payload = local + 30 + 5 + 6;
    for (size_t i = 0; i < 64; ++i)
        data[payload + i] ^= 0xA5;
    file = Open("baddata.zip", data);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    Bytes sink(40000);
    CHECK(unzReadCurrentFile(file, sink.data(), 40000) < 0);
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && unzSeekCurrentFile(file, 20000, SEEK_SET) < 0);
    unzClose(file);

    Bytes longer = good;
    Poke(longer, local + 22, 30001, 4);
    Poke(longer, layout.central[0] + 24, 30001, 4);
    file = Open("longer.zip", longer);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unzReadCurrentFile(file, sink.data(), 40000) == UNZ_BADZIPFILE);
    unzClose(file);

    Bytes shorter = good;
    const uint32_t packedSize = static_cast<uint32_t>(layout.central[0] - payload);
    Poke(shorter, local + 18, packedSize / 2, 4);
    Poke(shorter, layout.central[0] + 20, packedSize / 2, 4);
    file = Open("shorter.zip", shorter);
    CHECK(unzGoToFirstFile(file) == UNZ_OK && unzOpenCurrentFile(file) == UNZ_OK);
    CHECK(unzReadCurrentFile(file, sink.data(), 40000) < 0);
    unzClose(file);

    file = Open("alloc.zip", good);
    unzGoToFirstFile(file);
    for (int budget = 0; budget < 3; ++budget)
    {
        g_allocBudget = budget;
        CHECK(unzOpenCurrentFile(file) != UNZ_OK);
        g_allocBudget = -1;
    }
    CHECK(unzOpenCurrentFile(file) == UNZ_OK && unzSeekCurrentFile(file, 100, SEEK_SET) == UNZ_OK);
    g_allocBudget = 0;
    CHECK(unzSeekCurrentFile(file, 10, SEEK_SET) != UNZ_OK);
    g_allocBudget = -1;
    CHECK(unzOpenCurrentFile(nullptr) == UNZ_PARAMERROR);
    unzClose(file);
}

// Runs every test and returns nonzero on failure.
int main()
{
    TestOpen();
    TestCatalog();
    TestReads();
    TestCorruption();
    if (g_failures)
    {
        std::fprintf(stderr, "unzip_test: %d of %d checks failed\n", g_failures, g_checks);
        return 1;
    }
    std::printf("PASS: ZIP reader (%d checks)\n", g_checks);
    return 0;
}
