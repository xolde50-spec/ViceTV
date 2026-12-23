// YouTube cache l'adresse de ses vidéos derrière un calcul écrit dans son lecteur (3 Mo de JavaScript). yt-dlp le confie à
// un moteur JavaScript, d'habitude deno, qui pèse 100 Mo. Ce programme le remplace : il contient QuickJS-ng et comprend les
// deux commandes que yt-dlp envoie à deno, « --version » et « run ... - » (le code arrive par l'entrée, rien n'est écrit).
// Préparer le lecteur prend quelques secondes : c'est fait une seule fois par version du lecteur, puis gardé dans cache\js.
// Le code reçu n'a accès à rien : ni fichiers, ni internet, seulement console.log.
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/utime.h>
#include <mimalloc.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>
extern "C" {
#include "quickjs.h"
}
static std::string g_out;
static double now() {
    LARGE_INTEGER a, f;
    QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
    return double(a.QuadPart) / double(f.QuadPart);
}
static bool readAll(FILE* f, std::string& s) {
    if (!f) return false;
    std::vector<char> b(1 << 18);
    for (size_t n; (n = fread(b.data(), 1, b.size(), f)) > 0;) s.append(b.data(), n);
    return true;
}
static bool readFile(const std::wstring& p, std::string& s) {
    FILE* f = _wfopen(p.c_str(), L"rb");
    const bool ok = readAll(f, s);
    if (f) fclose(f);
    return ok;
}
static bool writeFile(const std::wstring& p, const std::string& s) {
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (!f) return false;
    const bool ok = fwrite(s.data(), 1, s.size(), f) == s.size();
    return fclose(f) == 0 && ok;
}
// ---- Le moteur
static void* qCalloc(void*, size_t n, size_t s) { return mi_calloc(n, s); }
static void* qMalloc(void*, size_t s) { return mi_malloc(s); }
static void qFree(void*, void* p) { mi_free(p); }
static void* qRealloc(void*, void* p, size_t s) { return mi_realloc(p, s); }
static size_t qSize(const void* p) { return mi_usable_size(p); }
static JSValue consoleLog(JSContext* c, JSValueConst, int n, JSValueConst* v) {
    for (int i = 0; i < n; i++) {
        size_t l = 0;
        const char* s = JS_ToCStringLen(c, &l, v[i]);
        if (!s) return JS_EXCEPTION;
        if (i) g_out += ' ';
        g_out.append(s, l), JS_FreeCString(c, s);
    }
    g_out += '\n';
    return JS_UNDEFINED;
}
static bool run(const std::string& code, std::string& out, std::string& err) {
    static const JSMallocFunctions mf = {qCalloc, qMalloc, qFree, qRealloc, qSize};
    JSRuntime* rt = JS_NewRuntime2(&mf, nullptr);
    if (!rt) return err = "memoire", false;
    JS_SetGCThreshold(rt, (size_t)-1);  // le programme se ferme juste après : ranger la mémoire ne ferait que perdre du temps
    JS_SetMemoryLimit(rt, (size_t)1500 << 20);
    JS_SetMaxStackSize(rt, (size_t)200 << 20);
    JSContext* c = JS_NewContext(rt);
    JSValue g = JS_GetGlobalObject(c), k = JS_NewObject(c);
    JS_SetPropertyStr(c, k, "log", JS_NewCFunction(c, consoleLog, "log", 1));
    JS_SetPropertyStr(c, g, "console", k);
    g_out.clear();
    JSValue r = JS_Eval(c, code.c_str(), code.size(), "yt", JS_EVAL_TYPE_GLOBAL);
    const bool ok = !JS_IsException(r);
    if (!ok) {
        JSValue e = JS_GetException(c);
        const char* s = JS_ToCString(c, e);
        err = s ? s : "erreur";
    }
    out.swap(g_out);
    return ok;  // pas de ménage, exprès
}
// ---- Le lecteur gardé
static size_t endOfString(const std::string& s, size_t open) {  // OPEN : le guillemet ouvrant ; rend le fermant
    for (size_t i = open + 1; i < s.size(); i++) if (s[i] == '\\') i++; else if (s[i] == '"') return i;
    return std::string::npos;
}
static uint64_t hashOf(const char* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)p[i]) * 1099511628211ull;
    return h;
}
static void prune(const std::wstring& dir) {  // les quatre plus récents suffisent, chacun fait 5 Mo
    std::vector<std::pair<uint64_t, std::wstring>> v;
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileW((dir + L"\\lecteur-*").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return;
    do v.push_back({uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime, d.cFileName}); while (FindNextFileW(h, &d));
    FindClose(h);
    std::sort(v.rbegin(), v.rend());
    for (size_t i = 4; i < v.size(); i++) DeleteFileW((dir + L"\\" + v[i].second).c_str());
}
static std::string g_code, g_err;
static int g_exit = 1;
static DWORD WINAPI solve(void*) {
    const double t0 = now();
    _setmode(_fileno(stdin), _O_BINARY), _setmode(_fileno(stdout), _O_BINARY);
    std::string& code = g_code;
    readAll(stdin, code);
    const double t1 = now();
    std::wstring dir, file;
    static const char kHead[] = "jsc.default({\"type\": \"player\", \"player\": \"", kMid[] = ", \"requests\":";
    const size_t at = code.rfind(kHead), open = at == std::string::npos ? at : at + sizeof(kHead) - 2;
    const size_t close = at == std::string::npos ? at : endOfString(code, open);
    const bool known = close != std::string::npos && code.compare(close + 1, sizeof(kMid) - 1, kMid) == 0;
    std::string out, kept;
    bool ok = false, quick = false;
    if (known) {
        wchar_t me[MAX_PATH * 4] = L"";
        GetModuleFileNameW(nullptr, me, MAX_PATH * 4);
        dir = me;
        for (int i = 0; i < 2; i++) dir = dir.substr(0, dir.find_last_of(L"\\/"));
        CreateDirectoryW((dir += L"\\cache").c_str(), nullptr), CreateDirectoryW((dir += L"\\js").c_str(), nullptr);
        wchar_t name[80];  // le lecteur, et l'outil qui l'a préparé
        swprintf(name, 80, L"\\lecteur-%016llx-%llx.txt", (unsigned long long)hashOf(code.data(), close), (unsigned long long)close);
        file = dir + name;
        // deux vidéos demandées coup sur coup : la deuxième attend le travail de la première au lieu de le refaire
        if (GetFileAttributesW(file.c_str()) == INVALID_FILE_ATTRIBUTES) {
            HANDLE m = CreateMutexW(nullptr, FALSE, (std::wstring(L"Local\\ViceTV-") + (name + 1)).c_str());
            if (m) WaitForSingleObject(m, 40000);  // rendu quand le programme se ferme
        }
        if (readFile(file, kept) && kept.size() > 1000 && kept[0] == '"' && endOfString(kept, 0) == kept.size() - 1) {
            std::string e;
            ok = quick = run(code.substr(0, at) + "jsc.default({\"type\": \"preprocessed\", \"preprocessed_player\": " + kept + code.substr(close + 1), out, e) &&
                         out.find("\"responses\"") != std::string::npos && out.find("\"error\"") == std::string::npos;
            if (ok) _wutime(file.c_str(), nullptr);  // le plus récemment servi est gardé
            else DeleteFileW(file.c_str());  // il ne sert plus : on repart du lecteur complet
        }
    }
    if (!ok) ok = run(code, out, g_err);
    if (!ok) return g_exit = 1;
    fwrite(out.data(), 1, out.size(), stdout), fflush(stdout);
    g_exit = 0;
    if (!known) return 0;
    char b[120];  // pour le journal du mod
    snprintf(b, sizeof(b), "%s, lecture %.1f s, calcul %.1f s", quick ? "lecteur connu" : "nouveau lecteur", t1 - t0, now() - t1);
    writeFile(dir + L"\\dernier.txt", b);
    static const char kOut[] = "\"preprocessed_player\":\"";
    const size_t p = quick ? std::string::npos : out.find(kOut);
    if (p == std::string::npos) return 0;
    const size_t a = p + sizeof(kOut) - 2, e = endOfString(out, a);
    const std::wstring part = file + L"." + std::to_wstring(GetCurrentProcessId());
    if (e != std::string::npos && writeFile(part, out.substr(a, e - a + 1)) && MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) prune(dir);
    return 0;
}
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && !wcscmp(argv[1], L"--version")) return printf("deno 2.9.0\n(vicetv-js, QuickJS-ng %s)\n", JS_GetVersion()), 0;
    if (argc < 3 || wcscmp(argv[1], L"run") || wcscmp(argv[argc - 1], L"-")) return fprintf(stderr, "vicetv-js : outil de ViceTV, lance par yt-dlp\n"), 2;
    // Court et attendu par le joueur : pas au ralenti derrière le jeu, ni sur un coeur économe.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    PROCESS_POWER_THROTTLING_STATE st{PROCESS_POWER_THROTTLING_CURRENT_VERSION, PROCESS_POWER_THROTTLING_EXECUTION_SPEED, 0};
    SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &st, sizeof(st));
    HANDLE t = CreateThread(nullptr, (size_t)256 << 20, solve, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);  // le calcul s'emboîte loin
    if (!t) return 1;
    WaitForSingleObject(t, INFINITE);
    if (g_exit) fprintf(stderr, "%s\n", g_err.c_str());
    fflush(stdout), fflush(stderr);
    TerminateProcess(GetCurrentProcess(), (UINT)g_exit);
    return g_exit;
}
