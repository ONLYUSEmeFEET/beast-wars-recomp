#ifndef BW_SKIRMISH_UI_H
#define BW_SKIRMISH_UI_H

#include "bots/bw_bots.h"
#include "ui/settings_menu.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Renders the active Skirmish Hub, Unified Settings/Pause Menu, or F1/Tab Scoreboard overlay.
 * Saves and restores full OpenGL fixed-function state (viewport, matrices, blend,
 * depth, alpha, scissor, cull, texture enable/binding, color).
 */
void bw_overlay_render(int viewport_w, int viewport_h,
                       const BwSkirmishHudState* hud,
                       const BwSettingsMenuState* settings);
void bw_overlay_shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* BW_SKIRMISH_UI_H */
