#include "player.h"
#include "loud.h"
#include "pixels.h"
#include "lang.h"
#include "net.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

Paths g_paths;

std::wstring wide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}
std::string utf8(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string o(n, 0);
    if (n) WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &o[0], n, nullptr, nullptr);
    return o;
}
// Le journal peut être montré à d'autres : jamais d'adresse internet ni de nom d'utilisateur dedans.
// Les adresses des vidéos contiennent celle du joueur : on ne garde que le nom du site, et le numéro d'une vidéo YouTube.
std::string logClean(const std::string& s) {
    auto hex = [](char c) { return isxdigit((unsigned char)c) != 0; };
    auto word = [](char c) { return isalnum((unsigned char)c) != 0; };
    std::string o;
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, 3, "://") == 0) {
            size_t e = i + 3;
            while (e < s.size() && !strchr(" \t\r\n\"'<>", s[e])) e++;
            const std::string u = s.substr(i + 3, e - i - 3);
            std::string host = u.substr(0, u.find_first_of("/?#"));
            if (host.rfind('@') != std::string::npos) host = host.substr(host.rfind('@') + 1);
            const size_t v = u.find("watch?v=");
            const bool yt = host == "www.youtube.com" || host == "youtube.com";
            const size_t d = host.rfind('.');
            const bool num = host.empty() || host[0] == '[' || d == std::string::npos || isdigit((unsigned char)host.back());
            const size_t d2 = d == std::string::npos || !d ? std::string::npos : host.rfind('.', d - 1);
            o += "://" + (num ? std::string("(masqué)") : yt || d2 == std::string::npos ? host : host.substr(d2 + 1));
            if (yt && v != std::string::npos) o += "/watch?v=" + u.substr(v + 8, 11);
            i = e;
            continue;
        }
        if ((s.compare(i, 7, "\\Users\\") == 0 || s.compare(i, 7, "/Users/") == 0) && i + 7 < s.size()) {
            size_t e = i + 7;
            while (e < s.size() && s[e] != '\\' && s[e] != '/' && s[e] != '"' && s[e] != '\n') e++;
            o += s.substr(i, 7) + "(masqué)", i = e;
            continue;
        }
        if ((hex(s[i]) || s[i] == ':') && (!i || !(word(s[i - 1]) || s[i - 1] == '.' || s[i - 1] == ':'))) {
            // 1.2.3.4 ou 2a02:842a::1, aussi écrit avec %3A
            size_t e = i;
            int dots = 0, cols = 0, longest = 0, run = 0;
            bool only = true, twice = false, letters = false;
            while (e < s.size()) {
                if (hex(s[e])) { run++; letters |= !isdigit((unsigned char)s[e]); longest = run > longest ? run : longest; e++; }
                else if (s[e] == ':') { twice |= e > i && s[e - 1] == ':'; cols++, run = 0, e++; }
                else if (s[e] == '%' && e + 2 < s.size() && s[e + 1] == '3' && (s[e + 2] == 'A' || s[e + 2] == 'a')) cols++, run = 0, e += 3;
                else if (s[e] == '.' && e + 1 < s.size() && isdigit((unsigned char)s[e + 1])) dots++, run = 0, e++;
                else break;
            }
            only = e >= s.size() || !word(s[e]);
            const bool v4 = dots == 3 && !cols && !letters && longest <= 3, v6 = longest <= 4 && (cols >= 4 || (twice && cols >= 2));
            if (only && (v4 || v6)) { o += "(masqué)", i = e; continue; }
        }
        o += s[i++];
    }
    return o;
}
// Le disque se fait attendre, surtout avec un antivirus : un fil à part écrit, dans l'ordre, et le jeu ne l'attend jamais.
void diskRun(std::function<void()> job) {
    struct Disk { std::mutex mx; std::condition_variable cv; std::deque<std::function<void()>> jobs; };
    static Disk* d = [] {
        Disk* n = new Disk;
        std::thread([n] {
            for (;;) {
                std::function<void()> j;
                {
                    std::unique_lock<std::mutex> l(n->mx);
                    n->cv.wait(l, [n] { return !n->jobs.empty(); });
                    j = std::move(n->jobs.front()), n->jobs.pop_front();
                }
                j();
            }
        }).detach();
        return n;
    }();
    std::lock_guard<std::mutex> l(d->mx);
    d->jobs.push_back(std::move(job));
    d->cv.notify_one();
}
void tvLog(const char* fmt, ...) {
    static std::atomic<long> total{0};
    if (total > 400000) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char at[24], b[4096] = "";
    snprintf(at, sizeof(at), "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    vsnprintf(b, sizeof(b), fmt, a);
    va_end(a);
    diskRun([line = std::string(at), text = std::string(b)] {
        static bool first = true;
        FILE* f = _wfopen((g_paths.dir + L"\\vicetv.log").c_str(), first ? L"w" : L"a");
        first = false;
        if (!f) return;
        const std::string all = line + logClean(text) + "\n";
        total += (long)all.size();
        fwrite(all.data(), 1, all.size(), f);
        fclose(f);
    });
}

static bool there(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::atomic<int> g_yt{0};  // 1 dépliée, 2 d'un seul bloc
std::wstring ytdlpPath() {
    const std::wstring quick = g_paths.tools + L"\\yt-dlp\\yt-dlp.exe";
    if (!g_yt) g_yt = there(quick) ? 1 : 2;
    return g_yt == 1 ? quick : g_paths.ytdlp;
}
// Tout ce qu'on lance meurt avec le jeu.
static HANDLE job() {
    static HANDLE j = [] {
        HANDLE h = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION i{};
        i.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(h, JobObjectExtendedLimitInformation, &i, sizeof(i));
        return h;
    }();
    return j;
}
std::wstring quoteArg(const std::wstring& a) {  // les règles de CommandLineToArgvW
    std::wstring o = L"\"";
    size_t bs = 0;
    for (wchar_t c : a) {
        if (c == L'\\') { bs++; continue; }
        if (c == L'"') o.append(bs * 2 + 1, L'\\');
        else o.append(bs, L'\\');
        bs = 0;
        o += c;
    }
    o.append(bs * 2, L'\\');
    return o + L"\"";
}
// L'environnement du jeu avec le dossier des outils en tête de PATH (yt-dlp y cherche ses outils).
static std::wstring childEnv() {
    std::wstring o, path;
    wchar_t* e = GetEnvironmentStringsW();
    for (wchar_t* p = e; p && *p; p += wcslen(p) + 1) {
        if (_wcsnicmp(p, L"PATH=", 5) == 0) path = p + 5;
        else if (_wcsnicmp(p, L"PYTHONIOENCODING=", 17) != 0) o.append(p).push_back(0);
    }
    if (e) FreeEnvironmentStringsW(e);
    (o += L"PATH=" + g_paths.tools + L";" + path).push_back(0);
    (o += L"PYTHONIOENCODING=utf-8").push_back(0);
    o.push_back(0);
    return o;
}
static bool launch(const std::wstring& cmd, HANDLE outW, HANDLE errW, PROCESS_INFORMATION& pi, HANDLE inR = nullptr) {
    SIZE_T n = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &n);
    std::vector<char> buf(n);
    auto al = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf.data());
    HANDLE hs[3] = {outW};
    DWORD cnt = 1;
    if (errW != outW) hs[cnt++] = errW;
    if (inR) hs[cnt++] = inR;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = outW, si.StartupInfo.hStdError = errW, si.StartupInfo.hStdInput = inR;
    if (!InitializeProcThreadAttributeList(al, 1, 0, &n)) return false;
    // seuls ces tuyaux passent au programme, pas ceux du jeu
    UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, hs, cnt * sizeof(HANDLE), nullptr, nullptr);
    si.lpAttributeList = al;
    std::wstring c = cmd, env = childEnv();
    BOOL ok = CreateProcessW(nullptr, &c[0], nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                             &env[0], g_paths.dir.c_str(), &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(al);
    if (!ok) return false;
    AssignProcessToJobObject(job(), pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return true;
}
bool launchPiped(const std::wstring& cmd, HANDLE& proc, HANDLE& in, HANDLE& out) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE ir = nullptr, ow = nullptr;
    in = out = proc = nullptr;
    if (!CreatePipe(&ir, &in, &sa, 1 << 14)) return false;
    if (!CreatePipe(&out, &ow, &sa, 1 << 16)) return CloseHandle(ir), CloseHandle(in), in = nullptr, false;
    SetHandleInformation(in, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out, HANDLE_FLAG_INHERIT, 0);
    PROCESS_INFORMATION pi{};
    const bool ok = launch(cmd, ow, ow, pi, ir);
    CloseHandle(ir), CloseHandle(ow);
    if (!ok) return CloseHandle(in), CloseHandle(out), in = out = nullptr, false;
    proc = pi.hProcess;
    return true;
}
// yt-dlp.exe se relance lui-même : son enfant doit partir aussi.
static uint64_t bornAt(HANDLE p) {
    FILETIME a{}, b, c, d;
    return GetProcessTimes(p, &a, &b, &c, &d) ? uint64_t(a.dwHighDateTime) << 32 | a.dwLowDateTime : 0;
}
void killTree(HANDLE proc) {
    const DWORD id = GetProcessId(proc);
    const uint64_t mine = bornAt(proc);
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    if (s != INVALID_HANDLE_VALUE) {
        for (BOOL k = Process32FirstW(s, &e); k; k = Process32NextW(s, &e))
            if (e.th32ParentProcessID == id && id && _wcsicmp(e.szExeFile, L"vicetv-js.exe") != 0)  // lui finit son calcul, quelques secondes : il servira à la vidéo suivante
                if (HANDLE h = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
                    // Windows réutilise les numéros : un vrai enfant est né après son parent
                    if (mine && bornAt(h) >= mine) killTree(h);
                    CloseHandle(h);
                }
        CloseHandle(s);
    }
    TerminateProcess(proc, 0);
}
static void raise(DWORD id, int depth) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{};
    e.dwSize = sizeof(e);
    if (s == INVALID_HANDLE_VALUE) return;
    for (BOOL k = Process32FirstW(s, &e); k; k = Process32NextW(s, &e))
        if (e.th32ParentProcessID == id && id && _wcsicmp(e.szExeFile, L"yt-dlp.exe") == 0)
            if (HANDLE h = OpenProcess(PROCESS_SET_INFORMATION, FALSE, e.th32ProcessID)) {
                SetPriorityClass(h, NORMAL_PRIORITY_CLASS);
                CloseHandle(h);
                if (depth < 2) raise(e.th32ProcessID, depth + 1);
            }
    CloseHandle(s);
}
void raiseTree(HANDLE proc) {  // une vidéo attendue passe avant une vidéo préparée
    SetPriorityClass(proc, NORMAL_PRIORITY_CLASS);
    if (const DWORD id = GetProcessId(proc)) raise(id, 0);
}
int runCapture(const std::wstring& cmd, std::string& out, DWORD timeoutMs, const std::atomic<bool>* cancel) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, &sa, 1 << 16)) return -1;
    SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0);
    PROCESS_INFORMATION pi{};
    bool ok = launch(cmd, w, w, pi);
    CloseHandle(w);
    if (!ok) { CloseHandle(r); return -1; }
    const ULONGLONG end = GetTickCount64() + timeoutMs;
    DWORD code = (DWORD)-2;
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(r, nullptr, 0, nullptr, &avail, nullptr)) break;  // fini
        if (avail) {
            char b[4096];
            DWORD got = 0;
            if (!ReadFile(r, b, std::min<DWORD>(avail, sizeof(b)), &got, nullptr) || !got) break;
            if (out.size() < 4u << 20) out.append(b, got);
            continue;
        }
        if ((cancel && *cancel) || GetTickCount64() > end) { killTree(pi.hProcess); break; }
        Sleep(15);
    }
    WaitForSingleObject(pi.hProcess, 3000);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(r);
    return (int)code;
}

// yt-dlp.exe d'un seul bloc se déplie à chaque lancement (3 ou 4 s, antivirus compris). Déplié une fois pour toutes, non.
void ytdlpUnpack() {
    const std::wstring zip = g_paths.tools + L"\\yt-dlp.zip", dir = g_paths.tools + L"\\yt-dlp", tmp = dir + L".neuf";
    if (!there(zip)) return;
    std::thread([zip, dir, tmp] {
        const ULONGLONG t0 = GetTickCount64();
        wchar_t sys[MAX_PATH] = L"";
        GetSystemDirectoryW(sys, MAX_PATH);
        const std::wstring old = dir + L".vieux";
        std::string o;
        auto erase = [&](const std::wstring& d) { if (there(d)) runCapture(quoteArg(std::wstring(sys) + L"\\cmd.exe") + L" /d /c rd /s /q " + quoteArg(d), o, 30000, nullptr); };
        erase(tmp), erase(old), o.clear();
        CreateDirectoryW(tmp.c_str(), nullptr);
        const int code = runCapture(quoteArg(std::wstring(sys) + L"\\tar.exe") + L" -xf " + quoteArg(zip) + L" -C " + quoteArg(tmp), o, 120000, nullptr);
        if (code == 0 && there(tmp + L"\\yt-dlp.exe") && there(tmp + L"\\_internal")) {
            if (there(dir)) MoveFileW(dir.c_str(), old.c_str());
            if (MoveFileW(tmp.c_str(), dir.c_str())) {
                DeleteFileW(zip.c_str()), g_yt = 1, erase(old);
                tvLog("yt-dlp déplié en %.1f s : il démarrera plus vite", (GetTickCount64() - t0) / 1000.0);
                return;
            }
        }
        tvLog("yt-dlp n'a pas pu être déplié (%d) %s", code, o.substr(0, 200).c_str());
    }).detach();
}
static std::atomic<bool> g_noHw{false};

// ---- Une lecture : ses fils, ses tuyaux, sa carte son
constexpr int kRate = 48000, kBlock = kRate / 25, kBlocks = 6;  // blocs de 40 ms
constexpr int kFps = 30;
constexpr size_t kMaxFrames = 10;
std::atomic<int> g_lateFrames{0};
std::atomic<bool> g_lowWanted{false};
void frameRow(const Frame& f, int y, uint32_t* out) {
    if (f.yuv.empty()) memcpy(out, &f.px[size_t(y) * f.w], size_t(f.w) * 4);
    else nv12Row(&f.yuv[size_t(y) * f.w], &f.yuv[size_t(f.h + y / 2) * f.w], f.w, out, false);
}
void lowRes(const Frame& f, std::vector<uint32_t>& o) {
    o.resize(512 * 288);
    const uint32_t sx = (f.w << 16) / 512, sy = (f.h << 16) / 288;
    static thread_local std::vector<uint32_t> line;
    line.resize(f.w);
    for (int y = 0; y < 288; y++) {
        const uint32_t* s = line.data();
        frameRow(f, (y * sy + sy / 2) >> 16, line.data());
        uint32_t* d = &o[size_t(y) * 512];
        for (uint32_t x = 0, p = sx / 2; x < 512; x++, p += sx) d[x] = s[p >> 16] | 0xFF000000u;
    }
}
struct Player::Run {
    std::atomic<bool> stop{false};  // plus personne ne veut de cette lecture : ne redevient jamais faux
    std::atomic<bool> end{false};   // fin de cet essai
    std::atomic<bool> videoDone{false}, audioDone{false};
    bool fromCache = false, hw = true, again = false, sound = false;  // SOUND : la radio, le son seul
    int refused = 0;
    std::mutex mx;
    std::condition_variable cv;
    std::deque<FrameP> frames, spare;
    std::vector<int16_t> ring = std::vector<int16_t>(kRate * 2 * 2);  // 2 s
    size_t rd = 0, wr = 0;  // en échantillons (gauche et droite comptent chacun)
    size_t have() const { return wr - rd; }
    HANDLE ff = nullptr;
    std::shared_ptr<Loud> loud;
};

void Player::play(const Vid& v, int quality, double from) {
    std::lock_guard<std::mutex> l(m_ctl);
    drop(PS::Resolving);
    {
        std::lock_guard<std::mutex> k(m_mx);
        m_vid = std::make_shared<Vid>(v), m_title.clear(), m_channel.clear(), m_error.clear(), m_now.reset();
    }
    if (m_louds.size() > 200) m_louds.clear();
    auto& known = m_louds[std::to_string(v.kind) + v.id];
    if (!known) known = std::make_shared<Loud>();
    m_loud = known;
    m_quality = quality, m_live = false, m_duration = 0, m_paused = false, m_clickAt = GetTickCount64(), m_readyAt = 0;
    begin(from, false, 0);
}
void Player::drop(PS next) {  // l'ancienne lecture finit seule, sans bloquer le jeu ; elle ne touche plus à rien
    std::lock_guard<std::mutex> k(m_mx);
    if (m_run) {
        m_run->stop = true, m_run->end = true;
        m_run->cv.notify_all();
        m_run.reset();
    }
    m_state = next;
}
bool Player::put(Run& r, PS s) {  // l'état, sauf si on est passé à autre chose
    std::lock_guard<std::mutex> l(m_mx);
    if (r.stop) return false;
    m_state = s;
    return true;
}
void Player::begin(double from, bool resolved, int delay) {
    auto r = m_run = std::make_shared<Run>();
    m_base = from, m_clock = 0, m_dropped = 0;
    m_soundNow = r->sound = m_sound;
    r->loud = m_loud;
    const int q = m_quality;
    std::thread([this, r, from, resolved, q, delay] {
        if (delay) Sleep(delay);
        main(r, from, resolved, q);
    }).detach();
}
void Player::stop() {
    std::lock_guard<std::mutex> l(m_ctl);
    drop(PS::Idle);
    std::lock_guard<std::mutex> k(m_mx);
    m_now.reset();
}
void Player::seek(double t) {
    std::lock_guard<std::mutex> l(m_ctl);
    if (m_live || m_state == PS::Idle || m_state == PS::Resolving || m_state == PS::Error) return;
    double d = m_duration;
    if (d > 0) t = std::min(t, d - 2);
    m_paused = false;
    // touche gardée enfoncée : on ne lance ffmpeg que pour le dernier saut
    const ULONGLONG now = GetTickCount64();
    const int delay = now - m_seekAt < 500 ? 200 : 0;
    m_seekAt = now;
    drop(PS::Buffering);
    begin(std::max(0.0, t), true, delay);
}
void Player::soundOnly(bool on) {
    m_sound = on;
    if (m_soundNow == on || (m_state != PS::Playing && m_state != PS::Buffering)) return;
    std::lock_guard<std::mutex> l(m_ctl);
    if (m_state != PS::Playing && m_state != PS::Buffering) return;
    const bool hls = m_vid && (m_vid->kind == 1 || m_vid->kind == 3);  // Twitch a une adresse à part pour le son seul
    const double at = m_live ? 0 : position();
    tvLog("%s", on ? "radio : le son seul" : "radio : l'image revient");
    m_paused = false;
    drop(hls ? PS::Resolving : PS::Buffering);
    {
        std::lock_guard<std::mutex> k(m_mx);
        m_now.reset(), m_next[0].reset(), m_next[1].reset();
    }
    begin(at, !hls, 0);
}
void Player::setPaused(bool p) { m_paused = p; }
int Player::ahead(FrameP* out, int n) {
    std::lock_guard<std::mutex> l(m_mx);
    int k = 0;
    for (const FrameP* f : {&m_now, &m_next[0], &m_next[1]}) if (k < n && *f) out[k++] = *f;
    return k;
}
FrameP Player::frame() { std::lock_guard<std::mutex> l(m_mx); return m_now; }
void Player::fail(Run& r, const std::string& why) {
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (r.stop) return;
        m_error = why, m_state = PS::Error;
    }
    tvLog("erreur : %s", why.c_str());
}

bool Player::patient(Run& r, ULONGLONG ms) {
    const ULONGLONG to = GetTickCount64() + ms;
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (r.stop) return false;
        m_readyAt = to;
    }
    while (!r.stop && GetTickCount64() < to) Sleep(20);
    return !r.stop;
}
bool Player::resolve(Run& r, int quality) {
    Vid v;
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (r.stop) return false;
        v = *m_vid;
    }
    Stream s;
    if (r.sound && (v.kind == 1 || v.kind == 3)) quality = 0;
    if (!resolveStream(v, quality, s, &r.stop)) {
        fail(r, s.error.empty() ? T("Impossible d'ouvrir cette vidéo") : s.error);
        return false;
    }
    if (s.ready) {
        FILETIME f;
        GetSystemTimeAsFileTime(&f);
        const long long now = (long long)((uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 10000 - 11644473600000ull), left = s.ready * 1000 + 300 - now;
        if (left > 0) {
            tvLog("YouTube fait patienter %.1f s (pub au début)", left / 1000.0);
            if (!patient(r, (ULONGLONG)left)) return false;
        }
    }
    std::lock_guard<std::mutex> l(m_mx);
    if (r.stop) return false;
    r.fromCache = GetTickCount64() - s.at > 60000;
    m_title = s.title, m_channel = s.channel, m_ua = s.ua, m_v = s.v, m_a = s.a;
    m_live = s.live, m_duration = s.live ? 0 : s.duration;
    return true;
}

// Lit exactement N octets d'un tuyau nommé. Faux à la fin du flux ou à l'arrêt.
struct PipeIn {
    HANDLE h = INVALID_HANDLE_VALUE, ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~PipeIn() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        CloseHandle(ev);
    }
    bool create(const std::wstring& name, DWORD buf) {
        h = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 0, buf, 0, nullptr);
        return h != INVALID_HANDLE_VALUE;
    }
    bool wait(OVERLAPPED& o, DWORD& got, const std::atomic<bool>& stop, HANDLE proc) {
        for (;;) {
            DWORD w = WaitForSingleObject(ev, 100);
            if (w == WAIT_OBJECT_0) return GetOverlappedResult(h, &o, &got, FALSE);
            const bool dead = proc && WaitForSingleObject(proc, 0) == WAIT_OBJECT_0;
            if (stop || dead) {
                if (dead && WaitForSingleObject(ev, 200) == WAIT_OBJECT_0) return GetOverlappedResult(h, &o, &got, FALSE);
                CancelIo(h);
                GetOverlappedResult(h, &o, &got, TRUE);
                return false;
            }
        }
    }
    bool connect(const std::atomic<bool>& stop, HANDLE proc) {
        OVERLAPPED o{};
        o.hEvent = ev;
        ResetEvent(ev);
        DWORD got = 0;
        if (ConnectNamedPipe(h, &o)) return true;
        if (GetLastError() == ERROR_PIPE_CONNECTED) return true;
        return GetLastError() == ERROR_IO_PENDING && wait(o, got, stop, proc);
    }
    size_t read(void* p, size_t n, const std::atomic<bool>& stop) {
        size_t at = 0;
        while (at < n) {
            OVERLAPPED o{};
            o.hEvent = ev;
            ResetEvent(ev);
            DWORD got = 0;
            if (!ReadFile(h, (char*)p + at, (DWORD)std::min<size_t>(n - at, 1 << 20), nullptr, &o)) {
                if (GetLastError() != ERROR_IO_PENDING) break;
            }
            if (!wait(o, got, stop, nullptr) || !got) break;
            at += got;
        }
        return at;
    }
};

void Player::main(std::shared_ptr<Run> r, double from, bool resolved, int quality) {
    if (!resolved && !resolve(*r, quality)) return;
    r->end = false;
    if (!put(*r, PS::Buffering)) return;  // après « end = false » : un arrêt entre les deux se voit ici
    {
        std::lock_guard<std::mutex> l(r->mx);
        r->videoDone = r->audioDone = false, r->rd = r->wr = 0, r->frames.clear();
        r->ring.assign(size_t(kRate) * 2 * (r->sound ? 12 : 2), 0);  // la radio garde 12 s d'avance : 2 Mo, rien à côté des images
    }
    const int H = quality, W = (quality * 16 / 9 + 1) & ~1;
    static std::atomic<int> serial{0};
    const std::wstring base = L"\\\\.\\pipe\\vicetv-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++serial);
    PipeIn vp, ap;
    const bool snd = r->sound;
    if ((!snd && !vp.create(base + L"-v", 1 << 20)) || !ap.create(base + L"-a", 1 << 17)) return fail(*r, T("Erreur Windows (tuyau)"));
    const bool hw = r->hw && !g_noHw && !snd;
    std::wstring v, a, ua;
    {
        std::lock_guard<std::mutex> l(m_mx);
        v = wide(m_v), a = wide(m_a), ua = wide(m_ua);
    }
    auto input = [&](const std::wstring& u) {
        std::wstring o;
        if (u.rfind(L"http", 0) == 0) {
            o += L" -reconnect 1 -reconnect_streamed 1 -reconnect_delay_max 5 -rw_timeout 20000000 -probesize 500000 -analyzeduration 0 -fpsprobesize 0";
            if (u.find(L".m3u8") != std::wstring::npos) o += L" -http_multiple 0";  // la même connexion sert à tout, 0,2 s de gagnées
            // une rediffusion d'un direct pas encore fini commence quand même au début
            if (!m_live && u.find(L".m3u8") != std::wstring::npos) o += L" -live_start_index 0";
            if (snd && m_live) o += L" -live_start_index -7";  // un direct qu'on écoute peut avoir quelques secondes de retard : plus aucune coupure
            if (!ua.empty()) o += L" -user_agent " + quoteArg(ua);
        }
        if (from > 0.5) o += L" -ss " + std::to_wstring(from);
        return o + L" -i " + quoteArg(u);
    };
    const std::wstring size = std::to_wstring(W) + L":" + std::to_wstring(H);
    std::wstring cmd = quoteArg(g_paths.ffmpeg) + L" -hide_banner -nostdin -loglevel error -threads 2" + (hw ? L" -hwaccel d3d11va" : L"") + input(v) + (a.empty() ? L"" : input(a)) +
                       L" -map 0:v:0 -vf " + quoteArg(L"fps=" + std::to_wstring(kFps) + L":start_time=0,scale=" + size + L":force_original_aspect_ratio=decrease:flags=fast_bilinear:force_divisible_by=2:out_color_matrix=bt709:out_range=tv,format=nv12,pad=" + size + L":(ow-iw)/2:(oh-ih)/2") +
                       L" -f rawvideo -y " + quoteArg(base + L"-v") + L" -map " + (a.empty() ? L"0:a:0" : L"1:a:0") +
                       L" -af aresample=async=1:first_pts=0 -ac 2 -ar 48000 -f s16le -y " + quoteArg(base + L"-a");
    if (snd) cmd = quoteArg(g_paths.ffmpeg) + L" -hide_banner -nostdin -loglevel error -threads 1" + input(a.empty() ? v : a) + L" -map 0:a:0 -vn -af aresample=async=1:first_pts=0 -ac 2 -ar 48000 -f s16le -y " + quoteArg(base + L"-a");
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE err = CreateFileW((g_paths.dir + L"\\ffmpeg.log").c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, 0, nullptr);
    struct Sweep { ~Sweep() { DeleteFileW((g_paths.dir + L"\\ffmpeg.log").c_str()); } } sweep;  // il contient l'adresse complète : lu, puis effacé
    PROCESS_INFORMATION pi{};
    bool ok = launch(cmd, err, err, pi);
    CloseHandle(err);
    if (!ok) return fail(*r, T("ffmpeg introuvable (mod radio)"));
    r->ff = pi.hProcess;
    // Lancé derrière le jeu, il prenait du retard quand le processeur est chargé. Il fait peu de choses, mais à l'heure.
    SetPriorityClass(pi.hProcess, NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE eco{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    SetProcessInformation(pi.hProcess, ProcessPowerThrottling, &eco, sizeof(eco));
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    const ULONGLONG t0 = GetTickCount64();

    // le son : tuyau -> réserve de 2 s
    std::thread at([&, r] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        std::vector<int16_t> b(kBlock * 2);
        Meter meter;
        if (ap.connect(r->end, r->ff))
            for (;;) {
                size_t n = ap.read(b.data(), b.size() * 2, r->end) / 2;
                meter.feed(b.data(), n, [&](double lufs) { r->loud->add(lufs, m_live); });  // en avance sur ce qu'on entend
                std::unique_lock<std::mutex> l(r->mx);
                r->cv.wait(l, [&] { return r->end || r->ring.size() - r->have() >= n; });
                if (r->end) break;
                for (size_t i = 0; i < n; i++) r->ring[(r->wr + i) % r->ring.size()] = b[i];
                r->wr += n;
                l.unlock();
                if (n < b.size()) break;
            }
        r->audioDone = true;
        r->cv.notify_all();
    });
    // l'image : tuyau -> 10 images d'avance au plus
    std::thread vt([&, r] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        uint64_t n = 0;
        if (!snd && vp.connect(r->end, r->ff))
            for (;; n++) {
                FrameP f;
                {
                    std::unique_lock<std::mutex> l(r->mx);
                    // pleine : on attend, sauf si le son manque (ffmpeg attend alors qu'on lise l'image)
                    r->cv.wait(l, [&] { return r->end || r->frames.size() < kMaxFrames || (!r->audioDone && r->have() < size_t(kBlock) && !m_paused); });
                    if (r->end) break;
                    if (r->frames.size() >= kMaxFrames) r->spare.push_back(r->frames.front()), r->frames.pop_front(), m_dropped++;
                    for (auto it = r->spare.begin(); it != r->spare.end(); ++it)
                        if (it->use_count() == 1) { f = *it; r->spare.erase(it); break; }
                }
                if (!f) f = std::make_shared<Frame>(), f->w = W, f->h = H, f->yuv.resize(size_t(W) * H * 3 / 2);
                if (vp.read(f->yuv.data(), f->yuv.size(), r->end) < f->yuv.size()) break;
                f->t = double(n) / kFps, f->serial = ++m_serial, f->lowOk = g_lowWanted;
                if (f->lowOk) lowRes(*f, f->low);
                std::lock_guard<std::mutex> l(r->mx);
                r->frames.push_back(f);
            }
        r->videoDone = true;
        r->cv.notify_all();
    });

    // la carte son donne l'heure ; l'image suit
    HWAVEOUT wo = nullptr;
    WAVEFORMATEX wf{WAVE_FORMAT_PCM, 2, kRate, kRate * 4, 4, 16, 0};
    const bool opened = waveOutOpen(&wo, WAVE_MAPPER, &wf, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR;
    bool sound = opened;
    if (!sound) tvLog("pas de carte son : l'image suit l'horloge de Windows");
    std::vector<int16_t> blocks[kBlocks];
    WAVEHDR hd[kBlocks]{};
    for (int i = 0; i < kBlocks; i++) {
        blocks[i].resize(kBlock * 2);
        hd[i].lpData = (LPSTR)blocks[i].data(), hd[i].dwBufferLength = kBlock * 4;
        if (sound) waveOutPrepareHeader(wo, &hd[i], sizeof(WAVEHDR));
        hd[i].dwFlags |= WHDR_DONE;
    }
    bool started = false, wasPaused = false, lost = !sound;
    size_t lostRead = 0;
    float vol = m_volume;
    Level level;
    std::vector<int16_t> next(kLimStep * 2);
    double wall = 0;
    ULONGLONG last = GetTickCount64(), report = last;
    int shown = 0;
    ULONGLONG lastShown = last, drawnAt = last;
    bool stuck = false;
    if (!snd) timeBeginPeriod(1);
    ULONGLONG moved = last;
    double lastClock = 0;
    // Réserve vide : on s'arrête une fois, le temps de la refaire, au lieu de repartir aussitôt et de saccader sans fin.
    // Si ça recommence, la pause est plus longue : un direct garde alors ce retard comme marge.
    ULONGLONG dryAt = 0, dryEnd = 0, dryLast = 0, slowest = 0;
    int dries = 0, dryAll = 0;
    while (!r->end) {
        const ULONGLONG now = GetTickCount64();
        const bool p = m_paused;
        if (p != wasPaused) {
            if (sound) p ? waveOutPause(wo) : waveOutRestart(wo);
            wasPaused = p;
            r->cv.notify_all();
        }
        size_t have, nf;
        {
            std::lock_guard<std::mutex> l(r->mx);
            have = r->have(), nf = r->frames.size();
        }
        if (!started) {
            if ((have >= size_t(kBlock) * 2 * (m_live ? 20 : 8) || r->audioDone) && (nf >= (m_live ? 8u : 3u) || r->videoDone) && (nf || have)) {
                started = true, moved = now;
                level.start(m_level ? r->loud->gain() : 0);
                if (!hw && !snd && r->hw == false) g_noHw = true;  // il marche là où la carte graphique refusait
                if (!put(*r, PS::Playing)) break;
                const ULONGLONG click = m_clickAt.exchange(0);
                if (snd) tvLog("radio : le son après %llu ms", now - t0);
                else if (click) tvLog("première image %.1f s après le clic (adresse %.1f s, ouverture %.1f s), %dx%d", (now - click) / 1000.0, (t0 - click) / 1000.0, (now - t0) / 1000.0, W, H);
                else tvLog("lecture au bout de %llu ms, %dx%d", now - t0, W, H);
            } else if (r->videoDone && r->audioDone) {
                break;
            } else if (now - t0 > 25000) {
                break;
            } else {
                Sleep(10);
                last = now;
                continue;
            }
        }
        if (started && sound && !p && !dryAt && have < size_t(kBlock) * 2 && !r->audioDone && (snd || !r->videoDone)) {
            bool quiet = true;
            for (int i = 0; i < kBlocks; i++) quiet &= (hd[i].dwFlags & WHDR_DONE) != 0;
            if (quiet) {
                dries = dryLast && now - dryLast < 120000 ? dries + 1 : 1, dryAll++;
                dryAt = dryLast = now, dryEnd = now + std::min(dries, 4) * (m_live ? 700 : 400);
            }
        }
        if (dryAt && (r->audioDone || (r->videoDone && !snd) || now - dryAt > 8000 || (now >= dryEnd && have >= size_t(kRate) * 2 * (snd && m_live ? 3 : 1) && (snd || nf >= 8)))) dryAt = 0, moved = now;
        if (sound && !p && !dryAt)
            for (int i = 0; i < kBlocks; i++) {
                if (!(hd[i].dwFlags & WHDR_DONE)) continue;
                const float want = m_volume;
                bool put = false;
                size_t more = 0;
                {
                    std::lock_guard<std::mutex> l(r->mx);
                    const size_t n = blocks[i].size(), k = std::min(n, r->have());
                    if (k == n || (r->audioDone && (k || !(r->videoDone && r->frames.empty())))) {
                        for (size_t j = 0; j < n; j++) blocks[i][j] = j < k ? r->ring[(r->rd + j) % r->ring.size()] : 0;
                        r->rd += k, put = true;
                        more = std::min(next.size(), r->have());
                        for (size_t j = 0; j < more; j++) next[j] = r->ring[(r->rd + j) % r->ring.size()];
                    }
                }
                if (!put) break;
                level.run(blocks[i].data(), blocks[i].size(), next.data(), more, vol, want, r->loud->gain(), m_level);  // de VOL à WANT, sans clic
                vol = want;
                hd[i].dwFlags &= ~WHDR_DONE;
                if (waveOutWrite(wo, &hd[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) hd[i].dwFlags |= WHDR_DONE;
                r->cv.notify_all();
            }
        if (!p) wall += (now - last) / 1000.0;
        last = now;
        if (sound) {  // casque débranché : l'heure du son s'arrête, celle de Windows prend la suite
            if (m_clock != lastClock || p || !have) lastClock = m_clock, moved = now;
            else if (now - moved > 3000 && !dryAt) sound = false, lost = true, wall = lastClock, tvLog("la carte son ne répond plus");
        }
        if (lost) {  // plus de son : on vide quand même la réserve
            std::lock_guard<std::mutex> l(r->mx);
            const size_t due = size_t(std::max(0.0, wall - lastClock) * kRate) * 2;
            if (due > lostRead) { const size_t k = std::min(due - lostRead, r->have()); r->rd += k, lostRead += k, r->cv.notify_all(); }
        }
        double clock = wall;
        if (sound) {
            MMTIME t{};
            t.wType = TIME_SAMPLES;
            waveOutGetPosition(wo, &t, sizeof(t));
            clock = t.wType == TIME_SAMPLES ? t.u.sample / double(kRate) : t.u.cb / double(kRate * 4);
        }
        {
            std::lock_guard<std::mutex> k(m_mx);
            if (!r->stop) m_clock = clock;
        }
        {
            FrameP f;
            std::unique_lock<std::mutex> l(r->mx);
            while (!r->frames.empty() && r->frames.front()->t <= clock) {
                if (f) r->spare.push_back(f), m_dropped++;
                f = r->frames.front();
                r->frames.pop_front();
            }
            bool over = r->videoDone && r->frames.empty() && (r->audioDone && !r->have());
            if (over && sound && !p) for (auto& h : hd) over &= (h.dwFlags & WHDR_DONE) != 0;  // les dernières notes sortent encore
            FrameP nx[2];
            for (size_t i = 0; i < 2 && i < r->frames.size(); i++) nx[i] = r->frames[i];
            l.unlock();
#ifdef TESTFREEZE
            static ULONGLONG t0 = now;
            if (now - t0 > 12000 && now - t0 < 18000) f = nullptr;
#endif
            if (f && !p && shown) slowest = std::max(slowest, now - drawnAt);
            if (f || p) drawnAt = now;
            if (f || p || !started || r->videoDone || (dryAt && nf && now - dryAt < 6000)) lastShown = now;
            if (f) {
                shown++;
                FrameP old;
                {
                    std::lock_guard<std::mutex> k(m_mx);
                    old = m_now;
                    if (!r->stop) m_now = f, m_shown = f->serial;
                }
                if (old) {
                    std::lock_guard<std::mutex> k(r->mx);
                    if (r->spare.size() < 4 && old->w == W && old->h == H) r->spare.push_back(old);
                }
                r->cv.notify_all();
            }
            if (nx[0] != m_next[0] || nx[1] != m_next[1]) {
                std::lock_guard<std::mutex> k(m_mx);
                if (!r->stop) m_next[0].swap(nx[0]), m_next[1].swap(nx[1]);
            }
            if (over) break;
            if (m_live && now - lastShown > 4000 && clock > 2) {  // le son continue mais l'image est figée (vu sur Twitch après une pub)
                stuck = true;
                break;
            }
        }
        if (now - report > 30000) {
            if (snd) tvLog("radio, 30 s : réserve %.1f s de son, %d pauses, niveau %.1f, réglé de %+.1f dB", have / 2.0 / kRate, dryAll, r->loud->level(), level.db());
            else tvLog("30 s : %d images montrées, %d sautées, réserve %d images et %.1f s de son, %d pauses, plus long trou %llu ms, %d en retard au dessin, niveau %.1f, réglé de %+.1f dB", shown, (int)m_dropped, (int)nf, have / 2.0 / kRate, dryAll, slowest, g_lateFrames.exchange(0), r->loud->level(), level.db());
            report = now, shown = 0, slowest = 0;
        }
        Sleep(p ? 30 : snd ? 20 : 6);  // la radio n'a pas d'image à montrer à l'heure
    }
    if (!snd) timeEndPeriod(1);
    r->end = true;
    r->cv.notify_all();
    const bool alive = WaitForSingleObject(r->ff, 0) != WAIT_OBJECT_0;
    TerminateProcess(r->ff, 0);
    if (opened) {
        waveOutReset(wo);
        for (auto& h : hd) waveOutUnprepareHeader(wo, &h, sizeof(WAVEHDR));
        waveOutClose(wo);
    }
    at.join();
    vt.join();
    CloseHandle(r->ff);
    r->ff = nullptr;
    if (r->stop) return;
    if (stuck) {
        const double at2 = m_live ? 0 : from + m_clock;
        tvLog("image figée : on relance la lecture%s", hw ? "" : " (processeur)");
        static ULONGLONG before = 0;
        if (GetTickCount64() - before < 60000) r->hw = false;  // deux fois de suite : la carte graphique n'aime pas ce flux
        before = GetTickCount64();
        {
            std::lock_guard<std::mutex> l(m_mx);
            if (r->stop) return;
            m_base = at2, m_clock = 0;
        }
        return main(r, at2, true, quality);
    }
    if (started) {
        if (put(*r, PS::Ended)) tvLog("fin de la vidéo");
        return;
    }
    // pas d'image. Le réseau, une adresse trop vieille, ou la carte graphique ?
    std::string why;
    if (FILE* f = _wfopen((g_paths.dir + L"\\ffmpeg.log").c_str(), L"rb")) {
        char b[1500];
        why.assign(b, fread(b, 1, sizeof(b), f));
        fclose(f);
    }
    for (char& c : why) if ((unsigned char)c < ' ') c = ' ';
    bool net = alive;
    for (const char* k : {"HTTP error", "Server returned", "Failed to resolve", "Connection", "timed out", "I/O error"}) net |= why.find(k) != std::string::npos;
    tvLog("ffmpeg n'a rien donné : %s", why.substr(0, 300).c_str());
    if (hw && !net) {  // jamais pour la radio : rien à décoder
        r->hw = false;
        tvLog("nouvel essai avec le processeur");
        return main(r, from, true, quality);
    }
    Vid cur;
    {
        std::lock_guard<std::mutex> l(m_mx);
        if (r->stop) return;
        cur = *m_vid;
    }
    if (cur.kind == 0 && why.find("403") != std::string::npos && r->refused < 2) {  // trop tôt pour YouTube : la même adresse, un peu plus tard
        const ULONGLONG ms = r->refused++ ? 4000 : 2500;
        tvLog("YouTube refuse encore : nouvel essai dans %.1f s", ms / 1000.0);
        if (!put(*r, PS::Resolving) || !patient(*r, ms)) return;
        return main(r, from, true, quality);
    }
    resolveForget(cur, snd && (cur.kind == 1 || cur.kind == 3) ? 0 : quality);
    if ((r->fromCache || resolved) && !r->again) {  // l'adresse avait servi ou attendu : on en demande une neuve, une fois
        r->again = true;
        tvLog("adresse périmée ? on en demande une neuve");
        return main(r, from, false, quality);
    }
    fail(*r, T("La vidéo ne démarre pas"));
}
