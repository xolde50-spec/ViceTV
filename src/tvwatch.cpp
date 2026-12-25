// Les télés du jeu passent des vidéos « bink ». On écoute les fonctions du jeu qui les lancent et les posent sur un
// objet : on sait ainsi quelle télé est allumée, et quand le joueur change de chaîne. Rien n'est modifié ici, à part
// le volume quand ViceTV prend la place. Les adresses viennent des tables de VISE 0.9.1 (licence MIT).
// Vu dans Homestead : SET_FROM_HASH(empreinte) rend un numéro de vidéo ; LOAD_STATE passe à 2 ; une seule fois,
// UPDATE_ON_ENTITY(télé, 0, vidéo) et les ATTACH ; PLAY. Pour changer : STOP, RELEASE, UPDATE(télé, 0, -1), puis pareil.
#include "tvwatch.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "vh.h"
#include "natives.h"

void tvLog(const char* fmt, ...);

namespace {
struct Ctx { uint64_t* args; uint64_t* ret; int32_t argc, retc; };
typedef void (*Handler)(Ctx*);
enum { SetHash, Queue, Group, AttachEnt, AttachRt, UpdEnt, UpdMap, UpdModel, Play, Pause, Stop, Release, Volume, Audio, Draw, RtEnt, RtSet, RtMap, Clear, Count };
struct Nat { uint64_t id; uint32_t rva; int argc; const char* name; const char* form; };  // form : i entier, h empreinte, f décimal, e télé (2 cases), u 64 bits
const Nat kNat[Count] = {
    {0x41A3B779106F0024ull, 0x3C12810, 1, "SET_FROM_HASH", "hiiiif"},
    {0xE0FCB7D6D18D9593ull, 0x3C10090, 1, "QUEUE_MEDIA", "hhhffi"},
    {0x67F1BF9C5E9C0AA1ull, 0x3C0FD70, 0, "PREPARE_GROUP", "hhhh"},
    {0x9260B80BE1CB2C3Aull, 0x3C05AC0, 3, "ATTACH_ENTITY", "ie"},
    {0x48A2E72C85A0662Aull, 0x3C05A40, 3, "ATTACH_TARGET", "ieh"},
    {0xB385BE27CFC70B7Aull, 0x3C17E40, 4, "UPDATE_ENTITY", "eii"},
    {0xE309B60C1D5C5EFEull, 0x3C17ED0, 3, "UPDATE_MAP", "iii"},
    {0x8355B9036B837360ull, 0x3C17F30, 3, "UPDATE_MODEL", "uii"},
    {0xA5016779EEC949E3ull, 0x3C0FCD0, 1, "PLAY", "i"},
    {0xC8E7BC3D89BC19D4ull, 0x3C0FA20, 1, "PAUSE", "i"},
    {0x2A7CF556B27DD496ull, 0x3C173C0, 1, "STOP", "i"},
    {0x1F33DC2C833FD48Bull, 0x3C10830, 1, "RELEASE", "i"},
    {0x1EB7555E83290BD6ull, 0x3C128E0, 2, "VOLUME", "if"},
    {0xF8D32A3691B174F6ull, 0x3C13210, 1, "ENTITY_AUDIO", "iefi"},
    {0xC55C0C33D58CEC75ull, 0x3C07A00, 1, "DRAW", "ifffff"},
    {0x8322B5196D98C143ull, 0x3C17F90, 2, "TARGET_ON_ENTITY", "eii"},
    {0x1490BD4CB4A1F498ull, 0x3C14BC0, 2, "ENTITY_TARGETS", "euuuui"},
    {0x5AABB75840D3E886ull, 0x3C15B10, 1, "MAP_TARGETS", "iuuuui"},
    {0xBAE671650F1973DDull, 0x3C06730, 1, "CLEAR_PLAYLIST", "i"},
};
constexpr int kMovies = 32, kTvs = 24;
constexpr ULONGLONG kKeyMs = 1200, kLoadMs = 5000;
constexpr float kNear = 15, kReach = 3.5f;  // à portée de bras : changer de chaîne se fait devant la télé
constexpr uint32_t kKnownTv[] = {0x7C212375u, 0x0233319Eu};  // les deux chaînes de Homestead, dans l'ordre

struct Movie { bool alive = false, volSeen = false; uint32_t media = 0; ULONGLONG born = 0, keyAt = 0; int dir = 1; float vol = 1; };
enum Kind { ByEntity, ByMap, ByModel, Unknown };
struct Tv {
    bool used = false, on = false, keyed = false;
    Kind kind = ByEntity;
    uint64_t a = 0, b = 0;
    int movie = -1;
    uint32_t media = 0;
    ULONGLONG since = 0, last = 0, offAt = 0, changedAt = 0;
    int prev = -1;             // la vidéo d'avant
    int hs = 0;                // Homestead y passe sa chaîne 1 ou 2 (0 : non, ou éteinte)
    ULONGLONG hsCut = 0;       // il vient de retirer sa vidéo : éteinte, ou la suivante arrive
    int calls = 0;
    // rempli sur le fil des scripts
    Entity ent;
    bool hasEnt = false, near_ = false, said = false;
    float dist = 0;
    ULONGLONG checkedAt = 0;
};
SRWLOCK g_lk = SRWLOCK_INIT;
struct Hold { Hold() { AcquireSRWLockExclusive(&g_lk); } ~Hold() { ReleaseSRWLockExclusive(&g_lk); } };
Movie g_mov[kMovies];
Tv g_tv[kTvs];
ULONGLONG g_keyAt = 0;
int g_keyDir = 1;
DWORD g_keyVk = 0;
int g_change = 0, g_changeTv = -1;
ULONGLONG g_changeAt = 0;
struct { int id = -1; ULONGLONG at = 0; } g_next[kMovies];  // la suite déjà prévue par le jeu : les programmes d'ambiance s'enchaînent tout seuls
ULONGLONG g_hsSet = 0;                                       // dernière vidéo demandée par Homestead
struct { uint64_t a = 0, b = 0; Kind kind = ByEntity; ULONGLONG at = 0; } g_rt;  // le dernier objet qui a reçu un écran de script
std::atomic<DWORD> g_mine{0};        // notre propre appel est en cours sur ce fil
std::atomic<uint64_t> g_holdA{0}, g_holdB{0};  // la télé que ViceTV occupe : les vidéos du jeu n'y vont plus
std::atomic<int> g_holdMovie{-1};              // celle qui y serait sans nous
// Le jeu relie aussi son programme à la télé (ATTACH), à chaque nouveau plan : la lumière de l'écran suit alors ce programme
// caché, par paliers (vu sur une vidéo de xolde). Pendant qu'on occupe la télé, on retient ces liens au lieu de les faire.
std::atomic<int> g_holdEnt{-1}, g_holdRt{-1}, g_heldBack{0};
std::atomic<uint32_t> g_holdHash{0};
DWORD g_scriptThread = 0;
Handler g_orig[Count] = {};

// ---- Journal : les 70 premiers appels différents, puis les changements d'état. Écrit par le fil des scripts.
std::vector<std::string> g_lines;
uint64_t g_seen[70];
int g_seenN = 0, g_notes = 0;
void say(const std::string& s) { if (g_lines.size() < 100) g_lines.push_back(s); }
void noteState(const char* fmt, ...) {
    if (g_notes >= 120) return;
    g_notes++;
    char b[300];
    va_list v;
    va_start(v, fmt);
    vsnprintf(b, sizeof(b), fmt, v);
    va_end(v);
    say(b);
}
void trace(int n, const uint64_t* a, int argc, const uint64_t* ret) {
    if (g_seenN >= 70) return;
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](uint64_t v) { h = (h ^ v) * 1099511628211ull, h ^= h >> 29; };
    mix(n);
    const char* f = kNat[n].form;
    for (int i = 0; *f && i < argc; f++) {
        if (*f == 'e' || *f == 'u') mix(a[i]);
        else if (*f != 'f') mix((uint32_t)a[i]);
        i++;
        if (*f == 'e' && i < argc) mix(a[i++]);
    }
    if (ret && (n == UpdEnt || n == UpdMap || n == UpdModel)) mix(ret[0] & 0xFF);
    for (int i = 0; i < g_seenN; i++) if (g_seen[i] == h) return;
    int same = 0;  // une fonction bavarde ne prend pas toute la place
    static uint8_t per[Count];
    if ((same = per[n]) >= 14) return;
    per[n] = (uint8_t)(same + 1);
    g_seen[g_seenN++] = h;
    char b[64];
    std::string s = std::string("télé du jeu [") + (GetCurrentThreadId() == g_scriptThread ? "mod" : "jeu") + "] " + kNat[n].name + "(";
    f = kNat[n].form;
    for (int i = 0; *f && i < argc; f++) {
        float x;
        if (*f == 'f') memcpy(&x, &a[i], 4), snprintf(b, sizeof(b), "%.3g", x), i++;
        else if (*f == 'h') snprintf(b, sizeof(b), "#%08X", (uint32_t)a[i++]);
        else if (*f == 'i') snprintf(b, sizeof(b), "%d", (int32_t)a[i++]);
        else if (*f == 'u') snprintf(b, sizeof(b), "%016llX", (unsigned long long)a[i++]);
        else snprintf(b, sizeof(b), "<%llX:%llX>", (unsigned long long)a[i], (unsigned long long)(i + 1 < argc ? a[i + 1] : 0)), i += 2;
        s += b;
        if (f[1] && i < argc) s += ", ";
    }
    s += ")";
    if (ret && (n == SetHash || n == Queue || n == Group || n == UpdEnt || n == UpdMap || n == UpdModel || n == RtEnt)) snprintf(b, sizeof(b), " -> %d", (int32_t)ret[0]), s += b;
    const ULONGLONG dt = GetTickCount64() - g_keyAt;
    if (g_keyAt && dt < 3000) snprintf(b, sizeof(b), "  (touche %02lX il y a %llu ms)", g_keyVk, dt), s += b;
    say(s);
}

// ---- Suivi. Verrou tenu.
Movie* movie(int id) { return id >= 0 && id < kMovies ? &g_mov[id] : nullptr; }
bool sameTv(const Tv& t, Kind k, uint64_t a, uint64_t b) { return t.used && t.kind == k && t.a == a && t.b == b; }
Tv* tvFor(Kind k, uint64_t a, uint64_t b) {
    for (Tv& t : g_tv) if (sameTv(t, k, a, b)) return &t;
    Tv* old = nullptr;
    for (Tv& t : g_tv) {
        if (!t.used) { old = &t; break; }
        if (!old || (old->on && !t.on) || (old->on == t.on && t.last < old->last)) old = &t;
    }
    const int i = int(old - g_tv);
    if (g_changeTv == i) g_change = 0, g_changeTv = -1;
    *old = Tv{};
    old->used = true, old->kind = k, old->a = a, old->b = b;
    return old;
}
void off(Tv& t, ULONGLONG now) {
    if (!t.on) return;
    t.on = false, t.offAt = now, t.prev = t.movie, t.movie = -1, t.calls = 0;
}
void change(Tv& t, int dir, ULONGLONG now, const char* why) {
    t.keyed = true, t.changedAt = now;
    g_change = dir, g_changeTv = int(&t - g_tv), g_changeAt = now;
    noteState("télé %d du jeu : le joueur change de chaîne (%s)", int(&t - g_tv), why);
}
// La télé T passe maintenant la vidéo ID.
void shows(Tv& t, int id, uint32_t media, ULONGLONG now) {
    t.last = now, t.calls++;
    const bool same = t.on && t.movie == id;
    const int hs = media == kKnownTv[0] ? 1 : media == kKnownTv[1] ? 2 : 0;
    if (hs) {
        const int was = t.hs;
        t.hs = hs, t.hsCut = 0;
        if (was != hs) noteState("télé %d du jeu : Homestead passe sa chaîne %d", int(&t - g_tv), hs);
        if (was == 1 && hs == 2) change(t, 1, now, "Homestead");
    } else if (!same && !t.hs) {
        const int prev = t.on ? t.movie : t.offAt && now - t.offAt < kLoadMs ? t.prev : -1;
        const bool key = g_keyAt && now - g_keyAt < kKeyMs && g_keyAt > t.changedAt && g_keyAt > t.since;
        const bool planned = prev >= 0 && prev < kMovies && g_next[prev].id == id && g_next[prev].at < g_keyAt;
        if (prev >= 0 && key && !planned) change(t, g_keyDir, now, "télé du jeu");
    }
    if (!t.on) t.since = now, t.calls = 1;
    t.on = true, t.movie = id, t.media = media;
}
void newMedia(int id, uint32_t media, ULONGLONG now) {
    Movie* m = movie(id);
    if (!m) return;
    const bool swap = m->alive && m->media != media;
    const float vol = m->vol;
    const bool seen = m->volSeen;
    *m = Movie{};
    m->alive = true, m->media = media, m->born = now;
    if (swap) m->vol = vol, m->volSeen = seen;
    for (uint32_t k : kKnownTv) if (k == media) g_hsSet = now;
}
void gone(int id, ULONGLONG now, bool released) {
    for (Tv& t : g_tv) if (t.used && t.on && t.movie == id) off(t, now);
    if (Movie* m = movie(id)) if (released) *m = Movie{};
}
void onScreen(Kind k, uint64_t a, uint64_t b, int id, bool ok, ULONGLONG now) {
    if (k != ByMap && !a && !b) return;
    if (id < 0) {  // plus rien sur cette télé
        for (Tv& t : g_tv) if (sameTv(t, k, a, b)) {
            if (t.hs) t.hsCut = now;
            off(t, now);
        }
        return;
    }
    if (id >= 256) return;
    if (!ok) {  // pas prête : ne compte que si elle y était déjà
        for (Tv& t : g_tv) if (sameTv(t, k, a, b) && t.on && t.movie == id) t.last = now, t.calls++;
        return;
    }
    const Movie* m = movie(id);
    shows(*tvFor(k, a, b), id, m ? m->media : 0, now);
}
void heard(int n, const uint64_t* a, int argc, const uint64_t* ret) {
    if (argc < kNat[n].argc || g_mine == GetCurrentThreadId()) return;
    const ULONGLONG now = GetTickCount64();
    Hold l;
    trace(n, a, argc, ret);
    const int r = ret ? (int32_t)ret[0] : -1;
    switch (n) {
    case SetHash: newMedia(r, (uint32_t)a[0], now); break;
    case Queue: {  // (vidéo en cours, empreinte de la suite...) -> numéro de la suite
        const uint32_t p = (uint32_t)a[0];
        if (p < (uint32_t)kMovies && r >= 0 && r < kMovies && argc > 1) newMedia(r, (uint32_t)a[1], now), g_next[p].id = r, g_next[p].at = now;
        break;
    }
    case AttachEnt: case AttachRt: onScreen(ByEntity, a[1], a[2], (int32_t)a[0], true, now); break;
    case UpdEnt: onScreen(ByEntity, a[0], a[1], (int32_t)a[3], ret && (ret[0] & 0xFF), now); break;
    case UpdMap: onScreen(ByMap, (uint32_t)a[0], 0, (int32_t)a[2], ret && (ret[0] & 0xFF), now); break;
    case UpdModel: onScreen(ByModel, a[0], 0, (int32_t)a[2], ret && (ret[0] & 0xFF), now); break;
    case Stop: gone((int32_t)a[0], now, false); break;
    case Release: gone((int32_t)a[0], now, true); break;
    case Volume: if (Movie* m = movie((int32_t)a[0])) memcpy(&m->vol, &a[1], 4), m->volSeen = true; break;
    case RtEnt: case RtSet: g_rt.a = a[0], g_rt.b = a[1], g_rt.kind = ByEntity, g_rt.at = now; break;
    case RtMap: g_rt.a = (uint32_t)a[0], g_rt.b = 0, g_rt.kind = ByMap, g_rt.at = now; break;
    case Draw: {  // dessinée par le script lui-même : sur un écran d'objet, ou n'importe où ailleurs
        const int id = (int32_t)a[0];
        const Movie* m = movie(id);
        if (!m || !m->alive) break;
        bool placed = false;
        for (Tv& t : g_tv) if (t.used && t.on && t.movie == id && t.kind != Unknown) placed = true, t.last = std::max(t.last, now);
        if (placed) break;
        bool known = false;
        for (uint32_t k : kKnownTv) known |= k == m->media;
        if (g_rt.at) onScreen(g_rt.kind, g_rt.a, g_rt.b, id, true, now);
        else if (known) onScreen(Unknown, 1, 0, id, true, now);
        break;
    }
    default: break;
    }
}
template <int N> void hook(Ctx* c) {
    uint64_t a[12] = {};
    const int argc = c->argc < 0 ? 0 : c->argc > 12 ? 12 : c->argc;
    if (c->args) memcpy(a, c->args, size_t(argc) * 8);  // la fonction peut écrire par-dessus
    if (N == UpdEnt && argc >= 4 && g_holdA && a[0] == g_holdA && a[1] == g_holdB && g_mine != GetCurrentThreadId()) {
        g_holdMovie = (int32_t)a[3];  // écran occupé : on note, sans rien changer dessus
        if (c->ret) c->ret[0] = 1;
        return heard(N, a, argc, c->ret);
    }
    if ((N == AttachEnt || N == AttachRt) && argc >= 3 && g_holdA && a[1] == g_holdA && a[2] == g_holdB && g_mine != GetCurrentThreadId()) {
        if (N == AttachEnt) g_holdEnt = (int32_t)a[0];
        else g_holdRt = (int32_t)a[0], g_holdHash = argc >= 4 ? (uint32_t)a[3] : 0x05D79562u;
        g_heldBack++;
        return heard(N, a, argc, c->ret);
    }
    g_orig[N](c);
    heard(N, a, argc, c->ret);
}
template <int N> void watch(uint64_t, const uint64_t* a, int argc, const uint64_t* ret) { heard(N, a, argc, ret); }
template <int... N> void tables(Handler* h, NativeWatcher* w, std::integer_sequence<int, N...>) { ((h[N] = &hook<N>, w[N] = &watch<N>), ...); }

// L'adresse est la bonne si la fonction contient bien l'empreinte de son nom, comme toutes celles du jeu.
bool rightPlace(const uint8_t* f, uint64_t id) {
    uint8_t b[0xC0];
    if (!memRead(f, b, sizeof(b))) return false;
    for (size_t i = 0; i + 8 <= sizeof(b); i++) if (!memcmp(b + i, &id, 8)) return true;
    return false;
}
float dist(Vector3 a, Vector3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
// Où est cette télé ? Fil des scripts, sans le verrou : T est une copie.
void locate(Tv& t) {
    const Vector3 me = ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE);
    t.ent = Entity{}, t.hasEnt = false;
    if (t.kind == ByEntity) t.ent.a = t.a, t.ent.b = t.b;
    else if (t.kind == ByMap) {
        if (vh::invoke<BOOL>(0x6AB078F6E00BBE28ull, (int)t.a)) {
            t.ent = vh::invoke<Entity>(0x263380AB316081ACull, (int)t.a);
            if (!t.ent.valid()) t.ent = vh::invoke<Entity>(0x447C2625B8CA1D5Bull, (int)t.a);
        }
    } else if (t.kind == ByModel) t.ent = vh::invoke<Entity>(0xB6C9BC961EBC05DDull, me, kNear, t.a, FALSE, FALSE, FALSE);
    t.hasEnt = t.ent.valid() && ENTITY::DOES_ENTITY_EXIST(t.ent);
    if (t.hasEnt) t.dist = dist(ENTITY::GET_ENTITY_COORDS(t.ent, FALSE), me), t.near_ = t.dist <= kNear;
    else t.near_ = t.kind != ByEntity && t.keyed, t.dist = t.near_ ? 1.f : 1e6f;  // sans objet, seulement celle que le joueur manie
}
bool g_mute = false;
struct { bool on = false; uint32_t media = 0; } g_quiet[kMovies];  // les vidéos dont on a coupé le son
void volume(int id, float v) {
    g_mine = GetCurrentThreadId();
    vh::invoke<void>(kNat[Volume].id, id, v);
    g_mine = 0;
}
void quiet() {  // sous ViceTV, les télés d'à côté se taisent
    static ULONGLONG at = 0;
    const ULONGLONG now = GetTickCount64();
    bool want[kMovies] = {};
    float back[kMovies];
    uint32_t media[kMovies];
    bool alive[kMovies];
    {
        Hold l;
        for (int i = 0; i < kMovies; i++) back[i] = g_mov[i].volSeen ? g_mov[i].vol : 1, media[i] = g_mov[i].media, alive[i] = g_mov[i].alive;
        if (g_mute) {
            for (const Tv& t : g_tv) if (t.used && t.on && t.near_ && t.movie >= 0 && t.movie < kMovies) want[t.movie] = true;
            for (int i = 0; i < kMovies; i++) for (uint32_t k : kKnownTv) if (alive[i] && media[i] == k) want[i] = true;
        }
    }
    const bool again = now - at > 200;
    if (again) at = now;
    for (int i = 0; i < kMovies; i++) {
        const bool mine = g_quiet[i].on && g_quiet[i].media == media[i];
        if (want[i]) { if (!mine || again) volume(i, 0), g_quiet[i].on = true, g_quiet[i].media = media[i]; }
        else if (g_quiet[i].on) {
            if (mine && alive[i]) volume(i, back[i]);
            g_quiet[i].on = false;
        }
    }
}
}  // namespace
bool tvLevel(float up) { return up > -1.8f && up < 2.6f; }
namespace {
bool facing(Entity e, float reach) {  // devant le joueur, et dans l'image
    const Vector3 c = CAM::GET_FINAL_RENDERED_CAM_COORD(), r = CAM::GET_FINAL_RENDERED_CAM_ROT(2), p = ENTITY::GET_ENTITY_COORDS(e, FALSE);
    const Vector3 me = ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE);
    if (std::sqrt((p.x - me.x) * (p.x - me.x) + (p.y - me.y) * (p.y - me.y)) > reach || !tvLevel(p.z - me.z)) return false;
    const float fx = -std::sin(r.z), fy = std::cos(r.z), dx = p.x - c.x, dy = p.y - c.y, l = std::sqrt(dx * dx + dy * dy);
    return l < 0.3f || (dx * fx + dy * fy) / l > 0.6f;
}
}  // namespace

static bool g_direct[Count] = {};
static std::atomic<bool> g_hooked{false};
void tvWatchStart() { g_scriptThread = GetCurrentThreadId(); }
void tvWatchHooks() {
    Handler h[Count];
    NativeWatcher w[Count];
    tables(h, w, std::make_integer_sequence<int, Count>());
    HMODULE me = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void*)&tvWatchStart, &me);
    uint8_t* game = (uint8_t*)getGameBase();
    const bool known = game && getGameVersion() == 1794606036u;
    // nativeWatch ne montre pas les appels des autres mods (Homestead) : on se met nous-mêmes devant quand c'est sûr
    for (int i = 0; i < Count; i++) g_direct[i] = known && rightPlace(game + kNat[i].rva, kNat[i].id) && hookInstall(me, game + kNat[i].rva, (void*)h[i], (void**)&g_orig[i], nullptr, 0) > 0;
    g_hooked = true;
}
static void hookRest() {  // celles qui n'ont pas pu l'être : par ViceHook, qui ne l'accepte que du fil des scripts
    Handler h[Count];
    NativeWatcher w[Count];
    tables(h, w, std::make_integer_sequence<int, Count>());
    int direct = 0, simple = 0;
    for (int i = 0; i < Count; i++) {
        if (g_direct[i]) direct++;
        else if (nativeWatch(kNat[i].id, w[i])) simple++;
        else tvLog("télés du jeu : %s introuvable", kNat[i].name);
    }
    tvLog("télés du jeu : %d fonctions suivies (%d en direct)", direct + simple, direct);
}
void tvWatchKey(DWORD vk) {
    switch (vk) {  // sur les télés du jeu : gauche et droite, au clavier ou à la manette
    case VK_LEFT: case VK_RIGHT: case 'E': case 0xCD: case 0xCE: break;
    default: return;
    }
    Hold l;
    g_keyAt = GetTickCount64(), g_keyVk = vk, g_keyDir = vk == VK_LEFT || vk == 0xCD ? -1 : 1;
}
void tvWatchTick() {
    static bool rest = false;
    if (!rest && g_hooked) rest = true, hookRest();
    static ULONGLONG before = 0;
    const ULONGLONG now = GetTickCount64(), gap = before ? now - before : 0;
    before = now;
    std::vector<std::string> lines;
    Tv copy[kTvs];
    {
        Hold l;
        lines.swap(g_lines);
        for (Tv& t : g_tv) {
            if (!t.used || !t.on) continue;
            if (gap > 300) t.last += gap;  // menu pause : le jeu n'a rien pu redire
            // redite à chaque image, puis plus rien : la télé est éteinte. Dite une seule fois : elle reste allumée.
            const bool often = t.calls > 25 && t.last > t.since && (t.last - t.since) / t.calls < 200;
            if (often && now > t.last + 900) off(t, now);
        }
        std::copy(g_tv, g_tv + kTvs, copy);
    }
    for (auto& s : lines) tvLog("%s", s.c_str());
    for (int i = 0; i < kTvs; i++) {
        Tv& t = copy[i];
        if (!t.used || now - t.checkedAt < 250) continue;
        locate(t);
        const bool dead = t.kind == ByEntity && !t.hasEnt;
        static int said = 0;
        if (!t.said && t.hasEnt && said < 24) {
            said++;
            const Vector3 p = ENTITY::GET_ENTITY_COORDS(t.ent, FALSE);
            tvLog("télé %d du jeu : modèle %016llX en %.2f %.2f %.2f, à %.1f m", i, (unsigned long long)vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, t.ent), p.x, p.y, p.z, t.dist);
        }
        Hold l;
        Tv& o = g_tv[i];
        if (!sameTv(o, t.kind, t.a, t.b)) continue;
        if (dead) { o = Tv{}; continue; }
        o.ent = t.ent, o.hasEnt = t.hasEnt, o.near_ = t.near_, o.dist = t.dist, o.checkedAt = now, o.said = true;
    }
    {
        Hold l;  // Homestead a retiré sa vidéo sans en demander une autre : éteinte
        for (Tv& t : g_tv) if (t.used && t.hs && t.hsCut && now - t.hsCut > 150 && g_hsSet < t.hsCut) t.hs = 0, t.hsCut = 0, noteState("télé %d du jeu : Homestead l'éteint", int(&t - g_tv));
    }
    quiet();
}
static bool give(const Tv& t, GameTv& o) {
    o.entity = t.ent, o.hasEntity = t.hasEnt, o.movie = t.movie, o.media = t.media, o.homestead = t.hs;
    return true;
}
bool tvWatchNow(GameTv& tv) {  // la télé allumée que le joueur a devant lui
    Tv copy[kTvs];
    {
        Hold l;
        std::copy(g_tv, g_tv + kTvs, copy);
    }
    const Tv* best = nullptr;
    for (const Tv& t : copy) if (t.used && (t.on || t.hs) && t.hasEnt && t.near_ && facing(t.ent, 4.5f) && (!best || t.dist < best->dist)) best = &t;
    return best && give(*best, tv);
}
bool tvWatchOf(Entity e, GameTv& tv) {
    Tv copy[kTvs];
    {
        Hold l;
        std::copy(g_tv, g_tv + kTvs, copy);
    }
    for (const Tv& t : copy) if (t.used && (t.on || t.hs) && t.hasEnt && t.ent.a == e.a && t.ent.b == e.b) return give(t, tv);
    return false;
}
int tvWatchChange(GameTv& tv) {
    Tv t;
    int d = 0;
    {
        Hold l;
        if (!g_change) return 0;
        d = g_change;
        if (GetTickCount64() - g_changeAt > 1500 || g_changeTv < 0) { g_change = 0; return 0; }
        t = g_tv[g_changeTv];
        if (!t.checkedAt || !t.hasEnt) return 0;  // pas encore située
        g_change = 0;
    }
    // Homestead ne change de chaîne que pour un joueur devant sa télé ; pour le jeu, on vérifie
    if (t.hs ? t.dist > 8 : !facing(t.ent, kReach)) { tvLog("changement de chaîne ignoré : télé à %.1f m", t.dist); return 0; }
    give(t, tv);
    return d;
}
bool tvWatchStill(const GameTv& tv) {  // la télé où l'on est : encore là, encore allumée ?
    if (!tv.hasEntity) return true;
    if (!tv.entity.valid() || !ENTITY::DOES_ENTITY_EXIST(tv.entity)) return false;
    Hold l;
    for (const Tv& t : g_tv) if (t.used && t.kind == ByEntity && t.a == tv.entity.a && t.b == tv.entity.b) {
        if (tv.homestead) return t.hs != 0;
        return !tv.movieOn || t.on || GetTickCount64() - t.offAt < 4000;
    }
    return !tv.homestead;
}
void tvWatchMute(bool on) { g_mute = on; }

// Le jeu (ou Homestead) ne pose plus rien sur cette télé tant qu'on l'occupe ; à la fin il retrouve sa vidéo.
void tvWatchHold(const GameTv* tv) {
    auto put = [](Entity e, int id) {
        g_mine = GetCurrentThreadId();
        vh::invoke<BOOL>(kNat[UpdEnt].id, e, 0, id);
        g_mine = 0;
    };
    static Entity held;
    if (tv && tv->hasEntity) {
        held = tv->entity;
        g_holdMovie = tv->movie, g_holdEnt = -1, g_holdRt = -1, g_heldBack = 0;
        g_holdA = held.a, g_holdB = held.b;
        put(held, -1);
        return;
    }
    if (!g_holdA) return;
    g_holdA = 0, g_holdB = 0;
    if (!ENTITY::DOES_ENTITY_EXIST(held)) return;
    auto living = [](int id) {
        Hold l;
        return id >= 0 && id < kMovies && g_mov[id].alive;
    };
    const int id = g_holdMovie, ent = g_holdEnt, rt = g_holdRt;
    if (g_heldBack) tvLog("télé rendue au jeu : %d liens retenus pendant ViceTV", (int)g_heldBack);
    {  // les liens retenus, refaits dans l'ordre du jeu
        g_mine = GetCurrentThreadId();
        if (living(ent)) vh::invoke<void>(kNat[AttachEnt].id, ent, held);
        if (living(rt)) vh::invoke<void>(kNat[AttachRt].id, rt, held, (uint32_t)g_holdHash);
        g_mine = 0;
    }
    put(held, living(id) ? id : -1);
}

struct Mine { Mine() { g_mine = GetCurrentThreadId(); } ~Mine() { g_mine = 0; } };  // nos appels ne comptent pas comme ceux du jeu
int tvWarmStart() {
    Mine m;
    for (uint32_t k : kKnownTv) if (const int id = vh::invoke<int>(kNat[SetHash].id, k); id >= 0) return id;
    return -1;
}
bool tvWarmReady(int id) { return vh::invoke<int>(0x0435B9DE747F9CE2ull, id) == 2; }
int tvWarmPut(Entity e, int id) {
    Mine m;
    vh::invoke<void>(kNat[Volume].id, id, 0.f);
    const int ok = vh::invoke<int>(kNat[UpdEnt].id, e, 0, id) & 0xFF;
    vh::invoke<void>(kNat[AttachEnt].id, id, e);
    vh::invoke<void>(0xB89B3E498232E254ull, e, TRUE);  // l'écran s'allume
    vh::invoke<void>(kNat[AttachRt].id, id, e, 0x05D79562u);
    vh::invoke<void>(kNat[Play].id, id);
    vh::invoke<void>(kNat[Volume].id, id, 0.f);
    return ok;
}
void tvWarmEnd(Entity e, int id) {
    Mine m;
    if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) vh::invoke<BOOL>(kNat[UpdEnt].id, e, 0, -1);
    vh::invoke<void>(kNat[Stop].id, id);
    vh::invoke<void>(kNat[Release].id, id);
}
