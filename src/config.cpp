#include "common.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

Config g_cfg;

// Read as a string and parse with base 0 so both 121 and 0x79 work.
// GetPrivateProfileInt is decimal-only and would silently return 0 for "0x79".
static int IniInt(const char *path, const char *key, int def)
{
    char buf[64] = {0};
    DWORD n = GetPrivateProfileStringA("wfss", key, "", buf, sizeof(buf), path);
    if (n == 0) return def;

    // trim whitespace and any trailing inline comment
    char *s = buf;
    while (*s == ' ' || *s == '\t') s++;
    char *semi = strpbrk(s, ";#");
    if (semi) *semi = 0;
    char *end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t')) *--end = 0;
    if (*s == 0) return def;

    char *stop = NULL;
    long v = strtol(s, &stop, 0);
    if (stop == s) {
        Logf("config: key %s has unparsable value \"%s\", using %d", key, s, def);
        return def;
    }
    return (int)v;
}

void ConfigSaveInt(const char *key, int value)
{
    char path[MAX_PATH], num[16];
    _snprintf(path, MAX_PATH, "%swfss.ini", ModDir());
    path[MAX_PATH - 1] = 0;
    _snprintf(num, sizeof(num), "%d", value);
    if (!WritePrivateProfileStringA("wfss", key, num, path))
        Logf("config: could not save %s=%d to %s (error %lu)", key, value, path, GetLastError());
}

void ConfigLoad(void)
{
    char path[MAX_PATH];
    _snprintf(path, MAX_PATH, "%swfss.ini", ModDir());
    path[MAX_PATH - 1] = 0;

    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
        Logf("config: %s not found, using defaults", path);

    g_cfg.enabled          = IniInt(path, "Enabled",          1);
    g_cfg.censusFrames     = IniInt(path, "CensusFrames",      3);
    g_cfg.censusHotkey     = IniInt(path, "CensusHotkey",      VK_F10);
    g_cfg.autoCaptureFrame = IniInt(path, "AutoCaptureFrame",  0);
    g_cfg.logEveryPresent  = IniInt(path, "LogEveryPresent",   0);
    g_cfg.viewportMinDraws = IniInt(path, "ViewportMinDraws",  1);
    g_cfg.d3dHooks         = IniInt(path, "D3DHooks",          0);
    g_cfg.engineHooks      = IniInt(path, "EngineHooks",       1);
    g_cfg.split            = IniInt(path, "Split",             1);
    g_cfg.p2Car            = IniInt(path, "Player2Car",        1);
    g_cfg.viewMode         = IniInt(path, "ViewMode",          0);
    g_cfg.swapHalves       = IniInt(path, "SwapHalves",        0);
    g_cfg.p2Hud            = IniInt(path, "Player2Hud",        1);
    g_cfg.hudHooks         = IniInt(path, "HudHooks",          1);
    g_cfg.p2Gauges         = IniInt(path, "Player2Gauges",     1);
    g_cfg.p2Rumble         = IniInt(path, "Player2Rumble",     1);
    g_cfg.p2Buttons        = IniInt(path, "Player2Buttons",    1);
    g_cfg.p2Sound          = IniInt(path, "Player2Sound",      1);
    g_cfg.p2Listener       = IniInt(path, "Player2Listener",   1);
    g_cfg.p2WinCounts      = IniInt(path, "Player2WinCounts",  1);
    g_cfg.p2RevDial        = IniInt(path, "Player2RevDial",    1);
    g_cfg.p2Damage         = IniInt(path, "Player2Damage",     1);
    g_cfg.p2EqualCar       = IniInt(path, "Player2EqualCar",   2);
    g_cfg.mapMark          = IniInt(path, "OtherPlayerOnMap",  1);
    g_cfg.mapColor         = IniInt(path, "OtherPlayerMapColor", 0x00E5FF) & 0xFFFFFF;
    g_cfg.mapScale         = IniInt(path, "OtherPlayerMapScale", 170);
    g_cfg.p2Paint          = IniInt(path, "Player2Paint",      1);
    g_cfg.p2Event          = IniInt(path, "Player2Event",      1);
    g_cfg.p2FinishWait     = IniInt(path, "Player2FinishWait", 60);
    g_cfg.p2Notify         = IniInt(path, "Player2Notifications", 1);
    g_cfg.fixSource        = IniInt(path, "CameraSourceFix",   1);
    g_cfg.camPerPlayer     = IniInt(path, "CameraPerPlayer",   1);
    g_cfg.p2Drives         = IniInt(path, "Player2Drives",     1);
    g_cfg.p2Device         = IniInt(path, "Player2Device",     0);
    g_cfg.pairFrames       = IniInt(path, "PairFrames",        1);
    g_cfg.marker           = IniInt(path, "OtherPlayerMarker", 0);
    g_cfg.markerColor      = IniInt(path, "OtherPlayerMarkerColor", -1);
    g_cfg.markerSize       = IniInt(path, "OtherPlayerMarkerSize", 100);
    g_cfg.markerFov        = IniInt(path, "OtherPlayerMarkerFov", 0);
    g_cfg.wrongWay         = IniInt(path, "WrongWaySign",      1);
    g_cfg.p2Color          = IniInt(path, "Player2Color",      -1);
    g_cfg.padGrace         = IniInt(path, "ControllerGrace",   6);
    g_cfg.p2Pause          = IniInt(path, "Player2Pause",      1);
    {
        char buf[64] = {0};
        GetPrivateProfileStringA("wfss", "Player2Name", "Player 2", buf, sizeof(buf), path);
        char *q = buf;
        while (*q == ' ' || *q == '\t') q++;
        size_t n = strlen(q);
        while (n && (q[n - 1] == ' ' || q[n - 1] == '\t')) q[--n] = 0;
        if (n >= 2 && q[0] == '"' && q[n - 1] == '"') { q[n - 1] = 0; q++; n -= 2; }
        if (n > sizeof(g_cfg.p2Name) - 1) n = sizeof(g_cfg.p2Name) - 1;
        memcpy(g_cfg.p2Name, q, n); g_cfg.p2Name[n] = 0;
    }
    if (g_cfg.markerSize < 50)  g_cfg.markerSize = 50;
    if (g_cfg.markerSize > 250) g_cfg.markerSize = 250;
    if (g_cfg.padGrace < 0)  g_cfg.padGrace = 0;
    if (g_cfg.padGrace > 30) g_cfg.padGrace = 30;

    if (g_cfg.mapScale < 100) g_cfg.mapScale = 100;
    if (g_cfg.mapScale > 400) g_cfg.mapScale = 400;
    if (g_cfg.p2FinishWait < 0)   g_cfg.p2FinishWait = 0;
    if (g_cfg.p2FinishWait > 600) g_cfg.p2FinishWait = 600;
    if (g_cfg.censusFrames < 1)  g_cfg.censusFrames = 1;
    if (g_cfg.censusFrames > 30) g_cfg.censusFrames = 30;
    if (g_cfg.censusHotkey < 0 || g_cfg.censusHotkey > 0xFF) g_cfg.censusHotkey = 0;

    Logf("config: Enabled=%d CensusFrames=%d CensusHotkey=0x%02X "
         "AutoCaptureFrame=%d LogEveryPresent=%d ViewportMinDraws=%d "
         "D3DHooks=%d EngineHooks=%d Split=%d ViewMode=%d Player2Car=%d Player2Drives=%d Player2Device=%d Player2Hud=%d HudHooks=%d",
         g_cfg.enabled, g_cfg.censusFrames, g_cfg.censusHotkey,
         g_cfg.autoCaptureFrame, g_cfg.logEveryPresent, g_cfg.viewportMinDraws,
         g_cfg.d3dHooks, g_cfg.engineHooks, g_cfg.split, g_cfg.viewMode, g_cfg.p2Car, g_cfg.p2Drives, g_cfg.p2Device, g_cfg.p2Hud, g_cfg.hudHooks);
}
