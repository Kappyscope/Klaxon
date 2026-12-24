#include "common.hpp"

#include <cstdarg>
#include <cstdlib>
#include <cstring>

#include <coreinit/mutex.h>

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

static FILE*   g_log = nullptr;
static OSMutex g_logMutex;
static bool    g_logMutexInit = false;

bool LogInit() {
    if (!g_logMutexInit) {
        OSInitMutex(&g_logMutex);
        g_logMutexInit = true;
    }

    static const char* kCandidates[] = {
        "/vol/external01/wiiu/apps/Klaxon-ActionMax/klaxon.log",
        "fs:/vol/external01/wiiu/apps/Klaxon-ActionMax/klaxon.log",
        nullptr
    };
    OSLockMutex(&g_logMutex);
    for (int i = 0; kCandidates[i]; i++) {
        FILE* f = fopen(kCandidates[i], "w");
        if (f) {
            g_log = f;
            OSUnlockMutex(&g_logMutex);
            return true;
        }
    }
    OSUnlockMutex(&g_logMutex);
    return false;
}

void LogClose() {
    if (!g_logMutexInit) return;
    OSLockMutex(&g_logMutex);
    if (g_log) {
        fflush(g_log);
        fclose(g_log);
        g_log = nullptr;
    }
    OSUnlockMutex(&g_logMutex);
}

FILE* KlaxonLog() { return g_log; }

void KlaxonLogWrite(const char* fmt, ...) {
    if (!g_logMutexInit || !fmt) return;
    OSLockMutex(&g_logMutex);
    if (g_log) {
        fprintf(g_log, "[Klaxon] ");
        va_list ap;
        va_start(ap, fmt);
        vfprintf(g_log, fmt, ap);
        va_end(ap);
        fprintf(g_log, "\n");
        fflush(g_log);
    }
    OSUnlockMutex(&g_logMutex);
}

// ---------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------

const char* const kSdPrefixes[] = {
    "/vol/external01/wiiu/apps/Klaxon-ActionMax/",
    "fs:/vol/external01/wiiu/apps/Klaxon-ActionMax/",
    nullptr
};

const char* const kSdAppDir = "wiiu/apps/Klaxon-ActionMax/";

bool FileExists(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

std::string ResolveMediaPath(const std::string& relativePath) {
    for (int i = 0; kSdPrefixes[i]; i++) {
        std::string full = std::string(kSdPrefixes[i]) + relativePath;
        if (FileExists(full)) return full;
    }
    std::string content = std::string("/vol/content/") + relativePath;
    if (FileExists(content)) return content;
    return std::string();
}

std::string ResolveAssetPath(const std::string& relativePath) {
    // SD data/ layout FIRST: streaming reads from /vol/content can hang on
    // hardware once the audio stack is up, so prefer plain SD files.
    for (int i = 0; kSdPrefixes[i]; i++) {
        std::string full = std::string(kSdPrefixes[i]) + "data/" + relativePath;
        if (FileExists(full)) return full;
    }
    std::string content = std::string("/vol/content/") + relativePath;
    if (FileExists(content)) return content;
    for (int i = 0; kSdPrefixes[i]; i++) {
        std::string full = std::string(kSdPrefixes[i]) + relativePath;
        if (FileExists(full)) return full;
    }
    return std::string();
}

// ---------------------------------------------------------------------------
// Small utils
// ---------------------------------------------------------------------------

std::string Trim(const std::string& in) {
    size_t a = in.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return std::string();
    size_t b = in.find_last_not_of(" \t\r\n");
    return in.substr(a, b - a + 1);
}

int ParseIntDefault(const std::string& s, int fallback) {
    if (s.empty()) return fallback;
    char* end = nullptr;
    long v = strtol(s.c_str(), &end, 10);
    if (end == s.c_str()) return fallback;
    return (int)v;
}
