// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's own Direct3D 9 calls (see FogWallDevice.hpp).

#include "fog/FogWallDevice.hpp"

#include "draw/ProgramLibrary.hpp"

#include <cstring>
#include <span>

namespace wxl_modern_adt::fog::device
{
    namespace
    {
        template <class T>
        void SafeRelease(T*& p)
        {
            if (p)
                p->Release();
            p = nullptr;
        }

        /// A program's bytes at DWORD alignment, as the device reads them: the code compiled at start
        /// (draw/ProgramLibrary.hpp), empty when it was not compiled.
        std::vector<DWORD> Aligned(std::span<const uint8_t> code)
        {
            std::vector<DWORD> words((code.size() + 3) / 4);
            if (!code.empty())
                std::memcpy(words.data(), code.data(), code.size());
            return words;
        }

        struct QuadVertex
        {
            float x, y;
        };
        constexpr QuadVertex kQuad[4] = {{-1.0f, 1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}, {1.0f, -1.0f}};

        void Sampler(IDirect3DDevice9* d, DWORD slot, IDirect3DBaseTexture9* texture, bool linear)
        {
            const DWORD filter = linear ? D3DTEXF_LINEAR : D3DTEXF_POINT;
            d->SetTexture(slot, texture);
            d->SetSamplerState(slot, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
            d->SetSamplerState(slot, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);
            d->SetSamplerState(slot, D3DSAMP_MINFILTER, filter);
            d->SetSamplerState(slot, D3DSAMP_MAGFILTER, filter);
            d->SetSamplerState(slot, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
            d->SetSamplerState(slot, D3DSAMP_SRGBTEXTURE, FALSE);
        }
    }

    bool FogWallDevice::Make(IDirect3DDevice9* device, const char** error)
    {
        if (device != m_device) {
            Release();
            m_device = device;
        }
        if (m_broken) {
            *error = "the fog wall's program was refused on this device";
            return false;
        }
        if (!m_vs || !m_ps || !m_decl) {
            const D3DVERTEXELEMENT9 quad[] = {{0, 0, D3DDECLTYPE_FLOAT2, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0}, D3DDECL_END()};
            const auto vs = Aligned(draw::programs::Code(draw::programs::Id::FogWallVertex));
            const auto ps = Aligned(draw::programs::Code(draw::programs::Id::FogWall));
            const bool ok = (m_vs || (!vs.empty() && SUCCEEDED(device->CreateVertexShader(vs.data(), &m_vs)))) &&
                            (m_ps || (!ps.empty() && SUCCEEDED(device->CreatePixelShader(ps.data(), &m_ps)))) &&
                            (m_decl || SUCCEEDED(device->CreateVertexDeclaration(quad, &m_decl)));
            if (!ok) {
                m_broken = true;
                *error = "the fog wall's program was refused on this device";
                return false;
            }
        }
        // Nothing made in the default pool while the device is lost and not reset: it would outlive the release before the
        // Reset and make it fail.
        if (!m_block) {
            if (device->TestCooperativeLevel() != D3D_OK) {
                *error = "the device is lost: nothing made until it is reset";
                return false;
            }
            if (FAILED(device->CreateStateBlock(D3DSBT_ALL, &m_block))) {
                m_block = nullptr;
                *error = "CreateStateBlock refused";
                return false;
            }
        }
        return true;
    }

    bool FogWallDevice::Upload(const std::vector<uint32_t>& texels, uint32_t width, uint32_t height, uint32_t version)
    {
        if (m_field && m_fieldVersion == version && m_fieldWidth == width && m_fieldHeight == height)
            return true;
        if (!width || !height || texels.size() != static_cast<size_t>(width) * height)
            return false;
        if (m_field && (m_fieldWidth != width || m_fieldHeight != height))
            SafeRelease(m_field);
        if (!m_field) {
            if (m_device->TestCooperativeLevel() != D3D_OK)
                return false;
            if (FAILED(m_device->CreateTexture(width, height, 1, 0, D3DFMT_G16R16, D3DPOOL_DEFAULT, &m_field, nullptr))) {
                m_field = nullptr;
                return false;
            }
            m_fieldWidth = width, m_fieldHeight = height;
        }
        IDirect3DTexture9* staging = nullptr;
        bool ok = SUCCEEDED(m_device->CreateTexture(width, height, 1, 0, D3DFMT_G16R16, D3DPOOL_SYSTEMMEM, &staging, nullptr));
        if (ok) {
            D3DLOCKED_RECT r{};
            ok = SUCCEEDED(staging->LockRect(0, &r, nullptr, 0));
            if (ok) {
                for (uint32_t y = 0; y < height; ++y)
                    std::memcpy(static_cast<uint8_t*>(r.pBits) + static_cast<size_t>(y) * r.Pitch, texels.data() + static_cast<size_t>(y) * width,
                                width * sizeof(uint32_t));
                staging->UnlockRect(0);
            }
        }
        ok = ok && SUCCEEDED(m_device->UpdateTexture(staging, m_field));
        SafeRelease(staging);
        if (!ok) {
            SafeRelease(m_field);
            return false;
        }
        m_fieldVersion = version;
        return true;
    }

    bool FogWallDevice::Draw(IDirect3DDevice9* device, IDirect3DBaseTexture9* depth, const WallPass& pass, const std::vector<uint32_t>& texels,
                             uint32_t width, uint32_t height, uint32_t version, bool time, const char** error)
    {
        static const char* none = "";
        if (!error)
            error = &none;
        if (!device || !depth) {
            *error = "no device or no depth";
            return false;
        }
        if (!Make(device, error))
            return false;
        if (!Upload(texels, width, height, version)) {
            *error = "the frontier's field (a G16R16 texture) could not be made or uploaded";
            return false;
        }
        if (FAILED(m_block->Capture())) {
            *error = "the state block could not capture the device";
            return false;
        }
        // The pass's GPU time: a disjoint query around two timestamps, read later (never waited for).
        const bool timed = time && !m_timing && !m_noTimer;
        if (timed) {
            const bool made = (m_begin || SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &m_begin))) &&
                              (m_end || SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMP, &m_end))) &&
                              (m_disjoint || SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT, &m_disjoint))) &&
                              (m_freq || SUCCEEDED(device->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ, &m_freq)));
            if (!made)
                m_noTimer = true;
        }
        const bool timing = timed && !m_noTimer;
        if (timing) {
            m_disjoint->Issue(D3DISSUE_BEGIN);
            m_begin->Issue(D3DISSUE_END);
        }

        // The whole render target (the state block puts the client's viewport back): at the world's end the device's viewport
        // is whatever the client's last draw left (its post-processing's, its world text's), not the world's.
        D3DVIEWPORT9 was{};
        device->GetViewport(&was);
        m_lastViewport = was;
        IDirect3DSurface9* target = nullptr;
        if (SUCCEEDED(device->GetRenderTarget(0, &target)) && target) {
            D3DSURFACE_DESC desc{};
            target->GetDesc(&desc);
            target->Release();
            const D3DVIEWPORT9 whole{0, 0, desc.Width, desc.Height, 0.0f, 1.0f};
            device->SetViewport(&whole);
        }
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        device->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        device->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        device->SetVertexDeclaration(m_decl);
        device->SetVertexShader(m_vs);
        device->SetPixelShader(m_ps);
        device->SetPixelShaderConstantF(0, &pass.rows[0][0], kWallRows);
        Sampler(device, 0, depth, false);
        Sampler(device, 1, m_field, true);
        const bool drawn = SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, kQuad, sizeof(QuadVertex)));
        device->SetTexture(0, nullptr);
        device->SetTexture(1, nullptr);
        if (timing) {
            m_end->Issue(D3DISSUE_END);
            m_disjoint->Issue(D3DISSUE_END);
            m_freq->Issue(D3DISSUE_END);
            m_timing = true;
        }
        m_block->Apply();
        if (!drawn)
            *error = "the draw was refused";
        return drawn;
    }

    bool FogWallDevice::ProbeMarch(IDirect3DDevice9* device, IDirect3DBaseTexture9* depth, const WallPass& pass, UINT x, UINT y, float (&rgb)[3])
    {
        if (!device || device != m_device || !m_probe || !m_probeCopy || !m_field || !m_block || !depth ||
            (m_probeFormat != D3DFMT_X8R8G8B8 && m_probeFormat != D3DFMT_A8R8G8B8))
            return false;
        WallPass numbers = pass;
        numbers.rows[26][1] = 2.0f;
        numbers.rows[26][2] = static_cast<float>(x);
        numbers.rows[26][3] = static_cast<float>(y);
        if (FAILED(m_block->Capture()))
            return false;
        IDirect3DSurface9* target = nullptr;
        device->GetRenderTarget(0, &target);
        device->SetRenderTarget(0, m_probe);   // its viewport: the 1x1 target
        device->SetRenderState(D3DRS_ZENABLE, FALSE);
        device->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        device->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        device->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        device->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        device->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        device->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
        device->SetRenderState(D3DRS_FOGENABLE, FALSE);
        device->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
        device->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
        device->SetVertexDeclaration(m_decl);
        device->SetVertexShader(m_vs);
        device->SetPixelShader(m_ps);
        device->SetPixelShaderConstantF(0, &numbers.rows[0][0], kWallRows);
        Sampler(device, 0, depth, false);
        Sampler(device, 1, m_field, true);
        bool ok = SUCCEEDED(device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, kQuad, sizeof(QuadVertex)));
        device->SetTexture(0, nullptr);
        device->SetTexture(1, nullptr);
        device->SetRenderTarget(0, target);
        if (target)
            target->Release();
        m_block->Apply();
        D3DLOCKED_RECT r{};
        ok = ok && SUCCEEDED(device->GetRenderTargetData(m_probe, m_probeCopy)) && SUCCEEDED(m_probeCopy->LockRect(&r, nullptr, D3DLOCK_READONLY));
        if (!ok)
            return false;
        const uint32_t p = *static_cast<const uint32_t*>(r.pBits);
        m_probeCopy->UnlockRect();
        rgb[0] = ((p >> 16) & 0xFF) / 255.0f;
        rgb[1] = ((p >> 8) & 0xFF) / 255.0f;
        rgb[2] = (p & 0xFF) / 255.0f;
        return true;
    }

    bool FogWallDevice::Probe(IDirect3DDevice9* device, UINT x, UINT y, float (&rgb)[3], bool& backBuffer)
    {
        backBuffer = false;
        if (!device || device != m_device || device->TestCooperativeLevel() != D3D_OK)
            return false;
        IDirect3DSurface9* target = nullptr;
        if (FAILED(device->GetRenderTarget(0, &target)) || !target)
            return false;
        IDirect3DSurface9* back = nullptr;
        if (SUCCEEDED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) {
            backBuffer = back == target;
            back->Release();
        }
        D3DSURFACE_DESC desc{};
        target->GetDesc(&desc);
        if (m_probe && m_probeFormat != desc.Format) {
            SafeRelease(m_probe);
            SafeRelease(m_probeCopy);
        }
        bool ok = (m_probe || SUCCEEDED(device->CreateRenderTarget(1, 1, desc.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &m_probe, nullptr))) &&
                  (m_probeCopy || SUCCEEDED(device->CreateOffscreenPlainSurface(1, 1, desc.Format, D3DPOOL_SYSTEMMEM, &m_probeCopy, nullptr)));
        m_probeFormat = desc.Format;
        if (ok && x < desc.Width && y < desc.Height) {
            const RECT from{static_cast<LONG>(x), static_cast<LONG>(y), static_cast<LONG>(x + 1), static_cast<LONG>(y + 1)};
            ok = SUCCEEDED(device->StretchRect(target, &from, m_probe, nullptr, D3DTEXF_NONE)) &&
                 SUCCEEDED(device->GetRenderTargetData(m_probe, m_probeCopy));
            D3DLOCKED_RECT r{};
            if (ok && (ok = SUCCEEDED(m_probeCopy->LockRect(&r, nullptr, D3DLOCK_READONLY)))) {
                const uint32_t p = *static_cast<const uint32_t*>(r.pBits);   // X8R8G8B8 / A8R8G8B8
                m_probeCopy->UnlockRect();
                rgb[0] = ((p >> 16) & 0xFF) / 255.0f;
                rgb[1] = ((p >> 8) & 0xFF) / 255.0f;
                rgb[2] = (p & 0xFF) / 255.0f;
                ok = desc.Format == D3DFMT_X8R8G8B8 || desc.Format == D3DFMT_A8R8G8B8;
            }
        } else {
            ok = false;
        }
        target->Release();
        return ok;
    }

    bool FogWallDevice::GpuTime(double& ms)
    {
        if (!m_timing || !m_begin || !m_end || !m_disjoint || !m_freq)
            return false;
        BOOL disjoint = TRUE;
        UINT64 a = 0, b = 0, freq = 0;
        if (m_disjoint->GetData(&disjoint, sizeof disjoint, 0) != S_OK || m_freq->GetData(&freq, sizeof freq, 0) != S_OK ||
            m_begin->GetData(&a, sizeof a, 0) != S_OK || m_end->GetData(&b, sizeof b, 0) != S_OK)
            return false;
        m_timing = false;
        if (disjoint || !freq || b < a)
            return false;
        ms = static_cast<double>(b - a) * 1000.0 / static_cast<double>(freq);
        return true;
    }

    void FogWallDevice::ReleaseDefault()
    {
        SafeRelease(m_block);
        SafeRelease(m_field);
        SafeRelease(m_begin);
        SafeRelease(m_end);
        SafeRelease(m_disjoint);
        SafeRelease(m_freq);
        SafeRelease(m_probe);
        SafeRelease(m_probeCopy);
        m_timing = false;
        m_fieldVersion = 0;
    }

    void FogWallDevice::Release()
    {
        ReleaseDefault();
        SafeRelease(m_vs);
        SafeRelease(m_ps);
        SafeRelease(m_decl);
        m_device = nullptr;
        m_broken = false;
        m_noTimer = false;
    }
}
