// zlib stream test (64-bit port): the engine compresses network messages with the vendored zlib and passes
// sizeof(z_stream) to deflateInit2_/inflateInit2_, which refuse a stream whose size they do not recognise.
//
// Regression: msg_mp.cpp and live_storage_pub.cpp passed the 32-bit value 52, so on a 64-bit build every init returned
// Z_VERSION_ERROR and nothing was ever compressed. The pointer members of the stream also have to be cleared as whole
// pointers (the exe cleared 12/16 bytes, three/four 32-bit slots).
#include <zlib/zlib.h>
#include <clientscript/cscr_compression.h>
#include <clientscript/cscr_parser.h>
#include <qcommon/unzip.h>
#include <universal/com_fileaccess.h>
#include <universal/com_files.h>
#include <universal/com_shared.h>
#include <universal/q_shared.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        exit(1);
    }
}

static z_stream_s MakeStream()
{
    z_stream_s stream;
    memset(&stream, 0xA5, sizeof(stream)); // stack garbage: init has to cope with whatever the caller left in it
    stream.zalloc = Z_NULL;
    stream.zfree = Z_NULL;
    stream.opaque = Z_NULL;
    stream.data_type = 0;
    return stream;
}

static void CheckCompressedSource()
{
    constexpr char text[] = "fixture text";
    std::array<unsigned char, 128> asset{};
    uLongf compressed = asset.size() - 8;
    Check(compress(asset.data() + 8, &compressed, reinterpret_cast<const unsigned char *>(text), sizeof(text) - 1) == Z_OK,
          "compress an original script fixture");
    asset[0] = sizeof(text) - 1;
    asset[4] = static_cast<unsigned char>(compressed);
    const size_t bytes = 8 + compressed;
    auto source = ScrCompressedSource::Read({asset.data(), bytes});
    std::array<char, sizeof(text)> output;
    output.fill('x');
    Check(source.Inflate(output) && !memcmp(output.data(), text, sizeof(text)), "decode and terminate a compressed source asset");
    Check(!source.Inflate({output.data(), output.size() - 1}), "require capacity for the text and its terminator");
    Check(ScrCompressedSource::Read({asset.data(), 7}).compressed.empty(), "reject a short header");
    Check(ScrCompressedSource::Read({asset.data(), bytes - 1}).compressed.empty(), "reject a compressed size outside the raw-file bounds");
    ++asset[0];
    source = ScrCompressedSource::Read({asset.data(), bytes});
    std::array<char, 128> longOutput{};
    Check(!source.Inflate(longOutput), "reject an incorrect decoded length");
    --asset[0];
    asset[bytes - 1] ^= 0xff;
    source = ScrCompressedSource::Read({asset.data(), bytes});
    Check(!source.Inflate(output), "reject a bad zlib checksum even when the decoded length matches");
    compressed = asset.size() - 8;
    Check(compress(asset.data() + 8, &compressed, reinterpret_cast<const unsigned char *>(text), 0) == Z_OK,
          "compress an empty script fixture");
    asset[0] = 0;
    asset[4] = static_cast<unsigned char>(compressed);
    source = ScrCompressedSource::Read({asset.data(), 8 + compressed});
    Check(source.Inflate(output) && output[0] == '\0', "decode an empty script to an empty string");
}

static void CheckFormattedScriptLine()
{
    std::array<char, 1025> buffer{};
    buffer[0] = '\r';
    Scr_CopyFormattedLine(buffer.data() + 1, "");
    Check(buffer[0] == '\r' && buffer[1] == '\0', "an empty script line preserves the byte before the output");
    Scr_CopyFormattedLine(buffer.data() + 1, "a\tb\r");
    Check(!strcmp(buffer.data() + 1, "a b"), "expand tabs and drop a trailing carriage return");
    const std::string longLine(1400, 'x');
    Scr_CopyFormattedLine(buffer.data() + 1, longLine.c_str());
    Check(strlen(buffer.data() + 1) == 1023, "bound a long script line to the display buffer");
}

FILE *FS_FileOpenReadBinary(const char *path) { return std::fopen(path, "rb"); }
void FS_FileClose(FILE *file) { std::fclose(file); }
unsigned FS_FileRead(void *buffer, unsigned len, FILE *file) { return std::fread(buffer, 1, len, file); }
int FS_FileSeek(FILE *file, int offset, int origin)
{
    const int origins[] = {SEEK_CUR, SEEK_END, SEEK_SET};
    return std::fseek(file, offset, origins[origin]);
}
int FS_FileGetFileSize(FILE *file)
{
    const long pos = std::ftell(file);
    std::fseek(file, 0, SEEK_END);
    const long bytes = std::ftell(file);
    std::fseek(file, pos, SEEK_SET);
    return static_cast<int>(bytes);
}

unsigned int *Z_Malloc(int size, const char *, int)
{
    auto *buffer = static_cast<unsigned int *>(std::calloc(1, size));
    Check(buffer != nullptr, "allocate the archive catalog");
    return buffer;
}

bool Assert_MyHandler(const char *, int, int, const char *, ...)
{
    Check(false, "unexpected engine assertion");
    return false;
}

static void WriteZipNumber(FILE *file, uint32_t value, unsigned width)
{
    for (unsigned i = 0; i < width; ++i)
        Check(std::fputc((value >> (8 * i)) & 0xff, file) != EOF, "write a ZIP record field");
}

static void WriteZipBytes(FILE *file, const std::string &bytes)
{
    Check(std::fwrite(bytes.data(), 1, bytes.size(), file) == bytes.size(), "write a ZIP record name");
}

static void CheckArchiveCatalog()
{
    FILE *file = std::tmpfile();
    Check(file != nullptr, "create the ZIP catalog fixture");
    const std::array names{std::string("START.TXT"), std::string(255, 'A'), std::string(256, 'B'),
                           std::string("bad\0name", 8), std::string(180, 'D') + "/", std::string("LAST.TXT")};
    std::array<uint32_t, names.size()> offsets{};
    for (size_t i = 0; i < names.size(); ++i)
    {
        offsets[i] = static_cast<uint32_t>(std::ftell(file));
        WriteZipNumber(file, 0x04034b50, 4);
        WriteZipNumber(file, 20, 2);
        for (unsigned field = 0; field < 5; ++field)
            WriteZipNumber(file, 0, 4);
        WriteZipNumber(file, names[i].size(), 2);
        WriteZipNumber(file, 0, 2);
        WriteZipBytes(file, names[i]);
    }
    const uint32_t directoryOffset = static_cast<uint32_t>(std::ftell(file));
    for (size_t i = 0; i < names.size(); ++i)
    {
        WriteZipNumber(file, 0x02014b50, 4);
        WriteZipNumber(file, 20, 2);
        WriteZipNumber(file, 20, 2);
        for (unsigned field = 0; field < 5; ++field)
            WriteZipNumber(file, 0, 4);
        WriteZipNumber(file, names[i].size(), 2);
        for (unsigned field = 0; field < 4; ++field)
            WriteZipNumber(file, 0, 2);
        WriteZipNumber(file, 0, 4);
        WriteZipNumber(file, offsets[i], 4);
        WriteZipBytes(file, names[i]);
    }
    const uint32_t directorySize = static_cast<uint32_t>(std::ftell(file)) - directoryOffset;
    WriteZipNumber(file, 0x06054b50, 4);
    WriteZipNumber(file, 0, 4);
    WriteZipNumber(file, names.size(), 2);
    WriteZipNumber(file, names.size(), 2);
    WriteZipNumber(file, directorySize, 4);
    WriteZipNumber(file, directoryOffset, 4);
    WriteZipNumber(file, 0, 2);
    Check(std::fflush(file) == 0, "finish writing the ZIP catalog fixture");

    auto path = "/proc/self/fd/" + std::to_string(fileno(file));
    iwd_t *iwd = FS_LoadZipFile(path.data(), "test.iwd");
    Check(iwd && iwd->numFiles == 4, "index the addressable names and keep entries after overlong and embedded-NUL names");
    Check(std::strcmp(iwd->iwdBasename, "test") == 0 && std::strcmp(iwd->buildBuffer[0].name, "start.txt") == 0 &&
          iwd->buildBuffer[1].name == std::string(255, 'a') && std::strcmp(iwd->buildBuffer[3].name, "last.txt") == 0,
          "index exact normalized names up to the engine limit");
    int depth = -1;
    Check(FS_ReturnPath(iwd->buildBuffer[2].name, &depth) == 180 && depth == 0, "parse a long directory name");
    const std::string nested = std::string(iwd->buildBuffer[2].name) + "index.txt";
    Check(Com_FilterPath("*\\INDEX.TXT", nested.c_str(), 0), "filter a complete long path with mixed case and separators");
    Check(!Com_FilterPath("*\\INDEX.TXT", nested.c_str(), 1), "retain case-sensitive wildcard matching when requested");
    Check(!Com_FilterPath("????????", "short", 0) && !Com_FilterPath("a[bc", "ab", 0),
          "reject a pattern that consumes more characters than provided or has an incomplete range");
    Check(unzSetCurrentFileInfoPosition(iwd->handle, iwd->buildBuffer[3].pos) == UNZ_OK &&
          unzOpenCurrentFile(iwd->handle) == UNZ_OK, "open the entry following skipped names from its index");
    Check(unzClose(iwd->handle) == UNZ_OK, "close the archive catalog");
    std::free(iwd->buildBuffer);
    std::free(iwd);

    Check(std::fseek(file, directoryOffset + 46 + names.front().size(), SEEK_SET) == 0, "locate the second central record");
    WriteZipNumber(file, 0, 4);
    Check(std::fflush(file) == 0, "corrupt the central record's signature");
    Check(FS_LoadZipFile(path.data(), "test.iwd") == nullptr, "reject a partial catalog after a directory read failure");
    Check(std::fclose(file) == 0, "close the ZIP fixture");
}

static void CheckArchiveSeek(const std::vector<unsigned char> &input, const unsigned char *packed,
                             size_t packedSize, unsigned char method)
{
    // A local ZIP header with sizes supplied through the member's directory record.
    unsigned char header[30] = {0x50, 0x4b, 0x03, 0x04, 20, 0, 8, 0, method};
    unz_s archive{};
    archive.file = std::tmpfile();
    Check(archive.file != nullptr, "create the ZIP member fixture");
    Check(std::fwrite(header, 1, sizeof(header), archive.file) == sizeof(header) &&
          std::fwrite(packed, 1, packedSize, archive.file) == packedSize, "write the ZIP member fixture");
    unsigned char directory[46] = {0x50, 0x4b, 0x01, 0x02, 20, 0, 20, 0, 8, 0, method};
    for (unsigned i = 0; i < 4; ++i)
    {
        directory[20 + i] = static_cast<unsigned char>(packedSize >> (8 * i));
        directory[24 + i] = static_cast<unsigned char>(input.size() >> (8 * i));
    }
    Check(std::fwrite(directory, 1, sizeof(directory), archive.file) == sizeof(directory), "write the ZIP directory entry");
    archive.current_file_ok = true;
    archive.cur_file_info.compression_method = method;
    archive.cur_file_info.uncompressed_size = input.size();
    archive.cur_file_info.compressed_size = packedSize;
    auto handle = reinterpret_cast<unzFile>(&archive);
    Check(unzOpenCurrentFile(handle) == UNZ_OK, "open the ZIP member");
    Check(unzSeekCurrentFile(handle, 4200, SEEK_SET) == UNZ_OK && unztell(handle) == 4200, "seek forward across chunks");
    unsigned char byte = 0;
    Check(unzReadCurrentFile(handle, &byte, 1) == 1 && byte == input[4200], "read after a forward seek");
    const std::string archivePath = "/proc/self/fd/" + std::to_string(fileno(archive.file));
    const auto clone = unzReOpen(archivePath.c_str(), handle);
    Check(clone && unzSetCurrentFileInfoPosition(clone, sizeof(header) + packedSize) == UNZ_OK &&
          unzOpenCurrentFile(clone) == UNZ_OK, "open a second reader for the archive");
    Check(unzSeekCurrentFile(clone, 120, SEEK_SET) == UNZ_OK &&
          unzReadCurrentFile(clone, &byte, 1) == 1 && byte == input[120] &&
          unztell(handle) == 4201, "keep the original reader's position while seeking and reading through the clone");
    Check(unzClose(clone) == UNZ_OK, "close the archive clone");
    Check(unzSeekCurrentFile(handle, -12, SEEK_CUR) == UNZ_OK && unztell(handle) == 4189, "seek backward relative to position");
    Check(unzReadCurrentFile(handle, &byte, 1) == 1 && byte == input[4189], "read after a backward seek");
    Check(unzSeekCurrentFile(handle, -1, SEEK_END) == UNZ_OK, "seek to the last byte");
    Check(unzReadCurrentFile(handle, &byte, 1) == 1 && byte == input.back(), "read the last byte");
    Check(unzSeekCurrentFile(handle, 0, SEEK_END) == UNZ_OK && unzReadCurrentFile(handle, &byte, 1) == 0, "seek to EOF");
    Check(unzSeekCurrentFile(handle, 1, SEEK_END) != UNZ_OK && unztell(handle) == static_cast<long>(input.size()),
          "reject a seek past EOF and keep the cursor");
    Check(unzSeekCurrentFile(handle, -1, SEEK_SET) != UNZ_OK, "reject a negative absolute offset");
    Check(unzSeekCurrentFile(handle, 0, SEEK_SET) == UNZ_OK &&
          unzReadCurrentFile(handle, &byte, 1) == 1 && byte == input.front(), "rewind to the first byte");
    Check(unzCloseCurrentFile(handle) == UNZ_OK, "close the ZIP member");
    // An archive with a stub may specify an offset that wraps back to the start of the file.
    archive.byte_before_the_zipfile = 8;
    archive.cur_file_info_internal.offset_curfile = UINT32_MAX - 7;
    Check(unzOpenCurrentFile(handle) == UNZ_BADZIPFILE, "reject a local header offset outside the signed seek range");
    archive.byte_before_the_zipfile = archive.cur_file_info_internal.offset_curfile = 0;
    if (method == 0)
    {
        ++archive.cur_file_info.uncompressed_size;
        Check(unzOpenCurrentFile(handle) == UNZ_BADZIPFILE, "reject a stored member with inconsistent sizes");
    }
    else
    {
        Check(unzOpenCurrentFile(handle) == UNZ_OK, "reopen the deflated member");
        Check(unzReadCurrentFile(handle, nullptr, 1) == UNZ_PARAMERROR && unztell(handle) == 0,
              "reject a missing deflate output buffer and preserve the cursor");
        Check(unzCloseCurrentFile(handle) == UNZ_OK, "close the deflated member");
        ++archive.cur_file_info.uncompressed_size;
        Check(unzOpenCurrentFile(handle) == UNZ_OK, "open the member with an overstated directory length");
        std::vector<unsigned char> bytes(archive.cur_file_info.uncompressed_size);
        Check(unzReadCurrentFile(handle, bytes.data(), bytes.size()) == UNZ_BADZIPFILE,
              "report a compressed stream that ends before the declared size");
        Check(unzCloseCurrentFile(handle) == UNZ_OK, "close the malformed member");
    }
    archive.byte_before_the_zipfile = sizeof(header) + packedSize + 1;
    Check(unzSetCurrentFileInfoPosition(handle, std::numeric_limits<unsigned long>::max()) != UNZ_OK,
          "reject a central record position that would wrap onto a valid record");
    Check(std::fclose(archive.file) == 0, "close the ZIP member fixture");
}

static void CheckFilePaths()
{
    char path[64]{};
    Check(FS_SanitizeFilename("\\./maps//./test.\\example.cfg", path, sizeof(path)) &&
          std::strcmp(path, "maps/test./example.cfg") == 0, "normalize mixed separators and dot components");
    Check(FS_SanitizeFilename("./", path, sizeof(path)) && !*path, "normalize the virtual filesystem root");
    Check(FS_SanitizeFilename("maps\\./", path, sizeof(path)) && std::strcmp(path, "maps/") == 0,
          "keep the directory separator at the end");
    Check(FS_SanitizeFilename("maps/caf\xc3\xa9.cfg", path, sizeof(path)) && std::strcmp(path, "maps/caf\xc3\xa9.cfg") == 0,
          "preserve UTF-8 filename bytes");
    Check(!FS_SanitizeFilename("maps/../file", path, sizeof(path)) &&
          !FS_SanitizeFilename("namespace::asset", path, sizeof(path)), "reject forbidden virtual path sequences");
    Check(FS_SanitizeFilename("file", path, 5) && !FS_SanitizeFilename("file", path, 4), "bound the destination and terminator");
    Check(!FS_FilesAreLoadedGlobally("") && !FS_FilesAreLoadedGlobally("a") &&
          !FS_FilesAreLoadedGlobally(".tx") && FS_FilesAreLoadedGlobally("a.TxT"),
          "check asset suffixes within the name bounds");
}

static void CheckLargeFilePosition()
{
    FILE *file = std::tmpfile();
    Check(file != nullptr, "open the sparse file position fixture");
    constexpr off_t offset = (int64_t{1} << 32) + 17;
    Check(fseeko(file, offset, SEEK_SET) == 0 && std::fputc(1, file) == 1 &&
          FileWrapper_Tell(file) == offset + 1, "report a writable stream position above 4 GiB");
    Check(std::fclose(file) == 0 && FileWrapper_Tell(nullptr) == -1, "report an unavailable stream position");
}

static void CheckWideCalendarTime()
{
    qtime_s time{};
    Com_GetQTime(int64_t{1} << 31, &time, false);
    Check(time.tm_year == 138 && time.tm_mon == 0 && time.tm_mday == 19 &&
          time.tm_hour == 3 && time.tm_min == 14 && time.tm_sec == 8,
          "calendar conversion accepts a timestamp above the legacy signed range");
}

static void CheckMemoryFill()
{
    for (size_t offset = 0; offset < 16; ++offset)
        for (size_t count = 0; count < 48; ++count)
            for (int value : {-1, 0, 255, 0x1234})
            {
                std::array<unsigned char, 64> expected, actual;
                expected.fill(0x5a);
                actual = expected;
                for (size_t i = 0; i < count; ++i)
                    expected[offset + i] = static_cast<unsigned char>(value);
                Com_Memset(actual.data() + offset, value, count);
                Check(actual == expected, "memory fill matches the scalar byte reference at any alignment");
            }
    Com_Memset(nullptr, 0, 0);
}

int main()
{
    CheckCompressedSource();
    CheckFormattedScriptLine();
    CheckMemoryFill();
    CheckFilePaths();
    CheckLargeFilePosition();
    CheckWideCalendarTime();
    printf("sizeof(z_stream_s) = %zu (the exe passed 52)\n", sizeof(z_stream_s));

    // The stale literal is rejected.
    {
        z_stream_s stream = MakeStream();
        Check(deflateInit2_(&stream, 9, 8, -13, 1, 0, "1.2.3", 52) == Z_VERSION_ERROR,
              "a stream size of 52 must be refused on this build (deflateInit2_)");
        stream = MakeStream();
        Check(inflateInit2_(&stream, -13, "1.2.3", 52) == Z_VERSION_ERROR, "a stream size of 52 must be refused (inflateInit2_)");
    }

    // The engine's calling convention with sizeof(z_stream_s): raw deflate, 13 bit window, then inflate.
    std::vector<unsigned char> input(6000);
    for (size_t i = 0; i < input.size(); ++i)
        input[i] = (unsigned char)((i * 7 + (i >> 5)) & 0xFF); // compressible but not trivial

    std::vector<unsigned char> packed(input.size() + 64);
    z_stream_s out = MakeStream();
    out.next_in = input.data();
    out.avail_in = (uInt)input.size();
    out.next_out = packed.data();
    out.avail_out = (uInt)packed.size();
    Check(deflateInit2_(&out, 9, 8, -13, 1, 0, "1.2.3", (int)sizeof(z_stream_s)) == Z_OK, "deflateInit2_ with sizeof(z_stream_s)");
    Check(deflate(&out, Z_FINISH) == Z_STREAM_END, "deflate to the end of the stream");
    const size_t packedSize = packed.size() - out.avail_out;
    Check(deflateEnd(&out) == Z_OK, "deflateEnd");
    Check(packedSize > 0 && packedSize < input.size(), "the payload compresses");

    std::vector<unsigned char> restored(input.size() + 16);
    z_stream_s in = MakeStream();
    in.next_in = packed.data();
    in.avail_in = (uInt)packedSize;
    in.next_out = restored.data();
    in.avail_out = (uInt)restored.size();
    Check(inflateInit2_(&in, -13, "1.2.3", (int)sizeof(z_stream_s)) == Z_OK, "inflateInit2_ with sizeof(z_stream_s)");
    Check(inflate(&in, Z_FINISH) == Z_STREAM_END, "inflate to the end of the stream");
    const size_t restoredSize = restored.size() - in.avail_out;
    Check(inflateEnd(&in) == Z_OK, "inflateEnd");
    Check(restoredSize == input.size() && memcmp(restored.data(), input.data(), input.size()) == 0, "round trip restores the input");

    CheckArchiveSeek(input, packed.data(), packedSize, 8);
    CheckArchiveSeek(input, input.data(), input.size(), 0);
    CheckArchiveCatalog();
    printf("PASS: zlib stream init with sizeof(z_stream_s), %zu bytes -> %zu bytes -> %zu bytes\n", input.size(), packedSize, restoredSize);
    std::puts("PASS: seek and read in deflated and stored ZIP members");
    return 0;
}
