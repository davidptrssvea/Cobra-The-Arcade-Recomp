// CBR2 optional motion input. The public side is included after r14's TC4Input.
// The implementation is compiled in an isolated unit so SDL and Windows headers
// never collide with raylib or change the game's input transport.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#ifdef CBR_GYRO_BUILD
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <Xinput.h>
#define TC4_INPUT_IMPL
#include "input_api.h"
#include "cbr_sensor.inl"
#include "cbr_buttons.inl"
#endif

namespace cbrgyro {
static_assert(sizeof(TC4Input)==40 && offsetof(TC4Input,held)==16 && offsetof(TC4Input,active)==36,
              "Use r14's game input structure, without the newer motion fields");
struct Frame {
    TC4Input pad{};
    double dx=0, dy=0;
    bool center=false;
    const char* label=nullptr;
};
void poll(int phase, bool calibrate, const unsigned* masks, Frame& output);
void stop();

#ifdef CBR_GYRO_BUILD
// Static SDL gamepad build only. No display, audio, link, configuration files
// or alternative raw mouse receiver. Treat all angles as timestamped deltas.
static unsigned heldActions=0;
static int gain() {
    const char* value=std::getenv("CBR_GYRO_SENSITIVITY");
    if (!value) return 100;
    char* end=nullptr;
    const long n=std::strtol(value,&end,10);
    return *end || n<25 || n>300 ? 100 : int(n);
}
void stop() {
    auto& hub=motion::hub();
    hub.shutdown();
    hub={};
    heldActions=0;
}
void poll(int phase, bool calibrate, const unsigned* masks, Frame& output) {
    auto& hub=motion::hub();
    if (!hub.open()) return;
    auto& seat=hub.seats[0];
    auto& view=seat.config.view;
    auto& device=hub.pads[0];
    const Uint64 now=SDL_GetTicks();
    const bool changed=seat.previous!=phase;
    seat.previous=phase;
    seat.slot=0;
    view.enabled=1;
    static const int sensitivity=gain();
    view.sensitivity=sensitivity;
    hub.pump(now);
    const bool reset=changed || seat.lastId!=device.id;
    if (reset || phase==0 || phase==3) {
        device.dx=device.dy=0;
        device.last=0;
        seat.center=false;
        if (seat.calibrating()) view.status=GyroIdle;
    }
    if (seat.lastId!=device.id) {
        seat.lastId=device.id;
        seat.config.identity=0;
        seat.buttons=heldActions=0;
        view.status=GyroIdle;
        view.calibrated=false;
    }
    view.sensor=device.pad && device.sensor;
    if (!view.sensor || phase==0) return;
    auto& pad=output.pad;
    padSample(motion::translate(device.pad),masks,pad);
    pad.active=true;
    const unsigned presses=reset ? 0u : (pad.physical & ~seat.buttons);
    pad.pressed=reset ? 0u : (pad.held & ~heldActions);
    seat.buttons=pad.physical;
    heldActions=pad.held;
    if (phase==2 && (calibrate || (presses & (1u<<16))))
        seat.calibrate(now); // F5 or L3 in Input Test only.
    if (seat.calibrating() && (now-seat.lastSample>900 || now-seat.begin>6000))
        view.status=GyroLost;
    if ((phase==1 || phase==2) && !seat.calibrating()) {
        output.dx=device.dx;
        output.dy=device.dy;
        output.center=seat.center || (presses & (1u<<17)); // R3
        seat.center=false;
    }
    device.dx=device.dy=0;
    output.label=seat.calibrating() ? "Gyro / Keep still" :
        view.status==GyroMoving ? "Moved / F5 retry" :
        view.status==GyroLost ? "No data / F5 retry" :
        view.calibrated ? "Gyro / Calibrated" : "Gyro / F5 calibrate";
}
#else
class Session {
    bool enabled=false, started=false;
public:
    explicit Session(bool allowed) {
        const char* option=allowed ? std::getenv("CBR_GYRO") : nullptr;
        enabled=option && std::strcmp(option,"1")==0;
    }
    Session(const Session&)=delete;
    Session& operator=(const Session&)=delete;
    ~Session() { if (started) stop(); }
    bool select(bool automatic) {
        if (!automatic && started) {
            stop();
            started=false;
        }
        return enabled && automatic;
    }
    void read(bool focused, int phase, bool key, const unsigned* masks, Frame& frame) {
        if (!focused && !started) return;
        started=true;
        poll(focused ? phase : 0,key,masks,frame);
    }
};

inline void apply(vpn3::Point& point, const Frame& frame) {
    if (!frame.pad.active) return;
    if (frame.center) { point={.5,.5}; return; }
    point.x=std::clamp(point.x+frame.dx*.75,.045,.955);
    point.y=std::clamp(point.y+frame.dy,.045,.955);
}
#endif
} // namespace cbrgyro
