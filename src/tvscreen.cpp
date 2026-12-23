#include "tvscreen.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "assets.h"
#include "main.h"
#include "natives.h"

extern HMODULE g_mod;
namespace {
constexpr int kW = 1280, kH = 722;  // une taille que le jeu n'emploie pas : c'est à elle qu'on reconnaît notre surface
constexpr uint64_t kAllocate = 0x1C97BB4B57671734ull, kFree = 0xB349B42239365CDFull, kBind = 0x8322B5196D98C143ull, kUnbind = 0x6CEAB8DEDA79634Dull;
bool g_good = false;                 // déjà contrôlée une fois
int g_id = -1;                      // la surface, pour le jeu
std::atomic<ID3D12Resource*> g_rt{nullptr};
std::atomic<bool> g_look{false}, g_on{false}, g_dead{false};
std::atomic<uint32_t> g_layout{~0u}, g_sync{0x1200}, g_access{0x880}, g_state{~0u};
std::atomic<int> g_barriers{0}, g_copies{0};
std::atomic<uint32_t> g_fmt{0}, g_mips{0}, g_view{0};
std::atomic<bool> g_linear{false};  // surface sans courbe de couleur : c'est à nous de la faire
Ecran g_verdict = Ecran::Non;

// ---- Reconnaître la surface parmi celles du jeu : ses vues passent par deux fonctions de la carte graphique
typedef void(STDMETHODCALLTYPE* SrvFn)(ID3D12Device*, ID3D12Resource*, const D3D12_SHADER_RESOURCE_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* RtvFn)(ID3D12Device*, ID3D12Resource*, const D3D12_RENDER_TARGET_VIEW_DESC*, D3D12_CPU_DESCRIPTOR_HANDLE);
typedef void(STDMETHODCALLTYPE* Bar7Fn)(ID3D12GraphicsCommandList7*, UINT32, const D3D12_BARRIER_GROUP*);
typedef void(STDMETHODCALLTYPE* BarFn)(ID3D12GraphicsCommandList*, UINT, const D3D12_RESOURCE_BARRIER*);
SrvFn g_srv = nullptr;
RtvFn g_rtv = nullptr;
Bar7Fn g_bar7 = nullptr;
BarFn g_bar = nullptr;
void seen(ID3D12Resource* r) {
    if (!r || !g_look || r == g_rt) return;
    const D3D12_RESOURCE_DESC d = r->GetDesc();
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width != kW || d.Height != kH) return;
    r->AddRef();
    g_layout = ~0u, g_state = ~0u, g_fmt = d.Format, g_mips = d.MipLevels;
    if (ID3D12Resource* old = g_rt.exchange(r)) old->Release();
}
void STDMETHODCALLTYPE hkSrv(ID3D12Device* d, ID3D12Resource* r, const D3D12_SHADER_RESOURCE_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    seen(r);
    if (r && r == g_rt) g_view = v ? (uint32_t)v->Format : g_fmt.load(), g_linear = g_view == DXGI_FORMAT_R8G8B8A8_UNORM;
    g_srv(d, r, v, h);
}
void STDMETHODCALLTYPE hkRtv(ID3D12Device* d, ID3D12Resource* r, const D3D12_RENDER_TARGET_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE h) { seen(r), g_rtv(d, r, v, h); }
void STDMETHODCALLTYPE hkBar7(ID3D12GraphicsCommandList7* l, UINT32 n, const D3D12_BARRIER_GROUP* g) {
    if (ID3D12Resource* rt = g_rt.load(std::memory_order_relaxed))
        for (UINT32 i = 0; i < n; i++)
            if (g[i].Type == D3D12_BARRIER_TYPE_TEXTURE)
                for (UINT32 j = 0; j < g[i].NumBarriers; j++)
                    if (const D3D12_TEXTURE_BARRIER& t = g[i].pTextureBarriers[j]; t.pResource == rt) g_layout = t.LayoutAfter, g_sync = t.SyncAfter, g_access = t.AccessAfter, g_barriers++;
    g_bar7(l, n, g);
}
void STDMETHODCALLTYPE hkBar(ID3D12GraphicsCommandList* l, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    if (ID3D12Resource* rt = g_rt.load(std::memory_order_relaxed))
        for (UINT i = 0; i < n; i++) if (b[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && b[i].Transition.pResource == rt) g_state = b[i].Transition.StateAfter, g_barriers++;
    g_bar(l, n, b);
}
template <class F> bool slot(void* object, int n, F mine, F& was) {
    void** at = *(void***)object + n;
    if (*at == (void*)mine) return true;
    DWORD old = 0;
    if (!VirtualProtect(at, sizeof(void*), PAGE_EXECUTE_READWRITE, &old)) return false;
    was = (F)*at;
    InterlockedExchangePointer(at, (void*)mine);
    VirtualProtect(at, sizeof(void*), old, &old);
    return true;
}
std::atomic<int> g_listen{0};  // 1 oui, 2 non
bool listen(ID3D12Device* d, ID3D12GraphicsCommandList* l) {
    if (g_listen) return g_listen == 1;
    // la première n'est prise par personne ; ViceHook tient déjà les autres, on se met devant sans y toucher
    const int id = hookInstall(g_mod, (*(void***)d)[18], (void*)hkSrv, (void**)&g_srv, nullptr, 0);
    bool ok = ((id > 0 && g_srv) || slot<SrvFn>(d, 18, hkSrv, g_srv)) && slot<RtvFn>(d, 20, hkRtv, g_rtv);
    ID3D12GraphicsCommandList7* l7 = nullptr;
    if (ok && SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&l7)))) ok = slot<Bar7Fn>(l7, 80, hkBar7, g_bar7), l7->Release();
    ok = ok && slot<BarFn>(l, 26, hkBar, g_bar);
    g_listen = ok ? 1 : 2;
    tvLog(ok ? "écran : à l'écoute des surfaces du jeu" : "écran : la carte graphique ne se laisse pas écouter");
    return ok;
}

// ---- L'image à montrer, composée par un fil à part
std::mutex g_mx;
std::condition_variable g_cv;
FrameP g_video, g_ui;
uint64_t g_wantSerial = 0;
int g_splash = 0;                   // 1 et 2 : l'image de contrôle, claire à gauche puis à droite
std::atomic<float> g_gamma{1};
std::vector<uint32_t> g_px;         // RGBA, prête à copier
uint64_t g_pxSerial = 0;
inline uint32_t swap(uint32_t p) { return 0xFF000000u | (p & 0x00FF00) | (p >> 16 & 255) | (p & 255) << 16; }
void compose(const FrameP& v, const FrameP& u, int splash, std::vector<uint32_t>& out) {
    out.resize(size_t(kW) * kH);
    if (splash) {
        for (int y = 0; y < kH; y++) for (int x = 0; x < kW; x++) out[size_t(y) * kW + x] = ((x < kW / 2) == (splash == 1)) ? 0xFF8C66FFu : 0xFF120D0Cu;
        const int s = 220, x0 = (kW - s) / 2, y0 = (kH - s) / 2;
        for (int y = 0; y < s; y++) for (int x = 0; x < s; x++) {
            const unsigned char* c = &kAppIcon[(y * 128 / s * 128 + x * 128 / s) * 4];
            uint32_t& d = out[size_t(y0 + y) * kW + x0 + x];
            const int a = c[3];
            uint32_t o = 0xFF000000u;
            for (int k = 0; k < 3; k++) o |= uint32_t((c[k] * a + (d >> (k * 8) & 255) * (255 - a)) / 255) << (k * 8);
            d = o;
        }
        return;
    }
    // 720 lignes utiles, une de garde en haut et en bas
    auto mix = [](uint32_t p, uint32_t q, uint32_t w) { return ((((p & 0xFF00FF) * (256 - w) + (q & 0xFF00FF) * w) >> 8) & 0xFF00FF) | ((((p >> 8) & 0xFF00FF) * (256 - w) + ((q >> 8) & 0xFF00FF) * w) & 0xFF00FF00); };
    static std::vector<uint32_t> row[2], out1(kW);
    int have[2] = {-1, -1};
    auto across = [&](int y) -> const uint32_t* {  // une ligne de la vidéo, étirée en largeur ; les deux dernières sont gardées
        const int k = y & 1;
        if (have[k] == y) return row[k].data();
        have[k] = y, row[k].resize(kW);
        const uint32_t* a = &v->px[size_t(y) * v->w];
        const uint32_t step = (uint32_t)((uint64_t(v->w) << 16) / kW);
        uint32_t x16 = step > 65536 ? step / 2 - 32768 : 0;
        for (int x = 0; x < kW; x++, x16 += step) {
            const uint32_t i = x16 >> 16, j = std::min<uint32_t>(i + 1, v->w - 1);
            row[k][x] = mix(a[i], a[j], (x16 >> 8) & 255);
        }
        return row[k].data();
    };
    for (int y = 0; y < kH; y++) {
        const int l = std::clamp(y - 1, 0, 719);
        const uint32_t* rv = nullptr;
        if (v && v->w == kW && v->h == 720) rv = &v->px[size_t(l) * kW];
        else if (v) {
            const float fy = std::clamp((l + 0.5f) * v->h / 720 - 0.5f, 0.f, v->h - 1.f);
            const int y0 = (int)fy, y1 = std::min(y0 + 1, v->h - 1);
            const uint32_t w = (uint32_t)((fy - y0) * 256), *a = across(y0), *b = across(y1);
            for (int x = 0; x < kW; x++) out1[x] = mix(a[x], b[x], w);
            rv = out1.data();
        }
        const uint32_t* ru = u && u->w == kW && u->h == 720 ? &u->px[size_t(l) * kW] : nullptr;
        uint32_t* o = &out[size_t(y) * kW];
        for (int x = 0; x < kW; x++) {
            uint32_t p = rv ? rv[x] : 0;
            if (ru) {
                const uint32_t s = ru[x], a = 255 - (s >> 24);
                if (a == 0) p = s;
                else if (s) p = s + ((((p & 0xFF00FF) * a + 0x800080) >> 8 & 0xFF00FF) | (((p >> 8 & 0xFF00FF) * a + 0x800080) & 0xFF00FF00));
            }
            o[x] = swap(p);
        }
    }
    static uint8_t lut[256];
    static float of = -1;
    const float want = g_gamma * (g_linear ? 2.2f : 1.f);
    if (want == 1) return;
    if (of != want) { of = want; for (int i = 0; i < 256; i++) lut[i] = (uint8_t)std::lround(std::pow(i / 255.f, want) * 255); }
    for (uint32_t& p : out) p = 0xFF000000u | lut[p & 255] | lut[p >> 8 & 255] << 8 | lut[p >> 16 & 255] << 16;
}
void worker() {
    std::vector<uint32_t> px;
    uint64_t did = 0;
    for (;;) {
        FrameP v, u;
        int sp;
        {
            std::unique_lock<std::mutex> l(g_mx);
            g_cv.wait(l, [&] { return g_wantSerial != did; });
            did = g_wantSerial, v = g_video, u = g_ui, sp = g_splash;
        }
        compose(v, u, sp, px);
        std::lock_guard<std::mutex> l(g_mx);
        g_px.swap(px), g_pxSerial = did;
    }
}
void want() {  // verrou tenu
    static bool started = false;
    g_wantSerial++;
    if (!started) started = true, std::thread(worker).detach();
    g_cv.notify_one();
}

// ---- Contrôle : six points de l'écran, relus dans l'image finale du jeu
struct Probe { std::atomic<int> ask{0}; int phase = 0; float x[6], y[6]; bool in[6]; float luma[3][6]; } g_probe;  // ask : 0 rien, 1 demandé, 2 copie en route, 3 lu
ID3D12Resource* g_back = nullptr;
int g_backWait = 0;
D3D12_PLACED_SUBRESOURCE_FOOTPRINT g_backFp[6];
bool g_backIn[6];
float bright(const uint8_t* p, DXGI_FORMAT f) {
    uint32_t v;
    memcpy(&v, p, 4);
    if (f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS) return ((v & 1023) + (v >> 10 & 1023) * 2 + (v >> 20 & 1023)) / 4092.f;
    if (f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R16G16B16A16_TYPELESS) {
        uint16_t h[3];
        memcpy(h, p, 6);
        float s = 0;
        for (int i = 0; i < 3; i++) { const int e = h[i] >> 10 & 31; s += e ? std::ldexp(1024.f + (h[i] & 1023), e - 25) : 0; }
        return std::sqrt(std::min(1.f, s / 3));
    }
    return (p[0] + p[1] * 2 + p[2]) / 1020.f;
}

constexpr int kRing = 4;
ID3D12Resource* g_up[kRing] = {};
uint8_t* g_map[kRing] = {};
int g_upAt = 0;
uint64_t g_sent = 0;
ID3D12Device* g_dev = nullptr;
D3D12_PLACED_SUBRESOURCE_FOOTPRINT g_fp{};

std::wstring guard() { return g_paths.dir + L"\\ecran.txt"; }
std::string mark() {
    char b[32] = "";
    if (FILE* f = _wfopen(guard().c_str(), L"rb")) b[fread(b, 1, 31, f)] = 0, fclose(f);
    return b;
}
void setMark(const char* s) { if (FILE* f = _wfopen(guard().c_str(), L"wb")) fputs(s, f), fclose(f); }
ULONGLONG g_openAt = 0, g_phaseAt = 0;
int g_phase = 0, g_round = 0, g_fails = 0;
bool g_fresh = false;                // surface refaite pendant cet essai
Entity g_ent;
void splash(int n) {
    std::lock_guard<std::mutex> l(g_mx);
    g_splash = n;
    want();
}
void bind() {
    vh::invoke<int>(kBind, g_ent, 0, g_id);
}
}  // namespace

static bool prepare() {  // la surface, une fois à l'écoute
    if (g_id < 0) {
        if (ID3D12Resource* old = g_rt.exchange(nullptr)) (void)old;  // gardée : le jeu peut encore s'en servir
        g_id = vh::invoke<int>(kAllocate, kW, kH, 0x1C, FALSE);  // comme celle que le jeu crée pour son téléphone
        tvLog("écran : surface %d x %d -> %d", kW, kH, g_id);
        if (g_id <= 0) return g_id = -1, false;
    }
    bind();
    return true;
}
bool ecranOuvre(const GameTv& tv) {
    if (g_dead || !tv.hasEntity) return false;
    static bool first = true;
    if (first) {
        first = false;
        const std::string m = mark();  // le jeu s'est arrêté pendant un essai ? on n'insiste pas
        if (m.rfind("essai", 0) == 0) setMark("arret");
        if (m.rfind("essai", 0) == 0 || m.rfind("arret", 0) == 0) return g_dead = true, tvLog("écran : désactivé après un arrêt du jeu (efface ecran.txt pour réessayer)"), false;
    }
    g_ent = tv.entity;
    setMark("essai");
    g_openAt = g_phaseAt = GetTickCount64(), g_phase = -1, g_round = 0, g_fresh = false;
    g_probe.ask = 0, g_copies = 0;
    g_verdict = Ecran::Essai;
    g_look = true, g_on = true;
    splash(1);
    return true;
}
void ecranFerme(const GameTv& tv) {
    if (g_verdict == Ecran::Non) return;
    if (g_verdict == Ecran::Essai) setMark("ok");  // quittée pendant le contrôle : ce n'est pas un plantage
    g_on = false, g_verdict = Ecran::Non;
    if (tv.hasEntity && ENTITY::DOES_ENTITY_EXIST(tv.entity)) vh::invoke<void>(kUnbind, tv.entity);
    // la surface reste pour la prochaine fois : le jeu la rendra en se fermant
    std::lock_guard<std::mutex> l(g_mx);
    g_video = g_ui = nullptr, g_splash = 0;
}
void ecranImage(FrameP v, FrameP u) {
    std::lock_guard<std::mutex> l(g_mx);
    if (g_video == v && g_ui == u) return;
    g_video = v, g_ui = u;
    if (!g_splash) want();
}
Ecran ecranTick(const float* clip, float aspect) {
    if (g_verdict != Ecran::Essai) return g_verdict;
    const ULONGLONG now = GetTickCount64();
    auto end = [&](bool ok, const char* why) {
        tvLog("écran : %s (%s). surface %s, format %u, vue %u, %u niveaux, %d changements d'état du jeu, dernier %X, %d copies", ok ? "l'image est bien dans la télé" : "l'image n'y est pas", why, g_rt.load() ? "trouvée" : "jamais vue",
              g_fmt.load(), g_view.load(), g_mips.load(), g_barriers.load(), g_layout.load() != ~0u ? g_layout.load() : g_state.load(), g_copies.load());
        if (!ok && !g_fresh && g_good) {  // elle marchait avant : le jeu l'a peut-être reprise, on en refait une
            g_fresh = true, g_id = -1, g_phase = -1, g_round = 0, g_openAt = g_phaseAt = now, g_probe.ask = 0, g_copies = 0;
            return g_verdict;
        }
        setMark("ok");
        g_good = ok;
        if (!ok) {
            g_on = false;
            if (++g_fails >= 3) g_dead = true;
            if (ENTITY::DOES_ENTITY_EXIST(g_ent)) vh::invoke<void>(kUnbind, g_ent);
        }
        splash(0);
        return g_verdict = ok ? Ecran::Oui : Ecran::Rate;
    };
    if (g_phase < 0) {
        if (g_listen == 0) return now - g_openAt > 2000 ? end(false, "carte graphique muette") : g_verdict;
        if (g_listen != 1 || !prepare()) return end(false, "pas de surface");
        g_phase = 0, g_openAt = now;
        return g_verdict;
    }
    if (!g_rt || !g_copies) return now - g_openAt > 2500 ? end(false, "surface absente") : g_verdict;
    if (!clip) {  // la télé n'est pas dans le champ : on attend de la revoir
        if (g_probe.ask == 0) g_phaseAt = now;
        g_openAt = now;
        return g_verdict;
    }
    if (g_phase == 0) { g_phase = 1, g_phaseAt = now, splash(1); return g_verdict; }
    if (g_probe.ask == 0 && now - g_phaseAt > 260) {
        for (int i = 0; i < 6; i++) {
            const float u = i < 3 ? 0.17f : 0.83f, v = 0.25f + 0.25f * (i % 3);
            float p[4];
            for (int k = 0; k < 4; k++) p[k] = (clip[k] * (1 - u) + clip[4 + k] * u) * (1 - v) + (clip[8 + k] * (1 - u) + clip[12 + k] * u) * v;
            g_probe.x[i] = p[0] / aspect / p[3] * 0.5f + 0.5f, g_probe.y[i] = 0.5f - p[1] / p[3] * 0.5f;
            g_probe.in[i] = p[3] > 0.1f && g_probe.x[i] > 0.02f && g_probe.x[i] < 0.98f && g_probe.y[i] > 0.02f && g_probe.y[i] < 0.98f;
        }
        g_probe.phase = g_phase, g_probe.ask = 1;
    } else if (g_probe.ask == 3) {
        g_probe.ask = 0;
        if (g_phase == 1) { g_phase = 2, g_phaseAt = now, splash(2); return g_verdict; }
        const auto& L = g_probe.luma;
        float best = 0;
        for (int i = 0; i < 3; i++) best = std::max(best, std::min(L[1][i] - L[1][i + 3], L[2][i + 3] - L[2][i]));  // clair à gauche, puis à droite
        tvLog("écran : contrôle %d, écart de lumière %.3f (gauche %.2f puis %.2f, droite %.2f puis %.2f)", g_round + 1, best, L[1][1], L[2][1], L[1][4], L[2][4]);
        if (best > 0.05f) return end(true, "contrôlé");
        if (++g_round >= 3) return end(false, "contrôle raté");
        g_phase = 1, g_phaseAt = now, splash(1);
    } else if (now - g_openAt > 8000) return end(false, "contrôle impossible");
    return g_verdict;
}

void ecranPresent(const VhPresent* in) {
    if (!g_on) return;
    auto dev = (ID3D12Device*)in->device;
    auto cl = (ID3D12GraphicsCommandList*)in->commandList;
    if (!listen(dev, cl)) return;
    ID3D12Resource* rt = g_rt;
    if (rt) {
        static ID3D12Resource* old = nullptr;
        static int age = 0;
        if (old != rt) old = rt, age = 0, g_sent = 0;
        age++;
        if (g_dev != dev || !g_up[0]) {
            g_dev = dev;
            D3D12_RESOURCE_DESC td = rt->GetDesc();
            td.Flags = D3D12_RESOURCE_FLAG_NONE;
            UINT64 total = 0;
            dev->GetCopyableFootprints(&td, 0, 1, 0, &g_fp, nullptr, nullptr, &total);
            if (g_fp.Footprint.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS) g_fp.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            const D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_UPLOAD};
            D3D12_RESOURCE_DESC bd{};
            bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, bd.Width = total, bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1, bd.SampleDesc.Count = 1, bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            for (int i = 0; i < kRing; i++)
                if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&g_up[i]))) || FAILED(g_up[i]->Map(0, nullptr, (void**)&g_map[i]))) {
                    g_on = false;
                    return;
                }
        }
        // quelques images d'avance pour voir dans quel état le jeu range la surface
        bool fresh = false;
        if (age > 6 || g_barriers > 0) {
            std::lock_guard<std::mutex> l(g_mx);
            if (g_pxSerial != g_sent && g_px.size() == size_t(kW) * kH) {
                g_upAt = (g_upAt + 1) % kRing;
                for (int y = 0; y < kH; y++) memcpy(g_map[g_upAt] + size_t(y) * g_fp.Footprint.RowPitch, &g_px[size_t(y) * kW], size_t(kW) * 4);
                g_sent = g_pxSerial, fresh = true;
            }
        }
        if (fresh) {
            ID3D12GraphicsCommandList7* l7 = nullptr;
            const bool seven = g_bar7 && SUCCEEDED(cl->QueryInterface(IID_PPV_ARGS(&l7)));
            D3D12_TEXTURE_COPY_LOCATION dst{rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, src{g_up[g_upAt], D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            dst.SubresourceIndex = 0, src.PlacedFootprint = g_fp;
            if (seven) {
                const uint32_t lay = g_layout == ~0u ? (uint32_t)D3D12_BARRIER_LAYOUT_GENERIC_READ : g_layout.load();
                D3D12_TEXTURE_BARRIER t{};
                t.SyncBefore = D3D12_BARRIER_SYNC_NONE, t.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS, t.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED, t.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;  // tout est réécrit
                t.SyncAfter = D3D12_BARRIER_SYNC_COPY, t.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST, t.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;
                t.pResource = rt, t.Subresources.IndexOrFirstMipLevel = 0xFFFFFFFF;
                D3D12_BARRIER_GROUP g{};
                g.Type = D3D12_BARRIER_TYPE_TEXTURE, g.NumBarriers = 1, g.pTextureBarriers = &t;
                g_bar7(l7, 1, &g);
                cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                t.SyncBefore = D3D12_BARRIER_SYNC_COPY, t.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST, t.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST, t.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                t.SyncAfter = (D3D12_BARRIER_SYNC)g_sync.load(), t.AccessAfter = (D3D12_BARRIER_ACCESS)g_access.load(), t.LayoutAfter = (D3D12_BARRIER_LAYOUT)lay;
                g_bar7(l7, 1, &g);
            } else {
                D3D12_RESOURCE_BARRIER b{};
                b.Transition = {rt, 0, g_state == ~0u ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : (D3D12_RESOURCE_STATES)g_state.load(), D3D12_RESOURCE_STATE_COPY_DEST};
                g_bar(cl, 1, &b);
                cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
                g_bar(cl, 1, &b);
            }
            if (l7) l7->Release();
            g_copies++;
        }
    }
    // relecture de six petits carrés de l'image finale
    if (g_probe.ask == 1) {
        auto bb = (ID3D12Resource*)in->backBuffer;
        D3D12_RESOURCE_DESC bd = bb->GetDesc();
        D3D12_RESOURCE_DESC td = bd;
        td.Width = 16, td.Height = 16, td.Flags = D3D12_RESOURCE_FLAG_NONE, td.MipLevels = 1;
        UINT64 one = 0, at = 0;
        for (int i = 0; i < 6; i++) {
            dev->GetCopyableFootprints(&td, 0, 1, at, &g_backFp[i], nullptr, nullptr, &one);
            at += (one + 1023) & ~511ull;
        }
        if (!g_back) {
            const D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_READBACK};
            D3D12_RESOURCE_DESC rd{};
            rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, rd.Width = at, rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1, rd.SampleDesc.Count = 1, rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&g_back)))) return;
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {bb, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
        g_bar(cl, 1, &b);
        for (int i = 0; i < 6; i++) {
            g_backIn[i] = g_probe.in[i];
            if (!g_backIn[i]) continue;
            const UINT x = (UINT)std::clamp<int>(int(g_probe.x[i] * bd.Width) - 8, 0, (int)bd.Width - 17), y = (UINT)std::clamp<int>(int(g_probe.y[i] * bd.Height) - 8, 0, (int)bd.Height - 17);
            D3D12_TEXTURE_COPY_LOCATION dst{g_back, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, src{bb, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            dst.PlacedFootprint = g_backFp[i], src.SubresourceIndex = 0;
            const D3D12_BOX box{x, y, 0, x + 16, y + 16, 1};
            cl->CopyTextureRegion(&dst, 0, 0, 0, &src, &box);
        }
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        g_bar(cl, 1, &b);
        g_backWait = 0, g_probe.ask = 2;
    } else if (g_probe.ask == 2 && ++g_backWait > 8) {  // la carte a fini depuis longtemps
        uint8_t* m = nullptr;
        if (SUCCEEDED(g_back->Map(0, nullptr, (void**)&m))) {
            const int bpp = in->format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
            for (int i = 0; i < 6; i++) {
                float s = 0;
                if (g_backIn[i]) for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) s += bright(m + g_backFp[i].Offset + y * g_backFp[i].Footprint.RowPitch + x * bpp, (DXGI_FORMAT)in->format) / 256;
                g_probe.luma[g_probe.phase][i] = s;
            }
            const D3D12_RANGE none{0, 0};
            g_back->Unmap(0, &none);
        }
        g_probe.ask = 3;
    }
}

void ecranLumiere(int n) {  // 0 normale, 1 plus claire, 2 plus sombre
    g_gamma = n == 1 ? 0.75f : n == 2 ? 1.35f : 1.f;
    std::lock_guard<std::mutex> l(g_mx);
    if (g_on && !g_splash) want();
}
