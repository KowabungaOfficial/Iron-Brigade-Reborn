// Temporal anti-aliasing (taa.cpp). Include after <d3d9.h>.
#pragma once
struct TaaDraw {                    // around every draw: moves scene draws by this frame's offset, runs the resolve
    IDirect3DDevice9* d; int reg; float m[16]; IDirect3DBaseTexture9* swapped; DWORD stage; bool resolved;
    explicit TaaDraw(IDirect3DDevice9* dev); ~TaaDraw();
};
void TaaShaderCreated(const DWORD* code, void* shader, bool vs);
void TaaSetVS(void* vs);
void TaaSetPS(void* ps);
void TaaSetDS(void* surface);
void TaaDeviceLost();               // before a display reset: its pictures are released
void TaaPresent(unsigned backBufferW, unsigned backBufferH);
bool TaaFailed();
