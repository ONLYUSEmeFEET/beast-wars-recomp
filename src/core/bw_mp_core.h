#ifndef BW_MP_CORE_H
#define BW_MP_CORE_H

#include <windows.h>
#include <stdint.h>
#include "common/bw_config.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (__cdecl *BwOverlayPresentFn)(void);
typedef void (__cdecl *BwOverlayRenderFn)(int viewport_w, int viewport_h);
typedef void (__cdecl *BwFmvPresentRgbFn)(const uint8_t* rgb24, int w, int h);

const BwRuntimeConfig* __cdecl BwCore_GetConfig(void);
BwRuntimeConfig* __cdecl BwCore_GetConfigMut(void);
void __cdecl BwCore_Log(const char* fmt, ...);
void __cdecl BwCore_NotifyRendererState(int active);
void __cdecl BwCore_RegisterOverlayCallbacks(BwOverlayPresentFn present_cb, BwOverlayRenderFn render_cb);
void __cdecl BwCore_RegisterFmvPresenter(BwFmvPresentRgbFn present_rgb_cb);
int  __cdecl BwCore_PlayFmv(const char* bw_movie_path);
void __cdecl BwCore_SetOverlayModal(int modal);
int  __cdecl BwCore_IsOverlayModal(void);
int  __cdecl BwCore_IsGameplayFrozen(void);
int  __cdecl BwCore_IsArenaActive(void);
void __cdecl BwCore_FlushTelemetry(void);
void __cdecl BwCore_WriteUserDump(const char* json_path, uint32_t frame_count);
const void* __cdecl BwCore_GetSkirmishHudState(void);
const void* __cdecl BwCore_GetSettingsMenuState(void);

/* Guarded 32-bit x86 runtime patching primitives */
int bw_patch_verified_jmp(uintptr_t va, const uint8_t* expected, size_t len, void* dst);
int bw_patch_verified_call(uintptr_t va, const uint8_t* expected, size_t len, void* dst);
int bw_patch_iat(uintptr_t iat_va, void* replacement, void** out_orig);

/* Subsystems (all lazy-loaded outside DllMain) */
void bw_cdda_init_hook(void);
void bw_cdda_shutdown(void);
void bw_cdda_set_volume(int vol_0_100);
int  bw_cdda_get_volume(void);
int  bw_cdda_get_track_count(void);
void bw_cdda_ensure_arena_bgm(int arena_idx);
void bw_cdda_stop_bgm(void);
void bw_cdda_on_source_changed(void);
int  bw_cdda_play_pcm_oneshot(const int16_t* pcm, size_t samples, int sample_rate, int is_stereo);
void bw_cdda_stop_pcm_oneshot(void);
struct BwPs1Disc;
const struct BwPs1Disc* bw_cdda_get_ps1_disc(void);
DWORD WINAPI bw_hook_mci_send_command(UINT id, UINT msg, DWORD_PTR fdw, DWORD_PTR param);

#define BW_PAD_UI_UP    (1u << 0)
#define BW_PAD_UI_DOWN  (1u << 1)
#define BW_PAD_UI_LEFT  (1u << 2)
#define BW_PAD_UI_RIGHT (1u << 3)
#define BW_PAD_UI_A     (1u << 4)
#define BW_PAD_UI_B     (1u << 5)
#define BW_PAD_UI_START (1u << 6)
#define BW_PAD_UI_TAB_L (1u << 7)
#define BW_PAD_UI_TAB_R (1u << 8)

void bw_input_install_hooks(void);
void bw_input_shutdown(void);
void bw_input_enable_dpi_once(void);
void bw_input_attach_wndproc(HWND hwnd);
void bw_input_poll_gamepad_main_thread(void);
uint32_t bw_input_get_gamepad_ui_mask(void);
const char* bw_input_get_active_pad_name(void);

#ifdef __cplusplus
}
#endif

#endif /* BW_MP_CORE_H */
