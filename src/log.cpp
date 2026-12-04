#include "common.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static char             g_dir[MAX_PATH]  = {0};
static char             g_logPath[MAX_PATH] = {0};
static CRITICAL_SECTION g_lock;
static int              g_ready = 0;

const char *ModDir(void) { return g_dir; }

void LogInit(HMODULE self)
{
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        g_dir[0] = '.';
        g_dir[1] = '\\';
        g_dir[2] = 0;
    } else {
        char *slash = strrchr(path, '\\');
        if (slash) {
            size_t len = (size_t)(slash - path) + 1;   // keep the backslash
            if (len >= MAX_PATH) len = MAX_PATH - 1;
            memcpy(g_dir, path, len);
            g_dir[len] = 0;
        } else {
            g_dir[0] = '.'; g_dir[1] = '\\'; g_dir[2] = 0;
        }
    }

    _snprintf(g_logPath, MAX_PATH, "%swfss.log", g_dir);
    g_logPath[MAX_PATH - 1] = 0;

    InitializeCriticalSection(&g_lock);
    g_ready = 1;

    // truncate on each run so a log is always about the session you just played
    FILE *f = fopen(g_logPath, "wb");
    if (f) fclose(f);

    SYSTEMTIME st;
    GetLocalTime(&st);
    Logf("=== Wreckfest Splitscreen (recon stage 1) ===");
    Logf("started %04d-%02d-%02d %02d:%02d:%02d",
         st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    Logf("dll dir: %s", g_dir);
}

// Lines are collected in memory and written out by a thread of the mod's own,
// five times a second. Opening, appending to and closing the file for every
// line - on the game's main thread, three or more lines a second during a
// race - cost a disk round trip each time, and a virus scanner looking at the
// file made that worse. The price: after a crash the last fifth of a second
// of lines can be missing.
static char   g_buf[1 << 17];
static size_t g_bufLen = 0;
static HANDLE g_writer = NULL;
static volatile LONG g_stop = 0;

static void FlushNow(void)                 // any thread; never called with g_lock held
{
    static char out[sizeof(g_buf)];
    static CRITICAL_SECTION *fileLock = NULL;
    static CRITICAL_SECTION fileLockStore;
    if (!fileLock) { InitializeCriticalSection(&fileLockStore); fileLock = &fileLockStore; }
    EnterCriticalSection(fileLock);
    EnterCriticalSection(&g_lock);
    size_t n = g_bufLen;
    memcpy(out, g_buf, n);
    g_bufLen = 0;
    LeaveCriticalSection(&g_lock);
    if (n) {
        FILE *f = fopen(g_logPath, "ab");
        if (f) { fwrite(out, 1, n, f); fclose(f); }
    }
    LeaveCriticalSection(fileLock);
}
static DWORD WINAPI WriterThread(LPVOID)
{
    while (!g_stop) { Sleep(200); FlushNow(); }
    return 0;
}

void LogShutdown(void)
{
    if (!g_ready) return;
    Logf("--- unloading ---");
    InterlockedExchange(&g_stop, 1);
    FlushNow();
    g_ready = 0;
}

void Logf(const char *fmt, ...)
{
    if (!g_ready) return;

    char line[2048];
    va_list ap;
    va_start(ap, fmt);
    // every line starts with the seconds since the mod loaded
    static ULONGLONG t0 = 0;
    ULONGLONG nowMs = GetTickCount64();
    if (!t0) t0 = nowMs;
    int pre = _snprintf(line, 16, "%8.2f ", (double)(nowMs - t0) / 1000.0);
    if (pre < 0 || pre > 15) pre = 0;
    int len = _vsnprintf(line + pre, sizeof(line) - 2 - pre, fmt, ap);
    va_end(ap);
    line[sizeof(line) - 1] = 0;
    if (len < 0) len = (int)strlen(line); else len += pre;
    if (len > (int)sizeof(line) - 3) len = (int)sizeof(line) - 3;
    line[len++] = '\r';
    line[len++] = '\n';
    line[len]   = 0;

    EnterCriticalSection(&g_lock);
    if (g_bufLen + (size_t)len <= sizeof(g_buf)) { memcpy(g_buf + g_bufLen, line, (size_t)len); g_bufLen += (size_t)len; }
    int writer = g_writer != NULL;
    if (!writer && !g_stop) {              // first line: start the writer (a thread made here only starts running later)
        g_writer = CreateThread(NULL, 0, WriterThread, NULL, 0, NULL);
        writer = g_writer != NULL;
    }
    LeaveCriticalSection(&g_lock);
    if (!writer) FlushNow();               // no thread: write as before
}
