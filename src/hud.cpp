#include "hud.hpp"

#include "common.hpp"
#include "res_loader.hpp"

#include <SDL_image.h>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------------------
// Palette (Klaxon redesign)
// ---------------------------------------------------------------------------
namespace palette {
static const SDL_Color blueBright = {  92, 160, 255, 255 };
static const SDL_Color bluePale   = { 176, 205, 245, 255 };
static const SDL_Color accent     = {  92, 160, 255, 255 };
static const SDL_Color ledRed     = { 255,  42,  42, 255 };
static const SDL_Color panel      = {  10,  12,  20, 216 };
static const SDL_Color white      = { 235, 235, 240, 255 };
}  // namespace

static const char* kDynamicGlyphChars = "0123456789-()% ";

static bool SameColor(SDL_Color a, SDL_Color b) {
    return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

// ---------------------------------------------------------------------------
// Init / shutdown
// ---------------------------------------------------------------------------

SDL_Texture* Hud::loadTex(const char* rel) {
    std::string path = ResolveAssetPath(rel);
    if (path.empty()) return nullptr;
    return ResLoadTexture(renderer_, path);
}

bool Hud::init(SDL_Renderer* renderer) {
    renderer_ = renderer;
    KLAXON_LOG("hud init: begin");

    auto openFont = [&](const char* rel, int px) -> TTF_Font* {
        std::string path = ResolveAssetPath(rel);
        KLAXON_LOG("hud: font %s (path=%s)", rel,
                   path.empty() ? "MISSING" : path.c_str());
        if (path.empty()) return nullptr;
        return ResOpenFont(path, px);
    };

    fDisplay48_ = openFont("assets/fonts/ui_display.ttf", 48);
    fDisplay64_ = openFont("assets/fonts/ui_display.ttf", 64);
    fDisplay96_ = openFont("assets/fonts/ui_display.ttf", 96);
    fBody16_    = openFont("assets/fonts/ui_body.ttf", 16);
    fBody20_    = openFont("assets/fonts/ui_body.ttf", 20);
    fDseg40_    = openFont("assets/fonts/dseg7.ttf", 40);

    // Graceful fallback to the original Singe fonts if the redesign fonts
    // are missing for any reason.
    if (!fDisplay48_) fDisplay48_ = openFont("assets/fonts/font_bluestone.ttf", 40);
    if (!fDisplay64_) fDisplay64_ = openFont("assets/fonts/font_bluestone.ttf", 56);
    if (!fDisplay96_) fDisplay96_ = openFont("assets/fonts/font_bluestone.ttf", 80);
    if (!fBody16_)    fBody16_    = openFont("assets/fonts/font_chemrea.ttf", 16);
    if (!fBody20_)    fBody20_    = openFont("assets/fonts/font_chemrea.ttf", 20);
    if (!fDseg40_)    fDseg40_    = openFont("assets/fonts/font_led_real.ttf", 36);

    auto loadSprite = [&](const char* rel) -> SDL_Texture* {
        std::string path = ResolveAssetPath(rel);
        if (path.empty()) {
            KLAXON_LOG("hud: tex %s MISSING", rel);
            return nullptr;
        }
        return ResLoadTexture(renderer_, path);
    };

    texCrosshair_ = loadSprite("assets/sprites/sprite_crosshair.png");
    texLightOn_   = loadSprite("assets/sprites/sprite_lighton.png");
    texLightOff_  = loadSprite("assets/sprites/sprite_lightoff.png");
    texLogo_      = loadSprite("assets/branding/klaxon_logo.png");

    KLAXON_LOG("hud: fonts %s | crosshair=%d lightOn=%d logo=%d",
               fDisplay48_ && fBody20_ && fDseg40_ ? "OK" : "PARTIAL",
               texCrosshair_ != nullptr, texLightOn_ != nullptr,
               texLogo_ != nullptr);
    return true;
}

void Hud::shutdown() {
    for (int i = 0; i < cacheCount_; i++) {
        if (cache_[i].tex) SDL_DestroyTexture(cache_[i].tex);
        cache_[i].tex = nullptr;
        cache_[i].id.clear();
        cache_[i].text.clear();
        cache_[i].font = nullptr;
    }
    cacheCount_ = 0;
    if (texCrosshair_) { SDL_DestroyTexture(texCrosshair_); texCrosshair_ = nullptr; }
    if (texLightOn_)   { SDL_DestroyTexture(texLightOn_);   texLightOn_ = nullptr; }
    if (texLightOff_)  { SDL_DestroyTexture(texLightOff_);  texLightOff_ = nullptr; }
    if (texLogo_)      { SDL_DestroyTexture(texLogo_);      texLogo_ = nullptr; }
    if (fDisplay48_)   { TTF_CloseFont(fDisplay48_); fDisplay48_ = nullptr; }
    if (fDisplay64_)   { TTF_CloseFont(fDisplay64_); fDisplay64_ = nullptr; }
    if (fDisplay96_)   { TTF_CloseFont(fDisplay96_); fDisplay96_ = nullptr; }
    if (fBody16_)      { TTF_CloseFont(fBody16_); fBody16_ = nullptr; }
    if (fBody20_)      { TTF_CloseFont(fBody20_); fBody20_ = nullptr; }
    if (fDseg40_)      { TTF_CloseFont(fDseg40_); fDseg40_ = nullptr; }
    renderer_ = nullptr;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

TTF_Font* Hud::fontDisplay(int px) {
    if (px >= 88) return fDisplay96_ ? fDisplay96_ : (fDisplay64_ ? fDisplay64_ : fDisplay48_);
    return (px >= 56 && fDisplay64_) ? fDisplay64_ : fDisplay48_;
}

TTF_Font* Hud::fontBody(int px) {
    return (px >= 20 && fBody20_) ? fBody20_ : (fBody16_ ? fBody16_ : fBody20_);
}

TTF_Font* Hud::fontDigits() { return fDseg40_; }

void Hud::warmDynamicGlyphs() {
    int w = 0, h = 0;

    // Score box label + DSEG7 red LED digits and sign.
    textTexture("scorelabel", "SCORE", fontBody(16), palette::accent, &w, &h);
    for (int d = 0; d < 10; d++) {
        char key[16];
        snprintf(key, sizeof(key), "digit%d", d);
        char txt[2] = { (char)('0' + d), 0 };
        textTexture(key, txt, fontDigits(), palette::ledRed, &w, &h);
    }
    textTexture("digitsign", "-", fontDigits(), palette::ledRed, &w, &h);

    // Body glyphs for dynamic stat rows (16px pale blue for TITLE LAST GAME,
    // 20px white for GAME OVER) so stats update with zero mid-run allocations.
    for (const char* p = kDynamicGlyphChars; *p; p++) {
        glyphTexture(*p, 16, palette::bluePale, &w, &h);
        glyphTexture(*p, 20, palette::white, &w, &h);
    }
}

SDL_Texture* Hud::glyphTexture(char ch, int bodyPx, SDL_Color color,
                               int* outW, int* outH) {
    char key[24];
    snprintf(key, sizeof(key), "g%d_%02x", bodyPx >= 20 ? 20 : 16,
             (unsigned char)ch);
    char txt[2] = { ch, 0 };
    return textTexture(key, txt, fontBody(bodyPx), color, outW, outH);
}

SDL_Texture* Hud::textTexture(const std::string& cacheId, const char* text,
                              TTF_Font* font, SDL_Color color,
                              int* outW, int* outH) {
    if (outW) *outW = 0;
    if (outH) *outH = 0;
    if (!renderer_ || !font || !text || !*text) return nullptr;

    // Reuse ONLY when id, text, font, AND color all match.
    int slot = -1;
    for (int i = 0; i < cacheCount_; i++) {
        if (cache_[i].id == cacheId) {
            slot = i;
            if (cache_[i].tex &&
                cache_[i].text == text &&
                cache_[i].font == font &&
                SameColor(cache_[i].color, color)) {
                if (outW) *outW = cache_[i].w;
                if (outH) *outH = cache_[i].h;
                return cache_[i].tex;
            }
            break;
        }
    }

    SDL_Surface* surf = TTF_RenderText_Blended(font, text, color);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer_, surf);
    int w = surf->w, h = surf->h;
    SDL_FreeSurface(surf);
    if (!tex) return nullptr;

    if (slot < 0) {
        if (cacheCount_ < kMaxCache) {
            slot = cacheCount_++;
        } else {
            KLAXON_LOG("hud: text cache full (%d/%d), dropping '%s'",
                       cacheCount_, kMaxCache, cacheId.c_str());
            SDL_DestroyTexture(tex);
            return nullptr;
        }
    }

    if (cache_[slot].tex) SDL_DestroyTexture(cache_[slot].tex);
    cache_[slot].id    = cacheId;
    cache_[slot].text  = text;
    cache_[slot].font  = font;
    cache_[slot].color = color;
    cache_[slot].tex   = tex;
    cache_[slot].w     = w;
    cache_[slot].h     = h;

    if (outW) *outW = w;
    if (outH) *outH = h;
    return tex;
}

// ---------------------------------------------------------------------------
// Widgets
// ---------------------------------------------------------------------------

void Hud::drawScore(int x, int y, int score) {
    // Panel
    const int boxW = 168, boxH = 92;
    SDL_Rect box = { x - boxW / 2, y - boxH / 2, boxW, boxH };
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, palette::panel.r, palette::panel.g,
                           palette::panel.b, palette::panel.a);
    SDL_RenderFillRect(renderer_, &box);
    SDL_SetRenderDrawColor(renderer_, palette::accent.r, palette::accent.g,
                           palette::accent.b, 255);
    SDL_RenderDrawRect(renderer_, &box);

    // Label
    int lw = 0, lh = 0;
    SDL_Texture* label = textTexture("scorelabel", "SCORE", fontBody(16),
                                     palette::accent, &lw, &lh);
    if (label) {
        SDL_Rect lr = { x - lw / 2, box.y + 8, lw, lh };
        SDL_RenderCopy(renderer_, label, nullptr, &lr);
    }

    // Digits (DSEG7): composed strictly from pre-warmed digit textures.
    // Supports full signed range [-9999, 9999] without % 100 wraparound.
    if (score >  9999) score =  9999;
    if (score < -9999) score = -9999;
    const int absVal = score < 0 ? -score : score;

    char buf[12];
    if (absVal < 100) {
        snprintf(buf, sizeof(buf), "%s%02d", score < 0 ? "-" : "", absVal);
    } else {
        snprintf(buf, sizeof(buf), "%s%d", score < 0 ? "-" : "", absVal);
    }

    const int kFallbackW = 30;
    const int kFallbackH = 44;
    int widths[6] = {};
    int heights[6] = {};
    SDL_Texture* glyphs[6] = {};
    int n = 0;
    for (const char* c = buf; *c && n < 6; c++, n++) {
        int gw = 0, gh = 0;
        std::string id = (*c == '-') ? std::string("digitsign")
                                     : (std::string("digit") + *c);
        char txt[2] = { *c, 0 };
        glyphs[n]  = textTexture(id, txt, fontDigits(), palette::ledRed, &gw, &gh);
        widths[n]  = (gw > 0) ? gw : kFallbackW;
        heights[n] = (gh > 0) ? gh : kFallbackH;
    }

    const int pad = 4;
    int totalW = 0;
    for (int i = 0; i < n; i++) totalW += widths[i];
    if (n > 1) totalW += pad * (n - 1);

    // Scale down smoothly if 4-5 characters would overflow the box width.
    const int maxInnerW = boxW - 16;
    float scale = 1.0f;
    if (totalW > maxInnerW && totalW > 0) {
        scale = (float)maxInnerW / (float)totalW;
    }

    int drawTotalW = (int)(totalW * scale);
    int gx = x - drawTotalW / 2;
    for (int i = 0; i < n; i++) {
        int dw = (int)(widths[i] * scale);
        int dh = (int)(heights[i] * scale);
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        int gy = box.y + 30 + (kFallbackH - dh) / 2;
        if (glyphs[i]) {
            SDL_Rect dr = { gx, gy, dw, dh };
            SDL_RenderCopy(renderer_, glyphs[i], nullptr, &dr);
        }
        gx += dw + (int)(pad * scale);
    }
}

void Hud::drawHitLight(int x, int y, bool on) {
    SDL_Texture* tex = on ? texLightOn_ : texLightOff_;
    if (!tex) return;
    int w = 0, h = 0;
    SDL_QueryTexture(tex, nullptr, nullptr, &w, &h);
    SDL_Rect dst = { x - 32, y, 64, 64 * h / (w ? w : 1) };
    SDL_RenderCopy(renderer_, tex, nullptr, &dst);
}

void Hud::drawCrosshair(int cx, int cy) {
    if (!texCrosshair_) return;
    SDL_Rect dst = { cx - 20, cy - 20, 40, 40 };
    SDL_RenderCopy(renderer_, texCrosshair_, nullptr, &dst);
}

void Hud::drawToast(const char* cacheId, const char* text) {
    if (!cacheId || !*cacheId || !text || !*text) return;
    int w = 0, h = 0;
    SDL_Texture* tex = textTexture(cacheId, text, fontBody(20), palette::white,
                                   &w, &h);
    if (!tex) return;
    SDL_Rect bg = { (1280 - w) / 2 - 16, 720 - h - 34, w + 32, h + 14 };
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, palette::panel.r, palette::panel.g,
                           palette::panel.b, 235);
    SDL_RenderFillRect(renderer_, &bg);
    SDL_Rect tr = { (1280 - w) / 2, 720 - h - 27, w, h };
    SDL_RenderCopy(renderer_, tex, nullptr, &tr);
}

void Hud::drawStatRow(int x, int y, bool centered,
                      const char* labelCacheId, const char* labelText,
                      const char* valueText, int bodyPx, SDL_Color color) {
    int lw = 0, lh = 0;
    SDL_Texture* lbl = textTexture(labelCacheId, labelText, fontBody(bodyPx),
                                   color, &lw, &lh);

    SDL_Texture* valTex[48];
    int valW[48];
    int valH[48];
    int n = 0;
    int totalValW = 0;
    if (valueText) {
        for (const char* p = valueText; *p && n < 48; p++) {
            int gw = 0, gh = 0;
            SDL_Texture* gt = glyphTexture(*p, bodyPx, color, &gw, &gh);
            valTex[n] = gt;
            valW[n]   = gw;
            valH[n]   = gh;
            totalValW += gw;
            n++;
        }
    }

    int curX = centered ? (x - (lw + totalValW) / 2) : x;
    if (lbl) {
        SDL_Rect lr = { curX, y, lw, lh };
        SDL_RenderCopy(renderer_, lbl, nullptr, &lr);
        curX += lw;
    }
    for (int i = 0; i < n; i++) {
        if (valTex[i] && valW[i] > 0 && valH[i] > 0) {
            SDL_Rect gr = { curX, y, valW[i], valH[i] };
            SDL_RenderCopy(renderer_, valTex[i], nullptr, &gr);
        }
        curX += valW[i];
    }
}

int Hud::drawLogo(int cx, int top, int width) {
    if (!texLogo_) return 0;
    int w = 0, h = 0;
    SDL_QueryTexture(texLogo_, nullptr, nullptr, &w, &h);
    if (w <= 0 || h <= 0) return 0;
    const int dh = h * width / w;
    SDL_Rect dst = { cx - width / 2, top, width, dh };
    SDL_RenderCopy(renderer_, texLogo_, nullptr, &dst);
    return dh;
}

void Hud::drawPulsingCentred(SDL_Texture* tex, int w, int h, int cy, float t) {
    if (!tex) return;
    Uint8 alpha = (Uint8)(150 + 80 * SDL_sin(t * 4.0));
    SDL_SetTextureAlphaMod(tex, alpha);
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_Rect dst = { (1280 - w) / 2, cy, w, h };
    SDL_RenderCopy(renderer_, tex, nullptr, &dst);
}
