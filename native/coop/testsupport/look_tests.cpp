// Host tests only: the Ivalice picture on WARP or the machine's GPU.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>
#include <string.h>

#include "overlay/look.h"

namespace look = ilc::overlay::look;

namespace {

using create_fn = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT, const D3D_FEATURE_LEVEL*, UINT, UINT,
                                   ID3D11Device**, D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

template <typename T>
void drop(T*& p)
{
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

uint64_t stamp(ID3D11DeviceContext* c, ID3D11Query* q)
{
    uint64_t v = 0;
    while (c->GetData(q, &v, sizeof(v), 0) == S_FALSE) {
    }
    return v;
}

}  // namespace

extern "C" {

void ILCT_LookAttach(uint64_t image_base) { look::attach(static_cast<uintptr_t>(image_base)); }

// rgba: w x h picture, drawn over in place. Bit 0 of *state: the bound target, view, viewport and topology came back.
int32_t ILCT_LookDraw(uint8_t* rgba, uint32_t w, uint32_t h, uint32_t gpu, uint32_t rounds, uint32_t samples, double* gpu_us,
                      double* cpu_us, uint32_t* state)
{
    const HMODULE m = LoadLibraryW(L"d3d11.dll");
    const auto create = reinterpret_cast<create_fn>(reinterpret_cast<void*>(GetProcAddress(m, "D3D11CreateDevice")));
    ID3D11Device* d = nullptr;
    ID3D11DeviceContext* c = nullptr;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(create(nullptr, gpu != 0 ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1, D3D11_SDK_VERSION, &d,
                      nullptr, &c))) {
        return -1;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = samples;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ID3D11Texture2D *scene = nullptr, *other = nullptr, *back = nullptr;
    d->CreateTexture2D(&td, nullptr, &scene);
    td.SampleDesc.Count = 1;
    d->CreateTexture2D(&td, nullptr, &other);
    td.BindFlags = 0;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d->CreateTexture2D(&td, nullptr, &back);
    ID3D11RenderTargetView *rtv = nullptr, *rtv_now = nullptr;
    ID3D11ShaderResourceView *srv = nullptr, *srv_now = nullptr;
    d->CreateRenderTargetView(scene, nullptr, &rtv);
    d->CreateShaderResourceView(other, nullptr, &srv);
    const D3D11_VIEWPORT vp = {1.0f, 2.0f, 300.0f, 200.0f, 0.0f, 0.5f};
    c->OMSetRenderTargets(1, &rtv, nullptr);
    c->PSSetShaderResources(0, 1, &srv);
    c->RSSetViewports(1, &vp);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP);

    ID3D11Query *disjoint = nullptr, *from = nullptr, *to = nullptr;
    D3D11_QUERY_DESC qd = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
    d->CreateQuery(&qd, &disjoint);
    qd.Query = D3D11_QUERY_TIMESTAMP;
    d->CreateQuery(&qd, &from);
    d->CreateQuery(&qd, &to);
    LARGE_INTEGER hz, t0, t1;
    QueryPerformanceFrequency(&hz);
    int32_t r = 0;
    *gpu_us = *cpu_us = 1e9;
    for (uint32_t k = 0; k < rounds; ++k) {
        if (samples == 1) {
            c->UpdateSubresource(scene, 0, nullptr, rgba, w * 4, 0);
        }
        c->Begin(disjoint);
        c->End(from);
        QueryPerformanceCounter(&t0);
        r = look::draw(reinterpret_cast<uint64_t>(scene));
        QueryPerformanceCounter(&t1);
        c->End(to);
        c->End(disjoint);
        c->Flush();
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f = {};
        while (c->GetData(disjoint, &f, sizeof(f), 0) == S_FALSE) {
        }
        const double gpu_now = static_cast<double>(stamp(c, to) - stamp(c, from)) * 1e6 / static_cast<double>(f.Frequency);
        const double cpu_now = static_cast<double>(t1.QuadPart - t0.QuadPart) * 1e6 / static_cast<double>(hz.QuadPart);
        *gpu_us = gpu_now < *gpu_us ? gpu_now : *gpu_us;
        *cpu_us = cpu_now < *cpu_us ? cpu_now : *cpu_us;
    }
    D3D11_VIEWPORT vp_now = {};
    UINT n = 1;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    c->OMGetRenderTargets(1, &rtv_now, nullptr);
    c->PSGetShaderResources(0, 1, &srv_now);
    c->RSGetViewports(&n, &vp_now);
    c->IAGetPrimitiveTopology(&topology);
    *state = rtv_now == rtv && srv_now == srv && memcmp(&vp, &vp_now, sizeof(vp)) == 0 && topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
    D3D11_MAPPED_SUBRESOURCE map = {};
    if (samples == 1) {
        c->CopyResource(back, scene);
        if (SUCCEEDED(c->Map(back, 0, D3D11_MAP_READ, 0, &map))) {
            for (uint32_t y = 0; y < h; ++y) {
                memcpy(rgba + y * w * 4, static_cast<const uint8_t*>(map.pData) + y * map.RowPitch, w * 4);
            }
            c->Unmap(back, 0);
        }
    }
    drop(rtv_now);
    drop(srv_now);
    drop(disjoint);
    drop(from);
    drop(to);
    drop(srv);
    drop(rtv);
    drop(back);
    drop(other);
    drop(scene);
    drop(c);
    drop(d);
    return r;
}

}  // extern "C"
