#include "input.hpp"

#include <cmath>

#include <padscore/kpad.h>
#include <vpad/input.h>
#include <coreinit/time.h>

#include "common.hpp"

// Quit gesture: hold "-" on the Wii Remote (or "+" on the GamePad) this long.
static const float QUIT_HOLD_SECONDS = 1.2f;

// After this many consecutive NO_SAMPLES polls (~500 ms at 60 fps), consider
// IR stale so a stalled remote does not keep a ghost crosshair on screen.
static const int NO_SAMPLE_STALE_FRAMES = 30;

// Median of five: the IR camera can momentarily alternate between the two
// sensor-bar LEDs; the median kills single/double-sample spikes outright.
static float Median5(const float v[5]) {
    float a[5];
    for (int i = 0; i < 5; i++) a[i] = v[i];
    for (int i = 1; i < 5; i++) {
        float k = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > k) { a[j + 1] = a[j]; j--; }
        a[j + 1] = k;
    }
    return a[2];
}

bool InputManager::init() {
    VPADInit();
    KPADInit();
    for (int i = 0; i < 4; i++) {
        KPADEnableDPD((KPADChan)i);
        chans_[i].lostFrames = kIrHoldFrames;
    }
    initialised_ = true;
    KLAXON_LOG("input: KPAD/VPAD init, DPD enabled on 4 channels");
    return true;
}

void InputManager::shutdown() {
    // No KPADShutdown() here: Aroma reclaims input at process end.
    initialised_ = false;
}

void InputManager::resetHeld() {
    for (int i = 0; i < 4; i++) {
        chans_[i].heldB = false;
        chans_[i].heldA = false;
        chans_[i].heldMinus = false;
        chans_[i].heldLeft = false;
        chans_[i].heldRight = false;
    }
    vpadPlusHeld_ = false;
    quitHold_ = 0.0f;
    minusHold_ = 0.0f;
    backRequested_ = false;
    st_.triggerPressed = false;
    st_.triggerHeld = false;
    st_.dpadLeft = false;
    st_.dpadRight = false;
}

void InputManager::update(float dt) {
    if (!initialised_) return;
    if (dt < 0.0f) dt = 0.0f;
    if (dt > 0.1f) dt = 0.1f;

    // ---- GamePad: passive, only the "+" hold-to-quit gesture is honoured ----
    {
        VPADStatus vpad;
        VPADReadError vErr = VPAD_READ_NO_SAMPLES;
        int32_t n = VPADRead(VPAD_CHAN_0, &vpad, 1, &vErr);
        if (n > 0 && vErr == VPAD_READ_SUCCESS) {
            vpadPlusHeld_ = (vpad.hold & VPAD_BUTTON_PLUS) != 0;
        } else if (vErr == VPAD_READ_NO_SAMPLES || vErr == VPAD_READ_BUSY) {
            // Normal between GamePad reports: preserve last known state.
        } else {
            vpadPlusHeld_ = false;
        }
    }

    // ---- Wii Remotes: channels 0..3 ----
    st_.connected = false;
    st_.aiming = false;
    st_.triggerPressed = false;
    st_.triggerHeld = false;
    st_.dpadLeft = false;
    st_.dpadRight = false;
    st_.channel = -1;

    bool anyMinusHeld = false;
    int firstConnected = -1;
    int firstAiming = -1;
    int firingChan = -1;

    for (int c = 0; c < 4; c++) {
        Chan& ch = chans_[c];
        KPADStatus kbuf[8];
        KPADError err = KPAD_ERROR_NO_SAMPLES;
        // WUT KPADReadEx fills kbuf newest-first: kbuf[0] is the most recent
        // sample and kbuf[n - 1] is the oldest.
        uint32_t n = KPADReadEx((KPADChan)c, kbuf, 8, &err);

        bool pressedB = false;
        bool pressedA = false;
        bool pressedLeft = false;
        bool pressedRight = false;

        if (n > 0 && err == KPAD_ERROR_OK) {
            ch.connected = true;
            ch.noSampleFrames = 0;

            bool gotValidIr = false;

            // Walk chronologically from oldest (n - 1) to newest (0) so fast
            // button taps inside a burst are never lost and the median filter
            // receives samples in arrival order.
            for (int s = (int)n - 1; s >= 0; s--) {
                const KPADStatus& k = kbuf[s];

                const bool curMinus = (k.hold & WPAD_BUTTON_MINUS) != 0;
                if (curMinus && !ch.heldMinus) {
                    KLAXON_LOG("input: '-' pressed (ch %d)", c);
                }
                ch.heldMinus = curMinus;

                const bool curB     = (k.hold & WPAD_BUTTON_B) != 0;
                const bool curA     = (k.hold & WPAD_BUTTON_A) != 0;
                const bool curLeft  = (k.hold & WPAD_BUTTON_LEFT) != 0;
                const bool curRight = (k.hold & WPAD_BUTTON_RIGHT) != 0;

                if ((k.trigger & WPAD_BUTTON_B) || (!ch.heldB && curB)) {
                    pressedB = true;
                }
                if ((k.trigger & WPAD_BUTTON_A) || (!ch.heldA && curA)) {
                    pressedA = true;
                }
                if ((k.trigger & WPAD_BUTTON_LEFT) || (!ch.heldLeft && curLeft)) {
                    pressedLeft = true;
                }
                if ((k.trigger & WPAD_BUTTON_RIGHT) || (!ch.heldRight && curRight)) {
                    pressedRight = true;
                }

                ch.heldB = curB;
                ch.heldA = curA;
                ch.heldLeft = curLeft;
                ch.heldRight = curRight;

                // IR aim: KPAD reports pos in [-1, +1] (+x right, +y down).
                // k.posValid > 0 means the IR camera sees at least one valid
                // sensor-bar point; k.posValid == 0 means IR is lost.
                if (k.posValid > 0) {
                    float nx = (k.pos.x + 1.0f) * 0.5f;
                    float ny = (k.pos.y + 1.0f) * 0.5f;
                    if (std::isfinite(nx) && std::isfinite(ny) &&
                        nx >= -0.1f && nx <= 1.1f &&
                        ny >= -0.1f && ny <= 1.1f) {
                        if (nx < 0.0f) nx = 0.0f;
                        if (nx > 1.0f) nx = 1.0f;
                        if (ny < 0.0f) ny = 0.0f;
                        if (ny > 1.0f) ny = 1.0f;

                        if (!ch.filterPrimed) {
                            ch.posX = nx;
                            ch.posY = ny;
                            for (int i = 0; i < 5; i++) {
                                ch.rawX[i] = nx;
                                ch.rawY[i] = ny;
                            }
                            ch.rawIdx = 0;
                            ch.filterPrimed = true;
                        } else {
                            ch.rawX[ch.rawIdx] = nx;
                            ch.rawY[ch.rawIdx] = ny;
                            ch.rawIdx = (ch.rawIdx + 1) % 5;
                        }
                        gotValidIr = true;
                    }
                }
            }

            if (gotValidIr) {
                const float mx = Median5(ch.rawX);
                const float my = Median5(ch.rawY);
                float dx = mx - ch.posX;
                float dy = my - ch.posY;
                // Tiny deadzone (~2.5 px at 720p) kills sensor shimmer without
                // sticking when aiming at small Action Max target circles.
                if (std::fabs(dx) < 0.002f) dx = 0.0f;
                if (std::fabs(dy) < 0.002f) dy = 0.0f;
                // Frame-rate-independent smoothing: snappy enough for fast
                // lightgun flicks while staying steady on target.
                const float alpha = 1.0f - std::exp(-24.0f * dt);
                ch.posX += dx * alpha;
                ch.posY += dy * alpha;
                ch.posValid = true;
                ch.lostFrames = 0;
            } else {
                ch.posValid = false;
                if (ch.lostFrames < kIrHoldFrames) ch.lostFrames++;
                if (ch.lostFrames >= kIrHoldFrames) ch.filterPrimed = false;
            }
        } else if (err == KPAD_ERROR_NO_SAMPLES || err == KPAD_ERROR_BUSY ||
                   (err == KPAD_ERROR_OK && n == 0)) {
            // Normal when polling faster than BT packet arrival: preserve
            // connection, held buttons, and IR filter state.
            if (ch.connected) {
                ch.noSampleFrames++;
                if (!ch.posValid && ch.lostFrames < kIrHoldFrames) {
                    ch.lostFrames++;
                } else if (ch.noSampleFrames >= NO_SAMPLE_STALE_FRAMES) {
                    ch.posValid = false;
                    if (ch.lostFrames < kIrHoldFrames) ch.lostFrames++;
                }
                if (ch.lostFrames >= kIrHoldFrames) ch.filterPrimed = false;
            }
        } else {
            // Truly disconnected or uninitialized.
            ch.connected = false;
            ch.posValid = false;
            ch.filterPrimed = false;
            ch.lostFrames = kIrHoldFrames;
            ch.noSampleFrames = 0;
            ch.heldB = ch.heldA = ch.heldMinus = false;
            ch.heldLeft = ch.heldRight = false;
        }

        if (!ch.connected) continue;

        if (ch.heldMinus) anyMinusHeld = true;
        if (firstConnected < 0) firstConnected = c;

        const bool chAiming = ch.posValid || (ch.lostFrames < kIrHoldFrames);
        if (chAiming && firstAiming < 0) firstAiming = c;

        if (pressedLeft)  st_.dpadLeft = true;
        if (pressedRight) st_.dpadRight = true;

        const bool pressing = pressedB || pressedA;
        if (pressing && !st_.triggerPressed) {
            st_.triggerPressed = true;
            st_.triggerIsB = pressedB;
            firingChan = c;
        }
    }

    // Active remote priority:
    //   1. Remote that just fired
    //   2. Channel 0 if it is currently aiming
    //   3. First connected remote with a valid aim
    //   4. Channel 0 if connected, else first connected remote
    const bool ch0Aiming = chans_[0].connected &&
                           (chans_[0].posValid || chans_[0].lostFrames < kIrHoldFrames);
    int active = -1;
    if (firingChan >= 0)            active = firingChan;
    else if (ch0Aiming)             active = 0;
    else if (firstAiming >= 0)      active = firstAiming;
    else if (chans_[0].connected)   active = 0;
    else                            active = firstConnected;

    if (active >= 0) {
        const Chan& ch = chans_[active];
        st_.connected = true;
        st_.channel = active;
        st_.aiming = ch.posValid || (ch.lostFrames < kIrHoldFrames);
        st_.aimX = ch.posX;
        st_.aimY = ch.posY;
        st_.triggerHeld = ch.heldB || ch.heldA;
    }

    // ---- quit / back gestures ----
    //   tap "-" on Wiimote (under 0.5 s) -> back to title from a tape
    //   hold "-" on Wiimote or "+" on GamePad (1.2 s) -> quit cleanly
    backRequested_ = false;
    if (anyMinusHeld) {
        minusHold_ += dt;
    } else {
        if (minusHold_ > 0.0f && minusHold_ < 0.5f) backRequested_ = true;
        minusHold_ = 0.0f;
    }

    const bool quitHeld = anyMinusHeld || vpadPlusHeld_;
    if (quitHeld) {
        quitHold_ += dt;
        if (quitHold_ >= QUIT_HOLD_SECONDS) quitRequested_ = true;
    } else {
        quitHold_ = 0.0f;
    }
}
