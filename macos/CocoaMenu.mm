// macOS only: SDL3 builds a Cocoa application menu when the app has none (SDL_Init video), and its Window > Close
// item claims Cmd+W (performClose:), so the key closed the window and never reached the game. Cmd counts as Ctrl
// (SdlKeys.h), and Ctrl+W is a game binding (the WASD scheme's [Fight] ForwardCtrl); the item is found by its action
// and loses its key equivalent. Window > Close All (closeAll:, Option+Cmd+W, an alternate of Close) closes the window
// the same way, so Option+Cmd+W (Ctrl+Alt+W in the game) would end the game; that item is removed, because an
// alternate whose primary has no key shows as a stray item. Cmd+Q, Cmd+H and Cmd+M stay. SDL reads key events in
// -[SDL3Application sendEvent:] before the menu's key equivalents run, so with Close unbound Cmd+W reaches SdlHost as
// an ordinary key.
#import <Cocoa/Cocoa.h>

static void UnbindClose(NSMenu* menu) {
    for (NSMenuItem* item in [menu.itemArray copy]) {
        if (item.action == @selector(performClose:)) {
            item.keyEquivalent = @"";
        }
        if (item.action == @selector(closeAll:)) {
            item.keyEquivalent = @"";
            [menu removeItem:item];
            continue;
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
