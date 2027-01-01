// BeretOS inside a game or any program: the same desktop, as a library.
// The host owns everything: it gives the time, the mouse and the keyboard, and gets an image to put on a texture.
// No window, no thread, no network, no process started. One desktop per process (or per WebAssembly instance).
//
//   beretos_open(1280, 720);
//   every frame:  if (beretos_tick(dt)) upload(beretos_pixels());   // 0 when nothing changed: nothing to upload
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef BERETOS_API
#define BERETOS_API
#endif
BERETOS_API int beretos_open(int width, int height);   // 1024x600 to 3840x2400 ; 0 on failure. Fonts: $BUREAU_DATA
BERETOS_API void beretos_close(void);
BERETOS_API int beretos_tick(double seconds);          // time since the last call, 0 while the game is paused ; 1: the image changed
BERETOS_API const uint32_t *beretos_pixels(void);      // width * height, 0xffRRGGBB, top row first ; valid until resize or close
BERETOS_API void beretos_dirty(int *x, int *y, int *w, int *h); // the part changed by the last tick
BERETOS_API int beretos_resize(int width, int height);
BERETOS_API void beretos_mouse(int x, int y);          // in desktop pixels
BERETOS_API void beretos_button(int button, int down); // 0 left, 1 right, 2 middle
BERETOS_API void beretos_wheel(int steps);             // > 0 : up
BERETOS_API void beretos_key(int code, int down);      // Linux evdev code (KEY_A = 30...), by physical position
BERETOS_API void beretos_text(uint32_t codepoint);     // a typed character, if the host already knows the layout
BERETOS_API void beretos_layout(int layout);           // 0 French AZERTY, 1 US QWERTY
BERETOS_API int beretos_cursor(void);                  // shape wanted: 0 arrow, 5 text, 6 hand... (CUR_* in bureau.h)
BERETOS_API void beretos_launch(const char *app);      // "editeur", "calculatrice", "fichiers"...
// Every command the desktop would have started on a real machine ("reboot", "podman ps"...) comes here instead.
// Return text to show as its output, or NULL if the command does not exist in the game's world.
typedef const char *(*BeretosCommand)(const char *command, void *user);
BERETOS_API void beretos_on_command(BeretosCommand f, void *user);
#ifdef __cplusplus
}
#endif
