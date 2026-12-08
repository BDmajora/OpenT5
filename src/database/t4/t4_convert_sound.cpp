// Imports the WAV data and alias metadata in World at War map zones.
#include "t4_convert_internal.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <thread>
#include <unordered_set>
#include <qcommon/common.h>
#include <sound/ms_adpcm.h>
#include <sound/snd_bank.h>
#include <sound/snd_utils.h>
#include <sound/xwma_decode.h>
#include <universal/com_files.h>
#include <win32/win_shared.h>

namespace t4conv
{
namespace
{
uint16_t U16(const unsigned char *p)
{
    return p[0] | (uint16_t(p[1]) << 8);
}

uint32_t U32(const unsigned char *p)
{
    return U16(p) | (uint32_t(U16(p + 2)) << 16);
}

// Imported xWMA clips (map zones such as Alcatraz carry them as loaded sounds). The engine's software XAudio2 decodes
// xWMA through an external decoder on one worker thread, one clip per play; a busy round queued gunshots behind each
// other until sounds came late and then not at all. FinishSoundBank collects every imported clip here and
// TranscodeImportedXwma turns them into the native MS ADPCM layout once, at load, in parallel, keeping the result in
// <fs_homepath>/t4cache/sound so later loads read it back.
struct XwmaJob
{
    LoadedSound *sound;
    media::XwmaFormat format;
    std::span<const uint8_t> packets;
    std::span<const uint32_t> packetEnds;
    std::vector<uint8_t> adpcm;
    unsigned int frames = 0;
    bool cached = false;
    bool silenced = false;
};
std::vector<XwmaJob> *g_xwmaJobs;

LoadedSound *ConvertWave(Conv &c, const char *name, const unsigned char *bytes, size_t size)
{
    if (!name || !bytes || size < 12 || memcmp(bytes, "RIFF", 4))
        return nullptr;
    const bool xwma = memcmp(bytes + 8, "XWMA", 4) == 0;
    if (!xwma && memcmp(bytes + 8, "WAVE", 4))
        return nullptr;

    const unsigned char *format = nullptr;
    unsigned int formatSize = 0;
    const unsigned char *samples = nullptr;
    unsigned int dataSize = 0;
    unsigned int factFrames = 0;
    const unsigned char *packetEnds = nullptr;
    unsigned int packetEndsSize = 0;
    const size_t limit = std::min(size, size_t(U32(bytes + 4)) + 8);
    for (size_t offset = 12; offset + 8 <= limit;)
    {
        const unsigned char *chunk = bytes + offset;
        const uint32_t length = U32(chunk + 4);
        offset += 8;
        if (length > limit - offset)
            return nullptr;
        if (!memcmp(chunk, "fmt ", 4) && length >= 16 && !format)
        {
            format = chunk + 8;
            formatSize = length;
        }
        else if (!memcmp(chunk, "data", 4) && !samples)
        {
            samples = chunk + 8;
            dataSize = length;
        }
        else if (xwma && !memcmp(chunk, "dpds", 4) && !packetEnds)
        {
            packetEnds = chunk + 8;
            packetEndsSize = length;
        }
        else if (!memcmp(chunk, "fact", 4) && length >= 4)
        {
            factFrames = U32(chunk + 8);
        }
        offset += size_t(length) + (length & 1u);
    }
    if (!format || !samples || !dataSize)
        return nullptr;

    const unsigned int encoding = U16(format);
    const unsigned int channels = U16(format + 2);
    const unsigned int rate = U32(format + 4);
    const unsigned int align = U16(format + 12);
    const unsigned int bits = U16(format + 14);
    if ((channels != 1 && channels != 2) || !rate || !align)
        return nullptr;

    snd_asset_format assetFormat;
    unsigned int frames;
    char *data;
    uint32_t *seekTable = nullptr;
    unsigned int packetCount = 0;
    if (xwma)
    {
        const unsigned int frameBytes = channels * 2;
        packetCount = dataSize / align;
        if (encoding != 0x161 || bits != 16 || formatSize < 18 || U16(format + 16) != 0
            || U32(format + 8) == 0 || !packetEnds || dataSize % align != 0
            || packetEndsSize % 4 != 0 || packetCount != packetEndsSize / 4)
            return nullptr;
        uint32_t lastEnd = 0;
        for (unsigned int i = 0; i < packetCount; ++i)
        {
            const uint32_t end = U32(packetEnds + size_t(i) * 4);
            if (end < lastEnd || end % frameBytes != 0)
                return nullptr;
            lastEnd = end;
        }
        if (!lastEnd)
            return nullptr;
        seekTable = c.Alloc<uint32_t>(packetCount);
        for (unsigned int i = 0; i < packetCount; ++i)
            seekTable[i] = U32(packetEnds + size_t(i) * 4);
        frames = lastEnd / frameBytes;
        data = c.Alloc<char>(dataSize);
        memcpy(data, samples, dataSize);
        assetFormat = SND_ASSET_FORMAT_WMA_IMPORTED;
    }
    else if (encoding == 1 && bits == 8 && align == channels)
    {
        // The driver consumes signed 16-bit PCM. WaW includes unsigned 8-bit WAVs.
        dataSize -= dataSize % align;
        if (dataSize > std::numeric_limits<unsigned int>::max() / 2)
            return nullptr;
        frames = dataSize / align;
        auto *pcm = c.Alloc<int16_t>(dataSize);
        for (unsigned int i = 0; i < dataSize; ++i)
            pcm[i] = static_cast<int16_t>((int(samples[i]) - 128) * 256);
        data = reinterpret_cast<char *>(pcm);
        dataSize *= 2;
        assetFormat = SND_ASSET_FORMAT_PCMS16;
    }
    else if (encoding == 1 && bits == 16 && align == channels * 2)
    {
        dataSize -= dataSize % align;
        frames = dataSize / align;
        data = c.Alloc<char>(dataSize);
        memcpy(data, samples, dataSize);
        assetFormat = SND_ASSET_FORMAT_PCMS16;
    }
    else if (encoding == 2 && bits == 4 && formatSize >= 22 && align >= 7 * channels)
    {
        const unsigned int framesPerBlock = U16(format + 18);
        const unsigned int coefficientCount = U16(format + 20);
        if (framesPerBlock < 2 || (framesPerBlock - 2) * channels > (align - 7 * channels) * 2
            || !coefficientCount || coefficientCount > 256 || coefficientCount > (formatSize - 22) / 4)
            return nullptr;

        dataSize -= dataSize % align;
        const uint64_t maxFrames = uint64_t(dataSize / align) * framesPerBlock;
        const uint64_t frameCount = factFrames ? std::min<uint64_t>(maxFrames, factFrames) : maxFrames;
        if (!frameCount || frameCount > std::numeric_limits<unsigned int>::max() / (channels * 2))
            return nullptr;
        frames = static_cast<unsigned int>(frameCount);
        constexpr sound::MsAdpcmCoefficient standard[] = {
            {256, 0}, {512, -256}, {0, 0}, {192, 64}, {240, 0}, {460, -208}, {392, -232}
        };
        sound::MsAdpcmCoefficient coefficients[256];
        bool nativeBlocks = align == 262 * channels && framesPerBlock == 512 && coefficientCount == ARRAY_COUNT(standard);
        for (unsigned int i = 0; i < coefficientCount; ++i)
        {
            const auto *pair = format + 22 + 4 * i;
            coefficients[i] = {static_cast<int16_t>(U16(pair)), static_cast<int16_t>(U16(pair + 2))};
            if (nativeBlocks && (coefficients[i].first != standard[i].first || coefficients[i].second != standard[i].second))
                nativeBlocks = false;
        }
        if (nativeBlocks)
        {
            data = c.Alloc<char>(dataSize);
            memcpy(data, samples, dataSize);
            assetFormat = SND_ASSET_FORMAT_MSADPCM;
        }
        else
        {
            // The native asset driver assumes 512-frame blocks. Decode other layouts to PCM at import.
            auto *pcm = c.Alloc<int16_t>(size_t(frames) * channels);
            for (unsigned int frame = 0; frame < frames; frame += framesPerBlock)
            {
                auto *output = pcm + size_t(frame) * channels;
                const size_t count = size_t(std::min(framesPerBlock, frames - frame)) * channels;
                const auto *block = samples + size_t(frame / framesPerBlock) * align;
                if (!sound::DecodeMsAdpcmBlock({block, align}, channels, framesPerBlock, {coefficients, coefficientCount},
                                              [output, count](size_t index, int16_t sample) {
                                                  if (index < count)
                                                      output[index] = sample;
                                              }))
                    return nullptr;
            }
            data = reinterpret_cast<char *>(pcm);
            dataSize = frames * channels * 2;
            assetFormat = SND_ASSET_FORMAT_PCMS16;
        }
    }
    else
    {
        return nullptr;
    }
    if (!frames)
        return nullptr;
    auto *sound = c.Alloc<LoadedSound>();
    sound->name = c.CopyString(name);
    sound->sound.frame_count = frames;
    sound->sound.frame_rate = rate;
    sound->sound.channel_count = channels;
    sound->sound.block_size = assetFormat == SND_ASSET_FORMAT_PCMS16 ? channels * 2 : align;
    sound->sound.format = assetFormat;
    if (xwma)
    {
        sound->sound.wma_average_bytes_per_second = U32(format + 8);
        sound->sound.seek_table_count = packetCount;
        sound->sound.seek_table = seekTable;
    }
    if (xwma && g_xwmaJobs)
    {
        XwmaJob job{sound, {rate, U32(format + 8), static_cast<uint16_t>(channels), static_cast<uint16_t>(align), {}},
                    {reinterpret_cast<const uint8_t *>(data), dataSize}, {seekTable, packetCount}};
        g_xwmaJobs->push_back(std::move(job));
    }
    sound->sound.channel_flags = channels == 1 ? SND_ASSET_CHANNEL_C
        : static_cast<snd_asset_channel>(SND_ASSET_CHANNEL_L | SND_ASSET_CHANNEL_R);
    sound->sound.data = data;
    sound->sound.data_size = dataSize;
    return sound;
}

LoadedSound *ReadSoundFile(Conv &c, std::string path, std::unordered_map<std::string, LoadedSound *> &streams)
{
    std::replace(path.begin(), path.end(), '\\', '/');
    if (I_strnicmp(path.c_str(), "sound/", 6))
        path.insert(0, "sound/");
    const auto [entry, inserted] = streams.try_emplace(path, nullptr);
    if (!inserted)
        return entry->second;
    int handle;
    const int length = FS_FOpenFileRead(path.c_str(), &handle);
    if (length < 0)
        return nullptr;
    std::vector<unsigned char> data(length);
    const int bytesRead = FS_Read(data.data(), length, handle);
    FS_FCloseFile(handle);
    if (bytesRead == length)
        entry->second = ConvertWave(c, path.c_str(), data.data(), data.size());
    return entry->second;
}

LoadedSound *ReadSound(Conv &c, const t4::SoundFile &file, std::unordered_map<std::string, LoadedSound *> &streams)
{
    if (file.type == 1)
    {
        const auto *in = c.Resolve(file.u.loadSnd);
        if (!in || in->sound.data_size < 0)
            return nullptr;
        if (auto *cached = c.Memo<LoadedSound>(file.u.loadSnd.v))
            return static_cast<LoadedSound *>(cached);

        const char *name = c.Str(in->name);
        const auto *bytes = reinterpret_cast<const unsigned char *>(c.Resolve(in->sound.data));
        if (in->sound.data_size > 0 && bytes)
            if (auto *sound = ConvertWave(c, name, bytes, in->sound.data_size))
                return c.Remember(file.u.loadSnd.v, sound);
        // Some zones only carry the name of a loaded WAV. Resolve it through the
        // same map/base archive search used by streamed aliases.
        return name && *name && !Conv::Placeholder(name) ? ReadSoundFile(c, name, streams) : nullptr;
    }
    if (file.type != 2 && file.type != 3)
        return nullptr;
    const auto &source = file.u.streamSnd.filename;
    const char *directory = c.Str(source.dir);
    const char *name = c.Str(source.name);
    if (!name || !*name)
        return nullptr;
    std::string path;
    if (directory && *directory)
        path = std::string(directory) + '/';
    path += name;
    return ReadSoundFile(c, std::move(path), streams);
}

uint16_t Scale(float value, float factor = 1.0f)
{
    return std::isfinite(value) ? static_cast<uint16_t>(std::clamp(value * factor, 0.0f, 65535.0f)) : 0;
}

void ConvertAlias(Conv &c, snd_alias_t &out, const t4::snd_alias_t &in, const char *name, uint32_t id, LoadedSound *sound)
{
    out.name = name;
    out.id = id;
    out.subtitle = c.Str(in.subtitle);
    out.secondaryname = c.NameOf(in.secondaryAliasName);
    if (!out.secondaryname)
        out.secondaryname = c.NameOf(in.chainAliasName);
    out.soundFile = c.Alloc<SoundFile>();
    out.soundFile->type = 1;
    out.soundFile->exists = 1;
    out.soundFile->u.loadSnd = sound;
    // The low bit is looping in both formats. WaW uses bit 6 for spatial sound.
    out.flags = (in.flags & 1u) | ((in.flags & 0x40u) ? 2u : 0u) | 0x4000u;
    out.fluxTime = Scale(in.moveTime);
    out.startDelay = Scale(in.startDelay);
    out.reverbSend = Scale(in.reverbSend, 65535.0f);
    out.centerSend = Scale(in.centerPercentage, 65535.0f);
    out.volMin = Scale(in.volMin, 65535.0f);
    out.volMax = Scale(in.volMax, 65535.0f);
    out.pitchMin = Scale(in.pitchMin, 32767.0f);
    out.pitchMax = Scale(in.pitchMax, 32767.0f);
    out.distMin = Scale(in.distMin);
    out.distMax = Scale(in.distMax);
    out.distReverbMax = std::max(out.distMax, Scale(in.distReverbMax));
    out.envelopMin = Scale(in.envelopMin);
    out.envelopMax = Scale(in.envelopMax);
    out.envelopPercentage = Scale(in.envelopPercentage, 65535.0f);
    out.minPriorityThreshold = static_cast<uint8_t>(Scale(std::min(in.minPriorityThreshold, 1.0f), 255.0f));
    out.maxPriorityThreshold = static_cast<uint8_t>(Scale(std::min(in.maxPriorityThreshold, 1.0f), 255.0f));
    out.minPriority = static_cast<uint8_t>(Scale(std::min(in.minPriority, 128.0f)));
    out.maxPriority = static_cast<uint8_t>(Scale(std::min(in.maxPriority, 128.0f)));
    out.probability = static_cast<uint8_t>(Scale(std::min(in.probability, 1.0f), 255.0f));
    out.entityLimitCount = static_cast<uint8_t>(std::min(in.entityLimitCount, 128u));
    // Fields Black Ops has and World at War lacks must hold their neutral values, not 0. SND_GetPitch and
    // SND_GetVolume scale a positioned sound of the listener's own team (every sound the player makes) by
    // teamPitchMod / 32767 and teamVolMod / 65535: at 0 the player's 3D sounds (weapon foley chained from each
    // shot) played at the minimum frequency ratio, held their voices for minutes and filled all 64 loaded voices,
    // so guns, zombies and music went silent as a round went on.
    out.teamVolMod = UINT16_MAX;
    out.teamPitchMod = INT16_MAX;
    if (const char *watch = getenv("BO1_T4_ALIAS_DUMP"); watch && strstr(name, watch))
        Com_Printf(10, "t4 alias %s: flags in 0x%x out 0x%x vol %u-%u pitch %u-%u team %u/%u dist %u-%u delay %u frames %u rate %u ch %u fmt %d size %d\n",
                   name, in.flags, out.flags, out.volMin, out.volMax, out.pitchMin, out.pitchMax, out.teamVolMod, out.teamPitchMod, out.distMin, out.distMax,
                   out.startDelay, sound->sound.frame_count, sound->sound.frame_rate, sound->sound.channel_count,
                   (int)sound->sound.format, sound->sound.data_size);
}
void AppendAliases(Conv &source, std::vector<snd_alias_list_t> &aliases,
                   std::unordered_map<std::string, LoadedSound *> &streams, std::unordered_set<uint32_t> &ids)
{
    for (const auto *list : source.soundAliases)
    {
        const char *name = source.Str(list->aliasName);
        const auto *entries = source.Resolve(list->head);
        if (!name || !*name || Conv::Placeholder(name) || !entries || list->count <= 0)
            continue;
        const auto id = static_cast<uint32_t>(SND_HashName(name));
        if (ids.contains(id) || (source.dependenciesOnly && SND_BankAliasLookup(id)))
            continue;
        std::vector<snd_alias_t> converted;
        for (int i = 0; i < list->count; ++i)
        {
            const auto *file = source.Resolve(entries[i].soundFile);
            if (file)
                if (auto *sound = ReadSound(source, *file, streams))
                    ConvertAlias(source, converted.emplace_back(), entries[i], name, id, sound);
        }
        if (converted.empty())
            continue;
        ids.insert(id);
        auto *aliasData = source.Alloc<snd_alias_t>(converted.size());
        std::copy(converted.begin(), converted.end(), aliasData);
        aliases.push_back({name, id, aliasData, static_cast<int>(converted.size()), 0});
    }
}
} // namespace

namespace
{
uint64_t Fnv1a(uint64_t hash, const void *data, size_t size)
{
    const auto *bytes = static_cast<const uint8_t *>(data);
    for (size_t i = 0; i < size; ++i)
        hash = (hash ^ bytes[i]) * 0x100000001B3ull;
    return hash;
}

uint64_t JobKey(const XwmaJob &job)
{
    uint64_t hash = 0xCBF29CE484222325ull;
    const uint32_t header[] = {job.format.sampleRate, job.format.averageBytesPerSecond, job.format.channels,
                               job.format.blockAlign, static_cast<uint32_t>(job.packets.size()),
                               static_cast<uint32_t>(job.packetEnds.size())};
    hash = Fnv1a(hash, header, sizeof(header));
    hash = Fnv1a(hash, job.packets.data(), job.packets.size());
    return Fnv1a(hash, job.packetEnds.data(), job.packetEnds.size_bytes());
}

constexpr uint32_t kCacheMagic = 0x31434441; // "ADC1"

std::filesystem::path CachePath(const XwmaJob &job)
{
    if (!fs_homepath || !fs_homepath->current.string || !*fs_homepath->current.string)
        return {};
    char name[32];
    snprintf(name, sizeof(name), "%016llx.adpcm", static_cast<unsigned long long>(JobKey(job)));
    return std::filesystem::path(fs_homepath->current.string) / "t4cache" / "sound" / name;
}

bool ReadCache(XwmaJob &job, const std::filesystem::path &path)
{
    FILE *file = path.empty() ? nullptr : fopen(path.string().c_str(), "rb");
    if (!file)
        return false;
    uint32_t header[3] = {};
    bool ok = fread(header, sizeof(header), 1, file) == 1 && header[0] == kCacheMagic && header[1] && header[2]
        && header[2] % (sound::kMsAdpcmBlockBytesPerChannel * job.format.channels) == 0 && header[2] < (1u << 30);
    if (ok)
    {
        job.adpcm.resize(header[2]);
        ok = fread(job.adpcm.data(), 1, job.adpcm.size(), file) == job.adpcm.size();
        job.frames = header[1];
    }
    fclose(file);
    return ok;
}

void WriteCache(const XwmaJob &job, const std::filesystem::path &path)
{
    if (path.empty())
        return;
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::filesystem::path temporary = path.string() + ".tmp" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()));
    FILE *file = fopen(temporary.string().c_str(), "wb");
    if (!file)
        return;
    const uint32_t header[3] = {kCacheMagic, job.frames, static_cast<uint32_t>(job.adpcm.size())};
    const bool ok = fwrite(header, sizeof(header), 1, file) == 1
        && fwrite(job.adpcm.data(), 1, job.adpcm.size(), file) == job.adpcm.size();
    if (fclose(file) == 0 && ok)
        std::filesystem::rename(temporary, path, ec);
    else
        std::filesystem::remove(temporary, ec);
}

bool Transcode(XwmaJob &job)
{
    const auto pcm = media::DecodeXwmaNow(job.format, job.packets, job.packetEnds);
    const unsigned int channels = job.format.channels;
    if (!pcm || pcm->empty() || pcm->size() % (2u * channels))
        return false;
    const size_t frames = pcm->size() / (2u * channels);
    if (frames > std::numeric_limits<unsigned int>::max() / 2)
        return false;
    std::vector<int16_t> samples(frames * channels);
    memcpy(samples.data(), pcm->data(), samples.size() * sizeof(int16_t));
    const size_t blockBytes = size_t(sound::kMsAdpcmBlockBytesPerChannel) * channels;
    const size_t blocks = (frames + sound::kMsAdpcmFramesPerBlock - 1) / sound::kMsAdpcmFramesPerBlock;
    job.adpcm.assign(blocks * blockBytes, 0);
    for (size_t b = 0; b < blocks; ++b)
    {
        const size_t first = b * sound::kMsAdpcmFramesPerBlock;
        const size_t count = std::min<size_t>(sound::kMsAdpcmFramesPerBlock, frames - first);
        if (!sound::EncodeMsAdpcmBlock({samples.data() + first * channels, count * channels}, channels,
                                       {job.adpcm.data() + b * blockBytes, blockBytes}))
            return false;
    }
    job.frames = static_cast<unsigned int>(frames);
    return true;
}

void TranscodeImportedXwma(Conv &c, std::vector<XwmaJob> &jobs)
{
    if (jobs.empty())
        return;
    const int start = Sys_Milliseconds();
    std::atomic<size_t> next{0};
    std::atomic<unsigned int> cachedCount{0};
    const auto work = [&] {
        for (size_t i; (i = next.fetch_add(1)) < jobs.size();)
        {
            XwmaJob &job = jobs[i];
            const auto path = CachePath(job);
            if (ReadCache(job, path))
            {
                job.cached = true;
                ++cachedCount;
            }
            else if (Transcode(job))
                WriteCache(job, path);
            else
                job.adpcm.clear();
            if (job.adpcm.empty())
            {
                // Undecodable packets (a few map clips the decoder rejects at every bit rate): the runtime decoder
                // fails on them as well. They become silence of the clip's length, so scripts that wait for the
                // sound to end keep their timing and no play starts a doomed decode. Not cached: a better decoder
                // gets another try on the next load.
                const unsigned int channels = job.format.channels;
                const size_t frames = job.packetEnds.back() / (2u * channels);
                const size_t blocks = (frames + sound::kMsAdpcmFramesPerBlock - 1) / sound::kMsAdpcmFramesPerBlock;
                const size_t blockBytes = size_t(sound::kMsAdpcmBlockBytesPerChannel) * channels;
                job.adpcm.assign(blocks * blockBytes, 0);
                for (size_t b = 0; b < blocks; ++b)
                    for (unsigned int ch = 0; ch < channels; ++ch)
                        job.adpcm[b * blockBytes + channels + 2 * ch] = 16; // predictor 0, step 16, samples 0
                job.frames = static_cast<unsigned int>(frames);
                job.silenced = true;
            }
        }
    };
    const unsigned int threads = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
    std::vector<std::thread> pool;
    for (unsigned int t = 1; t < threads && t < jobs.size(); ++t)
        pool.emplace_back(work);
    work();
    for (std::thread &t : pool)
        t.join();

    unsigned int converted = 0, failed = 0, silenced = 0;
    size_t bytes = 0;
    for (XwmaJob &job : jobs)
    {
        if (job.silenced)
        {
            ++silenced;
            Com_PrintWarning(10, "t4: xWMA sound '%s' cannot be decoded (%zu packets, %u Hz); it plays as silence\n",
                             job.sound->name ? job.sound->name : "?", job.packetEnds.size(), job.format.sampleRate);
        }
        if (job.adpcm.empty() || !job.frames)
        {
            ++failed; // stays an imported xWMA clip: the runtime decoder still plays it
            continue;
        }
        char *data = c.Alloc<char>(job.adpcm.size());
        memcpy(data, job.adpcm.data(), job.adpcm.size());
        snd_asset &snd = job.sound->sound;
        snd.format = SND_ASSET_FORMAT_MSADPCM;
        snd.data = data;
        snd.data_size = static_cast<unsigned int>(job.adpcm.size());
        snd.frame_count = job.frames;
        snd.block_size = sound::kMsAdpcmBlockBytesPerChannel * job.format.channels;
        snd.seek_table = nullptr;
        snd.seek_table_count = 0;
        snd.wma_average_bytes_per_second = 0;
        bytes += job.adpcm.size();
        ++converted;
    }
    Com_Printf(10, "t4: %u imported xWMA sounds -> MS ADPCM (%u from cache, %u silent, %u left as xWMA, %zu KB) in %d ms\n",
               converted, cachedCount.load(), silenced, failed, bytes / 1024, Sys_Milliseconds() - start);
}
} // namespace

void FinishSoundBank(Conv &c, const std::vector<std::unique_ptr<Conv>> &dependencies)
{
    std::vector<snd_alias_list_t> aliases;
    std::unordered_map<std::string, LoadedSound *> streams;
    std::unordered_set<uint32_t> ids;
    std::vector<XwmaJob> xwmaJobs;
    g_xwmaJobs = &xwmaJobs;
    AppendAliases(c, aliases, streams, ids);
    const size_t localAliases = aliases.size();
    for (const auto &source : dependencies)
        AppendAliases(*source, aliases, streams, ids);
    g_xwmaJobs = nullptr;
    TranscodeImportedXwma(c, xwmaJobs);

    constexpr uint16_t empty = UINT16_MAX;
    if (aliases.empty() || aliases.size() >= empty)
        return;

    auto *bank = c.Alloc<SndBank>();
    const std::string bankName = std::string("waw/") + c.zoneName;
    bank->name = c.CopyString(bankName.c_str());
    bank->aliasCount = static_cast<unsigned int>(aliases.size());
    bank->alias = c.Alloc<snd_alias_list_t>(aliases.size());
    std::copy(aliases.begin(), aliases.end(), bank->alias);
    bank->aliasIndex = c.Alloc<SndIndexEntry>(aliases.size());
    std::fill_n(bank->aliasIndex, aliases.size(), SndIndexEntry{empty, empty});

    std::vector<uint16_t> collisions;
    for (uint16_t i = 0; i < bank->aliasCount; ++i)
    {
        auto &bucket = bank->aliasIndex[aliases[i].id % bank->aliasCount];
        if (bucket.value == empty)
            bucket.value = i;
        else
            collisions.push_back(i);
    }
    uint16_t freeSlot = 0;
    for (const uint16_t i : collisions)
    {
        while (bank->aliasIndex[freeSlot].value != empty)
            ++freeSlot;
        auto &bucket = bank->aliasIndex[aliases[i].id % bank->aliasCount];
        bank->aliasIndex[freeSlot] = {i, bucket.next};
        bucket.next = freeSlot;
    }
    XAssetHeader header = c.Link(ASSET_TYPE_SOUND, bank, bank->name);
    if (header.sound)
    {
        SND_AddBank(header.sound);
        Com_Printf(10, "t4: loaded %u sound aliases for '%s'\n", bank->aliasCount, c.zoneName);
        if (aliases.size() > localAliases)
            Com_Printf(10, "t4: recovered %zu referenced sound aliases for '%s'\n", aliases.size() - localAliases, c.zoneName);
    }
}
} // namespace t4conv
