extern "C" int cbrMonitorTick(void*,int);
extern "C" bool cbrOutputEnabled();
extern "C" void cbrOutputShot();
extern "C" void cobraCardKey(bool);
#include "cobra/aim.hpp"
extern "C" int cobraPairSide();
extern "C" int cobraPairStep(void*,int);
extern "C" bool cobraPairKey(unsigned);
#include "ps2_runtime.h"
#include "tc4_gif_capture.inl"
#include "tc4_street_textures.inl"
#include "../../../tc4_shoot_button.h"
#include "ps2_log.h"
#include "ps2_stubs.h"
#include "ps2_syscalls.h"
#include "game_overrides.h"
#include "ps2_runtime_macros.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/ee_scheduler.h"
#include "runtime/vpn3_aim.h"
#include "runtime/vpn3_aspect.h"
#include "tc4_aim.h"
#include "cobra/cbr_wide.hpp" // 2a30178ffa7a9ed53c6c38455c96ee453446b86aadae1dc513b560fbe4dbd63a

struct TC4Input {
    double x=0, y=0;
    unsigned held=0, pressed=0, physical=0, rawPressed=0;
    int setup=0;
    bool active=false, pointer=false, connected=false;
};
#ifndef TC4_INPUT_IMPL
extern "C" __declspec(dllimport) void tc4poll(void*,int,int,const int*,const unsigned*,TC4Input*);
extern "C" __declspec(dllimport) void tc4testpoll(void*,int,int,int,const int*,const unsigned*,TC4Input*);
#endif
#include "cobra/gyro_adapter.inl" // 2a74d3aababee87bdbe347851afa2525cfcf1964a9ba3ab39644c6b3d93584dc
#include "ThreadNaming.h"
#include "Kernel/Stubs/Audio.h"
#include "Kernel/Stubs/GS.h"
#include "Kernel/Stubs/MPEG.h"
#include "ps2_host_backend.h"
#include "ps2_iop_host.h"
#include "ps2_vif1_worker.h"
#include "ps2_audio_stream.h"
#include "ps2x/iop/iop_subsystem.h"

#ifdef _WIN32
#include "ps2x/iop/vpn3_cabinet_state.h"
#include "vpn3_cabinet_outputs.h"
#endif

#ifdef PS2X_HAVE_KZVU
#include "kzvu.h"
#include "cobra/fingerprint.hpp" // f6c55bfe2e3a0ebde6e59f575d77362aa6737a52a447e79d2400c9054e02725f
#include "cobra/native.hpp" // 0313659efd2a6e98551a393303bfcac1e0c7a8735ff3b7ddb73dbd8719464bae
#include "cobra/bridge.inl" // dc96a4685b5f36abb6794444c777ac0d40513c970e44e1bfce3a9abe15fa9e59
#endif
#ifdef PS2X_HAVE_KZGS
#include "runtime/gs/gs_kzgs_backend.h"
#include "runtime/vpn3_resolution.h"
#include "kzgs.h"
#include "tc4_pause.h"
// Local overrides are per binding group. Do not copy display/audio settings,
// controller selection, or the cabinet identity across windows or into LAN.
#include <charconv>
#include <tuple>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <chrono>
#include <algorithm>

namespace tc4bindings {
using Values = std::map<std::string,int>;
inline Values read(const std::filesystem::path& path) {
    Values values;
    std::ifstream in(path);
    for (std::string line; std::getline(in,line);) {
        if (line.starts_with("\xef\xbb\xbf")) line.erase(0,3);
        auto sep=line.find('=');
        if (sep==std::string::npos) continue;
        int n=0;
        auto end=line.data()+line.size();
        auto result=std::from_chars(line.data()+sep+1,end,n);
        if(result.ec==std::errc{} && result.ptr==end) values[line.substr(0,sep)]=n;
    }
    return values;
}
}
// CBR2 World service panel. This word is sampled by JVS command 0x20.
#include <atomic>
#include <array>
namespace cbrpanel {
static std::atomic<unsigned> bits{0};
constexpr unsigned test=0x800000u;
constexpr unsigned mask[]={0x40,0x02,0x20,0x10}; // Service, Enter, Up, Down
static bool enabled(){
    static const bool solo=!std::getenv("CBR_PAIR_SIDE") && !std::getenv("CBR_PRACTICE");
    return solo;
}
static const auto& keys(){
    static const auto codes=[](){
        std::array<int,3> defaults{291,292,293}, result=defaults;
        const auto* path=std::getenv("VPN3_PAUSE_SETTINGS");
        if(!path)return defaults;
        auto map=tc4bindings::read(path);
        unsigned i=0;
        for(auto name:{"cobra_test_key","cobra_service_key","cobra_enter_key"}){
            int f=map[name];
            if((f>=1 && f<=4) || (f>=8 && f<=10))result[i]=289+f;
            ++i;
        }
        if(result[0]==result[1] || result[0]==result[2] || result[1]==result[2])return defaults;
        return result;
    }();
    return codes;
}
static bool reserved(int k){
    return k>=290 && k<=299 && enabled() && std::find(keys().begin(),keys().end(),k)!=keys().end();
}
static bool active(){return (bits.load(std::memory_order_relaxed)&test)!=0;}
template<class Read>
static void poll(unsigned long long frame,bool focus,Read down){
    if(!enabled())return;
    static bool held=false;
    static unsigned long long until[4]{};
    unsigned word=bits.load(std::memory_order_relaxed)&test;
    const auto& k=keys();
    const bool key=focus && down(k[0]);
    if(key && !held){
        word^=test;
        std::fprintf(stderr,"[CBR cabinet] test %s\n",word?"on":"off");
    }
    held=key;
    const int codes[]={k[1],k[2],265,264};
    for(int i=0;i<4;i++){
        if(!focus || (i!=0 && !(word&test)))until[i]=0;
        else if(down(codes[i]))until[i]=frame+3;
        if(until[i]>frame)word|=mask[i];
    }
    bits.store(word,std::memory_order_relaxed);
}
}
extern "C" unsigned cbrCabinetSwitches(){return cbrpanel::bits.load(std::memory_order_relaxed);}

namespace tc4bindings {
template<class Keys>
void loadGroup(const Values& v,const std::string& prefix,Keys& keys,bool pad=false,bool keyboard=false) {
    auto next=keys;
    for(size_t i=0;i<next.size();++i) {
        auto it=v.find(prefix+(pad?vpn3::padBindings[i].id+3:vpn3::controlBindings[i].id));
        if(it!=v.end()) next[i]=it->second;
        int key=next[i];
        if(pad) {
            if(key<0 || key>=vpn3::padButtonCount || key==14) return;
            if(!key) continue;
        } else if((!vpn3::validBinding(key) || cbrpanel::reserved(key) || (key>=294 && key<=296)) || (keyboard && (key<0 || (key>=262 && key<=265)))) return;
        if(std::find(next.begin(),next.begin()+i,key)!=next.begin()+i) return;
    }
    keys=next;
}
inline void refresh(KzgsPauseSettings& s) {
    if(!s.localProfiles) return;
    auto values=read(std::getenv("TC4_LOCAL_BINDINGS"));
    loadGroup(values,"p1.mouse.",s.keysFor(false,false));
    loadGroup(values,"p2.mouse.",s.keysFor(true,false));
    loadGroup(values,"p2.keyboard.",s.keysFor(true,true),false,true);
    loadGroup(values,"p1.pad.",s.p1Buttons,true);
    loadGroup(values,"p2.pad.",s.p2Buttons,true);
}
inline void init(KzgsPauseSettings& s) {
    const char* file=std::getenv("TC4_LOCAL_BINDINGS");
    if(!file || !*file) return;
    s.localProfiles=true;
    const auto base=std::filesystem::path(file).parent_path();
    const auto other=base/(s.secondCabinet?"link-local-1":"link-local-2")/"tc4-settings.ini";
    auto values=read(other);
    if(s.secondCabinet && values.empty()) values=read(base/"local-play"/"tc4-settings.ini");
    if(!s.secondCabinet) {
        // Match the launcher's migration of the old shared coin/start keys.
        if(!values.contains("keys_start")) {
            for(auto [name,oldKey,newKey]: {std::tuple{"coin",53,54},std::tuple{"start",257,50}}) {
                if(values.contains(name) && values[name]!=oldKey) continue;
                bool taken=false;
                for(auto& action:vpn3::controlBindings)
                    if(values.contains(action.id) && values[action.id]==newKey) taken=true;
                if(!taken) values[name]=newKey;
            }
        }
        loadGroup(values,"keys_",s.peerKeyboard,false,true);
        loadGroup(values,"p2_",s.p2Buttons,true);
    } else loadGroup(values,"p1_",s.p1Buttons,true);
    loadGroup(values,"",s.peerPointer);
    refresh(s);
}
inline bool save(KzgsPauseSettings& current, KzgsPauseSettings& saved) {
    if(!current.localProfiles) return true;
    const std::filesystem::path file(std::getenv("TC4_LOCAL_BINDINGS"));
    Values values;
    bool changed=false;
    auto group=[&](const std::string& prefix,const auto& now,const auto& old,bool pad=false) {
        if(now==old) return;
        if(!changed) values=read(file);
        changed=true;
        for(size_t i=0;i<now.size();++i)
            values[prefix+(pad?vpn3::padBindings[i].id+3:vpn3::controlBindings[i].id)]=now[i];
    };
    group("p1.mouse.",current.keysFor(false,false),saved.keysFor(false,false));
    group("p2.mouse.",current.keysFor(true,false),saved.keysFor(true,false));
    group("p2.keyboard.",current.keysFor(true,true),saved.keysFor(true,true));
    group("p1.pad.",current.p1Buttons,saved.p1Buttons,true);
    group("p2.pad.",current.p2Buttons,saved.p2Buttons,true);
    if(!changed) return true;
    auto tmp=file;
    tmp+="."+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())+".tmp";
    std::ofstream out(tmp);
    for(auto& [key,value]:values) out<<key<<'='<<value<<'\n';
    out.close();
    std::error_code ec;
    if(out) std::filesystem::rename(tmp,file,ec);
    if(!out || ec) {
        std::filesystem::remove(tmp,ec);
        std::fprintf(stderr,"[TC4] Could not save local controls\n");
        return false;
    }
    saved=current;
    return true;
}
}

namespace tc4bindings {
// In Link each cabinet stores its own sight as the primary one.
// Read P2's visual calibration once per test without touching the Solo profile.
struct TestSight {
    int style=vpn3::RedSquareSight,size=100,thickness=100,dx=0,dy=0;
    void load(const KzgsPauseSettings& s){
        style=s.p2Sight; size=s.sightSize[1]; thickness=s.sightThickness[1];
        if(!s.localProfiles)return;
        auto path=std::filesystem::path(std::getenv("TC4_LOCAL_BINDINGS")).parent_path()/"link-local-2"/"tc4-settings.ini";
        auto values=read(path);
        auto get=[&](const char* key,int fallback,int lo,int hi){
            auto it=values.find(key);
            return it==values.end()?fallback:std::clamp(it->second,lo,hi);
        };
        size=get("sight_size",size,50,vpn3::maxSightSize);
        thickness=get("sight_thickness",thickness,50,vpn3::maxSightThickness);
        dx=get("mouse_aim_offset_x",0,-vpn3::maxMouseAimOffset,vpn3::maxMouseAimOffset);
        dy=get("mouse_aim_offset_y",0,-vpn3::maxMouseAimOffset,vpn3::maxMouseAimOffset);
        std::ifstream input(path);
        for(std::string line;std::getline(input,line);)
            if(line.starts_with("sight="))
                for(int i=0;i<int(vpn3::sights.size());++i)
                    if(vpn3::sights[i]==std::string_view(line).substr(6))style=i;
    }
};
}

#include "../../../royale/tc4_ui.h"
#include "../../../tc4_guide.h"
#include "../../../royale/tc4_crt.h"
#include "vpn3_lightgun_frame.h"
#if defined(_WIN32)
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "vpn3_raw_mouse.h"
#endif
#endif
#include "vpn3_desktop.h"
#ifdef VPN3_LOCAL_BOSS_RECIPES
#include "boss_setup_file.h"
#else
#include "vpn3_boss_practice.h"
#endif
#include "vpn3_practice_records.h"
#if defined(PS2X_HAVE_KZVU) || defined(PS2X_HAVE_KZGS)
void ps2xUseLocalAssertionHandler() noexcept;
#endif

#include <iostream>
#include <stdexcept>
#include <fstream>
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <chrono>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <unordered_map>
#include <sstream>

namespace ps2_stubs
{
    void resetSifState();
}

namespace ps2x::iop::detail
{
    void setVpn3EffectsVolume(int percent);
}

#define ELF_MAGIC 0x464C457F // "\x7FELF" in little endian
#define ET_EXEC 2            // Executable file
#define EM_MIPS 8            // MIPS architecture
#define PT_LOAD 1            // Loadable segment

static constexpr int FB_WIDTH = 640;
static constexpr int FB_HEIGHT = 512;
static constexpr int DEFAULT_DISPLAY_HEIGHT = 448;
static constexpr uint32_t DEFAULT_FB_SIZE = FB_WIDTH * FB_HEIGHT * 4;
static constexpr uint32_t DEFAULT_FB_ADDR = (PS2_RAM_SIZE - DEFAULT_FB_SIZE - 0x10000u);

static uint32_t readVpn3Word(const uint8_t *rdram, uint32_t address)
{
    uint32_t value = 0u;
    const uint32_t offset = address & PS2_RAM_MASK;
    if (offset <= PS2_RAM_SIZE - sizeof(value))
        std::memcpy(&value, rdram + offset, sizeof(value));
    return value;
}

namespace
{
#ifdef PS2X_HAVE_KZGS
    int vpn3SightFromEnvironment(const char *variable, int fallback)
    {
        if (const char *sight = std::getenv(variable))
        {
            const auto match = std::find(vpn3::sights.begin(), vpn3::sights.end(), sight);
            if (match != vpn3::sights.end())
                return static_cast<int>(match - vpn3::sights.begin());
        }
        return fallback;
    }

    KzgsPauseSettings vpn3PauseSettingsFromEnvironment(const std::array<int, vpn3::ControlCount> &bindings)
    {
        const char *aa = std::getenv("VPN3_AA");
        const int af = vpn3::setting("VPN3_AF", 0, 0, 16);
        KzgsPauseSettings settings{vpn3::setting("VPN3_VOLUME_MASTER", 100, 0, 400),
                vpn3::setting("VPN3_VOLUME_MUSIC", 100, 0, 100),
                vpn3::setting("VPN3_VOLUME_VOICE", 100, 0, 100),
                vpn3::setting("VPN3_VOLUME_EFFECTS", 100, 0, 100),
                vpn3::arcadeCrtSetting().load(std::memory_order_relaxed), aa && std::string_view(aa) == "fxaa",
                af == 2 || af == 4 || af == 8 || af == 16 ? af : 0,
                vpn3::lightgunBorderStrength(), vpn3::setting("VPN3_SHOW_FPS", 0, 0, 1) != 0};
        settings.resolution = static_cast<int>(&vpn3::selectedResolution() - vpn3::resolutions.data());
        int lastMode = vpn3::MouseAndController;
#ifdef _WIN32
        lastMode = vpn3::RawRelative;
#endif
        settings.playerMode = vpn3::setting("VPN3_PLAYER_MODE", vpn3::Automatic, vpn3::Automatic, lastMode);
        settings.hdUI = false;
        settings.arcadeSafe = false;
        settings.guideFocus = false;
        settings.vsync = vpn3::setting("VPN3_VSYNC", 0, 0, 1) != 0;
        settings.sight = vpn3SightFromEnvironment("VPN3_SIGHT", 0);
        settings.p2Sight = vpn3SightFromEnvironment("VPN3_P2_SIGHT", 2);
        settings.sightSize = {vpn3::setting("VPN3_SIGHT_SIZE", 100, 50, vpn3::maxSightSize),
                              vpn3::setting("VPN3_P2_SIGHT_SIZE", 100, 50, vpn3::maxSightSize)};
        settings.sightThickness = {vpn3::setting("VPN3_SIGHT_THICKNESS", 100, 50, vpn3::maxSightThickness),
                                   vpn3::setting("VPN3_P2_SIGHT_THICKNESS", 100, 50, vpn3::maxSightThickness)};
        settings.mouseAimOffsetX = vpn3::setting("VPN3_MOUSE_AIM_OFFSET_X", 0, -vpn3::maxMouseAimOffset, vpn3::maxMouseAimOffset);
        settings.mouseAimOffsetY = vpn3::setting("VPN3_MOUSE_AIM_OFFSET_Y", 0, -vpn3::maxMouseAimOffset, vpn3::maxMouseAimOffset);
        settings.secondCabinet = false;
        settings.keyboardOnly = std::getenv("TC4_LINK_INPUT") && *std::getenv("TC4_LINK_INPUT")=='k';
        for (auto *buttons : {&settings.p1Buttons,&settings.p2Buttons}) {
            uint32_t usedButtons=0;
            for (size_t i=0;i<buttons->size();++i) {
                std::string name=vpn3::padBindings[i].environment;
                if(buttons==&settings.p1Buttons)name[6]='1';
                int key=vpn3::setting(name.c_str(),0,0,vpn3::padButtonCount-1);
                if(key!=14 && !(usedButtons & vpn3::padButtonMask(key))){
                    (*buttons)[i]=key;
                    usedButtons |= vpn3::padButtonMask(key);
                }
            }
        }
        auto valid=[](auto keys,bool keyboard){
            std::sort(keys.begin(),keys.end());
            for(int key:keys)
                if((!vpn3::validBinding(key) || cbrpanel::reserved(key) || (key>=294 && key<=296)) || (keyboard && (key<0 || (key>=262 && key<=265))))return false;
            return std::adjacent_find(keys.begin(),keys.end())==keys.end();
        };
        if(valid(bindings,false))settings.bindings=bindings;
        auto extra=settings.extraBindings;
        for(size_t i=0;i<extra.size();++i){
            const auto name=std::string("VPN3_KEYS_")+(vpn3::controlBindings[i].environment+10);
            extra[i]=vpn3::setting(name.c_str(),extra[i],1,348);
        }
        if(valid(extra,true))settings.extraBindings=extra;
        if(settings.keyboardOnly)std::swap(settings.bindings,settings.extraBindings);
        return settings;
    }

    void fitVpn3Window(const vpn3::Resolution &resolution, bool center)
    {
        const int monitor = GetCurrentMonitor();
        const int monitorWidth = GetMonitorWidth(monitor);
        const int monitorHeight = GetMonitorHeight(monitor);
        if (monitorWidth <= 320 || monitorHeight <= 240)
            return;
        const double fit = std::min({1.0, (monitorWidth - 32.0) / resolution.width,
                                     (monitorHeight - 96.0) / resolution.height});
        const int width = static_cast<int>(resolution.width * fit);
        const int height = static_cast<int>(resolution.height * fit);
        const Vector2 position = GetMonitorPosition(monitor);
        SetWindowSize(width, height);
        if (center)
            SetWindowPosition(static_cast<int>(position.x) + (monitorWidth - width) / 2,
                              static_cast<int>(position.y) + (monitorHeight - height) / 2);
    }

    // 0 borderless, 1 monitor fullscreen, 2 decorated window.
    int cbrWindowMode()
    {
        if (std::getenv("TC4_LINK_WINDOW_TEST")) return 2;
        const auto* v = std::getenv("VPN3_WINDOW_MODE");
        if (v && !std::strcmp(v,"1")) return 1;
        if (v && !std::strcmp(v,"2")) return 2;
        return 0;
    }

    void cbrSetWindowMode(int mode)
    {
        if (IsWindowFullscreen()) ToggleFullscreen();
        if (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)) ToggleBorderlessWindowed();
        if (mode == 2) {
            fitVpn3Window(vpn3::selectedResolution(), true);
        } else if (mode == 1) {
            // Enter monitor mode at desktop size, independent of the internal GS resolution.
            const int monitor = GetCurrentMonitor();
            const auto origin = GetMonitorPosition(monitor);
            SetWindowPosition(static_cast<int>(origin.x), static_cast<int>(origin.y));
            SetWindowSize(GetMonitorWidth(monitor), GetMonitorHeight(monitor));
            ToggleFullscreen();
        } else {
            ToggleBorderlessWindowed();
            ClearWindowState(FLAG_WINDOW_TOPMOST);
        }
        const int active = IsWindowFullscreen() ? 1 :
            (IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE) ? 0 : 2);
        std::fprintf(stderr,"[CBR window] requested=%d actual=%d client=%dx%d\n",
                     mode,active,GetScreenWidth(),GetScreenHeight());
    }

    void setVpn3ResolutionTitle(const vpn3::Resolution &resolution)
    {
        const char *gameName = std::getenv("TC4_SUPER_SYSTEM256") ? "Cobra The Arcade World - " : "Vampire Night Export - ";
        const std::string title = std::string(gameName) + resolution.label;
        SetWindowTitle(title.c_str());
    }

    void applyVpn3PauseSettings(const KzgsPauseSettings &settings)
    {
        tc4::musicPercent.store(settings.music, std::memory_order_relaxed);
        tc4::voicePercent.store(settings.voice, std::memory_order_relaxed);
        tc4ui::enabled.store(false);
        tc4::guideFocus.store(false, std::memory_order_relaxed);
        spu2AudioSetMasterVolume(settings.master);
        ps2x::iop::detail::setVpn3EffectsVolume(settings.effects);
        vpn3::arcadeCrtSetting().store(settings.crt, std::memory_order_relaxed);
        vpn3::lightgunBorderSetting().store(settings.border, std::memory_order_relaxed);
        ps2x::hardware_gs::setDisplayOptions(settings.fxaa, settings.af, settings.vsync);
        kzgsSetShowFps(settings.showFps);
    }

    bool saveVpn3PauseSettings(const char *file, const KzgsPauseSettings &settings)
    {
        if (!file || !*file)
            return true;
        const std::filesystem::path destination(file);
        auto temporary = destination;
        temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
        std::ofstream out(temporary, std::ios::trunc);
        out << "master=" << settings.master << '\n' << "music=" << settings.music << '\n'
            << "voice=" << settings.voice << '\n' << "effects=" << settings.effects << '\n'
            << "arcade_safe=" << settings.arcadeSafe << '\n'
            << "hd_ui=" << settings.hdUI << '\n'
            << "guide_focus=" << settings.guideFocus << '\n'
            << "crt=" << settings.crt << '\n' << "aa=" << settings.fxaa << '\n'
            << "af=" << settings.af << '\n' << "border=" << settings.border << '\n'
            << "show_fps=" << settings.showFps << '\n'
            << "vsync=" << settings.vsync << '\n'
            << "resolution=" << vpn3::resolutions[settings.resolution].id << '\n'
            << "sight=" << vpn3::sights[settings.sight] << '\n'
            << "p2_sight=" << vpn3::sights[settings.p2Sight] << '\n'
            << "sight_size=" << settings.sightSize[0] << '\n'
            << "p2_sight_size=" << settings.sightSize[1] << '\n'
            << "sight_thickness=" << settings.sightThickness[0] << '\n'
            << "p2_sight_thickness=" << settings.sightThickness[1] << '\n'
            << "mouse_aim_offset_x=" << settings.mouseAimOffsetX << '\n'
            << "mouse_aim_offset_y=" << settings.mouseAimOffsetY << '\n'
            << "player_mode=" << settings.playerMode << '\n';

        {
            out << "cobra_output_fps=" << cbr_rate::config().next.load() << '\n'
                << "cobra_low_latency=" << int(cbr_rate::config().nextLow.load()) << '\n';
            out << "cobra_p2_hide_sight=" << int(cbr_meter::p2Hidden().load()) << '\n'
                << "cobra_latency_meter=" << int(cbr_meter::get().enabled.load()) << '\n';
            out << "cobra_hide_sight=" << int(cbrSightHidden().load()) << '\n';
            std::ifstream prior(destination);
            for (std::string line; std::getline(prior,line);) {
                if (line.size()>64) continue;
                auto split=line.find('=');
                if (split==std::string::npos) continue;
                std::string key=line.substr(0,split);
                for (auto& ch:key) if (ch>='A' && ch<='Z') ch=char(ch-'A'+'a');
                if (key=="cobra_test_key" || key=="cobra_service_key" || key=="cobra_enter_key" || key=="window_mode" || key=="cobra_japanese" || key=="cobra_wide" || key=="cobra_hud" || key=="cobra_outputs" || key=="performance_cores" || key=="prefer_game")
                    out << line << '\n';
            }
        }
        const auto& pointer=settings.keyboardOnly?settings.extraBindings:settings.bindings;
        const auto& keyboard=settings.keyboardOnly?settings.bindings:settings.extraBindings;
        for(size_t i=0;i<pointer.size();++i){
            const char* name=vpn3::controlBindings[i].id;
            out << name << '=' << pointer[i] << '\n' << "keys_" << name << '=' << keyboard[i] << '\n';
        }
        for(size_t i=0;i<settings.p2Buttons.size();++i){
            const char* name=vpn3::padBindings[i].id;
            out << "p1_" << (name+3) << '=' << settings.p1Buttons[i] << '\n'
                << name << '=' << settings.p2Buttons[i] << '\n';
        }
        out.close();
        std::error_code error;
        if (out)
            std::filesystem::rename(temporary, destination, error);
        if (out && !error)
            return true;
        std::filesystem::remove(temporary, error);
        return false;
    }

    KzgsPauseInput vpn3PauseInput(bool opening, bool captureBinding, bool cancel, uint32_t rawPresses,
                                 const std::array<vpn3::CabinetPad, 2> &pads)
    {
        KzgsPauseInput input;
        input.opening = opening;
        input.cancel = cancel;
        if (!IsWindowFocused())
            return input;
        if (captureBinding)
        {
            input.binding = GetKeyPressed();
            if (input.binding == 0)
                for (int button = MOUSE_BUTTON_LEFT; button <= 4; ++button)
                    if (IsMouseButtonPressed(button) || (rawPresses & (1u << button)))
                    {
                        input.binding = -1 - button;
                        break;
                    }
            return input;
        }
        const Vector2 mouse = GetMousePosition();
        input.x = mouse.x * GetRenderWidth() / std::max(1, GetScreenWidth());
        input.y = mouse.y * GetRenderHeight() / std::max(1, GetScreenHeight());
        input.click = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        input.wheel = GetMouseWheelMove();
        input.keys = {IsKeyDown(KEY_TAB), IsKeyDown(KEY_LEFT), IsKeyDown(KEY_RIGHT),
                      IsKeyDown(KEY_UP), IsKeyDown(KEY_DOWN), IsKeyDown(KEY_ENTER),
                      IsKeyDown(KEY_SPACE), IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)};
        const auto down = [&](int button) { return pads[0].down(button) || pads[1].down(button); };
        input.gamepad = pads[0].index >= 0 || pads[1].index >= 0;
        input.pad = {down(GAMEPAD_BUTTON_LEFT_FACE_LEFT), down(GAMEPAD_BUTTON_LEFT_FACE_RIGHT),
                     down(GAMEPAD_BUTTON_LEFT_FACE_UP), down(GAMEPAD_BUTTON_LEFT_FACE_DOWN),
                     down(GAMEPAD_BUTTON_RIGHT_FACE_DOWN), down(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT),
                     down(GAMEPAD_BUTTON_LEFT_TRIGGER_1), down(GAMEPAD_BUTTON_RIGHT_TRIGGER_1)};
        return input;
    }
#endif
}

static bool vpn3RouteProbe()
{
    static const bool enabled = std::getenv("VPN3_HIDDEN_PROBE") && std::getenv("VPN3_TEST_ROUTE");
    return enabled;
}

static int vpn3PracticeChapter() { return 0; }

static std::string_view vpn3PracticeEntry()
{
    static const std::string_view entry = []() -> std::string_view {
        if (vpn3PracticeChapter())
            if (const char* value = std::getenv("VPN3_PRACTICE_ENTRY"))
                return value;
        return {};
    }();
    return entry;
}

static std::atomic<bool> s_vpn3PracticeStart{false};
static constexpr int VPN3_PRACTICE_RETRY_STATUS = 42;

static const vpn3::BossCheckpoint *vpn3BossPracticeCheckpoint()
{
    static const vpn3::BossCheckpoint *const checkpoint = []() -> const vpn3::BossCheckpoint * {
        if (vpn3PracticeEntry() != "boss")
            return nullptr;
#ifdef VPN3_LOCAL_BOSS_RECIPES
        return vpn3::localBossCheckpoint(vpn3PracticeChapter());
#else
        return &vpn3::bossCheckpoints[vpn3PracticeChapter() - 1];
#endif
    }();
    return checkpoint;
}

static bool readVpn3RouteVector(const uint8_t *rdram, uint32_t address, std::array<float, 3> &value)
{
    if (address < 0x200000u || address > PS2_RAM_SIZE - sizeof(value))
        return false;
    std::memcpy(value.data(), rdram + address, sizeof(value));
    return std::all_of(value.begin(), value.end(), [](float coordinate) { return std::isfinite(coordinate); });
}

static vpn3::Point vpn3RouteTarget(const uint8_t *rdram, uint64_t shot)
{
    constexpr uint32_t enemyList = 0x809000u;
    constexpr uint32_t weakList = 0x810400u;
    constexpr vpn3::Point reload{-16.0, 240.0};
    if (shot % 8u == 7u)
        return reload;

    float focal = 0.0f;
    std::memcpy(&focal, rdram + 0x2076C0u, sizeof(focal));
    const double horizontalScale = vpn3::arcadeAspect / vpn3::selectedAspect();
    std::array<vpn3::Point, 160> targets;
    size_t count = 0;
    const auto project = [&](const std::array<float, 3> &position, float offsetY) {
        if (position[2] >= -0.5f)
            return;
        const double scale = -focal / position[2];
        const double x = 320.0 + position[0] * scale * horizontalScale;
        const double y = 240.0 - (position[1] + offsetY) * scale * (480.0 / 448.0);
        if (x >= 9.0 && x <= 631.0 && y >= 9.0 && y <= 471.0)
            targets[count++] = {x, y};
    };

    // Both lists are produced by the native collision tasks. The weak point is
    // already projected onto the view plane. The enemy origin is camera-local.
    const uint32_t weakCount = std::min(readVpn3Word(rdram, 0x2077F8u), 32u);
    for (uint32_t slot = 0; slot < weakCount; ++slot)
    {
        const uint32_t weak = readVpn3Word(rdram, weakList + slot * 8u + 4u) & PS2_RAM_MASK;
        std::array<float, 3> position;
        if (readVpn3RouteVector(rdram, weak + 0x158u, position))
            project(position, 0.0f);
    }
    const size_t weakTargets = count;
    const uint32_t actorCount = std::min(readVpn3Word(rdram, 0x2077E4u), 64u);
    for (uint32_t slot = 0; slot < actorCount; ++slot)
    {
        const uint32_t entry = enemyList + slot * 20u;
        const uint32_t actor = readVpn3Word(rdram, entry) & PS2_RAM_MASK;
        const uint32_t flags = readVpn3Word(rdram, entry + 4u);
        if ((flags & 0x80u) == 0u || actor < 0x200000u)
            continue;
        const uint32_t model = readVpn3Word(rdram, actor + 4u) & PS2_RAM_MASK;
        std::array<float, 3> position;
        if (readVpn3RouteVector(rdram, model + 0x30u, position))
        {
            project(position, 0.0f);
            project(position, 4.0f);
        }
    }

    if (weakTargets != 0u && shot % 4u != 0u)
        return targets[(shot - shot / 4u) % weakTargets];
    if (count > weakTargets && shot % 13u != 0u)
        return targets[weakTargets + (shot - shot / 8u) % (count - weakTargets)];
    if (weakTargets != 0u)
        return targets[shot % weakTargets];

    // The fallback covers the entire image, including scenery-based targets
    // and objects that don't register as an enemy until a later phase.
    const uint64_t cell = (shot - shot / 8u) * 29u % 77u;
    return {20.0 + static_cast<double>(cell % 11u) * 60.0,
            27.0 + static_cast<double>(cell / 11u) * 71.0};
}

static void reportVpn3AllocationFailure(const uint8_t *rdram, const R5900Context *ctx, uint64_t frame)
{
    constexpr uint32_t heap = 0x441820u;
    const uint32_t gp = getRegU32(ctx, 28);
    const uint32_t end = readVpn3Word(rdram, gp - 0x7C50u);
    const uint32_t request = readVpn3Word(rdram, gp - 0x7440u);
    const uint32_t stage = readVpn3Word(rdram, gp - 0x7334u) & 0xFFu;
    uint32_t freeBytes = 0u;
    uint32_t largest = 0u;
    uint32_t count = 0u;
    uint32_t next = readVpn3Word(rdram, heap + 8u);
    for (; next != 0u && count < 0x10000u; ++count)
    {
        const uint32_t block = heap + 4u * next;
        if (block > PS2_RAM_SIZE - 12u)
            break;
        const int32_t length = static_cast<int32_t>(readVpn3Word(rdram, block));
        if (length >= 0 || static_cast<uint64_t>(-static_cast<int64_t>(length)) * 4u > PS2_RAM_SIZE - block)
            break;
        const uint32_t bytes = static_cast<uint32_t>(-length) * 4u;
        freeBytes += bytes;
        largest = std::max(largest, bytes);
        const uint32_t following = readVpn3Word(rdram, block + 8u);
        if (following == next)
            break;
        next = following;
    }
    const uint32_t sp = getRegU32(ctx, 29);
    std::fprintf(stderr,
                 "[VPN3 heap] allocation failed frame=%llu stage=%u request=0x%x available=0x%x largest=0x%x "
                 "blocks=%u end=0x%x next=0x%x caller=0x%x sp=0x%x\n",
                 static_cast<unsigned long long>(frame), stage + 1u, request, freeBytes,
                 largest, count, end, next, readVpn3Word(rdram, sp), sp);
    if (std::getenv("VPN3_TRACE_HEAP"))
    {
        for (uint32_t i = 0u; i < 0x200u; i += 4u)
        {
            const uint32_t word = readVpn3Word(rdram, sp + i);
            if ((word >= 0x140000u && word < 0x1C7380u) || (word >= 0x746800u && word < 0x82F800u))
                std::fprintf(stderr, "[VPN3 heap] stack+0x%x=%08x\n", i, word);
        }
    }
}

#ifdef PS2X_HAVE_KZGS
static bool captureVpn3Frame(const std::filesystem::path &path, int outputWidth = 0, int outputHeight = 0,
                             bool directReadback = false)
{
    uint32_t width = 0u;
    uint32_t height = 0u;
    std::vector<uint8_t> pixels;
    const bool captured = directReadback
        ? ps2x::hardware_gs::readFrame(pixels, width, height)
        : ps2x::hardware_gs::readFrame(pixels, width, height, outputWidth, outputHeight);
    if (!captured)
        return false;

    // The hidden campaign pilot only needs a small image for target matching. Read the current
    // presentation buffer directly, then downsample in CPU memory. GSSaveSnapshotToMemory can
    // recycle GS render targets, which risks changing later frames and stalls the live renderer.
    if (directReadback && outputWidth > 0 && outputHeight > 0 &&
        (width != static_cast<uint32_t>(outputWidth) || height != static_cast<uint32_t>(outputHeight)))
    {
        std::vector<uint8_t> resized(static_cast<size_t>(outputWidth) * outputHeight * 4u);
        for (int y = 0; y < outputHeight; ++y)
        {
            const uint32_t sourceY = std::min(height - 1u,
                static_cast<uint32_t>(static_cast<uint64_t>(y) * height / static_cast<uint32_t>(outputHeight)));
            for (int x = 0; x < outputWidth; ++x)
            {
                const uint32_t sourceX = std::min(width - 1u,
                    static_cast<uint32_t>(static_cast<uint64_t>(x) * width / static_cast<uint32_t>(outputWidth)));
                const size_t source = (static_cast<size_t>(sourceY) * width + sourceX) * 4u;
                const size_t destination = (static_cast<size_t>(y) * outputWidth + x) * 4u;
                std::memcpy(resized.data() + destination, pixels.data() + source, 4u);
            }
        }
        pixels.swap(resized);
        width = static_cast<uint32_t>(outputWidth);
        height = static_cast<uint32_t>(outputHeight);
    }

    const Image image{pixels.data(), static_cast<int>(width), static_cast<int>(height),
                      1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    if (!ExportImage(image, path.string().c_str()))
        return false;
    std::fprintf(stderr, "[VPN3 resolution] %s %ux%u\n", path.filename().string().c_str(), width, height);
    return true;
}
#endif

static constexpr uint16_t VPN3_TRIGGER = 0x0001u;
static constexpr uint16_t VPN3_SENSOR = 0x0200u;
static constexpr uint16_t VPN3_START = 0x8000u;
static thread_local uint64_t s_vpn3SmokeShotStart = 0u;
static std::mutex s_vpn3CalibrationMutex;
static std::array<vpn3::GunCalibration, 2> s_vpn3Calibration{};
static std::array<bool, 2> s_vpn3CalibrationReady{};

static ps2x::iop::ArcadeGun vpn3Gun(vpn3::Aim aim, bool fire, bool start)
{
    const auto buttons = static_cast<uint16_t>((aim.on_screen ? VPN3_SENSOR : 0u) |
                                               (start ? VPN3_START : 0u) | (fire ? VPN3_TRIGGER : 0u));
    return {buttons, aim.on_screen ? aim.camera_x : uint16_t{0xFFFF}, aim.on_screen ? aim.camera_y : uint16_t{0xFFFF}};
}

static ps2x::iop::ArcadeGun tc4Gun(const vpn3::Aim &aim, bool fire, bool start, bool pedal)
{
    constexpr auto trigger = 0x0008u;
    constexpr auto offscreen = 0x0004u;
    constexpr auto startButton = 0x0080u;
    constexpr auto footPedal = 0x8000u;
    const auto switches = static_cast<uint16_t>((fire ? trigger : 0u) |
        (aim.on_screen ? 0u : offscreen) | (start ? startButton : 0u) | (pedal ? footPedal : 0u));
    const auto x = static_cast<uint16_t>((1.0 - std::clamp(aim.normalized.x, 0.0, 1.0)) * 65535.0);
    const auto y = static_cast<uint16_t>(std::clamp(aim.normalized.y, 0.0, 1.0) * 65535.0);
    return {switches, x, y};
}

#ifdef PS2X_HAVE_KZVU
namespace
{
    struct CompiledVu
    {
        explicit CompiledVu(PS2Memory &memory)
        {
            const std::lock_guard lock(lifetimeMutex);
            if (users != 0u)
            {
                ++users;
                active = true;
                return;
            }
            KzvuConfig config;
            config.iBitHack = false;
            config.useJit = std::getenv("TC4_TEST_VU_INTERPRETER") == nullptr;
            if (const char *clamp = std::getenv("TC4_TEST_VU_CLAMP"))
                config.clampMode = std::clamp(std::atoi(clamp), 0, 3);
            config.xgkickHack = std::getenv("PS2X_VU1_XGKICK_TIMING") != nullptr;
            config.xgkick = [](void *user, const uint8_t *packet, uint32_t size, uint32_t)
            {
                static_cast<PS2Memory *>(user)->submitGifPacket(GifPathId::Path1, packet, size);
            };
            config.xgkickUser = &memory;
            std::string error;
            active = kzvuInit(config, &error);
            if (active)
            {
                ++users;
                std::fprintf(stderr, "[VU1] microVU enabled (XGKICK timing %s)\n", config.xgkickHack ? "on" : "off");
            }
            else
                std::fprintf(stderr, "[VU1] microVU initialization failed: %s\n", error.c_str());
        }

        ~CompiledVu()
        {
            const std::lock_guard lock(lifetimeMutex);
            if (vu0Memory)
            {
                std::memcpy(savedVu0Data, kzvu0DataMem(), kKzvu0DataSize);
                vu0Memory->m_vu0Data = savedVu0Data;
            }
            if (sharedMemory)
            {
                std::memcpy(savedData, kzvuDataMem(), kKzvuDataSize);
                sharedMemory->m_vu1Data = savedData;
                std::memcpy(savedCode, kzvuCodeMem(), kKzvuCodeSize);
                sharedMemory->m_vu1Code = savedCode;
            }
            // VU0 on the EE thread and VU1 on the worker share the native
            // code cache. One thread can exit while the other drains work.
            if (active && --users == 0u)
                kzvuShutdown();
        }

        void shareData(PS2Memory &memory)
        {
            if (sharedMemory != nullptr)
                return;
            sharedMemory = &memory;
            savedData = memory.getVU1Data();
            savedCode = memory.getVU1Code();
            std::memcpy(kzvuDataMem(), savedData, kKzvuDataSize);
            kzvuWriteMicro(0u, savedCode, kKzvuCodeSize);
            memory.m_vu1Data = kzvuDataMem();
            memory.m_vu1Code = kzvuCodeMem();
            codeGeneration = memory.getVU1CodeGeneration();
        }

        bool active = false;
        bool discardContinuation = false;
        uint64_t codeGeneration = UINT64_MAX;
        PS2Memory *sharedMemory = nullptr;
        uint8_t *savedData = nullptr;
        uint8_t *savedCode = nullptr;
        PS2Memory *vu0Memory = nullptr;
        uint8_t *savedVu0Data = nullptr;
        uint64_t vu0CodeGeneration = UINT64_MAX;
        cbr_math::Native cbrNative;

        inline static std::mutex lifetimeMutex;
        inline static unsigned users = 0u;
    };

    CompiledVu &compiledVu(PS2Memory &memory)
    {
        thread_local CompiledVu backend(memory);
        return backend;
    }

    bool runCompiledVu1(PS2Memory &memory, uint32_t fbrst, uint32_t &vpuStat, uint32_t pc,
                        uint32_t top, uint32_t itop)
    {
        static const bool enabled = std::getenv("PS2X_VU1_KZVU") != nullptr;
        if (!enabled)
            return false;
        // The JIT and its callback belong to the EE thread that runs VIF1.
        auto &backend = compiledVu(memory);
        if (!backend.active)
            return false;
        if (backend.discardContinuation)
        {
            if (pc == UINT32_MAX)
                return true;
            backend.discardContinuation = false;
        }

        static_assert(PS2_VU1_CODE_SIZE == kKzvuCodeSize && PS2_VU1_DATA_SIZE == kKzvuDataSize);
        static const bool shareWorkerData = std::getenv("PS2X_VIF1_SHARE_VU_RAM") != nullptr;
        static const bool shareTc4Vu1 = std::getenv("TC4_TEST_SHARE_VU1") != nullptr;
        if ((shareWorkerData && ps2Vif1OnWorkerThread()) || (shareTc4Vu1 && !ps2Vif1Active()))
            backend.shareData(memory);
        const uint64_t generation = memory.getVU1CodeGeneration();
        if (backend.codeGeneration != generation)
        {
            if (backend.sharedMemory)
                kzvuMicroWritten(0u, PS2_VU1_CODE_SIZE);
            else
                kzvuWriteMicro(0u, memory.getVU1Code(), PS2_VU1_CODE_SIZE);
            backend.codeGeneration = generation;
        }
        if (!backend.sharedMemory)
            std::memcpy(kzvuDataMem(), memory.getVU1Data(), PS2_VU1_DATA_SIZE);
        kzvuSetTop(top, itop);
        kzvuSetFBRST(fbrst);
        static const bool traceExecution = std::getenv("TC4_TEST_VU_EXECUTION") != nullptr;
        const uint64_t frame = memory.gs().vsyncTick.load(std::memory_order_relaxed);
        const uint32_t previousTpc = traceExecution ? kzvuGetVI(26) * 8u : 0u;
        const uint64_t previousKicks = traceExecution ? kzvuXgkickCount() : 0u;
        const uint32_t cycles = kzvuExecute(pc, 65536u); // UINT32_MAX starts at the retained TPC.
        if (traceExecution && frame >= 3776)
        {
            static thread_local unsigned firstCalls = 0;
            static thread_local unsigned longCalls = 0;
            const uint64_t kicks = kzvuXgkickCount() - previousKicks;
            if (firstCalls++ < 36u || ((cycles >= 65536u || kicks > 8u) && longCalls++ < 36u))
                std::fprintf(stderr, "[TC4 VU] frame=%llu requested=%08x tpc=%04x->%04x TOP=%03x ITOP=%03x cycles=%u kicks=%llu running=%i VI1=%04x VI2=%04x VI3=%04x VI4=%04x\n",
                             static_cast<unsigned long long>(frame), pc, previousTpc, kzvuGetVI(26) * 8u,
                             top, itop, cycles, static_cast<unsigned long long>(kicks), kzvuRunning(),
                             kzvuGetVI(1), kzvuGetVI(2), kzvuGetVI(3), kzvuGetVI(4));
        }
        static const bool vpn3Arcade = std::getenv("VPN3_PLAY") && !std::getenv("TC4_SUPER_SYSTEM256");
        if (vpn3Arcade && kzvuRunning())
        {
            // Damage from a timed-out program must stop before VIF reuses its memory.
            kzvuAbort();
            backend.discardContinuation = true;
            static thread_local unsigned reports = 0;
            if (reports < 12)
            {
                ++reports;
                std::fprintf(stderr, "[VU1] discarded an over-budget program at %08x (TOP=%03x ITOP=%03x)\n",
                             pc, top, itop);
            }
        }
        if (!backend.sharedMemory)
            std::memcpy(memory.getVU1Data(), kzvuDataMem(), PS2_VU1_DATA_SIZE);
        vpuStat = (vpuStat & ~0x0600u) | (kzvuVpuStat() & 0x0600u);
        return true;
    }
}
#endif

bool ps2Vif1RunCompiled(PS2Memory &memory, uint32_t fbrst, uint32_t &vpuStat, uint32_t pc,
                        uint32_t top, uint32_t itop)
{
#ifdef PS2X_HAVE_KZVU
    return runCompiledVu1(memory, fbrst, vpuStat, pc, top, itop);
#else
    return false;
#endif
}

static void updateVpn3Calibration(const uint8_t *rdram)
{
    // The guest stores a separate nine-point grid in each GunMgrClass record.
    for (size_t seat = 0; seat < s_vpn3Calibration.size(); ++seat)
    {
        float coordinates[18];
        std::memcpy(coordinates, rdram + 0x425DE0u + seat * 0x60u, sizeof(coordinates));
        if (!std::all_of(std::begin(coordinates), std::end(coordinates), [](float value)
                         { return value >= 1.0f && value <= 65534.0f; }))
            continue;
        if (coordinates[12] - coordinates[16] < 256.0f || coordinates[11] - coordinates[15] < 256.0f)
            continue;
        std::lock_guard lock(s_vpn3CalibrationMutex);
        for (size_t i = 0; i < s_vpn3Calibration[seat].size(); ++i)
            s_vpn3Calibration[seat][i] = {coordinates[2u * i], coordinates[2u * i + 1u]};
        s_vpn3CalibrationReady[seat] = true;
    }
}

static vpn3::Aim applyVpn3Calibration(vpn3::Aim aim, size_t seat = 0)
{
    std::lock_guard lock(s_vpn3CalibrationMutex);
    return s_vpn3CalibrationReady[seat] ? vpn3::apply_calibration(aim, s_vpn3Calibration[seat]) : aim;
}
#if defined(PLATFORM_VITA)
static constexpr int HOST_WINDOW_WIDTH = 960;
static constexpr int HOST_WINDOW_HEIGHT = 544;
#else
static constexpr int HOST_WINDOW_WIDTH = FB_WIDTH;
static constexpr int HOST_WINDOW_HEIGHT = DEFAULT_DISPLAY_HEIGHT;
#endif
struct ElfHeader
{
    uint32_t magic;
    uint8_t elf_class;
    uint8_t endianness;
    uint8_t version;
    uint8_t os_abi;
    uint8_t abi_version;
    uint8_t padding[7];
    uint16_t type;
    uint16_t machine;
    uint32_t version2;
    uint32_t entry;
    uint32_t phoff;
    uint32_t shoff;
    uint32_t flags;
    uint16_t ehsize;
    uint16_t phentsize;
    uint16_t phnum;
    uint16_t shentsize;
    uint16_t shnum;
    uint16_t shstrndx;
};

struct ProgramHeader
{
    uint32_t type;
    uint32_t offset;
    uint32_t vaddr;
    uint32_t paddr;
    uint32_t filesz;
    uint32_t memsz;
    uint32_t flags;
    uint32_t align;
};

namespace
{
    constexpr uint32_t kGuestHeapDefaultBase = 0x00100000u;
    constexpr uint32_t kGuestHeapDefaultAlignment = 16u;
    constexpr uint32_t kGuestHeapSafetyPad = 0x1000u;
    constexpr uint32_t kGuestHeapHardLimit = PS2_RAM_SIZE - 0x00100000u;

    constexpr uint32_t COP0_CAUSE_EXCCODE_MASK = 0x0000007Cu;
    constexpr uint32_t COP0_CAUSE_BD = 0x80000000u;
    constexpr uint32_t COP0_STATUS_EXL = 0x00000002u;
    constexpr uint32_t COP0_STATUS_BEV = 0x00400000u;
    constexpr uint32_t EXCEPTION_VECTOR_GENERAL = 0x80000080u;
    constexpr uint32_t EXCEPTION_VECTOR_TLB_REFILL = 0x80000000u;
    constexpr uint32_t EXCEPTION_VECTOR_BOOT = 0xBFC00200u;

    struct DispatchHistory
    {
        std::array<uint32_t, 64> pcs{};
        uint32_t next = 0u;
        bool wrapped = false;
    };

    thread_local DispatchHistory g_dispatchHistory;

    bool computeFileCrc32(const std::string &path, uint32_t &crcOut)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file.is_open())
        {
            return false;
        }

        static const std::array<uint32_t, 256> table = []
        {
            std::array<uint32_t, 256> values{};
            for (uint32_t i = 0; i < values.size(); ++i)
            {
                uint32_t value = i;
                for (uint32_t bit = 0; bit < 8; ++bit)
                {
                    value = (value & 1u) ? (0xEDB88320u ^ (value >> 1u)) : (value >> 1u);
                }
                values[i] = value;
            }
            return values;
        }();

        uint32_t crc = 0xFFFFFFFFu;
        std::array<uint8_t, 16 * 1024> buffer{};
        while (file.good())
        {
            file.read(reinterpret_cast<char *>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
            const std::streamsize count = file.gcount();
            for (std::streamsize i = 0; i < count; ++i)
            {
                crc = table[(crc ^ buffer[static_cast<size_t>(i)]) & 0xFFu] ^ (crc >> 8u);
            }
        }
        if (file.bad())
        {
            return false;
        }
        crcOut = ~crc;
        return true;
    }

    void pushDispatchPc(uint32_t pc)
    {
        DispatchHistory &h = g_dispatchHistory;
        h.pcs[h.next] = pc;
        h.next = (h.next + 1u) % static_cast<uint32_t>(h.pcs.size());
        if (h.next == 0u)
        {
            h.wrapped = true;
        }
    }

    std::string formatDispatchHistory()
    {
        const DispatchHistory &h = g_dispatchHistory;
        const uint32_t count = h.wrapped ? static_cast<uint32_t>(h.pcs.size()) : h.next;
        if (count == 0u)
        {
            return "(empty)";
        }

        std::ostringstream oss;
        bool first = true;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t idx = (h.next + h.pcs.size() - count + i) % static_cast<uint32_t>(h.pcs.size());
            if (!first)
            {
                oss << " -> ";
            }
            first = false;
            oss << "0x" << std::hex << h.pcs[idx];
        }
        return oss.str();
    }

    uint32_t selectExceptionVector(const R5900Context *ctx, bool tlbRefill)
    {
        if (ctx->cop0_status & COP0_STATUS_BEV)
        {
            return EXCEPTION_VECTOR_BOOT;
        }
        return tlbRefill ? EXCEPTION_VECTOR_TLB_REFILL : EXCEPTION_VECTOR_GENERAL;
    }

    void seedVu0IdleSuccess(R5900Context *ctx)
    {
        if (!ctx)
        {
            return;
        }

        ctx->vu0_clip_flags = 0;
        ctx->vu0_clip_flags2 = 0;
        ctx->vu0_mac_flags = 0;
        ctx->vu0_status = 0;
        ctx->vu0_q = 1.0f;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));
        ctx->vu0_vpu_stat = 0;
        ctx->vu0_vpu_stat2 = 0;
    }

    void copyVu0ContextToState(const R5900Context *ctx, VU1State &state)
    {
        std::memset(&state, 0, sizeof(state));

        for (uint32_t i = 0; i < 32u; ++i)
        {
            _mm_storeu_ps(state.vf[i], ctx->vu0_vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            state.vi[i] = static_cast<int16_t>(ctx->vi[i]);
        }

        _mm_storeu_ps(state.acc, ctx->vu0_acc);
        state.q = ctx->vu0_q;
        state.p = ctx->vu0_p;
        state.i = ctx->vu0_i;
        alignas(16) uint32_t rWords[4]{};
        _mm_storeu_si128(reinterpret_cast<__m128i *>(rWords), _mm_castps_si128(ctx->vu0_r));
        state.r = 0x3F800000u | (rWords[0] & 0x007FFFFFu);
        state.pc = ctx->vu0_pc;
        state.mac = ctx->vu0_mac_flags;
        state.clip = ctx->vu0_clip_flags;
        state.status = ctx->vu0_status;
        state.itop = ctx->vu0_itop;
        state.dBitEnabled = (ctx->vu0_fbrst & (1u << 2)) != 0u;
        state.tBitEnabled = (ctx->vu0_fbrst & (1u << 3)) != 0u;

        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;
        state.vi[0] = 0;
    }

    void copyVu0StateToContext(const VU1State &state, R5900Context *ctx)
    {
        for (uint32_t i = 0; i < 32u; ++i)
        {
            ctx->vu0_vf[i] = _mm_loadu_ps(state.vf[i]);
        }
        for (uint32_t i = 0; i < 16u; ++i)
        {
            ctx->vi[i] = static_cast<uint16_t>(state.vi[i]);
        }

        ctx->vu0_acc = _mm_loadu_ps(state.acc);
        ctx->vu0_q = state.q;
        ctx->vu0_p = state.p;
        ctx->vu0_i = state.i;
        ctx->vu0_r = _mm_castsi128_ps(_mm_set1_epi32(static_cast<int32_t>(state.r)));
        ctx->vu0_mac_flags = state.mac;
        ctx->vu0_clip_flags = state.clip;
        ctx->vu0_clip_flags2 = state.clip;
        ctx->vu0_status = static_cast<uint16_t>(state.status);
        ctx->vu0_itop = state.itop;
        ctx->vu0_pc = state.pc;
        ctx->vu0_tpc = state.pc;
        ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & 0xFF00u) | (state.stoppedByD ? (1u << 1) : 0u) | (state.stoppedByT ? (1u << 2) : 0u);
        ctx->vu0_vpu_stat2 = 0;

        ctx->vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
        ctx->vi[0] = 0;
    }

    void raiseCop0Exception(R5900Context *ctx, uint32_t exceptionCode, bool tlbRefill = false)
    {
        if (ctx->in_delay_slot)
        {
            ctx->cop0_epc = ctx->branch_pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~COP0_CAUSE_EXCCODE_MASK) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK) |
                              COP0_CAUSE_BD;
        }
        else
        {
            ctx->cop0_epc = ctx->pc;
            ctx->cop0_cause = (ctx->cop0_cause & ~(COP0_CAUSE_EXCCODE_MASK | COP0_CAUSE_BD)) |
                              ((exceptionCode << 2) & COP0_CAUSE_EXCCODE_MASK);
        }

        ctx->cop0_status |= COP0_STATUS_EXL;
        ctx->pc = selectExceptionVector(ctx, tlbRefill);
        ctx->in_delay_slot = false;
    }

    std::filesystem::path normalizeAbsolutePath(const std::filesystem::path &path)
    {
        if (path.empty())
        {
            return {};
        }

#if defined(PLATFORM_VITA)
        const std::string generic = path.generic_string();
        const std::size_t colon = generic.find(':');
        if (colon != std::string::npos && colon != 0u)
        {
            const std::size_t slash = generic.find_first_of("/\\");
            if (slash == std::string::npos || colon < slash)
            {
                return path.lexically_normal();
            }
        }
#endif

        std::error_code ec;
        const std::filesystem::path absolute = std::filesystem::absolute(path, ec);
        if (ec)
        {
            return path.lexically_normal();
        }
        return absolute.lexically_normal();
    }

    PS2Runtime::IoPaths &runtimeIoPaths()
    {
        static PS2Runtime::IoPaths paths = []()
        {
            PS2Runtime::IoPaths defaults;
            std::error_code ec;
            const std::filesystem::path cwd = std::filesystem::current_path(ec);
            defaults.elfDirectory = ec ? std::filesystem::path(".") : cwd.lexically_normal();
            defaults.hostRoot = defaults.elfDirectory;
            defaults.cdRoot = defaults.elfDirectory;
            defaults.mcRoot = defaults.elfDirectory / (cobraPairSide()==1 ? "duo/p1/mc0" : cobraPairSide()==2 ? "duo/p2/mc0" : "mc0");
            return defaults;
        }();

        return paths;
    }

    std::string readGuestPrintableString(const uint8_t *rdram, uint32_t addr, size_t maxLen)
    {
        std::string out;
        if (!rdram || maxLen == 0)
        {
            return out;
        }

        out.reserve(std::min<size_t>(maxLen, 64));
        for (size_t i = 0; i < maxLen; ++i)
        {
            const char ch = static_cast<char>(rdram[(addr + static_cast<uint32_t>(i)) & PS2_RAM_MASK]);
            if (ch == '\0')
            {
                break;
            }
            if (ch >= 0x20 && ch < 0x7F)
            {
                out.push_back(ch);
            }
            else
            {
                out.push_back('.');
            }
        }
        return out;
    }
}

static void UploadFrame(Texture2D &tex, PS2Runtime *rt, uint32_t &outWidth, uint32_t &outHeight,
                        bool captureProbe, bool gpuPresentation, bool skipHeadlessReadback)
{
    static uint64_t s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
    static bool s_hasLatchedInitialFrame = false;
    static uint32_t s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
    static bool s_lastPreferred = false;
    static uint32_t s_lastWidth = 0u;
    static uint32_t s_lastHeight = 0u;
    static bool s_hasUploadedFrame = false;
    static uint64_t s_captureGroup = std::numeric_limits<uint64_t>::max();
    static const uint64_t s_captureInterval = []
    {
        const char *interval = std::getenv("VPN3_CAPTURE_INTERVAL");
        return interval ? std::clamp(std::strtoull(interval, nullptr, 10), 1ull, 3600ull) : 120ull;
    }();
    static const bool s_captureMemoryOnly = std::getenv("VPN3_CAPTURE_MEMORY_ONLY") != nullptr;
    static std::vector<uint8_t> s_scratch;
    static std::vector<uint8_t> s_uploadBuffer(DEFAULT_FB_SIZE, 0u);

    const uint64_t currentTick = rt->memory().gs().vsyncTick.load(std::memory_order_acquire);
    // PS2X_PERF_LOG=1 prints guest vblanks/s against host frames/s every 5 s, so a
    // scripted run's log shows where the game drops below full speed. The same line counts
    // all-black frames latched for display (a black flash a player reports is one of these)
    // and the host audio ring's underruns and latency drops (audible as skips or crackle).
    static const bool s_perfLog = std::getenv("PS2X_PERF_LOG") != nullptr;
    static uint32_t s_blackFrames = 0u;
    static uint64_t s_lastBlackTick = 0u;
    static uint32_t s_lastBlackDisplayFbp = 0u;
    static uint32_t s_lastBlackSourceFbp = 0u;
    {
        if (s_perfLog)
        {
            static auto s_lastReport = std::chrono::steady_clock::now();
            static uint64_t s_lastTick = currentTick;
            static uint32_t s_hostFrames = 0u;
            static uint64_t s_lastUnderruns = 0u;
            static uint64_t s_lastAudioDrops = 0u;
            static uint64_t s_lastPushed = 0u;
            ++s_hostFrames;
            const auto now = std::chrono::steady_clock::now();
            const double elapsed = std::chrono::duration<double>(now - s_lastReport).count();
            if (elapsed >= 5.0)
            {
                const uint64_t underruns = spu2AudioUnderruns();
                const uint64_t audioDrops = spu2AudioLatencyDroppedFrames();
                const uint64_t pushed = spu2AudioPushedFrames();
                static uint64_t lastSwaps = 0u;
                const uint64_t swaps = ps2_stubs::completedGsSwaps();
                std::fprintf(stderr, "[perf-game] vsync=%llu swaps=%llu swap_fps=%.1f\n",
                             static_cast<unsigned long long>(currentTick),
                             static_cast<unsigned long long>(swaps),
                             static_cast<double>(swaps - lastSwaps) / elapsed);
                lastSwaps = swaps;
#ifdef PS2X_HAVE_KZGS
                static uint64_t lastGpuFrames = 0u;
                if (gpuPresentation)
                {
                    const uint64_t gpuFrames = ps2x::hardware_gs::completedFrames();
                    std::fprintf(stderr, "[perf-gpu] vsync=%llu completed=%llu gs_fps=%.1f\n",
                                 static_cast<unsigned long long>(currentTick),
                                 static_cast<unsigned long long>(gpuFrames),
                                 static_cast<double>(gpuFrames - lastGpuFrames) / elapsed);
                    lastGpuFrames = gpuFrames;
                }
#endif
                std::fprintf(stderr,
                             "[perf] vsync=%llu guest_vps=%.1f host_fps=%.1f black_frames=%u last_black(tick=%llu dispfbp=0x%x srcfbp=0x%x) audio_rate=%.0f audio_underruns=+%llu audio_dropped_frames=+%llu\n",
                             static_cast<unsigned long long>(currentTick),
                             static_cast<double>(currentTick - s_lastTick) / elapsed,
                             static_cast<double>(s_hostFrames) / elapsed,
                             s_blackFrames,
                             static_cast<unsigned long long>(s_lastBlackTick),
                             s_lastBlackDisplayFbp,
                             s_lastBlackSourceFbp,
                             static_cast<double>(pushed - s_lastPushed) / elapsed,
                             static_cast<unsigned long long>(underruns - s_lastUnderruns),
                             static_cast<unsigned long long>(audioDrops - s_lastAudioDrops));
                s_lastReport = now;
                s_lastTick = currentTick;
                s_hostFrames = 0u;
                s_blackFrames = 0u;
                s_lastUnderruns = underruns;
                s_lastAudioDrops = audioDrops;
                s_lastPushed = pushed;
            }
        }
    }
    // Hidden campaign runs that do not request captures have no consumer for a
    // CPU copy of the guest framebuffer. Keep the guest GS/GPU work running, but
    // avoid a full-frame readback and texture upload on every emulated vblank.
    if (skipHeadlessReadback)
        return;

    const uint64_t captureGroup = currentTick / s_captureInterval;
    if ((gpuPresentation && !captureProbe) || (captureProbe && captureGroup == s_captureGroup))
        return;
    const bool needsLatch = !s_hasLatchedInitialFrame || currentTick != s_lastPresentationTick;
    if (needsLatch)
    {
#ifdef PS2X_HAVE_KZGS
        if (!ps2x::hardware_gs::active())
#endif
        rt->gs().latchHostPresentationFrame();
        s_lastPresentationTick = currentTick;
        s_hasLatchedInitialFrame = true;
    }
    else if (s_hasUploadedFrame)
    {
        outWidth = (s_lastWidth != 0u) ? s_lastWidth : FB_WIDTH;
        outHeight = (s_lastHeight != 0u) ? s_lastHeight : DEFAULT_DISPLAY_HEIGHT;
        return;
    }

    s_scratch.clear();
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t displayFbp = 0u;
    uint32_t sourceFbp = 0u;
    bool usedPreferredDisplaySource = false;
    bool copiedFrame = false;
#ifdef PS2X_HAVE_KZGS
    if (ps2x::hardware_gs::active())
        copiedFrame = ps2x::hardware_gs::readFrame(s_scratch, width, height);
    else
#endif
    copiedFrame = rt->gs().copyLatchedHostPresentationFrame(s_scratch,
                                                   width,
                                                   height,
                                                   &displayFbp,
                                                   &sourceFbp,
                                                   &usedPreferredDisplaySource);
    if (!copiedFrame)
    {
        if (gpuPresentation)
            return;
        Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, MAGENTA);
        UpdateTexture(tex, blank.data);
        UnloadImage(blank);
        outWidth = FB_WIDTH;
        outHeight = DEFAULT_DISPLAY_HEIGHT;
        s_lastWidth = outWidth;
        s_lastHeight = outHeight;
        s_hasUploadedFrame = true;
        return;
    }

    if (s_perfLog && needsLatch && !s_scratch.empty() && width != 0u && height != 0u)
    {
        bool allBlack = true;
        const size_t rowBytes = static_cast<size_t>(width) * 4u;
        for (uint32_t y = 0; y < height && allBlack; ++y)
        {
            const uint8_t *row = s_scratch.data() + static_cast<size_t>(y) * rowBytes;
            if (static_cast<size_t>(y) * rowBytes + rowBytes > s_scratch.size())
                break;
            for (uint32_t x = 0; x < width; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                {
                    allBlack = false;
                    break;
                }
            }
        }
        if (allBlack)
        {
            ++s_blackFrames;
            s_lastBlackTick = currentTick;
            s_lastBlackDisplayFbp = displayFbp;
            s_lastBlackSourceFbp = sourceFbp;
        }
    }

    PS2_IF_AGRESSIVE_LOGS({
        static uint32_t s_uploadDebugCount = 0u;
        if (s_uploadDebugCount < 128u ||
            displayFbp != s_lastDisplayFbp ||
            sourceFbp != s_lastSourceFbp ||
            usedPreferredDisplaySource != s_lastPreferred ||
            width != s_lastWidth ||
            height != s_lastHeight)
        {
            std::cout << "[frame:upload] idx=" << s_uploadDebugCount
                      << " tick=" << currentTick
                      << " displayFbp=" << displayFbp
                      << " sourceFbp=" << sourceFbp
                      << " size=" << width << "x" << height
                      << " preferred=" << static_cast<uint32_t>(usedPreferredDisplaySource ? 1u : 0u)
                      << std::endl;
        }
        ++s_uploadDebugCount;
    });
    s_lastDisplayFbp = displayFbp;
    s_lastSourceFbp = sourceFbp;
    s_lastPreferred = usedPreferredDisplaySource;
    s_lastWidth = width;
    s_lastHeight = height;

    if (!gpuPresentation)
    {
        std::fill(s_uploadBuffer.begin(), s_uploadBuffer.end(), 0u);
        const uint32_t copyWidth = std::min<uint32_t>(width, FB_WIDTH);
        const uint32_t copyHeight = std::min<uint32_t>(height, FB_HEIGHT);
        const size_t srcRowBytes = static_cast<size_t>(width) * 4u;
        const size_t dstRowBytes = static_cast<size_t>(FB_WIDTH) * 4u;
        const size_t copyRowBytes = static_cast<size_t>(copyWidth) * 4u;
        for (uint32_t y = 0; y < copyHeight; ++y)
        {
            const size_t srcOffset = static_cast<size_t>(y) * srcRowBytes;
            const size_t dstOffset = static_cast<size_t>(y) * dstRowBytes;
            if (srcOffset + copyRowBytes > s_scratch.size() ||
                dstOffset + copyRowBytes > s_uploadBuffer.size())
            {
                break;
            }
            std::memcpy(s_uploadBuffer.data() + dstOffset, s_scratch.data() + srcOffset, copyRowBytes);
        }
        UpdateTexture(tex, s_uploadBuffer.data());
    }
    outWidth = width;
    outHeight = height;
    s_hasUploadedFrame = true;
    if (captureProbe && width != 0u && height != 0u && s_scratch.size() >= static_cast<size_t>(width) * height * 4u)
    {
        static std::vector<uint8_t> lastCaptured;
        if (captureGroup != s_captureGroup)
        {
            if (gpuPresentation)
                s_captureGroup = captureGroup;
            bool hasColor = false;
            const size_t frameBytes = static_cast<size_t>(width) * height * 4u;
            for (size_t offset = 0; offset < frameBytes && !hasColor; offset += 4u)
                hasColor = s_scratch[offset] || s_scratch[offset + 1u] || s_scratch[offset + 2u];
            const auto frameEnd = s_scratch.begin() + frameBytes;
            if (hasColor && !std::equal(s_scratch.begin(), frameEnd, lastCaptured.begin(), lastCaptured.end()))
            {
                s_captureGroup = captureGroup;
                lastCaptured.assign(s_scratch.begin(), frameEnd);
                Image guestFrame{s_scratch.data(), static_cast<int>(width), static_cast<int>(height),
                                 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                if (!s_captureMemoryOnly)
                {
                    static const char *directory = std::getenv("VPN3_CAPTURE_DIR");
                    const auto name = std::filesystem::path(directory ? directory : ".") /
                                      ("vpn3-guest-" + std::to_string(captureGroup) + ".png");
                    ExportImage(guestFrame, name.string().c_str());
                }
            }
        }
    }
}

PS2Runtime::PS2Runtime()
{
    m_iopHost = std::make_unique<PS2IopHostAdapter>(*this);
    m_iopSubsystem = std::make_unique<ps2x::iop::IopSubsystem>(*m_iopHost);
    if (const char *enabled = std::getenv("PS2X_IOP_THREAD"); enabled && enabled[0] == '1')
    {
        m_iopHost->setPostSifCommands(true);
        m_iopSubsystem->enableThread(true);
    }

    m_eeScheduler = std::make_unique<EeScheduler>(*this);

    // Assign rather than memset: R5900Context's constructor zeroes itself and
    // then applies the COP0 reset values, which a memset here would discard.
    m_cpuContext = R5900Context{};

    // R0 is always zero in MIPS
    m_cpuContext.r[0] = _mm_set1_epi32(0);
    m_cpuContext.vu0_vf[0] = _mm_set_ps(1.0f, 0.0f, 0.0f, 0.0f);
    m_cpuContext.vu0_q = 1.0f;
    m_cpuContext.vu0_r = _mm_castsi128_ps(_mm_set1_epi32(0x3F800000));

    // Stack pointer (SP) and global pointer (GP) will be set by the loaded ELF

    m_loadedModules.clear();
    m_guestHeapBlocks.clear();
    m_guestHeapBase = kGuestHeapDefaultBase;
    m_guestHeapEnd = kGuestHeapDefaultBase;
    m_guestHeapLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    m_guestHeapSuggestedBase = kGuestHeapDefaultBase;
    m_guestHeapConfigured = false;
    m_asyncCallbackStackFloor = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    m_asyncCallbackStackTop = PS2_RAM_SIZE;
}

void PS2Runtime::setDebugUiCallbacks(DebugUiCallback initCallback,
                                     DebugUiCallback drawCallback,
                                     DebugUiCallback shutdownCallback,
                                     void *userData)
{
    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }

    m_debugUiInitCallback = initCallback;
    m_debugUiDrawCallback = drawCallback;
    m_debugUiShutdownCallback = shutdownCallback;
    m_debugUiUserData = userData;
}

PS2Runtime::~PS2Runtime()
{
    try
    {
        requestStop();
        m_iopSubsystem.reset();
        m_iopHost.reset();
#if defined(PLATFORM_VITA)
        m_audioBackend.stopAll();
        m_audioBackend.setAudioReady(false);
#else
        if (IsAudioDeviceReady())
        {
            CloseAudioDevice();
            m_audioBackend.setAudioReady(false);
        }
#endif
        if (m_debugUiInitialized && m_debugUiShutdownCallback)
        {
            m_debugUiShutdownCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = false;
        }

        if (IsWindowReady())
        {
            CloseWindow();
        }

        m_loadedModules.clear();
    }
    catch (const std::exception &e)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "[~PS2Runtime] cleanup exception: unknown" << std::endl;
    }
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModule(std::string_view path, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModule(path, arguments, argumentSize);
}

ps2x::iop::ModuleLoadResult PS2Runtime::loadIopModuleBuffer(uint32_t guestAddress, const void *arguments, uint32_t argumentSize)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->loadModuleBuffer(guestAddress, arguments, argumentSize);
}

bool PS2Runtime::stopIopModule(int32_t moduleId, int32_t *result)
{
    auto scope = m_iopHost->enterCall(nullptr, m_memory.getRDRAM());
    return m_iopSubsystem->stopModule(moduleId, result);
}

ps2x::iop::RpcAbi PS2Runtime::selectIopRpcAbi(const ps2x::iop::RpcAbiRequest &request) const
{
    return m_iopSubsystem->selectRpcAbi(request);
}

int32_t PS2Runtime::findIopModuleByAddress(uint32_t iopAddress) const noexcept
{
    return m_iopSubsystem->findModuleByAddress(iopAddress);
}

bool PS2Runtime::canBindIopRpc(uint32_t sid) const noexcept
{
    return m_iopSubsystem->canBindRpc(sid);
}

ps2x::iop::RpcResult PS2Runtime::handleIopRpc(uint8_t *rdram, R5900Context *ctx, ps2x::iop::RpcRequest request)
{
    auto scope = m_iopHost->enterCall(ctx, rdram);
    request.callToken = scope.token();
    return m_iopSubsystem->handleRpc(request);
}

void PS2Runtime::notifyIopSifTransfer(uint8_t *rdram, const ps2x::iop::SifTransfer &transfer)
{
    auto scope = m_iopHost->enterCall(nullptr, rdram);
    m_iopSubsystem->onSifTransfer(transfer);
}

void PS2Runtime::advanceIopEeCycles(uint64_t eeCycles) noexcept
{
    if (m_iopSubsystem->threadEnabled())
    {
        m_iopSubsystem->publishEeCycles(eeCycles);
        return;
    }
    m_iopSubsystem->runEeCycles(eeCycles);
}

void PS2Runtime::resetIop()
{
    m_iopSubsystem->reset();
}

ps2x::iop::DebugSnapshot PS2Runtime::iopDebugSnapshot() const
{
    return m_iopSubsystem->debugSnapshot();
}

uint32_t PS2Runtime::allocateIopMemory(uint32_t size, uint32_t alignment)
{
    return m_iopSubsystem ? m_iopSubsystem->allocateMemory(size, alignment) : 0u;
}

bool PS2Runtime::freeIopMemory(uint32_t address)
{
    return m_iopSubsystem && m_iopSubsystem->freeMemory(address);
}

bool PS2Runtime::readIopMemory(uint32_t address, void *destination, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->readMemory(address, destination, size);
}

bool PS2Runtime::writeIopMemory(uint32_t address, const void *source, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->writeMemory(address, source, size);
}

bool PS2Runtime::zeroIopMemory(uint32_t address, size_t size)
{
    return m_iopSubsystem && m_iopSubsystem->zeroMemory(address, size);
}

bool PS2Runtime::isIopMemoryRange(uint32_t address, size_t size) const
{
    return m_iopSubsystem && m_iopSubsystem->isMemoryRange(address, size);
}

bool PS2Runtime::syncCoreSubsystems()
{
    uint8_t *const rdram = m_memory.getRDRAM();
    uint8_t *const gsVram = m_memory.getGSVRAM();
    if (!rdram || !gsVram)
    {
        return false;
    }

    if (m_boundRdram == rdram && m_boundGSVram == gsVram)
    {
        return true;
    }

    m_gs.init(gsVram, static_cast<uint32_t>(PS2_GS_VRAM_SIZE), &m_memory.gs());
    m_gifArbiter.setProcessPacketFn([this](const uint8_t *data, uint32_t size)
                                    { m_gs.processGIFPacket(data, size); });
    m_memory.setGifArbiter(&m_gifArbiter);
    m_memory.setVu1MscalCallback([this](uint32_t startPC, uint32_t top, uint32_t itop)
                                 {
                                     R5900Context *cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                     if (!cpuContext)
                                     {
                                         cpuContext = &m_cpuContext;
                                     }
#ifdef PS2X_HAVE_KZVU
                                     if (runCompiledVu1(m_memory, cpuContext->vu0_fbrst, cpuContext->vu0_vpu_stat, startPC, top, itop))
                                         return;
#endif
                                     m_vu1.state().dBitEnabled =
                                         (cpuContext->vu0_fbrst & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled =
                                         (cpuContext->vu0_fbrst & (1u << 11)) != 0u;
                                     m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                   m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                   m_gs, &m_memory, startPC, top, itop, 65536);
                                     cpuContext->vu0_vpu_stat =
                                         (cpuContext->vu0_vpu_stat & ~0x0600u) |
                                         (m_vu1.state().stoppedByD ? 0x0200u : 0u) |
                                         (m_vu1.state().stoppedByT ? 0x0400u : 0u); });
    m_memory.setVu1MscntCallback([this](uint32_t top, uint32_t itop)
                                 {
                                     R5900Context *cpuContext = m_eeScheduler ? m_eeScheduler->currentContext() : nullptr;
                                     if (!cpuContext)
                                     {
                                         cpuContext = &m_cpuContext;
                                     }
#ifdef PS2X_HAVE_KZVU
                                     if (runCompiledVu1(m_memory, cpuContext->vu0_fbrst, cpuContext->vu0_vpu_stat, UINT32_MAX, top, itop))
                                         return;
#endif
                                     m_vu1.state().dBitEnabled =
                                         (cpuContext->vu0_fbrst & (1u << 10)) != 0u;
                                     m_vu1.state().tBitEnabled =
                                         (cpuContext->vu0_fbrst & (1u << 11)) != 0u;
                                     m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,
                                                  m_memory.getVU1Data(), PS2_VU1_DATA_SIZE,
                                                  m_gs, &m_memory, top, itop, 65536);
                                     cpuContext->vu0_vpu_stat =
                                         (cpuContext->vu0_vpu_stat & ~0x0600u) |
                                         (m_vu1.state().stoppedByD ? 0x0200u : 0u) |
                                         (m_vu1.state().stoppedByT ? 0x0400u : 0u); });
    resetIop();
    m_vu0.reset();
    m_vu1.reset();

    m_boundRdram = rdram;
    m_boundGSVram = gsVram;
    return true;
}

bool PS2Runtime::initialize(const char *title)
{
    if (std::getenv("TC4_SUPER_SYSTEM256"))
        title = "Cobra The Arcade World - Windows Prototype";
#if defined(PS2X_HAVE_KZVU) || defined(PS2X_HAVE_KZGS)
    ps2xUseLocalAssertionHandler();
#endif
    try
    {
        if (!m_memory.initialize())
        {
            std::cerr << "Failed to initialize PS2 memory" << std::endl;
            return false;
        }

        if (!syncCoreSubsystems())
        {
            std::cerr << "Failed to bind runtime core subsystems" << std::endl;
            return false;
        }
#if defined(PLATFORM_VITA)
        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title); // raylib vita does not support audio
#else
        const bool hiddenProbe = std::getenv("VPN3_HIDDEN_PROBE") != nullptr;
        unsigned int windowFlags = hiddenProbe ? FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED
                                               : FLAG_WINDOW_RESIZABLE;
#ifdef PS2X_HAVE_KZGS
        const bool probePresentSize = hiddenProbe && std::getenv("VPN3_TEST_PRESENT_SIZE");
        const bool arcadeWindow = !hiddenProbe && std::getenv("VPN3_PLAY") && std::getenv("VPN3_RESOLUTION");
        const bool startFullscreen = arcadeWindow && cbrWindowMode() != 2;
        const bool sharedScreen = arcadeWindow && vpn3::splitScreen() != vpn3::SplitScreen::Off;
        if (probePresentSize || sharedScreen)
            windowFlags |= FLAG_WINDOW_UNDECORATED;
        if (startFullscreen)
            windowFlags |= FLAG_WINDOW_HIDDEN;
#endif
        if(std::getenv("TC4_LINK_WINDOW_TEST"))windowFlags|=FLAG_WINDOW_HIDDEN | FLAG_WINDOW_UNFOCUSED;
        SetConfigFlags(windowFlags);
#ifdef PS2X_HAVE_KZGS
        if (probePresentSize)
        {
            const auto &resolution = vpn3::selectedResolution();
            InitWindow(cbrwide::test().ultra ? resolution.height*7/3 : resolution.width, resolution.height, title);
        }
        else
#endif
            InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);
#ifdef PS2X_HAVE_KZGS
        if (arcadeWindow)
        {
            const auto &resolution = vpn3::selectedResolution();
            if (sharedScreen) {
                const int monitor = GetCurrentMonitor();
                const auto origin = GetMonitorPosition(monitor);
                const int full = GetMonitorWidth(monitor);
                const int half = full / 2;
                const bool right = std::getenv("CBR_PAIR_SIDE")[0]=='2';
                SetWindowSize(right ? full-half : half, GetMonitorHeight(monitor));
                SetWindowPosition(static_cast<int>(origin.x)+(right?half:0),static_cast<int>(origin.y));
                std::fprintf(stderr,"[CBR split] P%s %s client=%dx%d\n",std::getenv("CBR_PAIR_SIDE"),
                    std::getenv("CBR_PAIR_SPLIT"),GetScreenWidth(),GetScreenHeight());
            } else cbrSetWindowMode(cbrWindowMode());
            setVpn3ResolutionTitle(resolution);
            if (startFullscreen)
            {
                if(!std::getenv("TC4_LINK_WINDOW_TEST"))ClearWindowState(FLAG_WINDOW_HIDDEN);
                SetWindowFocused();
            }
        }
#endif
        if (!hiddenProbe || std::getenv("VPN3_TEST_HOST_AUDIO"))
        {
            InitAudioDevice();
            if (hiddenProbe && IsAudioDeviceReady())
                SetMasterVolume(0.0f);
            m_audioBackend.setAudioReady(IsAudioDeviceReady());
        }
#endif
        SetTargetFPS(60);
        if (m_debugUiInitCallback)
        {
            m_debugUiInitCallback(*this, m_debugUiUserData);
            m_debugUiInitialized = true;
        }

        return true;
    }
    catch (const std::exception &e)
    {
        std::cerr << "Failed to initialize PS2 runtime: " << e.what() << std::endl;
    }
    catch (...)
    {
        std::cerr << "Failed to initialize PS2 runtime: unknown exception" << std::endl;
    }

    return false;
}

bool PS2Runtime::loadELF(const std::string &elfPath)
{
    configureIoPathsFromElf(elfPath);

    std::ifstream file(elfPath, std::ios::binary);
    if (!file)
    {
        std::cerr << "Failed to open ELF file: " << elfPath << std::endl;
        return false;
    }

    file.seekg(0, std::ios::end);
    const std::streamoff fileSize = file.tellg();
    if (fileSize < static_cast<std::streamoff>(sizeof(ElfHeader)))
    {
        std::cerr << "ELF file is too small: " << elfPath << std::endl;
        return false;
    }
    file.seekg(0, std::ios::beg);

    ElfHeader header{};
    if (!file.read(reinterpret_cast<char *>(&header), sizeof(header)))
    {
        std::cerr << "Failed to read ELF header from: " << elfPath << std::endl;
        return false;
    }

    if (header.magic != ELF_MAGIC)
    {
        std::cerr << "Invalid ELF magic number" << std::endl;
        return false;
    }

    if (header.elf_class != 1u || header.endianness != 1u)
    {
        std::cerr << "Unsupported ELF format (expected 32-bit little-endian)." << std::endl;
        return false;
    }

    if (header.machine != EM_MIPS || header.type != ET_EXEC)
    {
        std::cerr << "Not a MIPS executable ELF file" << std::endl;
        return false;
    }

    if (header.phnum != 0u && header.phentsize < sizeof(ProgramHeader))
    {
        std::cerr << "Unsupported ELF program-header entry size: " << header.phentsize << std::endl;
        return false;
    }

    const uint64_t programHeaderTableEnd =
        static_cast<uint64_t>(header.phoff) +
        static_cast<uint64_t>(header.phnum) * static_cast<uint64_t>(header.phentsize);
    if (programHeaderTableEnd > static_cast<uint64_t>(fileSize))
    {
        std::cerr << "ELF program-header table is out of range." << std::endl;
        return false;
    }

    m_cpuContext.pc = header.entry;
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);

    uint32_t maxLoadedRdramEnd = kGuestHeapDefaultBase;
    uint32_t moduleBase = std::numeric_limits<uint32_t>::max();
    uint32_t moduleEnd = 0u;
    bool loadedAnySegment = false;

    for (uint16_t i = 0; i < header.phnum; i++)
    {
        const uint64_t phOffset =
            static_cast<uint64_t>(header.phoff) +
            static_cast<uint64_t>(i) * static_cast<uint64_t>(header.phentsize);
        if (phOffset + sizeof(ProgramHeader) > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF program header " << i << " is out of range." << std::endl;
            return false;
        }

        ProgramHeader ph{};
        file.seekg(static_cast<std::streamoff>(phOffset), std::ios::beg);
        if (!file.read(reinterpret_cast<char *>(&ph), sizeof(ph)))
        {
            std::cerr << "Failed to read ELF program header " << i << std::endl;
            return false;
        }

        if (ph.type != PT_LOAD || ph.memsz == 0u)
        {
            continue;
        }

        if (ph.filesz > ph.memsz)
        {
            std::cerr << "ELF segment " << i << " has filesz > memsz." << std::endl;
            return false;
        }

        const uint64_t segmentFileEnd = static_cast<uint64_t>(ph.offset) + static_cast<uint64_t>(ph.filesz);
        if (segmentFileEnd > static_cast<uint64_t>(fileSize))
        {
            std::cerr << "ELF segment " << i << " exceeds file bounds." << std::endl;
            return false;
        }

        const bool scratch =
            ph.vaddr >= PS2_SCRATCHPAD_BASE &&
            ph.vaddr < (PS2_SCRATCHPAD_BASE + PS2_SCRATCHPAD_SIZE);

        uint32_t physAddr = 0u;
        try
        {
            physAddr = m_memory.translateAddress(ph.vaddr);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Failed to translate ELF segment " << i
                      << " virtual address 0x" << std::hex << ph.vaddr
                      << std::dec << ": " << e.what() << std::endl;
            return false;
        }
        const uint64_t regionSize = scratch ? static_cast<uint64_t>(PS2_SCRATCHPAD_SIZE)
                                            : static_cast<uint64_t>(PS2_RAM_SIZE);
        const uint64_t segmentMemEnd = static_cast<uint64_t>(physAddr) + static_cast<uint64_t>(ph.memsz);
        if (segmentMemEnd > regionSize)
        {
            std::cerr << "ELF segment " << i << " exceeds "
                      << (scratch ? "scratchpad" : "RDRAM")
                      << " bounds (vaddr=0x" << std::hex << ph.vaddr
                      << " memsz=0x" << ph.memsz << std::dec << ")." << std::endl;
            return false;
        }

        uint8_t *destBase = scratch ? m_memory.getScratchpad() : m_memory.getRDRAM();
        if (!destBase)
        {
            std::cerr << "ELF segment " << i << " has no destination memory backing." << std::endl;
            return false;
        }

        uint8_t *dest = destBase + physAddr;
        if (ph.filesz > 0u)
        {
            file.seekg(static_cast<std::streamoff>(ph.offset), std::ios::beg);
            if (!file.read(reinterpret_cast<char *>(dest), ph.filesz))
            {
                std::cerr << "Failed to read ELF segment " << i << " payload." << std::endl;
                return false;
            }
        }

        if (ph.memsz > ph.filesz)
        {
            std::memset(dest + ph.filesz, 0, ph.memsz - ph.filesz);
        }

        RUNTIME_LOG("Loading segment: 0x" << std::hex << ph.vaddr
                                          << " - 0x" << (static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz))
                                          << " (filesz: 0x" << ph.filesz
                                          << ", memsz: 0x" << ph.memsz << ")"
                                          << std::dec << std::endl);

        if (!scratch)
        {
            maxLoadedRdramEnd = std::max(maxLoadedRdramEnd, static_cast<uint32_t>(segmentMemEnd));
        }

        if (ph.flags & 0x1u) // PF_X
        {
            const uint64_t execEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.filesz);
            if (execEnd <= std::numeric_limits<uint32_t>::max())
            {
                m_memory.registerCodeRegion(ph.vaddr, static_cast<uint32_t>(execEnd));
            }
        }

        loadedAnySegment = true;
        moduleBase = std::min(moduleBase, ph.vaddr);
        const uint64_t segmentVirtualEnd = static_cast<uint64_t>(ph.vaddr) + static_cast<uint64_t>(ph.memsz);
        const uint32_t clampedVirtualEnd =
            (segmentVirtualEnd > std::numeric_limits<uint32_t>::max())
                ? std::numeric_limits<uint32_t>::max()
                : static_cast<uint32_t>(segmentVirtualEnd);
        moduleEnd = std::max(moduleEnd, clampedVirtualEnd);
    }

    if (!loadedAnySegment)
    {
        std::cerr << "ELF contains no loadable PT_LOAD segments." << std::endl;
        return false;
    }

    if (maxLoadedRdramEnd > PS2_RAM_SIZE)
    {
        maxLoadedRdramEnd = PS2_RAM_SIZE;
    }

    const uint32_t paddedEnd = (maxLoadedRdramEnd > (PS2_RAM_SIZE - kGuestHeapSafetyPad))
                                   ? PS2_RAM_SIZE
                                   : (maxLoadedRdramEnd + kGuestHeapSafetyPad);
    const uint32_t suggestedHeapBase = alignGuestHeapValue(paddedEnd, kGuestHeapDefaultAlignment);
    {
        std::lock_guard<std::mutex> lock(m_guestHeapMutex);
        if (!m_guestHeapConfigured)
        {
            const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
            m_guestHeapSuggestedBase = std::min(suggestedHeapBase, hardLimit);
            m_guestHeapBase = m_guestHeapSuggestedBase;
            m_guestHeapEnd = m_guestHeapSuggestedBase;
            m_guestHeapLimit = hardLimit;
        }
    }
    {
        std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
        const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
        m_asyncCallbackStackFloor = std::min(std::max(hardLimit, suggestedHeapBase), PS2_RAM_SIZE);
        m_asyncCallbackStackTop = PS2_RAM_SIZE;
    }

    LoadedModule module;
    module.name = elfPath.substr(elfPath.find_last_of("/\\") + 1);
    module.baseAddress = (moduleBase == std::numeric_limits<uint32_t>::max()) ? 0x00100000u : moduleBase;
    module.size = (moduleEnd > module.baseAddress) ? static_cast<size_t>(moduleEnd - module.baseAddress) : 0u;
    module.active = true;

    m_loadedModules.push_back(module);

    uint32_t elfCrc32 = 0u;
    const bool elfCrc32Valid = computeFileCrc32(elfPath, elfCrc32);
    if (!elfCrc32Valid)
    {
        std::cerr << "[ps2xIOP] failed to compute ELF CRC32 for '" << elfPath << "'" << std::endl;
    }
    ps2x::iop::GameIdentity identity;
    identity.elfName = module.name;
    identity.entryPoint = m_cpuContext.pc;
    identity.crc32 = elfCrc32;
    std::string romError;
    if (!m_romDevice.configure(identity, &romError))
    {
        std::cerr << "[ROM0] failed to configure profile: " << romError << std::endl;
        return false;
    }

    m_iopSubsystem->reset();

    ps2_game_overrides::applyMatching(*this,
                                      elfPath,
                                      m_cpuContext.pc,
                                      elfCrc32,
                                      elfCrc32Valid);

    RUNTIME_LOG("ELF file loaded successfully. Entry point: 0x" << std::hex << m_cpuContext.pc << std::dec);
    return true;
}

const PS2Runtime::IoPaths &PS2Runtime::getIoPaths()
{
    return runtimeIoPaths();
}

void PS2Runtime::setIoPaths(const IoPaths &paths)
{
    IoPaths normalized = paths;
    normalized.elfPath = normalizeAbsolutePath(normalized.elfPath);
    normalized.elfDirectory = normalizeAbsolutePath(normalized.elfDirectory);
    normalized.hostRoot = normalizeAbsolutePath(normalized.hostRoot);
    normalized.cdRoot = normalizeAbsolutePath(normalized.cdRoot);
    normalized.mcRoot = normalizeAbsolutePath(normalized.mcRoot);
    normalized.cdImage = normalizeAbsolutePath(normalized.cdImage);

    if (normalized.elfDirectory.empty() && !normalized.elfPath.empty())
    {
        normalized.elfDirectory = normalized.elfPath.parent_path();
    }

    if (normalized.hostRoot.empty())
    {
        normalized.hostRoot = normalized.elfDirectory;
    }
    if (normalized.cdRoot.empty())
    {
        normalized.cdRoot = normalized.elfDirectory;
    }
    if (normalized.mcRoot.empty())
    {
        normalized.mcRoot = normalized.elfDirectory / (cobraPairSide()==1 ? "duo/p1/mc0" : cobraPairSide()==2 ? "duo/p2/mc0" : "mc0");
    }

    if(cobraPairSide()) normalized.mcRoot=std::filesystem::current_path()/(cobraPairSide()==1?"duo/p1/mc0":"duo/p2/mc0");
    runtimeIoPaths() = normalized;
}

void PS2Runtime::configureIoPathsFromElf(const std::string &elfPath)
{
    IoPaths paths = runtimeIoPaths();
    paths.elfPath = normalizeAbsolutePath(std::filesystem::path(elfPath));
    if (!paths.elfPath.empty())
    {
        paths.elfDirectory = paths.elfPath.parent_path();
    }

    if (!paths.elfDirectory.empty())
    {
        paths.hostRoot = paths.elfDirectory;
        paths.cdRoot = paths.elfDirectory;
        paths.mcRoot = paths.elfDirectory / (cobraPairSide()==1 ? "duo/p1/mc0" : cobraPairSide()==2 ? "duo/p2/mc0" : "mc0");
    }

    setIoPaths(paths);
}

namespace
{
    bool generatedFunctionTableSlot(uint32_t address, uint32_t &slot)
    {
        if ((address & 3u) != 0u || g_ps2RecompiledFunctionTableSlotCount == 0u)
        {
            return false;
        }

        if (address < g_ps2RecompiledFunctionTableBase || address >= g_ps2RecompiledFunctionTableEnd)
        {
            return false;
        }

        const uint32_t offset = address - g_ps2RecompiledFunctionTableBase;
        slot = offset >> 2;
        return slot < g_ps2RecompiledFunctionTableSlotCount;
    }
}

bool PS2Runtime::replaceFunction(uint32_t address, RecompiledFunction func)
{
    uint32_t slot = 0u;
    if (!generatedFunctionTableSlot(address, slot))
    {
        std::cerr << "[function-table] cannot replace guest PC 0x" << std::hex << address
                  << ": outside generated dense table [0x" << g_ps2RecompiledFunctionTableBase
                  << ", 0x" << g_ps2RecompiledFunctionTableEnd << ")"
                  << std::dec << std::endl;
        return false;
    }

    g_ps2RecompiledFunctionTable[slot] = func;
    return true;
}

bool PS2Runtime::registerFunction(uint32_t address, RecompiledFunction func)
{
    return replaceFunction(address, func);
}

bool PS2Runtime::hasFunction(uint32_t address) const
{
    uint32_t slot = 0u;
    return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;
}

const char *describeGuestBranchKind(PS2Runtime::GuestBranchKind kind)
{
    switch (kind)
    {
    case PS2Runtime::GuestBranchKind::DirectJump:
        return "DirectJump";
    case PS2Runtime::GuestBranchKind::DirectCall:
        return "DirectCall";
    case PS2Runtime::GuestBranchKind::IndirectJump:
        return "IndirectJump";
    case PS2Runtime::GuestBranchKind::IndirectCall:
        return "IndirectCall";
    case PS2Runtime::GuestBranchKind::Return:
        return "Return";
    default:
        return "Unknown";
    }
}

PS2Runtime::RecompiledFunction PS2Runtime::lookupFunction(uint32_t address)
{
    pushDispatchPc(address);

    uint32_t slot = 0u;
    if (generatedFunctionTableSlot(address, slot))
    {
        RecompiledFunction fn = g_ps2RecompiledFunctionTable[slot];
        if (fn != nullptr)
        {
            return fn;
        }
    }

    std::cerr << "Error: No exact recompiled function for guest PC 0x" << std::hex << address
              << " tableBase=0x" << g_ps2RecompiledFunctionTableBase
              << " tableEnd=0x" << g_ps2RecompiledFunctionTableEnd
              << " codeRegion=" << (m_memory.isCodeAddress(address) ? "yes" : "no")
              << " trace=" << formatDispatchHistory()
              << std::dec << std::endl;

    static RecompiledFunction missingFunction = [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t badPc = ctx->pc;
        runtime->reportMissingFunction(rdram,
                                       ctx,
                                       badPc,
                                       0u,
                                       PS2Runtime::GuestBranchKind::IndirectJump,
                                       "dispatch");
    };

    return missingFunction;
}

void PS2Runtime::setMissingFunctionPolicy(MissingFunctionPolicy policy)
{
    m_missingFunctionPolicy.store(static_cast<uint32_t>(policy), std::memory_order_release);
}

PS2Runtime::MissingFunctionPolicy PS2Runtime::missingFunctionPolicy() const
{
    return static_cast<MissingFunctionPolicy>(m_missingFunctionPolicy.load(std::memory_order_acquire));
}

void PS2Runtime::resetMissingFunctionReportOnce()
{
    m_missingFunctionReports.store(0u, std::memory_order_release);
}

void PS2Runtime::reportMissingFunction(uint8_t *rdram,
                                       R5900Context *ctx,
                                       uint32_t targetPc,
                                       uint32_t sourcePc,
                                       GuestBranchKind kind,
                                       const char *debugName)
{
    const MissingFunctionPolicy policy = missingFunctionPolicy();
    // One line per distinct failure is what a play log needs; a game that keeps hitting missing
    // targets after the first would otherwise hide every later one, so report the first few.
    constexpr uint32_t kMaxMissingFunctionReports = 16u;
    const uint32_t reportIndex = m_missingFunctionReports.fetch_add(1u, std::memory_order_acq_rel);
    const bool firstReport = reportIndex < kMaxMissingFunctionReports;
    const bool breakOnce = reportIndex == 0u;

    const uint32_t pc = ctx->pc;
    const uint32_t ra = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[31], 0));
    const uint32_t sp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[29], 0));
    const uint32_t gp = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[28], 0));
    const uint32_t a0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[4], 0));
    const uint32_t a1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[5], 0));
    const uint32_t a2 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[6], 0));
    const uint32_t a3 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[7], 0));
    const uint32_t s0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[16], 0));
    const uint32_t s1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[17], 0));
    const uint32_t v0 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[2], 0));
    const uint32_t v1 = static_cast<uint32_t>(_mm_extract_epi32(ctx->r[3], 0));

    auto readGuestU32At = [rdram](uint32_t addr, uint32_t &out) -> bool
    {
        // TODO this !rdram exist only because of test fix those test later
        if (!rdram || addr > PS2_RAM_SIZE - sizeof(uint32_t))
        {
            out = 0u;
            return false;
        }

        std::memcpy(&out, rdram + addr, sizeof(uint32_t));
        return true;
    };

    auto readGuestU32Offset = [&readGuestU32At](uint32_t base, uint32_t offset, uint32_t &out) -> bool
    {
        if (base > PS2_RAM_SIZE - sizeof(uint32_t) || offset > PS2_RAM_SIZE - sizeof(uint32_t) - base)
        {
            out = 0u;
            return false;
        }

        return readGuestU32At(base + offset, out);
    };

    uint32_t a0Word0 = 0u;
    uint32_t a0Word4 = 0u;
    uint32_t a0Word8 = 0u;
    uint32_t a0WordC = 0u;
    const bool a0Readable =
        readGuestU32Offset(a0, 0x00u, a0Word0) &&
        readGuestU32Offset(a0, 0x04u, a0Word4) &&
        readGuestU32Offset(a0, 0x08u, a0Word8) &&
        readGuestU32Offset(a0, 0x0cu, a0WordC);

    uint32_t s0Word0 = 0u;
    uint32_t s0Word4 = 0u;
    uint32_t s0Word8 = 0u;
    uint32_t s0WordC = 0u;
    const bool s0Readable =
        readGuestU32Offset(s0, 0x00u, s0Word0) &&
        readGuestU32Offset(s0, 0x04u, s0Word4) &&
        readGuestU32Offset(s0, 0x08u, s0Word8) &&
        readGuestU32Offset(s0, 0x0cu, s0WordC);

    uint32_t recordWord0 = 0u;
    uint32_t recordWord4 = 0u;
    uint32_t recordWord8 = 0u;
    uint32_t recordWordC = 0u;
    const bool recordReadable =
        s0Readable && s0Word4 != 0u &&
        readGuestU32Offset(s0Word4, 0x00u, recordWord0) &&
        readGuestU32Offset(s0Word4, 0x04u, recordWord4) &&
        readGuestU32Offset(s0Word4, 0x08u, recordWord8) &&
        readGuestU32Offset(s0Word4, 0x0cu, recordWordC);

    uint32_t vtableSlot0 = 0u;
    uint32_t vtableSlot4 = 0u;
    uint32_t vtableSlot8 = 0u;
    uint32_t vtableSlotC = 0u;
    const bool vtableReadable =
        a0Readable && a0Word0 != 0u &&
        readGuestU32Offset(a0Word0, 0x00u, vtableSlot0) &&
        readGuestU32Offset(a0Word0, 0x04u, vtableSlot4) &&
        readGuestU32Offset(a0Word0, 0x08u, vtableSlot8) &&
        readGuestU32Offset(a0Word0, 0x0cu, vtableSlotC);

    if (firstReport)
    {
        std::ostringstream oss;
        oss << "[guest-branch:missing-target] kind=" << describeGuestBranchKind(kind)
            << " op=" << (debugName ? debugName : "<unknown>")
            << " source=0x" << std::hex << sourcePc
            << " target=0x" << targetPc
            << " pc=0x" << pc
            << " ra=0x" << ra
            << " sp=0x" << sp
            << " gp=0x" << gp
            << " a0=0x" << a0
            << " a1=0x" << a1
            << " a2=0x" << a2
            << " a3=0x" << a3
            << " s0=0x" << s0
            << " s1=0x" << s1
            << " v0=0x" << v0
            << " v1=0x" << v1
            << " a0Readable=" << (a0Readable ? "yes" : "no")
            << " a0[0]=0x" << a0Word0
            << " a0[4]=0x" << a0Word4
            << " a0[8]=0x" << a0Word8
            << " a0[c]=0x" << a0WordC
            << " s0Readable=" << (s0Readable ? "yes" : "no")
            << " s0[0]=0x" << s0Word0
            << " s0[4]=0x" << s0Word4
            << " s0[8]=0x" << s0Word8
            << " s0[c]=0x" << s0WordC
            << " recordReadable=" << (recordReadable ? "yes" : "no")
            << " record[0]=0x" << recordWord0
            << " record[4]=0x" << recordWord4
            << " record[8]=0x" << recordWord8
            << " record[c]=0x" << recordWordC
            << " vtableReadable=" << (vtableReadable ? "yes" : "no")
            << " vtbl[0]=0x" << vtableSlot0
            << " vtbl[4]=0x" << vtableSlot4
            << " vtbl[8]=0x" << vtableSlot8
            << " vtbl[c]=0x" << vtableSlotC
            << " codeRegion=" << (m_memory.isCodeAddress(targetPc) ? "yes" : "no")
            << " policy=" << static_cast<uint32_t>(policy)
            << " trace=" << formatDispatchHistory()
            << std::dec;

        static std::mutex s_missingFunctionLogMutex;
        {
            std::lock_guard<std::mutex> lock(s_missingFunctionLogMutex);
            std::cerr << oss.str() << std::endl;
        }
    }

    if (breakOnce && policy == MissingFunctionPolicy::BreakOnce)
    {
#if defined(_MSC_VER)
        __debugbreak();
#endif // TODO others breakpoints
    }

    if (ctx)
    {
        ctx->pc = targetPc;
    }

    if (policy == MissingFunctionPolicy::Stop)
    {
        requestStop();
    }
}

bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);
    if(isCall && targetPc==0x1d8930u && sourcePc==0x309abcu && cbrpanel::active()){
        // This is the game's post-format call (the guest stack is above 32 MiB).
        const unsigned ad=getRegU32(ctx,11)&0x3ffffffu;
        extern void cbrTestString(const unsigned char*,int,int,unsigned,unsigned long long);
        if(rdram && ad<PS2_RAM_SIZE-64 && getRegU32(ctx,28)==0x5a1ef0u)
            cbrTestString(rdram+ad,getRegU32(ctx,5),getRegU32(ctx,6),getRegU32(ctx,10),tc4wide::tick.load());
    }

    if(isCall && (targetPc==0x145200u || targetPc==0x2EE350u ||
                   targetPc==0x2F64B0u || targetPc==0x141910u || targetPc==0x2F65E0u)) {
        const auto cbrObserve=[&](uint32_t pc,uint32_t dest,const char* label,bool accepted) {
            static const bool trace=std::getenv("VPN3_HIDDEN_PROBE") && std::getenv("CBR_EVENT_TRACE");
            const bool output=accepted && cbrOutputEnabled();
            if(!trace && !output && !cbr_meter::get().enabled.load(std::memory_order_relaxed))return;
            if(!rdram || pc+4>PS2_RAM_SIZE || getRegU32(ctx,28)!=0x5A1EF0u)return;
            uint32_t word=0;
            std::memcpy(&word,rdram+pc,4);
            // The cabinet's own feedback selection is independent of the launcher setting.
            // In CBR2 GP-0x73A0 is checked at 0x2F65A4 and 0x2F6748, including for specials.
            static_assert(PS2_RAM_SIZE>=0x59AB54u);
            uint32_t guestEnabled=0;
            std::memcpy(&guestEnabled,rdram+0x59AB50,4);
            const bool match=word==(0x0C000000u|(dest>>2));
            const bool emit=accepted && match && guestEnabled==1;
            if(match && (accepted || pc==0x141694u))cbr_meter::get().accepted(accepted && pc==0x141670u);
            if(trace) {
                unsigned ammo=~0u,count=~0u,flags=0;
                const uint32_t p=getRegU32(ctx,5);
                if((pc==0x141670u || pc==0x141694u) && p>=0x100000u && p<=PS2_RAM_SIZE-0x28u && !(p&3)) {
                    std::memcpy(&ammo,rdram+p+0x20,4);
                    std::memcpy(&count,rdram+p+0x24,4);
                    std::memcpy(&flags,rdram+p+4,4);
                }
                std::fprintf(stderr,"[CBR event] frame=%llu type=%s valid=%d accepted=%d ammo=%u count=%u flags=%08x guest=%u emit=%d\n",
                    (unsigned long long)tc4wide::tick.load(),label,int(match),int(match && accepted),ammo,count,flags,guestEnabled,int(emit));
            } else if(emit && output) cbrOutputShot();
        };
        switch(sourcePc) {
        case 0x141670u:
            if(targetPc==0x145200u) cbrObserve(0x141670u,0x145200u,"normal",(getRegU32(ctx,16)&1u)!=0);
            break;
        case 0x2692B0u:
            if(targetPc==0x2EE350u) cbrObserve(0x2692B0u,0x2EE350u,"special",getRegU32(ctx,17)!=0);
            break;
        case 0x141660u:
            if(targetPc==0x2F64B0u) cbrObserve(0x141660u,0x2F64B0u,"normal_fx",false);
            break;
        case 0x141694u:
            if(targetPc==0x141910u) cbrObserve(0x141694u,0x141910u,"empty",false);
            break;
        case 0x2692F4u:
            if(targetPc==0x2F64B0u) cbrObserve(0x2692F4u,0x2F64B0u,"special_a",false);
            break;
        case 0x269334u:
            if(targetPc==0x2F64B0u) cbrObserve(0x269334u,0x2F64B0u,"special_b",false);
            break;
        case 0x14159Cu:
            if(targetPc==0x2F64B0u) cbrObserve(0x14159Cu,0x2F64B0u,"hold_a",false);
            break;
        case 0x1415DCu:
            if(targetPc==0x2F64B0u) cbrObserve(0x1415DCu,0x2F64B0u,"hold_b",false);
            break;
        case 0x22090Cu:
            if(targetPc==0x2F64B0u) cbrObserve(0x22090Cu,0x2F64B0u,"menu_a",false);
            break;
        case 0x22096Cu:
            if(targetPc==0x2F64B0u) cbrObserve(0x22096Cu,0x2F64B0u,"menu_b",false);
            break;
        case 0x305060u:
            if(targetPc==0x2F65E0u) cbrObserve(0x305060u,0x2F65E0u,"service",false);
            break;
        case 0x26A448u:
            if(targetPc==0x2F64B0u) cbrObserve(0x26A448u,0x2F64B0u,"lock",false);
            break;
        default: break;
        }
    }
    if(isCall) switch(sourcePc) {
    case 0x146790u: case 0x1467E4u: case 0x13DC48u: case 0x142248u: case 0x14284Cu: case 0x1428E4u: case 0x1429F8u: case 0x142C50u: case 0x26B0C8u: case 0x26B120u: case 0x25F438u: case 0x25FD90u: case 0x25FDE8u: case 0x25FF44u: case 0x25FF9Cu:
        cbrwide::branch(rdram,PS2_RAM_SIZE,sourcePc,targetPc,getRegU32(ctx,28),getRegU32(ctx,29),
                        getRegU32(ctx,4),getRegU32(ctx,5),getRegU32(ctx,16),getRegU32(ctx,17),
                        getRegU32(ctx,20),getRegU32(ctx,21));
        if(sourcePc==0x1467E4u)
            vpn3::lightgunAspectWidth().store(cbrwide::displayWide()?(cbrwide::ultraView()?21:16):4);
        break;
    default: break;
    }

    // Every inter-function transfer is also a deterministic EE safe point.
    // Backward edges inside generated functions use eeCheckpointDue(), while
    // this charge bounds straight-line call chains that have no local loop.
    if (m_eeScheduler && m_eeScheduler->checkpointDue(EeScheduler::kGuestDispatchCycles))
    {
        return false;
    }

    if (!isCall)
    {
        if (!hasFunction(targetPc))
        {
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }

        ctx->pc = targetPc;
        return false;
    }

    uint32_t targetSlot = 0u;
    const RecompiledFunction targetFn = generatedFunctionTableSlot(targetPc, targetSlot)
                                            ? g_ps2RecompiledFunctionTable[targetSlot]
                                            : nullptr;
    if (targetFn == nullptr)
    {
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            // if you need the app to keep open to open debug pannel change this to false
            return false;
        }

        return false;
    }

    pushDispatchPc(targetPc);
    const uint32_t entryPc = ctx->pc;
    const uint64_t checkpoint = m_eeScheduler->checkpointSequence();
    targetFn(rdram, ctx, this);

    if (isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    // A generated loop can yield at its entry address. Leave that PC intact
    // so the scheduler resumes the loop with its partially completed work.
    if (m_eeScheduler->checkpointSequence() != checkpoint)
        return false;

    if (ctx->pc == entryPc)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}

void PS2Runtime::SignalException(R5900Context *ctx, PS2Exception exception)
{
    if (exception == EXCEPTION_INTEGER_OVERFLOW)
    {
        HandleIntegerOverflow(ctx);
        return;
    }

    raiseCop0Exception(ctx, static_cast<uint32_t>(exception),
                       exception == EXCEPTION_TLB_REFILL);
}

void PS2Runtime::executeVU0Microprogram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    (void)rdram;

    uint8_t *const vu0Code = m_memory.getVU0Code();
    uint8_t *const vu0Data = m_memory.getVU0Data();
    const uint32_t startPC = address & ~0x7u;

    if (!vu0Code || !vu0Data || startPC + 8u > PS2_VU0_CODE_SIZE)
    {
        seedVu0IdleSuccess(ctx);
        return;
    }

#ifdef PS2X_HAVE_KZVU
    static const bool compiledTc4Vu0 = std::getenv("TC4_TEST_KZVU0") != nullptr;
    if (compiledTc4Vu0)
    {
        auto &backend = compiledVu(m_memory);
        if (backend.active)
        {
            static_assert(PS2_VU0_CODE_SIZE == kKzvu0CodeSize && PS2_VU0_DATA_SIZE == kKzvu0DataSize);
            if (!backend.vu0Memory)
            {
                backend.vu0Memory = &m_memory;
                backend.savedVu0Data = vu0Data;
                std::memcpy(kzvu0DataMem(), vu0Data, PS2_VU0_DATA_SIZE);
                m_memory.m_vu0Data = kzvu0DataMem();
                std::fprintf(stderr, "[TC4 VU0] microVU enabled\n");
            }
            const uint64_t generation = m_memory.getVU0CodeGeneration();
            if (backend.vu0CodeGeneration != generation)
            {
                std::memcpy(kzvu0CodeMem(), vu0Code, PS2_VU0_CODE_SIZE);
                kzvu0MicroWritten(0u, PS2_VU0_CODE_SIZE);
                backend.vu0CodeGeneration = generation;
                backend.cbrNative.valid=cbr_vucode::matches(vu0Code,PS2_VU0_CODE_SIZE);
            }
            Kzvu0Host host{
                reinterpret_cast<uint32_t (*)[4]>(ctx->vu0_vf), ctx->vi,
                reinterpret_cast<uint32_t *>(&ctx->vu0_acc), &ctx->vu0_status,
                &ctx->vu0_mac_flags, &ctx->vu0_clip_flags, &ctx->vu0_clip_flags2,
                reinterpret_cast<uint32_t *>(&ctx->vu0_r),
                reinterpret_cast<uint32_t *>(&ctx->vu0_i), reinterpret_cast<uint32_t *>(&ctx->vu0_q)};
            const auto result = backend.cbrNative.run(host,startPC,ctx->pc,ctx->vu0_fbrst);
            ctx->vu0_tpc = result.tpc;
            ctx->vu0_pc = result.tpc;
            ctx->vu0_vpu_stat = (ctx->vu0_vpu_stat & ~0xFFu) | result.vpuStat;
            return;
        }
    }
#endif

    m_vu0.reset();
    copyVu0ContextToState(ctx, m_vu0.state());
    m_vu0.execute(vu0Code, PS2_VU0_CODE_SIZE,
                  vu0Data, PS2_VU0_DATA_SIZE,
                  m_gs, &m_memory,
                  startPC, 0u, ctx->vu0_itop, 4096);
    copyVu0StateToContext(m_vu0.state(), ctx);
}

void PS2Runtime::vu0StartMicroProgram(uint8_t *rdram, R5900Context *ctx, uint32_t address)
{
    // VCALLMS and VCALLMSR both route here.
    executeVU0Microprogram(rdram, ctx, address);
}

void PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx)
{
    handleSyscall(rdram, ctx, 0);
}

void PS2Runtime::handleSyscall(uint8_t *rdram, R5900Context *ctx, uint32_t encodedSyscallId)
{
    if (ctx->in_delay_slot)
    {
        throw std::runtime_error("Attempted to execute a syscall inside a branch delay slot! "
                                 "This breaks the atomic basic block model and is structurally unsupported by the emulator.");
    }

    const uint32_t syscallId = (encodedSyscallId != 0u)
                                   ? encodedSyscallId
                                   : getRegU32(ctx, 3); // $v1 / $3 is the EE kernel syscall number

    if (ps2_syscalls::dispatchNumericSyscall(syscallId, rdram, ctx, this))
    {
        return;
    }

    // God help you
    ps2_syscalls::TODO(rdram, ctx, this, encodedSyscallId);
}

void PS2Runtime::handleBreak(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_BREAKPOINT);
}

void PS2Runtime::drainCompletedDmacHandlers(uint8_t *rdram)
{
    for (uint32_t cause : m_memory.consumeCompletedDmacCauses())
    {
        ps2_syscalls::dispatchDmacHandlersForCause(rdram, this, cause);
    }
}

void PS2Runtime::handleTrap(uint8_t *rdram, R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_TRAP);
}

void PS2Runtime::handleTLBR(uint8_t *rdram, R5900Context *ctx)
{
    uint32_t vpn = 0;
    uint32_t pfn = 0;
    uint32_t mask = 0;
    bool valid = false;

    const uint32_t index = ctx->cop0_index & 0x3Fu;
    if (!m_memory.tlbRead(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Preserve low ASID bits in EntryHi.
    ctx->cop0_entryhi = (ctx->cop0_entryhi & 0x00000FFFu) | (vpn & 0xFFFFF000u);
    ctx->cop0_entrylo0 = (ctx->cop0_entrylo0 & ~0x03FFFFC2u) |
                         ((pfn & 0x000FFFFFu) << 6) |
                         (valid ? 0x2u : 0u);
    ctx->cop0_pagemask = mask & 0x01FFE000u;
}

void PS2Runtime::handleTLBWI(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t index = ctx->cop0_index & 0x3Fu;
    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(index, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
    }
}

void PS2Runtime::handleTLBWR(uint8_t *rdram, R5900Context *ctx)
{
    const uint32_t entryCount = static_cast<uint32_t>(m_memory.tlbEntryCount());
    if (entryCount == 0)
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    const uint32_t wired = std::min(ctx->cop0_wired, entryCount - 1);
    uint32_t random = ctx->cop0_random % entryCount;
    if (random < wired)
    {
        random = wired;
    }

    const uint32_t vpn = ctx->cop0_entryhi & 0xFFFFF000u;
    const uint32_t pfn = (ctx->cop0_entrylo0 >> 6) & 0x000FFFFFu;
    const uint32_t mask = ctx->cop0_pagemask & 0x01FFE000u;
    const bool valid = (ctx->cop0_entrylo0 & 0x2u) != 0u;

    if (!m_memory.tlbWrite(random, vpn, pfn, mask, valid))
    {
        raiseCop0Exception(ctx, EXCEPTION_RESERVED_INSTRUCTION);
        return;
    }

    // Keep COP0 bookkeeping in sync with the selected slot.
    ctx->cop0_index = (ctx->cop0_index & ~0x3Fu) | (random & 0x3Fu);
    ctx->cop0_random = (random <= wired) ? (entryCount - 1) : (random - 1);
}

void PS2Runtime::handleTLBP(uint8_t *rdram, R5900Context *ctx)
{
    const int32_t index = m_memory.tlbProbe(ctx->cop0_entryhi & 0xFFFFF000u);
    if (index >= 0)
    {
        ctx->cop0_index = (ctx->cop0_index & ~0x8000003Fu) |
                          (static_cast<uint32_t>(index) & 0x3Fu);
    }
    else
    {
        // MIPS sets probe failure bit (P) in Index[31].
        ctx->cop0_index |= 0x80000000u;
    }
}

void PS2Runtime::clearLLBit(R5900Context *ctx)
{
    // LL/SC reservation is tracked separately from COP0 Status.
    ctx->llbit = 0;
    ctx->lladdr = 0;
}

uint32_t PS2Runtime::alignGuestHeapValue(uint32_t value, uint32_t alignment)
{
    if (alignment == 0)
    {
        return value;
    }

    const uint32_t mask = alignment - 1u;
    if (value > (std::numeric_limits<uint32_t>::max() - mask))
    {
        return std::numeric_limits<uint32_t>::max();
    }
    return (value + mask) & ~mask;
}

bool PS2Runtime::isGuestHeapAlignmentValid(uint32_t alignment)
{
    return alignment != 0u && (alignment & (alignment - 1u)) == 0u;
}

uint32_t PS2Runtime::normalizeGuestHeapAlignment(uint32_t alignment)
{
    if (!isGuestHeapAlignmentValid(alignment))
    {
        return kGuestHeapDefaultAlignment;
    }
    return std::max(alignment, kGuestHeapDefaultAlignment);
}

uint32_t PS2Runtime::clampGuestHeapBase(uint32_t guestBase) const
{
    uint32_t normalized = guestBase;
    if (normalized >= PS2_RAM_SIZE)
    {
        normalized &= PS2_RAM_MASK;
    }
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    return std::min(normalized, hardLimit);
}

uint32_t PS2Runtime::clampGuestHeapLimit(uint32_t guestLimit) const
{
    const uint32_t hardLimit = std::min(kGuestHeapHardLimit, PS2_RAM_SIZE);
    if (guestLimit == 0u || guestLimit > hardLimit)
    {
        return hardLimit;
    }
    return guestLimit;
}

void PS2Runtime::resetGuestHeapLocked(uint32_t guestBase, uint32_t guestLimit)
{
    uint32_t base = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    uint32_t limit = clampGuestHeapLimit(guestLimit);
    if (base == 0u)
    {
        const uint32_t fallbackBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
        base = alignGuestHeapValue(clampGuestHeapBase(fallbackBase), kGuestHeapDefaultAlignment);
    }

    if (limit <= base)
    {
        base = alignGuestHeapValue(clampGuestHeapBase(m_guestHeapSuggestedBase), kGuestHeapDefaultAlignment);
        limit = clampGuestHeapLimit(0u);
    }

    if (limit <= base)
    {
        base = 0u;
        limit = 0u;
    }

    m_guestHeapBlocks.clear();
    if (limit > base)
    {
        m_guestHeapBlocks.push_back({base, limit - base, true});
    }

    m_guestHeapBase = base;
    m_guestHeapEnd = base;
    m_guestHeapLimit = limit;
    m_guestHeapConfigured = true;
}

void PS2Runtime::ensureGuestHeapInitializedLocked()
{
    if (m_guestHeapConfigured)
    {
        return;
    }

    const uint32_t suggested = (m_guestHeapSuggestedBase == 0u) ? kGuestHeapDefaultBase : m_guestHeapSuggestedBase;
    resetGuestHeapLocked(suggested, clampGuestHeapLimit(0u));
}

int32_t PS2Runtime::findGuestHeapBlockIndexLocked(uint32_t guestAddr) const
{
    const uint32_t normalizedAddr = guestAddr & PS2_RAM_MASK;
    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock &block = m_guestHeapBlocks[i];
        if (!block.free && block.addr == normalizedAddr)
        {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

uint32_t PS2Runtime::allocateGuestBlockLocked(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    if (size > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    for (size_t i = 0; i < m_guestHeapBlocks.size(); ++i)
    {
        const GuestHeapBlock block = m_guestHeapBlocks[i];
        if (!block.free)
        {
            continue;
        }

        const uint64_t blockStart = block.addr;
        const uint64_t blockEnd = blockStart + static_cast<uint64_t>(block.size);
        const uint32_t alignedAddr = alignGuestHeapValue(block.addr, normalizedAlignment);
        if (alignedAddr < block.addr)
        {
            continue;
        }

        const uint64_t alignedStart = alignedAddr;
        if (alignedStart > blockEnd)
        {
            continue;
        }

        const uint64_t allocEnd = alignedStart + static_cast<uint64_t>(allocSize);
        if (allocEnd > blockEnd)
        {
            continue;
        }

        const uint32_t prefixSize = static_cast<uint32_t>(alignedStart - blockStart);
        const uint32_t suffixSize = static_cast<uint32_t>(blockEnd - allocEnd);

        std::vector<GuestHeapBlock> replacement;
        replacement.reserve(3);
        if (prefixSize > 0u)
        {
            replacement.push_back({block.addr, prefixSize, true});
        }
        replacement.push_back({alignedAddr, allocSize, false});
        if (suffixSize > 0u)
        {
            replacement.push_back({static_cast<uint32_t>(allocEnd), suffixSize, true});
        }

        m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
        m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i),
                                 replacement.begin(),
                                 replacement.end());

        m_guestHeapEnd = std::max(m_guestHeapEnd, static_cast<uint32_t>(allocEnd));
        return alignedAddr;
    }

    return 0u;
}

void PS2Runtime::coalesceGuestHeapLocked()
{
    if (m_guestHeapBlocks.empty())
    {
        return;
    }

    size_t i = 1;
    while (i < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &prev = m_guestHeapBlocks[i - 1];
        GuestHeapBlock &curr = m_guestHeapBlocks[i];
        const uint64_t prevEnd = static_cast<uint64_t>(prev.addr) + static_cast<uint64_t>(prev.size);
        if (prev.free && curr.free && prevEnd == curr.addr)
        {
            prev.size += curr.size;
            m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(i));
            continue;
        }
        ++i;
    }
}

void PS2Runtime::freeGuestBlockLocked(uint32_t guestAddr)
{
    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return;
    }

    m_guestHeapBlocks[static_cast<size_t>(index)].free = true;
    coalesceGuestHeapLocked();
}

void PS2Runtime::configureGuestHeap(uint32_t guestBase, uint32_t guestLimit)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    uint32_t normalizedBase = alignGuestHeapValue(clampGuestHeapBase(guestBase), kGuestHeapDefaultAlignment);
    if (normalizedBase == 0u)
    {
        normalizedBase = (m_guestHeapSuggestedBase != 0u) ? m_guestHeapSuggestedBase : kGuestHeapDefaultBase;
    }
    m_guestHeapSuggestedBase = normalizedBase;
    resetGuestHeapLocked(normalizedBase, guestLimit);
}

uint32_t PS2Runtime::guestMalloc(uint32_t size, uint32_t alignment)
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    return allocateGuestBlockLocked(size, alignment);
}

uint32_t PS2Runtime::guestCalloc(uint32_t count, uint32_t size, uint32_t alignment)
{
    if (count == 0u || size == 0u)
    {
        return 0u;
    }
    if (count > (std::numeric_limits<uint32_t>::max() / size))
    {
        return 0u;
    }

    const uint32_t totalSize = count * size;
    const uint32_t guestAddr = guestMalloc(totalSize, alignment);
    if (guestAddr != 0u)
    {
        uint8_t *rdram = m_memory.getRDRAM();
        if (rdram)
        {
            uint32_t physAddr = guestAddr & PS2_RAM_MASK;
            if (physAddr + totalSize <= PS2_RAM_SIZE)
                std::memset(rdram + physAddr, 0, totalSize);
        }
    }

    return guestAddr;
}

uint32_t PS2Runtime::guestRealloc(uint32_t guestAddr, uint32_t newSize, uint32_t alignment)
{
    if (guestAddr == 0u)
    {
        return guestMalloc(newSize, alignment);
    }
    if (newSize == 0u)
    {
        guestFree(guestAddr);
        return 0u;
    }

    if (newSize > (std::numeric_limits<uint32_t>::max() - (kGuestHeapDefaultAlignment - 1u)))
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t requestedSize = alignGuestHeapValue(newSize, kGuestHeapDefaultAlignment);

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();

    const int32_t index = findGuestHeapBlockIndexLocked(guestAddr);
    if (index < 0)
    {
        return 0u;
    }

    const size_t blockIndex = static_cast<size_t>(index);
    const uint32_t oldAddr = m_guestHeapBlocks[blockIndex].addr;
    const uint32_t oldSize = m_guestHeapBlocks[blockIndex].size;

    if (requestedSize <= oldSize)
    {
        if (requestedSize < oldSize)
        {
            const uint32_t tailAddr = oldAddr + requestedSize;
            const uint32_t tailSize = oldSize - requestedSize;
            m_guestHeapBlocks[blockIndex].size = requestedSize;
            m_guestHeapBlocks.insert(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u),
                                     GuestHeapBlock{tailAddr, tailSize, true});
            coalesceGuestHeapLocked();
        }
        return oldAddr;
    }

    if (blockIndex + 1u < m_guestHeapBlocks.size())
    {
        GuestHeapBlock &next = m_guestHeapBlocks[blockIndex + 1u];
        const uint64_t blockEnd = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].addr) +
                                  static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size);
        if (next.free && blockEnd == next.addr)
        {
            const uint64_t combined = static_cast<uint64_t>(m_guestHeapBlocks[blockIndex].size) +
                                      static_cast<uint64_t>(next.size);
            if (combined >= requestedSize)
            {
                const uint32_t extraNeeded = requestedSize - m_guestHeapBlocks[blockIndex].size;
                m_guestHeapBlocks[blockIndex].size = requestedSize;
                if (next.size == extraNeeded)
                {
                    m_guestHeapBlocks.erase(m_guestHeapBlocks.begin() + static_cast<std::ptrdiff_t>(blockIndex + 1u));
                }
                else
                {
                    next.addr += extraNeeded;
                    next.size -= extraNeeded;
                }
                m_guestHeapEnd = std::max(m_guestHeapEnd, oldAddr + requestedSize);
                return oldAddr;
            }
        }
    }

    const uint32_t newAddr = allocateGuestBlockLocked(newSize, normalizedAlignment);
    if (newAddr == 0u)
    {
        return 0u;
    }

    uint8_t *rdram = m_memory.getRDRAM();
    if (rdram)
    {
        const uint32_t copyBytes = std::min(oldSize, newSize);
        uint32_t dstPhys = newAddr & PS2_RAM_MASK;
        uint32_t srcPhys = oldAddr & PS2_RAM_MASK;
        if (dstPhys + copyBytes <= PS2_RAM_SIZE && srcPhys + copyBytes <= PS2_RAM_SIZE)
            std::memmove(rdram + dstPhys, rdram + srcPhys, copyBytes);
    }

    freeGuestBlockLocked(oldAddr);
    return newAddr;
}

void PS2Runtime::guestFree(uint32_t guestAddr)
{
    if (guestAddr == 0u)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    ensureGuestHeapInitializedLocked();
    freeGuestBlockLocked(guestAddr);
}

uint32_t PS2Runtime::guestHeapBase() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapBase : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapEnd() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapEnd : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::guestHeapLimit() const
{
    std::lock_guard<std::mutex> lock(m_guestHeapMutex);
    return m_guestHeapConfigured ? m_guestHeapLimit : m_guestHeapSuggestedBase;
}

uint32_t PS2Runtime::reserveAsyncCallbackStack(uint32_t size, uint32_t alignment)
{
    if (size == 0u)
    {
        return 0u;
    }

    const uint32_t normalizedAlignment = normalizeGuestHeapAlignment(alignment);
    const uint32_t allocSize = alignGuestHeapValue(size, kGuestHeapDefaultAlignment);
    if (allocSize == 0u)
    {
        return 0u;
    }

    std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
    uint32_t top = m_asyncCallbackStackTop;
    if (top > PS2_RAM_SIZE)
    {
        top = PS2_RAM_SIZE;
    }
    top &= ~(kGuestHeapDefaultAlignment - 1u);

    if (top <= allocSize)
    {
        return 0u;
    }

    uint32_t base = top - allocSize;
    base &= ~(normalizedAlignment - 1u);
    if (base < m_asyncCallbackStackFloor || base >= top)
    {
        return 0u;
    }

    m_asyncCallbackStackTop = base;
    return top - 0x10u;
}

void PS2Runtime::excludeAsyncCallbackStackRange(uint32_t base, uint32_t end)
{
    std::lock_guard<std::mutex> lock(m_asyncCallbackStackMutex);
    if (end <= m_asyncCallbackStackFloor || base >= m_asyncCallbackStackTop)
    {
        return;
    }
    if (base < m_asyncCallbackStackFloor)
    {
        std::cerr << "[runtime] stack range 0x" << std::hex << base << "-0x" << end
                  << " covers the async callback stack area starting at 0x" << m_asyncCallbackStackFloor
                  << std::dec << "; callbacks may corrupt it" << std::endl;
        return;
    }
    m_asyncCallbackStackTop = base & ~(kGuestHeapDefaultAlignment - 1u);
}

uint8_t PS2Runtime::Load8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read8(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint16_t PS2Runtime::Load16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read16(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint32_t PS2Runtime::Load32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read32(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

uint64_t PS2Runtime::Load64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read64(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return 0;
    }
}

__m128i PS2Runtime::Load128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr)
{
    try
    {
        return m_memory.read128(vaddr);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_LOAD);
        return _mm_setzero_si128();
    }
}

void PS2Runtime::Store8(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint8_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 1u, value, 0u, "WRITE8", ctx);
    try
    {
        m_memory.write8(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store16(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint16_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 2u, value, 0u, "WRITE16", ctx);
    try
    {
        m_memory.write16(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store32(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint32_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 4u, value, 0u, "WRITE32", ctx);
    try
    {
        m_memory.write32(vaddr, value);
        drainCompletedDmacHandlers(rdram);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store64(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, uint64_t value)
{
    ps2TraceGuestWrite(rdram, vaddr, 8u, value, 0u, "WRITE64", ctx);
    try
    {
        m_memory.write64(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::Store128(uint8_t *rdram, R5900Context *ctx, uint32_t vaddr, __m128i value)
{
    alignas(16) uint64_t _parts[2];
    _mm_storeu_si128(reinterpret_cast<__m128i *>(_parts), value);
    ps2TraceGuestWrite(rdram, vaddr, 16u, _parts[0], _parts[1], "WRITE128", ctx);
    try
    {
        m_memory.write128(vaddr, value);
    }
    catch (const std::exception &)
    {
        SignalException(ctx, EXCEPTION_ADDRESS_ERROR_STORE);
    }
}

void PS2Runtime::kickGifDmaChainFromMMIO(uint8_t *rdram,
                                         R5900Context *ctx,
                                         uint32_t dPcrValue,
                                         uint32_t dStatValue,
                                         uint32_t tadr,
                                         uint32_t chcr)
{
    constexpr uint32_t D_PCR = 0x1000E020u;
    constexpr uint32_t D_STAT = 0x1000E010u;
    constexpr uint32_t GIF_TADR = 0x1000A030u;
    constexpr uint32_t GIF_CHCR = 0x1000A000u;

    ps2TraceGuestWrite(rdram, D_PCR, 4u, dPcrValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_PCR, dPcrValue);
    ps2TraceGuestWrite(rdram, D_STAT, 4u, dStatValue, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(D_STAT, dStatValue);
    ps2TraceGuestWrite(rdram, GIF_TADR, 4u, tadr, 0u, "WRITE32", ctx);
    m_memory.writeIORegister(GIF_TADR, tadr);
    ps2TraceGuestWrite(rdram, GIF_CHCR, 4u, chcr, 0u, "WRITE32", ctx);
    if (m_memory.tryProcessNativeGifImageUploadChain(m_gs, tadr, chcr))
    {
        drainCompletedDmacHandlers(rdram);
        return;
    }
    if (m_memory.tryProcessNativeGifPackedChain(m_gs, tadr, chcr))
    {
        drainCompletedDmacHandlers(rdram);
        return;
    }
    m_memory.writeIORegister(GIF_CHCR, chcr);
    m_memory.processPendingTransfers();
    drainCompletedDmacHandlers(rdram);
}

void PS2Runtime::requestStop()
{
    m_stopRequested.store(true, std::memory_order_relaxed);
    if (m_eeScheduler)
    {
        m_eeScheduler->requestStop();
    }
}

bool PS2Runtime::isStopRequested() const
{
    return m_stopRequested.load(std::memory_order_relaxed);
}

EeScheduler &PS2Runtime::eeScheduler()
{
    return *m_eeScheduler;
}

const EeScheduler &PS2Runtime::eeScheduler() const
{
    return *m_eeScheduler;
}

void PS2Runtime::postEeEvent(EeEvent event)
{
    m_eeScheduler->postEvent(event);
}

bool PS2Runtime::eeCheckpointDue(uint32_t cycles) noexcept
{
    const bool due = m_eeScheduler->checkpointDue(cycles);

    return due;
}

[[noreturn]] void PS2Runtime::eeWaitVSyncTicks(uint32_t ticks, uint32_t resumePc)
{
    const uint64_t currentTick = m_eeScheduler->currentVSyncTick();
    const uint64_t waitTicks = std::max<uint64_t>(1u, ticks);
    m_eeScheduler->waitVSync(currentTick + waitTicks - 1u,
                             0,
                             [resumePc](R5900Context &context)
                             {
                                 context.pc = resumePc;
                             });
}

void PS2Runtime::addEeExitHandler(int threadId, uint32_t function, uint32_t argument)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers[threadId].push_back({function, argument});
}

std::vector<PS2Runtime::EeExitHandlerRegistration> PS2Runtime::takeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    auto it = m_eeExitHandlers.find(threadId);
    if (it == m_eeExitHandlers.end())
    {
        return {};
    }
    auto handlers = std::move(it->second);
    m_eeExitHandlers.erase(it);
    return handlers;
}

void PS2Runtime::removeEeExitHandlers(int threadId)
{
    std::lock_guard lock(m_eeKernelStateMutex);
    m_eeExitHandlers.erase(threadId);
}

bool PS2Runtime::findEeSyscallOverride(uint32_t syscallNumber, uint32_t &handler) const
{
    std::lock_guard lock(m_eeKernelStateMutex);
    const auto it = m_eeSyscallOverrides.find(syscallNumber);
    if (it == m_eeSyscallOverrides.end())
    {
        return false;
    }
    handler = it->second;
    return true;
}

void PS2Runtime::setEeSyscallOverride(uint8_t *rdram, uint32_t syscallNumber, uint32_t handler)
{
    constexpr uint32_t kTableBase = 0x80011F80u & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
    const int64_t address = static_cast<int64_t>(kTableBase) + offset;

    std::lock_guard lock(m_eeKernelStateMutex);
    if (handler == 0u)
    {
        m_eeSyscallOverrides.erase(syscallNumber);
    }
    else
    {
        m_eeSyscallOverrides[syscallNumber] = handler;
    }
    if (!rdram || address < 0 || address + 4 > kMirrorLimit)
    {
        return;
    }
    const uint32_t guestAddress = static_cast<uint32_t>(address);
    std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
    if (handler == 0u)
    {
        m_eeSyscallMirrorAddresses.erase(guestAddress);
    }
    else
    {
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::initializeEeKernelState(uint8_t *rdram)
{
    if (!rdram)
    {
        return;
    }
    constexpr uint32_t kTableGuestBase = 0x80011F80u;
    constexpr uint32_t kTableBase = kTableGuestBase & 0x1FFFFFFFu;
    constexpr uint32_t kMirrorLimit = 0x00080000u;
    constexpr uint32_t kProbeBase = 0x000002F0u;

    std::lock_guard lock(m_eeKernelStateMutex);
    for (const uint32_t address : m_eeSyscallMirrorAddresses)
    {
        const uint32_t zero = 0u;
        std::memcpy(rdram + address, &zero, sizeof(zero));
    }
    m_eeSyscallMirrorAddresses.clear();
    const uint32_t high = kTableGuestBase >> 16;
    const uint32_t low = kTableGuestBase & 0xFFFFu;
    std::memcpy(rdram + kProbeBase, &high, sizeof(high));
    std::memcpy(rdram + kProbeBase + 8u, &low, sizeof(low));
    m_eeSyscallMirrorAddresses.insert(kProbeBase);
    m_eeSyscallMirrorAddresses.insert(kProbeBase + 8u);

    for (const auto &[syscallNumber, handler] : m_eeSyscallOverrides)
    {
        const int64_t offset = static_cast<int64_t>(static_cast<int32_t>(syscallNumber)) * 4;
        const int64_t address = static_cast<int64_t>(kTableBase) + offset;
        if (address < 0 || address + 4 > kMirrorLimit)
        {
            continue;
        }
        const uint32_t guestAddress = static_cast<uint32_t>(address);
        std::memcpy(rdram + guestAddress, &handler, sizeof(handler));
        m_eeSyscallMirrorAddresses.insert(guestAddress);
    }
}

void PS2Runtime::HandleIntegerOverflow(R5900Context *ctx)
{
    raiseCop0Exception(ctx, EXCEPTION_INTEGER_OVERFLOW);
}

void PS2Runtime::updateVpn3SmokeInput(const uint8_t *rdram, uint64_t frame)
{
#ifdef PS2X_HAVE_KZGS
    ps2x::hardware_gs::vsync(m_memory.gs());
#endif
    static const bool tc4Cabinet = std::getenv("TC4_SUPER_SYSTEM256") != nullptr;
    if (tc4Cabinet)
    {

        tc4wide::tick.store(frame);

        cbrwide::onFrame(frame);
        vpn3::lightgunAspectWidth().store(cbrwide::displayWide()?(cbrwide::ultraView()?21:16):4);
        static const bool hidden=std::getenv("VPN3_HIDDEN_PROBE")!=nullptr;
        if(hidden){
            // Use the ordinary key mapping in isolated, muted benchmark runs.
            struct CabinetEvent { unsigned begin,end; int key; };
            static const auto eventsPanel=[]{
                std::vector<CabinetEvent> events;
                std::ifstream in("cabinet.txt");
                CabinetEvent event{};
                while(events.size()<256 && in>>event.begin>>event.end>>event.key)
                    events.push_back(event);
                return events;
            }();
            if(!eventsPanel.empty())cbrpanel::poll(frame,true,[frame](int key){
                for(auto& e:eventsPanel)if(frame>=e.begin && frame<=e.end && e.key==key)return true;
                return false;
            });

            static const auto events=[]{
                struct Event { unsigned first,last; double x,y; unsigned fire,pedal,coin,start; };
                std::vector<Event> list;
                std::ifstream input("inputs.txt");
                Event e{};
                while(input>>e.first>>e.last>>e.x>>e.y>>e.fire>>e.pedal>>e.coin>>e.start)list.push_back(e);
                return list;
            }();
            vpn3::Aim aim{{},{0.5,0.5},0,0,true};
            bool fire=false,pedal=false,start=false;
            unsigned coin=0;
            for(const auto& e:events) if(frame>=e.first && frame<=e.last){
              aim.normalized={e.x,e.y};
              fire=e.fire;pedal=e.pedal;start=e.start;coin=(e.first==frame)?e.coin:0;
              if(e.first==frame)std::fprintf(stderr,"[CBR2 INPUT] %llu %.3f %.3f fire=%d pedal=%d coin=%u start=%d\n",(unsigned long long)frame,e.x,e.y,fire,pedal,coin,start);
            }
            cbr_meter::get().input(fire);
            m_iopSubsystem->setArcadeControls({tc4Gun(aim,fire,start,pedal)},coin);
        }
        return;
    }

}

extern "C" void cbrOutputBeginVerified();
extern "C" void cbrOutputEndVerified();
void PS2Runtime::run()
{
    struct CbrOutputLifetime {
        CbrOutputLifetime(){cbrOutputBeginVerified();}
        ~CbrOutputLifetime(){cbrOutputEndVerified();}
    } cbrOutputLifetime;
#ifdef _WIN32
    vpn3::cabinetJvsOutputs.store(0, std::memory_order_relaxed);
#endif
    m_stopRequested.store(false, std::memory_order_relaxed);
    {
        std::lock_guard lock(s_vpn3CalibrationMutex);
        s_vpn3CalibrationReady = {};
    }
    ps2_stubs::resetSifState();
    resetIop();
    ps2_stubs::resetAudioStubState();
    ps2_stubs::resetMpegStubState();
    initializeEeKernelState(m_memory.getRDRAM());
    m_cpuContext.r[4] = _mm_setzero_si128();
    m_cpuContext.r[5] = _mm_setzero_si128();
    m_cpuContext.r[29] = _mm_set_epi64x(0, static_cast<int64_t>(PS2_RAM_SIZE - 0x10u));
    m_debugPc.store(m_cpuContext.pc, std::memory_order_relaxed);
    m_debugRa.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)), std::memory_order_relaxed);
    m_debugSp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[29], 0)), std::memory_order_relaxed);
    m_debugGp.store(static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[28], 0)), std::memory_order_relaxed);

    RUNTIME_LOG("Starting execution at address 0x" << std::hex << m_cpuContext.pc << std::dec);

    // A blank image to use as a framebuffer
    Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, BLANK);
    Texture2D frameTex = LoadTextureFromImage(blank);
    UnloadImage(blank);

    std::atomic<bool> gameThreadFinished{false};
    const bool hiddenProbe = std::getenv("VPN3_HIDDEN_PROBE") != nullptr;
    const bool captureProbe = hiddenProbe && std::getenv("VPN3_NO_CAPTURE") == nullptr;
    const char *stopTickValue = hiddenProbe ? std::getenv("VPN3_STOP_TICK") : nullptr;
    const uint64_t stopTick = stopTickValue ? std::strtoull(stopTickValue, nullptr, 10) : 0u;
    const bool arcadePlay = !hiddenProbe && std::getenv("VPN3_PLAY") != nullptr;
    const bool tc4Cabinet = std::getenv("TC4_SUPER_SYSTEM256") != nullptr;
    if (tc4Cabinet && !m_debugUiDrawCallback)
        m_gs.setDebugHistoryPaused(true);
    const int practiceChapter = tc4Cabinet ? 0 : vpn3PracticeChapter();
    const bool freePlay = !tc4Cabinet && (practiceChapter || std::getenv("VPN3_FREE_PLAY") != nullptr);
    std::array<int, 6> bindings{};
#ifdef PS2X_HAVE_KZGS
    for (size_t action = 0; action < bindings.size(); ++action)
    {
        const auto &control = vpn3::controlBindings[action];
        bindings[action] = vpn3::setting(control.environment, control.defaultKey, -5, 348);
    }
#else
    bindings = {vpn3::setting("VPN3_BIND_SHOOT", -1, -7, 348),
                vpn3::setting("VPN3_BIND_RELOAD", -2, -7, 348),
                vpn3::setting("VPN3_BIND_COIN", KEY_FIVE, -7, 348),
                vpn3::setting("VPN3_BIND_START", KEY_ENTER, -7, 348),
                vpn3::setting("VPN3_BIND_FULLSCREEN", KEY_F11, -7, 348),
                vpn3::setting("VPN3_BIND_SCREENSHOT", KEY_F12, -7, 348)};
#endif
    const auto &[shootBinding, reloadBinding, coinBinding, startBinding, fullscreenBinding, screenshotBinding] = bindings;
    bool gpuPresentation = false;

#ifdef PS2X_HAVE_KZGS
    const vpn3::Resolution *resolution = &vpn3::selectedResolution();
    const char *resolutionTickValue = hiddenProbe ? std::getenv("VPN3_RESOLUTION_CAPTURE_TICK") : nullptr;
    const uint64_t resolutionTick = resolutionTickValue ? std::strtoull(resolutionTickValue, nullptr, 10) : 0u;
    bool capturedResolution = false;
    std::vector<uint64_t> tc4CaptureFrames;
    if (const char *frames = hiddenProbe ? std::getenv("TC4_TEST_CAPTURE_FRAMES") : nullptr)
    {
        std::istringstream input(frames);
        std::string number;
        while (std::getline(input, number, ','))
            tc4CaptureFrames.push_back(std::strtoull(number.c_str(), nullptr, 10));
    }
    size_t nextTc4Capture = 0;
    const char *tc4CaptureRequest = hiddenProbe ? std::getenv("TC4_TEST_CAPTURE_REQUEST") : nullptr;
    uint64_t nextTc4CapturePoll = 0u;
    uint64_t lastTc4CaptureRequest = 0u;
    const char *screenshotDirectory = arcadePlay ? std::getenv("VPN3_SCREENSHOT_DIR") : nullptr;
    const bool presentToWindow = !hiddenProbe || std::getenv("VPN3_TEST_PRESENT_SIZE");
    gpuPresentation = ps2x::hardware_gs::open(presentToWindow ? GetWindowHandle() : nullptr);
    if (!gpuPresentation && resolution->rasterScale > 1)
    {
        std::fprintf(stderr, "[VPN3 resolution] %s requires Direct3D 11\n", resolution->label);
        while (!hiddenProbe && !WindowShouldClose())
        {
            BeginDrawing();
            ClearBackground(BLACK);
            DrawText("Direct3D 11 could not start.", 24, 24, 20, WHITE);
            DrawText("Close the window to change the graphics settings.", 24, 54, 18, WHITE);
            EndDrawing();
        }
        UnloadTexture(frameTex);
        CloseWindow();
        return;
    }
    if (gpuPresentation)
        ps2Vif1WorkerBind(*this, m_memory);
    bool cbrHideSight = cbrSightHidden().load();
    bool savedHideSight = cbrHideSight;
    bool savedSecond=cbr_meter::p2Hidden().load(),savedMeter=cbr_meter::get().enabled.load();
    auto& rate=cbr_rate::config();
    int savedRate=rate.next.load();
    bool savedLow=rate.low;
    const auto rateChanged=[&]{return savedSecond!=cbr_meter::p2Hidden().load() || savedMeter!=cbr_meter::get().enabled.load() || savedRate!=rate.next.load() || savedLow!=rate.nextLow.load();};
    std::fprintf(stderr,"[CBR timing mode] target=%d low=%d poll=%d\n",rate.fps,int(rate.low),rate.low?500:120);
    if(cbrHideSight)std::fputs("[CBR sight] hidden\n",stderr);
    if (gpuPresentation && arcadePlay)
    {
        SetExitKey(KEY_NULL);
        if(cbrHideSight) HideCursor(); else SetMouseCursor(MOUSE_CURSOR_CROSSHAIR);
    }
#if defined(_WIN32)
    vpn3::DesktopSight desktopSight;
    const char* inputMode=std::getenv("TC4_LINK_INPUT");
    const char mode=inputMode?*inputMode:0;
    const bool cabinetPad=mode=='1'||mode=='2'||mode=='k';
    cbrgyro::Session gyroSession(!hiddenProbe && !std::getenv("TC4_LINK_WINDOW_TEST"));
    const bool rawRequested=std::getenv("VPN3_RAW_MOUSE") || (hiddenProbe && std::getenv("VPN3_TEST_RAW_MOUSE"));
    if (const char *style = std::getenv("VPN3_SIGHT"))
    {
        if ((arcadePlay || (hiddenProbe && std::getenv("VPN3_TEST_SIGHT"))) && !cbrHideSight && desktopSight.install(style))
            std::fprintf(stderr, "[VPN3 SIGHT] cursor %s installed\n", style);
    }
#endif
    const uint64_t pauseTestTick = hiddenProbe
        ? vpn3::setting("VPN3_TEST_PAUSE_TICK", 0, 0, 1000000) : 0;
    const int pauseTestResolution = pauseTestTick
        ? vpn3::setting("VPN3_TEST_PAUSE_RESOLUTION", -1, -1, static_cast<int>(vpn3::resolutions.size()) - 1) : -1;
    const bool pauseTestQuit = pauseTestTick && std::getenv("VPN3_TEST_PAUSE_QUIT");
    const bool pauseTestRetry = pauseTestTick && practiceChapter && std::getenv("VPN3_TEST_PAUSE_RETRY");
    const bool pauseTestMixer = pauseTestTick && std::getenv("VPN3_TEST_PAUSE_MIXER");
    const char *pauseFile = arcadePlay || pauseTestTick ? std::getenv("VPN3_PAUSE_SETTINGS") : nullptr;
    auto pauseSettings = vpn3PauseSettingsFromEnvironment(bindings);
    pauseSettings.localProfiles = false;
    auto sharedSnapshot=pauseSettings;
    if (tc4Cabinet)
    {
        tc4::musicPercent.store(pauseSettings.music);
        tc4::voicePercent.store(pauseSettings.voice);
        tc4ui::enabled.store(false);
        tc4wide::requested.store(false);
        tc4::guideFocus.store(false);
        if (hiddenProbe && std::getenv("TC4_TEST_SETTINGS_DUMP"))
            saveVpn3PauseSettings("loaded-settings.ini", pauseSettings);
    }
    bindings = pauseSettings.bindings;
    KzgsPauseMenuState pauseState;
    int activeSight = cbrHideSight ? 0 : pauseSettings.sight;
    auto savedPauseSettings = pauseSettings;
    if (gpuPresentation && (arcadePlay || pauseTestTick))
        kzgsSetShowFps(pauseSettings.showFps);
    const int cbrSeat=cobraPairSide();
    const bool cbrLan=cbrSeat && std::getenv("CBR_PAIR_LAN") &&
        !std::strcmp(std::getenv("CBR_PAIR_LAN"),"1");
    const int pairPedal=cbrSeat && !cbrLan ? vpn3::setting("CBR_PAIR_PEDAL",0,0,254) : 0;
    const bool cbrProbe=cbrSeat && std::getenv("TC4_LINK_WINDOW_TEST");
    bool cbrPaused=false;
    bool pauseMenu = false;
    bool wasTesting=false;
    using MonitorTime=std::chrono::steady_clock::time_point;
    struct MonitorSeat {
        TC4InputTest diagnostic;
        vpn3::Point point{.5,.5};
        unsigned previousHeld=0;
        MonitorTime pauseSince{};
        std::array<MonitorTime,7> pulseUntil{};
    };
    MonitorSeat monitors[2]{};
    tc4bindings::TestSight peerSight;
    int testFrames=0;
    bool testPad=false, releaseTestPause=false;
    vpn3::Point previousMouse{};
    MonitorTime lastTestPoll{};
    bool retryPractice = false;
    bool pauseMenuPresented = false;
    bool pauseTestStarted = false;
    bool quitTargetReady = false;
    int pauseTestStep = 0;
    KzgsPauseCapture::FaderDrag pauseTestDrag;
    float pauseTestResumeX = -1;
    float pauseTestResumeY = -1;
    uint64_t pauseTestAudioFrames = 0;
    uint64_t pausedTick = 0;
    std::chrono::steady_clock::time_point pauseStarted;
#endif
    // Rasterize on a GS thread so the EE keeps running while primitives are drawn; PS2X_GS_ASYNC=0 keeps
    // drawing on the game thread.
    {
        const char *asyncSetting = std::getenv("PS2X_GS_ASYNC");
        if (!asyncSetting || asyncSetting[0] != '0')
        {
            auto backend = std::make_unique<GSCpuBackend>();
            backend->SetAsync(true);
            backend->SetDisplayRegisters(&m_memory.gs());
            m_gs.setRasterBackend(std::move(backend));
        }
    }

    std::thread gameThread([&]()
                           {
        ThreadNaming::SetCurrentThreadName("GameThread");
        try
        {
#ifdef PS2X_HAVE_KZVU
            // kzvuInit resets the shared VU0 microcode and data pointers.
            // If VU1 initializes it first, its thread-local VU0 shadow gets
            // the pointers instead of the EE. Initialize before any DMA job.
            if (ps2Vif1Active() && std::getenv("TC4_SUPER_SYSTEM256") &&
                std::getenv("TC4_TEST_KZVU0") && !compiledVu(m_memory).active)
                throw std::runtime_error("TC4 VU initialization failed");
#endif
            m_eeScheduler->reset(m_memory.getRDRAM(), m_cpuContext);
            m_eeScheduler->run();
            uint32_t pc = m_debugPc.load(std::memory_order_relaxed);
            RUNTIME_LOG("Game thread returned. PC=0x" << std::hex << pc
                      << " RA=0x" << static_cast<uint32_t>(_mm_extract_epi32(m_cpuContext.r[31], 0)) << std::dec << std::endl);
        }
        catch (const std::exception &e)
        {
            std::cerr << "Error during program execution: " << e.what() << std::endl;
        }
        catch (...)
        {
            std::cerr << "Error during program execution: unknown exception" << std::endl;
        }
        gameThreadFinished.store(true, std::memory_order_release); });

    uint64_t tick = 0;
    std::array<uint64_t, 2> startUntil{};
    std::array<vpn3::MouseTrigger, 2> triggers{};
    tc4::ShootButton tc4Shoot;
    bool cursorHidden = cbrHideSight && gpuPresentation && arcadePlay;
#ifdef PS2X_HAVE_KZGS
    std::array<vpn3::CabinetPad, 2> pads{};
    bool padOwnsPlayerOne = false;
    auto lastAimPoll = std::chrono::steady_clock::now();
    vpn3::Point priorPointer{};
    kzgsSetArcadeCrosshair(0);
    kzgsSetArcadeCrosshair(1);
    const bool sightProbe = gpuPresentation && hiddenProbe && std::getenv("VPN3_TEST_SIGHT");
    bool captureSight = false;
    if (sightProbe && !cbrHideSight)
        kzgsSetArcadeCrosshair(0, pauseSettings.sight, 0.5f, 0.5f,
                             pauseSettings.sightSize[0], pauseSettings.sightThickness[0]);
#endif
    auto nextProbeTrace = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!isStopRequested() && !gameThreadFinished.load(std::memory_order_acquire))
    {
        if(!hiddenProbe && !cbrSeat){
            const int mode=IsWindowFullscreen()?1:IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE)?0:2;
            const int action=cbrMonitorTick(GetWindowHandle(),mode);
            if(action<0){requestStop();break;}
            if(action>0){
                if(mode==1)cbrSetWindowMode(1);
                if(GetScreenWidth()>0 && GetScreenHeight()>0)
                    ps2x::hardware_gs::resize(GetScreenWidth(),GetScreenHeight());
            }
        }
        if (hiddenProbe && std::chrono::steady_clock::now() >= nextProbeTrace)
        {
            nextProbeTrace = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            std::fprintf(stderr, "[VPN3 hidden] EE pc=0x%08x ra=0x%08x GS writes=%llu\n",
                         m_debugPc.load(std::memory_order_relaxed), m_debugRa.load(std::memory_order_relaxed),
                         static_cast<unsigned long long>(m_memory.gsWriteCount()));
        }
        PS2_IF_AGRESSIVE_LOGS({
            tick++;
            if ((tick % 120) == 0)
            {
                uint64_t curDma = m_memory.dmaStartCount();
                uint64_t curGif = m_memory.gifCopyCount();
                uint64_t curGs = m_memory.gsWriteCount();
                uint64_t curVif = m_memory.vifWriteCount();
                const GSRegisters &gs = m_memory.gs();
                const uint32_t dbgPc = m_debugPc.load(std::memory_order_relaxed);
                const uint32_t dbgRa = m_debugRa.load(std::memory_order_relaxed);
                const uint32_t dbgSp = m_debugSp.load(std::memory_order_relaxed);
                const uint32_t dbgGp = m_debugGp.load(std::memory_order_relaxed);
                const auto eeSnapshot = m_eeScheduler->snapshot();
                if (std::getenv("TC4_TRACE_EE_THREADS"))
                {
                    for (const auto &thread : eeSnapshot.threads)
                        std::fprintf(stderr, "[TC4 EE] tick=%llu id=%d entry=%08x pc=%08x ra=%08x priority=%d state=%d wait=%d:%d\n",
                                     static_cast<unsigned long long>(tick), thread.id, thread.entry, thread.pc,
                                     thread.ra, thread.currentPriority, static_cast<int>(thread.status),
                                     static_cast<int>(thread.waitReason), thread.waitId);
                }

                RUNTIME_LOG("[run:tick] tick=" << tick
                                               << " frame=" << gs.vsyncTick.load(std::memory_order_relaxed)
                                               << " pc=0x" << std::hex << dbgPc
                                               << " ra=0x" << dbgRa
                                               << " sp=0x" << dbgSp
                                               << " gp=0x" << dbgGp
                                               << " dispfb1=0x" << gs.dispfb1
                                               << " display1=0x" << gs.display1
                                               << std::dec
                                               << " activeThreads=" << eeSnapshot.threads.size()
                                               << " runningThread=" << eeSnapshot.runningThreadId
                                               << " dma=" << curDma
                                               << " gif=" << curGif
                                               << " gsw=" << curGs
                                               << " vif=" << curVif
                                               << std::endl);

            }
        });
        uint32_t presentWidth = FB_WIDTH;
        uint32_t presentHeight = DEFAULT_DISPLAY_HEIGHT;
        const bool skipHeadlessReadback = hiddenProbe && !gpuPresentation &&
                                          std::getenv("VPN3_NO_CAPTURE") != nullptr;
        UploadFrame(frameTex, this, presentWidth, presentHeight, captureProbe, gpuPresentation,
                    skipHeadlessReadback);
#ifdef PS2X_HAVE_KZGS
        if (gpuPresentation && (nextTc4Capture < tc4CaptureFrames.size() || tc4CaptureRequest))
        {
            const uint64_t frame = m_memory.gs().vsyncTick.load(std::memory_order_acquire);
            const bool scheduled = nextTc4Capture < tc4CaptureFrames.size() && frame >= tc4CaptureFrames[nextTc4Capture];
            bool requested = false;
            if (tc4CaptureRequest && frame >= nextTc4CapturePoll)
            {
                nextTc4CapturePoll = frame + 30u;
                uint64_t request = 0u;
                std::ifstream input(tc4CaptureRequest);
                if (input >> request && request > lastTc4CaptureRequest)
                {
                    lastTc4CaptureRequest = request;
                    requested = true;
                }
            }
            if (scheduled || requested)
            {
                const char *directory = std::getenv("VPN3_CAPTURE_DIR");
                const std::filesystem::path path(directory ? directory : ".");
                const auto filename = path / ("frame-" + std::to_string(frame) + ".png");
                int outputWidth = 0;
                int outputHeight = 0;
                if (requested && !scheduled)
                {
                    const char *captureSize = std::getenv("TC4_TEST_PILOT_CAPTURE_SIZE");
                    int parsedWidth = 0;
                    int parsedHeight = 0;
                    if (captureSize && std::sscanf(captureSize, "%dx%d", &parsedWidth, &parsedHeight) == 2)
                    {
                        outputWidth = std::clamp(parsedWidth, 160, 3840);
                        outputHeight = std::clamp(parsedHeight, 112, 2688);
                    }
                }
                const bool saved = captureVpn3Frame(filename, outputWidth, outputHeight, requested && !scheduled);
                std::fprintf(stderr, "[TC4 QA] frame %llu capture %s\n",
                             static_cast<unsigned long long>(frame), saved ? "saved" : "failed");
                if (scheduled)
                    ++nextTc4Capture;
            }
        }
        if (captureSight)
        {
            std::vector<KzgsBurstFrame> frames;
            if (kzgsBurstTake(frames) && !frames.empty())
            {
                captureSight = false;
                auto &frame = frames.front();
                const char *directory = std::getenv("VPN3_CAPTURE_DIR");
                const auto path = std::filesystem::path(directory ? directory : ".") / "crosshair.png";
                const Image image{frame.rgba.data(), frame.width, frame.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                std::fprintf(stderr, "[VPN3 SIGHT] presentation capture %d\n", ExportImage(image, path.string().c_str()));
            }
        }
        if (gpuPresentation && !capturedResolution && resolutionTick != 0u &&
            m_memory.gs().vsyncTick.load(std::memory_order_acquire) >= resolutionTick)
        {
            capturedResolution = true;
            const char *directory = std::getenv("VPN3_CAPTURE_DIR");
            const std::filesystem::path path(directory ? directory : ".");
            const bool outputSized = resolution->rasterScale > 1 || vpn3::arcadeCrtEnabled();
            if (!captureVpn3Frame(path / "internal.png") ||
                !captureVpn3Frame(path / "output.png", outputSized ? resolution->width : 0,
                                  outputSized ? resolution->height : 0))
                std::fprintf(stderr, "[VPN3 resolution] readback failed\n");
#ifdef _WIN32
            if (sightProbe)
            {
                captureSight = true;
                kzgsBurstArm(1, -1, -1);
            }
#endif
        }
#endif
        if (stopTick != 0u)
        {
            const uint64_t reachedTick = m_memory.gs().vsyncTick.load(std::memory_order_acquire);
            if (reachedTick >= stopTick)
            {
#ifdef PS2X_HAVE_KZGS
                // Optional snapshots from the same paused image, after the replay.
                if (gpuPresentation && hiddenProbe && std::getenv("TC4_TEST_CRT_COMPARE"))
                {
                    spu2AudioSetPaused(true);
                    m_eeScheduler->setPaused(true);
                    WaitTime(0.06);
                    const int saved = vpn3::arcadeCrtSetting().load();
                    for (int id : {0, 1, 4, 5, 6})
                    {
                        vpn3::arcadeCrtSetting().store(id);
                        const std::string name = "tc4-" + std::string(vpn3::crtProfiles[id].id) + ".png";
                        if (!captureVpn3Frame(name, resolution->width, resolution->height))
                            std::fprintf(stderr, "[TC4 CRT] snapshot failed %s\n", name.c_str());
                    }
                    vpn3::arcadeCrtSetting().store(saved);
                    m_eeScheduler->setPaused(false);
                }
#endif
                std::fprintf(stderr, "[VPN3 PROBE] stopped at tick %llu\n",
                             static_cast<unsigned long long>(reachedTick));
                break;
            }
        }

        const bool testing=pauseMenu && pauseState.inputTest;
        if(gpuPresentation)PollInputEvents();
        if(gpuPresentation && arcadePlay && !hiddenProbe && !cbrSeat){
            const bool focus=!pauseMenu && IsWindowFocused() &&
                !IsKeyDown(KEY_LEFT_ALT) && !IsKeyDown(KEY_RIGHT_ALT);
            cbrpanel::poll(m_memory.gs().vsyncTick.load(std::memory_order_relaxed),focus,
                [](int code){return IsKeyDown(code)||IsKeyPressed(code);});
        }

#ifdef PS2X_HAVE_KZGS
        const int rawMode=mode ? (mode=='r'?1:mode=='d'?2:0) :
            (std::getenv("CBR_GUN1") || pauseSettings.playerMode==vpn3::TwoLightGuns)?1:
            rawRequested || pauseSettings.playerMode==vpn3::RawRelative?2:0;
        bool autoPad=(!cbrSeat || cbrLan) && !mode && !rawMode && pauseSettings.playerMode!=vpn3::MouseAndController;
        unsigned masks[vpn3::PadActionCount]{}, assigned=0;
        for(int i=0;i<vpn3::PadActionCount;++i){
            masks[i]=vpn3::padActionMask((cbrSeat==2 && !cbrLan) ? pauseSettings.p2Buttons : pauseSettings.activePad(),static_cast<vpn3::PadAction>(i));
            assigned|=masks[i];
        }
        TC4Input device;
        const int layout=testing ? pauseState.testLayout : 0;
        cbrgyro::Frame gyro;
        if (gyroSession.select(autoPad && gpuPresentation && arcadePlay && !layout && !pauseTestTick)) {
            const bool focus=IsWindowFocused();
            gyroSession.read(focus,testing ? 2 : pauseMenu ? 3 : 1,
                             focus && testing && IsKeyPressed(KEY_F5),masks,gyro);
        }
        const bool dedicatedPad=cabinetPad || gyro.pad.active;
        if (gyro.pad.active) autoPad=false;
        if(gpuPresentation && arcadePlay && !layout) {
            if(autoPad)vpn3::refreshCabinetPads(pads);
            else pads={};
            auto seatBindings=pauseSettings.bindings;
            // Keep each physical pedal independent of any shared solo keyboard binding.
            if(pairPedal && rawMode)seatBindings[1]=-2;
            if(cbrSeat==2 && !cbrLan && rawMode){seatBindings[2]=KEY_SIX;seatBindings[3]=KEY_EIGHT;}

            if(!testing && !pauseMenu && IsWindowFocused()) {
                if(IsKeyPressed(KEY_F6)) cobraCardKey(true);
                if(IsKeyPressed(KEY_F7)) cobraCardKey(false);
            }
            tc4poll(GetWindowHandle(),rawMode,testing?2:int(cbrPaused||pauseMenu),seatBindings.data(),masks,&device);
            if (gyro.pad.active) device=gyro.pad;
        }
        const unsigned rawPresses=device.rawPressed;
        auto padAction=[&](int action,bool edge){
            const auto& pad=pads[0];
            for(auto mask=masks[action];mask;mask&=mask-1){
                const int b=std::countr_zero(mask);
                if(edge ? pad.pressed(b) : pad.down(b))return true;
            }
            return false;
        };
        if(cbrSeat && gpuPresentation){
            const auto closed=WindowShouldClose();
            const bool cbrPadPause=arcadePlay && !layout &&
                ((dedicatedPad && device.active && (device.pressed&16u)) ||
                 (autoPad && IsWindowFocused() && padAction(vpn3::PadPause,true)));
            const bool cbrEsc=(cbrProbe || IsWindowFocused()) && IsKeyPressed(KEY_ESCAPE);
            int state=cobraPairStep(GetWindowHandle(),closed?2:int(cbrEsc || cbrPadPause));
            if(state<0 || closed){
                cobraPairStep(nullptr,2);
                requestStop(); break;
            }
            if(bool(state)!=cbrPaused){
                cbrPaused=bool(state);
                triggers={};tc4Shoot={};startUntil={};
                m_iopSubsystem->setArcadeControls({},0);
                spu2AudioSetPaused(cbrPaused);
                m_eeScheduler->setPaused(cbrPaused);
                std::fprintf(stderr,"[CBR PAIR] P%d pause=%d\n",cbrSeat,int(cbrPaused));
                SetWindowTitle(cbrSeat==1 ?
                    (cbrPaused?"Cobra The Arcade    |    P1    PAUS  (Esc)":"Cobra The Arcade    |    P1    Cobra"):
                    (cbrPaused?"Cobra The Arcade    |    P2    PAUS  (Esc)":"Cobra The Arcade    |    P2    Lady"));
            }
            if(cbrPaused){WaitTime(.010);continue;}
        }
        if (gpuPresentation && (arcadePlay || pauseTestTick))
        {
            const uint64_t frame = m_memory.gs().vsyncTick.load(std::memory_order_acquire);
            if(testing){
                if(WindowShouldClose()){requestStop();break;}
                if(!m_eeScheduler->paused()){WaitTime(.002);continue;}
                if(IsWindowResized() && !hiddenProbe)ps2x::hardware_gs::resize(GetScreenWidth(),GetScreenHeight());
                using Clock=std::chrono::steady_clock;
                const auto now=Clock::now();
                const bool focused=IsWindowFocused();
                const auto mouse=GetMousePosition();
                const bool opening=!wasTesting;
                if(opening){
                    wasTesting=true;
                    testFrames=0;
                    for(auto& seat:monitors){
                        seat={};
                        seat.pauseSince=now;
                    }
                    if(layout)peerSight.load(pauseSettings);
                    previousMouse={mouse.x,mouse.y};
                    testPad=false;
                    lastTestPoll=now;
                    kzgsDismissPauseMenu();
                    if(!cursorHidden){HideCursor();cursorHidden=true;}
                    std::fprintf(stderr,"[TC4 input test] enter P%d tick=%llu layout=%d\n",pauseSettings.secondCabinet?2:1,(unsigned long long)frame,layout);
                }
                ++testFrames;
                const double dt=std::chrono::duration<double>(now-lastTestPoll).count();
                lastTestPoll=now;
                auto& d=monitors[0].diagnostic;
                d.wide=cbrwide::displayWide();
                const double sw=std::max(1,GetScreenWidth()),sh=std::max(1,GetScreenHeight());
                const double rw=std::max(1,GetRenderWidth()),rh=std::max(1,GetRenderHeight());
                // A paused title screen may still be 4:3 while the chosen game mode is wide.
                const int oldAspect=vpn3::lightgunAspectWidth().exchange(d.wide?(cbrwide::ultraView()?21:16):4);
                const auto border=vpn3::lightgunFrame(int(rw),int(rh),vpn3::lightgunBorderStrength());
                vpn3::lightgunAspectWidth().store(oldAspect);
                const double aspect=d.wide?cbrwide::wideRatio():4./3.;
                const double h=std::min(sh,sw/aspect),w=h*aspect;
                vpn3::Viewport view{(sw-w)*.5,(sh-h)*.5,w,h};
                if(border.width>0 && border.height>0)view={border.x*sw/rw,border.y*sh/rh,border.width*sw/rw,border.height*sh/rh};
                d.x=float(view.x/sw);d.y=float(view.y/sh);d.w=float(view.width/sw);d.h=float(view.height/sh);
                auto sample=[&](int index, const TC4Input& device, char mode, int rawMode,
                                bool autoPad, bool dedicatedPad, const auto& keys) {
                    auto& seat=monitors[index];
                    auto& d=seat.diagnostic;
                    const auto& pad=pads[0];
                    const auto stick=pad.stick(assigned);
                    const bool padReady=autoPad && focused && pad.index>=0;
                    d.showKeys=mode=='k';
                    d.showMouse=!dedicatedPad;
                    d.showPad=dedicatedPad || autoPad;
                    d.mouse=rawMode?device.physical|device.rawPressed:0;
                    d.pad=dedicatedPad?device.physical:0;
                    if(padReady)for(int b=1;b<vpn3::padButtonCount;++b)
                        if(pad.down(b))d.pad|=1u<<b;
                    if(focused && !rawMode && !dedicatedPad)
                        for(int i=0;i<5;++i)if(IsMouseButtonDown(i)||IsMouseButtonPressed(i))d.mouse|=1u<<i;
                    d.arrows=(device.physical>>18)&15u;
                    if(focused && index==0)for(int k=GetKeyPressed();k;k=GetKeyPressed())d.lastKey=k;
                    // Logical controls use the edited bindings even before Resume.
                    unsigned held=0,edges=0;
                    if(dedicatedPad || rawMode){
                        held=device.held&31u;
                        edges=device.pressed&31u;
                    }
                    if(padReady)for(int i=0;i<5;++i){
                        if(padAction(i,false))held|=1u<<i;
                        if(padAction(i,true))edges|=1u<<i;
                    }
                    for(int i=0;i<vpn3::ControlCount;++i){
                        if(i<4 && (rawMode || dedicatedPad))continue;
                        if(layout==2 && i>=4 && keys[i]<0)continue;
                        const int key=keys[i];
                        const unsigned bit=1u<<(i<4?i:i+1);
                        if(rawMode && key<0){
                            const unsigned button=1u<<(-1-key);
                            if(device.physical&button)held|=bit;
                            if(device.rawPressed&button)edges|=bit;
                        }else if(focused){
                            if(key<0?IsMouseButtonDown(-1-key):IsKeyDown(key))held|=bit;
                            if(vpn3::bindingPressed(key))edges|=bit;
                        }
                    }
                    if(!padReady || std::hypot(mouse.x-previousMouse.x,mouse.y-previousMouse.y)>1. ||
                       (d.mouse && !rawMode))testPad=false;
                    else if(std::hypot(stick.x,stick.y)>.19 || d.pad)testPad=true;

                    d.active=(rawMode || dedicatedPad)?device.active:focused;
                    d.source=rawMode==1?"Raw Input  /  Light gun":rawMode?"Raw Input  /  Mouse":
                        mode=='k'?(device.connected?"Keyboard + XInput":"Keyboard"):
                        gyro.label ? gyro.label : dedicatedPad?"XInput":testPad?"Gamepad":"Mouse + keyboard";
                    d.setup=device.setup!=0;
                    d.status=device.setup<0?"Raw Input unavailable":
                        device.setup==1?"Pair P1 with left click":device.setup==2?"Pair P2 with left click":
                        !d.active?(rawMode?"Waiting for device":dedicatedPad?"Check controller or focus":"Focus this window"):"Live";
                    vpn3::Point p{mouse.x,mouse.y},offset{};
                    if(dedicatedPad || testPad){
                        seat.point=vpn3::move_pad_aim(seat.point,dedicatedPad?vpn3::Point{device.x,device.y}:stick,dt,d.wide);
                    cbrgyro::apply(seat.point,gyro);
                        p={view.x+seat.point.x*view.width,view.y+seat.point.y*view.height};
                    }else{
                        if(rawMode)p={device.x*sw,device.y*sh};
                        offset=index?vpn3::Point{double(peerSight.dx),double(peerSight.dy)}:
                            vpn3::Point{double(pauseSettings.mouseAimOffsetX),double(pauseSettings.mouseAimOffsetY)};
                    }
                    const auto& crt=vpn3::crtProfiles[vpn3::arcadeCrtSetting().load(std::memory_order_relaxed)];
                    const auto aim=tc4wide::sample(p,view,{crt.warpX/1000.,crt.warpY/1000.},offset,d.wide);
                    d.aimX=float(aim.normalized.x);d.aimY=float(aim.normalized.y);
                    d.onScreen=d.active && aim.on_screen;
                    if(d.active && p.x>=0 && p.x<sw && p.y>=0 && p.y<sh)
                        kzgsSetArcadeCrosshair(index,index?peerSight.style:pauseSettings.sight,float(p.x/sw),float(p.y/sh),
                                              index?peerSight.size:pauseSettings.sightSize[0],index?peerSight.thickness:pauseSettings.sightThickness[0]);
                    else kzgsSetArcadeCrosshair(index);
                    edges|=held&~seat.previousHeld;
                    seat.previousHeld=held;
                    d.held=held;
                    d.seen|=edges;
                    d.pulse=0;
                    for(int i=0;i<7;++i){
                        if(edges&(1u<<i)){
                            ++d.count[i];
                            seat.pulseUntil[i]=now+std::chrono::milliseconds(170);
                        }
                        if(now<seat.pulseUntil[i])d.pulse|=1u<<i;
                    }
                    if(edges&1u){
                        d.shotX=d.onScreen?d.aimX:-1;
                        d.shotY=d.onScreen?d.aimY:-1;
                    }
                    if(!(held&16u))seat.pauseSince=now;
                    d.exitProgress=std::min(1.f,std::chrono::duration<float>(now-seat.pauseSince).count()/1.2f);
                };
                if(!layout) {
                    sample(0,device,mode,rawMode,autoPad,dedicatedPad,pauseSettings.bindings);
                } else {
                    for(int i=0;i<2;++i){
                        const auto& buttons=i?pauseSettings.p2Buttons:pauseSettings.p1Buttons;
                        unsigned padMasks[vpn3::PadActionCount]{};
                        for(int j=0;j<vpn3::PadActionCount;++j)
                            padMasks[j]=vpn3::padActionMask(buttons,static_cast<vpn3::PadAction>(j));
                        const auto& keys=pauseSettings.keysFor(i!=0,layout==1 && i==1);
                        TC4Input sampleInput{};
                        tc4testpoll(GetWindowHandle(),layout,i,int(opening),keys.data(),padMasks,&sampleInput);
                        const char type=layout==1?(i?'k':'m'):(i?'2':'1');
                        const int raw=layout>=3?layout-2:0;
                        sample(i,sampleInput,type,raw,false,!raw && type!='m',keys);
                    }
                }
                previousMouse={mouse.x,mouse.y};
                const bool qaDual=pauseTestTick && layout && std::getenv("TC4_TEST_DUAL");
                const auto& second=monitors[1].diagnostic;
                if((focused && IsKeyPressed(KEY_ESCAPE)) || d.exitProgress>=1 || (layout && second.exitProgress>=1) || (qaDual && testFrames==45)){
                    std::fprintf(stderr,"[TC4 input test] leave tick=%llu seen=%x shots=%u\n",(unsigned long long)frame,d.seen,d.count[0]);
                    {
                        // The solo controller wasn't polled during the paired test.
                        // Let a held Pause return to the menu without resuming play.
                        releaseTestPause=layout!=0;
                        pauseState.inputTest=false;
                        wasTesting=false;
                        kzgsSetArcadeCrosshair(0);
                        kzgsSetArcadeCrosshair(1);
                        if(qaDual)pauseTestStep=1;
                        kzgsDismissPauseMenu();
                        if(cursorHidden){ShowCursor();cursorHidden=false;}
                        SetMouseCursor(MOUSE_CURSOR_ARROW);
                    }
                    WaitTime(1./60.);
                    continue;
                }
                KzgsPauseInput live;
                live.test=&d;
                if(layout)live.secondTest=&second;
                // Only the hidden integration fixture requests a GPU readback.
                if((qaDual || (std::getenv("TC4_LINK_WINDOW_TEST") && std::getenv("TC4_TEST_INPUT_CAPTURE"))) && testFrames==32){
                    KzgsPauseCapture capture;
                    kzgsPresentPauseMenu(pauseSettings,pauseState,live,&capture);
                    if(!capture.pixels.empty()){
                        Image image{capture.pixels.data(),capture.width,capture.height,1,PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                        ExportImage(image,"input-test.png");
                    }
                    std::fprintf(stderr,"[TC4 input test] snapshot seen=%x pos=%.3f %.3f inside=%d\n",
                                 d.seen,d.aimX,d.aimY,d.onScreen);
                    if(layout)std::fprintf(stderr,"[TC4 input test] P2 snapshot seen=%x pos=%.3f %.3f inside=%d shots=%u/%u\n",
                                 second.seen,second.aimX,second.aimY,second.onScreen,d.count[0],second.count[0]);
                }else kzgsPresentPauseMenu(pauseSettings,pauseState,live);
                WaitTime(1./60.);
                continue;
            }
            const bool escape = !cbrSeat && arcadePlay && ((IsWindowFocused() && IsKeyPressed(KEY_ESCAPE)) ||
                (!releaseTestPause && ((autoPad && IsWindowFocused() && padAction(vpn3::PadPause,true)) ||
                (dedicatedPad && (device.pressed & 16u)))));
            if(releaseTestPause && !(autoPad && padAction(vpn3::PadPause,false)) &&
               !(dedicatedPad && (device.held&16u)))releaseTestPause=false;
            const bool testOpen = pauseTestTick && !pauseTestStarted && frame >= pauseTestTick;
            if (!pauseMenu && (escape || testOpen))
            {
                cbr_meter::get().clear();rate.paused.store(true); pauseMenu = true;
                pauseTestStarted |= testOpen;
                pauseMenuPresented = false;
                pauseState = {};
                pauseState.editSecond=pauseSettings.secondCabinet;
                if(pauseTestTick && std::getenv("TC4_TEST_DUAL"))
                    pauseState.chooseTest=true;
                pauseState.p2Keyboard=pauseSettings.localProfiles ?
                    (!mode || (mode!='r' && mode!='d')) : pauseSettings.keyboardOnly;
                if(pauseTestTick && pauseSettings.localProfiles) {
                    pauseState.testPanel=vpn3::setting("TC4_TEST_BIND_PANEL",0,0,2);
                    if(pauseState.testPanel) {
                        pauseState.editSecond=vpn3::setting("TC4_TEST_BIND_PLAYER",2,1,2)==2;
                        pauseState.p2Keyboard=vpn3::setting("TC4_TEST_BIND_KEYS",1,0,1)!=0;
                    }
                }
                pauseState.practiceChapter = practiceChapter;
                triggers = {};
                tc4Shoot = {};
                startUntil = {};
                m_iopSubsystem->setArcadeControls({}, 0);
                spu2AudioSetPaused(true);
                m_eeScheduler->setPaused(true);
                if (arcadePlay)
                {
                    if (cursorHidden)
                    {
                        ShowCursor();
                        cursorHidden = false;
                    }
                    SetMouseCursor(MOUSE_CURSOR_ARROW);
                }
            }
            else if (pauseMenu && WindowShouldClose())
                break;
            else if (pauseMenu)
            {
                if (!hiddenProbe && IsWindowResized())
                    ps2x::hardware_gs::resize(GetScreenWidth(), GetScreenHeight());
                bool resume = escape && pauseState.binding == vpn3::ControlCount && !pauseState.confirmQuit && !pauseState.chooseTest;
                if (m_eeScheduler->paused())
                {
                    if (!pauseMenuPresented)
                    {
                        pausedTick = frame;
                        pauseStarted = std::chrono::steady_clock::now();
                        std::fprintf(stderr, "[VPN3 PAUSE] paused at tick %llu\n",
                                     static_cast<unsigned long long>(pausedTick));
                    }
                    pauseState.chapterReady=false;
                    pauseState.chapterLinked=false;
                    pauseState.chapterPeer=false;
                    pauseState.practiceLives=false;
                    auto input = vpn3PauseInput(!pauseMenuPresented, pauseState.binding != vpn3::ControlCount,
                                               escape, rawPresses, pads);
                    if(device.connected && !releaseTestPause){
                        input.gamepad=true;
                        constexpr int buttons[]={4,2,1,3,7,6,9,11};
                        for(int i=0;i<8;++i)input.pad[i]=(device.physical&(1u<<buttons[i]))!=0;
                    }
                    KzgsPauseCapture capture;
                    const auto elapsed = std::chrono::steady_clock::now() - pauseStarted;
                    const bool captureChangedCrt = pauseTestTick && pauseTestStep == 1 &&
                                                   elapsed >= std::chrono::milliseconds(550);
                    const bool captureQuit = pauseTestQuit && pauseState.confirmQuit && !quitTargetReady;
                    const char *captureDir = pauseTestTick ? std::getenv("VPN3_CAPTURE_DIR") : nullptr;
                    if (pauseTestStep < 0)
                    {
                        input.x = pauseTestStep == -4 ? pauseTestDrag.startX : pauseTestDrag.targetX;
                        input.y = pauseTestDrag.y;
                        input.click = pauseTestStep <= -3;
                    }
                    else if (pauseTestResolution >= 0 && pauseTestStep == 2)
                        input.binding = pauseSettings.keysFor(pauseState.editSecond,pauseState.keyboardMap())[vpn3::Start];
                    else if (pauseTestResolution >= 0 && pauseTestStep == 3)
                        input.binding = pauseState.testPanel && pauseState.editSecond ? (pauseState.keyboardMap() ? KEY_K : -4) : KEY_G;
                    else if (!captureQuit && pauseTestStep >= 4 && elapsed >= std::chrono::milliseconds(950))
                    {
                        input.x = pauseTestResumeX;
                        input.y = pauseTestResumeY;
                        input.click = pauseTestStep == 4;
                    }
                    const auto previous = pauseSettings;
                    const auto action = kzgsPresentPauseMenu(pauseSettings, pauseState, input,
                        captureDir && (!pauseMenuPresented || captureChangedCrt || captureQuit) ? &capture : nullptr);
                    if (previous != pauseSettings || pauseState.saveFailed)
                        pauseState.saveFailed=!tc4bindings::save(pauseSettings,sharedSnapshot);
                    if (action == KzgsPauseAction::Quit || action == KzgsPauseAction::RetryPractice)
                    {
                        retryPractice = action == KzgsPauseAction::RetryPractice;
                        std::fprintf(stderr, "[VPN3 PAUSE] %s\n", retryPractice ? "practice retry" : "quit confirmed");
                        break;
                    }
                    const bool clicked = action == KzgsPauseAction::Resume;
                    resume |= clicked;
                    if (!capture.pixels.empty())
                    {
                        Image image{capture.pixels.data(), capture.width, capture.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                        const auto path = std::filesystem::path(captureDir) /
                            (captureQuit ? "quit-confirmation.png" : captureChangedCrt ? "pause-menu-crt-changed.png" : "pause-menu.png");
                        std::fprintf(stderr, "[VPN3 PAUSE] overlay capture %d\n", ExportImage(image, path.string().c_str()));
                    }
                    if (pauseTestTick)
                    {
                        if (captureQuit)
                        {
                            pauseTestResumeX = capture.quitX;
                            pauseTestResumeY = capture.quitY;
                            quitTargetReady = true;
                            pauseTestStep = 4;
                        }
                        else if (pauseTestStep == 0 && elapsed >= std::chrono::milliseconds(350))
                        {
                            pauseSettings.crt = vpn3::setting("VPN3_TEST_PAUSE_CRT", pauseSettings.crt ? 0 : 1,
                                                               0, static_cast<int>(vpn3::crtProfiles.size()) - 1);
                            pauseSettings.arcadeSafe=vpn3::setting("TC4_TEST_PAUSE_SAFE", pauseSettings.arcadeSafe, 0, 1);
                            pauseTestStep = 1;
                        }
                        else if (captureChangedCrt)
                        {
                            pauseTestResumeX = (pauseTestRetry || std::getenv("TC4_TEST_CHAPTER_TAB")) ? capture.retryX : pauseTestQuit ? capture.quitX : capture.resumeX;
                            pauseTestResumeY = (pauseTestRetry || std::getenv("TC4_TEST_CHAPTER_TAB")) ? capture.retryY : pauseTestQuit ? capture.quitY : capture.resumeY;
                            if(pauseState.chooseTest && std::getenv("TC4_TEST_DUAL")){
                                pauseState.testLayout=vpn3::setting("TC4_TEST_DUAL",1,1,4);
                                pauseState.chooseTest=false;
                                pauseState.inputTest=true;
                                pauseTestResumeX=-1;
                            }
                            pauseTestAudioFrames = spu2AudioPushedFrames();
                            if (!pauseTestMixer)
                                pauseSettings.master = 175;
                            pauseSettings.hdUI = true;
                            pauseSettings.guideFocus = false;
                            pauseSettings.music = 58;
                            pauseSettings.voice = 72;
                            pauseSettings.effects = 81;
                            pauseSettings.fxaa = false;
                            pauseSettings.af = 16;
                            if(!std::getenv("TC4_TEST_DUAL"))pauseSettings.border = 100;
                            pauseSettings.showFps = true;
                            if (pauseTestMixer)
                            {
                                pauseTestDrag = capture.masterDrag;
                                pauseTestStep = -4;
                            }
                            else if (pauseTestResolution >= 0)
                            {
                                pauseSettings.resolution = pauseTestResolution;
                                pauseSettings.sight = 2;
                                pauseState.binding = vpn3::Shoot;
                                pauseTestStep = 2;
                            }
                            else
                                pauseTestStep = 4;
                        }
                        else if (pauseTestStep == -1)
                        {
                            std::fprintf(stderr, "[VPN3 PAUSE] master volume after fader drag=%d\n", pauseSettings.master);
                            pauseTestStep = 4;
                        }
                        else if (pauseTestStep < 0)
                            ++pauseTestStep;
                        else if (pauseTestStep == 2)
                        {
                            std::fprintf(stderr, "[VPN3 PAUSE] test duplicate binding rejected=%d\n",
                                         pauseState.conflict == vpn3::Start);
                            pauseTestStep = 3;
                        }
                        else if (pauseTestStep == 3)
                        {
                            std::fprintf(stderr, "[VPN3 PAUSE] test shoot binding accepted=%d\n",
                                         pauseSettings.keysFor(pauseState.editSecond,pauseState.keyboardMap())[vpn3::Shoot] == input.binding);
                            pauseTestStep = 4;
                        }
                        else if (pauseTestStep >= 4 && elapsed >= std::chrono::milliseconds(950))
                            pauseTestStep = pauseTestStep == 4 ? 5 : 4;
                        if (clicked || elapsed >= std::chrono::seconds(4))
                        {
                            std::fprintf(stderr, "[VPN3 PAUSE] test guest stationary=%d audio stationary=%d "
                                                 "resume button=%d tick=%llu master=%d crt=%d af=%d\n",
                                         frame == pausedTick, spu2AudioPushedFrames() == pauseTestAudioFrames, clicked,
                                         static_cast<unsigned long long>(frame), pauseSettings.master, pauseSettings.crt,
                                         pauseSettings.af);
                            resume = true;
                        }
                    }
                    if (previous != pauseSettings)
                        applyVpn3PauseSettings(pauseSettings);
                    pauseMenuPresented = true;
                }
                if (resume)
                {
                    bindings = pauseSettings.bindings;
                    if(tc4Cabinet) {
                        tc4wide::requested.store(false);
                        triggers={};tc4Shoot={};
                        std::fprintf(stderr,"[TC4 display] resume arcade_safe=%d\n",pauseSettings.arcadeSafe);
                    }
                    if (pauseTestResolution >= 0)
                        std::fprintf(stderr, "[VPN3 PAUSE] active shoot key=%d\n", shootBinding);
                    const auto *selected = &vpn3::resolutions[pauseSettings.resolution];
                    if (selected != resolution)
                    {
                        resolution = selected;
                        ps2x::hardware_gs::setRasterScale(resolution->rasterScale);
                        if (arcadePlay)
                        {
                            if (!IsWindowFullscreen() && !IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE))
                                fitVpn3Window(*resolution, false);
                            setVpn3ResolutionTitle(*resolution);
                            ps2x::hardware_gs::resize(GetRenderWidth(), GetRenderHeight());
                        }
                        else if (presentToWindow)
                        {
                            SetWindowSize(resolution->width, resolution->height);
                            ps2x::hardware_gs::resize(resolution->width, resolution->height);
                        }
                        std::fprintf(stderr, "[VPN3 resolution] switched to %s, internal raster scale %dx\n",
                                     resolution->label, resolution->rasterScale);
                    }
#if defined(_WIN32)
                    if (cbrHideSight != cbrSightHidden().load()) {
                        cbrHideSight = !cbrHideSight;
                        std::fprintf(stderr,"[CBR sight] pause %s\n",cbrHideSight?"hidden":"visible");
                    }
                    if (!cbrHideSight && (arcadePlay || pauseTestTick) && activeSight != pauseSettings.sight)
                    {
                        if (pauseSettings.sight >= vpn3::HighContrastSight)
                        {
                            desktopSight.reset();
                            activeSight = pauseSettings.sight;
                        }
                        else if (desktopSight.install(vpn3::sights[pauseSettings.sight]))
                        {
                            activeSight = pauseSettings.sight;
                            std::fprintf(stderr, "[VPN3 SIGHT] cursor %s installed from pause menu\n",
                                         vpn3::sights[activeSight].data());
                        }
                        else
                        {
                            std::fprintf(stderr, "[VPN3 SIGHT] could not install cursor %s\n",
                                         vpn3::sights[pauseSettings.sight].data());
                            pauseSettings.sight = activeSight;
                        }
                    }
#endif
                    if ((rateChanged() || savedHideSight != cbrHideSight || pauseSettings != savedPauseSettings) && saveVpn3PauseSettings(pauseFile, pauseSettings))
                        { savedPauseSettings = pauseSettings; savedHideSight = cbrHideSight; savedRate=rate.next.load(); savedLow=rate.nextLow.load();savedSecond=cbr_meter::p2Hidden().load();savedMeter=cbr_meter::get().enabled.load(); }
                    kzgsDismissPauseMenu();
                    if (arcadePlay)
                    {
                        if(cbrHideSight) HideCursor(); else SetMouseCursor(MOUSE_CURSOR_CROSSHAIR);
#if defined(_WIN32)
                        if(!cbrHideSight)desktopSight.restore(); else cursorHidden=true;
#endif
                    }
                    // A chapter request is already confirmed by both cabinets.
                    // Publish release now, before the UI sleeps for another frame.
                    // Wait for P2 to arm its request before restarting the host.
                    spu2AudioSetPaused(false);
                    m_eeScheduler->setPaused(false);
                    rate.paused.store(false); pauseMenu = false;
                    std::fprintf(stderr, "[VPN3 PAUSE] resumed\n");
                }
                // Menu clicks and key presses never go to the cabinet controls.
                WaitTime(1.0 / 60.0);
                continue;
            }
            if (pauseMenu)
                continue;
        }
#endif
        const auto bindingPressed = [&](int binding) {
            if(rawMode && binding<0)return (rawPresses & (1u<<(-1-binding)))!=0;
            return vpn3::bindingPressed(binding);
        };
        if (gpuPresentation)
        {
#ifdef PS2X_HAVE_KZGS
            if ((!cbrSeat || cbrLan) && arcadePlay && ((rawMode && fullscreenBinding<0) || IsWindowFocused()) && bindingPressed(fullscreenBinding))
            {
                // F11 is temporary. Return to the selected desktop mode on a second press.
                const bool onMonitor = IsWindowFullscreen() || IsWindowState(FLAG_BORDERLESS_WINDOWED_MODE);
                cbrSetWindowMode(onMonitor ? 2 : (cbrWindowMode()==1 ? 1 : 0));
            }
            if (screenshotDirectory && (cbrProbe || (rawMode && screenshotBinding<0) || IsWindowFocused()) && bindingPressed(screenshotBinding))
            {
                const std::filesystem::path directory(screenshotDirectory);
                std::error_code error;
                std::filesystem::create_directories(directory, error);
                const auto stamp = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                const auto name = std::string("cobra-world-") + resolution->label + "-" + std::to_string(stamp) + ".png";
                const bool outputSized = resolution->rasterScale > 1 || vpn3::arcadeCrtEnabled();
                if (error || !captureVpn3Frame(directory / name, outputSized ? resolution->width : 0,
                                               outputSized ? resolution->height : 0))
                    std::fprintf(stderr, "[VPN3 resolution] screenshot failed\n");
            }
            if (!hiddenProbe && IsWindowResized())
                ps2x::hardware_gs::resize(GetScreenWidth(), GetScreenHeight());
#endif
        }
        else
        {
            BeginDrawing();
            ClearBackground(BLACK);
        }
        const float srcWidth = static_cast<float>(std::max<uint32_t>(1u, presentWidth));
        const float srcHeight = static_cast<float>(std::max<uint32_t>(1u, presentHeight));
        const float screenWidth = static_cast<float>(GetScreenWidth());
        const float screenHeight = static_cast<float>(GetScreenHeight());
        if(cbrwide::test().ultra && screenHeight>0) {
            const float ar=screenWidth/screenHeight;
            cbrwide::panelRatio.store(ar>=2.30f && ar<=2.41f?ar:21.f/9.f);
        }
        const float renderWidth = (arcadePlay || gpuPresentation) ? srcHeight * (cbrwide::displayWide()?cbrwide::wideRatio():vpn3::selectedAspect()) : srcWidth;
        const float scale = std::min(screenWidth / renderWidth, screenHeight / srcHeight);
        const float dstWidth = renderWidth * scale;
        const float dstHeight = srcHeight * scale;
        const Rectangle srcRect{0.0f, 0.0f, srcWidth, srcHeight};
        Rectangle dstRect{
            (screenWidth - dstWidth) * 0.5f,
            (screenHeight - dstHeight) * 0.5f,
            dstWidth,
            dstHeight};
#ifdef PS2X_HAVE_KZGS
        if (gpuPresentation && screenWidth > 0 && screenHeight > 0)
        {
            const double pixelWidth = GetRenderWidth();
            const double pixelHeight = GetRenderHeight();
            const auto view = vpn3::lightgunFrame(static_cast<int>(pixelWidth), static_cast<int>(pixelHeight),
                                                  vpn3::lightgunBorderStrength());
            if (view.width > 0 && view.height > 0)
            {
                const double xScale = screenWidth / pixelWidth;
                const double yScale = screenHeight / pixelHeight;
                dstRect = {static_cast<float>(view.x * xScale), static_cast<float>(view.y * yScale),
                           static_cast<float>(view.width * xScale), static_cast<float>(view.height * yScale)};
            }
        }
#endif
        if (!gpuPresentation)
            DrawTexturePro(frameTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);
        if (arcadePlay)
        {
            const bool focused = cbrProbe || IsWindowFocused();
            const auto mouse = GetMousePosition();
            vpn3::Point pointer{mouse.x, mouse.y};
            vpn3::Point curvature{};
#ifdef PS2X_HAVE_KZGS
            if (gpuPresentation)
            {
                const auto &crt = vpn3::crtProfiles[vpn3::arcadeCrtSetting().load(std::memory_order_relaxed)];
                curvature = {crt.warpX / 1000.0, crt.warpY / 1000.0};
            }
#endif
#if defined(PS2X_HAVE_KZGS) && defined(_WIN32)
            if(rawMode)pointer={device.x*screenWidth,device.y*screenHeight};
#endif
            const vpn3::Viewport viewport{dstRect.x, dstRect.y, dstRect.width, dstRect.height};
            const uint64_t frame = m_memory.gs().vsyncTick.load(std::memory_order_acquire);
            std::array<vpn3::Point, 2> pointers{pointer, {}};
            std::array<bool, 2> enabled{focused, false};
            std::array<bool, 2> shoot{focused && bindingPressed(shootBinding), false};
            auto held=[&](int binding){
                return focused && (binding<0?IsMouseButtonDown(-1-binding):IsKeyDown(binding));
            };
            bool tc4Down=held(shootBinding);
            const int pedalBinding=pairPedal ? -2 : reloadBinding;
            bool pedal=held(pedalBinding) || (focused && bindingPressed(pedalBinding));
            std::array<bool,2> reload{pedal,false};
            std::array<bool,2> start{focused && bindingPressed(startBinding),false};
            uint32_t coins=focused && !freePlay && bindingPressed(coinBinding)?1u:0u;
            vpn3::Point mouseAimOffset{};
#ifdef PS2X_HAVE_KZGS
            std::array<bool,2> drawSight{};
            const auto now=std::chrono::steady_clock::now();
            const double seconds=std::chrono::duration<double>(now-lastAimPoll).count();
            lastAimPoll=now;
            const bool mouseMoved=std::hypot(pointer.x-priorPointer.x,pointer.y-priorPointer.y)>1.;
            priorPointer=pointer;
            kzgsSetLightGunSetup(device.setup);
            if(rawMode || dedicatedPad){
                enabled[0]=drawSight[0]=device.active;
                padOwnsPlayerOne=dedicatedPad;
                if(dedicatedPad){
                    static vpn3::Point cursor{.5,.5};
                    cursor=vpn3::move_pad_aim(cursor,{device.x,device.y},seconds,cbrwide::displayWide());
                    cbrgyro::apply(cursor,gyro);
                    pointers[0]={viewport.x+cursor.x*viewport.width,viewport.y+cursor.y*viewport.height};
                }
                shoot[0]=(device.pressed&1)!=0;
                tc4Down=(device.held&1)!=0;
                pedal=((device.held|device.pressed)&2)!=0;
                start[0]=(device.pressed&8)!=0;
                coins=(!freePlay && (device.pressed&4))?1u:0u;
            }else{
                auto& pad=pads[0];
                const auto stick=pad.stick(assigned);
                if(!autoPad || pad.index<0 || !focused || mouseMoved || shoot[0] || tc4Down || pedal)
                    padOwnsPlayerOne=false;
                else if(std::hypot(stick.x,stick.y)>.20 || padAction(vpn3::PadShoot,false) ||
                        padAction(vpn3::PadReload,false) || padAction(vpn3::PadStart,true))
                    padOwnsPlayerOne=true;
                if(autoPad && focused){
                    if(!freePlay && padAction(vpn3::PadCoin,true))coins=1;
                    start[0]|=padAction(vpn3::PadStart,true);
                }
                if(padOwnsPlayerOne){
                    pad.aim=vpn3::move_pad_aim(pad.aim,stick,seconds,cbrwide::displayWide());
                    pointers[0]={viewport.x+pad.aim.x*viewport.width,viewport.y+pad.aim.y*viewport.height};
                    drawSight[0]=true;
                    shoot[0]=padAction(vpn3::PadShoot,true);
                    tc4Down=padAction(vpn3::PadShoot,false);
                    pedal=padAction(vpn3::PadReload,false);
                }
            }
            if(cbrSeat==2 && !cbrLan && !dedicatedPad && !rawMode){
                auto key=[&](int ray,int vk){return cbrProbe ? (IsKeyDown(ray)||IsKeyPressed(ray)) : cobraPairKey(vk);};
                static vpn3::Point cursor{.5,.5};
                const double speed=std::clamp(seconds,0.,.05)*.72;
                cursor.x=std::clamp(cursor.x+speed*(key(KEY_RIGHT,0x27)-key(KEY_LEFT,0x25)),.003,.997);
                cursor.y=std::clamp(cursor.y+speed*(key(KEY_DOWN,0x28)-key(KEY_UP,0x26)),.003,.997);
                pointers[0]={viewport.x+cursor.x*viewport.width,viewport.y+cursor.y*viewport.height};
                enabled[0]=drawSight[0]=padOwnsPlayerOne=cbrProbe || cobraPairKey(0);
                static bool wasDown=false,wasCoin=false,wasStart=false;
                tc4Down=key(KEY_RIGHT_CONTROL,0xA3);
                shoot[0]=tc4Down && !wasDown;wasDown=tc4Down;
                pedal=!pairPedal && (key(KEY_RIGHT_SHIFT,0xA1)||key(KEY_SPACE,0x20));
                const bool coin=key(KEY_SIX,0x36),startKey=key(KEY_EIGHT,0x38);
                coins=unsigned(coin&&!wasCoin);wasCoin=coin;
                start[0]=startKey&&!wasStart;wasStart=startKey;
            }
            // Poll after device-specific assignments. Either local window may have focus.
            if(pairPedal && !cbrPaused && cobraPairKey(pairPedal))pedal=true;
            if(cbrSeat && !cbrLan && dedicatedPad){
                // Keep the cabinet coin and Start keys available with a pad attached.
                static bool wasCoin=false,wasStart=false;
                bool coin=cobraPairKey(cbrSeat==1?0x35:0x36);
                bool down=cobraPairKey(cbrSeat==1?0x0d:0x38);
                coins|=unsigned(coin&&!wasCoin);
                start[0]|=down&&!wasStart;
                wasCoin=coin;wasStart=down;
            }
            if(cbrProbe) {
                static unsigned prior=0;
                unsigned signals=unsigned(tc4Down || shoot[0])|(unsigned(pedal)<<1)|(unsigned(coins)<<2)|(unsigned(start[0])<<3);
                if(signals!=prior){
                    prior=signals;
                    std::fprintf(stderr,"[CBR PAIR] P%d x=%.3f y=%.3f fire=%d pedal=%d coin=%u start=%d\n",cbrSeat,
                        (pointers[0].x-viewport.x)/viewport.width,(pointers[0].y-viewport.y)/viewport.height,
                        int(tc4Down || shoot[0]),int(pedal),coins,int(start[0]));
                }
            }
            const bool scaledMouseSight = pauseSettings.sight >= vpn3::HighContrastSight ||
                pauseSettings.sightSize[0] != 100 || pauseSettings.sightThickness[0] != 100;
            const bool mouseAims = !padOwnsPlayerOne;
            if (mouseAims)
                mouseAimOffset = {static_cast<double>(pauseSettings.mouseAimOffsetX),
                                  static_cast<double>(pauseSettings.mouseAimOffsetY)};
            const bool mouseOverlay = gpuPresentation && !rawMode && scaledMouseSight && focused && mouseAims &&
                pointer.x >= viewport.x && pointer.y >= viewport.y &&
                pointer.x < viewport.x + viewport.width && pointer.y < viewport.y + viewport.height;
            drawSight[0] |= mouseOverlay;
            const bool hideCursor = cbrHideSight || padOwnsPlayerOne || rawMode || mouseOverlay;
            if (gpuPresentation && cursorHidden != hideCursor)
            {
                cursorHidden = hideCursor;
                if (cursorHidden)
                    HideCursor();
                else
                    ShowCursor();
            }
#endif
            ps2x::iop::ArcadeGuns guns;
            std::array<vpn3::Aim, 2> aims{};
            for (size_t seat = 0; seat < guns.size(); ++seat)
            {
                auto &trigger = triggers[seat];
#ifdef PS2X_HAVE_KZGS
                if (gpuPresentation)
                {
                    const auto &point = pointers[seat];
                    if (!cbrHideSight && drawSight[seat] && screenWidth > 0 && screenHeight > 0 &&
                        point.x >= 0 && point.x < screenWidth && point.y >= 0 && point.y < screenHeight)
                        kzgsSetArcadeCrosshair(static_cast<int>(seat), seat == 0 ? pauseSettings.sight : pauseSettings.p2Sight,
                                             static_cast<float>(point.x / screenWidth), static_cast<float>(point.y / screenHeight),
                                             pauseSettings.sightSize[seat], pauseSettings.sightThickness[seat]);
                    else
                        kzgsSetArcadeCrosshair(static_cast<int>(seat));
                }
#endif
                if (!enabled[seat])
                {
                    trigger = {};
                    if (seat == 0)
                        tc4Shoot = {};
                    startUntil[seat] = 0u;
                    continue;
                }
                auto &aim = aims[seat];
                const vpn3::Point shotOffset = seat == 0 ? mouseAimOffset : vpn3::Point{};
                aim = tc4Cabinet ? tc4wide::sample(pointers[seat],viewport,curvature,shotOffset,cbrwide::displayWide()) :
                    vpn3::sample_aim(pointers[seat], {1.0, 1.0}, viewport,
                                      tc4Cabinet ? 0.0 : 0.01, curvature, shotOffset);
                if (tc4Cabinet)
                {
                    if (seat == 0)
                    {
                        if (start[seat])
                            startUntil[seat] = frame + 16u;
                        cbr_meter::get().input(shoot[seat] || tc4Down);
                        const bool firing = tc4Shoot.update(frame, shoot[seat], tc4Down);
                        // Preserve the sampled position for short taps. Track movement during a hold.
                        if (shoot[seat])
                            trigger.update(frame, aim, true, false, true);
                        const auto &position = !tc4Down && trigger.active(frame) ? trigger.shot() : aim;
                        guns[seat] = tc4Gun(position, firing, frame < startUntil[seat], pedal);
                    }
                    continue;
                }
                aim = applyVpn3Calibration(aim, seat);
                trigger.update(frame, aim, shoot[seat], reload[seat], true);
                if (start[seat])
                    startUntil[seat] = frame + 16u;
                const bool firing = trigger.active(frame);
                guns[seat] = vpn3Gun(firing ? trigger.shot() : aim, firing, frame < startUntil[seat]);
            }
            if (practiceChapter && s_vpn3PracticeStart.load(std::memory_order_relaxed))
                guns[0].buttons |= VPN3_START;
            m_iopSubsystem->setArcadeControls(guns, coins);
            const auto &aim = aims[0];
            const bool showSight = focused && (cbrHideSight || aim.on_screen);
            if (!gpuPresentation && cursorHidden != showSight)
            {
                if (showSight)
                    HideCursor();
                else
                    ShowCursor();
                cursorHidden = showSight;
            }
            if (!gpuPresentation && !cbrHideSight && showSight)
            {
                DrawCircleLines(static_cast<int>(aim.cursor.x), static_cast<int>(aim.cursor.y), 6.0f, WHITE);
                DrawCircle(static_cast<int>(aim.cursor.x), static_cast<int>(aim.cursor.y), 1.0f, WHITE);
            }
        }
        if (!gpuPresentation && m_debugUiInitialized && m_debugUiDrawCallback)
        {
            m_debugUiDrawCallback(*this, m_debugUiUserData);
        }
        if (gpuPresentation)
            WaitTime(rate.low ? 1.0 / 500.0 : 1.0 / 120.0);
        else
            EndDrawing();

        if (WindowShouldClose())
        {
            if(cbrSeat)cobraPairStep(nullptr,2);
            RUNTIME_LOG("[run] window close requested, breaking out of loop");
            requestStop();
            break;
        }
    }

    requestStop();
#ifdef PS2X_HAVE_KZGS
    if ((retryPractice || rateChanged() || savedHideSight != cbrSightHidden().load() || pauseSettings != savedPauseSettings) && !saveVpn3PauseSettings(pauseFile, pauseSettings))
        std::fprintf(stderr, "[VPN3 PAUSE] could not save menu settings\n");
    spu2AudioSetPaused(false);
#endif
    if (gameThread.joinable())
    {
        gameThread.join();
    }
    cbrOutputEndVerified();
    ps2Vif1WorkerShutdown();
#ifdef PS2X_HAVE_KZGS
    ps2x::hardware_gs::close();
#endif

    if (m_debugUiInitialized && m_debugUiShutdownCallback)
    {
        m_debugUiShutdownCallback(*this, m_debugUiUserData);
        m_debugUiInitialized = false;
    }
    UnloadTexture(frameTex);
#if defined(PS2X_HAVE_KZGS) && defined(_WIN32)
    desktopSight.reset();
#endif
    CloseWindow();

    RUNTIME_LOG("[run] exiting loop");
#ifdef PS2X_HAVE_KZGS
    if (retryPractice)
    {
        std::cout.flush();
        std::cerr.flush();
        std::_Exit(VPN3_PRACTICE_RETRY_STATUS);
    }
#endif
}

extern "C" float cbrWideRatio() noexcept { return cbrwide::wideRatio(); }
extern "C" bool cbrDisplayWide() noexcept { return cbrwide::displayWide(); }
