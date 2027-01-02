// D3D11 side (see gpu.h). Render thread only (the OV-01 handler), inside the guard.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <d3d11.h>
#include <stddef.h>

#include "overlay/font.h"
#include "overlay/gpu.h"
#include "overlay/icons.h"
#include "overlay/shaders.inc"
#include "overlay/theme.h"
#include "runtime/probe.h"

namespace ilc::overlay::gpu {
namespace {

// The creation call's out-parameters (0x625a64, OV-V3).
constexpr uint32_t RENDERER_DEVICE = 0x108;
constexpr uint32_t RENDERER_CONTEXT = 0x110;
constexpr uint32_t RENDERER_SWAP = 0x118;
constexpr uint32_t MIN_W = 640;
constexpr uint32_t MIN_H = 360;
constexpr uint32_t CLASS_INSTANCES = 256;   // the most class instances a stage can have bound

constexpr unsigned char VS_BYTES[] = {ILC_OVERLAY_VS_BYTES};
constexpr unsigned char PS_BYTES[] = {ILC_OVERLAY_PS_BYTES};
static_assert(sizeof(VS_BYTES) == ILC_OVERLAY_VS_SIZE && sizeof(PS_BYTES) == ILC_OVERLAY_PS_SIZE, "shaders.inc");

static_assert(offsetof(vertex, x) == 0 && offsetof(vertex, u) == 8 && offsetof(vertex, p) == 16 &&
                  offsetof(vertex, c0) == 32 && offsetof(vertex, c1) == 36 && offsetof(vertex, mode) == 40,
              "the input layout below");

volatile uint32_t g_fault = 0;   // host tests: 1 the restore drill, 2 a device that cannot be set up

template <typename T>
void drop(T*& p)
{
    if (p != nullptr) {
        p->Release();
        p = nullptr;
    }
}

struct resources {
    ID3D11Device* device;              // not counted: every object below holds it
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11InputLayout* layout;
    ID3D11Buffer* vb;
    ID3D11Texture2D* atlas;
    ID3D11ShaderResourceView* srv;
    ID3D11SamplerState* sampler;
    ID3D11BlendState* blend;
    ID3D11RasterizerState* raster;
    ID3D11DepthStencilState* depth;
    uint32_t ready;
    uint32_t failed;
    uint32_t atlas_gen;               // the theme atlas generation the texture holds
    uint32_t atlas_failed_gen;        // a generation whose texture could not be created (not tried again)
    ID3D11Texture2D* icons;           // the status icon set's texture (t1), or none
    ID3D11ShaderResourceView* icons_srv;
    uint32_t icons_id;                // the icons::set_id it holds (0 none)
    uint32_t icons_failed;            // bit per set id whose texture could not be made (not tried again)
    ID3D11Texture2D* picture;
    ID3D11ShaderResourceView* picture_srv;
    uint32_t picture_failed;
};
resources g_res = {};
uint64_t g_pair_device = 0;   // the renderer's device and swap chain last proven to belong together
uint64_t g_pair_swap = 0;
uint64_t g_pair_context = 0;
volatile uint64_t g_frame_size = 0;
status_view g_status = {};

void release_all()
{
    drop(g_res.depth);
    drop(g_res.raster);
    drop(g_res.blend);
    drop(g_res.sampler);
    drop(g_res.picture_srv);
    drop(g_res.picture);
    g_res.picture_failed = 0;
    drop(g_res.icons_srv);
    drop(g_res.icons);
    drop(g_res.srv);
    drop(g_res.atlas);
    drop(g_res.vb);
    drop(g_res.layout);
    drop(g_res.ps);
    drop(g_res.vs);
    if (g_res.failed != 0 && g_res.device != nullptr) {
        g_res.device->Release();
    }
    g_res.device = nullptr;
    g_res.ready = 0;
    g_res.failed = 0;
    g_res.atlas_gen = 0;
    g_res.atlas_failed_gen = 0;
    g_res.icons_id = 0;
    g_res.icons_failed = 0;
}

// Final for that device: a reference is held, so a new device never gets its address and is not taken for it.
bool fail(uint32_t object, HRESULT hr)
{
    ID3D11Device* const d = g_res.device;
    release_all();
    d->AddRef();
    g_res.device = d;
    g_res.failed = 1;
    g_status.failed_object = object;
    g_status.failed_hr = static_cast<int32_t>(hr);
    g_status.ready = 0;
    return false;
}

// Immutable R8 texture and view, both or neither.
HRESULT make_atlas(ID3D11Device* d, ID3D11Texture2D** tex, ID3D11ShaderResourceView** srv)
{
    *tex = nullptr;
    *srv = nullptr;
    const uint8_t* bytes = theme::atlas_bytes();
    if (bytes == nullptr || font::atlas_w() == 0 || font::atlas_h() == 0) {
        return E_FAIL;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = font::atlas_w();
    td.Height = font::atlas_h();
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = bytes;
    init.SysMemPitch = font::atlas_w();
    HRESULT hr = d->CreateTexture2D(&td, &init, tex);
    if (FAILED(hr) || *tex == nullptr) {
        *tex = nullptr;
        return FAILED(hr) ? hr : E_FAIL;
    }
    hr = d->CreateShaderResourceView(*tex, nullptr, srv);
    if (FAILED(hr) || *srv == nullptr) {
        drop(*tex);
        *srv = nullptr;
        return FAILED(hr) ? hr : E_FAIL;
    }
    return S_OK;
}

// A failed texture is reported to the theme module (which falls back to the default) and that generation is not
// retried; nothing draws meanwhile.
bool refresh_atlas(ID3D11Device* d)
{
    const uint32_t gen = theme::atlas_generation();
    if (gen == g_res.atlas_gen && g_res.srv != nullptr) {
        return true;
    }
    if (gen == g_res.atlas_failed_gen) {
        return false;
    }
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    if (FAILED(make_atlas(d, &tex, &srv))) {
        g_res.atlas_failed_gen = gen;
        theme::note_atlas_failed();
        return false;
    }
    drop(g_res.srv);
    drop(g_res.atlas);
    g_res.atlas = tex;
    g_res.srv = srv;
    g_res.atlas_gen = gen;
    return true;
}

uint32_t g_want_icons = 0;   // render thread: the set this frame draws with (want_icons)

// Both or neither. A failed set is reported once (the co-op thread drops it from the chain) and draws nothing.
void refresh_icons(ID3D11Device* d)
{
    const uint32_t id = g_want_icons;
    if (id == g_res.icons_id && (id == 0 || g_res.icons_srv != nullptr)) {
        return;
    }
    drop(g_res.icons_srv);
    drop(g_res.icons);
    g_res.icons_id = 0;
    const icons::set* s = icons::get(id);
    if (s == nullptr || s->rgba == nullptr || (g_res.icons_failed & (1u << id)) != 0) {
        return;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = s->w;
    td.Height = s->h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init = {};
    init.pSysMem = s->rgba;
    init.SysMemPitch = s->w * 4;
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    HRESULT hr = d->CreateTexture2D(&td, &init, &tex);
    if (SUCCEEDED(hr) && tex != nullptr) {
        hr = d->CreateShaderResourceView(tex, nullptr, &srv);
    }
    if (FAILED(hr) || tex == nullptr || srv == nullptr) {
        drop(srv);
        drop(tex);
        g_res.icons_failed |= 1u << id;
        icons::note_texture_failed(id);
        return;
    }
    g_res.icons = tex;
    g_res.icons_srv = srv;
    g_res.icons_id = id;
}

const picture* g_want_picture = nullptr;   // render thread, for one frame

void refresh_picture(ID3D11Device* d)
{
    constexpr uint32_t LEVELS_MAX = 8;
    const picture* const p = g_want_picture;
    g_want_picture = nullptr;
    if (p == nullptr || p->levels == 0 || p->levels > LEVELS_MAX) {
        drop(g_res.picture_srv);
        drop(g_res.picture);
        return;
    }
    if (g_res.picture_srv != nullptr || g_res.picture_failed != 0) {
        return;
    }
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = p->w;
    td.Height = p->h;
    td.MipLevels = p->levels;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init[LEVELS_MAX] = {};
    for (uint32_t k = 0; k < p->levels; ++k) {
        init[k].pSysMem = p->level[k];
        init[k].SysMemPitch = (p->w >> k) * 4;
    }
    if (FAILED(d->CreateTexture2D(&td, init, &g_res.picture)) || g_res.picture == nullptr ||
        FAILED(d->CreateShaderResourceView(g_res.picture, nullptr, &g_res.picture_srv)) || g_res.picture_srv == nullptr) {
        drop(g_res.picture_srv);
        drop(g_res.picture);
        g_res.picture_failed = 1;
    }
}

bool create(ID3D11Device* d)
{
    release_all();
    g_res.device = d;
    g_status.device = reinterpret_cast<uint64_t>(d);
    if (__atomic_load_n(&g_fault, __ATOMIC_RELAXED) == 2) {
        return fail(OBJ_VS, E_FAIL);
    }
    if (theme::atlas_bytes() == nullptr) {
        return fail(OBJ_ATLAS_DATA, E_FAIL);
    }
    HRESULT hr = d->CreateVertexShader(VS_BYTES, sizeof(VS_BYTES), nullptr, &g_res.vs);
    if (FAILED(hr) || g_res.vs == nullptr) {
        return fail(OBJ_VS, hr);
    }
    hr = d->CreatePixelShader(PS_BYTES, sizeof(PS_BYTES), nullptr, &g_res.ps);
    if (FAILED(hr) || g_res.ps == nullptr) {
        return fail(OBJ_PS, hr);
    }
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 36, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    hr = d->CreateInputLayout(elements, sizeof(elements) / sizeof(elements[0]), VS_BYTES, sizeof(VS_BYTES),
                              &g_res.layout);
    if (FAILED(hr) || g_res.layout == nullptr) {
        return fail(OBJ_LAYOUT, hr);
    }
    D3D11_BUFFER_DESC bd = {};
    bd.ByteWidth = QUAD_CAP * 6 * sizeof(vertex);
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = d->CreateBuffer(&bd, nullptr, &g_res.vb);
    if (FAILED(hr) || g_res.vb == nullptr) {
        return fail(OBJ_VB, hr);
    }
    hr = make_atlas(d, &g_res.atlas, &g_res.srv);
    if (FAILED(hr)) {
        return fail(g_res.atlas == nullptr ? OBJ_ATLAS : OBJ_SRV, hr);
    }
    g_res.atlas_gen = theme::atlas_generation();
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxAnisotropy = 1;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    hr = d->CreateSamplerState(&sd, &g_res.sampler);
    if (FAILED(hr) || g_res.sampler == nullptr) {
        return fail(OBJ_SAMPLER, hr);
    }
    D3D11_BLEND_DESC bl = {};
    bl.RenderTarget[0].BlendEnable = TRUE;
    bl.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;               // premultiplied alpha
    bl.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bl.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    bl.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    bl.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = d->CreateBlendState(&bl, &g_res.blend);
    if (FAILED(hr) || g_res.blend == nullptr) {
        return fail(OBJ_BLEND, hr);
    }
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    hr = d->CreateRasterizerState(&rd, &g_res.raster);
    if (FAILED(hr) || g_res.raster == nullptr) {
        return fail(OBJ_RASTER, hr);
    }
    D3D11_DEPTH_STENCIL_DESC dd = {};
    dd.DepthEnable = FALSE;
    dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
    dd.StencilEnable = FALSE;
    dd.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    dd.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = dd.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
    dd.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
    dd.BackFace = dd.FrontFace;
    hr = d->CreateDepthStencilState(&dd, &g_res.depth);
    if (FAILED(hr) || g_res.depth == nullptr) {
        return fail(OBJ_DEPTH, hr);
    }
    g_res.ready = 1;
    g_status.ready = 1;
    g_status.failed_object = OBJ_NONE;
    g_status.failed_hr = 0;
    return true;
}

// ---- the state guard ----
struct saved_state {
    uint32_t valid;
    ID3D11DeviceContext* context;
    ID3D11InputLayout* layout;
    D3D11_PRIMITIVE_TOPOLOGY topology;
    ID3D11Buffer* vb;
    UINT vb_stride, vb_offset;
    ID3D11VertexShader* vs;
    ID3D11PixelShader* ps;
    ID3D11GeometryShader* gs;
    ID3D11HullShader* hs;
    ID3D11DomainShader* ds;
    UINT vs_n, ps_n, gs_n, hs_n, ds_n;
    ID3D11ClassInstance* vs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* ps_i[CLASS_INSTANCES];
    ID3D11ClassInstance* gs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* hs_i[CLASS_INSTANCES];
    ID3D11ClassInstance* ds_i[CLASS_INSTANCES];
    ID3D11ShaderResourceView* ps_srv[2];
    ID3D11SamplerState* ps_sampler;
    ID3D11RasterizerState* raster;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT viewport_n;
    D3D11_RECT scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
    UINT scissor_n;
    ID3D11BlendState* blend;
    FLOAT blend_factor[4];
    UINT sample_mask;
    ID3D11DepthStencilState* depth;
    UINT stencil_ref;
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ID3D11DepthStencilView* dsv;
};
saved_state g_saved = {};

// Host tests check that every bound slot is saved.
constexpr const char* SAVED[] = {"IA.layout", "IA.topology", "IA.vb0", "VS", "PS", "GS", "HS", "DS", "PS.srv0",
                                 "PS.srv1", "PS.sampler0", "RS.state", "RS.viewports", "RS.scissors", "OM.blend", "OM.depth",
                                 "OM.targets"};
constexpr const char* BOUND[] = {"IA.layout", "IA.topology", "IA.vb0", "VS", "PS", "GS", "HS", "DS", "PS.srv0",
                                 "PS.srv1", "PS.sampler0", "RS.state", "RS.viewports", "OM.blend", "OM.depth", "OM.targets"};

void release_instances(ID3D11ClassInstance** list, UINT n)
{
    for (UINT k = 0; k < n && k < CLASS_INSTANCES; ++k) {
        drop(list[k]);
    }
}

void save(ID3D11DeviceContext* c)
{
    saved_state& s = g_saved;
    s.context = c;
    c->IAGetInputLayout(&s.layout);
    c->IAGetPrimitiveTopology(&s.topology);
    c->IAGetVertexBuffers(0, 1, &s.vb, &s.vb_stride, &s.vb_offset);
    s.vs_n = s.ps_n = s.gs_n = s.hs_n = s.ds_n = CLASS_INSTANCES;
    c->VSGetShader(&s.vs, s.vs_i, &s.vs_n);
    c->PSGetShader(&s.ps, s.ps_i, &s.ps_n);
    c->GSGetShader(&s.gs, s.gs_i, &s.gs_n);
    c->HSGetShader(&s.hs, s.hs_i, &s.hs_n);
    c->DSGetShader(&s.ds, s.ds_i, &s.ds_n);
    c->PSGetShaderResources(0, 2, s.ps_srv);
    c->PSGetSamplers(0, 1, &s.ps_sampler);
    c->RSGetState(&s.raster);
    s.viewport_n = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetViewports(&s.viewport_n, s.viewports);
    s.scissor_n = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    c->RSGetScissorRects(&s.scissor_n, s.scissors);
    c->OMGetBlendState(&s.blend, s.blend_factor, &s.sample_mask);
    c->OMGetDepthStencilState(&s.depth, &s.stencil_ref);
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s.rtv, &s.dsv);
    s.valid = 1;
}

void restore()
{
    saved_state& s = g_saved;
    if (s.valid == 0 || s.context == nullptr) {
        return;
    }
    s.valid = 0;   // first: a fault inside the restore must not run it twice
    ID3D11DeviceContext* c = s.context;
    c->IASetInputLayout(s.layout);
    c->IASetPrimitiveTopology(s.topology);
    c->IASetVertexBuffers(0, 1, &s.vb, &s.vb_stride, &s.vb_offset);
    c->VSSetShader(s.vs, s.vs_n != 0 ? s.vs_i : nullptr, s.vs_n);
    c->PSSetShader(s.ps, s.ps_n != 0 ? s.ps_i : nullptr, s.ps_n);
    c->GSSetShader(s.gs, s.gs_n != 0 ? s.gs_i : nullptr, s.gs_n);
    c->HSSetShader(s.hs, s.hs_n != 0 ? s.hs_i : nullptr, s.hs_n);
    c->DSSetShader(s.ds, s.ds_n != 0 ? s.ds_i : nullptr, s.ds_n);
    c->PSSetSamplers(0, 1, &s.ps_sampler);
    c->RSSetState(s.raster);
    c->RSSetViewports(s.viewport_n, s.viewport_n != 0 ? s.viewports : nullptr);
    c->RSSetScissorRects(s.scissor_n, s.scissor_n != 0 ? s.scissors : nullptr);
    c->OMSetBlendState(s.blend, s.blend_factor, s.sample_mask);
    c->OMSetDepthStencilState(s.depth, s.stencil_ref);
    // UAVs are left alone (KEEP): the draw never touches them.
    UINT n = 0;
    for (UINT k = 0; k < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++k) {
        if (s.rtv[k] != nullptr) {
            n = k + 1;
        }
    }
    c->OMSetRenderTargetsAndUnorderedAccessViews(n, n != 0 ? s.rtv : nullptr, s.dsv, 0,
                                                 D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
    // After the targets: a view of the texture still bound as our target would be set to null.
    c->PSSetShaderResources(0, 2, s.ps_srv);
    drop(s.layout);
    drop(s.vb);
    drop(s.vs);
    drop(s.ps);
    drop(s.gs);
    drop(s.hs);
    drop(s.ds);
    release_instances(s.vs_i, s.vs_n);
    release_instances(s.ps_i, s.ps_n);
    release_instances(s.gs_i, s.gs_n);
    release_instances(s.hs_i, s.hs_n);
    release_instances(s.ds_i, s.ds_n);
    drop(s.ps_srv[0]);
    drop(s.ps_srv[1]);
    drop(s.ps_sampler);
    drop(s.raster);
    drop(s.blend);
    drop(s.depth);
    for (UINT k = 0; k < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++k) {
        drop(s.rtv[k]);
    }
    drop(s.dsv);
    s.context = nullptr;
}

void bind(ID3D11DeviceContext* c, ID3D11RenderTargetView* rtv, uint32_t w, uint32_t h)
{
    const UINT stride = sizeof(vertex);
    const UINT offset = 0;
    c->IASetInputLayout(g_res.layout);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->IASetVertexBuffers(0, 1, &g_res.vb, &stride, &offset);
    c->VSSetShader(g_res.vs, nullptr, 0);
    c->PSSetShader(g_res.ps, nullptr, 0);
    c->GSSetShader(nullptr, nullptr, 0);
    c->HSSetShader(nullptr, nullptr, 0);
    c->DSSetShader(nullptr, nullptr, 0);
    // t1 null: SPRITE samples 0.
    ID3D11ShaderResourceView* const views[2] = {g_res.srv, g_res.picture_srv != nullptr ? g_res.picture_srv : g_res.icons_srv};
    c->PSSetShaderResources(0, 2, views);
    c->PSSetSamplers(0, 1, &g_res.sampler);
    c->RSSetState(g_res.raster);
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<FLOAT>(w);
    vp.Height = static_cast<FLOAT>(h);
    vp.MaxDepth = 1.0f;
    c->RSSetViewports(1, &vp);
    const FLOAT factor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    c->OMSetBlendState(g_res.blend, factor, 0xFFFFFFFFu);
    c->OMSetDepthStencilState(g_res.depth, 0);
    c->OMSetRenderTargetsAndUnorderedAccessViews(1, &rtv, nullptr, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr,
                                                 nullptr);
}

bool format_ok(uint32_t f)
{
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
    case DXGI_FORMAT_B8G8R8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
    case DXGI_FORMAT_R10G10B10A2_UNORM:
    case DXGI_FORMAT_R16G16B16A16_FLOAT:
        return true;
    default:
        return false;
    }
}

template <typename T>
bool field(uint64_t renderer, uint32_t offset, T** out)
{
    uint64_t v = 0;
    if (!load_game(&v, reinterpret_cast<const void*>(renderer + offset), sizeof(v)) || v == 0) {
        return false;
    }
    *out = reinterpret_cast<T*>(v);
    return true;
}

// The swap chain's device must be the renderer's, and the context its immediate context.
bool pair_ok(ID3D11Device* d, ID3D11DeviceContext* c, IDXGISwapChain* sc)
{
    const uint64_t dv = reinterpret_cast<uint64_t>(d);
    const uint64_t sv = reinterpret_cast<uint64_t>(sc);
    const uint64_t cv = reinterpret_cast<uint64_t>(c);
    if (dv == g_pair_device && sv == g_pair_swap && cv == g_pair_context) {
        return true;
    }
    ID3D11Device* owner = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), reinterpret_cast<void**>(&owner))) || owner == nullptr) {
        return false;
    }
    const bool same = owner == d;
    owner->Release();
    ID3D11DeviceContext* immediate = nullptr;
    d->GetImmediateContext(&immediate);
    const bool ours = immediate == c;
    drop(immediate);
    if (!same || !ours) {
        return false;
    }
    g_pair_device = dv;
    g_pair_swap = sv;
    g_pair_context = cv;
    return true;
}

}  // namespace

void want_icons(uint32_t set_id)
{
    g_want_icons = set_id < icons::SET_COUNT ? set_id : 0u;
}

bool icons_ready(uint32_t set_id)
{
    return set_id != 0 && set_id == g_res.icons_id && g_res.icons_srv != nullptr;
}

void want_picture(const picture* p)
{
    g_want_picture = p;
}

bool picture_ready()
{
    return g_res.picture_srv != nullptr;
}

bool prepare_atlas()
{
    // Host tests, or an attach before the boot's theme step, get the built-in default here. Never on the render thread.
    if (theme::atlas_bytes() == nullptr) {
        theme::attach(nullptr);
    }
    return theme::atlas_bytes() != nullptr;
}

int32_t frame(uint64_t renderer, const batch& b, frame_info* info)
{
    if (info != nullptr) {
        *info = frame_info{};
    }
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    IDXGISwapChain* swap = nullptr;
    if (renderer == 0 || !field(renderer, RENDERER_DEVICE, &device) || !field(renderer, RENDERER_CONTEXT, &context) ||
        !field(renderer, RENDERER_SWAP, &swap)) {
        return NO_RENDERER;
    }
    if (!pair_ok(device, context, swap)) {
        return MISMATCH;
    }
    if (g_res.device != device || (g_res.ready == 0 && g_res.failed == 0)) {
        if (!create(device)) {
            return CREATE_FAILED;
        }
    }
    if (g_res.failed != 0 || g_res.ready == 0) {
        return CREATE_FAILED;
    }
    if (device->GetDeviceRemovedReason() != S_OK) {
        return DEVICE_REMOVED;
    }
    if (!refresh_atlas(device)) {
        return CREATE_FAILED;   // not final: the next theme (the default) gets a new texture
    }
    refresh_icons(device);
    refresh_picture(device);
    if (b.count() == 0) {
        return READY;
    }
    ID3D11Texture2D* back = nullptr;
    if (FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || back == nullptr) {
        return NO_BACK_BUFFER;
    }
    D3D11_TEXTURE2D_DESC td = {};
    back->GetDesc(&td);
    g_status.last_w = td.Width;
    g_status.last_h = td.Height;
    g_status.last_format = td.Format;
    __atomic_store_n(&g_frame_size, static_cast<uint64_t>(td.Width) << 32 | td.Height, __ATOMIC_RELAXED);
    if (info != nullptr) {
        info->w = td.Width;
        info->h = td.Height;
        info->format = td.Format;
        info->samples = td.SampleDesc.Count;
    }
    if (td.Width < MIN_W || td.Height < MIN_H || !format_ok(td.Format)) {
        back->Release();
        return BAD_BACK_BUFFER;
    }
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(device->CreateRenderTargetView(back, nullptr, &rtv)) || rtv == nullptr) {
        back->Release();
        return RTV_FAILED;
    }
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(context->Map(g_res.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || mapped.pData == nullptr) {
        rtv->Release();
        back->Release();
        return MAP_FAILED;
    }
    const space s = make_space(td.Width, td.Height);
    vertex* v = static_cast<vertex*>(mapped.pData);
    uint32_t quads = 0;
    for (uint32_t k = 0; k < b.count() && k < QUAD_CAP; ++k) {
        expand(b.at(k), s, v + 6 * quads);
        ++quads;
    }
    context->Unmap(g_res.vb, 0);
    save(context);
    bind(context, rtv, td.Width, td.Height);
    if (__atomic_exchange_n(&g_fault, 0u, __ATOMIC_RELAXED) == 1) {
        asm volatile("movq 8, %%rax" : : : "rax", "memory");   // the restore drill (host tests): a load from address 8
    }
    context->Draw(quads * 6, 0);
    restore();
    rtv->Release();
    back->Release();
    if (info != nullptr) {
        info->quads = quads;
    }
    return DRAWN;
}

int32_t draw_into(uint64_t renderer, uint64_t resource, uint32_t w, uint32_t h, uint32_t clear, const batch& b,
                  target_info* info)
{
    *info = target_info{};
    ID3D11Device* device = nullptr;
    ID3D11DeviceContext* context = nullptr;
    if (renderer == 0 || resource == 0 || !field(renderer, RENDERER_DEVICE, &device) ||
        !field(renderer, RENDERER_CONTEXT, &context)) {
        return NO_RENDERER;
    }
    if (g_res.device != device || g_res.ready == 0 || g_res.failed != 0) {
        return CREATE_FAILED;
    }
    ID3D11Texture2D* tex = nullptr;
    IUnknown* unknown = reinterpret_cast<IUnknown*>(resource);
    if (FAILED(unknown->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&tex))) || tex == nullptr) {
        return TARGET_QUERY;
    }
    D3D11_TEXTURE2D_DESC td = {};
    tex->GetDesc(&td);
    info->w = td.Width;
    info->h = td.Height;
    info->format = td.Format;
    info->samples = td.SampleDesc.Count;
    info->bind = td.BindFlags;
    ID3D11Device* owner = nullptr;
    tex->GetDevice(&owner);
    const bool same = owner == device;
    drop(owner);
    if (!same) {
        tex->Release();
        return TARGET_DEVICE;
    }
    if (td.Width != w || td.Height != h || td.Width < MIN_W || td.Height < MIN_H || td.SampleDesc.Count != 1 ||
        td.ArraySize != 1 || td.MipLevels < 1 || (td.BindFlags & D3D11_BIND_RENDER_TARGET) == 0 || !format_ok(td.Format)) {
        tex->Release();
        return TARGET_DESC;
    }
    ID3D11RenderTargetView* rtv = nullptr;
    if (FAILED(device->CreateRenderTargetView(tex, nullptr, &rtv)) || rtv == nullptr) {
        tex->Release();
        return RTV_FAILED;
    }
    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if (FAILED(context->Map(g_res.vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped)) || mapped.pData == nullptr) {
        rtv->Release();
        tex->Release();
        return MAP_FAILED;
    }
    const space s = make_space(td.Width, td.Height);
    vertex* v = static_cast<vertex*>(mapped.pData);
    uint32_t quads = 0;
    for (uint32_t k = 0; k < b.count() && k < QUAD_CAP; ++k) {
        expand(b.at(k), s, v + 6 * quads);
        ++quads;
    }
    context->Unmap(g_res.vb, 0);
    save(context);
    const FLOAT colour[4] = {static_cast<FLOAT>(clear & 0xFFu) / 255.0f, static_cast<FLOAT>(clear >> 8 & 0xFFu) / 255.0f,
                             static_cast<FLOAT>(clear >> 16 & 0xFFu) / 255.0f, static_cast<FLOAT>(clear >> 24) / 255.0f};
    context->ClearRenderTargetView(rtv, colour);
    bind(context, rtv, td.Width, td.Height);
    context->Draw(quads * 6, 0);
    restore();
    rtv->Release();
    tex->Release();
    return DRAWN;
}

void restore_after_fault()
{
    restore();
}

void save_state(ID3D11DeviceContext* c) { save(c); }

void restore_state() { restore(); }

status_view status()
{
    return g_status;
}

uint64_t frame_size()
{
    return __atomic_load_n(&g_frame_size, __ATOMIC_RELAXED);
}

const char* object_name(uint32_t id)
{
    switch (id) {
    case OBJ_VS: return "vertex shader";
    case OBJ_PS: return "pixel shader";
    case OBJ_LAYOUT: return "input layout";
    case OBJ_VB: return "vertex buffer";
    case OBJ_ATLAS: return "font atlas texture";
    case OBJ_SRV: return "font atlas view";
    case OBJ_SAMPLER: return "sampler";
    case OBJ_BLEND: return "blend state";
    case OBJ_RASTER: return "rasterizer state";
    case OBJ_DEPTH: return "depth-stencil state";
    case OBJ_ATLAS_DATA: return "font atlas data";
    case OBJ_ICONS: return "status icon texture";
    default: return "none";
    }
}

const char* result_name(int32_t r)
{
    switch (r) {
    case DRAWN: return "drawn";
    case READY: return "ready";
    case NO_RENDERER: return "no renderer";
    case MISMATCH: return "swap chain/device mismatch";
    case CREATE_FAILED: return "object creation failed";
    case DEVICE_REMOVED: return "device removed";
    case NO_BACK_BUFFER: return "no back buffer";
    case BAD_BACK_BUFFER: return "back buffer too small or unsupported format";
    case RTV_FAILED: return "render target view failed";
    case MAP_FAILED: return "vertex buffer map failed";
    case TARGET_QUERY: return "not a 2D texture";
    case TARGET_DESC: return "texture size, samples, bind flags or format do not fit";
    case TARGET_DEVICE: return "texture of another device";
    default: return "unknown";
    }
}

uint32_t test_saved_states(const char** out, uint32_t cap)
{
    uint32_t n = 0;
    for (const char* s : SAVED) {
        if (n < cap) {
            out[n] = s;
        }
        ++n;
    }
    return n;
}

uint32_t test_bound_states(const char** out, uint32_t cap)
{
    uint32_t n = 0;
    for (const char* s : BOUND) {
        if (n < cap) {
            out[n] = s;
        }
        ++n;
    }
    return n;
}

bool test_format_ok(uint32_t dxgi_format)
{
    return format_ok(dxgi_format);
}

void test_set_frame_size(uint32_t w, uint32_t h)
{
    __atomic_store_n(&g_frame_size, static_cast<uint64_t>(w) << 32 | h, __ATOMIC_RELAXED);
}

void test_set_fault(uint32_t where)
{
    __atomic_store_n(&g_fault, where, __ATOMIC_RELAXED);
}

}  // namespace ilc::overlay::gpu
