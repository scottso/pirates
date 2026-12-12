// The SDL keyboard's translation to the game's virtual keys: the table, and the lookups that need no window
// (SdlHost.cpp uses it; macos/tests/keycheck.cpp tests it).
#pragma once
#if defined(PIRATES_LINUX) || defined(PIRATES_MACOS)

#include <SDL3/SDL.h>
#include <windows.h>

struct KeyName {
    SDL_Scancode scancode;
    BYTE vk;
    BYTE scan;  // the PC keyboard's make code, as WM_KEYDOWN's lParam carries it
    bool extended;
};

static const KeyName s_keys[] = {
    {SDL_SCANCODE_ESCAPE, VK_ESCAPE, 0x01, false}, {SDL_SCANCODE_1, '1', 0x02, false},
    {SDL_SCANCODE_2, '2', 0x03, false}, {SDL_SCANCODE_3, '3', 0x04, false}, {SDL_SCANCODE_4, '4', 0x05, false},
    {SDL_SCANCODE_5, '5', 0x06, false}, {SDL_SCANCODE_6, '6', 0x07, false}, {SDL_SCANCODE_7, '7', 0x08, false},
    {SDL_SCANCODE_8, '8', 0x09, false}, {SDL_SCANCODE_9, '9', 0x0a, false}, {SDL_SCANCODE_0, '0', 0x0b, false},
    {SDL_SCANCODE_MINUS, VK_OEM_MINUS, 0x0c, false}, {SDL_SCANCODE_EQUALS, VK_OEM_PLUS, 0x0d, false},
    {SDL_SCANCODE_BACKSPACE, VK_BACK, 0x0e, false}, {SDL_SCANCODE_TAB, VK_TAB, 0x0f, false},
    {SDL_SCANCODE_Q, 'Q', 0x10, false}, {SDL_SCANCODE_W, 'W', 0x11, false}, {SDL_SCANCODE_E, 'E', 0x12, false},
    {SDL_SCANCODE_R, 'R', 0x13, false}, {SDL_SCANCODE_T, 'T', 0x14, false}, {SDL_SCANCODE_Y, 'Y', 0x15, false},
    {SDL_SCANCODE_U, 'U', 0x16, false}, {SDL_SCANCODE_I, 'I', 0x17, false}, {SDL_SCANCODE_O, 'O', 0x18, false},
    {SDL_SCANCODE_P, 'P', 0x19, false}, {SDL_SCANCODE_LEFTBRACKET, VK_OEM_4, 0x1a, false},
    {SDL_SCANCODE_RIGHTBRACKET, VK_OEM_6, 0x1b, false}, {SDL_SCANCODE_RETURN, VK_RETURN, 0x1c, false},
    {SDL_SCANCODE_LCTRL, VK_CONTROL, 0x1d, false}, {SDL_SCANCODE_A, 'A', 0x1e, false},
    {SDL_SCANCODE_S, 'S', 0x1f, false}, {SDL_SCANCODE_D, 'D', 0x20, false}, {SDL_SCANCODE_F, 'F', 0x21, false},
    {SDL_SCANCODE_G, 'G', 0x22, false}, {SDL_SCANCODE_H, 'H', 0x23, false}, {SDL_SCANCODE_J, 'J', 0x24, false},
    {SDL_SCANCODE_K, 'K', 0x25, false}, {SDL_SCANCODE_L, 'L', 0x26, false},
    {SDL_SCANCODE_SEMICOLON, VK_OEM_1, 0x27, false}, {SDL_SCANCODE_APOSTROPHE, VK_OEM_7, 0x28, false},
    {SDL_SCANCODE_GRAVE, VK_OEM_3, 0x29, false}, {SDL_SCANCODE_LSHIFT, VK_SHIFT, 0x2a, false},
    {SDL_SCANCODE_BACKSLASH, VK_OEM_5, 0x2b, false}, {SDL_SCANCODE_Z, 'Z', 0x2c, false},
    {SDL_SCANCODE_X, 'X', 0x2d, false}, {SDL_SCANCODE_C, 'C', 0x2e, false}, {SDL_SCANCODE_V, 'V', 0x2f, false},
    {SDL_SCANCODE_B, 'B', 0x30, false}, {SDL_SCANCODE_N, 'N', 0x31, false}, {SDL_SCANCODE_M, 'M', 0x32, false},
    {SDL_SCANCODE_COMMA, VK_OEM_COMMA, 0x33, false}, {SDL_SCANCODE_PERIOD, VK_OEM_PERIOD, 0x34, false},
    {SDL_SCANCODE_SLASH, VK_OEM_2, 0x35, false}, {SDL_SCANCODE_RSHIFT, VK_SHIFT, 0x36, false},
    {SDL_SCANCODE_KP_MULTIPLY, VK_MULTIPLY, 0x37, false}, {SDL_SCANCODE_LALT, VK_MENU, 0x38, false},
    {SDL_SCANCODE_SPACE, VK_SPACE, 0x39, false}, {SDL_SCANCODE_CAPSLOCK, VK_CAPITAL, 0x3a, false},
    {SDL_SCANCODE_F1, VK_F1, 0x3b, false}, {SDL_SCANCODE_F2, VK_F2, 0x3c, false},
    {SDL_SCANCODE_F3, VK_F3, 0x3d, false}, {SDL_SCANCODE_F4, VK_F4, 0x3e, false},
    {SDL_SCANCODE_F5, VK_F5, 0x3f, false}, {SDL_SCANCODE_F6, VK_F6, 0x40, false},
    {SDL_SCANCODE_F7, VK_F7, 0x41, false}, {SDL_SCANCODE_F8, VK_F8, 0x42, false},
    {SDL_SCANCODE_F9, VK_F9, 0x43, false}, {SDL_SCANCODE_F10, VK_F10, 0x44, false},
    {SDL_SCANCODE_NUMLOCKCLEAR, VK_NUMLOCK, 0x45, true}, {SDL_SCANCODE_SCROLLLOCK, VK_SCROLL, 0x46, false},
    // The number pad is the game's main control, and the game forces Num Lock off (SetNumLock): its keys are the ones
    // Windows reports with Num Lock off (KeyMap.ini's NumN are VK_HOME, VK_UP, ...; nothing reads VK_NUMPADn).
    // PIRATES_BUGFIX: they were VK_NUMPADn, which no game code reads, so the pad was dead.
    {SDL_SCANCODE_KP_7, VK_HOME, 0x47, false}, {SDL_SCANCODE_KP_8, VK_UP, 0x48, false},
    {SDL_SCANCODE_KP_9, VK_PRIOR, 0x49, false}, {SDL_SCANCODE_KP_MINUS, VK_SUBTRACT, 0x4a, false},
    {SDL_SCANCODE_KP_4, VK_LEFT, 0x4b, false}, {SDL_SCANCODE_KP_5, VK_CLEAR, 0x4c, false},
    {SDL_SCANCODE_KP_6, VK_RIGHT, 0x4d, false}, {SDL_SCANCODE_KP_PLUS, VK_ADD, 0x4e, false},
    {SDL_SCANCODE_KP_1, VK_END, 0x4f, false}, {SDL_SCANCODE_KP_2, VK_DOWN, 0x50, false},
    {SDL_SCANCODE_KP_3, VK_NEXT, 0x51, false}, {SDL_SCANCODE_KP_0, VK_INSERT, 0x52, false},
    {SDL_SCANCODE_KP_PERIOD, VK_DELETE, 0x53, false}, {SDL_SCANCODE_NONUSBACKSLASH, VK_OEM_102, 0x56, false},
    {SDL_SCANCODE_F11, VK_F11, 0x57, false}, {SDL_SCANCODE_F12, VK_F12, 0x58, false},
    {SDL_SCANCODE_KP_ENTER, VK_RETURN, 0x1c, true}, {SDL_SCANCODE_RCTRL, VK_CONTROL, 0x1d, true},
    {SDL_SCANCODE_KP_DIVIDE, VK_DIVIDE, 0x35, true}, {SDL_SCANCODE_PRINTSCREEN, VK_SNAPSHOT, 0x37, true},
    {SDL_SCANCODE_RALT, VK_MENU, 0x38, true}, {SDL_SCANCODE_PAUSE, VK_PAUSE, 0x45, false},
    {SDL_SCANCODE_HOME, VK_HOME, 0x47, true}, {SDL_SCANCODE_UP, VK_UP, 0x48, true},
    {SDL_SCANCODE_PAGEUP, VK_PRIOR, 0x49, true}, {SDL_SCANCODE_LEFT, VK_LEFT, 0x4b, true},
    {SDL_SCANCODE_RIGHT, VK_RIGHT, 0x4d, true}, {SDL_SCANCODE_END, VK_END, 0x4f, true},
    {SDL_SCANCODE_DOWN, VK_DOWN, 0x50, true}, {SDL_SCANCODE_PAGEDOWN, VK_NEXT, 0x51, true},
    {SDL_SCANCODE_INSERT, VK_INSERT, 0x52, true}, {SDL_SCANCODE_DELETE, VK_DELETE, 0x53, true},
#if defined(PIRATES_MACOS)
    // Command is the Control of the game's shortcuts (the Windows key does not exist on a Mac).
    {SDL_SCANCODE_LGUI, VK_CONTROL, 0x1d, false}, {SDL_SCANCODE_RGUI, VK_CONTROL, 0x1d, true},
#else
    {SDL_SCANCODE_LGUI, VK_LWIN, 0x5b, true}, {SDL_SCANCODE_RGUI, VK_RWIN, 0x5c, true},
#endif
    {SDL_SCANCODE_APPLICATION, VK_APPS, 0x5d, true},
};

static const KeyName* KeyOfScancode(SDL_Scancode scancode) {
    for (size_t i = 0; i < sizeof(s_keys) / sizeof(s_keys[0]); ++i) {
        if (s_keys[i].scancode == scancode) {
            return &s_keys[i];
        }
    }
    return NULL;
}


// The virtual key a key event posts. The pad's keys are the Num-Lock-off ones, except while text is being typed:
// SDL's text event then delivers the digit, and a VK_HOME or VK_END before it would move the caret.
// PIRATES_MODERN: Windows, with Num Lock off, types no digits from the pad at all.
inline BYTE KeyPostedVk(const KeyName* key, bool textInput) {
    if (textInput) {
        if (key->scancode >= SDL_SCANCODE_KP_1 && key->scancode <= SDL_SCANCODE_KP_9) {
            return (BYTE)(VK_NUMPAD1 + (key->scancode - SDL_SCANCODE_KP_1));
        }
        if (key->scancode == SDL_SCANCODE_KP_0) {
            return VK_NUMPAD0;
        }
        if (key->scancode == SDL_SCANCODE_KP_PERIOD) {
            return VK_DECIMAL;
        }
    }
    return key->vk;
}

// Whether some key of the table that makes this virtual key is down in an SDL keyboard state.
inline bool TableKeyDown(int vk, const bool* state, int count) {
    for (size_t i = 0; i < sizeof(s_keys) / sizeof(s_keys[0]); ++i) {
        if (s_keys[i].vk == vk && (int)s_keys[i].scancode < count && state[s_keys[i].scancode]) {
            return true;
        }
    }
    return false;
}

#endif
