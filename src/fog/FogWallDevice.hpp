// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's own Direct3D 9 calls, apart from the client so a test runs them on a real device: its full-screen pass
// (shaders/FogWall.hlsl) drawn into the bound render target between a Capture and an Apply of one state block made by
// CreateStateBlock(D3DSBT_ALL) (never BeginStateBlock: it writes the device's vtable back and takes out the core's Reset (16)
// and Present (17) detours). The frontier's field is a G16R16 texture (the distance, the floor) made through a system-memory copy and UpdateTexture
// into the default pool (no managed pool, which a D3D9Ex device refuses). The field, the state block and the timing queries
// are the default-pool objects: ReleaseDefault() on OnDeviceLost and before the client releases its device resources;
// none is made while the device is lost and not yet reset (TestCooperativeLevel). The field is uploaded again after.

#pragma once

#include <d3d9.h>

#include <cstdint>
#include <vector>

namespace wxl_modern_adt::fog::device
{
    /// The pass's rows (FogWall.hlsl's header).
    inline constexpr UINT kWallRows = 28;
    struct WallPass
    {
        float rows[kWallRows][4] = {};
    };

    class FogWallDevice
    {
    public:
        /// Draws the wall over the bound render target, sampling `depth` (wxl.scene's INTZ) and the field (`texels`, width x
        /// height 16-bit values, uploaded when `version` changes). `time` asks for the pass's GPU time (timestamp queries,
        /// read some frames later by GpuTime). False, with `error`, when nothing was drawn; the device's state as it was.
        bool Draw(IDirect3DDevice9* device, IDirect3DBaseTexture9* depth, const WallPass& pass, const std::vector<uint32_t>& texels,
                  uint32_t width, uint32_t height, uint32_t version, bool time, const char** error);

        /// The bound render target's pixel (x, y) read back (a StretchRect into a 1x1 target, then GetRenderTargetData: the
        /// GPU waited for; a trace, once in a while), as 0..1 rgb; whether the bound target is the swap chain's back buffer.
        bool Probe(IDirect3DDevice9* device, UINT x, UINT y, float (&rgb)[3], bool& backBuffer);

        /// The pass's march for the screen pixel (x, y) drawn into the 1x1 target (debug view 2) and read back: its scene's
        /// view depth / 1000 yards (1: the sky), its ray's end / the reach (row 23.w), the wall's opacity. After a Probe (which makes
        /// the 1x1 target).
        bool ProbeMarch(IDirect3DDevice9* device, IDirect3DBaseTexture9* depth, const WallPass& pass, UINT x, UINT y, float (&rgb)[3]);

        /// The last GPU time asked, once the device has it (never waits): milliseconds.
        bool GpuTime(double& ms);

        /// The default-pool objects (before a Reset).
        void ReleaseDefault();
        /// Everything, when the device changes.
        void Release();

        bool HasDefault() const { return m_field || m_block || m_begin || m_end || m_disjoint || m_freq || m_probe || m_probeCopy; }
        bool HasField() const { return m_field != nullptr; }
        /// The device's viewport as the last Draw found it (before setting the whole target's).
        const D3DVIEWPORT9& LastViewport() const { return m_lastViewport; }
        bool HasBlock() const { return m_block != nullptr; }

    private:
        bool Make(IDirect3DDevice9* device, const char** error);
        bool Upload(const std::vector<uint32_t>& texels, uint32_t width, uint32_t height, uint32_t version);

        IDirect3DDevice9* m_device = nullptr;
        IDirect3DStateBlock9* m_block = nullptr;
        IDirect3DVertexShader9* m_vs = nullptr;
        IDirect3DPixelShader9* m_ps = nullptr;
        IDirect3DVertexDeclaration9* m_decl = nullptr;
        IDirect3DTexture9* m_field = nullptr;
        uint32_t m_fieldVersion = 0, m_fieldWidth = 0, m_fieldHeight = 0;
        IDirect3DQuery9* m_begin = nullptr;
        IDirect3DQuery9* m_end = nullptr;
        IDirect3DQuery9* m_disjoint = nullptr;
        IDirect3DQuery9* m_freq = nullptr;
        IDirect3DSurface9* m_probe = nullptr;       ///< 1x1 render target
        IDirect3DSurface9* m_probeCopy = nullptr;   ///< 1x1, system memory
        D3DFORMAT m_probeFormat = D3DFMT_UNKNOWN;
        D3DVIEWPORT9 m_lastViewport{};
        bool m_timing = false;
        bool m_noTimer = false;
        bool m_broken = false;
    };
}
