extern "C" void cbrWarmFilms();
#include <cstdlib>
#include <cstdlib>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>

#include "ps2_runtime.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"
#include "runtime/ee_scheduler.h"
#include "guest_api.h"
#include <windows.h>

extern const uint32_t g_ps2RecompiledFunctionTableBase = 0x00100000u;
extern const uint32_t g_ps2RecompiledFunctionTableEnd = 0x00840000u;
extern const uint32_t g_ps2RecompiledFunctionTableSlotCount =
    (g_ps2RecompiledFunctionTableEnd - g_ps2RecompiledFunctionTableBase) / 4u;
GuestFunction g_ps2RecompiledFunctionTable[g_ps2RecompiledFunctionTableSlotCount]{};

// CBR2 World. Emulate the synchronous end of the card reader exchange at
// EE 0x2ECC30. The original guest still owns the menu, card format and CRC.

#include <windows.h>
#include <array>
#include <vector>
#include <algorithm>
#include <atomic>
#include <filesystem>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
namespace cbrcard {
namespace detail {
namespace fs=std::filesystem;
using Track=std::array<uint8_t,69>;
enum class Result { absent, valid, bad };

inline bool safeName(const fs::path& filename) {
    auto n=filename.native();
    if(n.size()<=4 || _wcsicmp(n.c_str()+n.size()-4,L".cbr")!=0) return false;
    n.resize(n.size()-4);
    for(auto& c:n) {
        if(c>=L'a' && c<=L'z') c-=L'a'-L'A';
        if(!((c>=L'A' && c<=L'Z') || (c>=L'0' && c<=L'9') || c==L'-' || c==L'_')) return false;
    }
    if(n==L"CON" || n==L"PRN" || n==L"NUL" || n==L"AUX") return false;
    return !(n.size()==4 && (n.substr(0,3)==L"COM" || n.substr(0,3)==L"LPT") && n[3]>=L'0' && n[3]<=L'9');
}

inline bool safeDirectory(const fs::path& p) {
    const auto flags=GetFileAttributesW(p.c_str());
    return flags!=INVALID_FILE_ATTRIBUTES && (flags&FILE_ATTRIBUTE_DIRECTORY) && !(flags&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline fs::path configuredFile() {
    const auto* path=_wgetenv(L"CBR_CARD_FILE");
    if(!path || !*path) return {};
    std::error_code ec;
    auto directory=fs::current_path(ec)/L"cards";
    if(ec) return {};
    auto file=fs::absolute(fs::path(path),ec).lexically_normal();
    if(ec || _wcsicmp(directory.c_str(),file.parent_path().c_str()) || !safeName(file.filename())) {
        std::fputs("[CBR card] invalid path, expected cards/<slot>.cbr\n",stderr);
        return {};
    }
    fs::create_directory(directory,ec);
    if(ec || !safeDirectory(directory)) {
        std::fputs("[CBR card] inaccessible card directory\n",stderr);
        return {};
    }
    // A card can belong to one active cabinet at a time. Hold the handle
    // until process exit so the next cabinet never races a pending save.
    auto name=file.filename().wstring();
    for(auto& c:name)if(c>=L'a' && c<=L'z')c-=L'a'-L'A';
    HANDLE lock=CreateMutexW(nullptr,FALSE,(std::wstring(L"Local\\CobraCBR2Card-")+name).c_str());
    const DWORD result=GetLastError();
    if(!lock || result==ERROR_ALREADY_EXISTS){
        if(lock)CloseHandle(lock);
        throw std::runtime_error("Spelarkortet används redan. Välj ett annat kort.");
    }
    return directory/file.filename();
}

inline Result load(const fs::path& file,Track& data) {
    if(!safeDirectory(file.parent_path())) return Result::bad;
    HANDLE h=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(h==INVALID_HANDLE_VALUE) return GetLastError()==ERROR_FILE_NOT_FOUND ? Result::absent : Result::bad;
    BY_HANDLE_FILE_INFORMATION info{};
    DWORD got=0;
    bool ok=GetFileInformationByHandle(h,&info) &&
            !(info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)) &&
            !info.nFileSizeHigh && info.nFileSizeLow==data.size() &&
            ReadFile(h,data.data(),DWORD(data.size()),&got,nullptr) && got==data.size();
    CloseHandle(h);
    return ok ? Result::valid : Result::bad;
}

// Prepare on the same volume, flush and rename. Never truncate the active slot.
inline bool atomicWrite(const fs::path& path,const Track& bytes,bool replace) {
    auto part=path;
    part+=L".tmp-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    HANDLE h=CreateFileW(part.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) return false;
    DWORD n=0;
    bool ok=WriteFile(h,bytes.data(),DWORD(bytes.size()),&n,nullptr) && n==bytes.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if(ok && MoveFileExW(part.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))) return true;
    DeleteFileW(part.c_str());
    return false;
}

// Keep only our own timestamped records. Manual copies and .bak are separate.
inline bool archive(const fs::path& slot,const Track& bytes){
    try{
        const auto dir=slot.parent_path()/L"backup";
        std::error_code ec;
        fs::create_directory(dir,ec);
        if(ec || !safeDirectory(dir))return false;
        const auto prefix=slot.stem().wstring()+L"-auto-";
        std::vector<fs::path> versions;
        for(const auto& item:fs::directory_iterator(dir)){
            const auto leaf=item.path().filename().wstring();
            if(leaf.size()!=prefix.size()+20+4 || leaf.compare(0,prefix.size(),prefix) ||
               leaf.substr(leaf.size()-4)!=L".cbr" ||
               leaf.find_first_not_of(L"0123456789",prefix.size())!=prefix.size()+20)continue;
            const auto flags=GetFileAttributesW(item.path().c_str());
            if(flags==INVALID_FILE_ATTRIBUTES || (flags&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))continue;
            versions.push_back(item.path());
        }
        std::sort(versions.begin(),versions.end());
        FILETIME ft; GetSystemTimeAsFileTime(&ft);
        auto tick=(static_cast<unsigned long long>(ft.dwHighDateTime)<<32)|ft.dwLowDateTime;
        if(!versions.empty()){
            Track recent{};
            if(load(versions.back(),recent)==Result::valid && recent==bytes)return true;
            const auto latest=std::stoull(versions.back().filename().wstring().substr(prefix.size(),20));
            if(tick<=latest)tick=latest+1;
        }
        wchar_t seq[32]{};
        swprintf_s(seq,L"%020llu",tick);
        if(!atomicWrite(dir/(prefix+seq+L".cbr"),bytes,false))return false;
        for(size_t i=0;i+20<=versions.size();++i){
            Track check{};
            if(load(versions[i],check)==Result::valid)DeleteFileW(versions[i].c_str());
        }
        return true;
    }catch(...){return false;}
}

struct Reader {
    // A standalone practice session never opens a physical slot. The CBR2
    // normal-mode record names PRC and marks all ten character/story pairs
    // as cleared. Scores, points and upgrades start at zero on every insert.
    static Track practiceTrack() {
        Track t{};
        t[0]=0x4b; t[1]=0x4d; t[2]=0x3e;
        t[11]=0x80; t[51]=0xff; t[52]=0x03;
        t[60]=1; t[61]=63; t[62]=0x9f;
        t[67]=0x49; t[68]=0x7b; // CRC from the World Ver. B lookup table
        return t;
    }
    const bool practice=!std::getenv("CBR_PAIR_SIDE") && std::getenv("CBR_PRACTICE") &&
        !std::strcmp(std::getenv("CBR_PRACTICE"),"1");
    fs::path file=practice ? fs::path{} : configuredFile();
    bool trace=std::getenv("CBR_CARD_TRACE") && !std::strcmp(std::getenv("CBR_CARD_TRACE"),"1");
    bool automatic=!std::getenv("CBR_CARD_AUTO") || std::strcmp(std::getenv("CBR_CARD_AUTO"),"0")!=0;
    std::atomic<int> request{0}; // only the EE thread mutates the rest of the reader
    bool present=false, recorded=false, readBusy=false, hasOriginal=false;
    Track data{}, original{};
    unsigned previous=~0u;

    bool persist(const Track& updated) {
        if(practice) {
            if(trace)std::fputs("[CBR card] practice write held in memory\n",stderr);
            return true;
        }
        Track disk{};
        Result status=load(file,disk);
        if(status==Result::bad || (status==Result::valid)!=hasOriginal || (hasOriginal && original!=disk)) {
            std::fputs("[CBR card] slot changed or invalid, not overwriting\n",stderr);
            return false;
        }
        if(hasOriginal && disk==updated) return true;
        if(hasOriginal) {
            if(!archive(file,disk)) {
                std::fputs("[CBR card] could not archive current version, keeping original\n",stderr);
                return false;
            }
            auto backup=file;
            backup+=L".bak";
            Track old{};
            if(load(backup,old)==Result::bad || !atomicWrite(backup,disk,true)) return false;
        }
        if(!atomicWrite(file,updated,hasOriginal)) return false;
        if(!archive(file,updated))std::fputs("[CBR card] new snapshot deferred until next write\n",stderr);
        original=updated;
        hasOriginal=true;
        if(trace) std::fputs("[CBR card] saved 69 bytes\n",stderr);
        return true;
    }

    int run(uint8_t* ram,uint32_t gp) {
        gp &= 0x1FFFFFFFu;
        if(!ram || gp<0x6C14 || gp>=0x2000000) return 1;
        const auto* tx=ram+0xCED570;
        const unsigned cmd=tx[2];
        auto* rx=ram+0xCEDB00;
        const auto write=[&](uint32_t off,uint32_t v) { std::memcpy(ram+gp-off,&v,4); };
        const auto answer=[&](char error='0',char state='0') {
            rx[2]=present?'1':'0'; rx[3]=error; rx[4]=state;
            write(0x6C08,rx[2]); write(0x6C0C,rx[3]); write(0x6C10,rx[4]);
            write(0x6C14,state=='3'?3:0);
            unsigned key=(cmd<<24)|(rx[2]<<16)|(rx[3]<<8)|rx[4];
            if(trace && key!=previous)
                std::fprintf(stderr,"[CBR card] cmd=%02X state=%c%c%c\n",cmd,rx[2],rx[3],rx[4]);
            previous=key;
            return state=='3'?1:0;
        };
        // Do not withdraw a card mid-transaction. The game itself requests EJECT.
        int withdraw=-1;
        if(request.compare_exchange_strong(withdraw,0)) {
            automatic=false;
            if(trace && present) std::fputs("[CBR card] in use, waiting for game eject\n",stderr);
        }
        if(cmd!=0x33) readBusy=false;
        switch(cmd) {
        case 0x10: // INIT expects an empty transport, even on a soft reset
            if(present) {
                automatic=false; request.store(0);
                present=false; recorded=false; hasOriginal=false; data={};
            }
            return answer();
        case 0x20: // status
        case 0x78: // print options
        case 0x7A: // upload glyph
        case 0x7B: // upload image
        case 0x7C: // print
        case 0x7D: // clear print
        case 0xA0: // cleaning
            return answer();
        case 0x40: // cancel pending read
            request.store(0);
            return answer();
        case 0xB0: { // dispenser, polled twice by 0x2EC820
            if(!present) {
                Track temp{};
                if(practice || load(file,temp)!=Result::absent) {
                    if(trace) std::fputs("[CBR card] select an unused slot to buy a card\n",stderr);
                    return answer('0','5');
                }
                present=true; recorded=false; hasOriginal=false; data={};
                automatic=false;
                request.store(0);
            }
            return answer();
        }
        case 0x33: {
            if(!present && (automatic || request.exchange(0)==1)) {
                automatic=false; request.store(0);
                const auto status=practice ? (data=practiceTrack(),Result::valid) : load(file,data);
                if(practice && trace)std::fputs("[CBR card] practice read from memory\n",stderr);
                if(status==Result::bad) {
                    std::fputs("[CBR card] cannot read slot, expected 69 bytes\n",stderr);
                    // Signal insertion before the read error. The game expects
                    // a busy phase before it will handle a damaged card.
                    present=true; recorded=false; hasOriginal=false; data={};
                }
                if(status==Result::valid) {
                    present=true; recorded=true; hasOriginal=true; original=data;
                }
            }
            if(!present) return answer('0','4'); // wait for insert, cancellable
            // The higher-level game loop waits for '3' before checking the result.
            if(!readBusy) { readBusy=true; return answer('0','3'); }
            readBusy=false;
            if(!recorded) return answer('1'); // unformatted magnetic track
            std::memcpy(rx+5,data.data(),data.size());
            return answer();
        }
        case 0x53: {
            if(!present || tx[1]!=0x4E) return answer('2');
            Track next{};
            std::memcpy(next.data(),tx+9,next.size());
            // CBR2 deliberately blanks the physical track while the game is active
            // (0x2EE9A8). Keep this transient state in RAM so a crash is recoverable.
            if(next!=Track{} && !persist(next)) {
                std::fputs("[CBR card] write failed, previous slot preserved\n",stderr);
                return answer('2');
            }
            data=next; recorded=true;
            return answer();
        }
        case 0x80:
            if(present) automatic=false;
            present=false; recorded=false; hasOriginal=false; data={}; request.store(0);
            return answer();
        default:
            return answer('9');
        }
    }
};
inline Reader& reader() { static Reader r; return r; }
} // detail

inline bool enabled() { return detail::reader().practice || !detail::reader().file.empty(); }
inline void insert() { detail::reader().request.store(1); }
inline void eject() { detail::reader().request.store(-1); }
inline int exchange(uint8_t* ram,uint32_t gp) {
    return detail::reader().run(ram,gp);
}
} // cbrcard

static const Vpn3GuestApi guestApi{
    vpn3GuestApiVersion, sizeof(R5900Context), offsetof(R5900Context, pc), offsetof(R5900Context, f),
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t target, uint32_t source,
       uint32_t next, int kind, const char *label) {

        if (target == 0x1781a0u && std::getenv("TC4_TEST_ARCADE_IO"))
        {
            const int id = static_cast<int>(getRegU32(ctx, 4));
            if (const auto *thread = runtime->eeScheduler().thread(id))
            {
                const bool translated = runtime->hasFunction(thread->entry);
                if (!translated && thread->entry >= 0x100000u && thread->entry < 0x5ac980u)
                    std::fprintf(stderr, "[guest-branch:missing-target] StartThread target=0x%x pc=0x%x\n",
                                 thread->entry, source);
                if (std::getenv("TC4_TRACE_EE_THREADS"))
                    std::fprintf(stderr, "[TC4 EE] StartThread id=%d entry=%08x translated=%d priority=%d\n",
                                 id, thread->entry, translated, thread->currentPriority);
            }
        }
        static bool storageBootstrapped = false;
        if (target == 0x24edf0u && !storageBootstrapped && std::getenv("TC4_TEST_ORIGINAL_FILEIO"))
        {
            storageBootstrapped = true;
            const auto ioman = runtime->loadIopModule("host:rom0/IOMAN");
            std::fprintf(stderr, "[TC4 FILEIO] IOMAN from IOPRP id=%d start=%d\n",
                         ioman.moduleId, ioman.startResult);
            if (ioman.moduleId > 0 && ioman.startResult >= 0)
            {
                const auto fileio = runtime->loadIopModule("host:rom0/FILEIO");
                std::fprintf(stderr, "[TC4 FILEIO] FILEIO from IOPRP id=%d start=%d\n",
                             fileio.moduleId, fileio.startResult);
            }
        }

        static const bool traceIO = std::getenv("CBR_TRACE") != nullptr;
        static const char *watch = std::getenv("CBR_WATCH");
        if(watch){
            static unsigned start=std::strtoul(watch,nullptr,0);
            const auto v=runtime->memory().gs().vsyncTick.load();
            static unsigned line=0;
            if(v>=start && v<start+3 && line++<24000){
              std::fprintf(stderr,"[branch] %llu %x %x %x %x %x %x %x %x\n",(unsigned long long)v,source,target,kind,getRegU32(ctx,4),getRegU32(ctx,5),getRegU32(ctx,6),getRegU32(ctx,2),getRegU32(ctx,29));
            }
        }
        static int left=600;
        if(traceIO && left>0 && (target==0x24edf0 || target==0x24ea10 || target==0x176750 || target==0x1768a8 || target==0x176800 || target==0x17ec90 || target==0x17c3e8)){
            --left;
            std::fprintf(stderr,"[CBR2 IO] %08x -> %08x a0=%08x a1=%08x a2=%08x a3=%08x\n",source,target,getRegU32(ctx,4),getRegU32(ctx,5),getRegU32(ctx,6),getRegU32(ctx,7));
        }
        return runtime->dispatchGuestBranch(ram,ctx,target,source,next,static_cast<PS2Runtime::GuestBranchKind>(kind),label);
    },
    [](PS2Runtime *runtime, uint32_t cycles) noexcept {
        static const bool trace = std::getenv("TC4_TRACE_EE_THREADS") != nullptr;
        static bool reported = false;
        if (trace && !reported && runtime->memory().gs().vsyncTick.load() >= 180u)
        {
            reported = true;
            const auto snapshot = runtime->eeScheduler().snapshot();
            for (const auto &thread : snapshot.threads)
                std::fprintf(stderr, "[TC4 EE] id=%d entry=%08x pc=%08x ra=%08x priority=%d state=%d wait=%d:%d\n",
                             thread.id, thread.entry, thread.pc, thread.ra, thread.currentPriority,
                             static_cast<int>(thread.status), static_cast<int>(thread.waitReason), thread.waitId);
        }
        static const bool dumpEeFrame = std::getenv("TC4_TEST_DUMP_EE") != nullptr;
        static bool eeRegionDumped = false;
        if (dumpEeFrame && !eeRegionDumped &&
            runtime->memory().gs().vsyncTick.load() >= 187u)
        {
            eeRegionDumped = true;
            if (const uint8_t *ram = runtime->memory().getRDRAM())
            {
                if (FILE *dump = std::fopen("ee-frame-187.bin", "wb"))
                {
                    std::fwrite(ram + 0x150000u, 1, 0x20000u, dump);
                    std::fclose(dump);
                }
            }
            std::fprintf(stderr, "[TC4 debug] dumped RDRAM 0x150000-0x170000 at frame %llu\n",
                         static_cast<unsigned long long>(runtime->memory().gs().vsyncTick.load()));
        }
        return runtime->eeCheckpointDue(cycles);
    },
    [](PS2Runtime *runtime, size_t index, uint32_t ticks) noexcept {
        return runtime->eeScheduler().checkpointIdleTimer(index, ticks);
    },
    [](PS2Runtime *runtime, uint32_t ticks, uint32_t pc) { runtime->eeWaitVSyncTicks(ticks, pc); },
    [](PS2Runtime *runtime, R5900Context *ctx, int exception) {
        runtime->SignalException(ctx, static_cast<PS2Exception>(exception));
    },
    [](PS2Runtime *runtime, R5900Context *ctx) { runtime->clearLLBit(ctx); },
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t code) {
        static unsigned traceCount = 0;
        const auto id = code ? code : getRegU32(ctx, 3);
        const auto pc = ctx->pc;
        const auto a0 = getRegU32(ctx, 4), a1 = getRegU32(ctx, 5), a2 = getRegU32(ctx, 6);
        const auto ra = getRegU32(ctx, 31);

        static const bool arcadeIo = std::getenv("TC4_TEST_ARCADE_IO") != nullptr;
        if (arcadeIo)
        {
            uint32_t entry = 0u;
            const char *service = nullptr;
            if (id == 0x22u)
            {
                if (const auto *thread = runtime->eeScheduler().thread(static_cast<int>(a0)))
                    entry = thread->entry;
                service = "StartThread";
            }
            else if (id == 0x10u || id == 0x12u || id == 0x18u || id == 0xfcu)
            {
                entry = a1;
                service = "register interrupt callback";
            }
            if (entry >= 0x100000u && entry < 0x5ac980u && !runtime->hasFunction(entry))
                std::fprintf(stderr, "[guest-branch:missing-target] %s target=0x%x pc=0x%x\n",
                             service, entry, pc);
        }
        runtime->handleSyscall(ram, ctx, code);
        if (((ra >= 0x25f600u && ra < 0x25fa00u) || id == 0x40u || id == 0x41u || id == 0x42u || id == 0x44u || id == 0x74u || id == 0x83u) && traceCount++ < 400u)
        {
            uint32_t first = 0, second = 0;
            std::memcpy(&first, ram + 0x1218Cu, 4);
            std::memcpy(&second, ram + 0x120E8u, 4);
            std::fprintf(stderr,"[EE syscall] pc=%08x id=%02x ra=%08x a0=%08x a1=%08x a2=%08x v0=%08x mirror=%08x/%08x\n",
                         pc,id,ra,a0,a1,a2,getRegU32(ctx,2),first,second);
        }
    },
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t address) {
        runtime->executeVU0Microprogram(ram, ctx, address);
    },
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t address) {
        runtime->vu0StartMicroProgram(ram, ctx, address);
    },
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t address, void *target) {
        const auto value = runtime->Load128(ram, ctx, address);
        std::memcpy(target, &value, sizeof(value));
    },
    [](PS2Runtime *runtime, uint8_t *ram, R5900Context *ctx, uint32_t address, const void *source) {
        __m128i value;
        std::memcpy(&value, source, sizeof(value));
        runtime->Store128(ram, ctx, address, value);
    },
    [](const char *message) { throw std::runtime_error(message); },
#define VPN3_ACCESS(bits, type) \
    [](PS2Runtime *r, uint8_t *ram, R5900Context *c, uint32_t a) { return r->Load##bits(ram, c, a); }, \
    [](PS2Runtime *r, uint8_t *ram, R5900Context *c, uint32_t a, type v) { r->Store##bits(ram, c, a, v); },
    VPN3_SCALAR_ACCESS(VPN3_ACCESS)
#undef VPN3_ACCESS
#define VPN3_OP(name) [](PS2Runtime *r, uint8_t *ram, R5900Context *c) { r->name(ram, c); },
    VPN3_EE_OPERATIONS(VPN3_OP)
#undef VPN3_OP
#define VPN3_STUB(name) ps2_stubs::name,
    VPN3_GUEST_STUB_LIST(VPN3_STUB)
#undef VPN3_STUB
#define VPN3_SYSCALL(name) ps2_syscalls::name,
    VPN3_GUEST_SYSCALL_LIST(VPN3_SYSCALL)
#undef VPN3_SYSCALL
};

int vpn3RuntimeMain(int argc, char *argv[]);

#include <fstream>
#include <map>
#include <string>
#include <algorithm>
#include <cctype>

static int cobraLaunch(int argc, char **argv);
// On hybrid processors, keep the game's timing-critical workers together.
// Honour an existing process mask. Leave homogeneous and multi-group machines alone.
static void cobraPreferPerformanceCores() {
    using Query = BOOL (WINAPI*)(void*,ULONG,PULONG,HANDLE,ULONG);
    auto query=reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetSystemCpuSetInformation"));
    HANDLE self=GetCurrentProcess();
    DWORD_PTR allowed=0,systemMask=0;
    if(!query || !GetProcessAffinityMask(self,&allowed,&systemMask) || allowed!=systemMask)return;
    ULONG required=0;
    query(nullptr,0,&required,nullptr,0);
    if(!required || required>1024*1024)return;
    std::vector<unsigned char> data(required);
    if(!query(data.data(),required,&required,nullptr,0) || required>data.size())return;
    DWORD_PTR mask=0,cores=0;
    unsigned highest=0,count=0;
    // SYSTEM_CPU_SET_INFORMATION has a variable length depending on the Windows SDK.
    // Read only the original CpuSet record prefix, supported since Windows 10.
    for(size_t offset=0;offset+8<=required;){
        unsigned size=0,type=0;
        auto rec=data.data()+offset;
        std::memcpy(&size,rec,4);std::memcpy(&type,rec+4,4);
        if(size<8 || offset+size>required)return;
        offset+=size;
        if(type!=0)continue;
        if(size<20 || rec[12] || rec[13] || rec[14]>=sizeof(DWORD_PTR)*8 || rec[15]>=sizeof(DWORD_PTR)*8)return;
        unsigned level=rec[18];
        if(level>highest){highest=level;mask=0;cores=0;count=0;}
        if(level!=highest)continue;
        DWORD_PTR logical=DWORD_PTR(1)<<rec[14], physical=DWORD_PTR(1)<<rec[15];
        if(!(allowed&logical))continue;
        if(!(cores&physical))++count;
        mask|=logical;cores|=physical;
    }
    if(count>=4 && mask && mask!=allowed && SetProcessAffinityMask(self,mask))
        std::fprintf(stderr,"[CBR] Performance cores %u, mask=0x%llx\n",count,(unsigned long long)mask);
}
// Optional local Link Play. The launcher supplies one unpredictable ID per
// pair. Never poll a key while an unrelated application owns the foreground.
static int cbrSide=0;
static std::string cbrPairProperty;
static HANDLE cbrPauseEvent=nullptr;
static int (*cbrControl)(int)=nullptr;
extern "C" int cobraPairSide(){return cbrSide;}
extern "C" bool cobraPairKey(unsigned key) {
    HWND h=GetForegroundWindow();
    return h && !IsIconic(h) && GetPropA(h,cbrPairProperty.c_str()) && (!key || (GetAsyncKeyState(key)&0x8000));
}
extern "C" int cobraPairStep(void* handle,int action) {
    if(!cbrSide || !cbrControl)return -1;
    static bool paused=false;
    static bool initialized=false;
    if(!initialized && handle){
        const auto h=static_cast<HWND>(handle);
        if(!SetPropA(h,cbrPairProperty.c_str(),reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(cbrSide))))return -1;
        SetWindowTextW(h,cbrSide==1?L"Cobra The Arcade    |    P1    Cobra":L"Cobra The Arcade    |    P2    Lady");
        initialized=true;
    }
    if(action==2)return cbrControl(2);
    if(action==1)SetEvent(cbrPauseEvent);
    if(cbrSide==1 && WaitForSingleObject(cbrPauseEvent,0)==WAIT_OBJECT_0) paused=!paused;
    auto state=cbrControl(int(paused));
    if(state<0)return state;
    return paused || state==2;
}
static void cobraPairInit(){
    auto role=std::getenv("CBR_PAIR_SIDE");
    auto id=std::getenv("CBR_PAIR_TOKEN");
    if(!role && !id)return;
    if(!role || !id || std::strlen(role)!=1 || (*role!='1' && *role!='2') ||
       std::strlen(id)!=32 || std::strspn(id,"0123456789abcdefABCDEF")!=32)
        throw std::runtime_error("Ogiltig kod för Link Play.");
    cbrSide=*role-'0';
    cbrPairProperty=std::string("CBR2-Local-")+id;
    cbrPauseEvent=CreateEventA(nullptr,FALSE,FALSE,("Local\\Pause-"+cbrPairProperty).c_str());
    if(!cbrPauseEvent)throw std::runtime_error("Kunde inte skapa pausfunktionen.");
}

// Bind the TC4 r14 *input* bus only for opt-in devices. Game traffic still
// uses Cobra's separate shared memory. Neither mapping has a network endpoint.
static void cobraPairInput() {
    const auto value=std::getenv("CBR_PAIR_INPUT");
    if(!value || !*value || !cbrSide)return;
    const std::string input(value);
    if(input!="m1" && input!="12" && input!="rr" && input!="dd" && input!="ss")return;
    std::string id=std::getenv("CBR_PAIR_TOKEN");
    std::transform(id.begin(),id.end(),id.begin(),[](unsigned char v){return char(std::tolower(v));});
    auto name=std::string("Local\\TC4-")+id;
    // R14 transport.cpp sizes: ring headers and packets, PID pair and RawShared.
    constexpr DWORD bytes=2*(16+128*1088)+2*sizeof(LONG)+96;
    auto init=reinterpret_cast<int(*)(int)>(GetProcAddress(GetModuleHandleW(L"tc4link.dll"),"tc4paused"));
    if(!init)throw std::runtime_error("Indatabibliotek saknas.");
    HANDLE bus=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,bytes,name.c_str());
    if(!bus)throw std::runtime_error("Kunde inte starta styrenheterna.");
    _putenv_s("TC4_LINK_ID",name.c_str());
    _putenv_s("TC4_LINK_SIDE",cbrSide==1?"1":"2");
    _putenv_s("TC4_LINK_LOCAL","1");
    _putenv_s("TC4_LINK_INPUT",input=="ss"?"r":input.substr(cbrSide-1,1).c_str());
    init(0); // opens its own handle, registers this process for focus checks
    CloseHandle(bus);
    std::fprintf(stderr,"[CBR PAIR] P%d input=%c\n",cbrSide,input[cbrSide-1]);
}


extern "C" void cbrOutputStart(int seat,bool lan,const char* token);
extern "C" void cbrOutputStop();
static bool cbrOutputsRequested=false;
// Lifecycle runs on the main thread, before creating and after joining the
// guest thread. The inherited portable main uses _Exit on a successful run.
static bool cbrOutputsActive=false;
extern "C" bool cbrOutputEnabled(){return cbrOutputsActive;}
extern "C" void cbrOutputBeginVerified(){
    if(!cbrOutputsRequested || cbrOutputsActive)return;
    const char* lan=std::getenv("CBR_PAIR_LAN");
    cbrOutputStart(cbrSide,cbrSide && lan && !std::strcmp(lan,"1"),std::getenv("CBR_PAIR_TOKEN"));
    cbrOutputsActive=true;
}
extern "C" void cbrOutputEndVerified(){
    if(!cbrOutputsActive)return;
    cbrOutputsActive=false;
    cbrOutputStop();
}
// Generated from the verified CBR2 program and the matching build of each guest.
// The held handles allow other readers (including the second seat), but no
// writer or replacement while the game is publishing the Cobra identifier.
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")

struct CbrOutputIdentity {
    HANDLE image = INVALID_HANDLE_VALUE, guest = INVALID_HANDLE_VALUE;
    CbrOutputIdentity()=default;
    CbrOutputIdentity(const CbrOutputIdentity&)=delete;
    ~CbrOutputIdentity() {
        if(guest != INVALID_HANDLE_VALUE) CloseHandle(guest);
        if(image != INVALID_HANDLE_VALUE) CloseHandle(image);
    }
    static bool matches(HANDLE file, const unsigned char (&expected)[32]) {
        if(file==INVALID_HANDLE_VALUE)return false;
        BCRYPT_ALG_HANDLE alg=nullptr;
        BCRYPT_HASH_HANDLE hash=nullptr;
        if(BCryptOpenAlgorithmProvider(&alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
        bool ok=BCryptCreateHash(alg,&hash,nullptr,0,nullptr,0,0)>=0;
        unsigned char buffer[32768], result[32];
        while(ok) {
            DWORD n=0;
            if(!ReadFile(file,buffer,sizeof(buffer),&n,nullptr)){ok=false;break;}
            if(!n)break;
            ok=BCryptHashData(hash,buffer,n,0)>=0;
        }
        ok=ok && BCryptFinishHash(hash,result,sizeof(result),0)>=0 && !std::memcmp(expected,result,32);
        if(hash)BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(alg,0);
        return ok;
    }
    bool verify(const wchar_t* elf,const wchar_t* module,bool pair) {
        static constexpr unsigned char expectedElf[32]={0x97,0x83,0x7d,0x4a,0x67,0xaf,0xd6,0x1f,0xec,0xad,0x08,0x23,0x04,0x18,0x05,0xcb,0x8f,0xd6,0xc6,0xbf,0x6f,0xfc,0x4c,0xfb,0xd0,0x3e,0x55,0x6f,0x6c,0xd1,0x0c,0xf4};
        static constexpr unsigned char expectedSolo[32]={0x84,0xa8,0x74,0xdb,0xf8,0xf0,0xa6,0x6e,0x78,0x61,0x98,0x3f,0xe4,0x55,0xc7,0x80,0x5f,0xb0,0xb4,0x11,0x68,0x34,0xaf,0xcf,0x53,0x17,0xf5,0x44,0x97,0xb4,0x69,0xd3};
        static constexpr unsigned char expectedLink[32]={0xea,0x55,0xb8,0xa5,0xf4,0x7b,0xa3,0xa5,0x19,0xbb,0xff,0xd4,0x3a,0xd5,0x3c,0xf4,0x6a,0x0c,0xa1,0x41,0x42,0xb6,0x59,0xd8,0xbd,0xfe,0xc3,0xe7,0x0a,0x30,0xbb,0xe9};
        if(image!=INVALID_HANDLE_VALUE || guest!=INVALID_HANDLE_VALUE)return false;
        image=CreateFileW(elf,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(!matches(image,expectedElf))return false;
        guest=CreateFileW(module,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        return matches(guest,pair?expectedLink:expectedSolo);
    }
};

struct CbrOutputSession {
    CbrOutputIdentity identity;
    explicit CbrOutputSession(const wchar_t* module) {
        if(cbrOutputsRequested && (std::getenv("CBR_EVENT_TRACE") || !identity.verify(L"CBR2.elf",module,cbrSide!=0))) {
            cbrOutputsRequested=false;
            std::fputs("[CBR output] Disabled for diagnostic trace or unverified game files.\n",stderr);
        }
    }
    ~CbrOutputSession(){cbrOutputEndVerified();}
};
static void setupCobra(bool test) {
    namespace fs = std::filesystem;
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    fs::current_path(fs::path(path).parent_path());
    // Never inherit a TC4 chapter, cabinet or networking session.
    for (const char* k : {"TC4_LINK_ID","TC4_LINK_LOCAL","TC4_LINK_SIDE","TC4_LOCAL_BINDINGS",
            "VPN3_IOPRP_PROBE","VPN3_TEST_KEEP_LIVES","VPN3_TEST_CHAPTER","VPN3_PRACTICE_CHAPTER",
            "VPN3_PRACTICE_ENTRY","VPN3_FREE_PLAY","VPN3_CABINET_OUTPUTS"}) _putenv_s(k,"");
    auto option=[](const char* name) {
        const auto v=std::getenv(name);return v && !std::strcmp(v,"1");
    };
    const bool practice=!cbrSide && option("CBR_PRACTICE");
    if(practice)_putenv_s("CBR_CARD_FILE","");
    std::string base;
    if(cbrSide) {
        base="duo/p"+std::to_string(cbrSide)+"/";
        fs::create_directories(base+"cache");
        fs::create_directories(base+"mc1");
        fs::copy("mc0",base+"mc0",fs::copy_options::recursive|fs::copy_options::skip_existing);
        if(fs::is_regular_file("mc0.ps2"))
            fs::copy_file("mc0.ps2",base+"mc0.ps2",fs::copy_options::skip_existing);
        for(auto key:{"CBR_GYRO","TC4_LINK_INPUT","VPN3_RAW_INPUT"})_putenv_s(key,"");
        const auto cards=std::getenv("CBR_PAIR_CARDS");
        if(!cards||std::strcmp(cards,"1")) _putenv_s("CBR_CARD_FILE","");
    }
    if(!test){
        // A private desktop QA session observes transport ticks as they arrive.
        // freopen_s denies all readers for the lifetime of the process.
#pragma warning(push)
#pragma warning(disable:4996)
        std::freopen((base+"play.log").c_str(),"w",stdout);
        std::freopen((base+"play-errors.log").c_str(),"w",stderr);
#pragma warning(pop)
        if(cbrSide && std::getenv("CBR_PAIR_TRACE"))std::setvbuf(stderr,nullptr,_IONBF,0);
    }
    for (auto item: {"CBR2.elf","disk.chd","vpn3-guest.dll","mc0/IOPRP","rom0/DAEMON","chdr.dll"}) {
        if(!fs::is_regular_file(item)) throw std::runtime_error(std::string("Saknad fil: ")+item);
    }
    std::ifstream disk("disk.chd",std::ios::binary);
    unsigned char sha[20]{};
    const unsigned char expected[]={0x4e,0xd1,0x1b,0xaa,0xef,0x9e,0xa5,0x1a,0xfb,0xa7,0x23,0x90,0xe3,0x63,0xc1,0x9d,0xf2,0x19,0x84,0xd6};
    // CHD v5 raw Data SHA1, independent of compression and metadata.
    const unsigned char extended[]={0xd3,0x3b,0x40,0xc4,0x4c,0x3f,0x47,0xdf,0x60,0x2e,0xae,0x14,0xd7,0x99,0x02,0x4e,0xc7,0xa7,0x94,0x7a};
    disk.seekg(64);
    if(!disk.read(reinterpret_cast<char*>(sha),20) ||
       (std::memcmp(sha,expected,20) && std::memcmp(sha,extended,20)))
        throw std::runtime_error("Fel CHD-fil.");
    auto set=[](const std::string& k,const std::string& v){_putenv_s(k.c_str(),v.c_str());};
    auto local=[&](const std::string& k,const std::string& v){set(k,fs::absolute(v).string());};
    // Environment shared by the interactive launch and automated controller tests.
    for (auto k: {"VPN3_PLAY","TC4_TEST_INET_BACKOFF","TC4_TEST_ORIGINAL_FILEIO","TC4_TEST_ARCADE_IO",
      "TC4_SUPER_SYSTEM256","TC4_TEST_KZVU0","PS2X_VU1_KZVU","TC4_TEST_SHARE_VU1","PS2X_VIF1_THREAD",
      "PS2X_VIF1_SHARE_VU_RAM","PS2X_KZGS","VPN3_VSYNC"}) set(k,"1");
    for (auto k: {"VPN3_HD_UI","VPN3_ARCADE_SAFE","VPN3_GUIDE_FOCUS"}) set(k,"0");
    set("VPN3_ASPECT_RATIO","4:3");
    local("VPN3_PAUSE_SETTINGS","cobra.ini"); local("VPN3_SCREENSHOT_DIR","screenshots");
    local("VPN3_DAEMON_IRX","rom0/DAEMON"); local("TC4_TEST_HDD","disk.chd");
    local("TC4_TEST_CHDR","chdr.dll"); local("PS2X_KZGS_CACHE","cache");
    local("PS2X_KZGS_RESOURCES","resources");local("VPN3_ARCADE_SRAM",test?"qa/sram.bin":practice?"practice-sram.bin":"sram.bin");
    set("VPN3_RESOLUTION","720p"); set("VPN3_WINDOW_MODE","0"); set("VPN3_AF","16");
    bool hideSecond=false,explicitSecond=false;
    set("CBR_LATENCY_METER","0");
    set("VPN3_P2_SIGHT","red-square");
    set("VPN3_P2_SIGHT_SIZE","100");set("VPN3_P2_SIGHT_THICKNESS","100");
    set("VPN3_VOLUME_MASTER","75"); set("VPN3_SIGHT","standard");
    const char* crt[]={"off","arcade","soft","sharp","royale","sd","dx"};
    if(!test){set("CBR_OUTPUT_FPS","60");set("CBR_LOW_LATENCY","0");}
    bool fastCores=true, preferGame=true, wide=false, ultra=false, hud=false, hideSight=false;
    if(!test)set("CBR_JAPANESE","0");
    std::ifstream settings("cobra.ini");
    for(std::string line;std::getline(settings,line);){
        auto pos=line.find('=');
        if(pos==std::string::npos) continue;
        auto name=line.substr(0,pos), value=line.substr(pos+1);
        std::transform(name.begin(),name.end(),name.begin(),[](unsigned char c){return char(std::toupper(c));});
        if(name.empty()||name.size()>48||value.size()>48||name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=std::string::npos) continue;
        if(name=="PERFORMANCE_CORES")fastCores=value!="0";
        else if(name=="PREFER_GAME")preferGame=value!="0";
        else if(name=="COBRA_WIDE"){ultra=value=="2";wide=ultra || value=="1";}
        else if(name=="COBRA_JAPANESE")set("CBR_JAPANESE",value=="1"?"1":"0");
        else if(name=="COBRA_HUD")hud=value=="1";
        else if(name=="COBRA_OUTPUT_FPS")set("CBR_OUTPUT_FPS",value);
        else if(name=="COBRA_LOW_LATENCY")set("CBR_LOW_LATENCY",value=="1"?"1":"0");
        else if(name=="COBRA_P2_HIDE_SIGHT"){hideSecond=value=="1";explicitSecond=true;}
        else if(name=="COBRA_LATENCY_METER")set("CBR_LATENCY_METER",value=="1"?"1":"0");
        else if(name=="COBRA_HIDE_SIGHT")hideSight=value=="1";
        else if(name=="COBRA_OUTPUTS")cbrOutputsRequested=value=="1" && !test &&
            !std::getenv("TC4_LINK_WINDOW_TEST") && !std::getenv("CBR_PAIR_TRACE");
        else if(name=="RESOLUTION" || name=="SIGHT" || name=="P2_SIGHT") set("VPN3_"+name,value);
        else if(name=="AA") set("VPN3_AA",value=="1"?"fxaa":"off");
        else if(name=="CRT") set("VPN3_CRT",crt[std::clamp(std::atoi(value.c_str()),0,6)]);
        else if(name=="BORDER") set("VPN3_SINDEN_BORDER",value);
        else if(name=="MASTER"||name=="MUSIC"||name=="VOICE"||name=="EFFECTS") set("VPN3_VOLUME_"+name,value);
        else if(name=="SHOOT"||name=="RELOAD"||name=="COIN"||name=="START"||name=="FULLSCREEN"||name=="SCREENSHOT") set("VPN3_BIND_"+name,value);
        else if(name=="WINDOW_MODE" || name=="VSYNC" || name=="AF" || name=="SHOW_FPS" || name=="SENSITIVITY" || name=="PLAYER_MODE"
            || name=="SIGHT_SIZE" || name=="SIGHT_THICKNESS" || name.rfind("MOUSE_AIM_OFFSET_",0)==0 || name.rfind("P1_",0)==0 || name.rfind("P2_",0)==0 || name.rfind("KEYS_",0)==0) set("VPN3_"+name,value);
    }
    if(cbrSide){
        local("VPN3_PAUSE_SETTINGS",base+"local.ini");
        local("VPN3_SCREENSHOT_DIR",base+"screenshots");
        local("PS2X_KZGS_CACHE",base+"cache");
        local("VPN3_ARCADE_SRAM",base+"sram.bin");
        if(option("CBR_PAIR_LAN")){
            // One local mouse/controller for each cabinet, even on side B.
            // Retain the saved solo controls, calibration, resolution and mix.
            set("TC4_LINK_INPUT","");
            set("VPN3_VSYNC","1");
            std::fprintf(stderr,"[CBR LAN] P%d with local controls\n",cbrSide);
        } else {
            set("VPN3_RESOLUTION",option("CBR_PAIR_HD")?"1080p":"720p");set("VPN3_WINDOW_MODE","2");
            set("VPN3_PLAYER_MODE","0");set("VPN3_CRT","off");set("VPN3_AA","off");
            const auto pairPreset=std::getenv("CBR_PAIR_INPUT");
            set("VPN3_SINDEN_BORDER",pairPreset && !std::strcmp(pairPreset,"ss")?"100":"0");
            set("VPN3_VSYNC","1");
            for(auto key:{"SHOOT","RELOAD","START","COIN","SCREENSHOT","FULLSCREEN"})set(std::string("VPN3_BIND_")+key,"");
            for(auto key:{"X","Y"})set(std::string("VPN3_MOUSE_AIM_OFFSET_")+key,"0");
            if(cbrSide==2 && !option("CBR_PAIR_SOUND"))set("VPN3_VOLUME_MASTER","0");
            // Retain P1 and P2 controller mappings configured in the solo pause menu.
            cobraPairInput();
        }
    }
    if(!cbrSide && option("CBR_CABINET"))set("VPN3_WINDOW_MODE","0");
    const auto border=std::getenv(cbrSide==2?"CBR_FRAME2":"CBR_FRAME1");
    if(border)set("VPN3_SINDEN_BORDER",border);
    set("CBR_ULTRAWIDE",ultra && !cbrSide?"1":"");
    set("CBR_WIDE",wide && !cbrSide?"1":"");
    set("CBR_HUD",hud?"1":"");
    if(!explicitSecond)hideSecond=hideSight;
    set("CBR_P2_HIDE_SIGHT",hideSecond?"1":"0");
    if(cbrSide==2){
        // Linked cabinets each render the local gun in renderer slot zero.
        for(const auto key:{"SIGHT","SIGHT_SIZE","SIGHT_THICKNESS"}){
            auto v=std::getenv((std::string("VPN3_P2_")+key).c_str());
            if(v)set(std::string("VPN3_")+key,std::string(v));
        }
        hideSight=hideSecond;
    }
    set("CBR_HIDE_SIGHT",hideSight?"1":"");
    std::fprintf(stderr,"[CBR aim] player=%d style=%s size=%s thickness=%s hidden=%d meter=%d\n",cbrSide==2?2:1,
       std::getenv("VPN3_SIGHT"),std::getenv("VPN3_SIGHT_SIZE")?std::getenv("VPN3_SIGHT_SIZE"):"100",
       std::getenv("VPN3_SIGHT_THICKNESS")?std::getenv("VPN3_SIGHT_THICKNESS"):"100",int(hideSight),int(option("CBR_LATENCY_METER")));
    if(fastCores)cobraPreferPerformanceCores();
    // AboveNormal only for our process. Do not override a user-selected
    // priority, change process-wide power settings or apply it system wide.
    if(preferGame && GetPriorityClass(GetCurrentProcess())==NORMAL_PRIORITY_CLASS &&
        SetPriorityClass(GetCurrentProcess(),ABOVE_NORMAL_PRIORITY_CLASS))
        std::fputs("[CBR] Priority AboveNormal\n",stderr);
}
extern "C" int cbrSinglePulse(int player);
// Main thread only. Debounce desktop changes, avoiding any global display state.
extern "C" int cbrMonitorTick(void* handle,int mode){
    HWND w=static_cast<HWND>(handle);
    if(!w)return 0;
    static const int key=[](){auto v=getenv("CBR_QUIT_KEY");return v?atoi(v):0;}();
    static bool armed=false;
    if(key && GetForegroundWindow()==w){
        if(!(GetAsyncKeyState(key)&0x8000))armed=true;
        else if(armed)return -1;
    }
    static ULONGLONG next=0;
    const auto now=GetTickCount64();
    if(now<next)return 0;
    next=now+350;
    static HMONITOR last=nullptr;
    static RECT prev{};
    static bool asleep=false;
    static bool pending=false;
    static ULONGLONG changed=0;
    auto h=MonitorFromWindow(w,MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    if(!h||!GetMonitorInfoW(h,&info)||IsIconic(w)){asleep=true;return 0;}
    RECT rect=info.rcMonitor,client{};
    if(!GetClientRect(w,&client)||client.right<1||client.bottom<1){asleep=true;return 0;}
    if(!last||last!=h||!EqualRect(&rect,&prev)||asleep){
        pending=last!=nullptr||asleep;
        changed=now;last=h;prev=rect;asleep=false;
    }
    if(!pending || now-changed<450)return 0;
    pending=false;
    if(mode==0)SetWindowPos(w,nullptr,rect.left,rect.top,rect.right-rect.left,rect.bottom-rect.top,SWP_NOZORDER|SWP_NOACTIVATE);
    else if(mode==2&&!MonitorFromWindow(w,MONITOR_DEFAULTTONULL))
        SetWindowPos(w,nullptr,info.rcWork.left,info.rcWork.top,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    return 1;
}
int main(int argc, char** argv) {
    if(argc>1) return cobraLaunch(argc,argv);
    bool test=std::getenv("VPN3_HIDDEN_PROBE")!=nullptr;
    try {cobraPairInit();} catch(...) {return 6;}
    HANDLE lock=CreateMutexW(nullptr,FALSE,cbrSide==1?L"Local\\CobraCBR2WorldA":cbrSide==2?L"Local\\CobraCBR2WorldB":test?L"Local\\CobraCBR2WorldProbe":L"Local\\CobraCBR2World");
    if(lock && GetLastError()==ERROR_ALREADY_EXISTS) return 4;
    try {
        if(!test && !cbrSide && std::getenv("CBR_SINGLE_PULSE")){
            const auto arg=std::getenv("CBR_SINGLE_PULSE");
            return cbrSinglePulse(!strcmp(arg,"P1")?1:!strcmp(arg,"P2")?2:0);
        }
        setupCobra(test);
        char game[]="CBR2.elf";
        char *args[]={argv[0],game,nullptr};
        int rc=cobraLaunch(2,args);
        if(cbrControl)cbrControl(2);
        if(rc && !test && !cbrSide) MessageBoxW(nullptr,L"Game startup failed. See play-errors.log.",L"Cobra The Arcade",MB_ICONERROR);
        return rc;
    } catch (const std::exception& e) {
        if(!test && !cbrSide) MessageBoxA(nullptr,e.what(),"Cobra The Arcade",MB_ICONERROR);
        return 2;
    }
}

static int cobraLaunch(int argc, char **argv)
{
    const auto modulePath = std::filesystem::current_path() / (cbrSide ? L"cbrpair.dll" : L"vpn3-guest.dll");
    const HMODULE module = LoadLibraryExW(modulePath.c_str(), nullptr,
                                         LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!module)
    {
        std::fprintf(stderr, "Could not load the locally compiled guest (Win32 %lu).\n", GetLastError());
        return 2;
    }

    if(cbrSide) {
        cbrControl=reinterpret_cast<int(*)(int)>(GetProcAddress(module,"cbrPairControl"));
        if(!cbrControl)return 2;
    }
    if (cbrcard::enabled()) {
        using SetDevice = void (*)(int (*)(uint8_t*, uint32_t));
        auto setDevice = reinterpret_cast<SetDevice>(GetProcAddress(module, "cbrAttachCard"));
        if (!setDevice) {
            std::fputs("[CBR card] guest has no card support\n",stderr);
            return 2;
        }
        setDevice(cbrcard::exchange);
        std::fputs("[CBR card] reader ready\n",stderr);
    }
    // Touch only mapped code and read-only sections before the first timed field.
    // Prefetch is advisory. No locked pages or background I/O in the hot path.
    if (!cbrSide) {
        struct Range { void* start; SIZE_T bytes; };
        using Prefetch = BOOL (WINAPI*)(HANDLE, ULONG_PTR, Range*, ULONG);
        auto prefetch=reinterpret_cast<Prefetch>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"PrefetchVirtualMemory"));
        MEMORYSTATUSEX stats{}; stats.dwLength=sizeof(stats);
        SIZE_T bytes=0;
        if(prefetch && GlobalMemoryStatusEx(&stats) && stats.ullAvailPhys>512ull*1024*1024) {
            for(HMODULE image : {GetModuleHandleW(nullptr),module}){
                if(!image)continue;
                auto base=reinterpret_cast<unsigned char*>(image);
                auto dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
                auto nt=reinterpret_cast<const IMAGE_NT_HEADERS*>(base+dos->e_lfanew);
                auto section=IMAGE_FIRST_SECTION(nt);
                for(unsigned idx=0;idx<nt->FileHeader.NumberOfSections;++idx,++section){
                    const auto flags=section->Characteristics;
                    if(!(flags&IMAGE_SCN_MEM_READ) || flags&(IMAGE_SCN_MEM_DISCARDABLE|IMAGE_SCN_MEM_WRITE))continue;
                    const auto size=section->Misc.VirtualSize;
                    if(!size || size>64u*1024*1024 || section->VirtualAddress>nt->OptionalHeader.SizeOfImage ||
                       size>nt->OptionalHeader.SizeOfImage-section->VirtualAddress)continue;
                    Range part{base+section->VirtualAddress,size};
                    if(prefetch(GetCurrentProcess(),1,&part,0))bytes+=size;
                }
            }
        }
        if(std::getenv("PS2X_PERF_LOG"))std::fprintf(stderr,"[CBR startup] prefetch_bytes=%zu\n",bytes);
    }

    if(!cbrSide)cbrWarmFilms();
    const FARPROC entry = GetProcAddress(module, "vpn3AttachGuest");
    const auto attach = reinterpret_cast<Vpn3AttachGuest>(entry);
    Vpn3GuestTable table{};
    if (!attach || !attach(&guestApi, &table) || !table.functions || table.base % 4u ||
        table.base < g_ps2RecompiledFunctionTableBase || table.end > g_ps2RecompiledFunctionTableEnd ||
        table.end <= table.base || (table.end - table.base) / 4u != table.count)
    {
        std::fputs("The guest module does not match this runtime.\n", stderr);
        return 3;
    }
    const size_t offset = (table.base - g_ps2RecompiledFunctionTableBase) / 4u;
    std::memcpy(g_ps2RecompiledFunctionTable + offset, table.functions, table.count * sizeof(GuestFunction));
    std::fprintf(stderr, "Loaded local guest module (%u address slots).\n", table.count);
    CbrOutputSession outputSession(modulePath.c_str());
    return vpn3RuntimeMain(argc, argv);
}

extern "C" void cobraCardKey(bool insert) {
    if (cbrcard::enabled()) {
        if (insert) cbrcard::insert(); else cbrcard::eject();
    }
}
