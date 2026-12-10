/*
 * Non-blocking __cdecl WINPLAY.DLL bypass shim (Phase 2A)
 * Verified against BW.EXE IAT 0x00526648..0x00526690 (19 Player_* imports)
 * and call sites 0x00469a8b..0x00469f3f:
 *   - All 19 exports are __cdecl (caller cleans stack with add esp, N).
 *   - Player_InitMovie returning non-zero (1) triggers immediate clean early
 *     return (xor eax, eax; ret) bypassing DirectDraw / Escape 130 setup.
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

extern const void* __cdecl BwCore_GetConfig(void);
extern int __cdecl BwCore_PlayFmv(const char* bw_movie_path);

int __cdecl Player_InitMovie(void* a, int b, int c, void* d, int e) {
    (void)a; (void)b; (void)c; (void)e;
    (void)BwCore_GetConfig(); /* Static PE import ensures Windows loader loads bw_mp_core.dll before EntryPoint */
    if (d) {
        BwCore_PlayFmv((const char*)d);
    }
    return 1; /* non-zero -> BW.EXE 0x00469a93 clean early-return bypass after native playback */
}

int __cdecl Player_InitMoviePlayback(void)  { return 1; }
int __cdecl Player_InitSound(void)          { return 0; }
int __cdecl Player_InitSoundSystem(void)    { return 0; }
int __cdecl Player_InitVideo(void)          { return 0; }
int __cdecl Player_InitVideoSystem(void)    { return 0; }
int __cdecl Player_InitPlaybackMode(void)   { return 0; }
int __cdecl Player_ReturnPlaybackMode(void) { return 0; }
int __cdecl Player_MapVideo(void)           { return 0; }
int __cdecl Player_PlayFrame(void)          { return 0; }
int __cdecl Player_StartTimer(void)         { return 0; }
int __cdecl Player_StopTimer(void)          { return 0; }
int __cdecl Player_SetPreloadAmount(void)   { return 0; }
int __cdecl Player_GetDDErrorCode(void)     { return 0; }
int __cdecl Player_ShutDownMovie(void)      { return 0; }
int __cdecl Player_ShutDownSound(void)      { return 0; }
int __cdecl Player_ShutDownSoundSystem(void){ return 0; }
int __cdecl Player_ShutDownVideo(void)      { return 0; }
int __cdecl Player_ShutDownVideoSystem(void){ return 0; }
