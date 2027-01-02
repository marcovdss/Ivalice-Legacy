// See look.h. The game thread records one callback a frame; the draw runs on the render thread in the game's own order.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>

#include "overlay/backdrop.h"
#include "overlay/gpu.h"
#include "overlay/look.h"
#include "overlay/look_shaders.inc"
#include "patch/call_island.h"
#include "patch/patch_engine.h"
#include "runtime/guard.h"
#include "runtime/probe.h"

namespace ilc::overlay::look {
namespace {

constexpr uint32_t find_row(const char* id)
{
    for (uint32_t r = 0; r < patch::SITE_COUNT; ++r) {
        const char* a = patch::SITES[r].id;
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a == *b) {
            return r;
        }
    }
    return patch::SITE_COUNT;
}

constexpr uint32_t ROW = find_row("LK-01");
static_assert(ROW < patch::SITE_COUNT && patch::SITES[ROW].subsystem == ILC_SITE_SUBSYS_CORE &&
                  (patch::SITES[ROW].flags & ILC_SITE_FLAG_OPTIONAL) != 0 && patch::island::is_call_row(ROW) &&
                  patch::SITES[ROW].rva == facts::AFTER_PASS - facts::PINNED_BASE,
              "LK-01 is an optional CORE call row");

constexpr uint32_t MIN_W = 640;
constexpr uint32_t MIN_H = 360;
constexpr uint32_t GLOW_LINES = 192;   // look.hlsl has the same number
constexpr uint32_t GLOW_LEVELS = 3;    // 192, 96 and 48 lines
constexpr uint32_t COPY_MIPS = 5;

enum shader : uint32_t { PS_BRIGHT, PS_COPY, PS_NEAR_X, PS_NEAR_Y, PS_MID_X, PS_MID_Y, PS_FAR_X, PS_FAR_Y, PS_LOOK, SHADERS };
constexpr unsigned char VS[] = {ILC_LOOK_VS_BYTES};
constexpr unsigned char BRIGHT[] = {ILC_LOOK_BRIGHT_BYTES};
constexpr unsigned char COPY[] = {ILC_LOOK_COPY_BYTES};
constexpr unsigned char NEAR_X[] = {ILC_LOOK_NEAR_X_BYTES};
constexpr unsigned char NEAR_Y[] = {ILC_LOOK_NEAR_Y_BYTES};
constexpr unsigned char MID_X[] = {ILC_LOOK_MID_X_BYTES};
constexpr unsigned char MID_Y[] = {ILC_LOOK_MID_Y_BYTES};
constexpr unsigned char FAR_X[] = {ILC_LOOK_FAR_X_BYTES};
constexpr unsigned char FAR_Y[] = {ILC_LOOK_FAR_Y_BYTES};
constexpr unsigned char LOOK[] = {ILC_LOOK_LOOK_BYTES};
struct code {
    const unsigned char* bytes;
    SIZE_T size;
};
constexpr code PS[SHADERS] = {{BRIGHT, sizeof(BRIGHT)}, {COPY, sizeof(COPY)},   {NEAR_X, sizeof(NEAR_X)},
                              {NEAR_Y, sizeof(NEAR_Y)}, {MID_X, sizeof(MID_X)}, {MID_Y, sizeof(MID_Y)},
                              {FAR_X, sizeof(FAR_X)},   {FAR_Y, sizeof(FAR_Y)}, {LOOK, sizeof(LOOK)}};

struct target {
    ID3D11Texture2D* tex;
    ID3D11RenderTargetView* rtv;
    ID3D11ShaderResourceView* srv;
    uint32_t w, h;
};

struct resources {
    ID3D11Device* device;       // referenced, so a new device never has its address
    uint32_t w, h;
    DXGI_FORMAT format;
    bool failed;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps[SHADERS];
    ID3D11SamplerState* sampler;
    ID3D11RasterizerState* raster;
    ID3D11DepthStencilState* depth;
    ID3D11BlendState* write;    // colour only: the scene's alpha stays
    ID3D11BlendState* add;
    target copy;
    target glow[GLOW_LEVELS];
    target turn[GLOW_LEVELS];
};
resources g_res = {};          // render thread
counters g_counters = {};
uintptr_t g_base = facts::PINNED_BASE;
uint32_t g_frame = 0xFFFFFFFFu;   // game thread: the last frame recorded
volatile uint8_t g_choice = ILC_PICTURE_ORIGINAL;
volatile uint32_t g_dead = 0;

template <typename T>
void drop(T*& p)
{
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

void drop(target& t)
{
    drop(t.srv);
    drop(t.rtv);
    drop(t.tex);
}

void release_all()
{
    drop(g_res.vs);
    for (ID3D11PixelShader*& p : g_res.ps) {
        drop(p);
    }
    drop(g_res.sampler);
    drop(g_res.raster);
    drop(g_res.depth);
    drop(g_res.write);
    drop(g_res.add);
    drop(g_res.copy);
    for (uint32_t k = 0; k < GLOW_LEVELS; ++k) {
        drop(g_res.glow[k]);
        drop(g_res.turn[k]);
    }
    drop(g_res.device);
    g_res.failed = false;
}

bool make_target(ID3D11Device* d, uint32_t w, uint32_t h, DXGI_FORMAT format, uint32_t mips, target* t)
{
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w;
    td.Height = h;
    td.MipLevels = mips;
    td.ArraySize = 1;
    td.Format = format;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = mips > 1 ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    t->w = w;
    t->h = h;
    return SUCCEEDED(d->CreateTexture2D(&td, nullptr, &t->tex)) && SUCCEEDED(d->CreateRenderTargetView(t->tex, nullptr, &t->rtv)) &&
           SUCCEEDED(d->CreateShaderResourceView(t->tex, nullptr, &t->srv));
}

bool create(ID3D11Device* d, uint32_t w, uint32_t h, DXGI_FORMAT format)
{
    release_all();
    d->AddRef();
    g_res.device = d;
    g_res.w = w;
    g_res.h = h;
    g_res.format = format;
    g_res.failed = true;
    if (FAILED(d->CreateVertexShader(VS, sizeof(VS), nullptr, &g_res.vs))) {
        return false;
    }
    for (uint32_t k = 0; k < SHADERS; ++k) {
        if (FAILED(d->CreatePixelShader(PS[k].bytes, PS[k].size, nullptr, &g_res.ps[k]))) {
            return false;
        }
    }
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dd.FrontFace = {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS};
    dd.BackFace = dd.FrontFace;
    D3D11_BLEND_DESC bd = {};
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask =
        D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (FAILED(d->CreateSamplerState(&sd, &g_res.sampler)) || FAILED(d->CreateRasterizerState(&rd, &g_res.raster)) ||
        FAILED(d->CreateDepthStencilState(&dd, &g_res.depth)) || FAILED(d->CreateBlendState(&bd, &g_res.write))) {
        return false;
    }
    bd.RenderTarget[0].BlendEnable = TRUE;
    if (FAILED(d->CreateBlendState(&bd, &g_res.add)) || !make_target(d, w, h, format, COPY_MIPS, &g_res.copy)) {
        return false;
    }
    const uint32_t wide = (w * GLOW_LINES / h + 3) & ~3u;
    for (uint32_t k = 0; k < GLOW_LEVELS; ++k) {
        if (!make_target(d, wide >> k, GLOW_LINES >> k, DXGI_FORMAT_R11G11B10_FLOAT, 1, &g_res.glow[k]) ||
            !make_target(d, wide >> k, GLOW_LINES >> k, DXGI_FORMAT_R11G11B10_FLOAT, 1, &g_res.turn[k])) {
            return false;
        }
    }
    g_res.failed = false;
    return true;
}

// The target first: a view of a texture still bound as the target would be set to null.
void pass(ID3D11DeviceContext* c, ID3D11RenderTargetView* to, uint32_t w, uint32_t h, shader s, ID3D11ShaderResourceView* from,
          ID3D11ShaderResourceView* glow = nullptr, ID3D11BlendState* blend = nullptr)
{
    const FLOAT factor[4] = {};
    const D3D11_VIEWPORT vp = {0.0f, 0.0f, static_cast<FLOAT>(w), static_cast<FLOAT>(h), 0.0f, 1.0f};
    ID3D11ShaderResourceView* const views[2] = {from, glow};
    c->OMSetRenderTargetsAndUnorderedAccessViews(1, &to, nullptr, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    c->OMSetBlendState(blend != nullptr ? blend : g_res.write, factor, 0xFFFFFFFFu);
    c->RSSetViewports(1, &vp);
    c->PSSetShader(g_res.ps[s], nullptr, 0);
    c->PSSetShaderResources(0, 2, views);
    c->Draw(3, 0);
}

void run(ID3D11DeviceContext* c, ID3D11Texture2D* scene, ID3D11RenderTargetView* to)
{
    resources& r = g_res;
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->VSSetShader(r.vs, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0);
    c->HSSetShader(nullptr, nullptr, 0);
    c->DSSetShader(nullptr, nullptr, 0);
    c->PSSetSamplers(0, 1, &r.sampler);
    c->RSSetState(r.raster);
    c->OMSetDepthStencilState(r.depth, 0);
    c->CopySubresourceRegion(r.copy.tex, 0, 0, 0, 0, scene, 0, nullptr);
    c->GenerateMips(r.copy.srv);
    constexpr shader BLUR[GLOW_LEVELS][2] = {{PS_NEAR_X, PS_NEAR_Y}, {PS_MID_X, PS_MID_Y}, {PS_FAR_X, PS_FAR_Y}};
    for (uint32_t k = 0; k < GLOW_LEVELS; ++k) {
        const target& g = r.glow[k];
        pass(c, g.rtv, g.w, g.h, k == 0 ? PS_BRIGHT : PS_COPY, k == 0 ? r.copy.srv : r.glow[k - 1].srv);
        pass(c, r.turn[k].rtv, g.w, g.h, BLUR[k][0], g.srv);
        pass(c, g.rtv, g.w, g.h, BLUR[k][1], r.turn[k].srv);
    }
    for (uint32_t k = GLOW_LEVELS - 1; k != 0; --k) {
        pass(c, r.glow[k - 1].rtv, r.glow[k - 1].w, r.glow[k - 1].h, PS_COPY, r.glow[k].srv, nullptr, r.add);
    }
    pass(c, to, r.w, r.h, PS_LOOK, r.copy.srv, r.glow[0].srv);
}

int32_t draw_on(ID3D11Device* d, ID3D11Texture2D* scene)
{
    D3D11_TEXTURE2D_DESC td = {};
    scene->GetDesc(&td);
    g_counters.w = td.Width;
    g_counters.h = td.Height;
    g_counters.format = td.Format;
    g_counters.samples = td.SampleDesc.Count;
    if (td.Width < MIN_W || td.Height < MIN_H || td.SampleDesc.Count != 1 || td.ArraySize != 1 ||
        (td.BindFlags & D3D11_BIND_RENDER_TARGET) == 0 ||
        (td.Format != DXGI_FORMAT_R8G8B8A8_UNORM && td.Format != DXGI_FORMAT_B8G8R8A8_UNORM && td.Format != DXGI_FORMAT_R10G10B10A2_UNORM)) {
        return BAD_TEXTURE;
    }
    if (d->GetDeviceRemovedReason() != S_OK) {
        return DEVICE_REMOVED;
    }
    const bool same = g_res.device == d && g_res.w == td.Width && g_res.h == td.Height && g_res.format == td.Format;
    if (same ? g_res.failed : !create(d, td.Width, td.Height, td.Format)) {
        return CREATE_FAILED;
    }
    ID3D11RenderTargetView* to = nullptr;
    if (FAILED(d->CreateRenderTargetView(scene, nullptr, &to)) || to == nullptr) {
        return CREATE_FAILED;
    }
    ID3D11DeviceContext* c = nullptr;
    d->GetImmediateContext(&c);
    gpu::save_state(c);
    run(c, scene, to);
    gpu::restore_state();
    c->Release();
    to->Release();
    return DRAWN;
}

struct job {
    uint64_t handle;
    int32_t result;
};

void run_job(void* arg)
{
    job* const j = static_cast<job*>(arg);
    namespace bf = backdrop::facts;
    uint64_t texture = 0;
    uint64_t resource = 0;
    uint8_t invalid = 1;
    if (!load_game(&invalid, reinterpret_cast<const void*>(j->handle + bf::HANDLE_INVALID), sizeof(invalid)) || invalid != 0 ||
        !load_game(&texture, reinterpret_cast<const void*>(j->handle + bf::HANDLE_TEXTURE), sizeof(texture)) || texture == 0 ||
        !load_game(&resource, reinterpret_cast<const void*>(texture + bf::TEX_RESOURCE), sizeof(resource)) ||
        !backdrop::is_d3d11_object(resource)) {
        return;
    }
    j->result = draw(resource);
}

void run_restore(void*) { gpu::restore_state(); }

void on_packet(void* packet)
{
    if (__atomic_load_n(&g_dead, __ATOMIC_RELAXED) != 0) {
        return;
    }
    job j = {*reinterpret_cast<const uint64_t*>(static_cast<const uint8_t*>(packet) + facts::PACKET_DATA), NO_TEXTURE};
    const int32_t r = guard::call_picture(run_job, &j);
    if (r == guard::FAULTED) {
        guard::call_picture(run_restore, nullptr);
        __atomic_store_n(&g_dead, 1u, __ATOMIC_RELAXED);
        j.result = FAULTED;
    } else if (r != guard::RETURNED) {
        j.result = BUSY;
    }
    if (j.result == DRAWN) {
        __atomic_add_fetch(&g_counters.drawn, 1, __ATOMIC_RELAXED);
    } else {
        g_counters.last = static_cast<uint32_t>(j.result);
        __atomic_add_fetch(&g_counters.missed, 1, __ATOMIC_RELAXED);
    }
}

template <typename T>
bool load(uint64_t at, T* out)
{
    return load_game(out, reinterpret_cast<const void*>(at), sizeof(T));
}

// The UI runs the pass again in the same frame: only the first one is the bare scene.
int32_t after_pass(patch::ctx* c, uint32_t)
{
    namespace lf = facts;
    const uint64_t scene = c->rcx;
    uint32_t frame = 0, screen = 0, other = 0;
    uint64_t sink = 0, handle = 0;
    uint8_t capture = 1;
    if (__atomic_load_n(&g_dead, __ATOMIC_RELAXED) != 0 || !guard::ready() ||
        !load(lf::FRAME_INDEX - lf::PINNED_BASE + g_base, &frame) || frame == g_frame || !load(scene + lf::SCENE_SCREEN, &screen) ||
        screen > 1 || !load(scene + lf::SCENE_OTHER, &other) || other == 1 || !load(scene + lf::SCENE_CAPTURE, &capture) ||
        capture != 0 || !load(scene + lf::SCENE_INTERFACE, &sink) || sink == 0 ||
        !load(scene + lf::SCENE_COLOUR + 8ull * screen, &handle) || handle == 0) {
        return patch::RUN_ORIGINAL;
    }
    g_frame = frame;
    using record_fn = uint32_t (*)(uint64_t, void (*)(void*), uint64_t);
    reinterpret_cast<record_fn>(lf::RECORD_CALLBACK - lf::PINNED_BASE + g_base)(sink, on_packet, handle);
    __atomic_add_fetch(&g_counters.recorded, 1, __ATOMIC_RELAXED);
    return patch::RUN_ORIGINAL;
}

}  // namespace

void attach(uintptr_t image_base)
{
    g_base = image_base;
    patch::set_site_armed(ROW, false);
    patch::set_pinned(ROW, true);
    patch::set_handler(ROW, after_pass);
}

void configure_from_settings(const ilc_settings& s)
{
    __atomic_store_n(&g_choice, s.picture, __ATOMIC_RELAXED);
    patch::set_site_armed(ROW, s.picture == ILC_PICTURE_IVALICE);
}

uint8_t choice() { return __atomic_load_n(&g_choice, __ATOMIC_RELAXED); }

const counters* stats() { return &g_counters; }

int32_t draw(uint64_t resource)
{
    ID3D11Texture2D* scene = nullptr;
    if (resource == 0 || FAILED(reinterpret_cast<IUnknown*>(resource)->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&scene))) ||
        scene == nullptr) {
        return NO_TEXTURE;
    }
    ID3D11Device* d = nullptr;
    scene->GetDevice(&d);
    const int32_t r = draw_on(d, scene);
    drop(d);
    scene->Release();
    return r;
}

}  // namespace ilc::overlay::look
