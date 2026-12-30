// Une vraie icône sur l'accueil du téléphone. La grille est un objet du script du téléphone : quand il l'a remplie, on
// y ajoute une case, avec les fonctions du jeu et dans le même ordre que Homestead 0.3.0, qui le fait déjà. La méthode et les adresses viennent de VISE 0.9.1 (letilav0) et de
// ViceHook 0.29.2 (0x000NULL), tous deux sous licence MIT. Seulement pour la version 1.0.2.1 : chaque fonction est
// vérifiée octet par octet avant de servir.
#include "phone.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include "assets.h"
#include "natives.h"
#include "player.h"

namespace {
constexpr uint64_t kFieldChanged = 0x635B9DBEC306DF1Dull, kPeek = 0x0D8086C86FDC8EFCull;
constexpr uint32_t kHomeClass = 0x910D6A0Fu, kWrapClass = 0x3300F2B0u, kItemClass = 0x5E564F80u;
constexpr uint32_t kApp = joaat("vicetv_app"), kSettings = joaat("settings"), kHomestead = 0x48535444;  // Homestead : « HSTD »
constexpr uint64_t kIconKey = 0x7F76BAFA77B67264ull;  // app_icon_default : l'icône grise du jeu, si la nôtre n'a pas pu être créée
constexpr uint64_t kDict = 0x5649434554560001ull;     // notre image : le nom du dictionnaire est aussi celui de l'icône
constexpr uint32_t kTex = joaat("vicetv_icon");

struct Sym { uint32_t rva; const char* bytes; };
enum { New, Store, Notify, Appended, Lock, Unlock, CreateTex, MakeDict, AddTex, RegDict, KeyExists, Alloc, TxdImage, StoreImage, Ready, NatSize, SymN };
const Sym kSym[SymN] = {
    {0x7CD470, "56 57 53 48 83 EC 30 48 8D 5C 24 28 48 89 CE 48 89 D7"},
    {0x3DFDBB0, "4C 8B 49 20 48 89 C8 45 8B 51 6C 41 F6 C2 1C 74 50"},
    {0x1517F10, "56 57 53 48 83 EC 30 48 89 CE E8"},
    {0x44D1310, "56 57 53 48 83 EC 60 48 8D 54 24 20 48 C7 02 00 00 00 00 E8"},
    {0x4B40, "41 57 41 56 56 57 55 53 48 83 EC 28 8B 69 1C"},
    {0x4D9DAB0, "48 8B 01 FF 49 10 75 2A 49 B8 00 00 00 00 FF FF"},
    {0x34BEB0, "41 57 41 56 41 55 41 54 56 57 55 53 48 83 EC 68"},
    {0x1D5A370, "56 48 83 EC 20 48 89 CE E8"},
    {0x5C061F0, "56 57 53 48 83 EC 30 48 89 CF 89 54 24 24 4C 89 C6 48 83 C1 20 31 DB 0F B7 47 28"},
    {0x1D5A3E0, "41 57 41 56 56 57 55 53 48 83 EC 28 48 89 CF 48 8B 09"},
    {0x1D5A310, "44 8B 91 98 00 00 00 49 89 D0 48 89 D0 31 D2"},
    {0x4F97130, "BA 10 00 00 00 E9"},
    {0x1A2FED0, ""},   // un autre mod peut déjà être passé devant : vérifiés plus loin dans la fonction
    {0x4037A10, ""},
    {0x13B8A20, ""},
    {0x15BE960, ""},
};
constexpr uint32_t kYoung = 0xABCE178, kYoungSize = 0x200000;  // où naissent les objets du script
constexpr uint32_t kLockObject = 0xAAD44E0, kPicStore = 0x0AB42E88, kPicStoreVt = 0x61CF7C0;
uint8_t* g_game = nullptr;
template <class F> F fn(int s) { return reinterpret_cast<F>(g_game + kSym[s].rva); }

bool same(const void* at, const char* pat) {
    uint8_t b[64];
    int n = 0;
    uint8_t want[64];
    bool any[64];
    for (const char* p = pat; *p;) {
        if (*p == ' ') { p++; continue; }
        any[n] = *p == '?', want[n] = any[n] ? 0 : (uint8_t)strtoul(std::string(p, 2).c_str(), nullptr, 16);
        n++, p += *p == '?' && p[1] != '?' ? 1 : 2;
    }
    if (!n) return true;
    if (!memRead(at, b, n)) return false;
    for (int i = 0; i < n; i++) if (!any[i] && b[i] != want[i]) return false;
    return true;
}
template <class T> bool rd(uint64_t a, T& v) { return a > 0x10000 && a < 0x800000000000ull && memRead((void*)a, &v, sizeof(T)); }
template <class T> bool wr(uint64_t a, T v) { return a > 0x10000 && a < 0x800000000000ull && memWrite((void*)a, &v, sizeof(T)); }
uint32_t kindOf(uint64_t obj, uint64_t* klass = nullptr) {  // l'empreinte du type d'un objet du script
    uint64_t c = 0;
    uint32_t k = 0;
    if (!rd(obj, c)) return 0;
    if (klass) *klass = c;
    return rd((c & 0x00FFFFFFFFFFFFFFull) + 0x18, k) ? k : 0;
}

// ---- Garde-fou. « essai N » est écrit avant chaque moment risqué, « ok » six secondes après si le jeu tourne encore.
// Un « essai » trouvé au lancement veut dire que le jeu s'est arrêté pendant : pas d'icône cette fois, un second essai
// à la suivante (il a pu être quitté juste à ce moment), et plus d'icône du tout si ça recommence.
std::wstring markFile() { return g_paths.dir + L"\\icone.txt"; }
std::string mark() {
    char b[32] = "";
    if (FILE* f = _wfopen(markFile().c_str(), L"rb")) {
        size_t n = fread(b, 1, 31, f);
        b[n] = 0, fclose(f);
    }
    return b;
}
void setMark(const std::string& s) {
    if (FILE* f = _wfopen(markFile().c_str(), L"wb")) fputs(s.c_str(), f), fclose(f);
}
std::atomic<int> g_strikes{0}, g_risk{0};
void risky() {  // le fil à part continue pendant le menu pause, quand les scripts sont arrêtés
    const int mine = ++g_risk;
    setMark("essai " + std::to_string(g_strikes + 1));
    std::thread([mine] {
        Sleep(6000);
        if (mine == g_risk) setMark("ok");
    }).detach();
}

std::atomic<bool> g_ok{false}, g_dead{false}, g_landed{false}, g_chosen{false}, g_home{false}, g_iconReady{false};
std::atomic<uint32_t> g_focus{0};
std::mutex g_mx;
std::atomic<uint32_t> g_ids[64];
std::atomic<int> g_idN{0};

struct Grid { uint64_t list = 0, data = 0, wrapClass = 0, itemClass = 0; uint32_t len = 0, room = 0, count = 0, changes = 0; };
// La grille de l'accueil HOME : une liste de cases, chacune une boîte autour d'une icône. Faux si quoi que ce soit étonne.
bool grid(uint64_t home, Grid& g, uint32_t* ids = nullptr) {
    g = Grid{};
    for (uint64_t off : {0x28ull, 0x30ull}) {
        if (!rd(home + off, g.list) || !rd(g.list + 8, g.data) || !rd(g.list + 0x10, g.count) || !rd(g.list + 0x14, g.changes) || !rd(g.data + 8, g.len) || !rd(g.data + 12, g.room)) continue;
        if (!g.count || g.count > g.room || g.room > 64 || g.len < g.count || g.len > 64) continue;
        bool ok = true;
        for (uint32_t i = 0; ok && i < g.count; i++) {
            uint64_t box = 0, item = 0, bc = 0, ic = 0;
            uint32_t id = 0;
            ok = rd(g.data + 0x28 + 8ull * i, box) && kindOf(box, &bc) == kWrapClass && rd(box + 8, item) && kindOf(item, &ic) == kItemClass && rd(item + 8, id);
            if (!ok) break;
            if (ids) ids[i] = id;
            g.wrapClass = bc & 0x00FFFFFFFFFFFFFFull, g.itemClass = ic & 0x00FFFFFFFFFFFFFFull;
        }
        if (ok) return true;
    }
    return false;
}
void lock(bool on) { fn<void (*)(void*)>(on ? Lock : Unlock)(g_game + kLockObject); }
void tell(int what, uint64_t field) { fn<void (*)(void*)>(what)((void*)field); }
uint64_t make(uint64_t klass) {
    void* o = nullptr;
    fn<void (*)(void**, void*)>(New)(&o, (void*)klass);
    return (uint64_t)o;
}
bool plain(uint64_t klass) {  // un type ordinaire : ses objets naissent dans la zone jeune
    uint32_t f = 0;
    return rd(klass + 0x6C, f) && !(f & 0x405C);
}
const char* append(uint64_t home) {
    Grid g, was;
    if (!grid(home, was)) return "grille illisible";
    if (was.count >= was.room) return "plus de place dans la grille";
    if (!plain(was.wrapClass) || !plain(was.itemClass)) return "type de case inattendu";
    const uint32_t at = was.count;
    // la boîte d'abord, rangée après la dernière case : invisible tant que le compte n'a pas bougé. Chaque création
    // peut faire bouger les objets du script : tout est relu ensuite.
    uint64_t box = make(was.wrapClass), item = 0, inner = 1, young = 0;
    if (!box || kindOf(box) != kWrapClass || !grid(home, g) || g.count != at || g.changes != was.changes) return "boîte";
    fn<void (*)(void*, uint32_t, void*)>(Store)((void*)g.data, at, (void*)box);
    if (g.len <= at && !wr(g.data + 8, at + 1)) return "longueur";
    item = make(g.itemClass);
    if (!item || kindOf(item) != kItemClass || !grid(home, g) || g.count != at || g.changes != was.changes) return "icône";
    // la boîte doit être vide et encore jeune : y ranger l'icône ne demande alors rien de plus au ramasse-miettes
    if (!rd(g.data + 0x28 + 8ull * at, box) || kindOf(box) != kWrapClass || !rd(box + 8, inner) || inner) return "boîte perdue";
    if (!rd((uint64_t)(g_game + kYoung), young) || box - young >= kYoungSize) return "boîte trop vieille";
    lock(true);
    const uint32_t id = kApp, none = 0;
    const uint64_t pic = g_iconReady ? kDict : kIconKey;
    const uint8_t flags[3] = {0, 1, 0};  // pas de pastille, active, sans animation
    const char* why = nullptr;
    if (!wr(item + 8, id) || !wr(item + 12, none) || !wr(item + 16, pic) || !memWrite((void*)(item + 24), flags, 3) || !wr(box + 8, item)) why = "champs";
    if (!why) {
        for (uint64_t o : {8ull, 16ull, 24ull, 12ull}) tell(Notify, item + o);
        uint64_t b2 = 0, i2 = 0;  // les annonces n'ont rien dû faire bouger : vérifié avant de valider
        uint32_t id2 = 0;
        if (!grid(home, g) || g.count != at || !rd(g.data + 0x28 + 8ull * at, b2) || !rd(b2 + 8, i2) || !rd(i2 + 8, id2) || id2 != kApp) why = "vérification";
        else if (!wr(g.list + 0x10, at + 1) || !wr(g.list + 0x14, g.changes + 1)) why = "compte";
        else {
            uint64_t l = 0;
            tell(Appended, home + (rd(home + 0x28, l) && l == g.list ? 0x28 : 0x30));
        }
    }
    lock(false);
    return why;
}

// L'écran d'accueil auquel appartient le champ annoncé, ou 0. Le jeu annonce des centaines de champs par seconde : un
// seul bloc lu à chaque fois, et les types déjà vus ne sont pas relus.
uint64_t homeOf(uint64_t field, int& from) {
    static uint64_t homeClass = 0, others[64];
    static ULONGLONG fresh = 0;
    if (field < 0x10000 || (field & 3)) return 0;
    if (GetTickCount64() - fresh > 5000) fresh = GetTickCount64(), homeClass = 0, memset(others, 0, sizeof(others));
    constexpr int kOff[] = {0x44, 0x48, 0x90, 0x9C, 0x40, 0x50}, kMax = 0x9C + 8;
    uint8_t around[kMax];
    const bool block = memRead((void*)(field - kMax), around, sizeof(around));
    for (int off : kOff) {
        uint64_t c = 0;
        if ((field - off) & 7) continue;
        if (block) memcpy(&c, around + kMax - off - 8, 8);
        else if (!rd(field - off - 8, c)) continue;
        c &= 0x00FFFFFFFFFFFFFFull;
        if (c < 0x10000 || (c & 7) || c >= 0x800000000000ull) continue;
        uint64_t& other = others[(c >> 4 ^ c >> 10) & 63];
        if (c != homeClass) {
            uint32_t k = 0;
            if (other == c) continue;
            if (!rd(c + 0x18, k) || k != kHomeClass) { other = c; continue; }
            homeClass = c;
        }
        return from = off, field - off;
    }
    return 0;
}

// Après chaque « champ changé » du script du téléphone, sur son fil. Quand une icône prend la sélection, le script
// écrit son nom (+44, +48, +90) : la grille est alors complète. Homestead ajoute la sienne à la fin du remplissage et ne
// reconnaît que la grille du jeu : on passe toujours après lui.
void onField(uint64_t, const uint64_t* args, int argc, const uint64_t*) {
    if (argc < 1 || g_dead) return;
    std::unique_lock<std::mutex> l(g_mx, std::try_to_lock);
    if (!l.owns_lock()) return;
    int from = 0;
    const uint64_t home = homeOf(args[0], from);
    if (!home) return;
    Grid g;
    uint32_t ids[64];
    if (!grid(home, g, ids)) { g_landed = false; return; }
    bool ours = false, settings = false, his = false;
    for (uint32_t i = 0; i < g.count; i++) ours |= ids[i] == kApp, settings |= ids[i] == kSettings, his |= ids[i] == kHomestead;
    static int said = 0;
    if (said < 12) said++, tvLog("téléphone : champ +%X, %u icônes sur %u places%s", from, g.count, g.room, ours ? ", la nôtre y est" : "");
    for (uint32_t i = 0; i < g.count; i++) g_ids[i] = ids[i];
    g_idN = (int)g.count;
    g_landed = ours;
    if (!ours && g_focus == kApp) g_focus = 0;  // une grille neuve sans notre icône : elle ne peut pas y être choisie, c'est un reste de la fois d'avant
    if (ours || !g_ok || g.count < 6 || !(from == 0x44 || from == 0x48 || from == 0x90 || from == 0x9C)) return;
    // grille complète : Réglages y est (et la case de Homestead s'il est installé), ou elle ne bouge plus
    static uint32_t seen = 0;
    static uint64_t seenList = 0;
    static ULONGLONG seenAt = 0;
    const ULONGLONG now = GetTickCount64();
    if (seen != g.count || seenList != g.list) seen = g.count, seenList = g.list, seenAt = now;
    if (!(settings && (his || !GetModuleHandleW(L"homestead.dll"))) && now - seenAt < 400) return;
    static int fails = 0;
    static bool first = true;
    if (g.count >= g.room) {
        if (first) first = false, tvLog("icône : la grille est pleine (%u), la barre du bas la remplace", g.count);
        return;
    }
    if (first) first = false, risky();
    if (const char* why = append(home)) {
        tvLog("icône : %s", why);
        if (++fails >= 5) g_dead = true, tvLog("icône : abandon jusqu'au prochain lancement");
        return;
    }
    if (g.count < 64) g_ids[g.count] = kApp, g_idN = (int)g.count + 1;
    fails = 0, g_landed = true;
    static int added = 0;
    if (added++ < 5) tvLog("icône ajoutée au téléphone, place %u sur %u", g.count + 1, g.room);
}
void onPeek(uint64_t, const uint64_t* args, int argc, const uint64_t* ret) {
    if (argc < 2 || !ret || !(ret[0] & 0xFF) || (uint32_t)args[0] != joaat("cellphone")) return;
    uint64_t c[2];
    if (!memRead((void*)args[1], c, sizeof(c))) return;
    const uint32_t ev = (uint32_t)c[0], p = (uint32_t)c[1];
    if (ev == joaat("item_focused")) {
        bool tile = p == kApp;
        for (int i = 0; i < g_idN && i < 64; i++) tile |= g_ids[i] == p;
        g_focus = p, g_home = tile;
    } else if (ev == joaat("item_selected")) {
        if (p == 0xE15DE0A1 && g_focus == kApp && g_home) {
            static std::atomic<ULONGLONG> last{0};  // le script peut relire plusieurs fois le même appui
            const ULONGLONG now = GetTickCount64();
            if (now - last.exchange(now) > 300) g_chosen = true;
        } else if (p == 0xE15DE0A1 || p == joaat("temp_exit_screen")) g_home = false, g_focus = 0;  // une appli s'ouvre, ou le téléphone se ferme
    }
}

// ---- L'image de l'icône
typedef void* (*TxdImageFn)(void* provider, uint32_t use, uint64_t dict, uint32_t tex, const void* rect);
typedef void* (*StoreImageFn)(void* self, const uint8_t* args, uint64_t key, const void* rect);
typedef uint64_t (*ReadyFn)(const uint8_t* ref);
typedef uint64_t (*SizeFn)(float* out, uint64_t key);
StoreImageFn g_storeImage = nullptr;
ReadyFn g_ready = nullptr;
SizeFn g_size = nullptr;
void* hkStoreImage(void* self, const uint8_t* args, uint64_t key, const void* rect) {
    if (key != kDict) return g_storeImage(self, args, key, rect);
    void* provider = *(void**)((uint8_t*)self + 0x18);
    void* r = fn<TxdImageFn>(TxdImage)(provider, *(const uint32_t*)(args + 0x10), kDict, kTex, rect);
    return r ? r : g_storeImage(self, args, key, rect);
}
// Le jeu demande si l'image est chargée, puis sa taille : il ne connaît pas la nôtre
uint64_t hkReady(const uint8_t* ref) { return ref && *(const uint64_t*)(ref + 8) == kDict ? 1 : g_ready(ref); }
uint64_t hkSize(float* out, uint64_t key) {
    if (key != kDict || !out) return g_size(out, key);
    out[0] = out[1] = 128;
    return 0;
}
#pragma pack(push, 1)
struct TexDesc { uint16_t w, h, mips = 1; uint8_t u6 = 1, format = 0x1C, u8 = 0xFF, u9 = 0, u10 = 1, u11 = 0, f12 = 0, f13 = 0, pad[2]{}; };
#pragma pack(pop)
const char* iconPlaces() {
    // le début de ces fonctions peut déjà être détourné par Homestead : la suite suffit pour les reconnaître
    if (!same(g_game + kSym[StoreImage].rva + 24, "E8 ? ? ? ? 48 85 C0 74 60 0F B7 40 06 48 8B 0D") || !same(g_game + kSym[TxdImage].rva + 23, "89 D6 4C 89 C0 31 D2 4C 8B 15") ||
        !same(g_game + kSym[Ready].rva + 10, "53 48 83 EC 30 4C 8B 79 08") || !same(g_game + kSym[NatSize].rva + 5, "48 C7 01 00 00 00 00 48 85 D2")) return "la recherche d'images du jeu a changé";
    return nullptr;
}
// Tant que notre image n'est pas rangée, ces trois-là laissent tout passer : on peut les poser d'avance, à côté du jeu.
const char* hookIcon() {
    if (const char* why = iconPlaces()) return why;
    HMODULE me = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void*)&hkStoreImage, &me);
    if (!hookInstall(me, g_game + kSym[Ready].rva, (void*)&hkReady, (void**)&g_ready, nullptr, 0) || !hookInstall(me, g_game + kSym[NatSize].rva, (void*)&hkSize, (void**)&g_size, nullptr, 0) ||
        !hookInstall(me, g_game + kSym[StoreImage].rva, (void*)&hkStoreImage, (void**)&g_storeImage, nullptr, 0)) return "accroche refusée";
    return nullptr;
}
const char* loadIcon() {
    void* store = g_game + kPicStore;
    uint64_t vt = 0;
    if (!rd((uint64_t)store, vt) || vt != (uint64_t)(g_game + kPicStoreVt)) return "les images du jeu ne sont pas prêtes";
    if (!fn<bool (*)(void*, uint64_t)>(KeyExists)(store, kDict)) {  // déjà là après un rechargement des mods
        TexDesc d{128, 128};
        struct { const void* px; uint64_t size, r[3]; } src{kAppIcon, sizeof(kAppIcon), {}};
        alignas(16) uint8_t extra[0x30]{};
        void* tex = fn<void* (*)(uint64_t, const void*, uint32_t, uint32_t, const void*, uint32_t, uint8_t, void*, uint64_t, void*)>(CreateTex)(0, &d, 0, 2, &src, 8, 0, extra, 0, nullptr);
        if (!tex) return "texture refusée";
        void* dict = fn<void* (*)(uint64_t)>(Alloc)(0x40);
        if (!dict) return "mémoire refusée";
        fn<void* (*)(void*)>(MakeDict)(dict);
        if (!fn<bool (*)(void*, uint32_t, void*)>(AddTex)(dict, kTex, tex)) return "dictionnaire refusé";
        void* slotOf = store;
        uint32_t slot = 0x3FFFFF;
        fn<void (*)(void*, uint32_t*, uint64_t, void*)>(RegDict)(&slotOf, &slot, kDict, dict);
        if (slot == 0x3FFFFF) return "dictionnaire non rangé";
    }
    return nullptr;
}
}  // namespace

void phoneStart() {
    g_game = (uint8_t*)getGameBase();
    if (!nativeWatch(kPeek, &onPeek) || !nativeWatch(kFieldChanged, &onField)) return tvLog("icône : ViceHook ne peut pas écouter le téléphone");
    if (getGameVersion() != 1794606036u) return tvLog("icône : version du jeu inconnue, la barre du bas la remplace");
    for (int i = 0; i < SymN; i++) if (!same(g_game + kSym[i].rva, kSym[i].bytes)) return tvLog("icône : fonction %d du jeu différente, la barre du bas la remplace", i);
    const std::string m = mark();
    if (m.rfind("essai 2", 0) == 0) setMark("arret");
    else if (m.rfind("essai", 0) == 0) {
        setMark("repos");
        return tvLog("icône : le jeu s'est arrêté pendant l'essai, pas d'icône cette fois, second essai au prochain lancement");
    }
    if (m.rfind("arret", 0) == 0 || m.rfind("essai 2", 0) == 0) return tvLog("icône : désactivée, le jeu s'est arrêté deux fois pendant l'essai (efface icone.txt pour réessayer)");
    g_strikes = m.rfind("repos", 0) == 0;
    g_ok = true;
}
void phoneTick() {
    static const ULONGLONG t0 = GetTickCount64();
    static bool tried = false;
    static std::atomic<int> hooks{0};  // 1 en cours, 2 posées, 3 refusées
    static const char* refused = nullptr;
    if (!g_ok || g_dead || tried) return;
    if (!hooks) {
        // Homestead vérifie ces fonctions à son démarrage, puis les détourne : on passe après lui
        const ULONGLONG dt = GetTickCount64() - t0;
        const bool his = GetModuleHandleW(L"homestead.dll") != nullptr;
        const bool done = !same(g_game + kSym[StoreImage].rva, "41 56 56 57 53 48 83 EC 58 48 89 CF 4C 89 C1");
        if (!(his ? (done ? dt > 4000 : dt > 20000) : dt > 1500)) return;
        hooks = 1;
        risky();
        std::thread([] { refused = hookIcon(), hooks = refused ? 3 : 2; }).detach();
        return;
    }
    if (hooks == 1) return;
    tried = true;
    const char* why = refused;
    if (!why) {
        risky();
        lock(true);
        why = loadIcon();
        lock(false);
    }
    if (why) tvLog("image de l'icône : %s", why);
    else tvLog("image de l'icône prête");
    g_iconReady = !why;
}
bool phoneTileLanded() { return g_landed; }
bool phoneTileFocused() { return g_landed && g_home && g_focus == kApp; }
bool phoneTileChosen() { return g_chosen.exchange(false); }
bool phoneOnHome() { return g_home; }
void phoneClosed() { g_home = false, g_landed = false, g_focus = 0; }
