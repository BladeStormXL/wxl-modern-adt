// SPDX-License-Identifier: GPL-3.0-or-later
// The fog wall's own Direct3D 9 calls on a real hardware device (skipped, code 77, without one): its pass over a cleared
// target from a made-up depth, the pixels against the processor's march (fog/FogWallShape.cpp MarchRay, the same steps),
// every state it sets put back by the state block (CreateStateBlock, never BeginStateBlock: the device's Reset (16) and
// Present (17) vtable entries, where the core writes its detours, left as they were), and a Reset that succeeds once its
// default-pool objects are released.

#include "Check.hpp"
#include "draw/ProgramLibrary.hpp"
#include "fog/FogWallDevice.hpp"
#include "fog/FogWallShape.hpp"

#include <d3d9.h>
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
    using namespace test;
    using namespace wxl_modern_adt::fog;

    void Marker() {}

    constexpr UINT kW = 64, kH = 32;
    constexpr float kA = -2.0f, kB = 1.002f;   // projA, projB: z = a / (d - b)

    /// A depth texture: the left half at view depth `z`, the right half cleared (raw 1: the sky).
    IDirect3DTexture9* DepthOf(IDirect3DDevice9* dev, float z)
    {
        IDirect3DTexture9* t = nullptr;
        if (FAILED(dev->CreateTexture(kW, kH, 1, 0, D3DFMT_R32F, D3DPOOL_MANAGED, &t, nullptr)))
            return nullptr;
        D3DLOCKED_RECT r{};
        t->LockRect(0, &r, nullptr, 0);
        for (UINT y = 0; y < kH; ++y)
            for (UINT x = 0; x < kW; ++x)
                reinterpret_cast<float*>(static_cast<uint8_t*>(r.pBits) + y * r.Pitch)[x] = x < kW / 2 ? kB + kA / z : 1.0f;
        t->UnlockRect(0);
        return t;
    }

    bool ReadPixel(IDirect3DDevice9* dev, UINT x, UINT y, float (&rgb)[3])
    {
        IDirect3DSurface9* target = nullptr;
        IDirect3DSurface9* copy = nullptr;
        bool ok = SUCCEEDED(dev->GetRenderTarget(0, &target)) &&
                  SUCCEEDED(dev->CreateOffscreenPlainSurface(kW, kH, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &copy, nullptr)) &&
                  SUCCEEDED(dev->GetRenderTargetData(target, copy));
        if (ok) {
            D3DLOCKED_RECT r{};
            copy->LockRect(&r, nullptr, D3DLOCK_READONLY);
            const uint32_t p = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(r.pBits) + y * r.Pitch)[x];
            copy->UnlockRect();
            rgb[0] = ((p >> 16) & 0xFF) / 255.0f;
            rgb[1] = ((p >> 8) & 0xFF) / 255.0f;
            rgb[2] = (p & 0xFF) / 255.0f;
        }
        if (copy)
            copy->Release();
        if (target)
            target->Release();
        return ok;
    }

    float Frac(float x) { return x - std::floor(x); }

    // The view: x right -> world -y, y up -> world z, z forward -> world +x.
    constexpr float kToWorld[3][4] = {{0, -1, 0, 0}, {0, 0, 1, 0}, {1, 0, 0, 0}};

    /// The pixel's ray and length as the program makes them, then the processor's march.
    wall::March Expected(const wall::Field& field, const wall::Params& p, const float (&camera)[3], UINT px, UINT py, float z)
    {
        const float u = (px + 0.5f) / kW, v = (py + 0.5f) / kH;
        const float ray[3] = {u * 2 - 1, 1 - v * 2, 1};
        float dir[3];
        for (int i = 0; i < 3; ++i)
            dir[i] = ray[0] * kToWorld[0][i] + ray[1] * kToWorld[1][i] + ray[2] * kToWorld[2][i];
        const float k = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        for (float& c : dir)
            c /= k;
        const float length = z > 0.0f ? z * k : 1.0e9f;
        const float jitter = Frac(52.9829189f * Frac(px * 0.06711056f + py * 0.00583715f));
        return wall::MarchRay(field, p, camera, dir, length, jitter);
    }
}

int main()
{
    // The programs compiled as the module compiles them at start (no cache on disk, no progress window); the fog wall's
    // device code draws with nothing else.
    wxl_modern_adt::draw::programs::Options options;
    options.cache = false;
    options.progress = false;
    wxl_modern_adt::draw::programs::Keep(wxl_modern_adt::draw::programs::Build(options));
    if (!wxl_modern_adt::draw::programs::Ready(wxl_modern_adt::draw::programs::Feature::FogWall)) {
        std::printf("skip: the fog wall's programs did not compile (no d3dcompiler_47.dll)\n");
        return 77;
    }

    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) {
        std::printf("skip: no Direct3D 9\n");
        return 77;
    }
    HWND window = CreateWindowExA(0, "STATIC", "fog-wall-device-test", WS_OVERLAPPEDWINDOW, 0, 0, 320, 200, nullptr, nullptr, nullptr, nullptr);
    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth = kW;
    pp.BackBufferHeight = kH;
    pp.BackBufferFormat = D3DFMT_A8R8G8B8;
    pp.hDeviceWindow = window;
    pp.EnableAutoDepthStencil = TRUE;
    pp.AutoDepthStencilFormat = D3DFMT_D24S8;
    pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* dev = nullptr;
    if (!window || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE,
                                            &pp, &dev))) {
        std::printf("skip: no hardware device\n");
        return 77;
    }

    void** vtable = *reinterpret_cast<void***>(dev);
    void* const reset = vtable[16];
    void* const present = vtable[17];
    DWORD old = 0;
    VirtualProtect(&vtable[16], 2 * sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
    vtable[16] = reinterpret_cast<void*>(&Marker);
    vtable[17] = reinterpret_cast<void*>(&Marker);

    IDirect3DTexture9* clientTexture = nullptr;
    dev->CreateTexture(8, 8, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &clientTexture, nullptr);
    dev->SetTexture(1, clientTexture);
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_TRUE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    dev->SetSamplerState(1, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
    const float clientRow[4] = {7, 8, 9, 10};
    dev->SetPixelShaderConstantF(21, clientRow, 1);

    // The frontier: a circle of 500 yards at the origin; the camera 200 yards inside, 50 high, looking at it (+x).
    wall::Shape shape;
    shape.circles.push_back({0.0f, 0.0f, 500.0f});
    const wall::Params p;
    const wall::Field field = wall::Bake(shape, wall::BakeMargin(p), 8.0f, 1024);
    const std::vector<uint32_t> texels = wall::Texels(field, p.seaLevel);
    const float camera[3] = {300.0f, 0.0f, 50.0f};
    const float z = 40.0f;   // the left half's scene: 40 yards ahead, before the band (it starts 50 yards on)
    IDirect3DTexture9* depth = DepthOf(dev, z);

    device::WallPass pass;
    auto row = [&](int r, float a, float b, float c, float d) {
        pass.rows[r][0] = a, pass.rows[r][1] = b, pass.rows[r][2] = c, pass.rows[r][3] = d;
    };
    row(14, 0.0f, 1.0f, kA, kB);
    row(15, 1.0f, 1.0f, 1.0f / kW, 1.0f / kH);
    row(16, 0.0f, 0.0f, 1.0f, 1.0f);
    std::memcpy(pass.rows[17], kToWorld, sizeof kToWorld);
    row(20, camera[0], camera[1], camera[2], p.seaLevel);
    row(21, field.x0, field.y0, 1.0f / field.step, 1.0f / field.step);
    row(22, 1.0f / field.width, 1.0f / field.height, 2.0f * wall::kSpan, -wall::kSpan);
    row(23, p.inside, p.outside, p.density, p.reach);
    row(24, p.fullHeight, p.fadeHeight, wall::LeastStep(p), 0.0f);
    row(25, 0.0f, 1.0f, 0.0f, 1.0f);   // green, no record

    device::FogWallDevice gpu;
    const char* error = "";
    dev->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, 0xFF000000, 1.0f, 0);
    dev->BeginScene();
    const bool drawn = depth && gpu.Draw(dev, depth, pass, texels, field.width, field.height, 1, true, &error);
    dev->EndScene();
    if (!drawn)
        std::printf("     %s\n", error);
    Check(drawn, "the wall's pass draws over the target");

    // The sky's pixel (right half): the wall ahead, as the processor marches it. The scene's (left): nearer than the band.
    float rgb[3] = {};
    const UINT sx = kW * 3 / 4, sy = kH / 2, nx = kW / 4;
    const wall::March sky = Expected(field, p, camera, sx, sy, 0.0f);
    const float want = 1.0f - std::exp(-sky.depth);
    Check(ReadPixel(dev, sx, sy, rgb) && std::fabs(rgb[1] - want) < 0.02f && rgb[0] < 0.01f, "the sky's pixel: the wall's opacity, as the march gives it");
    std::printf("     sky pixel green %.3f, expected %.3f (depth %.2f, %d steps)\n", rgb[1], want, sky.depth, sky.steps);
    const wall::March inner = Expected(field, p, camera, nx, sy, z);
    Check(ReadPixel(dev, nx, sy, rgb) && rgb[1] < 0.01f && inner.depth < 1.0e-3f, "a scene nearer than the band is left as it is");

    // The camera past the frontier: everything but the nearest yards is fog.
    row(20, 560.0f, 0.0f, camera[2], p.seaLevel);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    dev->BeginScene();
    gpu.Draw(dev, depth, pass, texels, field.width, field.height, 1, false, &error);
    dev->EndScene();
    const float outside[3] = {560.0f, 0.0f, camera[2]};
    const float wantNear = 1.0f - std::exp(-Expected(field, p, outside, nx, sy, z).depth);
    Check(ReadPixel(dev, nx, sy, rgb) && std::fabs(rgb[1] - wantNear) < 0.02f && rgb[1] > 0.85f, "past the frontier, a scene 40 yards on is all but hidden");

    // The probe: the target's pixel read back, then the march's numbers for it drawn into the 1x1 target.
    float probed[3] = {}, numbers[3] = {};
    bool isBack = false;
    Check(gpu.Probe(dev, nx, sy, probed, isBack) && isBack && std::fabs(probed[1] - rgb[1]) < 0.01f, "the probe reads the back buffer's pixel");
    dev->BeginScene();
    const bool marched = gpu.ProbeMarch(dev, depth, pass, nx, sy, numbers);
    dev->EndScene();
    std::printf("     march probe: view depth %.1f yd, end %.1f yd, opacity %.3f\n", numbers[0] * 1000.0f, numbers[1] * p.reach, numbers[2]);
    Check(marched && std::fabs(numbers[0] * 1000.0f - z) < 4.5f && std::fabs(numbers[2] - wantNear) < 0.02f,
          "the march probe gives the pixel's scene depth and the wall's opacity");

    // The veil: the camera back deep inside, the whole screen the fog's colour.
    row(20, camera[0], camera[1], camera[2], p.seaLevel);
    row(27, 1.0f, 0.0f, 0.0f, 0.0f);
    dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
    dev->BeginScene();
    gpu.Draw(dev, depth, pass, texels, field.width, field.height, 1, false, &error);
    dev->EndScene();
    Check(ReadPixel(dev, nx, sy, rgb) && rgb[1] > 0.99f && rgb[0] < 0.01f, "the veil at 1 covers even a scene nearer than the band");
    row(27, 0.0f, 0.0f, 0.0f, 0.0f);

    // The "chunks" frontier's floors and layer: the wall low (30 yards whole, 50 to fade) over a floor 20 yards high, a layer
    // lying on the terrain past the frontier. A ray up steeply (the top row's sky) meets the frontier 200 yards on, high above
    // the wall's top: the sky stays open, as the processor marches it; the scene nearer than the band is left as it is.
    {
        wall::Params low = p;
        low.fullHeight = 30.0f;
        low.fadeHeight = 50.0f;
        wall::Field lifted = field;
        lifted.lift = true;
        lifted.floors.assign(lifted.values.size(), 20.0f);
        const std::vector<uint32_t> liftedTexels = wall::Texels(lifted, low.seaLevel);
        row(24, low.fullHeight, low.fadeHeight, wall::LeastStep(low), 0.0f);
        row(27, 0.0f, wall::kLayerStart, 2.0f * wall::kFloorSpan, -wall::kFloorSpan);
        dev->Clear(0, nullptr, D3DCLEAR_TARGET, 0xFF000000, 1.0f, 0);
        dev->BeginScene();
        const bool liftDrawn = gpu.Draw(dev, depth, pass, liftedTexels, lifted.width, lifted.height, 2, false, &error);
        dev->EndScene();
        const UINT ty = 2;
        const wall::March up = Expected(lifted, low, camera, sx, ty, 0.0f);
        wall::Field flat = lifted;
        flat.lift = false;
        const wall::March upFlat = Expected(flat, low, camera, sx, ty, 0.0f);
        const float wantUp = 1.0f - std::exp(-up.depth);
        Check(liftDrawn && ReadPixel(dev, sx, ty, rgb) && std::fabs(rgb[1] - wantUp) < 0.02f && rgb[1] < 0.9f,
              "with the layer, the sky high over the frontier stays open, as the march gives it");
        std::printf("     sky pixel over the layer green %.3f, expected %.3f (without the floors' layer %.3f)\n", rgb[1], wantUp, 1.0f - std::exp(-upFlat.depth));
        Check(std::fabs(upFlat.depth - up.depth) < 1.0e-4f, "over the floor the layer is the wall's own height: nothing climbs past it");
        Check(ReadPixel(dev, nx, sy, rgb) && rgb[1] < 0.01f, "the scene nearer than the band is still left as it is");
        row(24, p.fullHeight, p.fadeHeight, wall::LeastStep(p), 0.0f);
        row(27, 0.0f, 0.0f, 0.0f, 0.0f);
    }

    double ms = 0.0;
    bool timed = false;
    for (int i = 0; i < 100 && !timed; ++i) {
        timed = gpu.GpuTime(ms);
        if (!timed)
            Sleep(1);
    }
    std::printf("     GPU time %s %.4f ms\n", timed ? "read," : "not read (no timestamps on this device),", ms);

    DWORD zEnable = 0, blend = 0, write = 0, address = 0;
    dev->GetRenderState(D3DRS_ZENABLE, &zEnable);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &blend);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE, &write);
    dev->GetSamplerState(1, D3DSAMP_ADDRESSU, &address);
    IDirect3DBaseTexture9* on1 = nullptr;
    dev->GetTexture(1, &on1);
    float back[4] = {};
    dev->GetPixelShaderConstantF(21, back, 1);
    IDirect3DPixelShader9* ps = nullptr;
    dev->GetPixelShader(&ps);
    Check(zEnable == D3DZB_TRUE && blend == FALSE && write == 0xF && address == D3DTADDRESS_WRAP && on1 == clientTexture && back[0] == 7.0f &&
              back[3] == 10.0f && ps == nullptr,
          "afterwards every state, texture, shader and row is the client's again (the state block applied)");
    if (on1)
        on1->Release();
    if (ps)
        ps->Release();

    vtable = *reinterpret_cast<void***>(dev);
    Check(vtable[16] == reinterpret_cast<void*>(&Marker) && vtable[17] == reinterpret_cast<void*>(&Marker),
          "the device's Reset and Present entries (the core's detours) are left as they were: no BeginStateBlock");
    vtable[16] = reset;
    vtable[17] = present;
    VirtualProtect(&vtable[16], 2 * sizeof(void*), old, &old);

    gpu.ReleaseDefault();
    dev->SetTexture(1, nullptr);
    Check(!gpu.HasDefault() && SUCCEEDED(dev->Reset(&pp)), "the device resets once the field, the state block and the timers are released");
    dev->BeginScene();
    Check(gpu.Draw(dev, depth, pass, texels, field.width, field.height, 1, false, &error), "after the Reset the field is uploaded again and the pass draws");
    dev->EndScene();

    gpu.Release();
    if (depth)
        depth->Release();
    clientTexture->Release();
    dev->Release();
    d3d->Release();
    DestroyWindow(window);
    return Result();
}
