#include "canvas.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <list>
#include <unordered_map>

namespace {
struct Rect { int x0, y0, x1, y1; };
struct Mask { int w = 0, h = 0, left = 0; std::vector<uint8_t> a; };  // un texte déjà dessiné

HFONT makeFont(int px, int weight) {
    return CreateFontW(-px, 0, 0, 0, weight == 0 ? 400 : weight == 1 ? 600 : 700, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, weight == 1 ? L"Segoe UI Semibold" : L"Segoe UI");
}
HFONT font(int px, int weight) {
    static std::unordered_map<int, HFONT> all;
    HFONT& f = all[px * 4 + weight];
    if (!f) f = makeFont(px, weight);
    return f;
}
const Mask& text(const std::string& s, int px, int weight) {
    static std::unordered_map<std::string, Mask> known;
    static HDC dc = CreateCompatibleDC(nullptr);
    if (known.size() > 700) known.clear();
    const std::string key = std::to_string(px * 4 + weight) + "/" + s;
    auto it = known.find(key);
    if (it != known.end()) return it->second;
    Mask m;
    const std::wstring t = wide(s);
    SelectObject(dc, font(px, weight));
    SIZE z{};
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &z);
    m.w = std::min<int>(z.cx + 6, 2000), m.h = z.cy + 2, m.left = 3;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), m.w, -m.h, 1, 32, BI_RGB};
    void* bits = nullptr;
    if (HBITMAP b = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0)) {
        HGDIOBJ old = SelectObject(dc, b);
        memset(bits, 0, size_t(m.w) * m.h * 4);
        SetBkMode(dc, TRANSPARENT), SetTextColor(dc, RGB(255, 255, 255));
        TextOutW(dc, m.left, 0, t.c_str(), (int)t.size());
        GdiFlush();
        m.a.resize(size_t(m.w) * m.h);
        for (size_t i = 0; i < m.a.size(); i++) m.a[i] = uint8_t(((uint32_t*)bits)[i] >> 8);
        SelectObject(dc, old), DeleteObject(b);
    } else m.w = m.h = 0;
    return known.emplace(key, std::move(m)).first->second;
}
inline uint32_t mul(uint32_t p, uint32_t a) {  // p * a / 255, les quatre voies
    const uint32_t x = (p & 0xFF00FF) * a + 0x800080, y = ((p >> 8) & 0xFF00FF) * a + 0x800080;
    return (((x + ((x >> 8) & 0xFF00FF)) >> 8) & 0xFF00FF) | ((y + ((y >> 8) & 0xFF00FF)) & 0xFF00FF00);
}
inline void over(uint32_t& d, uint32_t s) { d = s >= 0xFF000000u ? s : s + mul(d, 255 - (s >> 24)); }
inline uint32_t premul(uint32_t rgba) {
    const uint32_t a = rgba & 255;
    return mul(0xFF000000u | rgba >> 8, a);
}
float cover(float x, float y, float x0, float y0, float x1, float y1, float r) {
    const float qx = std::fabs(x - (x0 + x1) / 2) - (x1 - x0) / 2 + r, qy = std::fabs(y - (y0 + y1) / 2) - (y1 - y0) / 2 + r;
    const float mx = std::max(qx, 0.f), my = std::max(qy, 0.f);
    return std::clamp(0.5f - (std::sqrt(mx * mx + my * my) + std::min(std::max(qx, qy), 0.f) - r), 0.f, 1.f);
}
uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t o = 0;
    for (int s = 0; s < 32; s += 8) o |= uint32_t(((a >> s) & 255) * (1 - t) + ((b >> s) & 255) * t + 0.5f) << s;
    return o;
}
}  // namespace

FrameP canvasPaint(const std::vector<Cmd>& list) {
    static std::atomic<uint64_t> serial{1};
    auto f = std::make_shared<Frame>();
    const int W = kCanvasW, H = kCanvasH;
    f->w = W, f->h = H, f->t = 0, f->serial = serial++, f->px.assign(size_t(W) * H, 0);
    uint32_t* px = f->px.data();
    std::vector<Rect> clips{{0, 0, W, H}};
    for (const Cmd& c : list) {
        const Rect k = clips.back();
        if (c.k == Cmd::ClipOff) { if (clips.size() > 1) clips.pop_back(); continue; }
        Rect b{std::max(k.x0, (int)std::floor(c.x)), std::max(k.y0, (int)std::floor(c.y)), std::min(k.x1, (int)std::ceil(c.x + c.w)), std::min(k.y1, (int)std::ceil(c.y + c.h))};
        if (c.k == Cmd::ClipOn) { b.x1 = std::max(b.x0, b.x1), b.y1 = std::max(b.y0, b.y1), clips.push_back(b); continue; }
        if (c.k == Cmd::Text) {
            const Mask& m = text(c.s, std::max(6, (int)std::lround(c.h)), c.weight);
            const int tx = (int)std::lround(c.x) - m.left - (c.al == 1 ? (m.w - 6) / 2 : c.al == 2 ? m.w - 6 : 0), ty = (int)std::lround(c.y);
            const uint32_t col = premul(c.c);
            for (int y = std::max(k.y0, ty); y < std::min(k.y1, ty + m.h); y++)
                for (int x = std::max(k.x0, tx); x < std::min(k.x1, tx + m.w); x++)
                    if (const uint8_t a = m.a[size_t(y - ty) * m.w + x - tx]) over(px[y * W + x], mul(col, a));
            continue;
        }
        if (b.x0 >= b.x1 || b.y0 >= b.y1) continue;
        if (c.k == Cmd::Image) {
            if (!c.img || c.img->px.empty()) continue;
            const Bits& i = *c.img;
            const bool same = i.w == (int)std::lround(c.w) && i.h == (int)std::lround(c.h);
            const uint32_t op = (uint32_t)std::lround(c.op * 255);
            const int ox = (int)std::lround(c.x), oy = (int)std::lround(c.y);
            for (int y = b.y0; y < b.y1; y++)
                for (int x = b.x0; x < b.x1; x++) {
                    uint32_t s;
                    if (same) {
                        const int u = x - ox, v = y - oy;
                        if (u < 0 || v < 0 || u >= i.w || v >= i.h) continue;
                        s = i.px[size_t(v) * i.w + u];
                    } else {  // quatre points, pour des bords doux
                        s = 0;
                        for (int q = 0; q < 4; q++) {
                            const float fu = (x + 0.25f + 0.5f * (q & 1) - c.x) / c.w * i.w, fv = (y + 0.25f + 0.5f * (q >> 1) - c.y) / c.h * i.h;
                            if (fu < 0 || fv < 0 || fu >= i.w || fv >= i.h) continue;
                            s += (i.px[size_t((int)fv) * i.w + (int)fu] >> 2) & 0x3F3F3F3F;
                        }
                        if (s >= 0xFC000000u) s |= 0xFF000000u;
                    }
                    if (s) over(px[y * W + x], op >= 255 ? s : mul(s, op));
                }
            continue;
        }
        const float r = std::min({c.r, c.w / 2, c.h / 2}), x1 = c.x + c.w, y1 = c.y + c.h;
        const uint32_t flat = premul(c.c);
        const int e = (int)std::ceil(std::max(r, 1.f)) + 1;
        for (int y = b.y0; y < b.y1; y++) {
            const bool midY = y >= c.y + e && y < y1 - e;
            for (int x = b.x0; x < b.x1; x++) {
                const bool midX = x >= c.x + e && x < x1 - e;
                float a = 1;
                if (c.k == Cmd::Ring) {
                    if (midX && midY && x > c.x + c.line + e && x < x1 - c.line - e && y > c.y + c.line + e && y < y1 - c.line - e) { x = std::max(x, (int)(x1 - c.line - e) - 1); continue; }
                    a = cover(x + 0.5f, y + 0.5f, c.x, c.y, x1, y1, r) - cover(x + 0.5f, y + 0.5f, c.x + c.line, c.y + c.line, x1 - c.line, y1 - c.line, std::max(0.f, r - c.line));
                } else if (!midX && !midY) a = cover(x + 0.5f, y + 0.5f, c.x, c.y, x1, y1, r);
                else if (!midX || !midY) a = cover(x + 0.5f, y + 0.5f, c.x, c.y, x1, y1, 0);
                if (a <= 0) continue;
                if (c.k == Cmd::Hole) { px[y * W + x] = a >= 1 ? 0 : mul(px[y * W + x], (uint32_t)((1 - a) * 255 + 0.5f)); continue; }
                const uint32_t s = c.k == Cmd::Fade ? premul(mix(c.c, c.c2, std::clamp(c.across ? (x + 0.5f - c.x) / c.w : (y + 0.5f - c.y) / c.h, 0.f, 1.f))) : flat;
                over(px[y * W + x], a >= 1 ? s : mul(s, (uint32_t)(a * 255 + 0.5f)));
            }
        }
    }
    return f;
}

float canvasWidth(const std::string& s, float size, int weight) {  // autre fil que la peinture : ses propres polices
    static HDC dc = CreateCompatibleDC(nullptr);
    static std::unordered_map<int, HFONT> fonts;
    static std::unordered_map<std::string, float> known;
    const int px = std::max(6, (int)std::lround(size));
    const std::string key = std::to_string(px * 4 + weight) + "/" + s;
    auto it = known.find(key);
    if (it != known.end()) return it->second;
    if (known.size() > 3000) known.clear();
    HFONT& f = fonts[px * 4 + weight];
    if (!f) f = makeFont(px, weight);
    SelectObject(dc, f);
    const std::wstring t = wide(s);
    SIZE z{};
    GetTextExtentPoint32W(dc, t.c_str(), (int)t.size(), &z);
    return known[key] = (float)z.cx;
}

static std::mutex g_mx;
static std::condition_variable g_cv;
static std::vector<Cmd> g_next;
static bool g_has = false;
static FrameP g_done;
void canvasSubmit(std::vector<Cmd>&& l) {
    static bool started = false;
    std::lock_guard<std::mutex> k(g_mx);
    g_next = std::move(l), g_has = true;
    if (!started) {
        started = true;
        std::thread([] {
            for (;;) {
                std::vector<Cmd> l;
                {
                    std::unique_lock<std::mutex> k(g_mx);
                    g_cv.wait(k, [] { return g_has; });
                    l.swap(g_next), g_has = false;
                }
                FrameP f = canvasPaint(l);
                std::lock_guard<std::mutex> k(g_mx);
                g_done = f;
            }
        }).detach();
    }
    g_cv.notify_one();
}
FrameP canvasFrame() { std::lock_guard<std::mutex> k(g_mx); return g_done; }
