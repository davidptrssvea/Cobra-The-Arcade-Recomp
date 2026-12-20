extern "C" unsigned cbrCabinetSwitches();
#include "cobra/meter.hpp"
#include "cobra/dual_audio.hpp"
#include <new>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

namespace tc4probe
{
constexpr uint32_t ataBase = 0x16000000u;
constexpr uint32_t alternateStatus = 0x16160000u;
constexpr uint32_t interruptCause = 0x1241C000u;
constexpr uint32_t acknowledgeInterrupt = 0x13000000u;
constexpr uint16_t ataCause = 0x8000u;
constexpr int arcadeInterrupt = 13;

constexpr uint32_t dev9Base = 0x10000000u;
constexpr uint32_t dev9AtaBase = dev9Base + 0x40u;
inline uint32_t dev9AtaAlias(uint32_t address)
{
    if (address == dev9AtaBase + 0x1cu)
        return alternateStatus;
    if (address >= dev9AtaBase && address <= dev9AtaBase + 14u && (address & 1u) == 0u)
        return ataBase + (address - dev9AtaBase) * 0x8000u;
    return address;
}
inline bool isRegister(uint32_t address)
{
    return address == alternateStatus ||
           (address >= ataBase && address <= ataBase + 0x70000u && (address & 0xFFFFu) == 0);
}

// A read-only ATA task file for the boot probe. The block image remains a CHD.
class AtaDisk
{
    using Open = int (*)(const char*, int, void*, void**);
    using Read = int (*)(void*, uint32_t, void*);
    using Close = void (*)(void*);
    HMODULE library = nullptr;
    void* disk = nullptr;
    Read readHunk = nullptr;
    cobra::DualAudio dualAudio;
    bool japanese=false;
    Close closeDisk = nullptr;
    std::array<uint8_t, 8> registers{};
    std::vector<uint8_t> transfer;
    uint64_t sectors = 0;
    uint32_t hunkBytes = 0;
    size_t cursor = 0;
    uint8_t status = 0x50, error = 0;
    unsigned busyReads = 0;
    uint8_t control = 0;
    bool interruptPending = false;
    enum class Dma { None, Read, Write };
    Dma pendingDma = Dma::None;
    uint64_t writeLba = 0;
    static constexpr size_t sectorBytes = 512u;
    std::unordered_map<uint64_t, std::array<uint8_t, sectorBytes>> writeOverlay;
    std::vector<uint8_t> hunkCache;
    std::vector<uint32_t> cachedHunks;
    uint64_t readRequests = 0;
    uint64_t cacheHits = 0;
    uint64_t cacheMisses = 0;
    const bool trace = std::getenv("TC4_TRACE_ATA") != nullptr;
    const bool perf = std::getenv("PS2X_PERF_LOG") != nullptr;

    static uint64_t bigEndian(const uint8_t* bytes, unsigned count)
    {
        uint64_t value = 0;
        for (unsigned i = 0; i < count; ++i)
            value = (value << 8) | bytes[i];
        return value;
    }

    void logReadStats() const
    {
        std::fprintf(stderr, "[TC4 CHD] reads=%llu cache_hits=%llu cache_misses=%llu\n",
                     static_cast<unsigned long long>(readRequests), static_cast<unsigned long long>(cacheHits),
                     static_cast<unsigned long long>(cacheMisses));
    }

    void fail()
    {
        transfer.clear();
        cursor = 0;
        pendingDma = Dma::None;
        status = 0x51;
        error = 0x04;
    }

    void refresh()
    {
        transfer.clear();
        cursor = 0;
        pendingDma = Dma::None;
        status = 0x50;
        error = 0;
    }

    void identify()
    {
        transfer.assign(512, 0);
        const auto word = [&](size_t i, uint16_t value) {
            transfer[2*i] = static_cast<uint8_t>(value);
            transfer[2*i + 1] = static_cast<uint8_t>(value >> 8);
        };
        word(0, 0x0040);
        word(1, 12500);
        word(3, 13);
        word(6, 56);
        word(49, 0x0200); // LBA access
        word(53, 1);
        word(60, static_cast<uint16_t>(sectors));
        word(61, static_cast<uint16_t>(sectors >> 16));
        status = 0x58;
    }

    std::optional<uint64_t> taskLba() const
    {
        const auto head = registers[6] & 15u;
        uint64_t lba;
        if (registers[6] & 0x40)
            lba = static_cast<uint64_t>(head) << 24 | static_cast<uint64_t>(registers[5]) << 16 |
                  static_cast<uint64_t>(registers[4]) << 8 | registers[3];
        else
        {
            if (registers[3] == 0 || registers[3] > 56 || head >= 13)
                return std::nullopt;
            const auto cyl = static_cast<uint32_t>(registers[5]) << 8 | registers[4];
            lba = (cyl * 13 + head) * 56 + registers[3] - 1;
        }
        const unsigned count = registers[2] ? registers[2] : 256u;
        return lba < sectors && count <= sectors - lba ? std::optional<uint64_t>(lba) : std::nullopt;
    }

    void readSectors(uint8_t command)
    {
        const auto address = taskLba();
        if (!address)
        {
            fail();
            return;
        }
        const uint64_t lba = *address;
        const unsigned count = registers[2] ? registers[2] : 256u;
        transfer.reserve(count * sectorBytes);
        const uint64_t endSector = lba + count;
        const uint64_t sectorsPerHunk = hunkBytes / sectorBytes;
        for (uint64_t sector = lba; sector < endSector;)
        {
            if (const auto overlay = writeOverlay.find(sector); overlay != writeOverlay.end())
            {
                transfer.insert(transfer.end(), overlay->second.begin(), overlay->second.end());
                ++sector;
                continue;
            }
            const auto index = static_cast<uint32_t>(sector / sectorsPerHunk);
            const size_t slot = index % cachedHunks.size();
            auto *block = hunkCache.data() + slot * hunkBytes;
            if (cachedHunks[slot] != index)
            {
                ++cacheMisses;
                cachedHunks[slot] = UINT32_MAX;
                if (auto src=movieBlock(index)){
                    std::copy_n(src,hunkBytes,block);
                    ++movieHits;
                }else if (readHunk(disk, index, block) != 0)
                {
                    fail();
                    return;
                }
                if(japanese)dualAudio.apply(index*32,block);
                cachedHunks[slot] = index;
            }
            else
                ++cacheHits;
            const uint64_t inHunk = sector % sectorsPerHunk;
            const uint64_t available = std::min(endSector - sector, sectorsPerHunk - inHunk);
            const auto *begin = block + inHunk * sectorBytes;
            transfer.insert(transfer.end(), begin, begin + available * sectorBytes);
            // Guest writes are temporary and take precedence over the immutable CHD cache.
            if (!writeOverlay.empty())
            {
                auto *output = transfer.data() + transfer.size() - available * sectorBytes;
                for (uint64_t i = 0; i < available; ++i)
                {
                    const auto overlay = writeOverlay.find(sector + i);
                    if (overlay != writeOverlay.end())
                        std::copy(overlay->second.begin(), overlay->second.end(), output + i * sectorBytes);
                }
            }
            sector += available;
        }
        status = 0x58;
        ++readRequests;
        if (perf && (readRequests & 1023u) == 0u)
            logReadStats();
        if (trace)
            std::fprintf(stderr, "[TC4 CHD] guest ATA command %02x read LBA %llu (%u sectors)\n", command,
                         static_cast<unsigned long long>(lba), count);
    }

public:
    AtaDisk()
    {
        const char* path = std::getenv("TC4_TEST_HDD");
        const char* dll = std::getenv("TC4_TEST_CHDR");
        if (!path || !dll)
            return;
        std::array<uint8_t, 124> header{};
        std::FILE* file = std::fopen(path, "rb");
        if (!file)
            return;
        const bool valid = std::fread(header.data(), 1, header.size(), file) == header.size() &&
                           bigEndian(header.data(), 8) == 0x4D436F6D70724844ull &&
                           bigEndian(header.data() + 12, 4) == 5 && bigEndian(header.data() + 60, 4) == 512;
        std::fclose(file);
        if (!valid)
            return;
        sectors = bigEndian(header.data() + 32, 8) / 512;
        hunkBytes = static_cast<uint32_t>(bigEndian(header.data() + 56, 4));
        if (!sectors || !hunkBytes || hunkBytes % sectorBytes != 0 || hunkBytes > 1024u * 1024u ||
            (sectors - 1) / (hunkBytes / sectorBytes) >= UINT32_MAX)
            return;
        library = LoadLibraryA(dll);
        if (!library)
            return;
        const auto open = reinterpret_cast<Open>(GetProcAddress(library, "chd_open"));
        readHunk = reinterpret_cast<Read>(GetProcAddress(library, "chd_read"));
        closeDisk = reinterpret_cast<Close>(GetProcAddress(library, "chd_close"));
        if (!open || !readHunk || !closeDisk || open(path, 1, nullptr, &disk) != 0)
            return;
        const char* voice=std::getenv("CBR_JAPANESE");
        if(voice && !std::strcmp(voice,"1") && sectors==78242976 && hunkBytes==65536)
            japanese=dualAudio.init(disk,readHunk,std::getenv("CBR_AUDIO_TRACE")!=nullptr);
        constexpr size_t cacheCapacity = 8u * 1024u * 1024u;
        cachedHunks.resize(cacheCapacity / hunkBytes, UINT32_MAX);
        hunkCache.resize(cachedHunks.size() * hunkBytes);
        std::fprintf(stderr, "[TC4 CHD] attached read-only ATA image, %llu sectors\n",
                     static_cast<unsigned long long>(sectors));
    }
// Read-only CBR2 film cache. These are hunk ranges of the EF directory
// and FULLSCR/90010100.SFD, including the boundary hunks. The indexed
// content always comes from the attached disk, never from another dump.
// Sector overlays are still resolved first in AtaDisk::read.
struct MovieRange {
    uint32_t first,limit;
    std::vector<uint8_t> data;
    const uint8_t* get(uint32_t index) const noexcept {
        if(data.empty() || index<first || index>=limit)return nullptr;
        return data.data()+size_t(index-first)*65536;
    }
};
MovieRange movies[2]{{41930,42556,{}},{65551,65909,{}}};
uint64_t movieHits=0;
const uint8_t* movieBlock(uint32_t index) const noexcept {
    for(const auto& part:movies)if(auto p=part.get(index))return p;
    return nullptr;
}
void warmMovies(){
    if(!disk || sectors!=78242976 || hunkBytes!=65536 || std::getenv("CBR_PAIR_SIDE"))return;
    MEMORYSTATUSEX stats{}; stats.dwLength=sizeof(stats);
    if(!GlobalMemoryStatusEx(&stats) || stats.ullAvailPhys<768ull*1024*1024)return;
    const auto started=GetTickCount64();
    size_t bytes=0;
    for(auto& part:movies){
        try {
            std::vector<uint8_t> buf(size_t(part.limit-part.first)*hunkBytes);
            for(auto i=part.first;i<part.limit;++i){
                if(readHunk(disk,i,buf.data()+size_t(i-part.first)*hunkBytes)!=0)return;
            }
            bytes+=buf.size();
            part.data.swap(buf);
        }catch(const std::bad_alloc&){break;}
    }
    if(perf)std::fprintf(stderr,"[CBR films] cached=%zu warm_ms=%llu\n",bytes,GetTickCount64()-started);
}

    ~AtaDisk()
    {
        if(perf)std::fprintf(stderr,"[CBR films] hits=%llu\n",movieHits);
        if (disk && (perf || trace))
            logReadStats();
        if (disk && closeDisk)
            closeDisk(disk);
        if (library)
            FreeLibrary(library);
    }

    bool attached() const { return disk != nullptr; }
    bool pendingInterrupt() const { return interruptPending; }
    void acknowledge() { interruptPending = false; }
    bool canDma(bool write) const { return pendingDma == (write ? Dma::Write : Dma::Read); }
    bool transferDma(std::span<uint8_t> bytes, bool write)
    {
        if (!canDma(write) || bytes.empty() || bytes.size() > transfer.size() - cursor)
            return false;
        if (write)
            std::copy(bytes.begin(), bytes.end(), transfer.begin() + cursor);
        else
            std::copy_n(transfer.data() + cursor, bytes.size(), bytes.data());
        cursor += bytes.size();
        if (cursor != transfer.size())
            return true;
        if (write)
        {
            for (size_t offset = 0; offset < transfer.size(); offset += sectorBytes)
            {
                auto &sector = writeOverlay[writeLba + offset / sectorBytes];
                std::copy_n(transfer.data() + offset, sectorBytes, sector.data());
            }
            std::fprintf(stderr, "[TC4 ATA] temporary write LBA %llu (%zu sectors)\n",
                         static_cast<unsigned long long>(writeLba), transfer.size() / sectorBytes);
        }
        pendingDma = Dma::None;
        status = 0x50;
        interruptPending = (control & 2u) == 0u;
        return true;
    }
    uint16_t read(uint32_t address)
    {
        address = dev9AtaAlias(address);
        if (!disk)
            return 0;
        const bool secondarySelected = (registers[6] & 0x10) != 0;
        if (address == alternateStatus || address == ataBase + 0x70000u)
        {
            if (secondarySelected)
                return 0;
            if (busyReads)
            {
                --busyReads;
                return 0x80;
            }
            return status;
        }
        const unsigned reg = (address - ataBase) >> 16;
        if (reg == 1)
            return error;
        if (reg != 0)
            return registers[reg];
        // Task-file latches can be probed even if the selected device is absent.
        if (secondarySelected || cursor + 1 >= transfer.size())
            return 0;
        const auto word = uint16_t(transfer[cursor]) | uint16_t(uint16_t(transfer[cursor + 1]) << 8);
        cursor += 2;
        if (cursor == transfer.size())
            status = 0x50;
        return word;
    }
    bool write(uint32_t address, uint16_t value)
    {
        const bool dev9 = dev9AtaAlias(address) != address;
        address = dev9AtaAlias(address);
        if (!disk)
            return false;
        if (address == alternateStatus)
        {
            control = static_cast<uint8_t>(value);
            if (value & 4)
            {
                refresh();
                busyReads = 2;
                acknowledge();
                registers[2] = 1;
                registers[3] = 1;
                registers[4] = 0;
                registers[5] = 0;
            }
            return false;
        }
        const unsigned reg = (address - ataBase) >> 16;
        if (reg == 0)
            return false;
        registers[reg] = static_cast<uint8_t>(value);
        if (reg != 7 || (registers[6] & 0x10))
            return false;
        refresh();
        if (trace)
            std::fprintf(stderr, "[TC4 ATA] guest command %02x via %s\n", registers[7], dev9 ? "DEV9" : "ACATA");
        switch (registers[7])
        {
        case 0x00: busyReads = 1; return false;
        case 0x20: case 0x21: readSectors(registers[7]); break;
        case 0xC8: case 0xC9:
            readSectors(registers[7]);
            if (!transfer.empty())
            {
                pendingDma = Dma::Read;
                status = 0x80;
                return false;
            }
            break;
        case 0xCA: case 0xCB:
            if (const auto address = taskLba(); address && writeOverlay.size() < 131072u)
            {
                writeLba = *address;
                const unsigned count = registers[2] ? registers[2] : 256u;
                transfer.resize(count * sectorBytes);
                pendingDma = Dma::Write;
                status = 0x80;
                return false;
            }
            fail();
            break;
        case 0xEC: identify(); break;
        case 0x91: case 0xE7: case 0xEA: case 0xEF: break;
        default: fail(); break;
        }
        if (dev9 || (control & 2u))
            return false;
        interruptPending = true;
        return true;
    }
};

inline AtaDisk& ata()
{
    static AtaDisk disk;
    return disk;
}
}

extern "C" void cbrWarmFilms(){tc4probe::ata().warmMovies();}

#include "iop_memory.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <numeric>

#ifdef _WIN32
#include "ps2x/iop/vpn3_cabinet_state.h"
#include <share.h>
#else
#include <sys/file.h>
#endif

namespace ps2x::iop::detail
{
    namespace
    {
        constexpr uint32_t kDmaSpu0Chcr = 0x1F8010C8u;
        constexpr uint32_t kDmaSpu1Chcr = 0x1F801508u;
        constexpr uint32_t kDmaStart = 1u << 24u;
        constexpr int kDmaSpu0Irq = 0x24;
        constexpr int kDmaSpu1Irq = 0x28;
        constexpr uint32_t kDmaArcadeChcr = 0x1F801518u;
        constexpr uint32_t kDmaArcadeTarget = 0x1F801410u;
        constexpr int kDmaArcadeIrq = 0x29;
        constexpr uint32_t kDmaSio2InChcr = 0x1F801548u;
        constexpr uint32_t kDmaSio2OutChcr = 0x1F801558u;
        constexpr int kDmaSio2InIrq = 0x2C;
        constexpr int kDmaSio2OutIrq = 0x2D;
        constexpr uint64_t kSio2TransferCycles = 64u;
        constexpr uint32_t kFpgaProgramBegin = 0x12416008u;
        constexpr uint32_t kFpgaProgramFinish = 0x12416012u;
        constexpr uint32_t kFpgaClockHigh = 0x12416016u;
        constexpr uint32_t kFpgaStatus = 0x1241C000u;
        constexpr uint16_t kFpgaHandshake = 0x3000u;
        constexpr uint32_t kArcadeSramBase = 0x12500000u;
        constexpr uint32_t kVpn3UserBankSize = 0x1C0u;
        constexpr uint32_t kVpn3ScoreTableOffset = 0x12Cu;
        constexpr uint32_t kVpn3ScoreTableSize = 10u * 12u;
        constexpr uint32_t kArcadeRamBase = 0x14000000u;
        constexpr uint32_t kArcadeRamRegisterBankSize = 0x200000u;
        constexpr uint32_t kArcadeRamRegisterSize = 4u * kArcadeRamRegisterBankSize;
        constexpr uint32_t kArcadeRamBankBytes = 0x2000000u;
        constexpr uint32_t kJvsMailboxRead = 0x12404000u;
        constexpr uint32_t kJvsMailboxWrite = 0x12404600u;
        constexpr uint32_t kJvsStart = 0x12416002u;
        constexpr uint32_t kJvsStop = 0x12416000u;
        constexpr uint16_t kJvsFirmwareVersion = 0x0214u;

        uint32_t alignUp(uint32_t value, uint32_t alignment)
        {
            return (value + alignment - 1u) & ~(alignment - 1u);
        }
    }

    IopMemory::IopMemory()
        : m_ram(RamSize), m_owned(RamSize), m_scratch(ScratchSize), m_spu2(m_ram)
    {
        reset();
    }

    void IopMemory::reset()
    {
        m_system246 = false;
        m_fpgaStatus = 0u;
        m_fpgaProgrammed = false;
        m_fpgaClockEdges = 0u;
        m_arcadeSram.fill(0u);
        m_arcadeSramDirty = false;
        m_arcadeSramPath.clear();
        m_arcadeSramLock.reset();
        m_arcadeRam = {};
        m_jvsRunning = false;
        m_jvsSequence = 0u;
        m_jvsNode = 0u;
        m_jvsAuxPacket = 0u;
        m_jvsCommandPacket = 0u;
        m_jvsCoinRegister = 0u;
        for (auto &controls : m_arcadeControls)
            controls.store(0xFFFFFFFFu, std::memory_order_relaxed);
        m_pendingArcadeCoins.store(0u, std::memory_order_relaxed);
        m_jvsRequest.fill(0u);
        m_jvsReply.fill(0u);
        std::fill(m_ram.begin(), m_ram.end(), uint8_t{0});
        std::fill(m_owned.begin(), m_owned.end(), uint8_t{0});
        std::fill(m_scratch.begin(), m_scratch.end(), uint8_t{0});
        m_hardware.clear();
        m_allocations.clear();
        m_interruptStatus = 0;
        m_interruptMask = 0;
        m_interruptControl = 1;
        m_dmaStarts.clear();
        m_sio2.reset();
        m_spu2.reset();
    }

    uint32_t IopMemory::physicalAddress(uint32_t address) noexcept
    {
        return address & 0x1FFFFFFFu;
    }

    bool IopMemory::loadArcadeSram(std::span<const uint8_t> image)
    {
        if (image.size() != m_arcadeSram.size())
            return false;
        std::copy(image.begin(), image.end(), m_arcadeSram.begin());
        return true;
    }

    void IopMemory::mountArcadeSramSave()
    {
        if (!m_arcadeSramPath.empty())
            return;
#ifdef _WIN32
        const auto *configuredPath = ::_wgetenv(L"VPN3_ARCADE_SRAM");
#else
        const auto *configuredPath = std::getenv("VPN3_ARCADE_SRAM");
#endif
        if (!configuredPath || !*configuredPath)
            return;

        m_arcadeSramPath = configuredPath;
        auto lockPath = m_arcadeSramPath;
        lockPath += ".lock";
#ifdef _WIN32
        m_arcadeSramLock.reset(::_wfsopen(lockPath.c_str(), L"a+b", _SH_DENYRW));
#else
        m_arcadeSramLock.reset(std::fopen(lockPath.c_str(), "a+b"));
        if (m_arcadeSramLock && flock(fileno(m_arcadeSramLock.get()), LOCK_EX | LOCK_NB) != 0)
            m_arcadeSramLock.reset();
#endif
        if (!m_arcadeSramLock)
            std::fprintf(stderr, "[VPN3 SRAM] Saving is unavailable for this instance\n");

        std::ifstream input(m_arcadeSramPath, std::ios::binary);
        if (!input)
            return;

        std::array<uint8_t, ArcadeSramSize> image;
        if (input.read(reinterpret_cast<char *>(image.data()), image.size()) &&
            input.peek() == std::char_traits<char>::eof())
        {
            loadArcadeSram(image);
            std::fprintf(stderr, "[VPN3 SRAM] Restored arcade save from disk\n");
        }
        else
            std::fprintf(stderr, "[VPN3 SRAM] Ignored an invalid arcade save file\n");
    }

    bool IopMemory::flushArcadeSram()
    {
        if (!m_arcadeSramDirty || !m_arcadeSramLock)
            return true;

        // The lock covers the full session so another process cannot overwrite a
        // newer ranking with an older copy of the cabinet's two backup banks.
        auto temporary = m_arcadeSramPath;
        temporary += ".tmp";
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        output.write(reinterpret_cast<const char *>(m_arcadeSram.data()), m_arcadeSram.size());
        output.close();
        std::error_code error;
        if (output)
            std::filesystem::rename(temporary, m_arcadeSramPath, error);
        if (!output || error)
        {
            std::filesystem::remove(temporary, error);
            return false;
        }
        m_arcadeSramDirty = false;
        std::fprintf(stderr, "[VPN3 SRAM] Saved arcade data to disk\n");
        return true;
    }

    bool IopMemory::readArcadeRam(uint32_t address, std::span<uint8_t> data) const
    {
        if (!m_system246 || address >= kArcadeRamBankBytes * m_arcadeRam.size() ||
            data.size() > kArcadeRamBankBytes - address % kArcadeRamBankBytes)
            return false;
        const auto &bytes = m_arcadeRam[address / kArcadeRamBankBytes].bytes;
        const uint32_t offset = address % kArcadeRamBankBytes;
        const size_t available = offset < bytes.size() ? std::min(data.size(), bytes.size() - offset) : 0u;
        if (available != 0u)
            std::copy_n(bytes.begin() + offset, available, data.begin());
        std::fill(data.begin() + available, data.end(), 0u);
        return true;
    }

    bool IopMemory::writeArcadeRam(uint32_t address, std::span<const uint8_t> data)
    {
        if (!m_system246 || address >= kArcadeRamBankBytes * m_arcadeRam.size() ||
            data.size() > kArcadeRamBankBytes - address % kArcadeRamBankBytes)
            return false;
        auto &bytes = m_arcadeRam[address / kArcadeRamBankBytes].bytes;
        const uint32_t offset = address % kArcadeRamBankBytes;
        if (bytes.size() < offset + data.size())
            bytes.resize(offset + data.size());
        std::copy(data.begin(), data.end(), bytes.begin() + offset);
        return true;
    }

    void IopMemory::setArcadeControls(const ArcadeGuns &guns, uint32_t insertedCoins) noexcept
    {
        for (size_t seat = 0; seat < guns.size(); ++seat)
        {
            const auto &gun = guns[seat];
            const auto packed = (static_cast<uint64_t>(gun.buttons) << 32u) | (static_cast<uint32_t>(gun.x) << 16u) | gun.y;
            m_arcadeControls[seat].store(packed, std::memory_order_release);
        }
        if (insertedCoins != 0u)
            m_pendingArcadeCoins.fetch_add(insertedCoins, std::memory_order_relaxed);
    }

    void IopMemory::handleJvsMailbox()
    {
        const auto requestWord = [&](size_t offset)
        {
            return static_cast<uint16_t>(m_jvsRequest[offset] | (m_jvsRequest[offset + 1u] << 8u));
        };
        const auto replyWord = [&](size_t offset, uint16_t value)
        {
            m_jvsReply[offset] = static_cast<uint8_t>(value);
            m_jvsReply[offset + 1u] = static_cast<uint8_t>(value >> 8u);
        };
        const uint16_t command = requestWord(0u);
        static const bool trace = std::getenv("TC4_TRACE_JVS") != nullptr;
        static uint32_t previousControl = 0xffffffffu;
        static unsigned traceCount = 0;
        const uint32_t control = (static_cast<uint32_t>(command) << 16u) | requestWord(0x10u);
        if (trace && control != previousControl && traceCount++ < 60u)
        {
            previousControl = control;
            std::fprintf(stderr, "[TC4 JVS board] command=%04x control=%04x packet=%04x value=%04x\n",
                         command, requestWord(0x10u), requestWord(0x18u), requestWord(0x1au));
        }
        replyWord(0u, command);
        if (command != 0x3E6Fu)
            return;

        replyWord(2u, kJvsFirmwareVersion);
        replyWord(0x28u, requestWord(0x10u));
        replyWord(0x2Au, 0x5210u);
        replyWord(0x2Cu, 0x5210u);
        replyWord(0x2Eu, 0x5210u);
        m_jvsReply[0x30u] = 0x70u; // Cabinet default DIP switch settings.
        replyWord(0x42u, requestWord(0x1Au));
        m_jvsReply[0x57u] = ++m_jvsSequence;

        const uint16_t packet = requestWord(0x18u);
        if (packet == 0u)
            return;

        constexpr uint8_t sync = 0xE0u;
        constexpr size_t commandSlot = 0x22u;
        constexpr size_t pollSlot = 0x122u;
        const auto request = std::span<const uint8_t>(m_jvsRequest);
        const auto reply = std::span<uint8_t>(m_jvsReply);
        if (request[pollSlot] == sync)
        {
            handleJvsPacket(request.subspan(pollSlot, 0x100u), reply.subspan(0x15Au, 0x100u));
            if (request[commandSlot] == sync && request[commandSlot + 1u] != 0u && packet != m_jvsAuxPacket)
            {
                handleJvsPacket(request.subspan(commandSlot, 0x100u), reply.subspan(0x5Au, 0x100u));
                m_jvsAuxPacket = packet;
            }
        }
        else if (packet != m_jvsCommandPacket)
        {
            handleJvsPacket(request.subspan(commandSlot, 0x100u), reply.subspan(0x5Au, 0x100u));
            m_jvsCommandPacket = packet;
        }
        replyWord(0x40u, packet);
    }

    void IopMemory::handleJvsPacket(std::span<const uint8_t> request, std::span<uint8_t> reply)
    {
        constexpr uint8_t sync = 0xE0u;
        constexpr uint8_t success = 1u;
        constexpr uint8_t broadcast = 0xFFu;
        constexpr char boardName[] = "namco ltd.;RAYS PCB;";
        constexpr uint8_t features[] = {
            0x02u, 2u, 0u, 0u,     // Two coin slots.
            0x01u, 2u, 16u, 0u,    // Sixteen switches per player.
            0x06u, 16u, 16u, 2u,   // Two 16-bit gun positions.
            0x12u, 16u, 0u, 0u,    // Cabinet outputs.
            0x03u, 2u, 16u, 0u,    // Two analog inputs.
            0u,
        };
        std::fill(reply.begin(), reply.end(), 0u);
        const size_t length = request[2];
        if (request[0] != sync || length < 2u || length + 3u > request.size())
            return;

        const uint8_t destination = request[1];
        if (destination != broadcast && (m_jvsNode == 0u || destination != m_jvsNode))
            return;

        static const bool trace = std::getenv("VPN3_TRACE_SYNC") != nullptr;
        static unsigned traceCount = 0u;
        static uint16_t lastTrace = 0u;
        const uint16_t traceKey = static_cast<uint16_t>((destination << 8u) | request[3]);
        if (trace && traceKey != lastTrace && traceCount < 60u)
        {
            std::fprintf(stderr, "[VPN3 JVS] node=%u dest=%u command=0x%02x length=%zu\n",
                         m_jvsNode, destination, request[3], length);
            lastTrace = traceKey;
            ++traceCount;
        }

        uint8_t status = success;
        size_t used = 4u;
        size_t current = 3u;
        const size_t end = length + 2u;
        const uint64_t first = m_arcadeControls[0].load(std::memory_order_acquire);
        const uint64_t second = m_arcadeControls[1].load(std::memory_order_acquire);
        static const bool tc4Cabinet = std::getenv("TC4_SUPER_SYSTEM256") != nullptr;
        const auto secondButtons = static_cast<uint16_t>(second >> 32u);
        // The Vampire Night cabinet wires both start buttons and triggers into the first
        // switch word. Channel 2 still has its own screen-position packet.
        const uint64_t secondStart = (secondButtons & 0x8000u) ? 0x1000u : 0u;
        const uint64_t secondTrigger = (secondButtons & 0x0001u) ? 0x2000u : 0u;
        const uint64_t sharedSwitches = tc4Cabinet ? 0u : (secondStart | secondTrigger) << 32u;
        const unsigned panel=tc4Cabinet?cbrCabinetSwitches():0u;
        const std::array<uint64_t, 2> controls{first | sharedSwitches | (uint64_t(panel&0xffffu)<<32), second};
        const auto take = [&]() -> uint8_t
        {
            if (current >= end)
            {
                status = 2u;
                return 0u;
            }
            return request[current++];
        };
        const auto repeat = [&](uint8_t value, size_t count)
        {
            if (count > reply.size() - used - 1u)
            {
                status = 4u;
                return;
            }
            std::fill_n(reply.begin() + used, count, value);
            used += count;
        };
        const auto byte = [&](uint8_t value) { repeat(value, 1u); };
        const auto bigWord = [&](uint16_t value)
        {
            byte(static_cast<uint8_t>(value >> 8u));
            byte(static_cast<uint8_t>(value));
        };
        while (current < end && status == success)
        {
            const uint8_t command = take();
            switch (command)
            {
            case 0xF0u: // Broadcast reset.
                if (take() == 0xD9u)
                {
                    m_jvsNode = 0u;
#ifdef _WIN32
                    vpn3::cabinetJvsOutputs.store(0, std::memory_order_relaxed);
#endif
                }
                break;
            case 0xF1u: // Assign the single cabinet board a node address.
            {
                const uint8_t node = take();
                if (m_jvsNode != 0u && m_jvsNode != node)
                    return;
                m_jvsNode = node;
                byte(success);
                break;
            }
            case 0x10u:
                byte(success);
                for (const char character : boardName)
                    byte(static_cast<uint8_t>(character));
                break;
            case 0x11u: byte(success); byte(0x13u); break; // Command format.
            case 0x12u: byte(success); byte(0x30u); break; // JVS revision.
            case 0x13u: byte(success); byte(0x10u); break; // Communication version.
            case 0x14u:
                byte(success);
                for (const uint8_t feature : features)
                    byte(feature);
                break;
            case 0x15u: // Mainboard identification, terminated by zero.
                while (take() != 0u) {}
                byte(success);
                break;
            case 0x20u: // System switches followed by each player's switch bytes.
            {
                const size_t players = take();
                const size_t switchBytes = take();
                byte(success);
                byte(static_cast<uint8_t>(panel>>16));
                const size_t firstPlayer = used;
                if(status==success && players && switchBytes)
                    cbr_meter::get().read((first & (8ull<<32))!=0);
                repeat(0u, players * switchBytes);
                if (status == success && players != 0u && switchBytes != 0u)
                {
                    for (size_t seat = 0; seat < std::min(players, controls.size()); ++seat)
                    {
                        const size_t offset = firstPlayer + seat * switchBytes;
                        reply[offset] = static_cast<uint8_t>(controls[seat] >> 32u);
                        if (switchBytes >= 2u)
                            reply[offset + 1u] = static_cast<uint8_t>(controls[seat] >> 40u);
                    }
                }
                break;
            }
            case 0x21u: // Coin input.
            {
                const size_t slots = take();
                const uint32_t inserted = m_pendingArcadeCoins.exchange(0u, std::memory_order_relaxed);
                m_jvsCoinRegister = static_cast<uint16_t>((m_jvsCoinRegister + inserted) & 0x3FFFu);
                if (tc4Cabinet && inserted != 0u && std::getenv("TC4_TEST_COIN_TICK"))
                    std::fprintf(stderr, "[TC4 QA] cabinet read %u coin(s), counter=%u\n",
                                 inserted, static_cast<unsigned>(m_jvsCoinRegister));
                byte(success);
                if (slots != 0u)
                {
                    bigWord(m_jvsCoinRegister);
                    repeat(0u, 2u * (slots - 1u));
                }
                break;
            }
            case 0x22u: // Analog input.
            {
                const size_t channels = take();
                byte(success);
                const size_t analog = used;
                repeat(0u, 2u * channels);
                if (tc4Cabinet && status == success)
                {
                    if (channels >= 1u)
                    {
                        reply[analog] = static_cast<uint8_t>(first >> 24u);
                        reply[analog + 1u] = static_cast<uint8_t>(first >> 16u);
                    }
                    if (channels >= 2u)
                    {
                        reply[analog + 2u] = static_cast<uint8_t>(first >> 8u);
                        reply[analog + 3u] = static_cast<uint8_t>(first);
                    }
                }
                break;
            }
            case 0x25u: // Screen position, one indexed camera at a time.
            {
                const size_t camera = take();
                const uint64_t gun = camera >= 1u && camera <= controls.size() ? controls[camera - 1u] : 0xFFFFFFFFu;
                byte(success);
                bigWord(static_cast<uint16_t>(gun >> 16u));
                bigWord(static_cast<uint16_t>(gun));
                break;
            }
            case 0x30u: // Coin decrement.
            case 0x35u: // Coin increment.
            {
                const uint8_t slot = take();
                const uint32_t high = take();
                const uint32_t amount = (high << 8u) | take();
                if (status == success && slot == 1u)
                {
                    m_jvsCoinRegister = command == 0x30u
                        ? static_cast<uint16_t>(m_jvsCoinRegister - std::min(amount, static_cast<uint32_t>(m_jvsCoinRegister)))
                        : static_cast<uint16_t>((m_jvsCoinRegister + amount) & 0x3FFFu);
                }
                byte(success);
                break;
            }
            case 0x32u: // Cabinet output data.
            {
                const size_t bytes = take();
#ifdef _WIN32
                const size_t outputStart = current;
#endif
                for (size_t i = 0; i < bytes && status == success; ++i)
                    take();
#ifdef _WIN32
                if (bytes != 0 && status == success)
                    vpn3::cabinetJvsOutputs.store(request[outputStart], std::memory_order_relaxed);
#endif
                byte(success);
                break;
            }
            case 0x70u: // Namco camera adjust control.
            {
                const uint8_t subcommand = take();
                current = end;
                for (const uint8_t response : {success, uint8_t{0xFF}, uint8_t{4}, subcommand,
                                               uint8_t{0}, success, uint8_t{0}})
                    byte(response);
                break;
            }
            default:
                status = 2u;
                break;
            }
        }
        reply[0] = sync;
        reply[2] = static_cast<uint8_t>(used - 2u);
        reply[3] = status;
        reply[used] = static_cast<uint8_t>(std::accumulate(reply.begin() + 1u, reply.begin() + used, 0u));
    }

    uint8_t IopMemory::read8Slow(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        
        if (phys == tc4probe::dev9Base + 0x02u)
            return 0x11u;
        if (phys == tc4probe::dev9Base + 0x04u)
            return tc4probe::ata().attached() ? 0x22u : 0x20u;
        if (phys == tc4probe::dev9Base + 0x0eu)
            return tc4probe::ata().attached() ? 0x02u : 0;
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys))) { return tc4probe::ata().read(phys); }
        if (m_system246 && phys - kJvsMailboxRead < m_jvsReply.size() * 2u)
            return (phys & 1u) == 0 ? m_jvsReply[(phys - kJvsMailboxRead) / 2u] : 0u;
        if (m_system246 && phys - kArcadeSramBase < ArcadeSramSize * 2u)
            return m_arcadeSram[(phys - kArcadeSramBase) / 2u];
        if (m_system246 && phys - kArcadeRamBase < kArcadeRamRegisterSize)
            return (phys & 1u) == 0 ? static_cast<uint8_t>(read16Slow(phys)) : 0u;
        if (phys < RamSize)
            return m_ram[phys];
        if (phys >= ScratchBase && phys < ScratchBase + ScratchSize)
            return m_scratch[phys - ScratchBase];
        if (phys == IopSio2::kDataOut)
            return m_sio2.readData();
        if (IopSpu2::contains(phys))
            return static_cast<uint8_t>(m_spu2.read16(phys & ~1u) >> ((phys & 1u) * 8u));
        const uint32_t value = readHardware32(phys & ~3u);
        return static_cast<uint8_t>(value >> ((phys & 3u) * 8u));
    }

    uint16_t IopMemory::read16Slow(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        
        if (phys == tc4probe::dev9Base + 0x02u)
            return 0x11u;
        if (phys == tc4probe::dev9Base + 0x04u)
            return tc4probe::ata().attached() ? 0x22u : 0x20u;
        if (phys == tc4probe::dev9Base + 0x0eu)
            return tc4probe::ata().attached() ? 0x02u : 0;
        if (phys == tc4probe::interruptCause && tc4probe::ata().pendingInterrupt())
            return (m_system246 ? m_fpgaStatus : 0u) | tc4probe::ataCause;
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys))) { return tc4probe::ata().read(phys); }
        if (m_system246 && phys - kArcadeSramBase < ArcadeSramSize * 2u)
            return m_arcadeSram[(phys - kArcadeSramBase) / 2u];
        if (m_system246 && phys - kArcadeRamBase < kArcadeRamRegisterSize)
            return (phys & (kArcadeRamRegisterBankSize - 1u)) < 0x20u ? 0x50u : 0u;
        if (phys + 1u < RamSize)
        {
            uint16_t value;
            std::memcpy(&value, m_ram.data() + phys, sizeof(value));
            return value;
        }
        if ((phys & 1u) == 0u && IopSpu2::contains(phys))
            return m_spu2.read16(phys);
        return static_cast<uint16_t>(read8(address) | (static_cast<uint16_t>(read8(address + 1u)) << 8u));
    }

    uint32_t IopMemory::read32Slow(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        
        if (phys == tc4probe::dev9Base + 0x02u)
            return 0x11u;
        if (phys == tc4probe::dev9Base + 0x04u)
            return tc4probe::ata().attached() ? 0x22u : 0x20u;
        if (phys == tc4probe::dev9Base + 0x0eu)
            return tc4probe::ata().attached() ? 0x02u : 0;
        if (phys == tc4probe::interruptCause && tc4probe::ata().pendingInterrupt())
            return (m_system246 ? m_fpgaStatus : 0u) | tc4probe::ataCause;
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys))) { return tc4probe::ata().read(phys); }
        if ((phys & 3u) == 0u && phys + 3u < RamSize)
        {
            uint32_t value;
            std::memcpy(&value, m_ram.data() + phys, sizeof(value));
            return value;
        }
        if ((phys & 3u) == 0u && phys >= ScratchBase && phys + 3u < ScratchBase + ScratchSize)
        {
            uint32_t value;
            std::memcpy(&value, m_scratch.data() + (phys - ScratchBase), sizeof(value));
            return value;
        }
        if ((phys & 3u) == 0u && IopSpu2::contains(phys))
            return m_spu2.read16(phys) | (static_cast<uint32_t>(m_spu2.read16(phys + 2u)) << 16u);
        if ((phys & 3u) == 0u && isHardwareAddress(phys))
            return readHardware32(phys);

        return static_cast<uint32_t>(read8(address)) |
               (static_cast<uint32_t>(read8(address + 1u)) << 8u) |
               (static_cast<uint32_t>(read8(address + 2u)) << 16u) |
               (static_cast<uint32_t>(read8(address + 3u)) << 24u);
    }

    void IopMemory::write8Slow(uint32_t address, uint8_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys == tc4probe::acknowledgeInterrupt && tc4probe::ata().attached())
        {
            tc4probe::ata().acknowledge();
            return;
        }
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys)))
        {
            if (tc4probe::ata().write(phys, static_cast<uint16_t>(value)))
                queueInterrupt(tc4probe::arcadeInterrupt, 64u);
            if ((readHardware32(kDmaArcadeChcr) & kDmaStart) != 0u)
                runArcadeRamDma(readHardware32(kDmaArcadeChcr));
            return;
        }
        if (phys < RamSize)
        {
            m_ram[phys] = value;
            markOwned(phys, sizeof(value));
            return;
        }
        if (phys >= ScratchBase && phys < ScratchBase + ScratchSize)
        {
            m_scratch[phys - ScratchBase] = value;
            return;
        }
        if (phys == IopSio2::kDataIn)
        {
            m_sio2.writeData(value);
            return;
        }
        if (IopSpu2::contains(phys))
        {
            const uint32_t shift = (phys & 1u) * 8u;
            const uint16_t current = m_spu2.read16(phys & ~1u);
            m_spu2.write16(phys & ~1u, static_cast<uint16_t>((current & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift)));
            return;
        }
        const uint32_t aligned = phys & ~3u;
        uint32_t current = readHardware32(aligned);
        const uint32_t shift = (phys & 3u) * 8u;
        current = (current & ~(0xFFu << shift)) | (static_cast<uint32_t>(value) << shift);
        writeHardware32(aligned, current);
    }

    void IopMemory::write16Slow(uint32_t address, uint16_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys == tc4probe::acknowledgeInterrupt && tc4probe::ata().attached())
        {
            tc4probe::ata().acknowledge();
            return;
        }
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys)))
        {
            if (tc4probe::ata().write(phys, static_cast<uint16_t>(value)))
                queueInterrupt(tc4probe::arcadeInterrupt, 64u);
            if ((readHardware32(kDmaArcadeChcr) & kDmaStart) != 0u)
                runArcadeRamDma(readHardware32(kDmaArcadeChcr));
            return;
        }
        if (m_system246 && m_jvsRunning && phys - kJvsMailboxWrite < m_jvsRequest.size() * 2u)
        {
            const size_t offset = (phys - kJvsMailboxWrite) / 2u;
            m_jvsRequest[offset] = static_cast<uint8_t>(value);
            if (offset == m_jvsRequest.size() - 1u)
                handleJvsMailbox();
            return;
        }
        if (m_system246 && phys - kArcadeSramBase < ArcadeSramSize * 2u)
        {
            const uint32_t address = (phys - kArcadeSramBase) / 2u;
            auto &byte = m_arcadeSram[address];
            const auto updated = static_cast<uint8_t>(value);
            // CBR2 serializes its own two 0x1360-byte mirrored banks, with
            // CRC at +0x1358. The clock and live accounting area change every
            // second. Avoid a disk write on every tick of the arcade timer.
            constexpr unsigned size=0x1360;
            const auto offset=address%size;
            if(address<2*size && byte!=updated &&
               (offset<0x10 || (offset>=0x1bc && offset<0x1358)))m_arcadeSramDirty=true;
            byte=updated;
            // The cabinet writes bank 1 first, then bank 0. Persist only
            // complete copies, after the last byte, before the next menu poll.
            if(address==size-1 && m_arcadeSramDirty && m_arcadeSramLock &&
               !std::memcmp(m_arcadeSram.data(),m_arcadeSram.data()+size,size)){
                if(!flushArcadeSram())std::fprintf(stderr,"[CBR cabinet] Cannot write backup memory\n");
            }

            return;
        }
        if (m_system246 && phys - kArcadeRamBase < kArcadeRamRegisterSize)
        {
            const uint32_t offset = phys - kArcadeRamBase;
            const uint32_t reg = offset & (kArcadeRamRegisterBankSize - 1u);
            auto &bank = m_arcadeRam[offset / kArcadeRamRegisterBankSize];
            const uint32_t ramAddress = (static_cast<uint32_t>(value) << 11u) | (reg & 0x7FCu);
            if (reg >= 0x60000u && reg < 0x70000u)
                bank.readAddress = ramAddress;
            else if (reg >= 0x70000u && reg < 0x80000u)
                bank.writeAddress = ramAddress;
            return;
        }
        if (m_system246 && (phys >> 16u) == 0x1241u)
        {
            switch (phys)
            {
            case kJvsStart:
                m_jvsRunning = true;
                m_jvsReply[2] = static_cast<uint8_t>(kJvsFirmwareVersion);
                m_jvsReply[3] = static_cast<uint8_t>(kJvsFirmwareVersion >> 8u);
                break;
            case kJvsStop:
                m_jvsRunning = false;
                break;
            case kFpgaProgramBegin:
                m_fpgaStatus = kFpgaHandshake;
                m_fpgaProgrammed = false;
                m_fpgaClockEdges = 0u;
                break;
            case kFpgaClockHigh:
                if (m_fpgaStatus)
                    ++m_fpgaClockEdges;
                break;
            case kFpgaProgramFinish:
                m_fpgaProgrammed = m_fpgaStatus != 0u && m_fpgaClockEdges != 0u;
                m_fpgaStatus = 0u;
                break;
            }
            return;
        }
        if (phys + 1u < RamSize)
        {
            std::memcpy(m_ram.data() + phys, &value, sizeof(value));
            markOwned(phys, sizeof(value));
            return;
        }
        if ((phys & 1u) == 0u && IopSpu2::contains(phys))
        {
            m_spu2.write16(phys, value);
            return;
        }
        write8(address, static_cast<uint8_t>(value));
        write8(address + 1u, static_cast<uint8_t>(value >> 8u));
    }

    void IopMemory::write32Slow(uint32_t address, uint32_t value)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys == tc4probe::acknowledgeInterrupt && tc4probe::ata().attached())
        {
            tc4probe::ata().acknowledge();
            return;
        }
        if (tc4probe::isRegister(tc4probe::dev9AtaAlias(phys)))
        {
            if (tc4probe::ata().write(phys, static_cast<uint16_t>(value)))
                queueInterrupt(tc4probe::arcadeInterrupt, 64u);
            if ((readHardware32(kDmaArcadeChcr) & kDmaStart) != 0u)
                runArcadeRamDma(readHardware32(kDmaArcadeChcr));
            return;
        }
        if ((phys & 3u) == 0u && phys + 3u < RamSize)
        {
            std::memcpy(m_ram.data() + phys, &value, sizeof(value));
            markOwned(phys, sizeof(value));
            return;
        }
        if ((phys & 3u) == 0u && phys >= ScratchBase && phys + 3u < ScratchBase + ScratchSize)
        {
            std::memcpy(m_scratch.data() + (phys - ScratchBase), &value, sizeof(value));
            return;
        }
        if ((phys & 3u) == 0u && IopSpu2::contains(phys))
        {
            m_spu2.write16(phys, static_cast<uint16_t>(value));
            m_spu2.write16(phys + 2u, static_cast<uint16_t>(value >> 16u));
            return;
        }
        if ((phys & 3u) == 0u)
        {
            writeHardware32(phys, value);
            return;
        }
        write8(address, static_cast<uint8_t>(value));
        write8(address + 1u, static_cast<uint8_t>(value >> 8u));
        write8(address + 2u, static_cast<uint8_t>(value >> 16u));
        write8(address + 3u, static_cast<uint8_t>(value >> 24u));
    }

    bool IopMemory::readRam(uint32_t address, void *destination, size_t size) const
    {
        const uint32_t phys = physicalAddress(address);
        if ((!destination && size != 0u) || phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
            std::memcpy(destination, m_ram.data() + phys, size);
        return true;
    }

    bool IopMemory::writeRam(uint32_t address, const void *source, size_t size)
    {
        const uint32_t phys = physicalAddress(address);
        if ((!source && size != 0u) || phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
        {
            std::memcpy(m_ram.data() + phys, source, size);
            markOwned(phys, size);
        }
        return true;
    }

    bool IopMemory::zeroRam(uint32_t address, size_t size)
    {
        const uint32_t phys = physicalAddress(address);
        if (phys > RamSize || size > RamSize - phys)
            return false;
        if (size != 0u)
        {
            std::memset(m_ram.data() + phys, 0, size);
            markOwned(phys, size);
        }
        return true;
    }

    bool IopMemory::ownsRamRange(uint32_t address, size_t size) const
    {
        const uint32_t phys = physicalAddress(address);
        if (phys > RamSize || size > RamSize - phys)
            return false;
        return std::all_of(m_owned.begin() + phys, m_owned.begin() + phys + size,
                           [](uint8_t value)
                           { return value != 0u; });
    }

    void IopMemory::markOwned(uint32_t address, size_t size)
    {
        if (address > RamSize || size > RamSize - address)
            return;
        std::fill(m_owned.begin() + address, m_owned.begin() + address + size, uint8_t{1});
    }

    bool IopMemory::isHardwareAddress(uint32_t address) const
    {
        const uint32_t phys = physicalAddress(address);
        return (phys >= HardwareBase && phys < HardwareEnd) ||
               (phys >= Spu2Base && phys < Spu2End) ||
               (phys >= SifBase && phys < SifEnd);
    }

    uint32_t IopMemory::readHardware32(uint32_t address) const
    {
        if (m_system246 && address == kFpgaStatus)
            return m_fpgaStatus;
        if (IopSio2::contains(address))
            return m_sio2.read32(address);
        const auto value = m_hardware.find(address);
        if (value != m_hardware.end())
            return value->second;
        switch (address)
        {
        case 0x1F801070u:
            return m_interruptStatus;
        case 0x1F801074u:
            return m_interruptMask;
        case 0x1F801078u:
            return m_interruptControl;
        default:
            return 0u;
        }
    }

    void IopMemory::writeHardware32(uint32_t address, uint32_t value)
    {
        switch (address)
        {
        case 0x1F801070u:
            m_interruptStatus &= value;
            return;
        case 0x1F801074u:
            m_interruptMask = value;
            return;
        case 0x1F801078u:
            m_interruptControl = value & 1u;
            return;
        default:
            break;
        }

        if (IopSio2::contains(address))
        {
            writeSio2(address, value);
            return;
        }

        m_hardware[address] = value;
        if ((m_system246 || tc4probe::ata().attached()) &&
            address == kDmaArcadeChcr && (value & kDmaStart) != 0u)
        {
            runArcadeRamDma(value);
            return;
        }
        if (address == kDmaSio2InChcr || address == kDmaSio2OutChcr)
        {
            runSio2Dma(address, value);
            return;
        }
        if (address != kDmaSpu0Chcr && address != kDmaSpu1Chcr)
            return;
        if ((value & kDmaStart) == 0u)
        {
            // Clearing STR aborts the channel, which is how a driver stops a looping block transfer.
            m_spu2.stopAutoDma(address == kDmaSpu1Chcr ? 1u : 0u);
            return;
        }

        const bool secondCore = address == kDmaSpu1Chcr;
        const uint32_t core = secondCore ? 1u : 0u;
        const uint32_t blockControlAddress = address - sizeof(uint32_t);
        const uint32_t madrAddress = address - 2u * sizeof(uint32_t);
        uint32_t blockControl = 0u;
        if (const auto current = m_hardware.find(blockControlAddress); current != m_hardware.end())
            blockControl = current->second;
        uint32_t madr = 0u;
        if (const auto current = m_hardware.find(madrAddress); current != m_hardware.end())
            madr = current->second;
        const uint32_t wordsPerBlock = std::max<uint32_t>(blockControl & 0xFFFFu, 1u);
        const uint32_t blockCount = std::max<uint32_t>(blockControl >> 16u, 1u);
        const uint64_t transferWords = static_cast<uint64_t>(wordsPerBlock) * blockCount;
        const bool toSpu = (value & 1u) != 0u;
        if (!m_spu2.startDma(core, madr, static_cast<uint32_t>(transferWords * 4u), toSpu))
            return; // AutoDMA keeps CHCR busy until playback has drained it

        m_hardware[address] = value & ~kDmaStart;
        queueInterrupt(secondCore ? kDmaSpu1Irq : kDmaSpu0Irq, std::max<uint64_t>(transferWords * 2u, 64u));
    }

    void IopMemory::mixSpu2(uint32_t frames, std::vector<int16_t> &out)
    {
        m_spu2.generate(frames, out);
        for (uint32_t core = 0; core < 2u; ++core)
        {
            const uint32_t chcr = core == 0u ? kDmaSpu0Chcr : kDmaSpu1Chcr;
            const auto control = m_hardware.find(chcr);
            if (control == m_hardware.end() || (control->second & kDmaStart) == 0u)
                continue;
            // libsd reports AutoDMA progress from MADR.
            m_hardware[chcr - 2u * sizeof(uint32_t)] = m_spu2.autoDmaAddress(core);
        }
        const uint32_t events = m_spu2.takeEvents();
        if ((events & IopSpu2::EventIrq) != 0u)
            queueInterrupt(IopSpu2::kIrq, 0u);
        if ((events & IopSpu2::EventDmaDone0) != 0u)
        {
            m_hardware[kDmaSpu0Chcr] &= ~kDmaStart;
            queueInterrupt(kDmaSpu0Irq, 0u);
        }
        if ((events & IopSpu2::EventDmaDone1) != 0u)
        {
            m_hardware[kDmaSpu1Chcr] &= ~kDmaStart;
            queueInterrupt(kDmaSpu1Irq, 0u);
        }
    }

    void IopMemory::runArcadeRamDma(uint32_t control)
    {
        const uint32_t target = readHardware32(kDmaArcadeTarget);
        if (IopMemory::physicalAddress(target) == tc4probe::ataBase && tc4probe::ata().attached())
        {
            const bool toDisk = (control & 1u) != 0u;
            if (!tc4probe::ata().canDma(toDisk))
                return;
            const uint32_t madr = readHardware32(kDmaArcadeChcr - 8u) & 0x00FFFFFFu;
            const uint32_t bcr = readHardware32(kDmaArcadeChcr - 4u);
            const uint64_t size = 4ull * (bcr >> 16u) * (bcr & 0xFFFFu);
            if (madr >= RamSize || size == 0u || size > RamSize - madr)
                return;
            const auto buffer = std::span<uint8_t>(m_ram).subspan(madr, static_cast<size_t>(size));
            if (!tc4probe::ata().transferDma(buffer, toDisk))
                return;
            if (!toDisk)
                markOwned(madr, static_cast<size_t>(size));
            m_hardware[kDmaArcadeChcr - 8u] = madr + static_cast<uint32_t>(size);
            m_hardware[kDmaArcadeChcr] = control & ~kDmaStart;
            queueInterrupt(kDmaArcadeIrq, std::max<uint64_t>(size / 4u, 64u));
            if (tc4probe::ata().pendingInterrupt())
                queueInterrupt(tc4probe::arcadeInterrupt, std::max<uint64_t>(size / 4u, 64u));
            if (std::getenv("TC4_TRACE_ATA"))
                std::fprintf(stderr, "[TC4 ATA DMA] %llu bytes %s IOP %08x\n",
                             static_cast<unsigned long long>(size), toDisk ? "from" : "to", madr);
            return;
        }
        const uint32_t offset = target - kArcadeRamBase;
        if (offset >= kArcadeRamRegisterSize || (offset & (kArcadeRamRegisterBankSize - 1u)) != 0x100000u)
            return;

        const uint32_t madr = readHardware32(kDmaArcadeChcr - 8u) & 0x00FFFFFFu;
        const uint32_t bcr = readHardware32(kDmaArcadeChcr - 4u);
        const uint64_t size = 4ull * (bcr >> 16u) * (bcr & 0xFFFFu);
        auto &bank = m_arcadeRam[offset / kArcadeRamRegisterBankSize];
        const bool toBoard = (control & 1u) != 0u;
        auto &cursor = toBoard ? bank.writeAddress : bank.readAddress;
        static const bool trace = std::getenv("VPN3_TRACE_BUFRAM") != nullptr;
        static unsigned traceWrites = 0u, traceReads = 0u;
        auto &traceCount = toBoard ? traceWrites : traceReads;
        if (trace && traceCount < 15u)
        {
            ++traceCount;
            std::fprintf(stderr, "[VPN3 ACRAM] direction=%s target=%08x cursor=%08x iop=%08x bcr=%08x allocated=%zu\n",
                         toBoard ? "write" : "read", target, cursor, madr, bcr, bank.bytes.size());
        }
        if (madr < RamSize && cursor < kArcadeRamBankBytes &&
            size <= RamSize - madr && size <= kArcadeRamBankBytes - cursor && size != 0u)
        {
            const auto count = static_cast<uint32_t>(size);
            const auto buffer = std::span<uint8_t>(m_ram).subspan(madr, count);
            const uint32_t boardAddress = offset / kArcadeRamRegisterBankSize * kArcadeRamBankBytes + cursor;
            if (toBoard)
                (void)writeArcadeRam(boardAddress, buffer);
            else
            {
                (void)readArcadeRam(boardAddress, buffer);
                markOwned(madr, count);
            }
            cursor += count;
        }
        m_hardware[kDmaArcadeChcr] = control & ~kDmaStart;
        queueInterrupt(kDmaArcadeIrq, std::max<uint64_t>(size / 4u, 64u));
    }

    void IopMemory::queueInterrupt(int irq, uint64_t delayCycles)
    {
        m_dmaStarts.push_back(DmaStart{irq, delayCycles});
    }

    std::optional<IopMemory::DmaStart> IopMemory::takeDmaStart() noexcept
    {
        if (m_dmaStarts.empty())
            return std::nullopt;
        const DmaStart result = m_dmaStarts.front();
        m_dmaStarts.pop_front();
        return result;
    }

    bool IopMemory::attachMemoryCard(size_t port, const std::string &path)
    {
        m_sio2.card(port).attach(path);
        return true;
    }

    void IopMemory::writeSio2(uint32_t address, uint32_t value)
    {
        m_sio2.write32(address, value);
        if (m_sio2.takeInterrupt())
            queueInterrupt(IopSio2::kIrq, kSio2TransferCycles);
    }

    void IopMemory::runSio2Dma(uint32_t chcrAddress, uint32_t chcr)
    {
        if ((chcr & kDmaStart) == 0u)
            return;
        const uint32_t madrAddress = chcrAddress - 8u;
        const uint32_t bcr = readHardware32(chcrAddress - 4u);
        uint32_t madr = readHardware32(madrAddress) & 0x1FFFFFu;
        const size_t blockSize = static_cast<size_t>(bcr & 0xFFFFu) * 4u;
        const size_t size = blockSize * std::max<uint32_t>(bcr >> 16u, 1u);
        if (madr + size <= RamSize)
        {
            if (chcrAddress == kDmaSio2InChcr)
            {
                m_sio2.dmaIn(m_ram.data() + madr, size, blockSize);
            }
            else
            {
                m_sio2.dmaOut(m_ram.data() + madr, size);
                markOwned(madr, size);
            }
            madr += static_cast<uint32_t>(size);
        }
        m_hardware[madrAddress] = madr;
        m_hardware[chcrAddress] = chcr & ~kDmaStart;
        queueInterrupt(chcrAddress == kDmaSio2InChcr ? kDmaSio2InIrq : kDmaSio2OutIrq, std::max<uint64_t>(size / 4u, 64u));
    }

    uint32_t IopMemory::allocate(uint32_t size, uint32_t alignment, std::optional<uint32_t> fixed)
    {
        size = alignUp(std::max(size, 1u), 16u);
        alignment = std::max<uint32_t>(alignment, 4u);
        uint32_t address = 0u;
        if (fixed)
        {
            address = *fixed;
            if (address < HeapBase || address > HeapLimit || size > HeapLimit - address)
                return 0u;
            for (const auto &block : m_allocations)
                if (address < block.address + block.size && block.address < address + size)
                    return 0u;
        }
        else
        {
            // First fit over address-ordered blocks, so freed IRX staging buffers are reused like sysmem does.
            address = alignUp(HeapBase, alignment);
            for (const auto &block : m_allocations)
            {
                if (address < block.address && size <= block.address - address)
                    break;
                address = std::max(address, alignUp(block.address + block.size, alignment));
            }
            if (address > HeapLimit || size > HeapLimit - address)
                return 0u;
        }
        const auto position = std::lower_bound(m_allocations.begin(), m_allocations.end(), address,
                                               [](const Allocation &block, uint32_t value)
                                               { return block.address < value; });
        m_allocations.insert(position, {address, size});
        markOwned(address, size);
        if ((size >= 0x8000u || address >= 0x172000u) && std::getenv("TC4_TEST_ARCADE_IO"))
            std::fprintf(stderr, "[TC4 IOP HEAP] alloc %06x bytes at %06x max-free=%06x\n",
                         size, address, maxFreeMemory());
        return address;
    }

    bool IopMemory::freeAllocation(uint32_t address)
    {
        const auto block = std::find_if(m_allocations.begin(), m_allocations.end(),
                                        [&](const Allocation &candidate)
                                        { return candidate.address == address; });
        if (block == m_allocations.end())
            return false;
        std::fill(m_owned.begin() + block->address,
                  m_owned.begin() + block->address + block->size,
                  uint8_t{0});
        if ((block->size >= 0x8000u || address >= 0x172000u) && std::getenv("TC4_TEST_ARCADE_IO"))
            std::fprintf(stderr, "[TC4 IOP HEAP] free %06x bytes at %06x\n", block->size, address);
        m_allocations.erase(block);
        return true;
    }

    uint32_t IopMemory::maxFreeMemory() const
    {
        uint32_t largest = 0u;
        uint32_t cursor = HeapBase;
        for (const auto &block : m_allocations)
        {
            if (block.address > cursor)
                largest = std::max(largest, block.address - cursor);
            cursor = std::max(cursor, block.address + block.size);
        }
        return cursor < HeapLimit ? std::max(largest, HeapLimit - cursor) : largest;
    }

    std::optional<IopMemory::Allocation> IopMemory::allocationContaining(uint32_t address) const
    {
        const auto block = std::find_if(m_allocations.begin(), m_allocations.end(),
                                        [&](const Allocation &candidate)
                                        {
                                            return address >= candidate.address &&
                                                   address < candidate.address + candidate.size;
                                        });
        if (block == m_allocations.end())
            return std::nullopt;
        return *block;
    }

    std::string IopMemory::readString(uint32_t address, size_t limit) const
    {
        std::string result;
        result.reserve(std::min<size_t>(limit, 64u));
        for (size_t i = 0; i < limit; ++i)
        {
            const char ch = static_cast<char>(read8(address + static_cast<uint32_t>(i)));
            if (ch == '\0')
                break;
            result.push_back(ch);
        }
        return result;
    }
}
