#pragma once
#include <d3d9.h>
#include <stdint.h>
// Smoothed frames for online play (smooth.cpp).
bool SmoothWanted();                 // on now: online with others, own frame rate above the shared update rate
void SmoothShaderCreated(const DWORD* code, void* vs);
void SmoothPresent();                // end of a frame
struct SmoothDraw {                  // around one draw: the moving constants blended for it, the game's put back after
    SmoothDraw(IDirect3DDevice9* d, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0, uint32_t a3 = 0, uint32_t a4 = 0, uint32_t a5 = 0);
    ~SmoothDraw();
    IDirect3DDevice9* d; void* vi;
};
