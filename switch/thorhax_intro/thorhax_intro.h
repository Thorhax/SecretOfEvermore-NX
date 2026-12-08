/* Thorhax startup intro player (Nintendo Switch only; no-op elsewhere).
 * Plays the embedded MPEG-1 video + 48 kHz stereo PCM audio on libnx
 * framebuffer/audout before the launcher initializes SDL2.
 * Skip keybinds (identical to Shaolin Monks):
 *   - First 3.0s: unskippable (except Minus + Plus held together at any time)
 *   - After 3.0s: any of A / B / X / Y / + / - / L / R / ZL / ZR skips
 */
#ifndef THORHAX_INTRO_H
#define THORHAX_INTRO_H

#ifdef __cplusplus
extern "C" {
#endif

void thorhax_intro_play(void);

#ifdef __cplusplus
}
#endif

#endif /* THORHAX_INTRO_H */
