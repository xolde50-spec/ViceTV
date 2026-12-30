#include "web.h"
#include <wincodec.h>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
#include "json.h"
#include "lang.h"

namespace {
struct Out { std::string s; };
struct Run {  // un Edge lancé. Gardé vivant par ses fils ; le numéro dit lequel est le bon
    HANDLE proc = nullptr, job = nullptr, in = nullptr, out = nullptr;
    std::mutex mx;
    std::condition_variable cv;
    std::deque<std::string> q;
    bool dead = false;
    std::map<int, std::function<void(const J&)>> waits;
    int next = 1;
    std::string session, target, frame;
    ~Run() {
        for (HANDLE h : {in, out, proc, job}) if (h) CloseHandle(h);
    }
};
using RunP = std::shared_ptr<Run>;
std::mutex g_wm;
RunP g_run, g_old;       // g_old finit de s'arrêter
bool g_starting = false, g_asleep = false, g_wantErase = false;
WebInfo g_info;
std::shared_ptr<const Bits> g_pic;
std::string g_goal;       // l'adresse voulue
int g_vw = 512, g_vh = 800;
bool g_phone = true;
std::string g_agent, g_major = "140";
int g_ack = -1;           // une image reçue, pas encore accusée
ULONGLONG g_lastAck = 0, g_lastLook = 0, g_sleepAt = 0, g_clickAt = 0;
ULONGLONG g_stepAt = 0;   // un pas de la croix attend sa réponse
bool g_looking = false, g_moved = false;
float g_scale = 1;        // pixels de la vue par pixel de la page

std::string q(const std::string& s) {
    std::string o = "\"";
    char b[8];
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += (char)c;
        else if (c < 32) snprintf(b, sizeof(b), "\\u%04x", c), o += b;
        else o += (char)c;
    }
    return o + "\"";
}
std::string num(double v) { char b[32]; snprintf(b, sizeof(b), "%.2f", v); return b; }

void send(const RunP& r, const char* method, const std::string& params = "{}", std::function<void(const J&)> then = nullptr, bool page = true) {
    if (!r) return;
    std::lock_guard<std::mutex> l(r->mx);
    if (r->dead || (page && r->session.empty())) return;
    const int id = r->next++;
    if (then) r->waits[id] = std::move(then);
    r->q.push_back("{\"id\":" + std::to_string(id) + ",\"method\":\"" + method + "\",\"params\":" + params + (page ? ",\"sessionId\":" + q(r->session) : "") + "}");
    r->cv.notify_one();
}
RunP run() { std::lock_guard<std::mutex> l(g_wm); return g_run; }
bool mine(const RunP& r) { return g_run == r; }  // g_wm est pris

// ---- Dans la page : trouver ce qui se clique, et passer de l'un à l'autre avec la croix
const char kPage[] = R"JS((function(dx,dy,act){
const D=document,W=innerWidth,H=innerHeight,S=window.__vtv||(Object.defineProperty(window,'__vtv',{value:{e:null}}),window.__vtv);
const Q='a[href],button,input:not([type=hidden]),select,textarea,summary,video,audio[controls],iframe,[role=button],[role=link],[role=tab],[role=menuitem],[role=option],[role=checkbox],[role=radio],[role=switch],[role=combobox],[role=textbox],[onclick],[contenteditable=""],[contenteditable=true],[tabindex]:not([tabindex="-1"])';
const box=e=>{let b=e.getBoundingClientRect();if(e.tagName=='A'&&b.height>40){const l=e.getClientRects();if(l.length>1&&!e.firstElementChild)b=l[0]}
 const x=Math.max(0,b.left),y=Math.max(0,b.top),r=Math.min(W,b.right),t=Math.min(H,b.bottom);return r-x<4||t-y<4?null:{x,y,w:r-x,h:t-y,top:b.top,bottom:b.bottom}};
const inside=(e,p)=>{for(;p;p=p.parentNode||p.host)if(p===e)return true;return false};
const seen=(e,b)=>{const R=e.getRootNode();for(const[u,v]of[[.5,.5],[.2,.5],[.8,.5],[.5,.15],[.5,.85]]){const p=(R.elementFromPoint?R:D).elementFromPoint(b.x+b.w*u,b.y+b.h*v);if(p&&(inside(e,p)||(p.tagName=='LABEL'&&p.control==e)))return true}return false};
const stuck=e=>{for(;e&&e.nodeType==1||e&&e.host;e=e.parentNode||e.host)if(e.nodeType==1){const p=getComputedStyle(e).position;if(p=='fixed'||p=='sticky')return true}return false};
const all=()=>{const o=[],go=r=>{for(const e of r.querySelectorAll('*')){if(e.shadowRoot)go(e.shadowRoot);if(!e.matches(Q)||e.disabled)continue;const b=box(e);if(b&&!(b.w>W*.98&&b.h>H*.9)&&seen(e,b))o.push([e,b])}};go(D);return o.filter(([e])=>!(e.matches('[tabindex],[onclick]')&&!e.matches('a,button,input,select,textarea')&&o.some(([f])=>f!==e&&e.contains(f)&&f.matches('a,button,input'))))};
const text=e=>e&&(e.isContentEditable||e.tagName=='TEXTAREA'||(e.tagName=='INPUT'&&!/^(button|submit|reset|checkbox|radio|file|image|range|color)$/i.test(e.type)));
const root=()=>D.scrollingElement||D.documentElement;
const scroller=e=>{for(;e;e=e.parentNode||e.host){if(e.nodeType!=1)continue;if(e===D.body||e===D.documentElement)break;if(e.scrollHeight>e.clientHeight+20&&e.clientHeight>H*.3&&/auto|scroll/.test(getComputedStyle(e).overflowY))return e}return root()};
const deep=()=>{let a=D.activeElement;while(a&&a.shadowRoot&&a.shadowRoot.activeElement)a=a.shadowRoot.activeElement;return a};
if(S.e){const b=S.e.isConnected&&box(S.e);if(!b||!seen(S.e,b))S.e=null}
let edge=0;
if(dx||dy){
 const pick=(c,only)=>{let best=null,sc=1e9;for(const[e,b]of all()){if(e===S.e)continue;const cx=b.x+b.w/2-c.x-c.w/2,cy=b.y+b.h/2-c.y-c.h/2,m=dx?cx*dx:cy*dy;if(m<3)continue;
  const gap=dx?(dx>0?b.x-c.x-c.w:c.x-b.x-b.w):(dy>0?b.y-c.y-c.h:c.y-b.y-b.h);if(gap<-6)continue;
  const off=dx?Math.max(0,b.y-c.y-c.h,c.y-b.y-b.h):Math.max(0,b.x-c.x-c.w,c.x-b.x-b.w);if(dx&&off>0)continue;if(gap>only)continue;
  const s=Math.max(gap,0)+off*2+Math.abs(dx?cy:cx)*.15;if(s<sc)sc=s,best=[e,b]}return best};
 const from=()=>(S.e&&box(S.e))||(dy>0?{x:0,y:-1,w:W,h:1}:dy<0?{x:0,y:H,w:W,h:1}:{x:W/2,y:H/2,w:1,h:1});
 if(!S.e&&dy>=0&&!dx){let f=null;for(const[e,b]of all())if(!f||b.y<f[1].y-4||(Math.abs(b.y-f[1].y)<=4&&b.x<f[1].x))f=[e,b];
  const g=all().filter(([e])=>!stuck(e)).sort((a,b)=>a[1].y-b[1].y||a[1].x-b[1].x)[0];if(g||f)S.e=(root().scrollTop>10&&g||f)[0],dy=0}
 if(dx||dy){
  const c=from();let b=pick(c,dy?H*.5:1e9);const s=scroller(S.e||D.elementFromPoint(W/2,H/2)),top0=s.scrollTop,more=dy<0?top0>1:dy>0?top0+s.clientHeight<s.scrollHeight-2:false;
  if(b&&dy&&more&&stuck(b[0])&&!(S.e&&stuck(S.e)))b=null;
  if(!b&&dy){s.scrollBy({top:dy*H*.5,behavior:'instant'});if(Math.abs(s.scrollTop-top0)>1){if(S.e&&!box(S.e))S.e=null;b=pick(from(),H*.45);if(b&&stuck(b[0]))b=null}else if(S.e||!(b=pick(from(),1e9)))edge=dy}
  if(!b&&dx)edge=2*dx;
  if(b)S.e=b[0];
  if(b&&dy&&!stuck(b[0])){const r=b[0].getBoundingClientRect(),m=H*.12;if(r.height<H*.8){if(r.top<m)s.scrollBy({top:r.top-m,behavior:'instant'});else if(r.bottom>H-m)s.scrollBy({top:r.bottom-H+m,behavior:'instant'})}}
 }}
const e=S.e;let click=false,into=false;
if(act&&e){const a=e.closest&&e.closest('a[target]');if(a)a.removeAttribute('target');
 if(e.tagName=='SELECT'){let i=e.selectedIndex;do i=(i+1)%e.length;while(e.options[i].disabled&&i!=e.selectedIndex);e.selectedIndex=i;e.dispatchEvent(new Event('input',{bubbles:true}));e.dispatchEvent(new Event('change',{bubbles:true}))}else if(e.tagName=='IFRAME')into=true;else click=true}
const b=e&&box(e),f=deep(),t=text(f)?f:null;
return{b:!!b,x:b?b.x/W:0,y:b?b.y/H:0,w:b?b.w/W:0,h:b?b.h/H:0,edge,click,into,title:D.title.slice(0,200),edit:!!t,iframe:!!f&&f.tagName=='IFRAME',secret:!!t&&t.type=='password',solo:!!t&&t.tagName=='INPUT'&&(t.type=='search'||/search/i.test(t.getAttribute('role')||'')||/^(q|query|search)$/i.test(t.name)||(!!t.form&&[...t.form.elements].filter(e=>text(e)).length==1)),value:t&&t.type!='password'?String(t.isContentEditable?t.innerText:t.value).slice(0,250):''}
}))JS";
std::string call(int dx, int dy, bool act) { return "{\"returnByValue\":true,\"userGesture\":true,\"expression\":" + q(std::string(kPage) + "(" + std::to_string(dx) + "," + std::to_string(dy) + "," + (act ? "1" : "0") + ")") + "}"; }

void mouse(const RunP& r, const char* type, float x, float y, const std::string& more = "") {  // X et Y : de 0 à 1
    float w, h;
    { std::lock_guard<std::mutex> l(g_wm); w = g_vw / g_scale, h = g_vh / g_scale; }
    send(r, "Input.dispatchMouseEvent", std::string("{\"type\":\"") + type + "\",\"x\":" + num(x * w) + ",\"y\":" + num(y * h) + more + "}");
}
void clickAt(const RunP& r, float x, float y) {
    mouse(r, "mouseMoved", x, y);
    mouse(r, "mousePressed", x, y, ",\"button\":\"left\",\"buttons\":1,\"clickCount\":1");
    mouse(r, "mouseReleased", x, y, ",\"button\":\"left\",\"clickCount\":1");
    std::lock_guard<std::mutex> l(g_wm);
    g_clickAt = GetTickCount64();
}
void look(const RunP& r, int dx, int dy, bool act) {
    send(r, "Runtime.evaluate", call(dx, dy, act), [r, act, dx, dy](const J& m) {
        const J& v = m["result"]["result"]["value"];
        bool click = false;
        float cx = 0, cy = 0;
        {
            std::lock_guard<std::mutex> l(g_wm);
            if (!mine(r)) return;
            if (dx || dy) g_stepAt = 0;
            g_looking = false;
            if (!v) return;
            WebInfo& i = g_info;
            i.sel = v["b"].n != 0, i.x = (float)v["x"].n, i.y = (float)v["y"].n, i.w = (float)v["w"].n, i.h = (float)v["h"].n;
            const int edge = (int)v["edge"].n;
            i.tops += edge == -1, i.ends += edge == 1, i.lefts += edge == -2;
            i.title = v["title"].str(), i.frame = v["iframe"].n != 0, i.solo = v["solo"].n != 0;
            const bool edit = v["edit"].n != 0;
            // un champ s'est ouvert juste après un clic : c'est qu'on veut y écrire
            if (edit && g_clickAt && GetTickCount64() - g_clickAt < 1200) g_clickAt = 0, i.typeNow++;
            i.edit = edit, i.secret = v["secret"].n != 0, i.value = v["value"].str();
            i.inside += v["into"].n != 0;
            click = act && v["click"].n != 0 && i.sel;
            cx = i.x + i.w / 2, cy = i.y + i.h / 2;
        }
        if (click) clickAt(r, cx, cy);
    });
}

// ---- Les images
int b64(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
std::vector<BYTE> unbase(const std::string& s) {
    std::vector<BYTE> o;
    o.reserve(s.size() * 3 / 4);
    uint32_t v = 0;
    int n = 0;
    for (char c : s) {
        const int k = b64(c);
        if (k < 0) continue;
        v = v << 6 | (uint32_t)k;
        if (++n == 4) o.push_back(BYTE(v >> 16)), o.push_back(BYTE(v >> 8)), o.push_back(BYTE(v)), n = 0, v = 0;
    }
    if (n == 3) o.push_back(BYTE(v >> 10)), o.push_back(BYTE(v >> 2));
    else if (n == 2) o.push_back(BYTE(v >> 4));
    return o;
}
std::shared_ptr<Bits> picture(std::vector<BYTE> d, int w, int h) {
    static thread_local IWICImagingFactory* f = nullptr;
    if (!f) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return nullptr;
    }
    IWICStream* st = nullptr;
    IWICBitmapDecoder* de = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* c = nullptr;
    IWICBitmapScaler* sc = nullptr;
    UINT iw = 0, ih = 0;
    auto o = std::make_shared<Bits>();
    bool ok = SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory(d.data(), (DWORD)d.size())) && SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &de)) &&
              SUCCEEDED(de->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&iw, &ih)) && iw && ih && SUCCEEDED(f->CreateFormatConverter(&c)) &&
              SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    if (ok) {
        o->w = w, o->h = h, o->px.resize(size_t(w) * h);
        if ((int)iw == w && (int)ih == h) ok = SUCCEEDED(c->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)o->px.data()));
        else ok = SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(c, w, h, WICBitmapInterpolationModeLinear)) && SUCCEEDED(sc->CopyPixels(nullptr, w * 4, w * h * 4, (BYTE*)o->px.data()));
    }
    if (sc) sc->Release();
    if (c) c->Release();
    if (fr) fr->Release();
    if (de) de->Release();
    if (st) st->Release();
    return ok ? o : nullptr;
}

// ---- Edge
std::wstring reg(HKEY root, const wchar_t* exe) {
    wchar_t p[1024];
    DWORD n = sizeof(p);
    return RegGetValueW(root, (std::wstring(L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + exe).c_str(), nullptr, RRF_RT_REG_SZ, nullptr, p, &n) == ERROR_SUCCESS ? p : L"";
}
std::wstring browserExe() {  // Edge, sinon Chrome
    std::vector<std::wstring> v;
    for (const wchar_t* e : {L"ProgramFiles(x86)", L"ProgramFiles"}) {
        wchar_t p[512];
        if (GetEnvironmentVariableW(e, p, 512)) v.push_back(std::wstring(p) + L"\\Microsoft\\Edge\\Application\\msedge.exe");
    }
    for (const wchar_t* e : {L"msedge.exe", L"chrome.exe"}) for (HKEY k : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) v.push_back(reg(k, e));
    for (auto& p : v) if (!p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return p;
    return L"";
}
std::wstring profile() { return g_paths.dir + L"\\web"; }
void eraseTree(const std::wstring& d) {  // seulement notre dossier « web »
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((d + L"\\*").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(f.cFileName, L".") || !wcscmp(f.cFileName, L"..")) continue;
        const std::wstring p = d + L"\\" + f.cFileName;
        if (f.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? RemoveDirectoryW(p.c_str()) : DeleteFileW(p.c_str());
        else if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) eraseTree(p);
        else SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL), DeleteFileW(p.c_str());
    } while (FindNextFileW(h, &f));
    FindClose(h);
    RemoveDirectoryW(d.c_str());
}
void fail(const std::string& why) {
    std::lock_guard<std::mutex> l(g_wm);
    g_info.error = why, g_info.loading = false;
}
void applyView(const RunP& r) {
    int w, h;
    bool ph;
    float k;
    std::string major, agent;
    {
        std::lock_guard<std::mutex> l(g_wm);
        w = g_vw, h = g_vh, ph = g_phone, major = g_major, agent = g_agent;
        k = g_scale = ph ? 1.3f : 1.f;
    }
    // une page de téléphone sur le téléphone, une page d'ordinateur sur la télé
    const std::string lang = std::string(kLangs[g_lang].hl) + (g_lang == 1 ? "" : ",en;q=0.8");
    const std::string ua = ph ? "Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/" + major + ".0.0.0 Mobile Safari/537.36" : agent;
    send(r, "Emulation.setUserAgentOverride", "{\"userAgent\":" + q(ua) + ",\"acceptLanguage\":" + q(lang) + ",\"userAgentMetadata\":{\"brands\":[{\"brand\":\"Chromium\",\"version\":" + q(major) + "},{\"brand\":\"Microsoft Edge\",\"version\":" + q(major) +
         "}],\"platform\":" + (ph ? "\"Android\"" : "\"Windows\"") + ",\"platformVersion\":\"10\",\"architecture\":" + (ph ? "\"\"" : "\"x86\"") + ",\"model\":" + (ph ? "\"K\"" : "\"\"") + ",\"mobile\":" + (ph ? "true" : "false") + "}}");
    send(r, "Emulation.setDeviceMetricsOverride", "{\"width\":" + std::to_string((int)std::lround(w / k)) + ",\"height\":" + std::to_string((int)std::lround(h / k)) + ",\"deviceScaleFactor\":" + num(k) + ",\"mobile\":" + (ph ? "true" : "false") + "}");
    send(r, "Page.stopScreencast");
    send(r, "Page.startScreencast", "{\"format\":\"jpeg\",\"quality\":82,\"maxWidth\":" + std::to_string(w) + ",\"maxHeight\":" + std::to_string(h) + "}");
}
void navigate(const RunP& r, const std::string& url) {
    send(r, "Page.navigate", "{\"url\":" + q(url) + "}", [r](const J& m) {
        const std::string e = m["result"]["errorText"].str();
        std::lock_guard<std::mutex> l(g_wm);
        if (!mine(r) || e.empty() || e == "net::ERR_ABORTED") return;
        g_info.error = T("Ce site ne répond pas"), g_info.loading = false;
        tvLog("navigateur : %s", e.c_str());
    });
}
void event(const RunP& r, const J& m) {
    const std::string k = m["method"].str();
    const J& p = m["params"];
    if (k == "Page.screencastFrame") {
        int w, h;
        {
            std::lock_guard<std::mutex> l(g_wm);
            if (!mine(r)) return;
            w = g_vw, h = g_vh;
        }
        auto b = picture(unbase(p["data"].s), w, h);
        std::lock_guard<std::mutex> l(g_wm);
        if (!mine(r)) return;
        if (b && w == g_vw && h == g_vh && !g_info.home) g_pic = b, g_info.serial++;
        g_ack = (int)p["sessionId"].n, g_moved = true;
    } else if (k == "Page.frameNavigated") {
        const J& f = p["frame"];
        if (!f["parentId"].str().empty()) return;
        std::lock_guard<std::mutex> l(g_wm);
        if (!mine(r)) return;
        g_info.sel = g_info.edit = g_info.frame = false, g_moved = true;
        const std::string u = f["url"].str(), lost = f["unreachableUrl"].str();
        if (!lost.empty()) g_info.url = lost, g_info.error = T("Ce site ne répond pas");
        else if (u != "about:blank") g_info.url = u + f["urlFragment"].str(), g_info.error.clear();
    } else if (k == "Page.navigatedWithinDocument") {
        std::lock_guard<std::mutex> l(g_wm);
        if (mine(r) && p["frameId"].str() == r->frame) g_info.url = p["url"].str();
    } else if (k == "Page.frameStartedLoading" || k == "Page.frameStoppedLoading") {
        std::lock_guard<std::mutex> l(g_wm);
        if (mine(r) && p["frameId"].str() == r->frame) g_info.loading = k == "Page.frameStartedLoading", g_moved = true;
    } else if (k == "Page.javascriptDialogOpening") {
        const std::string t = p["type"].str();
        if (t == "beforeunload") return send(r, "Page.handleJavaScriptDialog", "{\"accept\":true}");
        std::lock_guard<std::mutex> l(g_wm);
        if (mine(r)) g_info.dialog = p["message"].str().empty() ? " " : p["message"].str(), g_info.ask = t != "alert";
    } else if (k == "Page.javascriptDialogClosed") {
        std::lock_guard<std::mutex> l(g_wm);
        if (mine(r)) g_info.dialog.clear();
    } else if (k == "Target.targetCreated" || k == "Target.targetInfoChanged") {  // une fenêtre de plus : son adresse vient dans la nôtre
        const J& t = p["targetInfo"];
        const std::string id = t["targetId"].str(), url = t["url"].str();
        if (t["type"].str() != "page" || id == r->target || t["openerId"].str() != r->target) return;
        if (url.rfind("http", 0) != 0) return;
        send(r, "Target.closeTarget", "{\"targetId\":" + q(id) + "}", nullptr, false);
        navigate(r, url);
    } else if (k == "Target.targetCrashed" || k == "Inspector.targetCrashed") fail(T("Le navigateur s'est arrêté"));
}
void ended(const RunP& r) {
    {
        std::lock_guard<std::mutex> l(r->mx);
        r->dead = true;
        r->cv.notify_all();
    }
    std::lock_guard<std::mutex> l(g_wm);
    if (!mine(r)) return;
    g_run.reset(), g_info.on = g_info.loading = false, g_looking = false, g_ack = -1;
    if (!g_info.home) g_info.error = T("Le navigateur s'est arrêté");
    tvLog("navigateur : arrêté tout seul");
}
void reader(RunP r) {
    std::string buf;
    std::vector<char> b(1 << 16);
    DWORD n;
    while (ReadFile(r->out, b.data(), (DWORD)b.size(), &n, nullptr) && n) {
        const char* p = b.data();
        const char* e = p + n;
        while (p < e) {
            const char* z = (const char*)memchr(p, 0, e - p);
            buf.append(p, z ? z : e);
            if (!z) break;
            p = z + 1;
            const J m = J::parse(buf);
            buf.clear();
            if (const int id = (int)m["id"].n) {
                std::function<void(const J&)> f;
                {
                    std::lock_guard<std::mutex> l(r->mx);
                    auto it = r->waits.find(id);
                    if (it != r->waits.end()) f = std::move(it->second), r->waits.erase(it);
                }
                if (f) f(m);
            } else event(r, m);
        }
        if (buf.size() > (32u << 20)) break;
    }
    ended(r);
}
void writer(RunP r) {
    for (;;) {
        std::string s;
        {
            std::unique_lock<std::mutex> l(r->mx);
            r->cv.wait(l, [&] { return r->dead || !r->q.empty(); });
            if (r->dead) return;
            s = std::move(r->q.front()), r->q.pop_front();
        }
        const char* p = s.c_str();
        size_t left = s.size() + 1;  // le zéro final sépare les messages
        while (left) {
            DWORD n = 0;
            if (!WriteFile(r->in, p, (DWORD)std::min<size_t>(left, 60000), &n, nullptr) || !n) return;
            p += n, left -= n;
        }
    }
}
void stop(const RunP& r) {  // proprement d'abord, pour que les connexions aux sites soient gardées
    if (!r) return;
    send(r, "Browser.close", "{}", nullptr, false);
    std::thread([r] {
        if (WaitForSingleObject(r->proc, 3000) == WAIT_TIMEOUT) TerminateJobObject(r->job, 0), WaitForSingleObject(r->proc, 3000);
        else TerminateJobObject(r->job, 0);
        bool wipe = false;
        {
            std::lock_guard<std::mutex> l(g_wm);
            if (g_old == r) g_old.reset();
            wipe = g_wantErase && !g_run && !g_old && !g_starting;
            if (wipe) g_wantErase = false;
        }
        if (wipe) Sleep(300), eraseTree(profile());
    }).detach();
}
void launch() {
    RunP old;
    bool wipe;
    {
        std::lock_guard<std::mutex> l(g_wm);
        old = g_old, wipe = g_wantErase, g_wantErase = false;
    }
    if (old) WaitForSingleObject(old->proc, 6500);  // deux Edge ne partagent pas le même dossier
    if (wipe) Sleep(300), eraseTree(profile());
    auto giveUp = [](const std::string& why) {
        std::lock_guard<std::mutex> l(g_wm);
        g_starting = false, g_info.error = why, g_info.loading = false;
        tvLog("navigateur : %s", why.c_str());
    };
    const std::wstring exe = browserExe();
    if (exe.empty()) return giveUp(T("Il faut Edge ou Chrome sur ce PC"));
    auto r = std::make_shared<Run>();
    HANDLE theirIn = nullptr, theirOut = nullptr;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    if (!CreatePipe(&theirIn, &r->in, &sa, 1 << 16) || !CreatePipe(&r->out, &theirOut, &sa, 1 << 20)) return giveUp(T("Le navigateur n'a pas pu démarrer"));
    SetHandleInformation(r->in, HANDLE_FLAG_INHERIT, 0), SetHandleInformation(r->out, HANDLE_FLAG_INHERIT, 0);
    std::wstring c = quoteArg(exe) + L" --headless=new --remote-debugging-pipe --remote-debugging-io-pipes=" + std::to_wstring((uint32_t)(uintptr_t)theirIn) + L"," + std::to_wstring((uint32_t)(uintptr_t)theirOut) +
                     L" " + quoteArg(L"--user-data-dir=" + profile()) + L" --no-first-run --no-default-browser-check --disable-extensions --disable-sync --disable-background-networking --disable-component-update"
                     L" --disable-default-apps --disable-breakpad --disable-crash-reporter --hide-scrollbars --autoplay-policy=user-gesture-required --disk-cache-size=52428800 --renderer-process-limit=2"
                     L" --disable-features=Translate,OptimizationHints,MediaRouter,msEdgeStartupBoost,msImplicitSignin --window-size=1280,800 about:blank";
    HANDLE hs[2] = {theirIn, theirOut};
    SIZE_T n = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &n);
    std::vector<char> ab(n);
    auto al = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(ab.data());
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si), si.lpAttributeList = al;
    PROCESS_INFORMATION pi{};
    BOOL ok = InitializeProcThreadAttributeList(al, 1, 0, &n);
    if (ok) {  // seuls nos deux tuyaux passent à Edge, rien de ce que le jeu a d'ouvert
        UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, hs, sizeof(hs), nullptr, nullptr);
        ok = CreateProcessW(exe.c_str(), &c[0], nullptr, nullptr, TRUE, CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi);
        DeleteProcThreadAttributeList(al);
    }
    CloseHandle(theirIn), CloseHandle(theirOut);
    if (!ok) return giveUp(T("Le navigateur n'a pas pu démarrer"));
    r->job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION ji{};
    ji.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;  // il meurt avec le jeu, quoi qu'il arrive
    SetInformationJobObject(r->job, JobObjectExtendedLimitInformation, &ji, sizeof(ji));
    AssignProcessToJobObject(r->job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    r->proc = pi.hProcess;
    {
        std::lock_guard<std::mutex> l(g_wm);
        g_run = r, g_starting = false, g_ack = -1, g_looking = false;
    }
    std::thread(reader, r).detach(), std::thread(writer, r).detach();
    send(r, "Browser.getVersion", "{}", [](const J& m) {
        std::string a = m["result"]["userAgent"].str();
        const size_t h = a.find("Headless");
        if (h != std::string::npos) a.erase(h, 8);
        const size_t v = a.find("Chrome/");
        std::lock_guard<std::mutex> l(g_wm);
        g_agent = a;
        if (v != std::string::npos) g_major = std::to_string(atoi(a.c_str() + v + 7));
    }, false);
    send(r, "Browser.setDownloadBehavior", "{\"behavior\":\"deny\"}", nullptr, false);
    send(r, "Browser.grantPermissions", "{\"permissions\":[]}", nullptr, false);  // ni micro, ni caméra, ni position, ni notifications
    send(r, "Target.setDiscoverTargets", "{\"discover\":true}", nullptr, false);
    send(r, "Target.createTarget", "{\"url\":\"about:blank\"}", [r](const J& m) {
        const std::string t = m["result"]["targetId"].str();
        if (t.empty()) return fail(T("Le navigateur n'a pas pu démarrer"));
        r->target = t;
        send(r, "Target.attachToTarget", "{\"targetId\":" + q(t) + ",\"flatten\":true}", [r](const J& m) {
            {
                std::lock_guard<std::mutex> l(r->mx);
                r->session = m["result"]["sessionId"].str();
            }
            send(r, "Page.enable");
            send(r, "Page.getFrameTree", "{}", [r](const J& m) {
                std::string goal;
                {
                    std::lock_guard<std::mutex> l(g_wm);
                    r->frame = m["result"]["frameTree"]["frame"]["id"].str();
                    if (!mine(r)) return;
                    g_info.on = true, goal = g_goal;
                }
                applyView(r);
                if (!goal.empty()) navigate(r, goal);
            });
        }, false);
    }, false);
}
}  // namespace

const WebSearch kSearch[] = {  // le premier est celui de départ : les deux autres refusent souvent un navigateur sans fenêtre
    {"Brave", "brave", "search.brave.com", "https://search.brave.com/search?q="},
    {"DuckDuckGo", "duckduckgo", "duckduckgo.com", "https://duckduckgo.com/?q="},
    {"Google", "google", "www.google.com", "https://www.google.com/search?q="},
};
bool webIsSearch(const std::string& host) { return host == "search.brave.com" || host == "duckduckgo.com" || host.rfind("google.", 0) == 0; }
std::string webAddress(const std::string& typed, int search) {
    std::string s = typed;
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    while (!s.empty() && (unsigned char)s[0] <= ' ') s.erase(0, 1);
    std::string low = s;
    for (char& c : low) c = (char)tolower((unsigned char)c);
    if (low.rfind("http://", 0) == 0 || low.rfind("https://", 0) == 0) return s;
    const std::string host = low.substr(0, low.find_first_of("/?#"));
    const size_t dot = host.rfind('.');
    if (s.find(' ') == std::string::npos && host.find('@') == std::string::npos && (host.rfind("localhost", 0) == 0 || (dot != std::string::npos && dot > 0 && dot + 2 < host.size()))) return "https://" + s;
    std::string o = kSearch[search].ask;
    char b[8];
    for (unsigned char c : s) if (isalnum(c)) o += (char)c; else snprintf(b, sizeof(b), "%%%02X", c), o += b;
    return o;
}
void webOpen(const std::string& url) {
    RunP r;
    bool start = false, woke = false;
    {
        std::lock_guard<std::mutex> l(g_wm);
        g_goal = url, g_info.home = false, g_info.loading = true, g_info.error.clear(), g_info.dialog.clear(), g_info.url = url, g_info.title.clear(), g_info.sel = g_info.edit = g_info.frame = false;
        g_pic.reset(), g_info.serial++;
        woke = g_asleep, g_asleep = false, r = g_run;
        if (!r && !g_starting) start = g_starting = true;
        if (r && !g_info.on) r.reset();  // il démarre : il prendra l'adresse voulue
    }
    if (start) std::thread(launch).detach();
    else if (r) {
        if (woke) applyView(r);
        navigate(r, url);
    }
}
void webView(int w, int h, bool phone) {
    RunP r;
    {
        std::lock_guard<std::mutex> l(g_wm);
        if (w == g_vw && h == g_vh && phone == g_phone) return;
        const bool kind = phone != g_phone;
        g_vw = w, g_vh = h, g_phone = phone;
        if (g_info.on) r = g_run;
        if (r && kind && !g_info.home) g_info.sel = false;
    }
    if (r) applyView(r);
}
void webSleep() {
    RunP r;
    {
        std::lock_guard<std::mutex> l(g_wm);
        if (g_asleep || !g_run) return;
        g_asleep = true, g_sleepAt = GetTickCount64(), r = g_run, g_ack = -1;
    }
    send(r, "Runtime.evaluate", "{\"expression\":\"document.querySelectorAll('video,audio').forEach(e=>e.pause())\"}");
    send(r, "Page.stopScreencast");
}
void webClose() {
    RunP r;
    {
        std::lock_guard<std::mutex> l(g_wm);
        r = g_run, g_old = r, g_run.reset(), g_info.on = g_info.loading = g_info.sel = false, g_info.dialog.clear(), g_ack = -1, g_looking = false, g_asleep = false, g_stepAt = g_clickAt = 0;
    }
    stop(r);
}
void webHome() {  // Edge reste prêt une minute : le site suivant s'ouvre tout de suite
    RunP r;
    {
        std::lock_guard<std::mutex> l(g_wm);
        const bool on = g_info.on;
        const int n = g_info.typeNow, t = g_info.tops, e = g_info.ends, f = g_info.lefts, c = g_info.inside;
        g_info = WebInfo{}, g_info.on = on, g_info.typeNow = n, g_info.tops = t, g_info.ends = e, g_info.lefts = f, g_info.inside = c, g_info.serial = GetTickCount64(), g_pic.reset(), g_goal.clear();
        g_asleep = true, g_sleepAt = GetTickCount64(), g_ack = -1, g_looking = false, g_stepAt = g_clickAt = 0;
        if (on) r = g_run;
    }
    if (!r) return;
    send(r, "Page.stopScreencast");
    send(r, "Page.navigate", "{\"url\":\"about:blank\"}");
}
void webErase() {
    bool now;
    {
        std::lock_guard<std::mutex> l(g_wm);
        g_wantErase = true, now = !g_run && !g_old && !g_starting;
        if (now) g_wantErase = false;
    }
    if (now) std::thread([] { eraseTree(profile()); }).detach();
    else webHome(), webClose();
}
WebInfo webInfo() { std::lock_guard<std::mutex> l(g_wm); return g_info; }
std::shared_ptr<const Bits> webPicture() { std::lock_guard<std::mutex> l(g_wm); return g_pic; }
void webWake() {
    RunP r;
    {
        std::lock_guard<std::mutex> l(g_wm);
        if (!g_asleep || g_info.home) return;
        g_asleep = false;
        if (g_info.on) r = g_run;
    }
    if (r) applyView(r);
}
void webTick() {
    RunP r;
    int ack = -1;
    bool see = false, close = false;
    {
        const ULONGLONG now = GetTickCount64();
        std::lock_guard<std::mutex> l(g_wm);
        if (!g_run) return;
        r = g_run;
        if (g_wantErase) close = true;
        else if (g_asleep) close = now - g_sleepAt > 60000;
        else {
            if (g_ack >= 0 && now - g_lastAck >= 38) ack = g_ack, g_ack = -1, g_lastAck = now;  // 25 images par seconde au plus
            const bool soon = g_clickAt && now - g_clickAt < 1200;
            if (g_info.on && !g_info.home && !g_looking && (g_moved || soon) && now - g_lastLook > (soon ? 120 : 250)) see = g_looking = true, g_lastLook = now, g_moved = false;
        }
    }
    if (close) return webClose();
    if (ack >= 0) send(r, "Page.screencastFrameAck", "{\"sessionId\":" + std::to_string(ack) + "}");
    if (see) look(r, 0, 0, false);
}
void webMove(int dx, int dy) {
    auto r = run();
    if (!r) return;
    {
        const ULONGLONG now = GetTickCount64();
        std::lock_guard<std::mutex> l(g_wm);
        if (g_stepAt && now - g_stepAt < 400) return;  // la page n'a pas fini le pas d'avant : ils ne s'empilent pas
        g_stepAt = now;
    }
    look(r, dx, dy, false);
}
void webClick() { if (auto r = run()) look(r, 0, 0, true); }
void webClickAt(float x, float y) { if (auto r = run()) clickAt(r, x, y); }
void webHover(float x, float y) { if (auto r = run()) mouse(r, "mouseMoved", x, y); }
void webWheel(float x, float y, float dx, float dy) { if (auto r = run()) mouse(r, "mouseWheel", x, y, ",\"deltaX\":" + num(dx) + ",\"deltaY\":" + num(dy)); }
void webBack() {
    auto r = run();
    if (!r) return webHome();
    send(r, "Page.getNavigationHistory", "{}", [r](const J& m) {
        const J& h = m["result"];
        const int i = (int)h["currentIndex"].n;
        const J& e = h["entries"][i - 1];
        if (i > 0 && e["url"].str().rfind("http", 0) == 0) return send(r, "Page.navigateToHistoryEntry", "{\"entryId\":" + std::to_string((int)e["id"].n) + "}");
        webHome();
    });
}
void webReload() {
    std::string u;
    { std::lock_guard<std::mutex> l(g_wm); u = g_info.url.empty() ? g_goal : g_info.url; }
    if (!u.empty()) webOpen(u);
}
void webKey(int vk) {
    auto r = run();
    struct { int vk; const char* key; const char* text; } const k[] = {{VK_RETURN, "Enter", "\\r"}, {VK_TAB, "Tab", ""}, {VK_BACK, "Backspace", ""}, {VK_DELETE, "Delete", ""}, {VK_LEFT, "ArrowLeft", ""}, {VK_RIGHT, "ArrowRight", ""}};
    for (auto& i : k) if (i.vk == vk) {
        const std::string p = std::string("\"key\":\"") + i.key + "\",\"code\":\"" + i.key + "\",\"windowsVirtualKeyCode\":" + std::to_string(vk);
        send(r, "Input.dispatchKeyEvent", std::string("{\"type\":\"") + (*i.text ? "keyDown" : "rawKeyDown") + "\"," + p + (*i.text ? std::string(",\"text\":\"") + i.text + "\"" : "") + "}");
        send(r, "Input.dispatchKeyEvent", "{\"type\":\"keyUp\"," + p + "}");
    }
}
void webText(const std::string& s, bool replace, bool enter) {
    auto r = run();
    if (!r) return;
    if (replace) send(r, "Runtime.evaluate", "{\"expression\":\"(()=>{let a=document.activeElement;while(a&&a.shadowRoot&&a.shadowRoot.activeElement)a=a.shadowRoot.activeElement;if(!a)return;if(a.select)a.select();else if(a.isContentEditable)getSelection().selectAllChildren(a)})()\"}");
    if (!s.empty()) send(r, "Input.insertText", "{\"text\":" + q(s) + "}");
    else if (replace) webKey(VK_DELETE);
    if (enter) webKey(VK_RETURN);
}
void webAnswer(bool yes) {
    send(run(), "Page.handleJavaScriptDialog", std::string("{\"accept\":") + (yes ? "true" : "false") + "}");
    std::lock_guard<std::mutex> l(g_wm);
    g_info.dialog.clear();
}
