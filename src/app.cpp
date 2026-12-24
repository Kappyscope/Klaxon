#include "app.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <SDL_image.h>
#include <SDL_ttf.h>

#include "common.hpp"
#include "res_loader.hpp"

// ---------------------------------------------------------------------------
// Screen constants
// ---------------------------------------------------------------------------
static const int   SCREEN_W = 1280;
static const int   SCREEN_H = 720;
static const float GAME_OVER_SECONDS = 8.0f;

// Card strip geometry shared between updateGameSelect() and renderGameSelect().
static const int kCardW = 210;
static const int kCardH = 300;

// ---------------------------------------------------------------------------
// Init
// ---------------------------------------------------------------------------

void App::loadSettings() {
    std::string path = ResolveAssetPath("config.txt");
    if (path.empty()) return;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        std::string s(line);
        size_t eq = s.find('=');
        if (eq == std::string::npos) continue;
        std::string key = Trim(s.substr(0, eq));
        std::string val = Trim(s.substr(eq + 1));
        if (key.empty() || key[0] == '#') continue;

        if      (key == "aim_flip_y")        aimFlipY_     = (val == "1" || val == "true");
        else if (key == "video_dar_4_3")     videoDar43_   = (val == "1" || val == "true");
        else if (key == "full_media_verify") fullVerify_   = (val == "1" || val == "true");
        else if (key == "audio")             audioEnabled_ = !(val == "0" || val == "false");
        else if (key == "title_level")       titleLevel_   = ParseIntDefault(val, 9);
        else if (key == "autoplay")          autoplay_     = (val == "1" || val == "true");
        else if (key == "dumpframe")         dumpFrame_    = ParseIntDefault(val, -1);
        else if (key == "video_static")      videoStatic_  = !(val == "0" || val == "false");
        else if (key == "video_mode")        videoMode_    = ParseIntDefault(val, 1);
        else if (key == "logo")              useLogo_      = !(val == "0" || val == "false");
    }
    fclose(f);
}

void App::stageSounds() {
    auto stage = [&](int slot, const char* rel) {
        std::string path = ResolveAssetPath(rel);
        if (path.empty()) {
            KLAXON_LOG("sound missing: %s", rel);
            sndStage_[slot] = -1;
            return;
        }
        sndStage_[slot] = ResStageWav(path);
    };
    stage(0, "assets/sounds/sound_gunshot.wav");
    stage(1, "assets/sounds/sound_goodhit.wav");
    stage(2, "assets/sounds/sound_badhit.wav");
    stage(3, "assets/sounds/sound_gameover.wav");
    stage(4, "assets/sounds/sound_getreadyforaction.wav");
    stage(5, "assets/sounds/sound_actionmax.wav");
    stage(6, "assets/sounds/sound_asteadyaimiscritical.wav");
    stage(7, "assets/sounds/sound_splash.wav");
}

void App::decodeSounds() {
    // Pure memory work: done BEFORE the audio device exists, because allocating
    // while a device is open has crashed the console repeatedly.
    const uint32_t devRate = 48000;
    KLAXON_LOG("decodeSounds: begin (target %u Hz, pre-audio)", devRate);

    sndClips_.clear();
    sndClips_.reserve(8);

    for (int i = 0; i < 8; i++) {
        if (sndStage_[i] < 0) {
            KLAXON_LOG("sfx[%d]: not staged", i);
            continue;
        }
        std::unique_ptr<SfxClip> clip(new SfxClip());
        if (!ResDecodeWav(sndStage_[i], devRate, clip.get())) {
            KLAXON_LOG("sfx[%d]: decode FAILED", i);
            continue;
        }
        KLAXON_LOG("sfx[%d]: decoded %u frames", i, clip->frames);
        sndClips_.push_back(std::move(clip));
        clipSlots_[sndClips_.size() - 1] = i;
    }
    KLAXON_LOG("decodeSounds: done (%d clips)", (int)sndClips_.size());
}

// Called AFTER tape_.init(): registers the already-decoded PCM with the mixer
// (no allocation, just pointers) and starts the device.
void App::registerSounds() {
    int* ids[8] = { &sndGunshot_, &sndGoodHit_, &sndBadHit_, &sndGameOver_,
                    &sndGetReady_, &sndActionMax_, &sndSteadyAim_, &sndSplash_ };
    for (int i = 0; i < 8; i++) *ids[i] = -1;

    for (size_t i = 0; i < sndClips_.size(); i++) {
        SfxClip* clip = sndClips_[i].get();
        const int id = tape_.addSfx(clip->pcm.data(), clip->frames);
        const int slot = clipSlots_[i];
        if (id >= 0 && slot >= 0 && slot < 8) *ids[slot] = id;
    }

    const uint32_t actual = tape_.audioDeviceRate();
    if (actual != 48000) {
        KLAXON_LOG("WARNING: device opened at %u Hz, clips were built for 48000",
                   actual);
    }

    KLAXON_LOG("sounds ready: gun=%d good=%d bad=%d over=%d ready=%d "
               "jingle=%d steady=%d splash=%d",
               sndGunshot_, sndGoodHit_, sndBadHit_, sndGameOver_,
               sndGetReady_, sndActionMax_, sndSteadyAim_, sndSplash_);

    // Audio starts LAST: from here on nothing needs to read assets or build text.
    tape_.startAudio();
}

void App::warmAllText() {
    const SDL_Color accent   = {  92, 160, 255, 255 };
    const SDL_Color paleBlue = { 176, 205, 245, 255 };
    const SDL_Color white    = { 235, 235, 240, 255 };
    const SDL_Color dim      = { 150, 165, 195, 255 };
    const SDL_Color red      = { 255,  42,  42, 255 };
    const SDL_Color missRed  = { 255,  80,  80, 255 };
    const SDL_Color cardMiss = { 130,  60,  60, 255 };
    const SDL_Color grayNote = { 170, 175, 185, 255 };
    int w = 0, h = 0;

    // 1) Dynamic numeric glyphs (DSEG7 score digits + 16px/20px stat digits).
    hud_.warmDynamicGlyphs();

    // 2) SPLASH
    hud_.textTexture("wordmark",  "KLAXON", hud_.fontDisplay(96), accent, &w, &h);
    hud_.textTexture("splashsub", "AN ACTION MAX EXPERIENCE",
                     hud_.fontBody(16), dim, &w, &h);

    // 3) TITLE
    hud_.textTexture("titlesub",      "A C T I O N   M A X", hud_.fontBody(20), paleBlue, &w, &h);
    hud_.textTexture("lastgametitle", "LAST GAME",           hud_.fontBody(20), accent, &w, &h);
    hud_.textTexture("pullstart",     "PULL TRIGGER TO START", hud_.fontBody(20), accent, &w, &h);
    hud_.textTexture("credit1",       "ScottD / Singe / DAPHNE", hud_.fontBody(16), dim, &w, &h);
    hud_.textTexture("toast_quit",    "Hold - (Wiimote) to quit", hud_.fontBody(20), white, &w, &h);

    // Stat row labels (16px paleBlue for TITLE, 20px white for GAME OVER)
    hud_.textTexture("lglbl0", "Shots Fired: ", hud_.fontBody(16), paleBlue, &w, &h);
    hud_.textTexture("lglbl1", "Good Hits:   ", hud_.fontBody(16), paleBlue, &w, &h);
    hud_.textTexture("lglbl2", "Bad Hits:    ", hud_.fontBody(16), paleBlue, &w, &h);
    hud_.textTexture("lglbl3", "Game Score:  ", hud_.fontBody(16), paleBlue, &w, &h);

    hud_.textTexture("golbl0", "Shots Fired: ", hud_.fontBody(20), white, &w, &h);
    hud_.textTexture("golbl1", "Good Hits:   ", hud_.fontBody(20), white, &w, &h);
    hud_.textTexture("golbl2", "Bad Hits:    ", hud_.fontBody(20), white, &w, &h);
    hud_.textTexture("golbl3", "Game Score:  ", hud_.fontBody(20), white, &w, &h);

    // 4) GAME_SELECT
    hud_.textTexture("selecthead",   "SELECT GAME", hud_.fontDisplay(48), accent, &w, &h);
    hud_.textTexture("missing",      "MEDIA MISSING", hud_.fontBody(16), missRed, &w, &h);
    hud_.textTexture("toast_select", "AIM at a game - PULL B to play",
                     hud_.fontBody(20), white, &w, &h);
    for (size_t i = 0; i < registry_.games().size() && i < 5; i++) {
        const GameConfig& cfg = registry_.games()[i];
        SDL_Color tc = cfg.ready ? white : cardMiss;
        hud_.textTexture("cardtitle" + std::to_string(i), cfg.title.c_str(),
                         hud_.fontBody(16), tc, &w, &h);
        hud_.textTexture("gotitle" + std::to_string(i), cfg.title.c_str(),
                         hud_.fontBody(20), white, &w, &h);
    }

    // 5) INTRO
    hud_.textTexture("getready", "GET READY!", hud_.fontDisplay(48), accent, &w, &h);

    // 6) GAME_OVER
    hud_.textTexture("gameover", "GAME OVER",          hud_.fontDisplay(96), red, &w, &h);
    hud_.textTexture("gocont",   "PULL B TO CONTINUE", hud_.fontBody(20), accent, &w, &h);

    // 7) NO_MEDIA
    hud_.textTexture("nomedia", "NO READY GAMES", hud_.fontDisplay(48), missRed, &w, &h);
    hud_.textTexture("noline1",
                     "Copy the tape media to <SD>:/wiiu/apps/Klaxon-ActionMax/data/media/",
                     hud_.fontBody(16), grayNote, &w, &h);
    hud_.textTexture("noline2",
                     "Get the tapes from archive.org and run tools/prepare_media.ps1 (see README).",
                     hud_.fontBody(16), grayNote, &w, &h);
    for (size_t i = 0; i < registry_.games().size() && i < 5; i++) {
        const GameConfig& g = registry_.games()[i];
        std::string line = g.id + ": " + g.statusNote;
        hud_.textTexture("nogame" + std::to_string(i), line.c_str(),
                         hud_.fontBody(16), grayNote, &w, &h);
    }
    if (!registry_.commonReady) {
        std::string cline = "common: " + registry_.commonStatusNote;
        hud_.textTexture("nocommon", cline.c_str(), hud_.fontBody(16), missRed, &w, &h);
    }

    KLAXON_LOG("hud: all UI text & dynamic glyphs pre-warmed (zero mid-run font allocs)");
}

void App::preloadTextures() {
    // Box arts only (title background stills are not drawn).
    for (size_t i = 0; i < registry_.games().size() && i < 5; i++) {
        const GameConfig& cfg = registry_.games()[i];
        std::string artPath = ResolveAssetPath("assets/sprites/sprite_" + cfg.id + ".png");
        texArt_[i] = artPath.empty() ? nullptr : ResLoadTexture(renderer_, artPath);
        KLAXON_LOG("preload %-14s art=%d", cfg.id.c_str(),
                   texArt_[i] != nullptr);
    }
}

bool App::init() {
    KLAXON_LOG("=== app init begin ===");

    loadSettings();
    KLAXON_LOG("settings: aim_flip_y=%d video_dar_4_3=%d full_verify=%d audio=%d video_mode=%d",
               (int)aimFlipY_, (int)videoDar43_, (int)fullVerify_,
               (int)audioEnabled_, videoMode_);

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        KLAXON_LOG("SDL_Init(VIDEO) FAILED: %s", SDL_GetError());
        return false;
    }
    if (TTF_Init() != 0) {
        KLAXON_LOG("TTF_Init FAILED: %s", TTF_GetError());
        return false;
    }
    if (IMG_Init(IMG_INIT_PNG) == 0) {
        KLAXON_LOG("IMG_Init FAILED: %s", IMG_GetError());
        return false;
    }

    window_ = SDL_CreateWindow("Klaxon Action Max",
                               SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                               SCREEN_W, SCREEN_H, SDL_WINDOW_SHOWN);
    if (!window_) {
        KLAXON_LOG("SDL_CreateWindow FAILED: %s", SDL_GetError());
        return false;
    }
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_ACCELERATED);
    if (!renderer_) {
        KLAXON_LOG("accelerated renderer failed, trying software: %s", SDL_GetError());
        renderer_ = SDL_CreateRenderer(window_, -1, 0);
    }
    if (!renderer_) {
        KLAXON_LOG("SDL_CreateRenderer FAILED: %s", SDL_GetError());
        return false;
    }
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);

    // First paint so the screen is not garbage while assets load.
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);
    SDL_RenderPresent(renderer_);

    registry_.load(fullVerify_);

    // All asset file reads happen BEFORE the audio stack and decode thread
    // start: on hardware, file reads hang once SDL's audio thread is live.
    input_.init();
    hud_.init(renderer_);
    stageSounds();
    preloadTextures();

    // Pre-warm EVERY static text texture and dynamic numeric glyph across all
    // screens BEFORE opening the audio device.
    warmAllText();

    // Decode WAV SFX purely in memory before the audio device exists.
    decodeSounds();

    // Audio device + decode thread LAST, after every file read and allocation.
    tape_.init(audioEnabled_);

    // Register the decoded PCM (pointers only) and unpause the device.
    registerSounds();

    state_ = (registry_.readyCount() > 0 && registry_.commonReady)
                 ? AppState::SPLASH
                 : AppState::NO_MEDIA;

    // User-provided boot jingle: plays under the KLAXON splash and into the
    // title screen; the original Singe title sting stays silent when it did.
    if (state_ == AppState::SPLASH && sndSplash_ >= 0) {
        tape_.playSfx(sndSplash_);
        splashJinglePlayed_ = true;
        titleJingleDone_ = true;
        KLAXON_LOG("splash jingle playing");
    }

    KLAXON_LOG("=== app init done (ready games: %d) ===", registry_.readyCount());
    return true;
}

void App::shutdown() {
    if (shutDown_) return;
    shutDown_ = true;

    KLAXON_LOG("shutdown: begin");

    tape_.shutdown();   // safe even if tape_.init() never ran

    // Watchdog: if the ProcUI/GX2 teardown below stalls, force the process down
    // after 5 seconds so the OS takes the screen back.
    pthread_t dog;
    if (pthread_create(&dog, nullptr, &App::shutdownWatchdog, nullptr) == 0) {
        pthread_detach(dog);
        KLAXON_LOG("shutdown: watchdog armed (5 s)");
    }

    KLAXON_LOG("shutdown: SDL video quit");
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    // If SDL did not own ProcUI (Aroma), release it ourselves; harmless when
    // SDL already did (ProcUIIsRunning() is then false).
    if (ProcUIIsRunning()) {
        KLAXON_LOG("shutdown: ProcUIShutdown (SDL did not own ProcUI)");
        ProcUIShutdown();
    }

    KLAXON_LOG("shutdown: done - exiting process now");
    LogClose();

    // Leave immediately: avoids destructor/CRT lockup on abandoned threads.
    _exit(0);
}

void* App::shutdownWatchdog(void*) {
    struct timespec ts;
    ts.tv_sec  = 5;
    ts.tv_nsec = 0;
    nanosleep(&ts, nullptr);
    KLAXON_LOG("shutdown: handshake stalled - forcing exit");
    LogClose();
    _exit(0);
    return nullptr;
}

// ---------------------------------------------------------------------------
// Flow transitions
// ---------------------------------------------------------------------------

void App::enterTitle() {
    tape_.stop();
    hasVideoFrame_ = false;
    menuTapePending_ = false;
    state_ = AppState::TITLE;
    stateTime_ = 0.0f;
    inputLock_ = 0.30f;
    activeGame_ = -1;
    KLAXON_LOG("-> TITLE");

    // Title jingle once when boot splash jingle wasn't played.
    if (!titleJingleDone_ && sndActionMax_ >= 0) {
        tape_.playSfx(sndActionMax_);
        actionMaxId_ = sndActionMax_;
        actionMaxPlaying_ = true;
        titleJingleDone_ = true;
    }
}

void App::startSelectedGameIntro() {
    if (selectedGame_ < 0 || selectedGame_ >= (int)registry_.games().size()) return;
    const GameConfig& cfg = registry_.games()[selectedGame_];

    GamePlayfield pf;
    pf.highThreshold = cfg.highThreshold;
    pf.lowThreshold  = cfg.lowThreshold;
    pf.sensorX       = cfg.sensorX;
    pf.sensorY       = cfg.sensorY;
    pf.sensorLeft    = cfg.sensorLeft;
    pf.sensorTop     = cfg.sensorTop;
    detector_.beginGame(pf);

    activeGame_ = selectedGame_;
    hasVideoFrame_ = false;
    hitLightTimer_ = 0.0f;

    tape_.startIntro(registry_.introMediaPath, cfg.lengthIntro);
    if (sndGetReady_ >= 0) tape_.playSfx(sndGetReady_);
    state_ = AppState::INTRO;
    stateTime_ = 0.0f;
    inputLock_ = 0.40f;
    KLAXON_LOG("intro: %s (score reset to 0)", cfg.title.c_str());
    lastScoreLogged_ = 0;
}

void App::finishGame() {
    const GameConfig* cfg = (activeGame_ >= 0 &&
                             activeGame_ < (int)registry_.games().size())
                                ? &registry_.games()[activeGame_]
                                : nullptr;
    lastShots_ = detector_.shotsFired();
    lastGood_  = detector_.shotsGood();
    lastBad_   = detector_.shotsBad();

    KLAXON_LOG("game over: %s shots=%d good=%d bad=%d score=%d",
               cfg ? cfg->title.c_str() : "(none)",
               lastShots_, lastGood_, lastBad_, detector_.score());

    if (sndGameOver_ >= 0) {
        tape_.playSfx(sndGameOver_);
        KLAXON_LOG("game over: sting queued");
    }

    // Stop the finished gameplay segment cleanly and defer opening the menu
    // loop by 0.25 s so the audio sting + screen transition settle first.
    tape_.stop();
    hasVideoFrame_ = false;
    menuTapePending_ = !registry_.menuMediaPath.empty();
    state_ = AppState::GAME_OVER;
    stateTime_ = 0.0f;
    inputLock_ = 0.40f;
    detector_.reset();
    KLAXON_LOG("game over: state set (menu tape %s)",
               menuTapePending_ ? "deferred" : "none");
}

void App::ensureVideoTexture(int w, int h) {
    if (texVideo_ && texVideoW_ == w && texVideoH_ == h) return;
    if (texVideo_)  { SDL_DestroyTexture(texVideo_);  texVideo_ = nullptr; }
    if (texVideo2_) { SDL_DestroyTexture(texVideo2_); texVideo2_ = nullptr; }

    tileCount_ = (w > 1024) ? 2 : 1;
    tileW_     = (tileCount_ == 2) ? ((w + 1) / 2) : w;

    const SDL_TextureAccess access = videoStatic_ ? SDL_TEXTUREACCESS_STATIC
                                                  : SDL_TEXTUREACCESS_STREAMING;
    texVideo_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                                  access, tileW_, h);
    if (texVideo_ && tileCount_ == 2) {
        texVideo2_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGBA32,
                                       access, w - tileW_, h);
    }
    if (texVideo_) {
        SDL_SetTextureBlendMode(texVideo_, SDL_BLENDMODE_BLEND);
        if (texVideo2_) SDL_SetTextureBlendMode(texVideo2_, SDL_BLENDMODE_BLEND);
        texVideoW_ = w;
        texVideoH_ = h;
        KLAXON_LOG("video texture %dx%d in %d tile(s) of %d px (%s)",
                   w, h, tileCount_, tileW_,
                   videoStatic_ ? "static" : "streaming");
    } else {
        KLAXON_LOG("video texture %dx%d FAILED: %s", w, h, SDL_GetError());
    }
}

// ---------------------------------------------------------------------------
// Aiming & Tape frame consumption (FIFO hit logic + single texture upload)
// ---------------------------------------------------------------------------

void App::aimScreenCoords(float* sx, float* sy) const {
    const InputManager::State& in = input_.state();
    float ax = in.aimX;
    float ay = aimFlipY_ ? (1.0f - in.aimY) : in.aimY;
    *sx = ax * (float)SCREEN_W;
    *sy = ay * (float)SCREEN_H;
}

void App::aimToOverlay(int* ox, int* oy) const {
    const InputManager::State& in = input_.state();
    if (!in.aiming) {
        // Pointing away from the sensor bar -> cleanly off-screen (PIXEL_UNKNOWN).
        *ox = -1;
        *oy = -1;
        return;
    }

    float sx = 0.0f, sy = 0.0f;
    aimScreenCoords(&sx, &sy);

    SDL_Rect vr;
    videoRect(&vr);
    // Screen -> video pixels -> Singe overlay (360x240, video is 2x overlay).
    // Use floorf() so negative coordinates inside the left pillarbox remain
    // strictly negative instead of truncating toward zero.
    float fx = (sx - (float)vr.x) * (float)OVERLAY_W / (float)vr.w;
    float fy = (sy - (float)vr.y) * (float)OVERLAY_H / (float)vr.h;
    *ox = (int)std::floor(fx);
    *oy = (int)std::floor(fy);
}

void App::consumeTapeFrames() {
    // 1) Drain every unread decoded frame in chronological FIFO order so
    //    HitDetector sees exact consecutive sensor-patch flips.
    bool gotFrame = false;
    while (tape_.pollFrame()) {
        gotFrame = true;

        if (state_ == AppState::PLAYING && activeGame_ >= 0) {
            int ox = 0, oy = 0;
            aimToOverlay(&ox, &oy);
            ShotDecision d = detector_.onFrame(&TapePlayer::pixelProbe,
                                               &tape_, ox, oy);
            if (d != SHOT_NONE) {
                int pr = 0, pg = 0, pb = 0;
                TapePlayer::pixelProbe(&tape_, ox, oy, &pr, &pg, &pb);
                KLAXON_LOG("shot: aim=(%d,%d) rgb=%d,%d,%d decision=%d score=%d",
                           ox, oy, pr, pg, pb, (int)d, detector_.score());
            }
            if (d == SHOT_GOOD) {
                hitLightTimer_ = 0.5f;
                if (sndGoodHit_ >= 0) tape_.playSfx(sndGoodHit_);
            } else if (d == SHOT_BAD) {
                if (sndBadHit_ >= 0) tape_.playSfx(sndBadHit_);
            }
        }
    }

    if (!gotFrame) return;

    // 2) Upload ONLY the newest frame consumed this tick to the GPU texture.
    const int frameW = tape_.frame().width;
    const int frameH = tape_.frame().height;
    const uint8_t* src = tape_.frame().rgba;
    if (!src || frameW <= 0 || frameH <= 0) return;

    // Downscale 720x480 -> 360x240 to stay under the Wii U renderer's 512 px
    // texture width limit, and force alpha = 255 (pl_mpeg leaves alpha untouched).
    int vw = frameW, vh = frameH;
    if (frameW > 512) {
        vw = 360;
        vh = (int)((long long)frameH * vw / frameW);
        if (vh < 1) vh = 1;
    }

    const size_t need = (size_t)vw * vh * 4;
    if (vScaled_.size() != need) vScaled_.resize(need);
    for (int y = 0; y < vh; y++) {
        const int sy = (int)((long long)y * frameH / vh);
        const uint8_t* srow = src + (size_t)sy * frameW * 4;
        uint8_t* drow = vScaled_.data() + (size_t)y * vw * 4;
        for (int x = 0; x < vw; x++) {
            const int sx = (int)((long long)x * frameW / vw);
            const uint8_t* p = srow + (size_t)sx * 4;
            drow[x * 4 + 0] = p[0];
            drow[x * 4 + 1] = p[1];
            drow[x * 4 + 2] = p[2];
            drow[x * 4 + 3] = 255;
        }
    }
    src = vScaled_.data();

    ensureVideoTexture(vw, vh);
    if (texVideo_) {
        int rc = 0;

        for (int t = 0; t < tileCount_; t++) {
            const int tw = (t == 0) ? tileW_ : (vw - tileW_);
            const uint8_t* base = src + (size_t)t * tileW_ * 4;
            SDL_Texture* tex = (t == 0) ? texVideo_ : texVideo2_;
            if (!tex || tw <= 0) { rc = -1; continue; }

            if (videoMode_ == 1) {
                SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(
                    (void*)base, tw, vh, 32, vw * 4, SDL_PIXELFORMAT_RGBA32);
                if (!s) { rc = -1; continue; }
                SDL_Texture* nt = SDL_CreateTextureFromSurface(renderer_, s);
                SDL_FreeSurface(s);
                if (!nt) { rc = -1; continue; }
                SDL_SetTextureBlendMode(nt, SDL_BLENDMODE_BLEND);
                SDL_DestroyTexture(tex);
                if (t == 0) texVideo_ = nt; else texVideo2_ = nt;
            } else if (videoMode_ == 2) {
                void* px = nullptr;
                int pitch = 0;
                if (SDL_LockTexture(tex, nullptr, &px, &pitch) != 0) { rc = -1; continue; }
                for (int y = 0; y < vh; y++) {
                    SDL_memcpy((uint8_t*)px + (size_t)y * pitch,
                               base + (size_t)y * vw * 4, (size_t)tw * 4);
                }
                SDL_UnlockTexture(tex);
            } else {
                SDL_Rect r = { 0, 0, tw, vh };
                if (SDL_UpdateTexture(tex, &r, base, vw * 4) != 0) rc = -1;
            }
        }

        if (rc != 0 && videoMode_ == 0) {
            KLAXON_LOG("video: update failed (%s) - trying surface mode",
                       SDL_GetError());
            videoMode_ = 1;
        }
        hasVideoFrame_ = true;

        // Log the first 6 frames and then every 300 frames (~10 s) to avoid
        // periodic SD-card flush stalls during gameplay.
        if (videoDbg_ < 6 || (videoDbg_ % 300) == 0) {
            const uint8_t* p  = tape_.frame().rgba;
            const uint8_t* c1 = p + ((size_t)(frameH / 2) * frameW + (frameW / 2)) * 4;
            uint64_t sum = 0;
            int peak = 0;
            for (size_t i = 0; i < (size_t)frameW * frameH; i += 7) {
                int lum = (p[i * 4] * 30 + p[i * 4 + 1] * 59 + p[i * 4 + 2] * 11) / 100;
                sum += (uint64_t)lum;
                if (lum > peak) peak = lum;
            }
            int mean = (int)(sum / (((size_t)frameW * frameH) / 7 + 1));
            KLAXON_LOG("video[%d] %dx%d->%dx%d upd=%d mid=%d,%d,%d mean=%d peak=%d",
                       videoDbg_, frameW, frameH, vw, vh, rc,
                       c1[0], c1[1], c1[2], mean, peak);
        }

        if (dumpFrame_ >= 0 && !dumped_ && videoDbg_ == dumpFrame_) {
            std::string path = ResolveAssetPath("frame.ppm");
            if (path.empty()) path = "/vol/external01/wiiu/apps/Klaxon-ActionMax/frame.ppm";
            FILE* f = fopen(path.c_str(), "wb");
            if (f) {
                fprintf(f, "P6\n%d %d\n255\n", frameW, frameH);
                const uint8_t* p = tape_.frame().rgba;
                for (int i = 0; i < frameW * frameH; i++) {
                    fputc(p[i * 4], f); fputc(p[i * 4 + 1], f); fputc(p[i * 4 + 2], f);
                }
                fclose(f);
                KLAXON_LOG("video: frame %d dumped to %s", videoDbg_, path.c_str());
            }
            dumped_ = true;
        }
        videoDbg_++;
    } else if (videoDbg_ < 6) {
        KLAXON_LOG("video[%d] no texture", videoDbg_++);
    }
}

// ---------------------------------------------------------------------------
// Main loop (ProcUI-aware; SDL drives ProcUI from SDL_PollEvent)
// ---------------------------------------------------------------------------

void App::run() {
    running_ = true;
    inForeground_ = true;
    exitRequested_ = false;
    exitWaitTime_ = 0.0f;
    Uint32 lastTicks = SDL_GetTicks();

    KLAXON_LOG("run: begin (state=%d)", (int)state_);

    while (running_) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
                case SDL_QUIT:
                    KLAXON_LOG("SDL_QUIT received");
                    running_ = false;
                    break;
                case SDL_APP_WILLENTERBACKGROUND:
                case SDL_APP_DIDENTERBACKGROUND:
                    inForeground_ = false;
                    tape_.pause();
                    break;
                case SDL_APP_WILLENTERFOREGROUND:
                case SDL_APP_DIDENTERFOREGROUND:
                    inForeground_ = true;
                    input_.resetHeld();
                    tape_.resume();
                    lastTicks = SDL_GetTicks();
                    break;
                case SDL_WINDOWEVENT:
                    if (ev.window.event == SDL_WINDOWEVENT_MINIMIZED ||
                        ev.window.event == SDL_WINDOWEVENT_HIDDEN) {
                        inForeground_ = false;
                        tape_.pause();
                    } else if (ev.window.event == SDL_WINDOWEVENT_RESTORED ||
                               ev.window.event == SDL_WINDOWEVENT_SHOWN) {
                        inForeground_ = true;
                        input_.resetHeld();
                        tape_.resume();
                        lastTicks = SDL_GetTicks();
                    }
                    break;
                default:
                    break;
            }
        }
        if (!running_) break;

        Uint32 now = SDL_GetTicks();
        float dt = (now - lastTicks) / 1000.0f;
        if (dt > 0.1f) dt = 0.1f;
        lastTicks = now;

        // If the user triggered Hold "-" to quit, we issued SYSLaunchMenu()
        // once and keep pumping SDL_PollEvent until ProcUI sends SDL_QUIT
        // (with a 3 s fallback for emulators like Cemu that don't deliver it).
        if (exitRequested_) {
            exitWaitTime_ += dt;
            if (exitWaitTime_ >= 3.0f) {
                KLAXON_LOG("exit: SYSLaunchMenu timeout (3 s) - exiting directly");
                running_ = false;
                break;
            }
            SDL_Delay(5);
            continue;
        }

        // While the OS owns the display we must not touch the renderer.
        if (!inForeground_) {
            SDL_Delay(1);
            continue;
        }

        pulse_ += dt;

        const bool trace = (frameCount_ < 4);

        if (trace) KLAXON_LOG("loop%u: input", frameCount_);
        input_.update(dt);
        if (trace) KLAXON_LOG("loop%u: input ok (aiming=%d trig=%d)",
                              frameCount_, (int)input_.state().aiming,
                              (int)input_.state().triggerPressed);
        if (input_.quitRequested()) {
            KLAXON_LOG("quit gesture (hold -) -> requesting Wii U Menu via SYSLaunchMenu");
            tape_.stop();
            exitRequested_ = true;
            exitWaitTime_ = 0.0f;
            SYSLaunchMenu();
            continue;
        }

        if (trace) KLAXON_LOG("loop%u: consume", frameCount_);
        consumeTapeFrames();
        if (!running_) break;

        if (trace) KLAXON_LOG("loop%u: update", frameCount_);
        update(dt);
        if (trace) KLAXON_LOG("loop%u: update ok state=%d", frameCount_, (int)state_);
        if (!running_) break;

        if (trace) KLAXON_LOG("loop%u: render state=%d", frameCount_, (int)state_);
        render();
        frameCount_++;
        if (trace) KLAXON_LOG("loop%u: render ok", frameCount_);
        if (frameCount_ % 300 == 0) {
            KLAXON_LOG("alive: frame %d state=%d underruns=%u vdrop=%u adrop=%u "
                       "audioPeriods=%u voices=%d",
                       frameCount_, (int)state_,
                       tape_.audioUnderruns(), tape_.framesDropped(),
                       tape_.audioDropped(),
                       tape_.audioPeriods(), tape_.activeVoices());
        }
    }

    KLAXON_LOG("run: exit");
    tape_.stop();
}

// ---------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------

void App::update(float dt) {
    stateTime_ += dt;
    if (inputLock_ > 0.0f) {
        inputLock_ -= dt;
        if (inputLock_ < 0.0f) inputLock_ = 0.0f;
    }

    // Cemu testing aid: step through the menus without a Wii Remote.
    if (autoplay_) {
        autoTimer_ += dt;
        if (autoTimer_ >= 2.0f) {
            autoTimer_ = 0.0f;
            autoTrigger_ = true;
        }
    }

    // Leave-the-tape gesture (tap "-"): back to the title from a playing tape.
    if (input_.backRequested() &&
        (state_ == AppState::INTRO || state_ == AppState::PLAYING ||
         state_ == AppState::GAME_OVER)) {
        KLAXON_LOG("back gesture: leaving tape");
        input_.clearBack();
        enterTitle();
        return;
    }

    // Title jingle chain: "Action Max" -> "A Steady Aim is Critical" (TITLE only).
    if (actionMaxPlaying_ && state_ == AppState::TITLE &&
        tape_.sfxFinished(actionMaxId_)) {
        if (sndSteadyAim_ >= 0) tape_.playSfx(sndSteadyAim_);
        actionMaxPlaying_ = false;
    }

    if (hitLightTimer_ > 0.0f) {
        hitLightTimer_ -= dt;
        if (hitLightTimer_ < 0.0f) hitLightTimer_ = 0.0f;
    }

    switch (state_) {
        case AppState::SPLASH:      updateSplash(dt); break;
        case AppState::TITLE:       updateTitle(dt); break;
        case AppState::GAME_SELECT: updateGameSelect(dt); break;
        case AppState::INTRO:       updateIntro(dt); break;
        case AppState::PLAYING:     updatePlaying(dt); break;
        case AppState::GAME_OVER:   updateGameOver(dt); break;
        case AppState::NO_MEDIA:    break;
    }

    autoTrigger_ = false;
}

void App::updateSplash(float) {
    if (stateTime_ > 1.6f) {
        enterTitle();
    }
}

void App::updateTitle(float) {
    if (triggerNow()) {
        actionMaxPlaying_ = false;   // don't chain steady-aim over INTRO
        state_ = AppState::GAME_SELECT;
        stateTime_ = 0.0f;
        inputLock_ = 0.30f;   // one press must not blow through the menus
        KLAXON_LOG("-> GAME_SELECT");
    }
}

void App::updateGameSelect(float) {
    const int n = (int)registry_.games().size();
    if (n <= 0) return;

    const InputManager::State& in = input_.state();

    // Aim-driven highlight mapped directly to the rendered card strip geometry,
    // with D-pad Left/Right as backup.
    if (in.aiming) {
        float sx = 0.0f, sy = 0.0f;
        aimScreenCoords(&sx, &sy);
        (void)sy;
        const int gap = (SCREEN_W - n * kCardW) / (n + 1);
        const float stride = (float)(kCardW + gap);
        int idx = (int)std::floor((sx - (float)gap * 0.5f) / stride);
        if (idx < 0) idx = 0;
        if (idx >= n) idx = n - 1;
        selectedGame_ = idx;
    } else {
        if (in.dpadLeft)  selectedGame_ = (selectedGame_ + n - 1) % n;
        if (in.dpadRight) selectedGame_ = (selectedGame_ + 1) % n;
    }

    if (triggerNow()) {
        const GameConfig& cfg = registry_.games()[selectedGame_];
        if (!cfg.ready) {
            KLAXON_LOG("selected game not ready: %s (%s)",
                       cfg.id.c_str(), cfg.statusNote.c_str());
            return;  // stay; the card is marked MEDIA MISSING on screen
        }
        KLAXON_LOG("-> INTRO (%s)", cfg.title.c_str());
        startSelectedGameIntro();
    }
}

void App::updateIntro(float) {
    if (tape_.openFailed()) {
        KLAXON_LOG("intro media failed to open");
        enterTitle();
        return;
    }
    if (tape_.phaseEnded()) {
        const GameConfig& cfg = registry_.games()[activeGame_];
        hasVideoFrame_ = false;
        tape_.startGame(cfg.mediaPath, cfg.lengthGame);
        state_ = AppState::PLAYING;
        stateTime_ = 0.0f;
        KLAXON_LOG("-> PLAYING");
    }
}

void App::updatePlaying(float dt) {
    (void)dt;
    if (tape_.openFailed()) {
        KLAXON_LOG("game tape failed to open - returning to TITLE");
        enterTitle();
        return;
    }

    const InputManager::State& in = input_.state();

    // Trace every score change.
    const int sc = detector_.score();
    if (sc != lastScoreLogged_) {
        KLAXON_LOG("score: %d -> %d (good=%d bad=%d)", lastScoreLogged_, sc,
                   detector_.shotsGood(), detector_.shotsBad());
        lastScoreLogged_ = sc;
    }

    if (triggerNow()) {
        playChunk(sndGunshot_);
        int tox = 0, toy = 0;
        aimToOverlay(&tox, &toy);
        int tr = 0, tg = 0, tb = 0;
        if (tox >= 0 && toy >= 0) {
            TapePlayer::pixelProbe(&tape_, tox, toy, &tr, &tg, &tb);
        }
        KLAXON_LOG("shot: trigger aim=(%d,%d) screen=(%.2f,%.2f) aiming=%d "
                   "rgb=%d,%d,%d",
                   tox, toy, in.aimX, in.aimY, (int)in.aiming, tr, tg, tb);
        detector_.pullTrigger();
    }

    if (tape_.phaseEnded()) {
        finishGame();
    }
}

void App::updateGameOver(float) {
    // Deferred, isolated menu-tape open (see finishGame).
    if (menuTapePending_ && stateTime_ > 0.25f) {
        menuTapePending_ = false;
        KLAXON_LOG("game over: opening menu tape now");
        tape_.startMenuLoop(registry_.menuMediaPath);
    }

    if (stateTime_ > GAME_OVER_SECONDS || triggerNow()) {
        enterTitle();
    }
}

bool App::triggerNow() const {
    return inputLock_ <= 0.0f &&
           (input_.state().triggerPressed || autoTrigger_);
}

void App::playChunk(int id) {
    tape_.playSfx(id);
}

// ---------------------------------------------------------------------------
// Render helpers
// ---------------------------------------------------------------------------

void App::videoRect(SDL_Rect* out) const {
    if (videoDar43_) {
        // 720x480 NTSC DAR 4:3 -> 960x720 pillarboxed.
        out->x = (SCREEN_W - 960) / 2;
        out->y = 0;
        out->w = 960;
        out->h = 720;
    } else {
        out->x = 0;
        out->y = 0;
        out->w = SCREEN_W;
        out->h = SCREEN_H;
    }
}

void App::drawVideo(const SDL_Rect& vr) {
    if (!hasVideoFrame_ || !texVideo_) return;
    if (tileCount_ <= 1 || !texVideo2_ || texVideoW_ <= 0) {
        SDL_RenderCopy(renderer_, texVideo_, nullptr, &vr);
        return;
    }
    const int dstW0 = vr.w * tileW_ / texVideoW_;
    SDL_Rect a = { vr.x, vr.y, dstW0, vr.h };
    SDL_Rect b = { vr.x + dstW0, vr.y, vr.w - dstW0, vr.h };
    SDL_RenderCopy(renderer_, texVideo_, nullptr, &a);
    SDL_RenderCopy(renderer_, texVideo2_, nullptr, &b);
}

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------

void App::renderSplash() {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);

    float fade = stateTime_ < 0.5f ? stateTime_ / 0.5f
                : (stateTime_ > 1.1f ? (1.6f - stateTime_) / 0.5f : 1.0f);
    if (fade < 0.0f) fade = 0.0f;
    if (fade > 1.0f) fade = 1.0f;
    const Uint8 alpha = (Uint8)(255.0f * fade);

    int subY = SCREEN_H / 2 + 60;
    SDL_Texture* logo = hud_.texLogo();
    if (useLogo_ && logo) {
        const int logoW = 620;
        const int logoH = 675 * logoW / 1822;   // asset ratio 1822x675 (~230 px)
        const int logoTop = (SCREEN_H - logoH) / 2 - 28;
        SDL_SetTextureAlphaMod(logo, alpha);
        int drawnH = hud_.drawLogo(SCREEN_W / 2, logoTop, logoW);
        SDL_SetTextureAlphaMod(logo, 255);
        subY = logoTop + (drawnH > 0 ? drawnH : logoH) + 24;
    } else {
        int w = 0, h = 0;
        SDL_Color accent = { 92, 160, 255, 255 };
        SDL_Texture* mark = hud_.textTexture("wordmark", "KLAXON",
                                             hud_.fontDisplay(96), accent, &w, &h);
        if (mark) {
            const int markTop = (SCREEN_H - h) / 2 - 30;
            SDL_SetTextureAlphaMod(mark, alpha);
            SDL_Rect dst = { (SCREEN_W - w) / 2, markTop, w, h };
            SDL_RenderCopy(renderer_, mark, nullptr, &dst);
            SDL_SetTextureAlphaMod(mark, 255);
            subY = markTop + h + 20;
        }
    }

    int sw = 0, sh = 0;
    SDL_Color dim = { 150, 165, 195, 255 };
    SDL_Texture* sub = hud_.textTexture("splashsub", "AN ACTION MAX EXPERIENCE",
                                        hud_.fontBody(16), dim, &sw, &sh);
    if (sub) {
        SDL_SetTextureAlphaMod(sub, alpha);
        SDL_Rect dst = { (SCREEN_W - sw) / 2, subY, sw, sh };
        SDL_RenderCopy(renderer_, sub, nullptr, &dst);
        SDL_SetTextureAlphaMod(sub, 255);
    }
}

void App::renderTitle() {
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);

    // Opaque vertical backdrop bands.
    if (titleLevel_ >= 1) {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_NONE);
        const int shades[4] = { 10, 12, 14, 16 };
        for (int i = 0; i < 4; i++) {
            SDL_Rect band = { 0, i * 180, SCREEN_W, 180 };
            SDL_SetRenderDrawColor(renderer_, (Uint8)shades[i],
                                   (Uint8)(shades[i] + 2),
                                   (Uint8)(shades[i] + 7), 255);
            SDL_RenderFillRect(renderer_, &band);
        }
        // Restore alpha blending for all subsequent semi-transparent UI draws.
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    }

    // Wordmark + subtitle + accent rule.
    if (titleLevel_ >= 2) {
        const int logoW = 560;
        const int logoTop = 44;
        const bool drewLogo = (useLogo_ && hud_.texLogo() != nullptr);
        int subY = 180;
        int ruleY = 252;
        if (drewLogo) {
            int drawnH = hud_.drawLogo(SCREEN_W / 2, logoTop, logoW);
            int logoH = drawnH > 0 ? drawnH : (675 * logoW / 1822);
            ruleY = logoTop + logoH + 2;
            subY  = ruleY + 10;
        } else {
            int w = 0, h = 0;
            SDL_Color accent = { 92, 160, 255, 255 };
            SDL_Texture* mark = hud_.textTexture("wordmark", "KLAXON",
                                                 hud_.fontDisplay(96), accent, &w, &h);
            if (mark) {
                SDL_Rect dst = { (SCREEN_W - w) / 2, 60, w, h };
                SDL_RenderCopy(renderer_, mark, nullptr, &dst);
                ruleY = 60 + h + 10;
                subY  = ruleY + 12;
            }
        }

        SDL_SetRenderDrawColor(renderer_, 92, 160, 255, 110);
        SDL_Rect rule = { SCREEN_W / 2 - 300, ruleY, 600, 2 };
        SDL_RenderFillRect(renderer_, &rule);

        int sw = 0, sh = 0;
        SDL_Color paleBlue = { 176, 205, 245, 255 };
        SDL_Texture* sub = hud_.textTexture("titlesub", "A C T I O N   M A X",
                                            hud_.fontBody(20), paleBlue, &sw, &sh);
        if (sub) {
            SDL_Rect dst = { (SCREEN_W - sw) / 2, subY, sw, sh };
            SDL_RenderCopy(renderer_, sub, nullptr, &dst);
        }
    }

    // LAST GAME panel (top-left), composed from pre-warmed labels + glyphs.
    if (titleLevel_ >= 3) {
        SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
        SDL_Rect panel = { 36, 300, 320, 170 };
        SDL_SetRenderDrawColor(renderer_, 10, 12, 20, 216);
        SDL_RenderFillRect(renderer_, &panel);
        SDL_SetRenderDrawColor(renderer_, 92, 160, 255, 255);
        SDL_RenderDrawRect(renderer_, &panel);

        int lw = 0, lh = 0;
        SDL_Color accent = { 92, 160, 255, 255 };
        SDL_Texture* t = hud_.textTexture("lastgametitle", "LAST GAME",
                                          hud_.fontBody(20), accent, &lw, &lh);
        if (t) {
            SDL_Rect dst = { panel.x + 16, panel.y + 12, lw, lh };
            SDL_RenderCopy(renderer_, t, nullptr, &dst);
        }

        SDL_Color paleBlue = { 176, 205, 245, 255 };
        char vals[4][48];
        snprintf(vals[0], sizeof(vals[0]), "%d", lastShots_);
        snprintf(vals[1], sizeof(vals[1]), "%d", lastGood_);
        snprintf(vals[2], sizeof(vals[2]), "%d", lastBad_);
        int shotScore = lastGood_ - lastBad_;
        int pct = (lastShots_ > 0) ? (100 * shotScore) / lastShots_ : 0;
        snprintf(vals[3], sizeof(vals[3]), "%d (%d%%)", shotScore, pct);

        static const char* kLabels[4] = {
            "Shots Fired: ", "Good Hits:   ", "Bad Hits:    ", "Game Score:  "
        };
        static const char* kLabelIds[4] = { "lglbl0", "lglbl1", "lglbl2", "lglbl3" };

        for (int i = 0; i < 4; i++) {
            hud_.drawStatRow(panel.x + 16, panel.y + 48 + i * 26, false,
                             kLabelIds[i], kLabels[i], vals[i], 16, paleBlue);
        }
    }

    // Pull trigger prompt (pulsing).
    if (titleLevel_ >= 4) {
        int pw = 0, ph = 0;
        SDL_Color accent = { 92, 160, 255, 255 };
        SDL_Texture* t = hud_.textTexture("pullstart", "PULL TRIGGER TO START",
                                          hud_.fontBody(20), accent, &pw, &ph);
        hud_.drawPulsingCentred(t, pw, ph, SCREEN_H - 130, pulse_);
    }

    // Credits: one short line, bottom-left, clear of the centred toast.
    if (titleLevel_ >= 5) {
        int cw = 0, ch = 0;
        SDL_Color dim = { 150, 165, 195, 255 };
        SDL_Texture* t1 = hud_.textTexture("credit1", "ScottD / Singe / DAPHNE",
                                           hud_.fontBody(16), dim, &cw, &ch);
        if (t1) {
            SDL_Rect dst = { 36, SCREEN_H - 30, cw, ch };
            SDL_RenderCopy(renderer_, t1, nullptr, &dst);
        }
    }

    if (titleLevel_ >= 6) hud_.drawToast("toast_quit", "Hold - (Wiimote) to quit");
}

void App::renderGameSelect() {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);

    int w = 0, h = 0;
    SDL_Color accent = { 92, 160, 255, 255 };
    SDL_Texture* head = hud_.textTexture("selecthead", "SELECT GAME",
                                         hud_.fontDisplay(48), accent, &w, &h);
    if (head) {
        SDL_Rect dst = { (SCREEN_W - w) / 2, 42, w, h };
        SDL_RenderCopy(renderer_, head, nullptr, &dst);
    }

    const int n = (int)registry_.games().size();
    const int gap = (SCREEN_W - n * kCardW) / (n + 1);
    const int y = (SCREEN_H - kCardH) / 2 + 10;

    for (int i = 0; i < n; i++) {
        const GameConfig& cfg = registry_.games()[i];
        int x = gap + i * (kCardW + gap);
        bool sel = (i == selectedGame_);
        int yy = y - (sel ? 8 : 0);

        // Card panel.
        SDL_Rect card = { x, yy, kCardW, kCardH };
        SDL_SetRenderDrawColor(renderer_, 10, 12, 20, 230);
        SDL_RenderFillRect(renderer_, &card);

        SDL_Color border = sel ? SDL_Color{ 92, 160, 255, 255 }
                               : SDL_Color{ 60, 64, 76, 255 };
        SDL_SetRenderDrawColor(renderer_, border.r, border.g, border.b, 255);
        SDL_RenderDrawRect(renderer_, &card);
        if (sel) {  // double border for glow
            SDL_Rect outer = { x - 3, yy - 3, kCardW + 6, kCardH + 6 };
            SDL_RenderDrawRect(renderer_, &outer);
        }

        // Box art (preloaded at boot), fitted cleanly inside the card area.
        if (i < 5 && texArt_[i]) {
            int aw = 0, ah = 0;
            SDL_QueryTexture(texArt_[i], nullptr, nullptr, &aw, &ah);
            const int boxX = x + 6, boxY = yy + 6;
            const int boxW = kCardW - 12, boxH = kCardH - 54;
            SDL_Rect artRect = { boxX, boxY, boxW, boxH };
            if (aw > 0 && ah > 0) {
                float sx = (float)boxW / (float)aw;
                float sy = (float)boxH / (float)ah;
                float sc = sx < sy ? sx : sy;
                int dw = (int)(aw * sc);
                int dh = (int)(ah * sc);
                artRect = { boxX + (boxW - dw) / 2, boxY + (boxH - dh) / 2, dw, dh };
            }
            SDL_RenderCopy(renderer_, texArt_[i], nullptr, &artRect);
        }

        // Title + readiness (clamped to card width so long names never overflow).
        int lw = 0, lh = 0;
        SDL_Color tc = cfg.ready ? SDL_Color{ 235, 235, 240, 255 }
                                 : SDL_Color{ 130, 60, 60, 255 };
        std::string id = "cardtitle" + std::to_string(i);
        SDL_Texture* t = hud_.textTexture(id, cfg.title.c_str(),
                                          hud_.fontBody(16), tc, &lw, &lh);
        if (t) {
            int dw = lw, dh = lh;
            const int maxW = kCardW - 12;
            if (dw > maxW && dw > 0) {
                dh = dh * maxW / dw;
                dw = maxW;
            }
            SDL_Rect dst = { x + (kCardW - dw) / 2, yy + kCardH - 42, dw, dh };
            SDL_RenderCopy(renderer_, t, nullptr, &dst);
        }
        if (!cfg.ready) {
            SDL_Texture* miss = hud_.textTexture("missing", "MEDIA MISSING",
                                                 hud_.fontBody(16),
                                                 SDL_Color{ 255, 80, 80, 255 },
                                                 &lw, &lh);
            if (miss) {
                SDL_Rect dst = { x + (kCardW - lw) / 2, yy + kCardH - 22, lw, lh };
                SDL_RenderCopy(renderer_, miss, nullptr, &dst);
            }
        }
    }

    hud_.drawToast("toast_select", "AIM at a game - PULL B to play");

    // Draw crosshair on GAME_SELECT so the player can see where they're aiming.
    if (input_.state().aiming) {
        float sx = 0.0f, sy = 0.0f;
        aimScreenCoords(&sx, &sy);
        hud_.drawCrosshair((int)sx, (int)sy);
    }
}

void App::renderVideoScreen(bool hud) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);

    SDL_Rect vr;
    videoRect(&vr);
    drawVideo(vr);

    if (!hud) return;

    const bool playing = (state_ == AppState::PLAYING);

    // Left pillar bar: hit light (top) + LED score (bottom left).
    hud_.drawHitLight(90, 40, hitLightTimer_ > 0.0f);
    if (playing) {
        hud_.drawScore(84, SCREEN_H - 120, detector_.score());
    }

    // Crosshair (with aimFlipY_ applied identically to hit detection).
    if (input_.state().aiming) {
        float sx = 0.0f, sy = 0.0f;
        aimScreenCoords(&sx, &sy);
        hud_.drawCrosshair((int)sx, (int)sy);
    }

    if (state_ == AppState::INTRO) {
        int w = 0, h = 0;
        SDL_Texture* t = hud_.textTexture("getready", "GET READY!",
                                          hud_.fontDisplay(48),
                                          SDL_Color{ 92, 160, 255, 255 },
                                          &w, &h);
        hud_.drawPulsingCentred(t, w, h, SCREEN_H - 150, pulse_);
    }
}

void App::renderGameOver() {
    renderVideoScreen(false);

    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 170);
    SDL_Rect full = { 0, 0, SCREEN_W, SCREEN_H };
    SDL_RenderFillRect(renderer_, &full);

    int w = 0, h = 0;
    SDL_Texture* go = hud_.textTexture("gameover", "GAME OVER",
                                       hud_.fontDisplay(96),
                                       SDL_Color{ 255, 42, 42, 255 }, &w, &h);
    if (go) {
        SDL_Rect dst = { (SCREEN_W - w) / 2, 120, w, h };
        SDL_RenderCopy(renderer_, go, nullptr, &dst);
    }

    SDL_Color white = { 235, 235, 240, 255 };
    int y = 260;

    if (activeGame_ >= 0 && activeGame_ < (int)registry_.games().size()) {
        int lw = 0, lh = 0;
        const GameConfig& cfg = registry_.games()[activeGame_];
        std::string tid = "gotitle" + std::to_string(activeGame_);
        SDL_Texture* t = hud_.textTexture(tid, cfg.title.c_str(),
                                          hud_.fontBody(20), white, &lw, &lh);
        if (t) {
            SDL_Rect dst = { (SCREEN_W - lw) / 2, y, lw, lh };
            SDL_RenderCopy(renderer_, t, nullptr, &dst);
        }
    }
    y += 42;

    char vals[4][48];
    snprintf(vals[0], sizeof(vals[0]), "%d", lastShots_);
    snprintf(vals[1], sizeof(vals[1]), "%d", lastGood_);
    snprintf(vals[2], sizeof(vals[2]), "%d", lastBad_);
    int shotScore = lastGood_ - lastBad_;
    int pct = (lastShots_ > 0) ? (100 * shotScore) / lastShots_ : 0;
    snprintf(vals[3], sizeof(vals[3]), "%d  (%d%%)", shotScore, pct);

    static const char* kLabels[4] = {
        "Shots Fired: ", "Good Hits:   ", "Bad Hits:    ", "Game Score:  "
    };
    static const char* kLabelIds[4] = { "golbl0", "golbl1", "golbl2", "golbl3" };

    for (int i = 0; i < 4; i++) {
        hud_.drawStatRow(SCREEN_W / 2, y, true,
                         kLabelIds[i], kLabels[i], vals[i], 20, white);
        y += 36;
    }

    int pw = 0, ph = 0;
    SDL_Texture* t = hud_.textTexture("gocont", "PULL B TO CONTINUE",
                                      hud_.fontBody(20),
                                      SDL_Color{ 92, 160, 255, 255 }, &pw, &ph);
    hud_.drawPulsingCentred(t, pw, ph, SCREEN_H - 110, pulse_);
}

void App::renderNoMedia() {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, 8, 10, 16, 255);
    SDL_RenderClear(renderer_);

    int w = 0, h = 0;
    SDL_Texture* head = hud_.textTexture("nomedia", "NO READY GAMES",
                                         hud_.fontDisplay(48),
                                         SDL_Color{ 255, 80, 80, 255 }, &w, &h);
    if (head) {
        SDL_Rect dst = { (SCREEN_W - w) / 2, 140, w, h };
        SDL_RenderCopy(renderer_, head, nullptr, &dst);
    }

    int y = 260;
    int lw = 0, lh = 0;
    SDL_Color gray = { 170, 175, 185, 255 };
    SDL_Texture* t = hud_.textTexture(
        "noline1",
        "Copy the tape media to <SD>:/wiiu/apps/Klaxon-ActionMax/data/media/",
        hud_.fontBody(16), gray, &lw, &lh);
    if (t) {
        SDL_Rect dst = { (SCREEN_W - lw) / 2, y, lw, lh };
        SDL_RenderCopy(renderer_, t, nullptr, &dst);
    }
    t = hud_.textTexture(
        "noline2",
        "Get the tapes from archive.org and run tools/prepare_media.ps1 (see README).",
        hud_.fontBody(16), gray, &lw, &lh);
    if (t) {
        SDL_Rect dst = { (SCREEN_W - lw) / 2, y + 30, lw, lh };
        SDL_RenderCopy(renderer_, t, nullptr, &dst);
    }

    // Per-game status (using pre-warmed cache keys).
    y += 90;
    for (size_t i = 0; i < registry_.games().size() && i < 5; i++) {
        const GameConfig& g = registry_.games()[i];
        std::string line = g.id + ": " + g.statusNote;
        SDL_Texture* lt = hud_.textTexture("nogame" + std::to_string(i),
                                           line.c_str(), hud_.fontBody(16),
                                           gray, &lw, &lh);
        if (lt) {
            SDL_Rect dst = { 200, y, lw, lh };
            SDL_RenderCopy(renderer_, lt, nullptr, &dst);
        }
        y += 26;
    }
    if (!registry_.commonReady) {
        std::string cline = "common: " + registry_.commonStatusNote;
        SDL_Texture* ct = hud_.textTexture("nocommon", cline.c_str(),
                                           hud_.fontBody(16),
                                           SDL_Color{ 255, 80, 80, 255 },
                                           &lw, &lh);
        if (ct) {
            SDL_Rect dst = { 200, y + 8, lw, lh };
            SDL_RenderCopy(renderer_, ct, nullptr, &dst);
        }
    }

    hud_.drawToast("toast_quit", "Hold - (Wiimote) to quit");
}

void App::render() {
    switch (state_) {
        case AppState::SPLASH:      renderSplash(); break;
        case AppState::TITLE:       renderTitle(); break;
        case AppState::GAME_SELECT: renderGameSelect(); break;
        case AppState::INTRO:       renderVideoScreen(true); break;
        case AppState::PLAYING:     renderVideoScreen(true); break;
        case AppState::GAME_OVER:   renderGameOver(); break;
        case AppState::NO_MEDIA:    renderNoMedia(); break;
    }
    SDL_RenderPresent(renderer_);
}
