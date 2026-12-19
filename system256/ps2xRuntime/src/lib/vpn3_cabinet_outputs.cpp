// CBR2 virtual game outputs. Protocol adapted from the owner's TC4
// vpn3_cabinet_outputs.cpp. No input polling or guest-memory access.
// The host calls Start only for explicit opt-in, Shot only for a committed
// game event, then Stop before shutdown. Stop is safe to call repeatedly.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <windows.h>
#include <process.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#pragma comment(lib,"ws2_32.lib")
#pragma comment(lib,"user32.lib")

extern "C" void cbrOutputStop();

namespace cbr_mame {
namespace {
constexpr char game[] = "cobrata";
constexpr UINT firstId = 12345;
constexpr const char* names[] = {"P1_LmpStart","P2_LmpStart","P1_GunRecoil","P2_GunRecoil"};
constexpr size_t limit = 8;
using State = std::array<bool,4>;
using Clock = std::chrono::steady_clock;

#ifdef CBR_OUTPUT_QA
// The QA translation unit has neither a production port nor broadcast code.
constexpr unsigned short port = 0;
constexpr wchar_t windowClass[] = L"CBR2.Virtual.Output.QA";
constexpr char busPrefix[] = "Local\\CBR2.Virtual.Output.QA.v1.";
#define CBR_OUT_MESSAGE(x) L"CBR2.Virtual.Output.QA." x
HDESK testDesktop = nullptr;
HWND testClient = nullptr;
volatile LONG testPort = 0;
#else
constexpr unsigned short port = 8000;
constexpr wchar_t windowClass[] = L"MAMEOutput";
constexpr char busPrefix[] = "Local\\CBR2.Virtual.Output.v1.";
#define CBR_OUT_MESSAGE(x) L"MAMEOutput" x
#endif

bool nonBlocking(SOCKET s) {
    u_long value=1;
    return ioctlsocket(s,FIONBIO,&value)==0;
}
void disconnect(SOCKET& s) {
    if (s!=INVALID_SOCKET) closesocket(s);
    s=INVALID_SOCKET;
}
bool sendLine(SOCKET s,const char* line) {
    int remaining=static_cast<int>(std::strlen(line));
    while (remaining>0) {
        const int sent=send(s,line,remaining,0);
        if (sent<=0) return false;
        line+=sent;
        remaining-=sent;
    }
    return true;
}
bool sendState(SOCKET s,size_t id,bool value) {
    char msg[48]{};
    std::snprintf(msg,sizeof(msg),"%s = %d\r",names[id],int(value));
    return sendLine(s,msg);
}

struct Stats {unsigned net=0,classic=0,pulses[2]={};};
static thread_local Stats stats;
class Loopback {
    SOCKET listener=INVALID_SOCKET;
    std::array<SOCKET,limit> clients{};
    bool ready=false;
public:
    Loopback() {
        clients.fill(INVALID_SOCKET);
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2,2),&data)!=0) {
            std::fprintf(stderr,"[CBR output] Winsock unavailable\n");
            return;
        }
        ready=true;
        listener=WSASocketW(AF_INET,SOCK_STREAM,IPPROTO_TCP,nullptr,0,WSA_FLAG_NO_HANDLE_INHERIT);
        sockaddr_in address{};
        address.sin_family=AF_INET;
        address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
        address.sin_port=htons(port);
        const BOOL exclusive=TRUE;
        if (listener==INVALID_SOCKET ||
            setsockopt(listener,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,
                       reinterpret_cast<const char*>(&exclusive),sizeof(exclusive))!=0 ||
            bind(listener,reinterpret_cast<const sockaddr*>(&address),sizeof(address))!=0 ||
            listen(listener,int(limit))!=0 || !nonBlocking(listener)) {
            std::fprintf(stderr,"[CBR output] TCP unavailable (%d)\n",WSAGetLastError());
            disconnect(listener);
            return;
        }
#ifdef CBR_OUTPUT_QA
        int length=sizeof(address);
        if (getsockname(listener,reinterpret_cast<sockaddr*>(&address),&length)==0)
            InterlockedExchange(&testPort,ntohs(address.sin_port));
#else
        std::fprintf(stderr,"[CBR output] %s on 127.0.0.1:%u\n",game,unsigned(port));
#endif
    }
    ~Loopback() {
        for (auto& s:clients) {
            if (s==INVALID_SOCKET) continue;
            if (sendLine(s,"mame_stop = 1\r")) shutdown(s,SD_SEND);
            disconnect(s);
        }
        disconnect(listener);
        if (ready) WSACleanup();
#ifdef CBR_OUTPUT_QA
        InterlockedExchange(&testPort,0);
#endif
    }
    void poll(const State& state) {
        if (listener==INVALID_SOCKET) return;
        SOCKET* freeSlot=nullptr;
        for (auto& s:clients) {
            if (s!=INVALID_SOCKET) {
                char discard[128];
                const int n=recv(s,discard,sizeof(discard),0);
                if (!n || (n==SOCKET_ERROR && WSAGetLastError()!=WSAEWOULDBLOCK))
                    disconnect(s);
            }
            if (!freeSlot && s==INVALID_SOCKET) freeSlot=&s;
        }
        SOCKET s=accept(listener,nullptr,nullptr);
        if (s==INVALID_SOCKET) return;
        const BOOL on=TRUE;
        char greeting[48]{};
        std::snprintf(greeting,sizeof(greeting),"mame_start = %s\r",game);
        if (!freeSlot || !nonBlocking(s) ||
            setsockopt(s,IPPROTO_TCP,TCP_NODELAY,reinterpret_cast<const char*>(&on),sizeof(on))!=0 ||
            !sendLine(s,greeting)) {
            disconnect(s);
            return;
        }
        for (size_t i=0;i<state.size();++i) if (!sendState(s,i,state[i])) {
            disconnect(s);
            return;
        }
        *freeSlot=s; ++stats.net;
    }
    void update(size_t i,bool value) {
        for (auto& s:clients)
            if (s!=INVALID_SOCKET && !sendState(s,i,value)) disconnect(s);
    }
};

struct Messages {
    const UINT start=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"Start"));
    const UINT stop=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"Stop"));
    const UINT update=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"UpdateState"));
    const UINT subscribe=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"Register"));
    const UINT unsubscribe=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"Unregister"));
    const UINT name=RegisterWindowMessageW(CBR_OUT_MESSAGE(L"GetIDString"));
};
#undef CBR_OUT_MESSAGE

class Classic {
    struct Client { HWND window=nullptr; LPARAM token=0; };
    const State& state;
    Messages msg;
    std::array<Client,limit> clients{};
    HINSTANCE instance=GetModuleHandleW(nullptr);
    HWND window=nullptr;
    ATOM atom=0;
    static bool valid(HWND client) {
#ifdef CBR_OUTPUT_QA
        if (!testClient || client!=testClient) return false;
#endif
        return IsWindow(client)!=FALSE;
    }
    void announce(UINT message) const {
#ifdef CBR_OUTPUT_QA
        if (valid(testClient)) PostMessageW(testClient,message,reinterpret_cast<WPARAM>(window),0);
#else
        PostMessageW(HWND_BROADCAST,message,reinterpret_cast<WPARAM>(window),0);
#endif
    }
    static LRESULT CALLBACK proc(HWND hwnd,UINT m,WPARAM wp,LPARAM lp) {
        if (m==WM_NCCREATE) {
            auto* create=reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto* self=reinterpret_cast<Classic*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
        return self?self->dispatch(hwnd,m,wp,lp):DefWindowProcW(hwnd,m,wp,lp);
    }
    LRESULT dispatch(HWND sender,UINT m,WPARAM wp,LPARAM id) {
        HWND target=reinterpret_cast<HWND>(wp);
        if (m==WM_CLOSE) return 0; // the worker owns the output window
        if (m==msg.subscribe && valid(target) && target!=sender) {
            Client* slot=nullptr;
            for (auto& c:clients) {
                if (c.window==target && c.token==id) {slot=&c;break;}
                if (!slot && !valid(c.window)) slot=&c;
            }
            if (!slot) return 1;
            const bool known=valid(slot->window);
            *slot={target,id}; if(!known)++stats.classic;
            for (UINT i=0;i<state.size();++i) PostMessageW(target,msg.update,firstId+i,state[i]);
            return known?1:0;
        }
        if (m==msg.unsubscribe) {
            for (auto& c:clients) if (target && c.window==target && c.token==id) {
                c={};
                return 0;
            }
            return 1;
        }
        if (m==msg.name && target!=sender && valid(target)) {
            const char* text=id==0 ? game : "";
            if (id>=firstId && id<firstId+static_cast<LPARAM>(state.size()))
                text=names[id-firstId];
            struct Reply { DWORD id; char name[32]; } reply{static_cast<DWORD>(id),{}};
            const size_t size=std::strlen(text)+1;
            std::memcpy(reply.name,text,size);
            COPYDATASTRUCT copy{1,static_cast<DWORD>(sizeof(DWORD)+size),&reply};
            SendMessageTimeoutW(target,WM_COPYDATA,reinterpret_cast<WPARAM>(sender),
                reinterpret_cast<LPARAM>(&copy),SMTO_ABORTIFHUNG|SMTO_ERRORONEXIT,30,nullptr);
            return 0;
        }
        return DefWindowProcW(sender,m,wp,id);
    }
public:
    explicit Classic(const State& current):state(current) {
        if (!msg.start || !msg.stop || !msg.update || !msg.subscribe || !msg.unsubscribe || !msg.name ||
            FindWindowW(windowClass,nullptr)) return;
        WNDCLASSW type{};
        type.hInstance=instance;
        type.lpszClassName=windowClass;
        type.lpfnWndProc=proc;
        atom=RegisterClassW(&type);
        if (!atom) return;
        window=CreateWindowExW(0,windowClass,windowClass,WS_OVERLAPPED,
            0,0,0,0,nullptr,nullptr,instance,this);
        if (window) announce(msg.start);
    }
    ~Classic() {
        if (window) {announce(msg.stop); DestroyWindow(window);}
        if (atom) UnregisterClassW(windowClass,instance);
    }
    void update(size_t i,bool value) {
        for (auto& c:clients)
            if (c.window && !PostMessageW(c.window,msg.update,firstId+i,value)) c={};
    }
};

// A local P2 only increments one session-scoped counter. No MAME server and
// no network endpoint are started for that process. The P1 publisher samples
// a baseline at Start so a restart never replays shots from an earlier run.
static volatile LONG diagnosticP2=0, diagnosticResult=0;
struct Session {
    HANDLE mapping=nullptr,stop=nullptr,worker=nullptr;
    volatile LONG* shared=nullptr;
    volatile LONG own=0;
    volatile LONG* input=nullptr;
    DWORD initialPeer=0;
};
Session session;
SRWLOCK api=SRWLOCK_INIT;
struct Guard {
    Guard(){ AcquireSRWLockExclusive(&api); }
    ~Guard(){ ReleaseSRWLockExclusive(&api); }
};
DWORD readCount(volatile LONG* value) {
    return value?static_cast<DWORD>(InterlockedCompareExchange(value,0,0)):0;
}
bool pairChannel(const char* token) {
    if (!token || std::strlen(token)!=32) return false;
    char key[sizeof(busPrefix)+32]= {};
    std::memcpy(key,busPrefix,sizeof(busPrefix)-1);
    for (int i=0;i<32;++i) {
        char c=token[i];
        if (c>='A' && c<='F') c=char(c+('a'-'A'));
        if (!((c>='a' && c<='f') || (c>='0' && c<='9'))) return false;
        key[sizeof(busPrefix)-1+i]=c;
    }
    session.mapping=CreateFileMappingA(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(LONG),key);
    if (!session.mapping) return false;
    session.shared=static_cast<volatile LONG*>(MapViewOfFile(session.mapping,FILE_MAP_READ|FILE_MAP_WRITE,0,0,sizeof(LONG)));
    if (!session.shared) return false;
    session.initialPeer=readCount(session.shared);
    return true;
}

struct Pulse {
    DWORD seen=0;
    Clock::time_point deadline{};
    bool next(DWORD count,bool active,Clock::time_point now) {
        // TC4's event semantics: one 35 ms pulse, always with a falling edge
        // before any further rising edge. Never mirror the held input state.
        if (active) return now<deadline;
        if (count==seen) return false;
        seen=count;
        deadline=now+std::chrono::milliseconds(35);
        return true;
    }
};
unsigned __stdcall pump(void*) {
#ifdef CBR_OUTPUT_QA
    if (!testDesktop || !testClient || !SetThreadDesktop(testDesktop)) return 1;
#endif
    State state{}; // both start lamps remain off until their guest meaning is known
    Loopback tcp;
    Classic classic(state);
    Pulse local{},remote{session.initialPeer};
    const auto publish=[&](size_t i,bool value) {
        if (value==state[i]) return;
        state[i]=value; if(value && i>=2 && i<4)++stats.pulses[i-2];
        tcp.update(i,value);
        classic.update(i,value);
    };
    while (WaitForSingleObject(session.stop,0)==WAIT_TIMEOUT) {
        const auto now=Clock::now();
        publish(2,local.next(readCount(&session.own),state[2],now));
        if (session.shared || diagnosticP2) publish(3,remote.next(readCount(session.shared?session.shared:&diagnosticP2),state[3],now));
        tcp.poll(state);
        MSG m;
        for (int n=0;n<32 && PeekMessageW(&m,nullptr,0,0,PM_REMOVE);++n) DispatchMessageW(&m);
        MsgWaitForMultipleObjectsEx(1,&session.stop,4,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
    }
    publish(2,false);
    publish(3,false);
    InterlockedExchange(&diagnosticResult,stats.pulses[0]==1 && !stats.pulses[1]?1:stats.pulses[1]==1 && !stats.pulses[0]?2:0);
    std::fprintf(stderr,"[CBR output] game=%s tcp_connections=%u win32_subscriptions=%u P1_GunRecoil=%u P2_GunRecoil=%u stopped=1\n",
       game,stats.net,stats.classic,stats.pulses[0],stats.pulses[1]);
    return 0;
}
void closeSession() {
    session.input=nullptr;
    if (session.worker) {
        SetEvent(session.stop);
        WaitForSingleObject(session.worker,INFINITE);
        CloseHandle(session.worker);
    }
    if (session.stop) CloseHandle(session.stop);
    if (session.shared) UnmapViewOfFile(const_cast<LONG*>(session.shared));
    if (session.mapping) CloseHandle(session.mapping);
    session.worker=nullptr;
    session.stop=nullptr;
    session.mapping=nullptr;
    session.shared=nullptr;
    session.own=0;
    session.initialPeer=0;
}
} // namespace
} // namespace cbr_mame

extern "C" void cbrOutputStart(int seat,bool lan,const char* token) {
    using namespace cbr_mame;
    Guard lock;
    closeSession();
    if (seat<0 || seat>2) return;
    static const bool cleanup=std::atexit(cbrOutputStop)==0;
    if (!cleanup) return;
    if (!lan && seat!=0) {
        if (!pairChannel(token)) {
            std::fprintf(stderr,"[CBR output] Local session unavailable\n");
            closeSession();
            return;
        }
        if (seat==2) {
            session.input=session.shared;
            return;
        }
    }
    session.stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (session.stop) session.worker=reinterpret_cast<HANDLE>(_beginthreadex(nullptr,0,pump,nullptr,0,nullptr));
    if (!session.worker) {
        std::fprintf(stderr,"[CBR output] Worker unavailable\n");
        closeSession();
        return;
    }
    session.input=&session.own;
}
extern "C" void cbrOutputShot() {
    using namespace cbr_mame;
    Guard lock;
    if (session.input) InterlockedIncrement(session.input);
}
extern "C" void cbrOutputStop() {
    using namespace cbr_mame;
    Guard lock;
    closeSession();
}

extern "C" int cbrSinglePulse(int player) {
    using namespace cbr_mame;
    if(player!=1 && player!=2)return 2;
    cbrOutputStart(0,false,nullptr);
    if(!session.worker)return 3;
    Sleep(1800);
    if(player==1)cbrOutputShot();else InterlockedIncrement(&diagnosticP2);
    Sleep(400);
    cbrOutputStop();
    return diagnosticResult==player?0:5;
}
