/*
 * Non-blocking __cdecl WINSTR.DLL bypass shim (Phase 2A)
 * Verified against BW.EXE IAT 0x00526698..0x005266b4 (8 Movie_* imports).
 * All 8 exports are __cdecl.
 */
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)hinst;
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinst);
    }
    return TRUE;
}

int __cdecl Movie_GetXSize(void* m)           { (void)m; return 320; }
int __cdecl Movie_GetYSize(void* m)           { (void)m; return 240; }
int __cdecl Movie_GetSoundRate(void* m)       { (void)m; return 22050; }
int __cdecl Movie_GetSoundChannels(void* m)   { (void)m; return 1; }
int __cdecl Movie_GetSoundPrecision(void* m)  { (void)m; return 16; }
int __cdecl Movie_SetSyncAdjust(void* m, int a, int b) { (void)m; (void)a; (void)b; return 0; }
int __cdecl Movie_GetTotalFrames(void* m)     { (void)m; return 1; }
int __cdecl Movie_GetCurrentFrame(void* m)    { (void)m; return 1; }
