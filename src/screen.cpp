#include "screen.h"
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <cmath>
#include <cstring>
#include "vh.h"
#include "tvscreen.h"

float len(V3 a) { return std::sqrt(dot(a, a)); }
V3 norm(V3 a) { float l = len(a); return l > 1e-6f ? a * (1 / l) : V3{0, 0, 1}; }

Cam camFrom(V3 pos, V3 r, float fov) {
    const float k = 3.14159265f / 180, sx = sinf(r.x * k), cx = cosf(r.x * k), sy = sinf(r.y * k), cy = cosf(r.y * k), sz = sinf(r.z * k), cz = cosf(r.z * k);
    Cam c;
    c.pos = pos;
    c.fwd = {-sz * cx, cz * cx, sx};
    const V3 r0{cz, sz, 0}, u0 = cross(r0, c.fwd);
    c.right = r0 * cy - u0 * sy;
    c.up = u0 * cy + r0 * sy;
    c.tanHalf = tanf(fov * k / 2);
    return c;
}
V3 Tv::right() const {  // face à l'écran, la droite est up x n... vue du spectateur
    V3 r = cross(V3{0, 0, 1}, n);
    if (len(r) < 0.05f) r = {1, 0, 0};
    return norm(r);
}
V3 Tv::up() const { return norm(cross(n, right())); }
void cornersOf(const Tv& t, V3 o[4]) {
    const V3 r = t.right() * (t.w / 2), u = t.up() * (t.h / 2);
    o[0] = t.c - r + u, o[1] = t.c + r + u, o[2] = t.c - r - u, o[3] = t.c + r - u;
}
void project(const Cam& c, const V3 p[4], float o[16]) {
    for (int i = 0; i < 4; i++) {
        const V3 d = p[i] - c.pos;
        const float z = dot(d, c.fwd);
        o[i * 4] = dot(d, c.right) / c.tanHalf, o[i * 4 + 1] = dot(d, c.up) / c.tanHalf, o[i * 4 + 2] = z * 0.5f, o[i * 4 + 3] = z;
    }
}

static std::mutex g_mx;
static View g_view;
static ULONGLONG g_viewAt = 0;
static FrameP g_frame, g_uiFrame;
static std::atomic<int> g_drawn{0};
std::atomic<float> g_aspect{16 / 9.f};
void viewSet(const View& v) { std::lock_guard<std::mutex> l(g_mx); g_view = v, g_viewAt = GetTickCount64(); }
void viewFrame(FrameP f) { std::lock_guard<std::mutex> l(g_mx); g_frame = f; }
void viewUi(FrameP f) { std::lock_guard<std::mutex> l(g_mx); g_uiFrame = f; }
int screenDrawn() { return g_drawn; }

static const char kShader[] = R"(
cbuffer C : register(b0) { float4 p0; float4 p1; float4 p2; float4 p3; float4 k; float4 hole; };  // k : aspect, lumiere, lineaire, transparence
Texture2D<float4> pic : register(t0);
SamplerState smp : register(s0);
void VS(uint id : SV_VertexID, out float4 pos : SV_Position, out float2 uv : TEXCOORD0) {
  float r = (id == 1 || id == 3) ? 1.0f : 0.0f;
  float d = (id == 2 || id == 3) ? 1.0f : 0.0f;
  pos = lerp(lerp(p0, p1, r), lerp(p2, p3, r), d);
  pos.x = pos.x / k.x;
  uv = float2(r, d);
}
float4 PS(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
  float inside = step(hole.x, pos.x) * step(hole.y, pos.y) * step(pos.x, hole.z) * step(pos.y, hole.w);
  clip(0.5f - inside);
  float4 s = pic.Sample(smp, uv);
  float3 c = s.rgb * k.y;
  float3 l = pow(max(c, 0.0f), 2.2f) * k.z;
  float t = step(0.001f, k.z);
  return float4(lerp(c, l, t), lerp(1.0f, s.a, k.w));
}
)";
constexpr int kRing = 6, kTex = 2;  // les images d'avance attendent dans UP ; TEX, celles de la carte, ne servent qu'une à la fois
struct Layer {  // une image envoyée à la carte : la vidéo, ou l'appli par-dessus
    int w = 0, h = 0, at = 0, shown = 0;  // AT : la case d'UP, SHOWN : celle de TEX
    bool filled = false;
    ID3D12Resource *tex[kTex]{}, *up[kRing]{};
    uint8_t* map[kRing]{};
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    uint64_t serial = 0;
};
struct Gpu {
    ID3D12Device* dev = nullptr;
    ID3D12RootSignature* rs = nullptr;
    ID3D12PipelineState* pso = nullptr;
    ID3D12DescriptorHeap* heap = nullptr;
    UINT step = 0;
    uint32_t fmt = 0;
    Layer lay[2];
    bool dead = false;
} g;
// La vidéo est recopiée d'avance par un fil à part : 8 Mo par image en 1080p, que le dessin du jeu n'a plus à attendre.
static std::function<int(FrameP*, int)> g_ahead;
static std::function<uint64_t()> g_shown;
static std::mutex g_fillMx;            // tenu pendant une recopie, et pour changer les textures
static uint64_t g_slotOf[kRing] = {};  // l'image que contient chaque case (sous g_mx)
static void fillThread() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    int slot = 0;
    for (;;) {
        bool on;
        {
            std::lock_guard<std::mutex> l(g_mx);
            on = g_view.mode && g_view.video && GetTickCount64() - g_viewAt < 250;
        }
        if (!on) { Sleep(20); continue; }
        FrameP f[3], todo;
        const int n = g_ahead(f, 3);
        std::unique_lock<std::mutex> fill(g_fillMx);
        const Layer& y = g.lay[0];
        {
            std::lock_guard<std::mutex> l(g_mx);
            for (int i = 0; i < n && !todo; i++) if (y.map[0] && f[i]->w == y.w && f[i]->h == y.h && std::find(g_slotOf, g_slotOf + kRing, f[i]->serial) == g_slotOf + kRing) todo = f[i];
            if (todo) slot = (slot + 1) % kRing, g_slotOf[slot] = 0;
        }
        if (!todo) { fill.unlock(); Sleep(4); continue; }
        for (int i = 0; i < y.h; i++) frameRow(*todo, i, (uint32_t*)(y.map[slot] + size_t(i) * y.fp.Footprint.RowPitch));
        std::lock_guard<std::mutex> l(g_mx);
        g_slotOf[slot] = todo->serial;
    }
}
void viewSource(std::function<int(FrameP*, int)> ahead, std::function<uint64_t()> shown) {
    g_ahead = std::move(ahead), g_shown = std::move(shown);
    std::thread(fillThread).detach();
}
struct Old { ID3D12Resource* r; ULONGLONG at; };
static std::vector<Old> g_old;  // la carte peut encore lire une texture pendant quelques images

template <class T> static void drop(T*& p) { if (p) p->Release(), p = nullptr; }
static bool die(const char* why, HRESULT hr) {
    g.dead = true;
    tvLog("dessin arrêté : %s (0x%08lX)", why, (unsigned long)hr);
    return false;
}
static bool pipeline(ID3D12Device* d, uint32_t fmt) {
    if (g.dev && g.dev != d) {
        tvLog("nouvelle carte graphique pour le jeu, on recommence");
        g = Gpu{};
    }
    g.dev = d;
    HMODULE dc = LoadLibraryW(L"d3dcompiler_47.dll"), d12 = GetModuleHandleW(L"d3d12.dll");
    if (!d12) d12 = LoadLibraryW(L"d3d12.dll");
    auto compile = (pD3DCompile)(void*)GetProcAddress(dc, "D3DCompile");
    auto ser = (PFN_D3D12_SERIALIZE_ROOT_SIGNATURE)(void*)GetProcAddress(d12, "D3D12SerializeRootSignature");
    if (!compile || !ser) return die("d3dcompiler_47 absent", 0);
    HRESULT hr;
    if (!g.rs) {
        D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
        D3D12_ROOT_PARAMETER rp[2]{};
        rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        rp[0].Constants = {0, 0, 24};
        rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        rp[1].DescriptorTable = {1, &range};
        rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_STATIC_SAMPLER_DESC s{};
        s.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        s.AddressU = s.AddressV = s.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        s.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        s.MaxLOD = D3D12_FLOAT32_MAX;
        s.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
        D3D12_ROOT_SIGNATURE_DESC rd{2, rp, 1, &s, D3D12_ROOT_SIGNATURE_FLAG_NONE};
        ID3DBlob *b = nullptr, *e = nullptr;
        if (FAILED(hr = ser(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) return die("signature", hr);
        hr = d->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&g.rs));
        drop(b), drop(e);
        if (FAILED(hr)) return die("signature", hr);
        D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kRing * 2, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        if (FAILED(hr = d->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g.heap)))) return die("descripteurs", hr);
        g.step = d->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    ID3DBlob *vs = nullptr, *ps = nullptr, *e = nullptr;
    if (FAILED(hr = compile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, "VS", "vs_5_0", 0, 0, &vs, &e)) ||
        FAILED(hr = compile(kShader, sizeof(kShader) - 1, nullptr, nullptr, nullptr, "PS", "ps_5_0", 0, 0, &ps, &e))) {
        if (e) tvLog("shader : %s", (const char*)e->GetBufferPointer());
        return die("shader", hr);
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = g.rs;
    pd.VS = {vs->GetBufferPointer(), vs->GetBufferSize()}, pd.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    auto& bl = pd.BlendState.RenderTarget[0];
    bl.BlendEnable = TRUE, bl.SrcBlend = D3D12_BLEND_ONE, bl.DestBlend = D3D12_BLEND_INV_SRC_ALPHA, bl.BlendOp = D3D12_BLEND_OP_ADD;
    bl.SrcBlendAlpha = D3D12_BLEND_ZERO, bl.DestBlendAlpha = D3D12_BLEND_ONE, bl.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    pd.SampleMask = UINT_MAX;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID, pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = FALSE;
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1, pd.RTVFormats[0] = (DXGI_FORMAT)fmt, pd.SampleDesc.Count = 1;
    drop(g.pso);
    hr = d->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(&g.pso));
    drop(vs), drop(ps);
    if (FAILED(hr)) return die("pipeline", hr);
    g.fmt = fmt;
    tvLog("dessin prêt (format %u)", fmt);
    return true;
}
static bool textures(int which, int w, int h) {
    Layer& y = g.lay[which];
    for (int i = 0; i < kRing; i++) {
        if (i < kTex && y.tex[i]) g_old.push_back({y.tex[i], GetTickCount64()}), y.tex[i] = nullptr;
        if (y.up[i]) g_old.push_back({y.up[i], GetTickCount64()});
        y.up[i] = nullptr;
    }
    y.w = w, y.h = h, y.filled = false, y.serial = 0;
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w, td.Height = h, td.DepthOrArraySize = 1, td.MipLevels = 1, td.Format = DXGI_FORMAT_B8G8R8A8_UNORM, td.SampleDesc.Count = 1;
    UINT64 total = 0;
    g.dev->GetCopyableFootprints(&td, 0, 1, 0, &y.fp, nullptr, nullptr, &total);
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total, bd.Height = 1, bd.DepthOrArraySize = 1, bd.MipLevels = 1, bd.SampleDesc.Count = 1, bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    for (int i = 0; i < kRing; i++) {
        D3D12_HEAP_PROPERTIES hd{D3D12_HEAP_TYPE_DEFAULT}, hu{D3D12_HEAP_TYPE_UPLOAD};
        HRESULT hr = i < kTex ? g.dev->CreateCommittedResource(&hd, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(&y.tex[i])) : S_OK;
        if (SUCCEEDED(hr)) hr = g.dev->CreateCommittedResource(&hu, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&y.up[i]));
        if (SUCCEEDED(hr)) hr = y.up[i]->Map(0, nullptr, (void**)&y.map[i]);
        if (FAILED(hr)) return die("texture", hr);
        if (i >= kTex) continue;
        D3D12_CPU_DESCRIPTOR_HANDLE c = g.heap->GetCPUDescriptorHandleForHeapStart();
        c.ptr += SIZE_T(which * kRing + i) * g.step;
        g.dev->CreateShaderResourceView(y.tex[i], nullptr, c);
    }
    return true;
}
static bool feedLayer(ID3D12GraphicsCommandList* cl, int which, const FrameP& f) {
    Layer& y = g.lay[which];
    if (y.w != f->w || y.h != f->h || !y.tex[0]) {
        std::lock_guard<std::mutex> fill(g_fillMx);
        if (!textures(which, f->w, f->h)) return false;
        std::lock_guard<std::mutex> l(g_mx);
        if (!which) std::fill(g_slotOf, g_slotOf + kRing, 0);
    }
    uint64_t serial = f->serial;
    int at = -1;
    if (!which && g_ahead) {
        const uint64_t now = g_shown();
        std::lock_guard<std::mutex> l(g_mx);
        for (int i = 0; i < kRing; i++) if (g_slotOf[i] && g_slotOf[i] <= now && (at < 0 || g_slotOf[i] > g_slotOf[at])) at = i;
        if (at < 0) return y.filled;  // la toute première se prépare
        serial = g_slotOf[at];
        static uint64_t missed = 0;
        if (serial < now && missed != now) missed = now, g_lateFrames++;
    }
    if (y.serial != serial) {
        if (at >= 0) y.at = at;
        else {
            y.at = (y.at + 1) % kRing;
            for (int i = 0; i < f->h; i++) frameRow(*f, i, (uint32_t*)(y.map[y.at] + size_t(i) * y.fp.Footprint.RowPitch));
        }
        y.shown = (y.shown + 1) % kTex;
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {y.tex[y.shown], 0, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST};
        cl->ResourceBarrier(1, &b);
        D3D12_TEXTURE_COPY_LOCATION dst{y.tex[y.shown], D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, src{y.up[y.at], D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
        dst.SubresourceIndex = 0, src.PlacedFootprint = y.fp;
        cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        cl->ResourceBarrier(1, &b);
        y.serial = serial, y.filled = true;
    }
    return y.filled;
}
static void onPresent(const VhPresent* in, void*) {
    if (in->height > 0) g_aspect = in->width / float(in->height);
    ecranPresent(in);
    if (g.dead) return;
    const ULONGLONG now = GetTickCount64();
    while (!g_old.empty() && now - g_old.front().at > 2000) g_old.front().r->Release(), g_old.erase(g_old.begin());
    View v;
    FrameP f, ui;
    {
        std::lock_guard<std::mutex> l(g_mx);
        // plus de nouvelles des scripts : menu pause ou chargement, on ne dessine pas par-dessus
        if (!g_view.mode || now - g_viewAt > 250) return;
        v = g_view, f = g_view.video ? g_frame : nullptr, ui = g_view.ui ? g_uiFrame : nullptr;
    }
    if (!f && !ui) return;
    auto dev = (ID3D12Device*)in->device;
    auto cl = (ID3D12GraphicsCommandList*)in->commandList;
    if ((g.dev != dev || g.fmt != in->format || !g.pso) && !pipeline(dev, in->format)) return;
    float k[24]{}, quad[16];
    const float W = (float)in->width, H = (float)in->height;
    if (v.mode == 1) {
        memcpy(quad, v.clip, sizeof(v.clip));
        k[16] = W / H;
    } else {
        const float cx = (v.rect[0] + v.rect[2] / 2) * W, cy = (v.rect[1] + v.rect[3] / 2) * H, c = cosf(v.spin), s = sinf(v.spin);
        for (int i = 0; i < 4; i++) {
            const float dx = ((i & 1) - 0.5f) * v.rect[2] * W, dy = ((i >> 1) - 0.5f) * v.rect[3] * H;
            quad[i * 4] = (cx + dx * c - dy * s) / W * 2 - 1, quad[i * 4 + 1] = 1 - (cy + dx * s + dy * c) / H * 2;
            quad[i * 4 + 2] = 0.5f, quad[i * 4 + 3] = 1;
        }
        k[16] = 1;
    }
    k[17] = v.bright;
    k[18] = in->format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 2.5f : 0;
    k[20] = k[21] = 1e9f;
    if (v.hole) k[20] = W - H * 0.52f, k[21] = H * 0.30f, k[22] = W, k[23] = H;
    for (int i = 0; i < 2; i++) {
        const FrameP& pic = i ? ui : f;
        if (!pic || !feedLayer(cl, i, pic)) continue;
        k[19] = (float)i;  // l'appli laisse voir la vidéo dessous
        for (int p = 0; p < 4; p++) {
            const float x = i ? float(p & 1) : v.inner[0] + (p & 1) * v.inner[2], y = i ? float(p >> 1) : v.inner[1] + (p >> 1) * v.inner[3];
            for (int j = 0; j < 4; j++) k[p * 4 + j] = (quad[j] * (1 - x) + quad[4 + j] * x) * (1 - y) + (quad[8 + j] * (1 - x) + quad[12 + j] * x) * y;
        }
        ID3D12DescriptorHeap* hs[1] = {g.heap};
        cl->SetDescriptorHeaps(1, hs);
        cl->SetGraphicsRootSignature(g.rs);
        cl->SetPipelineState(g.pso);
        cl->SetGraphicsRoot32BitConstants(0, 24, k, 0);
        D3D12_GPU_DESCRIPTOR_HANDLE gh = g.heap->GetGPUDescriptorHandleForHeapStart();
        gh.ptr += UINT64(i * kRing + g.lay[i].shown) * g.step;
        cl->SetGraphicsRootDescriptorTable(1, gh);
        cl->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        cl->DrawInstanced(4, 1, 0, 0);
    }
    g_drawn++;
}
bool screenStart() {
    static int id = 0;
    if (!id) id = presentRegister(&onPresent, nullptr);
    return id != 0;
}
