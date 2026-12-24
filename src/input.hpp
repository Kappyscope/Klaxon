// input.hpp — Wii Remote (KPAD) input: IR aiming, B trigger, quit gesture.
//
// The Wii Remote IS the Action Max gun: the IR camera gives the aim point,
// the B (or A) trigger fires, D-pad Left/Right backs up menu selection, tap
// "-" leaves a tape, and hold "-" (~1.2 s) quits cleanly.  All four channels
// are polled; a remote that just fired wins, otherwise channel 0 when aiming,
// otherwise the first connected remote with a valid aim.  The GamePad is
// passive ("PadCon") — only holding "+" to quit is honoured.
#pragma once

#include <cstdint>

class InputManager {
public:
    bool init();          // VPADInit / KPADInit / KPADEnableDPD
    void shutdown();
    void update(float dt);

    // Clear latched holds/edges across background->foreground transitions.
    void resetHeld();

    struct State {
        bool connected       = false;
        bool aiming          = false;   // valid IR sample on screen
        float aimX           = 0.5f;    // [0,1] screen space, 0 = left
        float aimY           = 0.5f;    // [0,1] screen space, 0 = top
        bool triggerPressed  = false;   // edge this frame (B or A)
        bool triggerHeld     = false;
        bool triggerIsB      = true;    // which button fired (telemetry)
        bool dpadLeft        = false;   // edge this frame (menu backup)
        bool dpadRight       = false;   // edge this frame (menu backup)
        int  channel         = -1;      // KPAD channel of the active remote
    };

    const State& state() const { return st_; }
    bool quitRequested() const { return quitRequested_; }

    // "Leave the tape" gesture: a tap of "-" on Wiimote.  Set for one frame on release.
    bool backRequested() const { return backRequested_; }
    void clearBack() { backRequested_ = false; }

private:
    static const int kIrHoldFrames = 15;   // ~250 ms at 60 fps

    struct Chan {
        bool  connected = false;
        bool  heldB = false;
        bool  heldA = false;
        bool  heldMinus = false;
        bool  heldLeft = false;
        bool  heldRight = false;
        float posX = 0.5f, posY = 0.5f;
        float rawX[5] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        float rawY[5] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
        int   rawIdx = 0;
        bool  filterPrimed = false;
        bool  posValid = false;
        int   lostFrames = kIrHoldFrames;
        int   noSampleFrames = 0;
    };

    State st_{};
    Chan  chans_[4];
    bool  vpadPlusHeld_ = false;
    bool  quitRequested_ = false;
    float quitHold_ = 0.0f;
    float minusHold_ = 0.0f;
    bool  backRequested_ = false;
    bool  initialised_ = false;
};
