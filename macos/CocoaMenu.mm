// macOS only: SDL3 builds a Cocoa application menu when the app has none (SDL_Init video), and its Window > Close
// item claims Cmd+W (performClose:), so the key closed the window and never reached the game. Cmd counts as Ctrl
// (SdlKeys.h), and Ctrl+W is a game binding (the WASD scheme's [Fight] ForwardCtrl); the item is found by its action
// and loses its key equivalent. Cmd+Q, Cmd+H and Cmd+M stay. SDL reads key events in -[SDL3Application sendEvent:]
// before the menu's key equivalents run, so with Close unbound Cmd+W reaches SdlHost as an ordinary key.
#import <Cocoa/Cocoa.h>

static void UnbindClose(NSMenu* menu) {
    for (NSMenuItem* item in menu.itemArray) {
        if (item.action == @selector(performClose:)) {
            item.keyEquivalent = @"";
        }
        if (item.submenu != nil) {
            UnbindClose(item.submenu);
        }
    }
}

extern "C" void PiratesMacFreeCmdW(void) {
    @autoreleasepool {
        if (NSApp.mainMenu != nil) {
            UnbindClose(NSApp.mainMenu);
        }
    }
}
