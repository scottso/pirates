// The Metal side of libd3d9metal as the Direct3D side sees it: plain C++, opaque handles, no Apple types (the
// Objective-C++ files behind it are backend.mm, frame.mm and present.mm).
#pragma once

#include <cstddef>
#include <cstdint>

namespace d3d9metal::mtl {

struct Device;

// Whether this machine has a Metal device, and its name (MTLDevice.name; "" if there is none).
const char* DeviceName();

// The device for the window a Direct3D device was created on (sdlWindow is the SDL_Window* the game passes as HWND).
// The back buffer is a private BGRA8 texture of width x height pixels, scaled to the window's drawable at Present.
// presentInterval is D3DPRESENT_INTERVAL_*: only IMMEDIATE (0x80000000) turns display sync off.
Device* Create(void* sdlWindow, int width, int height, unsigned presentInterval, char* error, size_t errorSize);
void Destroy(Device* device);

// Waits for the GPU to go idle, then resizes the back buffer and applies the interval.
bool Resize(Device* device, int width, int height, unsigned presentInterval);

// D3DCLEAR_TARGET on the back buffer. rects are x1, y1, x2, y2 quadruples; none clears all of it.
void ClearBackBuffer(Device* device, uint32_t colorArgb, const int32_t* rects, unsigned rectCount);

// Ends the frame: scales the back buffer to the window and presents it.
void Present(Device* device);

// The back buffer as BGRA8 rows (waits for the GPU). Screenshots and the headless script.
bool ReadBackBuffer(Device* device, void* destination, size_t pitch);

// Keeps a GPU object alive until the frame being recorded has finished on the GPU. handle is a retained Metal object
// (an Objective-C id transferred with CFBridgingRetain), which is released after that. Every Direct3D object that owns
// GPU storage gives it up through here.
void Retire(Device* device, void* handle);

uint64_t FramesPresented(const Device* device);

}  // namespace d3d9metal::mtl
