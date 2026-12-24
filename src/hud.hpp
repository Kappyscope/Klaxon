// hud.hpp — the redesigned in-game overlay: LED score counter (bottom-left),
// hit light, crosshair, pre-warmed text cache, and dynamic numeric rows.
//
// Design language (Klaxon UI redesign):
//   * dark charcoal panels with 1px Klaxon-blue borders
//   * DSEG7 red LED digits for the score
//   * Chakra Petch for labels/body, Orbitron for headings
//   * HUD lives in the pillarbox bars around the 4:3 picture
#pragma once

#include <SDL.h>
#include <SDL_ttf.h>
#include <string>

class Hud {
public:
    bool init(SDL_Renderer* renderer);
    void shutdown();

    // Fonts
    TTF_Font* fontDisplay(int px);   // Orbitron
    TTF_Font* fontBody(int px);      // Chakra Petch
    TTF_Font* fontDigits();          // DSEG7 seven-segment

    // Pre-warms every glyph needed for dynamic score / stat numbers before
    // the audio device opens (zero texture creation during gameplay).
    void warmDynamicGlyphs();

    // Cached-text helper: renders text once and reuses the texture as long as
    // cacheId, text, font, and color match.  Rebuilds if any of those change.
    SDL_Texture* textTexture(const std::string& cacheId, const char* text,
                             TTF_Font* font, SDL_Color color,
                             int* outW, int* outH);

    // ---- widgets ----
    // Score counter: black box, blue border, DSEG7 red digits.
    // (x, y) is the box centre.
    void drawScore(int x, int y, int score);

    // Hit light sprite (Singe assets), drawn top-centre of (x, y).
    void drawHitLight(int x, int y, bool on);

    // Crosshair at screen coordinates.
    void drawCrosshair(int cx, int cy);

    // One-line toast at the bottom of the screen (pre-warmed per cacheId).
    void drawToast(const char* cacheId, const char* text);

    // Draws "<label><value>" using a pre-warmed label texture + pre-warmed
    // numeric glyphs (zero runtime texture creation).
    //   bodyPx: 16 (TITLE LAST GAME, pale blue) or 20 (GAME OVER, white).
    //   centered: true centers the whole row on x; false left-aligns at x.
    void drawStatRow(int x, int y, bool centered,
                     const char* labelCacheId, const char* labelText,
                     const char* valueText, int bodyPx, SDL_Color color);

    // Big centred pulsing text ("PULL TRIGGER TO START", "GET READY!").
    void drawPulsingCentred(SDL_Texture* tex, int w, int h, int cy, float t);

    SDL_Texture* texCrosshair() const { return texCrosshair_; }
    SDL_Texture* texLightOn()   const { return texLightOn_; }
    SDL_Texture* texLightOff()  const { return texLightOff_; }
    SDL_Texture* texLogo()      const { return texLogo_; }

    // Draws the KLAXON wordmark scaled to `width`, centred on (cx, top).
    // Returns the rendered height in pixels (0 if logo texture is absent).
    int drawLogo(int cx, int top, int width);

private:
    SDL_Texture* loadTex(const char* rel);
    SDL_Texture* glyphTexture(char ch, int bodyPx, SDL_Color color,
                              int* outW, int* outH);

    SDL_Renderer* renderer_ = nullptr;
    TTF_Font* fDisplay48_ = nullptr;
    TTF_Font* fDisplay64_ = nullptr;
    TTF_Font* fDisplay96_ = nullptr;
    TTF_Font* fBody16_ = nullptr;
    TTF_Font* fBody20_ = nullptr;
    TTF_Font* fDseg40_ = nullptr;

    SDL_Texture* texCrosshair_ = nullptr;
    SDL_Texture* texLightOn_   = nullptr;
    SDL_Texture* texLightOff_  = nullptr;
    SDL_Texture* texLogo_      = nullptr;

    // Fixed-size text cache: large enough to hold every static screen label +
    // all pre-warmed DSEG7 and body numeric glyphs without overflowing.
    static const int kMaxCache = 128;
    struct CachedText {
        std::string  id;
        std::string  text;
        TTF_Font*    font = nullptr;
        SDL_Color    color{ 0, 0, 0, 0 };
        SDL_Texture* tex = nullptr;
        int w = 0, h = 0;
    };
    CachedText cache_[kMaxCache];
    int cacheCount_ = 0;
};
