#include "tvscreen.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "assets.h"
#include "vh.h"
#include "natives.h"
#include "pixels.h"

extern HMODULE g_mod;
namespace {
constexpr int kW = 1280, kH = 1082;  // une taille que le jeu n'emploie pas : c'est à elle qu'on reconnaît notre surface
constexpr uint64_t kAllocate = 0x1C97BB4B57671734ull, kFree = 0xB349B42239365CDFull, kBind = 0x8322B5196D98C143ull, kUnbind = 0x6CEAB8DEDA79634Dull;
constexpr uint64_t kLight = 0xB89B3E498232E254ull;  // allume l'écran d'une télé : éteinte, elle ne montre rien, quoi qu'on y pose (vu dans Homestead)
bool g_good = false;                 // déjà contrôlée une fois
int g_id = -1;                      // la surface, pour le jeu
std::atomic<ID3D12Resource*> g_rt{nullptr};
std::atomic<bool> g_look{false}, g_on{false}, g_dead{false};
std::atomic<uint32_t> g_layout{~0u}, g_state{~0u};  // dernier état vu, pour le journal
// L'état où le jeu lit la surface. Il prépare ses ordres sur plusieurs fils : « à peindre » peut être vu après « à lire »
// alors qu'il passe avant. On ne retient donc que les états de lecture ; laissée « à peindre », l'image changeait de lumière.
std::atomic<uint32_t> g_readLayout{~0u}, g_readState{~0u};
bool readable(D3D12_BARRIER_LAYOUT l) {
    switch (l) {
        case D3D12_BARRIER_LAYOUT_COMMON: case D3D12_BARRIER_LAYOUT_GENERIC_READ: case D3D12_BARRIER_LAYOUT_SHADER_RESOURCE:
        case D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_COMMON: case D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_GENERIC_READ: case D3D12_BARRIER_LAYOUT_DIRECT_QUEUE_SHADER_RESOURCE: return true;
        default: return false;
    }
}
std::atomic<int> g_barriers{0}, g_copies{0};
std::atomic<uint32_t> g_fmt{0}, g_mips{0}, g_view{0}, g_views{0};  // VIEWS : les façons de la lire déjà vues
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
    g_layout = ~0u, g_state = ~0u, g_readLayout = ~0u, g_readState = ~0u, g_view = 0, g_views = 0, g_fmt = d.Format, g_mips = d.MipLevels;
    if (ID3D12Resource* old = g_rt.exchange(r)) old->Release();
}
void STDMETHODCALLTYPE hkSrv(ID3D12Device* d, ID3D12Resource* r, const D3D12_SHADER_RESOURCE_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE h) {
    seen(r);
    if (r && r == g_rt) {
        const uint32_t f = v && v->Format ? (uint32_t)v->Format : g_fmt.load();
        g_views |= f == DXGI_FORMAT_R8G8B8A8_UNORM ? 1 : f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ? 2 : 4;
        if (!g_view) g_view = f, g_linear = f == DXGI_FORMAT_R8G8B8A8_UNORM;  // la première décide : changer en route ferait sauter la lumière
    }
    g_srv(d, r, v, h);
}
void STDMETHODCALLTYPE hkRtv(ID3D12Device* d, ID3D12Resource* r, const D3D12_RENDER_TARGET_VIEW_DESC* v, D3D12_CPU_DESCRIPTOR_HANDLE h) { seen(r), g_rtv(d, r, v, h); }
void STDMETHODCALLTYPE hkBar7(ID3D12GraphicsCommandList7* l, UINT32 n, const D3D12_BARRIER_GROUP* g) {
    if (ID3D12Resource* rt = g_rt.load(std::memory_order_relaxed))
        for (UINT32 i = 0; i < n; i++)
            if (g[i].Type == D3D12_BARRIER_TYPE_TEXTURE)
                for (UINT32 j = 0; j < g[i].NumBarriers; j++)
                    if (const D3D12_TEXTURE_BARRIER& t = g[i].pTextureBarriers[j]; t.pResource == rt) {
                        g_layout = t.LayoutAfter, g_barriers++;
                        if (readable(t.LayoutAfter)) g_readLayout = t.LayoutAfter;
                    }
    g_bar7(l, n, g);
}
void STDMETHODCALLTYPE hkBar(ID3D12GraphicsCommandList* l, UINT n, const D3D12_RESOURCE_BARRIER* b) {
    if (ID3D12Resource* rt = g_rt.load(std::memory_order_relaxed))
        for (UINT i = 0; i < n; i++) if (b[i].Type == D3D12_RESOURCE_BARRIER_TYPE_TRANSITION && b[i].Transition.pResource == rt) {
            const uint32_t s = b[i].Transition.StateAfter;
            g_state = s, g_barriers++;
            if (!(s & (D3D12_RESOURCE_STATE_RENDER_TARGET | D3D12_RESOURCE_STATE_UNORDERED_ACCESS | D3D12_RESOURCE_STATE_COPY_DEST))) g_readState = s;
        }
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
// Vidéo seule à l'écran : les images sont composées d'avance, et la bonne part au moment exact où le lecteur la montre.
// Sinon chacune attendait le tour des scripts, puis son calcul : selon la charge, elle arrivait une ou deux images trop tard.
std::function<int(FrameP*, int)> g_ahead;
std::function<uint64_t()> g_shown;
std::atomic<bool> g_direct{false};
uint64_t g_wantSerial = 0;
int g_splash = 0;                   // 1 et 2 : l'image de contrôle, claire à gauche puis à droite ; 3 à 6 : la mesure
std::atomic<float> g_gamma{1};
std::vector<uint32_t> g_px;         // RGBA, prête à copier
uint64_t g_pxSerial = 0;
constexpr int kRing = 7;
uint8_t* g_map[kRing] = {};         // mémoire partagée avec la carte graphique
UINT g_pitch = 0;                   // connue une fois cette mémoire créée
int g_ready = -1;                   // la case prête à partir, ou -1 : l'image est encore dans g_px
uint64_t g_slotOf[kRing] = {};      // l'image de la vidéo que contient chaque case, 0 pour les autres
// Certaines télés ne montrent qu'une partie de leur surface : la 04b, celle de Homestead, seulement les 9/16 du bas (vu sur
// trois vidéos du jeu, à toutes les tailles). On dessine tout dans la partie visible, mesurée une fois par modèle.
constexpr int kCut = kH * 7 / 16;
std::atomic<int> g_top{0}, g_bot{kH}, g_left{0}, g_right{kW};
constexpr int kFlip = 450;           // sur l'image de contrôle, clair et sombre s'échangent au-dessus de cette ligne : on voit ainsi si la télé montre le haut
constexpr int kBands = 32;           // bandes de la mesure ; le numéro de chacune est écrit en couleurs, sur deux images par sens
int gray(int n) { return n ^ (n >> 1); }
void compose(const FrameP& v, const FrameP& u, int splash, uint8_t* to, size_t pitch) {  // écrit ligne par ligne, sans jamais relire : TO est à la carte graphique
    const int left = std::clamp(g_left.load(), 0, kW - 200), right = std::clamp(g_right.load(), left + 200, kW);
    const int top = std::clamp(g_top.load(), 0, kH - 200), bot = std::clamp(g_bot.load(), top + 200, kH), rows = bot - top;  // la partie visible
    static std::vector<uint32_t> o(kW), black(kW, 0xFF000000u);
    if (splash >= 3) {  // la mesure : le numéro de la bande, de haut en bas (3 et 4), puis de gauche à droite (5 et 6)
        auto color = [&](int band) {
            const int code = gray(band), b = splash & 1 ? code >> 2 : code & 3;
            return 0xFF000000u | (b & 4 ? 0x8C0000u : 0x120000u) | (b & 2 ? 0x6600u : 0x0D00u) | (b & 1 ? 0xFFu : 0x0Cu);
        };
        if (splash >= 5) for (int x = 0; x < kW; x++) o[x] = color(x * kBands / kW);
        for (int y = 0; y < kH; y++) {
            if (splash < 5) std::fill(o.begin(), o.end(), color(y * kBands / kH));
            memcpy(to + size_t(y) * pitch, o.data(), size_t(kW) * 4);
        }
        return;
    }
    if (splash) {
        const int s = 220, sy = s * rows / 720, x0 = (kW - s) / 2, y0 = top + (rows - sy) / 2;
        for (int y = 0; y < kH; y++) {
            for (int x = 0; x < kW; x++) o[x] = ((x < kW / 2) == ((splash == 1) == (y >= kFlip))) ? 0xFF8C66FFu : 0xFF120D0Cu;
            if (y >= y0 && y < y0 + sy) for (int x = 0; x < s; x++) {
                const unsigned char* c = &kAppIcon[((y - y0) * 128 / sy * 128 + x * 128 / s) * 4];
                uint32_t& d = o[x0 + x];
                const int a = c[3];
                uint32_t p = 0xFF000000u;
                for (int k = 0; k < 3; k++) p |= uint32_t((c[k] * a + (d >> (k * 8) & 255) * (255 - a)) / 255) << (k * 8);
                d = p;
            }
            memcpy(to + size_t(y) * pitch, o.data(), size_t(kW) * 4);
        }
        return;
    }
    static uint32_t lut[3][256];
    static float of = -1;
    const float want = g_gamma * (g_linear ? 2.2f : 1.f);
    if (of != want) {
        of = want;
        for (int i = 0; i < 256; i++) for (int k = 0; k < 3; k++) lut[k][i] = (k ? 0 : 0xFF000000u) | uint32_t(std::lround(std::pow(i / 255.f, want) * 255)) << (k * 8);
    }
    // une ligne de garde en haut et en bas ; au-dessus de la partie visible, rien
    static std::vector<uint32_t> row[2], line, out1(kW), out2(kW);
    int have[2] = {-1, -1};
    auto across = [&](int y) -> const uint32_t* {  // une ligne de la vidéo, à la largeur de la surface ; les deux dernières sont gardées
        const int k = y & 1;
        if (have[k] == y) return row[k].data();
        have[k] = y, row[k].resize(kW), line.resize(v->w);
        if (v->w == kW) frameRow(*v, y, row[k].data());
        else frameRow(*v, y, line.data()), stretchRow(line.data(), v->w, row[k].data(), kW);
        return row[k].data();
    };
    const int n = rows - 2;
    int lastA = -1, lastB = -1;
    uint32_t lastW = 0;
    for (int y = 0; y < kH; y++) {
        uint8_t* d = to + size_t(y) * pitch;
        if (y < top - 2 || y > bot + 1) { memcpy(d, black.data(), size_t(kW) * 4); continue; }
        const int l = std::clamp(y - top - 1, 0, n - 1);
        if (v) {
            const float fy = std::clamp((l + 0.5f) * v->h / n - 0.5f, 0.f, v->h - 1.f);
            const int y0 = (int)fy, y1 = std::min(y0 + 1, v->h - 1);
            const uint32_t w = (uint32_t)((fy - y0) * 256);
            if (y0 != lastA || y1 != lastB || w != lastW || u) {
                const uint32_t *a = across(y0), *b = w ? across(y1) : a;
                mixRow(a, b, w, kW, out1.data()), lastA = y0, lastB = y1, lastW = w;
            }
        } else std::fill(out1.begin(), out1.end(), 0);
        if (u && u->w == kW) {
            const float fy = std::clamp((l + 0.5f) * u->h / n - 0.5f, 0.f, u->h - 1.f);
            const int y0 = (int)fy, y1 = std::min(y0 + 1, u->h - 1);
            mixRow(&u->px[size_t(y0) * kW], &u->px[size_t(y1) * kW], (uint32_t)((fy - y0) * 256), kW, out2.data());
            overRow(out1.data(), out2.data(), kW);
        }
        swapRow(out1.data(), kW, o.data());
        if (want != 1) for (uint32_t& p : o) p = lut[0][p & 255] | lut[1][p >> 8 & 255] | lut[2][p >> 16 & 255];
        if (left || right < kW) {  // en largeur aussi : serrée dans la partie visible
            static std::vector<uint32_t> narrow(kW);
            std::fill(narrow.begin(), narrow.end(), 0xFF000000u);
            stretchRow(o.data(), kW, narrow.data() + left, right - left);
            memcpy(d, narrow.data(), size_t(kW) * 4);
        } else memcpy(d, o.data(), size_t(kW) * 4);
    }
}
void worker() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    std::vector<uint32_t> px;
    uint64_t did = 0;
    int slot = 0;
    for (;;) {
        FrameP v, u;
        int sp;
        UINT pitch;
        if (g_direct) {
            FrameP f[3], todo;
            const int n = g_ahead(f, 3);
            {
                std::unique_lock<std::mutex> l(g_mx);
                pitch = g_pitch;
                if (pitch && !g_splash) for (int i = 0; i < n && !todo; i++) if (std::find(g_slotOf, g_slotOf + kRing, f[i]->serial) == g_slotOf + kRing) todo = f[i];
                if (!todo) g_cv.wait_for(l, std::chrono::milliseconds(4), [&] { return g_wantSerial != did; });
            }
            if (todo) {
                slot = (slot + 1) % kRing;
                { std::lock_guard<std::mutex> l(g_mx); g_slotOf[slot] = 0; if (g_ready == slot) g_ready = -1; }
                compose(todo, nullptr, 0, g_map[slot], pitch);
                std::lock_guard<std::mutex> l(g_mx);
                g_slotOf[slot] = todo->serial;
                continue;
            }
            std::lock_guard<std::mutex> l(g_mx);
            if (g_wantSerial == did) continue;
        }
        {
            std::unique_lock<std::mutex> l(g_mx);
            g_cv.wait(l, [&] { return g_wantSerial != did || g_direct; });
            if (g_wantSerial == did) continue;
            did = g_wantSerial, v = g_video, u = g_ui, sp = g_splash, pitch = g_pitch;
        }
        if (pitch) {  // directement dans la mémoire de la carte, ici : l'image du jeu n'attend pas
            slot = (slot + 1) % kRing;
            { std::lock_guard<std::mutex> l(g_mx); g_slotOf[slot] = 0; if (g_ready == slot) g_ready = -1; }
            compose(v, u, sp, g_map[slot], pitch);
            std::vector<uint32_t>().swap(px);  // ne sert qu'avant que la carte soit prête
            std::lock_guard<std::mutex> l(g_mx);
            g_ready = slot, g_pxSerial = did;
            continue;
        }
        px.resize(size_t(kW) * kH);
        compose(v, u, sp, (uint8_t*)px.data(), size_t(kW) * 4);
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
struct Probe { std::atomic<int> ask{0}; int phase = 0; float x[6], y[6]; bool in[6]; float luma[7][6], rgb[7][6][3]; } g_probe;  // ask : 0 rien, 1 demandé, 2 copie en route, 3 lu
ID3D12Resource* g_back = nullptr;
int g_backWait = 0;
D3D12_PLACED_SUBRESOURCE_FOOTPRINT g_backFp[6];
bool g_backIn[6];
void colors(const uint8_t* p, DXGI_FORMAT f, float o[3]) {  // rouge, vert, bleu
    uint32_t v;
    memcpy(&v, p, 4);
    if (f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS) o[0] = (v & 1023) / 1023.f, o[1] = (v >> 10 & 1023) / 1023.f, o[2] = (v >> 20 & 1023) / 1023.f;
    else if (f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R16G16B16A16_TYPELESS) {
        uint16_t h[3];
        memcpy(h, p, 6);
        for (int i = 0; i < 3; i++) { const int e = h[i] >> 10 & 31; o[i] = e && h[i] < 0x8000 ? std::sqrt(std::min(1.f, std::ldexp(1024.f + (h[i] & 1023), e - 25))) : 0; }
    } else {
        const bool bgr = f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        o[0] = p[bgr ? 2 : 0] / 255.f, o[1] = p[1] / 255.f, o[2] = p[bgr ? 0 : 2] / 255.f;
    }
}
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

// Une petite photo de l'écran pendant l'essai d'un modèle inconnu, dans cache : de quoi comprendre un échec
std::atomic<int> g_shot{0};           // 1 demandée, 2 en route
char g_shotName[32] = "";
ID3D12Resource* g_shotBuf = nullptr;
D3D12_PLACED_SUBRESOURCE_FOOTPRINT g_shotFp{};
int g_shotWait = 0;
void saveShot(const uint8_t* p, UINT w, UINT h, UINT pitch, DXGI_FORMAT f) {
    const int W = 640, H = std::max(1, int(640ull * h / w));
    const int row = (W * 3 + 3) & ~3;
    std::vector<uint8_t> o(54 + size_t(row) * H);
    auto put = [&](int at, uint32_t v) { memcpy(&o[at], &v, 4); };
    o[0] = 'B', o[1] = 'M', put(2, (uint32_t)o.size()), put(10, 54), put(14, 40), put(18, W), put(22, H), o[26] = 1, o[28] = 24;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        const uint8_t* s = p + size_t(uint64_t(y) * h / H) * pitch + size_t(uint64_t(x) * w / W) * (f == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4);
        uint8_t* d = &o[54 + size_t(H - 1 - y) * row + x * 3];
        uint32_t v;
        memcpy(&v, s, 4);
        if (f == DXGI_FORMAT_R10G10B10A2_UNORM || f == DXGI_FORMAT_R10G10B10A2_TYPELESS) d[2] = uint8_t(v >> 2), d[1] = uint8_t(v >> 12), d[0] = uint8_t(v >> 22);
        else if (f == DXGI_FORMAT_R16G16B16A16_FLOAT) for (int k = 0; k < 3; k++) {
            uint16_t q;
            memcpy(&q, s + k * 2, 2);
            const int e = q >> 10 & 31;
            d[2 - k] = uint8_t(255 * std::sqrt(std::clamp(e && q < 0x8000 ? std::ldexp(1024.f + (q & 1023), e - 25) : 0.f, 0.f, 1.f)));
        } else if (f == DXGI_FORMAT_B8G8R8A8_UNORM || f == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) memcpy(d, s, 3);
        else d[2] = s[0], d[1] = s[1], d[0] = s[2];
    }
    if (FILE* out = _wfopen((g_paths.dir + L"\\cache\\" + wide(g_shotName) + L".bmp").c_str(), L"wb")) fwrite(o.data(), 1, o.size(), out), fclose(out);
}
ID3D12Resource* g_up[kRing] = {};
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
ULONGLONG g_openAt = 0, g_phaseAt = 0, g_firstAt = 0;
int g_phase = 0, g_round = 0, g_fails = 0;
bool g_hiddenSaid = false;
bool g_fresh = false;                // surface refaite pendant cet essai
Entity g_ent;                        // la télé qui porte l'image
Entity g_first;                      // celle d'origine

// ---- Les façons d'entrer dans une télé, de la plus simple à la plus forte
// 0 : on pose la surface. 1 : l'écran est d'abord réveillé par une vidéo du jeu. 2 : une jumelle toute neuve prend la
// place du décor. 3 et 4 : une télé dont on sait qu'elle marche, à la même place, dans un sens puis dans l'autre.
constexpr uint64_t kSure = 0xD7D2BDD6378113FEull;  // prop_am_tv_04b, celle de Homestead
constexpr uint64_t kBlind = 0x672C237754F9D0FFull;  // 2,84 m de large : son écran ne montre aucune surface, même réveillé (contrôlé dans le jeu)
uint64_t g_bodyModel = 0;            // la télé qui porte l'image, jumelle comprise
struct Cadre { int t, b, l, r; };    // la partie de la surface qu'un modèle montre
std::map<uint64_t, Cadre> g_cadres = {  // ces trois-là, vues dans le jeu
    {kSure, {kCut, kH, 0, kW}}, {0xEE565D7A35A64654ull, {0, kH, 0, kW}}, {0x5E8929157760868Eull, {0, kH, 0, kW}}};
std::vector<uint64_t> g_measured;    // celles mesurées chez le joueur
std::wstring cutFile() { return g_paths.dir + L"\\cadres.txt"; }
bool cutKnown() { return g_cadres.count(g_bodyModel) != 0; }
const Cadre kWhole = {0, kH, 0, kW}, kLow = {kCut, kH, 0, kW};
std::map<std::pair<uint64_t, uint64_t>, std::pair<uint64_t, Cadre>> g_here;  // cette télé-là ne fait pas comme son modèle : vu au contrôle
int g_format = 0;                    // le réglage du joueur : 0 auto, 1 entier, 2 bas, 3 haut, 4 centre, 5 en 4:3, 6 en 21:9
Cadre cutNow() {
    const auto h = g_here.find({g_first.a, g_first.b});
    if (h != g_here.end() && h->second.first == g_bodyModel) return h->second.second;
    const auto k = g_cadres.find(g_bodyModel);
    return k == g_cadres.end() ? kWhole : k->second;
}
void applyCut() {
    Cadre c = cutNow();
    if (g_format == 1) c = kWhole;
    else if (g_format == 2) c = kLow;
    else if (g_format == 3) c = {0, kH - kCut, 0, kW};
    else if (g_format == 4) c = {kCut / 2, kH - kCut / 2, 0, kW};
    else if (g_format == 5) { const int m = (c.b - c.t) / 8; c.t += m, c.b -= m; }  // bandes noires en haut et en bas
    else if (g_format == 6) { const int m = (c.r - c.l) * 5 / 42; c.l += m, c.r -= m; }  // et là, sur les côtés
    g_top = c.t, g_bot = c.b, g_left = c.l, g_right = c.r;
}
void recut() {  // la partie visible a changé : les images déjà prêtes ne vont plus
    applyCut();
    std::lock_guard<std::mutex> l(g_mx);
    if (g_on && !g_splash) want();
    std::fill(g_slotOf, g_slotOf + kRing, 0);
}
bool g_small = false;
bool g_lit = false;                  // c'est nous qui avons allumé cette télé
bool g_wasOn = false;                // elle marchait déjà avant nous
Entity g_twin;                       // sa jumelle
bool g_hasTwin = false, g_body = false, g_hid = false, g_noSpawn = false, g_home = false;
Mur g_mur;
std::vector<int> g_ways;             // celles qui restent à essayer
std::vector<int> g_all;              // toutes, pour recommencer
bool g_soft = false;                 // un essai a raté téléphone en main : il cachait peut-être la télé, ça ne compte pas
bool g_wait = false;                 // on attend qu'il soit rangé pour recommencer
ULONGLONG g_bornAt = 0;              // la jumelle est posée depuis
int g_way = 0, g_warm = -1, g_step = 0;  // étape : 0 vidéo demandée, 1 vidéo à l'écran, 2 surface posée
std::map<std::pair<uint64_t, uint64_t>, int> g_sure;  // ces télés-là ont été contrôlées pendant cette partie
std::map<std::string, int> g_known;  // par modèle : la façon qui a marché, -1 aucune (jusqu'à la fin de la partie)
std::string knownKey() { char b[40]; snprintf(b, sizeof(b), "%016llX %d", (unsigned long long)g_mur.model, g_home); return b; }
std::wstring knownFile() { return g_paths.dir + L"\\ecrans.txt"; }
void loadKnown() {
    if (FILE* f = _wfopen(knownFile().c_str(), L"rb")) {
        unsigned long long m;
        int h, w;
        while (fscanf(f, "%llx %d %d", &m, &h, &w) == 3) if (w >= 0 && w <= 4) { char b[40]; snprintf(b, sizeof(b), "%016llX %d", m, h ? 1 : 0), g_known[b] = w; }
        fclose(f);
    }
    if (FILE* f = _wfopen(cutFile().c_str(), L"rb")) {
        unsigned long long m;
        Cadre c;
        while (fscanf(f, "%llx %d %d %d %d", &m, &c.t, &c.b, &c.l, &c.r) == 5)
            if (c.t >= 0 && c.b <= kH && c.b - c.t >= 300 && c.l >= 0 && c.r <= kW && c.r - c.l >= 300 && !g_cadres.count(m)) g_cadres[m] = c, g_measured.push_back(m);
        fclose(f);
    }
}
// Le numéro de la bande vue par le point I : ses couleurs claires et sombres sont connues par les images 1 et 2
bool bandAt(int i, int first, int& band) {
    int on = i < 3 ? 1 : 2, off = 3 - on;
    auto sum = [&](int n) { return g_probe.rgb[n][i][0] + g_probe.rgb[n][i][1] + g_probe.rgb[n][i][2]; };
    if (sum(on) < sum(off)) std::swap(on, off);  // au-dessus de kFlip, c'est l'inverse
    int code = 0;
    for (int n = 0; n < 2; n++) for (int c = 0; c < (n ? 2 : 3); c++) {
        const float hi = g_probe.rgb[on][i][c], lo = g_probe.rgb[off][i][c];
        if (hi - lo < 0.025f) return false;
        if (g_probe.rgb[first + n][i][c] > (hi + lo) / 2) code |= 1 << (n ? c : c + 2);
    }
    band = 0;
    for (int g = code; g; g >>= 1) band ^= g;
    return true;
}
// La partie visible, d'après la bande que montrent quelques points de l'écran dont on connaît la place
void measured(const float* u) {
    int a0, a1, b0, b1;
    if (!bandAt(0, 3, a0) || !bandAt(2, 3, a1) || !bandAt(1, 5, b0) || !bandAt(4, 5, b1)) return tvLog("écran : mesure impossible, couleurs trop proches");
    auto span = [](int p, int q, float at, float to, int size, int& lo, int& hi) {
        const float x = (p + 0.5f) * size / kBands, y = (q + 0.5f) * size / kBands, per = (y - x) / (to - at);
        lo = (int)std::lround(x - at * per), hi = (int)std::lround(x + (1 - at) * per);
    };
    Cadre c;
    span(a0, a1, 0.25f, 0.75f, kH, c.t, c.b), span(b0, b1, u[1], u[4], kW, c.l, c.r);
    const Cadre raw = c;
    if (std::abs(c.t) < 80) c.t = 0;
    if (std::abs(c.t - kCut) < 60) c.t = kCut;
    if (std::abs(c.b - kH) < 80) c.b = kH;
    if (std::abs(c.l) < 90) c.l = 0;
    if (std::abs(c.r - kW) < 90) c.r = kW;
    if (c.t < 0 || c.b > kH || c.b - c.t < 300 || c.l < 0 || c.r > kW || c.r - c.l < 300) return tvLog("écran : mesure écartée (lignes %d à %d, colonnes %d à %d)", raw.t, raw.b, raw.l, raw.r);
    if (cutKnown()) {  // le modèle est connu, cette télé-là est à part
        g_here[{g_first.a, g_first.b}] = {g_bodyModel, c};
        return tvLog("écran : partie visible de cette télé : lignes %d à %d, colonnes %d à %d", c.t, c.b, c.l, c.r);
    }
    g_cadres[g_bodyModel] = c, g_measured.push_back(g_bodyModel);
    if (FILE* f = _wfopen(cutFile().c_str(), L"wb")) {
        for (uint64_t m : g_measured) { const Cadre& k = g_cadres[m]; fprintf(f, "%016llX %d %d %d %d\r\n", (unsigned long long)m, k.t, k.b, k.l, k.r); }
        fclose(f);
    }
    tvLog("écran : partie visible du modèle %016llX : lignes %d à %d, colonnes %d à %d (brut %d à %d, %d à %d)", (unsigned long long)g_bodyModel, c.t, c.b, c.l, c.r, raw.t, raw.b, raw.l, raw.r);
}
void saveKnown() {
    if (FILE* f = _wfopen(knownFile().c_str(), L"wb")) {
        for (auto& k : g_known) if (k.second >= 0) fprintf(f, "%s %d\r\n", k.first.c_str(), k.second);
        fclose(f);
    }
}
bool alive(Entity e) { return e.valid() && ENTITY::DOES_ENTITY_EXIST(e); }
void leaveBody() {  // tout ce qu'une façon a mis en place
    if (g_warm >= 0) tvWarmEnd(g_ent, g_warm), g_warm = -1;
    if (alive(g_ent)) vh::invoke<void>(kUnbind, g_ent);
    if (g_lit && !g_wasOn && alive(g_first)) vh::invoke<void>(kLight, g_first, FALSE);  // rendue éteinte, comme on l'a trouvée
    g_lit = false;
    if (g_hid && alive(g_first)) ENTITY::SET_ENTITY_VISIBLE(g_first, TRUE);
    g_hid = false;
    if (g_hasTwin && alive(g_twin)) {
        alignas(16) Entity e = g_twin;
        OBJECT::DELETE_OBJECT((Any)&e);
    }
    g_bodyModel = 0, applyCut();
    if (g_hasTwin) g_hasTwin = false, g_body = true;  // on remesure l'originale
    g_ent = g_first;
}
bool twin(uint64_t model, bool same, bool turned) {
    Vector3 at = ENTITY::GET_ENTITY_COORDS(g_first, FALSE), rot = ENTITY::GET_ENTITY_ROTATION(g_first, 2);
    const Vector3 n = g_mur.n;
    float grow = 1;
    if (same) at.x += n.x * 0.004f, at.y += n.y * 0.004f, at.z += n.z * 0.004f;  // d'un cheveu devant, si l'original refuse de se cacher
    else {
        alignas(16) float mn[4]{}, mx[4]{};
        vh::invoke<void>(0x2FAB58182347222Aull, model, (Any)mn, (Any)mx);
        alignas(16) float on[4]{}, ox[4]{};
        vh::invoke<void>(0x2FAB58182347222Aull, g_mur.model, (Any)on, (Any)ox);
        grow = std::clamp(std::max(ox[0] - on[0], ox[1] - on[1]) / std::max(0.1f, mx[0] - mn[0]), 0.3f, 4.f);  // aussi large que l'originale
        if (std::fabs(grow - 1) < 0.03f) grow = 1;
        if (grow < 0.8f) return tvLog("écran : télé trop petite pour la remplacer (%.2f)", grow), g_small = true, false;  // rapetissée, elle ne montrerait pas toute l'image
        for (int k = 0; k < 3; k++) mn[k] *= grow, mx[k] *= grow;
        const float h = std::atan2(n.x, -n.y) + (turned ? 3.14159265f : 0), cx = (mn[0] + mx[0]) / 2, cy = (mn[1] + mx[1]) / 2, half = (mx[1] - mn[1]) / 2 - 0.01f;
        const float s = std::sin(h), c = std::cos(h);
        rot = {};
        rot.z = h;
        at.x = g_mur.c.x - n.x * half - (cx * c - cy * s), at.y = g_mur.c.y - n.y * half - (cx * s + cy * c), at.z = g_mur.c.z - (mn[2] + mx[2]) / 2;
    }
    // la même télé est forcément chargée ; l'autre, peut-être pas
    vh::invoke<void>(0x9DB903CF05D701C5ull, model, FALSE);
    for (int i = 0; i < 90 && !vh::invoke<BOOL>(0x622A2E49ED7C4747ull, model); i++) WAIT(0);
    if (!vh::invoke<BOOL>(0x622A2E49ED7C4747ull, model)) return tvLog("écran : le modèle %016llX ne se charge pas", (unsigned long long)model), false;
    if (!alive(g_first)) return false;
    Object o{};
    if (!spawnObject(model, at, &o) || !alive(o)) return tvLog("écran : la jumelle n'a pas pu être posée"), false;
    g_twin = o, g_hasTwin = true;
    ENTITY::FREEZE_ENTITY_POSITION(o, TRUE);
    ENTITY::SET_ENTITY_COLLISION(o, FALSE, FALSE, FALSE);
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(o, at, FALSE, FALSE, FALSE, 0);
    ENTITY::SET_ENTITY_ROTATION(o, rot, 2, TRUE);
    if (grow != 1) vh::invoke<void>(0xCC3E4B57B7CE42ABull, o, grow);
    if (same) OBJECT::SET_OBJECT_TINT_INDEX(o, OBJECT::GET_OBJECT_TINT_INDEX(g_first));
    if (const int in = INTERIOR::GET_INTERIOR_FROM_ENTITY(g_first)) INTERIOR::FORCE_ROOM_FOR_ENTITY(o, in, INTERIOR::GET_ROOM_KEY_FROM_ENTITY(g_first));
    ENTITY::SET_ENTITY_VISIBLE(o, TRUE);
    ENTITY::SET_ENTITY_VISIBLE(g_first, FALSE), g_hid = true;
    g_ent = o, g_body = grow == 1, g_bornAt = GetTickCount64();
    tvLog("écran : jumelle %016llX posée (taille %.2f), original caché : %s", (unsigned long long)model, grow, ENTITY::IS_ENTITY_VISIBLE(g_first) ? "non" : "oui");
    return true;
}
bool nextWay() {  // passe à la façon suivante ; faux s'il n'y en a plus
    for (;;) {
        leaveBody();
        if (g_ways.empty()) return false;
        g_way = g_ways.front(), g_ways.erase(g_ways.begin());
        char b[24];
        snprintf(b, sizeof(b), "essai %d", g_way), setMark(b);
        if (g_way >= 2) {
            static int refused = 0;  // le jeu ne veut pas créer d'objet : on n'insiste pas de la partie
            if (g_noSpawn || refused >= 2) continue;
            if (!twin(g_way == 2 ? g_mur.model : kSure, g_way == 2, g_way == 4)) { refused += !g_small, g_small = false; continue; }
            refused = 0;
        }
        g_step = 2;
        if (g_way >= 1 && (g_warm = tvWarmStart()) >= 0) g_step = 0;
        g_openAt = g_phaseAt = GetTickCount64(), g_phase = -1, g_round = 0, g_probe.ask = 0, g_copies = 0;
        const uint64_t m = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, g_ent);
        g_bodyModel = m, applyCut();
        tvLog("écran : façon %d%s, modèle %016llX, %u écrans (#%08X), sur l'objet #%08X, dessinable %d", g_way, g_way && g_step ? " (le jeu refuse la vidéo de réveil)" : "", (unsigned long long)m, vh::invoke<uint32_t>(0xBB2B5BD41887D70Dull, m),
              vh::invoke<uint32_t>(0x667EB624B4425D48ull, m, 0), vh::invoke<uint32_t>(0x0966BC4A9F574FC6ull, g_ent, 0), ENTITY::DOES_ENTITY_HAVE_DRAWABLE(g_ent));
        return true;
    }
}
void splash(int n) {
    std::lock_guard<std::mutex> l(g_mx);
    g_splash = n, g_direct = false;
    std::fill(g_slotOf, g_slotOf + kRing, 0);  // la taille visible a pu changer
    want();
}
void bind() {
    vh::invoke<void>(kLight, g_ent, TRUE), g_lit = true;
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
bool ecranOuvre(const GameTv& tv, const Mur& m) {
    if (g_dead || !tv.hasEntity) return false;
    static bool first = true;
    if (first) {
        first = false;
        const std::string was = mark();  // le jeu s'est arrêté pendant un essai ? on n'insiste pas
        const int way = was.rfind("essai ", 0) == 0 ? atoi(was.c_str() + 6) : 0;
        if (was.find("sans") != std::string::npos || way >= 2) g_noSpawn = true, setMark("ok sans");  // c'est la jumelle qui l'a gêné : plus jamais
        else if (was.rfind("essai", 0) == 0) setMark("arret");
        if (!g_noSpawn && (was.rfind("essai", 0) == 0 || was.rfind("arret", 0) == 0)) return g_dead = true, tvLog("écran : désactivé après un arrêt du jeu (efface ecran.txt pour réessayer)"), false;
        loadKnown();
    }
    g_first = g_ent = tv.entity, g_mur = m, g_home = tv.homestead != 0, g_wasOn = g_home || tv.movieOn || tv.movie >= 0;
    g_hasTwin = g_hid = g_body = false, g_warm = -1;
    auto k = g_known.find(knownKey());
    if (k != g_known.end() && k->second < 0) return tvLog("écran : cette télé n'accepte pas l'image, déjà essayé"), false;
    // une télé éteinte ne prend jamais la surface telle quelle : on commence par la réveiller et l'allumer
    if (m.model == kBlind) g_ways = {3, 4};  // celle-là, on le sait : inutile de faire attendre devant des essais ratés
    else g_ways = {1, 2, 3, 4, 0};
    if (k != g_known.end()) {
        g_ways.erase(std::remove(g_ways.begin(), g_ways.end(), k->second), g_ways.end());
        g_ways.insert(g_ways.begin(), k->second);
    }
    g_all = g_ways, g_soft = g_wait = false;
    g_fresh = g_hiddenSaid = false;
    g_verdict = Ecran::Essai;
    g_look = true, g_on = true, g_firstAt = GetTickCount64();
    if (!nextWay()) return g_on = false, g_verdict = Ecran::Non, false;
    splash(0);  // après : la partie visible dépend de la télé retenue
    return true;
}
bool ecranCorps(Entity& e) {
    if (!g_body) return false;
    g_body = false, e = g_ent;
    return true;
}
bool ecranNeuve() { return !g_known.count(knownKey()) && !g_home; }
void ecranFerme(const GameTv&) {
    if (g_verdict == Ecran::Non) return;
    if (g_verdict == Ecran::Essai) setMark(g_noSpawn ? "ok sans" : "ok");  // quittée pendant le contrôle : ce n'est pas un plantage
    g_on = false, g_verdict = Ecran::Non;
    leaveBody(), g_body = false;
    // la surface reste pour la prochaine fois : le jeu la rendra en se fermant
    std::lock_guard<std::mutex> l(g_mx);
    g_video = g_ui = nullptr, g_splash = 0, g_direct = false;
    std::fill(g_slotOf, g_slotOf + kRing, 0);
}
void ecranImage(FrameP v, FrameP u) {
    std::lock_guard<std::mutex> l(g_mx);
    const bool direct = v && !u && !g_splash && g_ahead && g_pitch;
    if (g_direct != direct) {
        g_direct = direct;
        if (!direct) g_video.reset();  // la composer ici, même si elle vient de passer
        g_cv.notify_one();
    }
    if (g_video == v && g_ui == u) return;
    g_video = v, g_ui = u;
    if (!g_splash && !direct) want();
}
Ecran ecranTick(const float* clip, float aspect, bool phone, const std::function<bool(float, float)>& clear) {
    static int barriers = 0, told = 0;
    static uint32_t views = 0;
    if (g_verdict == Ecran::Oui && told < 12 && (views != g_views || barriers != g_barriers)) {  // le jeu a retouché notre surface pendant qu'elle sert
        told++, views = g_views, barriers = g_barriers;
        tvLog("écran : le jeu a retouché la surface : %d changements, dernier %X, lue en %X, vues %X, première vue %u", barriers, g_layout.load() != ~0u ? g_layout.load() : g_state.load(), g_readLayout.load() != ~0u ? g_readLayout.load() : g_readState.load(), views, g_view.load());
    }
    if (g_verdict != Ecran::Essai) return g_verdict;
    const ULONGLONG now = GetTickCount64();
    auto end = [&](bool ok, const char* why, bool more = true) {  // MORE : une autre façon peut réussir
        tvLog("écran : façon %d, %s (%s). surface %s, format %u, vue %u, %u niveaux, %d changements d'état du jeu, dernier %X, lue en %X, vues %X, %d copies", g_way, ok ? "l'image est bien dans la télé" : "l'image n'y est pas", why, g_rt.load() ? "trouvée" : "jamais vue",
              g_fmt.load(), g_view.load(), g_mips.load(), g_barriers.load(), g_layout.load() != ~0u ? g_layout.load() : g_state.load(), g_readLayout.load() != ~0u ? g_readLayout.load() : g_readState.load(), g_views.load(), g_copies.load());
        const bool before = g_known.count(knownKey()) && g_known[knownKey()] == g_way;
        if (!ok && !g_fresh && g_good && before) {  // elle marchait avant : le jeu l'a peut-être reprise, on en refait une
            g_fresh = true, g_id = -1, g_phase = -1, g_round = 0, g_openAt = g_phaseAt = now, g_probe.ask = 0, g_copies = 0;
            return g_verdict;
        }
        if (!ok && more && nextWay()) return splash(0), g_verdict;
        if (!ok && more && g_soft) {  // rien n'a marché, mais le téléphone gênait : la première façon reste, on recommencera sans lui
            g_ways = g_all, g_soft = false, g_wait = true;
            if (nextWay()) return tvLog("écran : on recommencera téléphone rangé"), splash(0), g_verdict;
        }
        setMark(g_noSpawn ? "ok sans" : "ok");
        if (ok) g_good = true, g_fails = 0, g_sure[{g_first.a, g_first.b}] = g_way;
        if (ok || more) {
            if (!g_known.count(knownKey()) || g_known[knownKey()] != (ok ? g_way : -1)) g_known[knownKey()] = ok ? g_way : -1, saveKnown();
        }
        if (!ok) {
            g_on = false;
            if (++g_fails >= 6) g_dead = true;
            leaveBody();
        }
        splash(0);
        return g_verdict = ok ? Ecran::Oui : Ecran::Rate;
    };
    if (!alive(g_ent)) return end(false, "la télé a disparu", false);
    if (g_step == 0) {  // la vidéo du jeu se charge
        if (g_hasTwin && now - g_bornAt < 1500 && (now - g_bornAt < 500 || !ENTITY::DOES_ENTITY_HAVE_DRAWABLE(g_ent))) return g_openAt = now, g_verdict;  // qu'elle soit vraiment là
        const bool ready = tvWarmReady(g_warm);
        if (!ready && now - g_openAt < 2500) return g_verdict;
        if (!ready) tvLog("écran : la vidéo de réveil ne vient pas"), tvWarmEnd(Entity{}, g_warm), g_warm = -1, g_step = 2;
        else tvLog("écran : réveil, réponse %d, au bout de %llu ms", tvWarmPut(g_ent, g_warm), now - g_openAt), g_step = 1;
        g_openAt = now;
        return g_verdict;
    }
    if (g_step == 1) {
        if (now - g_openAt < 300) return g_verdict;
        tvWarmEnd(g_ent, g_warm), g_warm = -1, g_step = 2, g_openAt = now;
        return g_verdict;
    }
    if (g_phase < 0) {
        if (g_listen == 0) return now - g_openAt > 2000 ? end(false, "carte graphique muette", false) : g_verdict;
        if (g_listen != 1 || !prepare()) return end(false, "pas de surface", false);
        g_phase = 0, g_openAt = g_phaseAt = now;
        const auto k = g_sure.find({g_first.a, g_first.b});
        if (k != g_sure.end() && k->second == g_way && !g_fresh && cutKnown()) return end(true, "déjà contrôlée");
        return g_verdict;
    }
    if (!g_rt || !g_copies) return now - g_openAt > 2500 ? end(false, "surface absente") : g_verdict;
    // Six points : sur trois lignes, un à gauche et un à droite, les plus écartés qu'on voie vraiment. Une télé à moitié
    // hors de l'écran, derrière le joueur ou pendant qu'il tient le téléphone ne prouve rien : on montre la vidéo et on attend.
    static float pu[6];
    auto look = [&](int i, float u) {
        const float v = 0.25f + 0.25f * (i % 3);
        float p[4];
        for (int k = 0; k < 4; k++) p[k] = (clip[k] * (1 - u) + clip[4 + k] * u) * (1 - v) + (clip[8 + k] * (1 - u) + clip[12 + k] * u) * v;
        if (p[3] < 0.1f) return false;
        g_probe.x[i] = p[0] / aspect / p[3] * 0.5f + 0.5f, g_probe.y[i] = 0.5f - p[1] / p[3] * 0.5f;
        return g_probe.x[i] > 0.02f && g_probe.x[i] < 0.98f && g_probe.y[i] > 0.03f && g_probe.y[i] < 0.97f && clear(u, v);
    };
    if (g_probe.ask == 0) {
        static ULONGLONG checked = 0;
        if (g_wait && phone) return g_openAt = g_phaseAt = now, g_verdict;
        g_wait = false;
        const bool due = g_phase > 0 && now - g_phaseAt > 260;  // le moment de regarder
        bool any = false;
        if (clip && !due && (g_phase > 0 || now - checked <= 60)) {  // entre deux coups d'œil
            if (g_phase == 0) return g_verdict;
            any = true;
        } else if (clip && (due || (g_phase == 0 && now - checked > 60))) {
            checked = now;
            for (int r = 0; r < 3; r++) {
                bool two = true;
                for (int side = 0; side < 2; side++) {
                    const int i = r + side * 3;
                    bool ok = false;
                    if (g_phase >= 2) ok = g_probe.in[i] && look(i, pu[i]);
                    else for (float d : {0.17f, 0.28f, 0.40f}) if (!ok && look(i, side ? 1 - d : d)) ok = true, pu[i] = side ? 1 - d : d;
                    two &= ok;
                }
                g_probe.in[r] = g_probe.in[r + 3] = two, any |= two;
            }
            // un modèle jamais mesuré : il faut voir l'écran en entier. En attendant, la vidéo passe ; on n'insiste pas plus de vingt secondes
            if (!cutKnown() && (g_phase >= 3 || now - g_firstAt < 20000)) any = g_probe.in[0] && g_probe.in[1] && g_probe.in[2];
        }
        if (!any) {
            if (g_phase || !g_hiddenSaid) {
                if (!g_hiddenSaid) g_hiddenSaid = true, tvLog("écran : télé mal visible, contrôle remis à plus tard");
                splash(0);
            }
            g_phase = 0, g_phaseAt = g_openAt = now;
            return g_verdict;
        }
        if (g_phase == 0) {
            if (now - g_phaseAt > 150) g_phase = 1, g_phaseAt = now, splash(1);
            return g_verdict;
        }
        if (!due) return g_verdict;
        if (g_phase == 1 && !g_round) snprintf(g_shotName, sizeof(g_shotName), "tele-%08X-%d", unsigned(g_mur.model >> 32), g_way), g_shot = g_shot ? g_shot.load() : 1;
        g_probe.phase = g_phase, g_probe.ask = 1;
    } else if (g_probe.ask == 3) {
        g_probe.ask = 0;
        if (g_phase == 1) { g_phase = 2, g_phaseAt = now, splash(2); return g_verdict; }
        if (g_phase >= 3 && g_phase < 6) { g_phase++, g_phaseAt = now, splash(g_phase); return g_verdict; }
        if (g_phase == 6) {
            measured(pu);
            g_cadres.insert({g_bodyModel, kWhole});  // mesure ratée : en entier, et on ne recommence pas de toute la partie
            recut();
            return end(true, "contrôlé et mesuré");
        }
        const auto& L = g_probe.luma;
        float best = 0;
        float seen[3] = {};  // par ligne : positif, l'image est à l'endroit ; négatif, on y voit le haut de la surface
        for (int i = 0; i < 3; i++) if (g_probe.in[i]) {
            const float a = L[1][i] - L[1][i + 3], b = L[2][i + 3] - L[2][i];
            seen[i] = a > 0 && b > 0 ? std::min(a, b) : a < 0 && b < 0 ? std::max(a, b) : 0;
            best = std::max(best, std::fabs(seen[i]));
        }
        const int r = g_probe.in[1] ? 1 : g_probe.in[0] ? 0 : 2;
        tvLog("écran : contrôle %d, écart de lumière %.3f (gauche %.2f puis %.2f, droite %.2f puis %.2f ; lignes %d%d%d : %.2f %.2f %.2f)", g_round + 1, best, L[1][r], L[2][r], L[1][r + 3], L[2][r + 3], g_probe.in[0], g_probe.in[1], g_probe.in[2], seen[0], seen[1], seen[2]);
        const bool all = g_probe.in[0] && g_probe.in[1] && g_probe.in[2];
        if (best > 0.05f && !cutKnown() && all) { g_phase = 3, g_phaseAt = now, splash(3); return g_verdict; }
        if (best > 0.05f && cutKnown()) {  // la télé fait-elle comme son modèle ? Sinon on prend ce qu'on voit
            auto fits = [&](const Cadre& c) {
                for (int i = 0; i < 3; i++) if (std::fabs(seen[i]) > std::max(0.04f, best * 0.3f) && (seen[i] > 0) != (c.t + (0.25f + 0.25f * i) * (c.b - c.t) >= kFlip)) return false;
                return true;
            };
            if (!fits(cutNow())) {
                const Cadre* c = fits(kWhole) ? &kWhole : fits(kLow) ? &kLow : nullptr;
                tvLog("écran : cette télé ne montre pas la même partie que son modèle : %s", c == &kWhole ? "tout" : c ? "le bas" : "à mesurer");
                if (c) g_here[{g_first.a, g_first.b}] = {g_bodyModel, *c}, recut();
                else if (all) { g_phase = 3, g_phaseAt = now, splash(3); return g_verdict; }
            }
        }
        if (best > 0.05f) return end(true, "contrôlé");
        const int last = g_ways.empty() || g_home ? 3 : g_way == 0 || g_way == 3 ? 1 : 2;
        if (phone) g_soft = true;
        if (++g_round >= (phone ? 1 : last)) return end(false, phone ? "contrôle raté, téléphone en main" : "contrôle raté");
        bind();  // une fois de plus : l'objet a pu être rechargé entre-temps
        g_phase = 1, g_phaseAt = now, splash(1);
    } else if (now - g_openAt > 8000) return end(false, "contrôle impossible", false);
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
            { std::lock_guard<std::mutex> l(g_mx); g_pitch = 0, g_ready = -1; }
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
        static int slot = 0;
        if (age > 6 || g_barriers > 0) {
            std::lock_guard<std::mutex> l(g_mx);
            static uint64_t went = 0;  // la dernière image de vidéo partie
            if (g_direct) {
                const uint64_t now = g_shown();
                int k = -1;
                for (int i = 0; i < kRing; i++) if (g_slotOf[i] && g_slotOf[i] <= now && (k < 0 || g_slotOf[i] > g_slotOf[k])) k = i;
                static uint64_t missed = 0;
                if (k >= 0 && g_slotOf[k] < now && missed != now) missed = now, g_lateFrames++;
                if (k >= 0 && (g_slotOf[k] != went || age == 7)) slot = k, went = g_slotOf[k], fresh = true;
                g_sent = g_pxSerial;
            } else if (g_pxSerial != g_sent && g_ready >= 0) went = 0, slot = g_ready, g_sent = g_pxSerial, fresh = true;
            else if (g_pxSerial != g_sent && g_px.size() == size_t(kW) * kH) {  // la toute première
                for (int y = 0; y < kH; y++) memcpy(g_map[0] + size_t(y) * g_fp.Footprint.RowPitch, &g_px[size_t(y) * kW], size_t(kW) * 4);
                slot = g_ready = 0, g_pitch = g_fp.Footprint.RowPitch, g_sent = g_pxSerial, fresh = true;
            }
        }
        if (fresh) {
            ID3D12GraphicsCommandList7* l7 = nullptr;
            const bool seven = g_bar7 && SUCCEEDED(cl->QueryInterface(IID_PPV_ARGS(&l7)));
            D3D12_TEXTURE_COPY_LOCATION dst{rt, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}}, src{g_up[slot], D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            dst.SubresourceIndex = 0, src.PlacedFootprint = g_fp;
            if (seven) {
                const auto lay = g_readLayout == ~0u ? D3D12_BARRIER_LAYOUT_GENERIC_READ : (D3D12_BARRIER_LAYOUT)g_readLayout.load();
                static ID3D12Resource* mine = nullptr;  // celle qu'on a rangée nous-mêmes, et combien de fois le jeu y avait touché
                static int touched = 0;
                static D3D12_BARRIER_LAYOUT kept = lay;
                const bool same = mine == rt && touched == g_barriers;
                D3D12_TEXTURE_BARRIER t{};
                if (same) t.SyncBefore = D3D12_BARRIER_SYNC_ALL, t.AccessBefore = D3D12_BARRIER_ACCESS_SHADER_RESOURCE, t.LayoutBefore = kept;  // attendre que le jeu ait fini de la lire
                else t.SyncBefore = D3D12_BARRIER_SYNC_NONE, t.AccessBefore = D3D12_BARRIER_ACCESS_NO_ACCESS, t.LayoutBefore = D3D12_BARRIER_LAYOUT_UNDEFINED, t.Flags = D3D12_TEXTURE_BARRIER_FLAG_DISCARD;  // tout est réécrit
                t.SyncAfter = D3D12_BARRIER_SYNC_COPY, t.AccessAfter = D3D12_BARRIER_ACCESS_COPY_DEST, t.LayoutAfter = D3D12_BARRIER_LAYOUT_COPY_DEST;
                t.pResource = rt, t.Subresources.IndexOrFirstMipLevel = 0xFFFFFFFF;
                D3D12_BARRIER_GROUP g{};
                g.Type = D3D12_BARRIER_TYPE_TEXTURE, g.NumBarriers = 1, g.pTextureBarriers = &t;
                g_bar7(l7, 1, &g);
                cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                t.SyncBefore = D3D12_BARRIER_SYNC_COPY, t.AccessBefore = D3D12_BARRIER_ACCESS_COPY_DEST, t.LayoutBefore = D3D12_BARRIER_LAYOUT_COPY_DEST, t.Flags = D3D12_TEXTURE_BARRIER_FLAG_NONE;
                t.SyncAfter = D3D12_BARRIER_SYNC_ALL, t.AccessAfter = D3D12_BARRIER_ACCESS_SHADER_RESOURCE, t.LayoutAfter = lay;
                g_bar7(l7, 1, &g);
                mine = rt, touched = g_barriers, kept = lay;
            } else {
                D3D12_RESOURCE_BARRIER b{};
                b.Transition = {rt, 0, g_readState == ~0u ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : (D3D12_RESOURCE_STATES)g_readState.load(), D3D12_RESOURCE_STATE_COPY_DEST};
                g_bar(cl, 1, &b);
                cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
                std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
                g_bar(cl, 1, &b);
            }
            if (l7) l7->Release();
            g_copies++;
        }
    }
    if (g_shot == 1) {
        auto bb = (ID3D12Resource*)in->backBuffer;
        const D3D12_RESOURCE_DESC bd = bb->GetDesc();
        UINT64 total = 0;
        dev->GetCopyableFootprints(&bd, 0, 1, 0, &g_shotFp, nullptr, nullptr, &total);
        const D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_READBACK};
        D3D12_RESOURCE_DESC rd{};
        rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, rd.Width = total, rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1, rd.SampleDesc.Count = 1, rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&g_shotBuf)))) g_shot = 0;
        else {
            D3D12_RESOURCE_BARRIER b{};
            b.Transition = {bb, 0, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE};
            g_bar(cl, 1, &b);
            D3D12_TEXTURE_COPY_LOCATION dst{g_shotBuf, D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}}, src{bb, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            dst.PlacedFootprint = g_shotFp, src.SubresourceIndex = 0;
            cl->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
            std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
            g_bar(cl, 1, &b);
            g_shotWait = 0, g_shot = 2;
        }
    } else if (g_shot == 2 && ++g_shotWait > 8) {
        uint8_t* m = nullptr;
        if (SUCCEEDED(g_shotBuf->Map(0, nullptr, (void**)&m))) {
            saveShot(m, g_shotFp.Footprint.Width, g_shotFp.Footprint.Height, g_shotFp.Footprint.RowPitch, (DXGI_FORMAT)in->format);
            const D3D12_RANGE none{0, 0};
            g_shotBuf->Unmap(0, &none);
        }
        g_shotBuf->Release(), g_shotBuf = nullptr, g_shot = 0;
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
                float s = 0, rgb[3] = {};
                if (g_backIn[i]) for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++) {
                    const uint8_t* at = m + g_backFp[i].Offset + y * g_backFp[i].Footprint.RowPitch + x * bpp;
                    float c[3];
                    s += bright(at, (DXGI_FORMAT)in->format) / 256, colors(at, (DXGI_FORMAT)in->format, c);
                    for (int k = 0; k < 3; k++) rgb[k] += c[k] / 256;
                }
                g_probe.luma[g_probe.phase][i] = s;
                memcpy(g_probe.rgb[g_probe.phase][i], rgb, sizeof(rgb));
            }
            const D3D12_RANGE none{0, 0};
            g_back->Unmap(0, &none);
        }
        g_probe.ask = 3;
    }
}

void ecranSource(std::function<int(FrameP*, int)> ahead, std::function<uint64_t()> shown) {
    std::lock_guard<std::mutex> l(g_mx);
    g_ahead = std::move(ahead), g_shown = std::move(shown);
}
void ecranFormat(int n) { if (g_format != n) g_format = n, recut(); }
void ecranLumiere(int n) {  // 0 normale, 1 plus claire, 2 plus sombre
    g_gamma = n == 1 ? 0.75f : n == 2 ? 1.35f : 1.f;
    std::lock_guard<std::mutex> l(g_mx);
    if (g_on && !g_splash) want();
    std::fill(g_slotOf, g_slotOf + kRing, 0);  // les images déjà prêtes ont l'ancienne lumière
}
