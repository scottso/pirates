// The SDL key table (src/platform/SdlKeys.h): the number pad posts the keys Windows reports with Num Lock off, which are
// what the game's KeyMap.ini NumN names mean. Build with --target keycheck, run: build/macos/keycheck
#define PIRATES_MACOS 1
#include <stdio.h>
#include <string.h>

#include "platform/SdlKeys.h"

static int failures;
static void Check(bool ok, const char* what) {
    if (!ok) {
        printf("FAIL: %s\n", what);
        failures++;
    }
}

int main() {
    struct { SDL_Scancode sc; int vk; int scan; } pad[] = {
        {SDL_SCANCODE_KP_1, VK_END, 0x4f},   {SDL_SCANCODE_KP_2, VK_DOWN, 0x50}, {SDL_SCANCODE_KP_3, VK_NEXT, 0x51},
        {SDL_SCANCODE_KP_4, VK_LEFT, 0x4b},  {SDL_SCANCODE_KP_5, VK_CLEAR, 0x4c}, {SDL_SCANCODE_KP_6, VK_RIGHT, 0x4d},
        {SDL_SCANCODE_KP_7, VK_HOME, 0x47},  {SDL_SCANCODE_KP_8, VK_UP, 0x48},   {SDL_SCANCODE_KP_9, VK_PRIOR, 0x49},
        {SDL_SCANCODE_KP_0, VK_INSERT, 0x52}, {SDL_SCANCODE_KP_PERIOD, VK_DELETE, 0x53},
    };
    for (auto& p : pad) {
        const KeyName* key = KeyOfScancode(p.sc);
        Check(key != NULL && key->vk == p.vk && key->scan == p.scan && !key->extended, SDL_GetScancodeName(p.sc));
        if (key != NULL) {
            // In a text field SDL's text event types the digit; the key itself must not move the caret.
            Check(KeyPostedVk(key, false) == p.vk, "pad key outside text input");
            BYTE typed = KeyPostedVk(key, true);
            Check(typed >= VK_NUMPAD0 && typed <= VK_DECIMAL, "pad key in text input is a digit key");
        }
    }
    const KeyName* up = KeyOfScancode(SDL_SCANCODE_UP);
    Check(up != NULL && up->vk == VK_UP && up->extended && KeyPostedVk(up, true) == VK_UP, "arrow keys unchanged");

    bool state[SDL_SCANCODE_COUNT] = {};
    int count = SDL_SCANCODE_COUNT;
    Check(!TableKeyDown(VK_UP, state, count), "nothing down");
    state[SDL_SCANCODE_KP_8] = true;
    Check(TableKeyDown(VK_UP, state, count), "held steering sees pad 8 as VK_UP");
    Check(!TableKeyDown(VK_DOWN, state, count), "pad 8 is not VK_DOWN");
    state[SDL_SCANCODE_KP_8] = false;
    state[SDL_SCANCODE_UP] = true;
    Check(TableKeyDown(VK_UP, state, count), "the arrow key still is VK_UP");
    state[SDL_SCANCODE_UP] = false;
    state[SDL_SCANCODE_KP_5] = true;
    Check(TableKeyDown(VK_CLEAR, state, count), "pad 5 is VK_CLEAR");
    state[SDL_SCANCODE_KP_5] = false;
    state[SDL_SCANCODE_KP_7] = true;
    Check(TableKeyDown(VK_HOME, state, count), "pad 7 is VK_HOME");
    state[SDL_SCANCODE_KP_7] = false;
    state[SDL_SCANCODE_W] = true;
    Check(TableKeyDown('W', state, count), "W");
    Check(KeyOfScancode(SDL_SCANCODE_KP_EQUALS) == NULL, "KP_EQUALS stays unmapped");
    Check(KeyOfScancode(SDL_SCANCODE_NUMLOCKCLEAR) != NULL && KeyOfScancode(SDL_SCANCODE_NUMLOCKCLEAR)->vk == VK_NUMLOCK,
          "the Mac Clear key is still Num Lock");

    printf("keycheck: %s\n", failures == 0 ? "ok" : "FAILED");
    return failures != 0;
}
