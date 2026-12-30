// ViceTV 2 : YouTube et Twitch sur le téléphone et la télé du jeu (plugin ViceHook).
#include "screen.h"
#include <algorithm>
#include <random>
#include <shellapi.h>
#include <psapi.h>
#include "vh.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <unordered_map>
#include "assets.h"
#include "canvas.h"
#include "natives.h"
#include "net.h"
#include "phone.h"
#include "lang.h"
#include "web.h"
#include "tvscreen.h"
#include "tvwatch.h"

HMODULE g_mod;
static Player* g_player;  // jamais détruit : ses fils peuvent finir après nous

constexpr const char* kVersion = "4.0";

// ---- Réglages et fichiers
struct Settings { int quality = 480, volume = 80, key = VK_F5, delay = 1, inside = 1, light = 0, format = 0, search = 0; bool langSet = false, chain = true, level = true, pad = true; std::string keyName = "F5"; } g_set;
static std::vector<Vid> g_fav;
static std::vector<Tv> g_tvs;
static std::vector<std::string> g_history;

static std::string readAll(const std::wstring& p) {
    std::string s;
    if (FILE* f = _wfopen(p.c_str(), L"rb")) {
        char b[4096];
        size_t n;
        while ((n = fread(b, 1, sizeof(b), f)) > 0) s.append(b, n);
        fclose(f);
    }
    if (s.rfind("\xEF\xBB\xBF", 0) == 0) s.erase(0, 3);
    return s;
}
static std::vector<std::string> split(const std::string& s, const std::string& sep) {
    std::vector<std::string> v;
    size_t a = 0, b;
    while ((b = s.find(sep, a)) != std::string::npos) v.push_back(s.substr(a, b - a)), a = b + sep.size();
    v.push_back(s.substr(a));
    return v;
}
static std::string trim(std::string s) {
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    size_t i = 0;
    while (i < s.size() && (unsigned char)s[i] <= ' ') i++;
    return s.substr(i);
}
static void writeAll(const std::wstring& p, const std::string& s) {
    diskRun([p, s] { if (FILE* f = _wfopen(p.c_str(), L"wb")) fwrite(s.data(), 1, s.size(), f), fclose(f); });
}
static bool setKey(const std::string& v) {
    int k = 0;
    if (v.size() == 1 && isalpha((unsigned char)v[0])) k = toupper((unsigned char)v[0]);
    else if (v.size() > 1 && (v[0] == 'F' || v[0] == 'f') && atoi(v.c_str() + 1) >= 1 && atoi(v.c_str() + 1) <= 12) k = VK_F1 + atoi(v.c_str() + 1) - 1;
    if (!k) return false;
    g_set.key = k, g_set.keyName = v;
    for (char& c : g_set.keyName) c = (char)toupper((unsigned char)c);
    return true;
}
static void saveSettings() {
    char b[1600];
    snprintf(b, sizeof(b),
             "; ViceTV\r\n; language : en, fr, es, de, pt, it, pl, ru, tr, zh, ja, ko\r\nlangue=%s\r\n; qualite : 360, 480, 720 ou 1080\r\nqualite=%d\r\nvolume=%d\r\n; toutes les videos au meme niveau / same loudness : 0, 1\r\nvolume_auto=%d\r\n"
             "; touche qui ouvre l'appli : une lettre, ou F1 a F12\r\ntouche_rapide=%s\r\n; si l'image de la tele glisse quand tu tournes la camera : 0, 1, 2 ou 3\r\nretard=%d\r\n; l'image dans l'ecran meme de la tele : 1, ou dessinee par-dessus : 0\r\nintegre=%d\r\nlumiere=%d\r\n; enchainer les videos / autoplay : 0, 1\r\nenchainer=%d\r\n; LB + RB a la manette, appli fermee : pause, gardes : arret / controller shortcut : 0, 1\r\nraccourci_manette=%d\r\n; format de la tele / TV format : 0 auto, 1 entier (full), 2 bas (bottom), 3 haut (top), 4 centre (center), 5 = 4:3, 6 = 21:9\r\nformat_tele=%d\r\n; moteur de recherche de l'onglet Web / search engine : brave, duckduckgo, google\r\nmoteur=%s\r\n",
             kLangs[g_lang].code, g_set.quality, g_set.volume, g_set.level, g_set.keyName.c_str(), g_set.delay, g_set.inside, g_set.light, g_set.chain, g_set.pad, g_set.format, kSearch[g_set.search].code);
    writeAll(g_paths.dir + L"\\ViceTV.ini", b);
}
static void loadSettings() {
    g_lang = 1;  // l'anglais, tant que rien n'est choisi
    for (const std::string& raw : split(readAll(g_paths.dir + L"\\ViceTV.ini"), "\n")) {
        std::string l = trim(raw);
        size_t e = l.find('=');
        if (l.empty() || l[0] == ';' || e == std::string::npos) continue;
        std::string k = trim(l.substr(0, e)), v = trim(l.substr(e + 1));
        int n = atoi(v.c_str());
        if (k == "langue" || k == "language") g_lang = langNamed(v), g_set.langSet = true;
        else if (k == "qualite") g_set.quality = n <= 360 ? 360 : n <= 480 ? 480 : n <= 720 ? 720 : 1080;
        else if (k == "volume") g_set.volume = std::clamp(n, 0, 100);
        else if (k == "volume_auto") g_set.level = n != 0;
        else if (k == "retard") g_set.delay = std::clamp(n, 0, 3);
        else if (k == "integre") g_set.inside = n != 0;
        else if (k == "lumiere") g_set.light = std::clamp(n, 0, 2);
        else if (k == "enchainer") g_set.chain = n != 0;
        else if (k == "format_tele") g_set.format = std::clamp(n, 0, 6);
        else if (k == "moteur") { for (int i = 0; i < kSearchCount; i++) if (v == kSearch[i].code) g_set.search = i; }
        else if (k == "raccourci_manette") g_set.pad = n != 0;
        else if (k == "touche_rapide") setKey(v);
    }
}
static void saveFav() {
    std::string s = "T, Y, L, R, C ou P|identifiant|titre|chaine|vignette|chaine twitch  (T : chaine Twitch, Y : video YouTube, L : lien, R : rediffusion, C : clip, P : playlist)\r\n";
    for (const Vid& i : g_fav) s += std::string(1, "YTLRCP"[i.kind]) + "|" + i.id + "|" + i.title + "|" + i.channel + "|" + (i.kind == 1 ? "" : i.thumb) + "|" + i.login + "\r\n";
    writeAll(g_paths.dir + L"\\favoris.txt", s);
}
static bool goodId(const Vid& i) {
    if (i.kind == 0) return goodVideo(i.id);
    if (i.kind == 1) return goodChannel(i.id);
    if (i.kind == 2) return goodLink(i.id);
    if (i.kind == 5) return goodPlaylist(i.id);
    if (i.id.empty() || i.id.size() > 120) return false;
    for (unsigned char c : i.id) if (!(isalnum(c) || (i.kind == 4 && (c == '-' || c == '_')))) return false;
    return true;
}
static void loadFav() {
    for (const std::string& raw : split(readAll(g_paths.dir + L"\\favoris.txt"), "\n")) {
        auto p = split(trim(raw), "|");
        const char* k = p[0].size() == 1 ? strchr("YTLRCP", p[0][0]) : nullptr;
        if (p.size() < 2 || !k || !*k) continue;
        p.resize(6);
        Vid i;
        i.kind = (int)std::string("YTLRCP").find(p[0][0]), i.id = trim(p[1]), i.title = p[2].empty() ? p[1] : p[2], i.channel = p[3], i.thumb = p[4], i.login = trim(p[5]);
        if (i.kind == 0 && i.thumb.empty()) i.thumb = "https://i.ytimg.com/vi/" + i.id + "/mqdefault.jpg";
        if (goodId(i)) g_fav.push_back(i);
    }
}
// ---- Ce qu'on a regardé, et où on s'est arrêté. La plus récente d'abord.
struct Watched { Vid v; double pos = 0, dur = 0; };  // POS : -1, regardée jusqu'au bout
static std::vector<Watched> g_watched;
static void saveWatched() {
    std::string s = "; genre|identifiant|position|duree|titre|chaine|vignette|chaine twitch\r\n";
    char b[64];
    for (auto& w : g_watched) {
        snprintf(b, sizeof(b), "|%.0f|%.0f|", w.pos, w.dur);
        std::string t[4] = {w.v.title, w.v.channel, w.v.kind == 1 ? "" : w.v.thumb, w.v.login};
        for (auto& x : t) for (char& c : x) if (c == '|' || (unsigned char)c < ' ') c = '/';
        s += std::string(1, "YTLRCP"[w.v.kind]) + "|" + w.v.id + b + t[0] + "|" + t[1] + "|" + t[2] + "|" + t[3] + "\r\n";
    }
    writeAll(g_paths.dir + L"\\historique.txt", s);
}
static void loadWatched() {
    for (const std::string& raw : split(readAll(g_paths.dir + L"\\historique.txt"), "\n")) {
        auto p = split(trim(raw), "|");
        const char* k = p[0].size() == 1 ? strchr("YTLRCP", p[0][0]) : nullptr;
        if (p.size() < 4 || !k || !*k || g_watched.size() >= 100) continue;
        p.resize(8);
        Watched w;
        w.v.kind = (int)std::string("YTLRCP").find(p[0][0]);
        w.v.id = p[1], w.pos = atof(p[2].c_str()), w.dur = atof(p[3].c_str()), w.v.title = p[4].empty() ? p[1] : p[4], w.v.channel = p[5], w.v.thumb = p[6], w.v.login = p[7];
        if (goodId(w.v) && w.v.kind != 5) g_watched.push_back(w);
    }
}
static const Watched* watched(const Vid& v) { for (auto& w : g_watched) if (w.v.kind == v.kind && w.v.id == v.id) return &w; return nullptr; }
// Une vraie vidéo laissée au milieu se reprend ; un clip de trois minutes repart du début.
static double resumeAt(const Vid& v) {
    const Watched* w = watched(v);
    return w && v.kind != 1 && w->dur >= 480 && w->pos > 30 && w->pos < w->dur - 30 && w->pos < w->dur * 0.96 ? w->pos : 0;
}
static std::vector<std::string> g_seenChans;  // les chaînes Twitch ouvertes dernièrement
static void saveChans() {
    std::string s;
    for (auto& c : g_seenChans) s += c + "\r\n";
    writeAll(g_paths.dir + L"\\chaines.txt", s);
}
static void saveHistory() {
    std::string s;
    for (auto& h : g_history) s += h + "\r\n";
    writeAll(g_paths.dir + L"\\recherches.txt", s);
}
static void saveTvs() {
    std::string s;
    char b[200];
    for (const Tv& t : g_tvs) snprintf(b, sizeof(b), "%.3f %.3f %.3f %.4f %.4f %.4f %.3f %.3f\r\n", t.c.x, t.c.y, t.c.z, t.n.x, t.n.y, t.n.z, t.w, t.h), s += b;
    writeAll(g_paths.dir + L"\\teles.txt", s);
}
static void loadTvs() {
    for (const std::string& l : split(readAll(g_paths.dir + L"\\teles.txt"), "\n")) {
        Tv t;
        if (sscanf(l.c_str(), "%f %f %f %f %f %f %f %f", &t.c.x, &t.c.y, &t.c.z, &t.n.x, &t.n.y, &t.n.z, &t.w, &t.h) == 8 && t.w > 0.1f && t.w < 20) t.n = norm(t.n), g_tvs.push_back(t);
    }
}


// ---- Listes de vidéos, chargées dans des fils à part et gardées quelques minutes
struct Feed { bool hold = false; std::mutex mx; std::vector<Vid> v, next; ULONGLONG nextAt = 0; std::string err; std::atomic<bool> busy{false}; std::atomic<ULONGLONG> at{0}; };
static std::map<std::string, std::shared_ptr<Feed>> g_feeds;  // fil des scripts
constexpr const char* kVideos = "EgIQAQ%3D%3D";       // vidéos seulement
constexpr const char* kWeek = "CAMSBAgDEAE%3D";       // les plus vues de la semaine
struct Chip { const char *name, *query; };
static bool g_latin = false;        // le clavier russe montre les lettres latines
static const Chip kChips[kLangCount][8] = {
    {{"Musique", "clip officiel rap fr"}, {"Gaming", "gaming fr"}, {"Humour", "humour français"}, {"Foot", "résumé match foot"}, {"Cinéma", "bande annonce vf"}, {"Actu", "actualité france"}, {"Auto", "essai voiture fr"}, {"Podcast", "podcast français"}},
    {{"Music", "official music video"}, {"Gaming", "gaming"}, {"Comedy", "stand up comedy"}, {"Sports", "sports highlights"}, {"Movies", "official movie trailer"}, {"News", "world news"}, {"Cars", "car review"}, {"Podcast", "podcast full episode"}},
    {{"Música", "videoclip oficial"}, {"Gaming", "gaming español"}, {"Humor", "humor monólogos"}, {"Fútbol", "resumen partido fútbol"}, {"Cine", "tráiler oficial español"}, {"Noticias", "noticias de hoy"}, {"Coches", "prueba coche español"}, {"Podcast", "podcast español"}},
    {{"Musik", "offizielles musikvideo deutschrap"}, {"Gaming", "gaming deutsch"}, {"Comedy", "comedy deutsch"}, {"Fußball", "fußball highlights bundesliga"}, {"Kino", "trailer deutsch"}, {"News", "nachrichten heute"}, {"Autos", "auto test deutsch"}, {"Podcast", "podcast deutsch"}},
    {{"Música", "clipe oficial"}, {"Gaming", "gameplay português"}, {"Humor", "humor stand up brasil"}, {"Futebol", "melhores momentos futebol"}, {"Cinema", "trailer dublado"}, {"Notícias", "notícias de hoje"}, {"Carros", "avaliação carro"}, {"Podcast", "podcast brasil"}},
    {{"Musica", "video ufficiale musica italiana"}, {"Gaming", "gaming ita"}, {"Comicità", "comici italiani"}, {"Calcio", "highlights serie a"}, {"Cinema", "trailer italiano"}, {"Notizie", "notizie di oggi"}, {"Auto", "prova auto"}, {"Podcast", "podcast italiano"}},
    {{"Muzyka", "oficjalny teledysk"}, {"Gaming", "gameplay pl"}, {"Humor", "kabaret stand up"}, {"Piłka", "skrót meczu"}, {"Filmy", "zwiastun pl"}, {"Newsy", "wiadomości dzisiaj"}, {"Auta", "test samochodu"}, {"Podcast", "podcast po polsku"}},
    {{"Музыка", "официальный клип"}, {"Игры", "прохождение игры"}, {"Юмор", "стендап"}, {"Футбол", "обзор матча"}, {"Кино", "трейлер на русском"}, {"Новости", "новости сегодня"}, {"Авто", "тест драйв"}, {"Подкаст", "подкаст"}},
    {{"Müzik", "resmi müzik videosu"}, {"Oyun", "oyun videoları türkçe"}, {"Komedi", "stand up türkçe"}, {"Futbol", "maç özeti"}, {"Sinema", "fragman türkçe"}, {"Haberler", "son dakika haberler"}, {"Araba", "araba inceleme"}, {"Podcast", "podcast türkçe"}},
    {{"音乐", "官方 MV"}, {"游戏", "游戏 实况"}, {"搞笑", "脱口秀 搞笑"}, {"体育", "体育 精彩集锦"}, {"电影", "电影 预告片"}, {"新闻", "今日新闻 中文"}, {"汽车", "汽车 试驾"}, {"播客", "中文播客"}},
    {{"音楽", "公式 ミュージックビデオ"}, {"ゲーム", "ゲーム実況"}, {"お笑い", "お笑い コント"}, {"スポーツ", "スポーツ ハイライト"}, {"映画", "映画 予告編"}, {"ニュース", "最新ニュース"}, {"車", "車 試乗"}, {"ポッドキャスト", "ポッドキャスト 日本語"}},
    {{"음악", "공식 뮤직비디오"}, {"게임", "게임 플레이"}, {"코미디", "코미디 개그"}, {"스포츠", "축구 하이라이트"}, {"영화", "영화 예고편"}, {"뉴스", "오늘 뉴스"}, {"자동차", "자동차 시승기"}, {"팟캐스트", "팟캐스트"}}};
static std::shared_ptr<Feed> feed(const std::string& key, ULONGLONG ttl, std::function<bool(std::vector<Vid>&, std::string&)> load) {
    auto& f = g_feeds[key];
    if (!f) f = std::make_shared<Feed>();
    if (!f->busy && (!f->at || GetTickCount64() - f->at > ttl)) {
        f->busy = true;
        auto k = f;
        std::thread([k, load] {
            std::vector<Vid> v;
            std::string e;
            load(v, e);
            {
                std::lock_guard<std::mutex> l(k->mx);
                if (k->v.empty() || (!k->hold && !v.empty())) k->v = v, k->err = e;
                else if (!v.empty()) k->next = v, k->nextAt = GetTickCount64(), k->err = e;  // l'ancienne reste à l'écran le temps que les images de la nouvelle arrivent : voir fresher()
            }
            k->at = GetTickCount64() - (v.empty() ? 1 : 0), k->busy = false;
        }).detach();
    }
    return f;
}

// ---- Dessin. Tout est compté en pixels du téléphone : 512 x 1024.
static float g_ox = 0, g_oy = 0, g_ow = 1, g_oh = 1;
static float PX(float x) { return g_ox + x / 512 * g_ow; }
static float PY(float y) { return g_oy + y / 1024 * g_oh; }
static float PW(float w) { return w / 512 * g_ow; }
static float PH(float h) { return h / 1024 * g_oh; }
constexpr uint32_t kBg = 0x0E1015FF, kBar = 0x15181FFF, kCard = 0x1D212AFF, kLine = 0x2A303BFF, kAccent = 0xF43F6BFF, kAccent2 = 0x8B2FD6FF, kWhite = 0xFFFFFFFF, kText = 0xF2F4F8FF,
                   kGrey = 0x9AA3B2FF, kDim = 0x6B7484FF, kRed = 0xE5253BFF;
static bool g_mute = false;        // un premier passage qui ne dessine rien : il sert à savoir ce qu'il y a sur la page
static bool g_big = false;         // on dessine pour une télé : 1280 x 720, peint par canvas.cpp
static std::vector<Cmd> g_cmd;
static float g_tx = 0, g_ty = 0, g_ts = 1;  // le lecteur, rétréci dans le téléphone couché
static void put(Cmd::K k, float x, float y, float w, float h, uint32_t c, uint32_t c2 = 0, bool across = false, float r = 0, float line = 0) {
    if (g_mute) return;
    Cmd d{k};
    d.x = g_tx + x * g_ts, d.y = g_ty + y * g_ts, d.w = w * g_ts, d.h = h * g_ts, d.c = c, d.c2 = c2, d.across = across, d.r = r * g_ts, d.line = line * g_ts;
    g_cmd.push_back(std::move(d));
}
static void rbox(float x, float y, float w, float h, uint32_t c, float r = 0) {
    if (g_mute) return;
    if (g_big) return put(Cmd::Box, x, y, w, h, c, 0, false, r);
    if (r > 0) drawGradient(PX(x), PY(y), PW(w), PH(h), c, c, 0, PH(r), 0);
    else drawRect(PX(x), PY(y), PW(w), PH(h), c);
}
static void fade(float x, float y, float w, float h, uint32_t a, uint32_t b, bool across, float r = 0) {
    if (g_mute) return;
    if (g_big) return put(Cmd::Fade, x, y, w, h, a, b, across, r);
    drawGradient(PX(x), PY(y), PW(w), PH(h), a, b, across, PH(r), 0);
}
static void ring(float x, float y, float w, float h, uint32_t c, float r, float line) {
    if (g_mute) return;
    if (g_big) return put(Cmd::Ring, x, y, w, h, c, 0, false, r, line);
    drawGradient(PX(x), PY(y), PW(w), PH(h), c, c, 0, PH(r), PH(line));
}
static void clipOn(float x, float y, float w, float h) { if (g_mute) return; if (g_big) put(Cmd::ClipOn, x, y, w, h, 0); else clipBegin(PX(x), PY(y), PW(w), PH(h)); }
static void clipOff() { if (g_mute) return; if (g_big) put(Cmd::ClipOff, 0, 0, 0, 0, 0); else clipEnd(); }
static void bits(std::shared_ptr<const Bits> b, float x, float y, float w, float h, float op = 1) {
    if (g_mute) return;
    put(Cmd::Image, x, y, w, h, 0);
    g_cmd.back().img = std::move(b), g_cmd.back().op = op;
}
static int fontOf(int weight) {
    static int reg = -1, bold = -1;
    if (reg < 0) reg = createFont("Segoe UI", 400, FALSE), bold = createFont("Segoe UI", 700, FALSE);
    return weight == 0 ? std::max(reg, 0) : weight == 2 ? std::max(bold, 0) : 0;
}
static void txt(const std::string& s, float x, float y, float size, uint32_t c, int al = 0, int weight = 1) {
    if (s.empty() || g_mute) return;
    if (!g_big) return drawTextFont(s.c_str(), PX(x), PY(y), PH(size), c, al, fontOf(weight));
    put(Cmd::Text, x, y, 0, size, c);
    g_cmd.back().s = s, g_cmd.back().al = al, g_cmd.back().weight = weight;
}
static void txtMid(const std::string& s, float x, float cy, float size, uint32_t c, int al = 0, int weight = 1) { txt(s, x, cy - size * 0.735f, size, c, al, weight); }
static float measure(const std::string& s, float size, int weight) {  // largeur en pixels du téléphone
    static HDC dc = CreateCompatibleDC(nullptr);
    static HFONT f[3] = {};
    static std::unordered_map<std::string, float> known;
    if (s.empty()) return 0;
    if (g_big) return canvasWidth(s, size, weight);
    const std::string key = char('0' + weight) + s;
    auto it = known.find(key);
    if (it == known.end()) {
        if (known.size() > 3000) known.clear();
        if (!f[weight]) f[weight] = CreateFontW(-100, 0, 0, 0, weight == 0 ? 400 : weight == 1 ? 600 : 700, 0, 0, 0, DEFAULT_CHARSET, 0, 0, 0, 0, weight == 1 ? L"Segoe UI Semibold" : L"Segoe UI");
        SelectObject(dc, f[weight]);
        const std::wstring w = wide(s);
        SIZE z{};
        GetTextExtentPoint32W(dc, w.c_str(), (int)w.size(), &z);
        it = known.emplace(key, z.cx / 98.f).first;
    }
    return it->second * size;
}
static std::vector<size_t> letters(const std::string& s) {
    std::vector<size_t> v;
    for (size_t i = 0; i < s.size(); i++) if (((unsigned char)s[i] & 0xC0) != 0x80) v.push_back(i);
    v.push_back(s.size());
    return v;
}
static std::string fit(const std::string& s, float size, int weight, float max) {
    if (measure(s, size, weight) <= max) return s;
    const auto at = letters(s);
    size_t lo = 0, hi = at.size() - 1;
    while (lo < hi) {
        const size_t m = (lo + hi + 1) / 2;
        if (measure(s.substr(0, at[m]) + "…", size, weight) <= max) lo = m;
        else hi = m - 1;
    }
    return trim(s.substr(0, at[lo])) + "…";
}
static void txtFit(const std::string& s, float x, float cy, float size, uint32_t c, int al, int weight, float max) {
    const float w = measure(s, size, weight), z = w > max ? std::max(size * 0.72f, size * max / w) : size;
    txtMid(fit(s, z, weight, max), x, cy, z, c, al, weight);
}
static const std::vector<std::string>& wrap(const std::string& s, float size, int weight, float max, int lines) {
    static std::unordered_map<std::string, std::vector<std::string>> known;
    char k[64];
    snprintf(k, sizeof(k), "%.1f/%d/%.0f/%d/", size, weight, max, lines);
    auto it = known.find(k + s);
    if (it != known.end()) return it->second;
    if (known.size() > 600) known.clear();
    std::vector<std::string> v;
    std::string line;
    const auto words = split(s, " ");
    for (size_t i = 0; i < words.size(); i++) {
        if (words[i].empty()) continue;
        const std::string t = line.empty() ? words[i] : line + " " + words[i];
        if (line.empty() || measure(t, size, weight) <= max) { line = t; continue; }
        if ((int)v.size() + 1 == lines) {  // le reste tient sur la dernière ligne, coupé
            for (; i < words.size(); i++) line += " " + words[i];
            break;
        }
        v.push_back(fit(line, size, weight, max)), line = words[i];
    }
    if (!line.empty()) v.push_back(fit(line, size, weight, max));
    return known.emplace(k + s, v).first->second;
}
static uint32_t premul(uint32_t rgb, uint32_t a) { return a << 24 | ((rgb >> 24 & 255) * a / 255) << 16 | ((rgb >> 16 & 255) * a / 255) << 8 | (rgb >> 8 & 255) * a / 255; }
static std::vector<uint32_t> iconPx(int ic, uint32_t c) {
    std::vector<uint32_t> px(kIconSize * kIconSize);
    if (ic == IcCount) for (size_t i = 0; i < px.size(); i++) px[i] = premul(c, kIcons[IcPhone][(kIconSize - 1 - i % kIconSize) * kIconSize + i / kIconSize]);  // le téléphone couché
    else for (size_t i = 0; i < px.size(); i++) px[i] = premul(c, kIcons[ic][i]);
    return px;
}
static std::vector<uint32_t> logoPx() {
    std::vector<uint32_t> px(128 * 128);
    for (size_t i = 0; i < px.size(); i++) px[i] = premul(uint32_t(kAppIcon[i * 4]) << 24 | uint32_t(kAppIcon[i * 4 + 1]) << 16 | uint32_t(kAppIcon[i * 4 + 2]) << 8, kAppIcon[i * 4 + 3]);
    return px;
}
static void icon(int ic, float x, float y, float size, uint32_t c) {  // blanc, gris ou couleur : une texture par couple
    if (g_mute) return;
    if (g_big) {
        static std::map<uint64_t, std::shared_ptr<const Bits>> made;
        auto& b = made[uint64_t(ic) << 32 | c];
        if (!b) b = std::make_shared<Bits>(Bits{kIconSize, kIconSize, iconPx(ic, c)});
        return bits(b, x, y, size, size);
    }
    static std::map<uint64_t, int> made;
    int& t = made.emplace(uint64_t(ic) << 32 | c, -1).first->second;
    if (t < 0) t = createTextureFromPixels(iconPx(ic, c).data(), kIconSize, kIconSize);
    if (t >= 0) drawImage(t, PX(x), PY(y), PW(size), PH(size), 1);
}
static void logo(float x, float y, float size) {
    if (g_mute) return;
    if (g_big) {
        static const auto b = std::make_shared<const Bits>(Bits{128, 128, logoPx()});
        return bits(b, x, y, size, size);
    }
    static int t = -1;
    if (t < 0) t = createTextureFromPixels(logoPx().data(), 128, 128);
    if (t >= 0) drawImage(t, PX(x), PY(y), PW(size), PH(size), 1);
}
static bool pic(const std::string& url, float x, float y, int w, int h, int r, uint32_t back = kCard, float opacity = 1) {
    if (g_mute) return true;
    if (g_big) {
        auto b = url.empty() ? nullptr : netBits(url, w, h, r);
        if (b) bits(b, x, y, (float)w, (float)h, opacity);
        else rbox(x, y, (float)w, (float)h, back, (float)r);
        return b != nullptr;
    }
    const int t = url.empty() ? -1 : netImage(url, w, h, r);
    if (t < 0) rbox(x, y, (float)w, (float)h, back, (float)r);
    else drawImage(t, PX(x), PY(y), PW((float)w), PH((float)h), opacity);
    return t >= 0;
}
static void avatar(const Vid& v, float x, float y, int size) {
    if (pic(v.avatar, x, y, size, size, size / 2, kLine)) return;
    std::string l = v.channel.empty() ? "?" : v.channel.substr(0, letters(v.channel)[1]);
    txtMid(l, x + size / 2.f, y + size / 2.f, size * 0.5f, kGrey, 1, 2);
}
static void spinner(float cx, float cy, float r, uint32_t rgb = 0xFFFFFF00) {
    const int now = (int)(GetTickCount64() / 80 % 10);
    for (int i = 0; i < 10; i++) {
        const float a = i * 0.6283185f;
        const uint32_t al = 30 + 225 * ((i - now + 20) % 10) / 10;
        rbox(cx + cosf(a) * r - r * 0.13f, cy + sinf(a) * r - r * 0.13f, r * 0.26f, r * 0.26f, (rgb & 0xFFFFFF00) | al, r * 0.13f);
    }
}
static void badge(const std::string& s, float right, float bottom, uint32_t c) {  // calé à droite et en bas
    const float w = measure(s, 15, 1) + 14;
    rbox(right - w, bottom - 23, w, 23, c, 6);
    txtMid(s, right - w / 2, bottom - 11.5f, 15, kWhite, 1);
}
static std::string clockText(double t) {
    int s = (int)std::max(0.0, t);
    char b[32];
    if (s >= 3600) snprintf(b, sizeof(b), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, sizeof(b), "%d:%02d", s / 60, s % 60);
    return b;
}

// ---- Ce qu'on peut sélectionner. Refait à chaque dessin ; les flèches vont au plus proche.
struct Wd { uint32_t id; float x, y, w, h; bool scroll; std::function<void()> go; std::function<bool(int)> side; };
static std::vector<Wd> g_wd;
static uint32_t g_fid = 0, g_wantId = 0;
static ULONGLONG g_fidAt = 0;
static float g_scroll = 0, g_scrollTo = 0, g_chipX = 0, g_chipTo = 0;
static float g_viewTop = 0, g_viewBottom = 1024;
static void focusOn(uint32_t id) { if (id != g_fid) g_fid = id, g_fidAt = GetTickCount64(); }
static bool wd(uint32_t id, float x, float y, float w, float h, bool scroll, std::function<void()> go, std::function<bool(int)> side = nullptr) {
    g_wd.push_back({id, x, y, w, h, scroll, std::move(go), std::move(side)});
    return id == g_fid;
}
static void reveal(const Wd& w) {
    if (!w.scroll || w.id == 5050) return;
    const float y = w.y + g_scroll;  // sa place dans la liste
    if (y - g_scrollTo < g_viewTop + 10) g_scrollTo = y - g_viewTop - 10;
    if (y + w.h - g_scrollTo > g_viewBottom - 14) g_scrollTo = y + w.h - g_viewBottom + 14;
    g_scrollTo = std::max(0.f, g_scrollTo);
}
static void moved(), sideTab(int);
static bool webStep(int dx, int dy);
static void move(int dx, int dy) {
    moved();
    const Wd* cur = nullptr;
    for (auto& w : g_wd) if (w.id == g_fid) cur = &w;
    if (!cur) { if (!g_wd.empty()) focusOn(g_wd[0].id); return; }
    if (dx && cur->side && cur->side(dx)) return;
    if (cur->id == 7000 && webStep(dx, dy)) return;  // dans une page web, la croix suit ses liens
    const Wd* best = nullptr;
    float score = 1e9f;
    for (auto& w : g_wd) {
        if (&w == cur) continue;
        const float cx = w.x + w.w / 2 - cur->x - cur->w / 2, cy = w.y + w.h / 2 - cur->y - cur->h / 2;
        const float main = dx ? cx * dx : cy * dy;
        if (main < 4) continue;
        const float gap = dx ? (dx > 0 ? w.x - cur->x - cur->w : cur->x - w.x - w.w) : (dy > 0 ? w.y - cur->y - cur->h : cur->y - w.y - w.h);
        if (gap < -4) continue;
        const float off = dx ? std::max({0.f, w.y - cur->y - cur->h, cur->y - w.y - w.h}) : std::max({0.f, w.x - cur->x - cur->w, cur->x - w.x - w.w});
        if (dx && off > 0) continue;
        // une liste qui défile passe avant ce qui est fixe dessous
        float s = std::max(gap, 0.f) + off * 2 + fabsf(dx ? cy : cx) * 0.15f;
        if (dy > 0 && cur->scroll && !w.scroll) s += 5000;
        if (dy < 0 && !cur->scroll && w.scroll && w.y + w.h > g_viewBottom) s += 5000;
        if (s < score) score = s, best = &w;
    }
    if (best) { const Wd w = *best; focusOn(w.id), reveal(w); }
    else if (dx && cur->scroll && !g_big) sideTab(dx);  // au bord d'une liste : l'onglet d'à côté
}

enum Tab { TabYt, TabTw, TabFav, TabWeb, TabSet };
constexpr int kTabs = 5;
enum Page { Tabs, Type, Play, Chan, Plist };
enum Out { OnPhone, OnTv, InCorner, OnGame, Land, Full, Radio };  // OnGame : ViceTV est une chaîne de la télé du jeu
static Tab g_tab = TabYt;
static Page g_page = Tabs;
static bool g_on = false;          // l'appli a les touches
static int g_owner = 0, g_chip = 0;
static bool g_typeTw = false;      // le clavier demande une chaîne Twitch
static int g_typeWeb = 0;          // le clavier écrit pour le navigateur : 1 l'adresse, 2 un champ de la page
static int g_layer = 0;            // ses lettres : minuscules, majuscules, signes, et russes
static bool g_typeSecret = false, g_typeSend = false;
static std::vector<std::string> g_sites;  // les derniers sites ouverts
static bool webEditing();
static std::string g_text, g_query;
static Vid g_cur;
static Out g_outTo = OnPhone;
static int g_tv = -1;              // la télé choisie
static bool g_focus = false;       // caméra devant la télé
static int g_cam = 0;
static bool g_place = false;       // on vise une télé
static Tv g_aim;
static bool g_aimOk = false, g_aimAuto = false;
static float g_aimScale = 1, g_aimDx = 0, g_aimDy = 0;
static std::atomic<bool> g_autoPaused{false};
static std::string g_note;
static ULONGLONG g_noteEnd = 0, g_openedAt = 0, g_pausedSince = 0;
static int g_vtex = -1;            // la vidéo sur le téléphone
static uint64_t g_vserial = 0;
static bool g_phoneUp = false;
static std::atomic<bool> g_ready{false};  // ce qui s'installe à côté du jeu est en place
struct Suggest { std::mutex mx; std::vector<std::string> v; std::string of; std::atomic<int> gen{0}; };
static Suggest* g_sug;
static bool g_dirty = true, g_favKey = false;
static std::vector<Vid> g_favShown;
static std::vector<Vid> g_queue;   // la liste d'où vient la vidéo, pour « à suivre »
struct Crumb { Page page; uint32_t fid; float scroll; std::string login; Vid plist; };
static std::vector<Crumb> g_trail;  // par où on est passé
static Vid g_plist;                 // la playlist ouverte
static std::string g_plistAt;      // la vidéo à y montrer d'abord
static int g_favChip = 0, g_ytKind = 0;
static double g_resumed = 0;       // la lecture a repris là, et non au début
static ULONGLONG g_nextAt = 0;     // la suivante part à ce moment
static std::string g_login;        // la chaîne Twitch ouverte
static int g_chanTab = -1, g_twChip = 0;
static bool g_tvOn = false;        // ViceTV est à l'antenne sur une télé du jeu
static Tv g_live;                  // l'écran de cette télé
static bool g_liveOk = false, g_fix = false;
static uint64_t g_liveModel = 0;
static Ecran g_ecran = Ecran::Non; // l'image est-elle dans l'écran même de la télé ?
static bool g_ecranAgain = false;
static GameTv g_gtv;               // cette télé, telle que le jeu la connaît
struct Adj { float s = 1, sy = 1, dx = 0, dy = 0; };
static std::map<uint64_t, Adj> g_adj;  // un réglage par modèle de télé
static bool g_remote = false;      // ViceTV passe à la télé, et le téléphone la commande
static bool g_tvFull = false;      // la télé du jeu, agrandie à tout l'écran
static ULONGLONG g_wideAt = 0;     // le téléphone se couche depuis
static ULONGLONG g_ctlAt = 0;      // les boutons du lecteur sont affichés depuis
static bool g_auto = true;         // la sélection a été mise toute seule

static void moved() { g_auto = false; }
static void note(const std::string& s, int ms = 3500) { g_note = s, g_noteEnd = GetTickCount64() + ms; }
static bool isFav(const Vid& v) { for (const Vid& i : g_fav) if (i.kind == v.kind && i.id == v.id) return true; return false; }
static void toggleFav(Vid v) {
    if (isFav(v)) g_fav.erase(std::remove_if(g_fav.begin(), g_fav.end(), [&](const Vid& i) { return i.kind == v.kind && i.id == v.id; }), g_fav.end()), note(T("Retiré des favoris"));
    else {
        if (v.kind == 1) v.title = v.channel.empty() ? v.id : v.channel;
        for (std::string* s : {&v.title, &v.channel}) for (char& c : *s) if (c == '|') c = '/';
        g_fav.push_back(v), note(T("Ajouté aux favoris"));
    }
    saveFav();
}

// ---- Actions
static V3 v3(Vector3 v) { return {v.x, v.y, v.z}; }
static Vector3 gv(V3 v) { Vector3 o; o.x = v.x, o.y = v.y, o.z = v.z; return o; }
static Cam gameCam() {  // ce jeu donne ses angles en radians (le champ de vision, lui, en degrés)
    return camFrom(v3(CAM::GET_FINAL_RENDERED_CAM_COORD()), v3(CAM::GET_FINAL_RENDERED_CAM_ROT(2)) * (180 / 3.14159265f), CAM::GET_FINAL_RENDERED_CAM_FOV());
}
static V3 playerPos() { return v3(ENTITY::GET_ENTITY_COORDS(PLAYER::PLAYER_PED_ID(), FALSE)); }
static std::vector<HMODULE> others() {  // les autres mods .asi rangés à côté de nous
    std::vector<HMODULE> v;
    const std::wstring dir = g_paths.dir.substr(0, g_paths.dir.find_last_of(L'\\') + 1);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"*.asi").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return v;
    do {
        HMODULE m = GetModuleHandleW((dir + fd.cFileName).c_str());
        if (m && m != g_mod) v.push_back(m);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return v;
}
static void own(bool on) {
    if (on && !g_owner) g_owner = inputOwnerPush(g_mod, "ViceTV", VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    if (!on && g_owner) inputOwnerPop(g_owner), g_owner = 0;
}
// Pendant qu'on écrit, les autres mods n'entendent pas les lettres : sinon « h » ouvrirait aussi Homestead. Le reste du
// temps leurs touches marchent toujours.
static void hush() {
    static std::vector<int> below;
    const bool want = g_owner && g_on && (g_page == Type || webEditing());
    if (want && below.empty()) {
        inputOwnerPop(g_owner);
        for (HMODULE m : others()) if (int o = inputOwnerPush(m, "un autre mod, en attente", 0)) below.push_back(o);
        g_owner = inputOwnerPush(g_mod, "ViceTV", VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    } else if (!want && !below.empty()) {
        for (int o : below) inputOwnerPop(o);
        below.clear();
    }
}
static void go(Page p, uint32_t focus = 0) {
    if (p != g_page || p == Chan || p == Plist) g_trail.push_back({g_page, g_fid, g_scrollTo, g_login, g_plist});
    if (g_trail.size() > 12) g_trail.erase(g_trail.begin());
    g_page = p, g_fid = 0, g_wantId = focus, g_auto = true, g_scroll = g_scrollTo = 0, g_ctlAt = GetTickCount64();
}
static bool goBack() {
    if (g_trail.empty()) return false;
    const Crumb c = g_trail.back();
    g_trail.pop_back();
    g_page = c.page, g_wantId = c.fid, g_fid = 0, g_login = c.login, g_plist = c.plist, g_scroll = g_scrollTo = c.scroll, g_auto = true;
    return true;
}
static void tabTo(Tab t) { g_tab = t, g_page = Tabs, g_trail.clear(), g_scroll = g_scrollTo = 0, g_fid = 0, g_wantId = 0, g_auto = true; }
static void seenChan(const std::string& login) {  // elle existe : on s'en souvient
    if (!g_seenChans.empty() && g_seenChans[0] == login) return;
    g_seenChans.erase(std::remove(g_seenChans.begin(), g_seenChans.end(), login), g_seenChans.end());
    g_seenChans.insert(g_seenChans.begin(), login);
    if (g_seenChans.size() > 12) g_seenChans.resize(12);
    saveChans();
}
static void openChan(std::string login) {
    for (char& c : login) c = (char)tolower((unsigned char)c);
    if (!goodChannel(login)) return note(T("Nom de chaîne invalide"));
    go(Chan);
    g_login = login, g_chanTab = -1;
}
static void openList(const Vid& v, const std::string& at = "") { go(Plist), g_plist = v, g_plistAt = at; }
static void sideTab(int d) { if (g_page == Tabs) tabTo((Tab)((g_tab + d + kTabs) % kTabs)); }
static void openApp(bool on) {
    if (on && !g_on) g_openedAt = GetTickCount64();
    g_on = on;
    own(on || g_place || g_focus);
}
static void stopAll();
static void leaveTv(bool keep = false);
// Fermer l'appli arrête ce qui passait sur le téléphone : plus de son sans image. Sur la télé ou dans le coin, ça continue.
static bool wide() { return (g_outTo == Land || g_outTo == Full) && g_player->state() != PS::Idle; }
static void closeApp() {
    if (g_remote) {  // le téléphone est rangé : la télé continue, sinon elle n'a plus rien à montrer
        g_remote = false, openApp(false);
        if (g_player->state() == PS::Idle) leaveTv();
        else if (g_page != Play) go(Play, 5000);
        return;
    }
    openApp(false);
    if (g_outTo == Full) g_outTo = OnPhone;
    if (g_outTo == OnPhone && g_player->state() != PS::Idle) stopAll(), tabTo(g_tab);
}
static void unfocus() {
    if (!g_focus) return;
    g_focus = false;
    CAM::RENDER_SCRIPT_CAMS(FALSE, FALSE, 0, TRUE, FALSE, 0);
    if (g_cam) CAM::DESTROY_CAM(g_cam, FALSE), g_cam = 0;
    own(g_on || g_place);
}
static void focusTv() {
    if (g_tv < 0 || g_focus) return;
    const Tv& t = g_tvs[g_tv];
    const float fov = 40, d = std::max(0.7f, (t.h / 2) / tanf(fov / 2 * 3.14159265f / 180) / 0.86f);
    const V3 rot{asinf(std::clamp(-t.n.z, -1.f, 1.f)), 0, atan2f(t.n.x, -t.n.y)};  // en radians aussi
    g_cam = CAM::CREATE_CAMERA_WITH_PARAMS(joaat("DEFAULT_SCRIPTED_CAMERA"), gv(t.c + t.n * d), gv(rot), fov, TRUE, 2);
    if (!g_cam) return note(T("La caméra n'a pas pu être créée"));
    CAM::RENDER_SCRIPT_CAMS(TRUE, FALSE, 0, TRUE, FALSE, 0);
    g_focus = true, g_on = false;
    own(true);
}
static void startPlace() {
    unfocus();
    g_place = true, g_on = false, g_aimScale = 1, g_aimDx = g_aimDy = 0;
    own(true);
}
static void remote() {  // l'appli ouverte sur le téléphone pendant que ViceTV est à la télé
    g_remote = true, g_tvFull = false;
    openApp(true);
    if (g_player->state() != PS::Idle && g_page != Play) go(Play, 5000);
    else if (g_player->state() == PS::Idle && g_page == Play) tabTo(g_tab);
    g_dirty = true;
}
static bool tvNearby(GameTv& tv);
static void enterTv(const GameTv& tv);
static void toTv() {  // la vidéo passe du téléphone à la télé la plus proche, sans recommencer
    GameTv tv;
    if (!tvNearby(tv)) return note(T("Approche-toi d'une télé"));
    enterTv(tv);
    if (g_tvOn && g_phoneUp) remote();
}
static void setOut(Out o) {
    if (o == g_outTo && o != OnTv) return;
    unfocus();
    g_outTo = o;
    if (o == Land || o == Full) {
        g_wideAt = g_ctlAt = GetTickCount64(), g_fid = 0, g_wantId = 5000, g_auto = true;
        static bool told = false;
        if (o == Full && g_set.quality < 720 && !told) told = true, note(T("Plus net en 720p ou 1080p : Réglages, Qualité"), 5000);
    }
    if (o == OnPhone) g_fid = 0, g_wantId = 5000;
    static bool hinted = false;
    if (o == Radio) g_vserial = 0, viewFrame(nullptr), note(T("Range le téléphone, le son continue"), 5000);
    if ((o == InCorner || o == Land || o == Radio) && !hinted) hinted = true, showNotification((g_set.keyName + T(" deux fois : pause. ") + g_set.keyName + (g_set.pad ? T(" gardée : quitter. À la manette, LB + RB") : T(" gardée : quitter"))).c_str());
    if (o != OnTv) return;
    const V3 p = playerPos();  // la télé déjà réglée la plus proche, sinon on la vise
    g_tv = -1;
    float best = 15;
    for (int i = 0; i < (int)g_tvs.size(); i++) if (float d = len(g_tvs[i].c - p); d < best) best = d, g_tv = i;
    if (g_tv < 0) startPlace();
}
static void keepPlace(bool save) {  // où en est la vidéo en cours
    const PS st = g_player->state();
    const bool over = st == PS::Ended;
    if ((st != PS::Playing && !over) || !goodId(g_cur) || g_cur.id.empty()) return;
    Watched w;
    if (const Watched* o = watched(g_cur)) w = *o;
    const std::string t = g_player->title(), ch = g_player->channel();
    w.v = g_cur, w.v.live = false, w.v.meta.clear();
    if (g_cur.kind == 1) w.v.title = g_cur.channel.empty() ? g_cur.id : g_cur.channel;
    else if (!t.empty()) w.v.title = t;
    if (w.v.channel.empty()) w.v.channel = ch;
    if (!g_player->live()) w.pos = over ? -1 : g_player->position(), w.dur = g_player->duration();
    if (g_watched.empty() || g_watched[0].v.id != w.v.id || g_watched[0].v.kind != w.v.kind) {
        g_watched.erase(std::remove_if(g_watched.begin(), g_watched.end(), [&](const Watched& x) { return x.v.kind == w.v.kind && x.v.id == w.v.id; }), g_watched.end());
        g_watched.insert(g_watched.begin(), w), save = true;
        if (g_watched.size() > 100) g_watched.resize(100);
    } else g_watched[0] = w;
    if (save) saveWatched();
}
static void playItem(const Vid& i, bool stay = false) {  // STAY : on regardait autre chose dans l'appli, on y reste
    if (i.kind == 5) return openList(i);
    keepPlace(true);
    g_cur = i, g_vserial = 0, g_autoPaused = false, g_nextAt = 0;
    viewFrame(nullptr);
    g_resumed = resumeAt(i);
    g_player->play(i, g_set.quality, g_resumed);
    if (g_resumed > 0) note(T("Reprise à ") + clockText(g_resumed) + T(". À gauche : du début"), 6000);
    if (!stay) go(Play, 5000);
}
// Qualité changée pendant une vidéo : la nouvelle adresse se prépare pendant que l'ancienne continue, puis on passe dessus au même endroit.
static void qualityTick(PS st, ULONGLONG now) {
    if (g_outTo == Radio) return;  // rien à voir : le choix servira au retour de l'image
    static int want = 0;
    static bool over = false;
    static ULONGLONG at = 0;
    if (g_player->quality() == g_set.quality || (st != PS::Playing && want != g_set.quality)) { want = 0; return; }
    if (want != g_set.quality) want = g_set.quality, at = now, over = false;  // on laisse finir de choisir
    if (over || st != PS::Playing || g_player->paused() || now - at < 1000) return;
    if (!resolveReady(g_cur, want)) {
        if (now - at > 25000) over = true, tvLog("qualité : pas d'adresse en %dp, la vidéo reste comme elle est", want);
        else resolveAhead(g_cur, want);
        return;
    }
    tvLog("qualité : %dp -> %dp pendant la vidéo", g_player->quality(), want);
    const double pos = g_player->live() ? 0 : g_player->position();
    g_player->play(g_cur, want, pos);
    note(T("Qualité") + std::string(" : ") + std::to_string(want) + "p");
}
static bool canRestart() { return g_resumed > 0 && g_player->position() < g_resumed + 25; }
static void stepBack() {  // dix secondes, ou le tout début juste après une reprise
    if (canRestart()) g_noteEnd = 0;
    g_player->seek(canRestart() ? 0 : g_player->position() - 10), g_resumed = 0;
}
static void stopAll() {
    keepPlace(true);
    g_nextAt = 0, g_resumed = 0;
    g_player->stop();
    viewFrame(nullptr);
    g_vserial = 0;
    unfocus();
    g_outTo = g_tvOn ? OnGame : OnPhone, g_tvFull = false;
}
static std::string clipboard() {
    std::string s;
    if (OpenClipboard(nullptr)) {
        if (HANDLE h = GetClipboardData(CF_UNICODETEXT))
            if (auto p = (const wchar_t*)GlobalLock(h)) s = utf8(std::wstring(p, wcsnlen(p, 3000))), GlobalUnlock(h);
        CloseClipboard();
    }
    return trim(s);
}
static std::string listOf(const std::string& u) {  // la playlist d'un lien YouTube
    const size_t p = std::min(u.find("?list="), u.find("&list="));
    if (p == std::string::npos || u.find("youtu") == std::string::npos) return "";
    const std::string id = u.substr(p + 6, u.find_first_of("&#", p + 6) - p - 6);
    return goodPlaylist(id) ? id : "";
}
static Vid linkVid(const std::string& u) {  // un lien YouTube ou Twitch devient une vraie fiche
    Vid v;
    v.kind = 2, v.id = u, v.title = u;
    for (const char* k : {"watch?v=", "youtu.be/", "/shorts/", "/live/", "&v="}) {
        size_t p = u.find(k);
        if (p != std::string::npos && u.find("youtu") != std::string::npos && goodVideo(u.substr(p + strlen(k), 11))) {
            v.kind = 0, v.id = u.substr(p + strlen(k), 11), v.title = T("Vidéo YouTube"), v.thumb = "https://i.ytimg.com/vi/" + v.id + "/mqdefault.jpg";
            return v;
        }
    }
    size_t p = u.find("twitch.tv/");
    const size_t cl = u.find("clips.twitch.tv/"), cl2 = u.find("/clip/"), vo = u.find("twitch.tv/videos/");
    const size_t at = cl != std::string::npos ? cl + 16 : cl2 != std::string::npos ? cl2 + 6 : vo != std::string::npos ? vo + 17 : 0;
    if (at) {
        Vid x;
        x.kind = vo != std::string::npos ? 3 : 4, x.id = u.substr(at, u.find_first_of("/?#", at) - at), x.title = x.kind == 3 ? T("Rediffusion Twitch") : T("Clip Twitch");
        if (goodId(x)) return x;
    } else if (p != std::string::npos) {
        std::string c = u.substr(p + 10);
        c = c.substr(0, c.find_first_of("/?#"));
        for (char& x : c) x = (char)tolower((unsigned char)x);
        if (goodChannel(c) && c != "videos" && u.find("/videos/") == std::string::npos) v.kind = 1, v.id = c, v.title = v.channel = c;
    }
    return v;
}
static void playLink(const std::string& u) {
    const Vid v = linkVid(u);
    const std::string l = listOf(u);
    if (l.empty()) return g_queue.clear(), playItem(v);
    Vid p;
    p.kind = 5, p.id = l, p.title = T("Playlist YouTube");
    if (v.kind == 0) p.thumb = v.thumb;
    openList(p, v.kind == 0 ? v.id : "");
}
static void typing(bool twitch) {
    g_typeTw = twitch, g_typeWeb = 0, g_typeSecret = false, g_text = twitch ? "" : g_query;
    go(Type, 3000);
}
static void webSubmit(const std::string& s);
static size_t textMax() { return g_typeWeb ? 300 : 100; }
static void submit(std::string s) {
    if (g_typeWeb) return webSubmit(s);
    s = trim(s);
    if (s.empty()) return;
    if (goodLink(s)) return playLink(s);
    if (g_typeTw) {
        for (char& c : s) if (c == ' ') c = '_';
        if (!goodChannel(s)) return note(T("Nom de chaîne invalide"));
        goBack();
        return openChan(s);
    }
    g_query = s, g_ytKind = 0;
    g_history.erase(std::remove(g_history.begin(), g_history.end(), s), g_history.end());
    g_history.insert(g_history.begin(), s);
    if (g_history.size() > 8) g_history.resize(8);
    saveHistory();
    tabTo(TabYt);
    g_wantId = 2000;
}
static void eraseLetter() { while (!g_text.empty() && (g_text.back() & 0xC0) == 0x80) g_text.pop_back(); if (!g_text.empty()) g_text.pop_back(); }
static void suggestSoon() {  // les propositions de YouTube, un quart de seconde après la dernière lettre
    if (g_typeTw || g_typeWeb) return;
    const int gen = ++g_sug->gen;
    const std::string t = trim(g_text);
    std::thread([gen, t] {
        Sleep(220);
        if (gen != g_sug->gen) return;
        auto v = t.empty() ? std::vector<std::string>() : youtubeSuggest(t);
        if (gen != g_sug->gen) return;
        std::lock_guard<std::mutex> l(g_sug->mx);
        g_sug->v = v, g_sug->of = t;
    }).detach();
}
static bool webLeave();
static void back() {
    if (g_tvFull) { g_tvFull = false; return; }
    if (wide() && g_page == Play) return setOut(OnPhone);
    if (goBack()) return;
    if (g_page != Tabs) return tabTo(g_tab);
    if (webLeave()) return;
    if (g_tab == TabYt && !g_query.empty()) { g_query.clear(), g_scroll = g_scrollTo = 0, g_fid = 0; return; }
    if (g_tvOn && !g_remote) return leaveTv();
    closeApp();
}

// ---- Les écrans
static void header(const char* title) {
    logo(20, 30, 42);
    txtMid(title, 74, 51, 27, kText, 0, 2);
}
static void pill(uint32_t id, const std::string& s, uint32_t c, bool erase, std::function<void()> act) {
    const bool f = wd(id, 20, 86, 472, 50, false, act);
    rbox(20, 86, 472, 50, f ? 0x2B313DFF : kCard, 25);
    if (f) ring(20, 86, 472, 50, kAccent, 25, 2.5f);
    icon(IcSearch, 38, 99, 24, kGrey);
    txtMid(fit(s, 20, 1, erase ? 350 : 400), 74, 111, 20, c);
    if (erase) icon(IcClose, 452, 100, 22, kGrey);
}
static int qualityFor(const Vid& v) { return g_outTo == Radio && (v.kind == 1 || v.kind == 3) ? 0 : g_set.quality; }  // 0 : le son seul de Twitch
static void playFrom(const std::vector<Vid>& list, size_t i, bool stay = false) {  // la suite de la liste reste sous la main
    g_queue.assign(list.begin() + std::min(i + 1, list.size()), list.end());
    playItem(Vid(list[i]), stay);
}
static void openFrom(const std::vector<Vid>& list, size_t i) {  // une chaîne hors ligne ouvre sa page
    if (i >= list.size()) return;
    if (list[i].kind == 1 && !list[i].live) return openChan(list[i].id);
    if (list[i].kind == 5) return openList(list[i]);
    playFrom(list, i);
}
static void ahead(const std::vector<Vid>& v, uint32_t k) {  // celle qu'on regarde se prépare déjà : elle s'ouvrira sans attendre
    if (k < v.size() && GetTickCount64() - g_fidAt > 350 && v[k].kind != 5 && (v[k].kind != 1 || v[k].live)) resolveAhead(v[k], qualityFor(v[k]));
}
static void subsOnly(const Vid& v, float x, float y);
static void progress(const Vid& v, float x, float y, float w) {  // le trait rose : où on s'était arrêté
    const double at = resumeAt(v);
    if (at <= 0) return;
    rbox(x + 10, y, w - 20, 5, 0x000000A0, 2.5f);
    rbox(x + 10, y, std::max(5.f, float((w - 20) * at / watched(v)->dur)), 5, kAccent, 2.5f);
}
static float card(uint32_t id, const Vid& v, float y, std::function<void()> act) {  // rend sa hauteur
    const float h = 384;
    const bool f = wd(id, 20, y, 472, h - 22, true, std::move(act));
    if (y > g_viewBottom || y + h < g_viewTop) return h;
    pic(v.thumb, 20, y, 472, 266, 16);
    if (f) ring(15, y - 5, 482, 276, kAccent, 20, 3.5f);
    if (v.live) {
        const std::string l = v.kind ? "LIVE" : T("DIRECT");
        const float lw = std::max(78.f, measure(l, 15, 2) + 22);
        rbox(32, y + 12, lw, 26, kRed, 7);
        txtMid(l, 32 + lw / 2, y + 25, 15, kWhite, 1, 2);
    } else if (!v.len.empty()) badge(v.len, 482, y + 252, 0x000000C8);
    progress(v, 20, y + 257, 472);
    subsOnly(v, 32, y + 12);
    avatar(v, 20, y + 282, 44);
    const auto& l = wrap(v.title, 20, 1, 408, 2);
    float ty = y + 276;
    for (auto& s : l) txt(s, 78, ty, 20, f ? kWhite : kText), ty += 26;
    txt(fit(v.channel, 16.5f, 1, 408), 78, ty + 2, 16.5f, kGrey);
    txt(fit(v.meta, 16, 0, 408), 78, ty + 24, 16, kDim, 0, 0);
    return h;
}
static float small(uint32_t id, const Vid& v, float y, std::function<void()> act) {  // une ligne des favoris
    const float h = 104;
    const bool f = wd(id, 12, y, 488, h - 8, true, std::move(act));
    if (y > g_viewBottom || y + h < g_viewTop) return h;
    if (f) rbox(12, y, 488, h - 8, 0x262C37FF, 14), ring(12, y, 488, h - 8, kAccent, 14, 2.5f);
    float x = 24;
    if (v.kind == 1) {
        if (v.live) ring(x - 1, y + 13, 70, 70, kAccent, 35, 3);
        avatar(v, x + 4, y + 18, 60), x += 84;
    } else {
        pic(v.thumb, x, y + 8, 142, 80, 10, kLine);
        if (v.kind == 5) rbox(x + 47, y + 24, 48, 48, 0x000000A0, 24), icon(IcPlay, x + 57, y + 34, 28, kWhite);
        if (!v.len.empty()) badge(v.len, x + 138, y + 84, 0x000000C8);
        progress(v, x, y + 80, 142), x += 156;
    }
    const float w = 484 - x;
    if (v.kind == 1) {
        txtMid(fit(v.channel.empty() ? v.id : v.channel, 20, 1, w - 70), x, y + 28, 20, kText);
        if (v.live) badge("LIVE", 486, y + 40, kRed);
        txt(fit(v.live ? v.title : v.meta, 16, 0, w), x, y + 40, 16, kGrey, 0, 0);
        if (v.live) txt(fit(v.meta, 15, 0, w), x, y + 62, 15, kDim, 0, 0);
    } else {
        float ty = y + 10;
        for (auto& s : wrap(v.title, 18, 1, w, 2)) txt(s, x, ty, 18, kText), ty += 24;
        txt(fit(v.channel + (v.channel.empty() || v.meta.empty() ? "" : "  ·  ") + v.meta, 15, 0, w), x, ty + 2, 15, kGrey, 0, 0);
    }
    return h;
}
static void clipView(bool on) { if (on) clipOn(g_big ? 104.f : 0.f, g_viewTop, g_big ? 1176.f : 512.f, g_viewBottom - g_viewTop); else clipOff(); }
static void stateBox(bool wait, const std::string& err, float cx, float cy, uint32_t retryId, std::function<void()> again) {
    if (wait) return spinner(cx, cy, 26, kAccent);
    txtMid(err.empty() ? T("Rien à afficher") : err, cx, cy - 10, 20, kGrey, 1);
    if (!again) return;
    const bool fo = wd(retryId, cx - 80, cy + 20, 160, 46, false, std::move(again));
    rbox(cx - 80, cy + 20, 160, 46, fo ? kAccent : kCard, 23);
    txtMid(T("Réessayer"), cx, cy + 43, 18, kWhite, 1);
}
static float gridCard(uint32_t id, const Vid& v, float x, float y, std::function<void()> act);
static void list(const std::vector<Vid>& v, uint32_t base, std::function<void(size_t)> todo) {
    const auto one = std::make_shared<const std::function<void(size_t)>>(std::move(todo));  // une seule pour toutes les lignes : elle porte souvent la liste entière
    const auto act = [one](size_t i) { (*one)(i); };
    clipView(true);
    if (g_big) {
        const float y = g_viewTop + 12 - g_scroll;
        for (size_t i = 0; i < v.size(); i++) gridCard(base + (uint32_t)i, v[i], 136 + float(i % 3) * 376, y + float(i / 3) * 322, [act, i] { act(i); });
    } else {
        float y = g_viewTop + 10 - g_scroll;
        for (size_t i = 0; i < v.size(); i++) y += card(base + (uint32_t)i, v[i], y, [act, i] { act(i); });
    }
    clipView(false);
    ahead(v, g_fid - base);
}
// Une liste plus récente est arrivée. Elle prend la place de l'ancienne quand ses premières images sont là, et jamais sous
// les yeux de quelqu'un descendu dans la liste. La vidéo choisie reste choisie.
static bool webOpened();
static void fresher(const std::shared_ptr<Feed>& f, uint32_t base) {
    std::lock_guard<std::mutex> l(f->mx);
    f->hold = true;  // cette liste passe ici à chaque dessin : la nouvelle peut attendre ses images
    if (f->next.empty() || g_scroll > 40 || (!g_auto && g_fid > base && g_fid < base + f->v.size())) return;
    bool ready = true;
    for (size_t i = 0; i < f->next.size() && i < (g_big ? 6u : 3u); i++) {
        const Vid& v = f->next[i];
        if (!v.thumb.empty()) ready &= g_big ? netBits(v.thumb, 352, 198, 14) != nullptr : netImage(v.thumb, 472, 266, 16) >= 0;
        if (!v.avatar.empty() && !g_big) ready &= netImage(v.avatar, 44, 44, 22) >= 0;
    }
    if (!ready && GetTickCount64() - f->nextAt < 8000) return;
    f->v.swap(f->next), f->next.clear();
}
static void cards(const std::shared_ptr<Feed>& f, uint32_t base) {
    fresher(f, base);
    std::vector<Vid> v;
    std::string e;
    {
        std::lock_guard<std::mutex> l(f->mx);
        v = f->v, e = f->err;
    }
    list(v, base, [f](size_t i) {
        std::vector<Vid> l;
        {
            std::lock_guard<std::mutex> k(f->mx);
            l = f->v;
        }
        openFrom(l, i);
    });
    if (v.empty()) stateBox(f->busy || !f->at, e, g_big ? 688.f : 256.f, 440, base + 900, [f] { f->at = 0; });
}
// Des pastilles sur une ligne. Rend vrai quand le choix change.
static void chips(uint32_t base, const std::vector<std::string>& names, int cur, float x0, float y, std::function<void(int)> pick) {
    const float left = g_big ? 104.f : 0.f, right = g_big ? 1280.f : 512.f;
    float x = x0 - g_chipX;
    clipOn(left, y - 10, right - left, 58);
    for (int i = 0; i < (int)names.size(); i++) {
        const float w = measure(names[i], 18, 1) + 34;
        const bool fo = wd(base + i, x, y, w, 38, false, [pick, i] { pick(i), g_scroll = g_scrollTo = 0; });
        rbox(x, y, w, 38, cur == i ? kText : kCard, 19);
        if (fo) {
            ring(x - 3, y - 3, w + 6, 44, kAccent, 22, 2.5f);
            if (x < x0 - 4) g_chipTo = std::max(0.f, g_chipX + x - x0 - 20);
            if (x + w > right - 16) g_chipTo = g_chipX + x + w - right + 40;
        }
        txtMid(names[i], x + w / 2, y + 19, 18, cur == i ? 0x0E1015FF : kText, 1);
        x += w + 10;
    }
    clipOff();
}
static std::shared_ptr<Feed> ytFeed() {
    if (!g_query.empty() && g_ytKind) return feed("p:" + g_query, 900000, [q = g_query](std::vector<Vid>& v, std::string& e) { return youtubeLists(q, v, e); });
    if (!g_query.empty()) return feed("q:" + g_query, 900000, [q = g_query](std::vector<Vid>& v, std::string& e) { return youtubeSearch(q, kVideos, v, e); });
    const std::string q = kChips[g_lang][g_chip].query;
    return feed("c:" + q, 1800000, [q](std::vector<Vid>& v, std::string& e) { return youtubeSearch(q, kWeek, v, e); });
}
static std::vector<std::string> ytChips() {
    std::vector<std::string> v;
    for (auto& c : kChips[g_lang]) v.push_back(c.name);
    return v;
}
// Des chaînes Twitch à parcourir même quand personne n'est en direct
static const char* const kKnownEn[] = {"caseoh_", "kaicenat", "jynxzi", "ironmouse", "tarik", "shroud", "summit1g", "pokimane", "xqc", "hasanabi", "lirik", "timthetatman", "sodapoppin", "moistcr1tikal", "asmongold", "loltyler1", "esl_csgo",
                                       "valorant", "riotgames", "gamesdonequick", "cohhcarnage", "nickmercs", "clix", "tenz", "myth", "ludwig", "zackrawrr", "emiru", "valkyrae", "disguisedtoast"};
static const char* const kKnown[] = {"squeezie", "gotaga", "zerator", "otplol_", "domingo", "jltomy", "kamet0", "michou", "anyme023", "locklear", "inoxtag", "aminematue", "lebouseuh", "rebeudeter", "doigby", "byilhann",
                                     "etoiles", "maghla", "sardoche", "samueletienne", "terracid", "joueur_du_grenier", "antoinedaniel", "mistermv", "laink", "ponce", "zacknani", "solary", "theguill84", "littlebigwhale", "xari", "ultia"};
static const char* const kKnownMore[kLangCount] = {
    "", "", "ibai auronplay rubius thegrefg illojuan juansguarnizo elxokas rivers_gg mixwell roier quackity ache snoodyboo recuerd0p", "montanablack88 papaplatte trymacs gronkh gronkhtv rumathra shlorox amar zarbex mckytv metashi12 kunshikitty reneredo dracon",
    "gaules alanzoka casimito cellbit yayahuz jukes felps baiano tck10 nobru rakin kennzy rodil tealzlol", "ilmasseo ilgabbrone grenbaud paoloidolo homyatol tumblurr gskianto dariomocciatwitch xiuder_ jtaz ilgattosultubo nannitwitch babbalucy capitanbarbanera",
    "ewroon izakooo h2p_gucio overpow kubx mrdzinold nervarien pago3 popo bonkol nieuczesana slayproxx sadeg_sf_official zalewskyy_", "evelone2004 buster bratishkinoff nix stray228 recrent melharucos 5opka dinablin silvername shadowkekw strogo dmitry_lixxx mokrivskiy192",
    "wtcn levo videoyun jahrein pqueen elraenn mithrain hype zeitzquin serboz onderayanoglu gameparodi", "roger9527 never_loses kspksp zrush blusewilly_retry wtf_winds123 failverde greentea shuteye_orange siaohu_0124",
    "fps_shaka kato_junichi0817 stylishnoob4 k4sen spygea sasatikk mother3rd vodkavdk yaritaiji yuyuta0702 gutitubo hiiragitsurugi kenki521 indegnasen0706", "god_lita woojungx4 narang_421 auddk_77 zhuvely95"};
static std::vector<std::string> knownChans() {
    std::vector<std::string> v = g_seenChans;
    auto add = [&](const std::string& s) { if (std::find(v.begin(), v.end(), s) == v.end()) v.push_back(s); };
    for (auto& f : g_fav) if (f.kind == 1) add(f.id);
    for (auto k : split(kKnownMore[g_lang], " ")) if (!k.empty()) add(k);
    if (!g_lang) for (auto k : kKnown) add(k);
    else if (v.size() < 14) for (auto k : kKnownEn) add(k);
    return v;
}
static std::vector<Vid> chanList() {  // en direct d'abord, le reste dans l'ordre
    auto f = feed("chans", 60000, [l = knownChans()](std::vector<Vid>& v, std::string&) {
        for (auto& s : l) { Vid x; x.kind = 1, x.id = x.title = x.channel = s, x.meta = T("Hors ligne"), v.push_back(x); }
        twitchStatus(v);
        std::stable_sort(v.begin(), v.end(), [](const Vid& a, const Vid& b) { return a.live > b.live; });
        return true;
    });
    std::lock_guard<std::mutex> l(f->mx);
    return f->v;
}
struct ChanBox { std::mutex mx; Channel c; std::string err; std::atomic<bool> busy{false}; std::atomic<ULONGLONG> at{0}; };
static std::shared_ptr<ChanBox> chanBox(const std::string& login) {
    static std::map<std::string, std::shared_ptr<ChanBox>> all;
    auto& b = all[login];
    if (!b) b = std::make_shared<ChanBox>();
    if (!b->busy && (!b->at || GetTickCount64() - b->at > 60000)) {
        b->busy = true;
        auto k = b;
        std::thread([k, login] {
            Channel c;
            std::string e;
            const bool ok = twitchChannel(login, c, e);
            {
                std::lock_guard<std::mutex> l(k->mx);
                if (ok) k->c = std::move(c), k->err.clear();
                else if (k->c.login.empty()) k->err = e.empty() ? T("Twitch ne répond pas") : e;
            }
            k->at = GetTickCount64(), k->busy = false;
        }).detach();
    }
    return b;
}
static void heart(const Vid& v, float x, float y) {
    const bool fav = isFav(v), hf = wd(5002, x, y, 52, 52, false, [v] { toggleFav(v); });
    rbox(x, y, 52, 52, kCard, 26);
    if (hf) ring(x - 4, y - 4, 60, 60, kAccent, 30, 3);
    icon(fav ? IcHeartFull : IcHeart, x + 12, y + 12, 28, fav ? kAccent : kWhite);
}
static void drawChan() {  // la page d'une chaîne Twitch, en direct ou pas
    auto b = chanBox(g_login);
    Channel c;
    std::string e;
    {
        std::lock_guard<std::mutex> l(b->mx);
        c = b->c, e = b->err;
    }
    const bool big = g_big;
    if (g_chanTab < 0 && !c.login.empty()) {  // toutes ses rediffusions sont réservées aux abonnés : les clips d'abord
        bool free = false;
        for (auto& x : c.vods) free |= x.meta.rfind(T("Abonnés"), 0) != 0;
        g_chanTab = !free && !c.clips.empty();
    }
    if (c.login.empty()) {
        header(g_login.c_str());
        return stateBox(b->busy || !b->at, e, big ? 688.f : 256.f, 400, 2900, [b] { b->at = 0; });
    }
    seenChan(c.login);
    Vid me;
    me.kind = 1, me.id = c.login, me.title = me.channel = c.name, me.avatar = c.avatar;
    const float x0 = big ? 136.f : 20.f, right = big ? 1240.f : 492.f;
    const int av = big ? 104 : 84;
    if (c.live) ring(x0 - 5, 23, av + 10.f, av + 10.f, kAccent, av / 2 + 5.f, 3.5f);
    avatar(me, x0, 28, av);
    const float tx = x0 + av + 20, tw = right - 70 - tx;
    txtMid(fit(c.name, big ? 32 : 26, 2, tw), tx, big ? 50 : 46, big ? 32 : 26, kText, 0, 2);
    txtMid(fit(c.followers, 17, 0, tw), tx, big ? 82 : 74, 17, kGrey, 0, 0);
    txtMid(fit(c.live ? c.stream.meta : T("Hors ligne") + (c.last.empty() ? "" : "  ·  " + c.last), 17, 1, tw), tx, big ? 110 : 100, 17, c.live ? kAccent : kDim);
    heart(me, right - 52, 32);
    float y = big ? 152 : 128;
    if (c.live) {
        const float w = big ? 560.f : 472.f;
        const Vid st = c.stream;
        const bool f = wd(2800, x0, y, w, 56, false, [st] { g_queue.clear(), playItem(st); });
        fade(x0, y, w, 56, kAccent, kAccent2, true, 28);
        if (f) ring(x0 - 4, y - 4, w + 8, 64, kWhite, 32, 3);
        icon(IcPlay, x0 + 22, y + 15, 26, kWhite);
        txtMid(fit(T("En direct : ") + c.stream.title, 18, 1, w - 80), x0 + 58, y + 28, 18, kWhite);
        if (GetTickCount64() - g_openedAt > 0 && g_fid == 2800) ahead({st}, 0);
        y += 70;
    }
    chips(2850, {T("Rediffusions"), T("Clips")}, std::max(g_chanTab, 0), x0, y, [](int i) { g_chanTab = i; });
    g_viewTop = y + 50;
    const std::vector<Vid>& v = g_chanTab == 1 ? c.clips : c.vods;
    list(v, 2000, [v](size_t i) { openFrom(v, i); });
    if (v.empty()) txtMid(g_chanTab == 1 ? T("Aucun clip") : T("Cette chaîne ne garde pas ses rediffusions"), big ? 688.f : 256.f, g_viewTop + 120, 19, kGrey, 1);
}
struct ListBox { std::mutex mx; std::vector<Vid> v; std::string title, err; std::atomic<bool> busy{false}; std::atomic<ULONGLONG> at{0}; };
static std::shared_ptr<ListBox> listBox(const std::string& id) {
    static std::map<std::string, std::shared_ptr<ListBox>> all;
    auto& b = all[id];
    if (!b) b = std::make_shared<ListBox>();
    if (!b->busy && (!b->at || GetTickCount64() - b->at > 1800000)) {
        b->busy = true;
        auto k = b;
        std::thread([k, id] {
            std::vector<Vid> v;
            std::string t, e;
            const bool ok = youtubeList(id, v, t, e);
            {
                std::lock_guard<std::mutex> l(k->mx);
                if (ok) k->v = std::move(v), k->title = t, k->err.clear();
                else if (k->v.empty()) k->err = e;
            }
            k->at = GetTickCount64(), k->busy = false;
        }).detach();
    }
    return b;
}
static void drawList() {  // une playlist YouTube
    auto b = listBox(g_plist.id);
    std::vector<Vid> v;
    std::string t, e;
    {
        std::lock_guard<std::mutex> l(b->mx);
        v = b->v, t = b->title, e = b->err;
    }
    const bool big = g_big;
    const float x0 = big ? 136.f : 20.f, right = big ? 1240.f : 492.f;
    Vid me = g_plist;
    if (!t.empty()) me.title = t;
    if (me.thumb.empty() && !v.empty()) me.thumb = v[0].thumb;
    if (me.len.empty() && !v.empty()) me.len = std::to_string(v.size());
    const auto& l = wrap(me.title, big ? 28 : 23, 2, right - 70 - x0, 2);
    float y = big ? 24 : 30;
    for (auto& s : l) txt(s, x0, y, big ? 28 : 23, kText, 0, 2), y += big ? 34 : 29;
    if (v.empty()) return stateBox(b->busy || !b->at, e, big ? 688.f : 256.f, 400, 2900, [b] { b->at = 0; });
    txt(fit((me.channel.empty() ? "" : me.channel + "  ·  ") + std::to_string(v.size()) + T(" vidéos"), 17, 0, right - 70 - x0), x0, y + 2, 17, kGrey, 0, 0);
    heart(me, right - 52, 32);
    y = big ? 124 : 122;
    auto button = [&](uint32_t id, int ic, const char* s, float x, float w, bool main, std::function<void()> act) {
        const bool f = wd(id, x, y, w, 52, false, std::move(act));
        if (main) fade(x, y, w, 52, kAccent, kAccent2, true, 26);
        else rbox(x, y, w, 52, f ? 0x2B313DFF : kCard, 26);
        if (f) ring(x - 4, y - 4, w + 8, 60, main ? kWhite : kAccent, 30, 3);
        const float tw = measure(s, 18, 1);
        icon(ic, x + (w - tw - 34) / 2, y + 14, 24, kWhite), txtMid(s, x + (w - tw - 34) / 2 + 34, y + 26, 18, kWhite);
    };
    button(2850, IcPlay, T("Tout lire"), x0, 230, true, [v] { playFrom(v, 0); });
    button(2851, IcShuffle, T("Aléatoire"), x0 + 242, 230, false, [v] {
        std::vector<Vid> m = v;
        std::mt19937 r((unsigned)GetTickCount64());
        std::shuffle(m.begin(), m.end(), r);
        playFrom(m, 0);
    });
    if (!g_plistAt.empty()) {  // le lien montrait une vidéo précise
        for (size_t i = 0; i < v.size(); i++) if (v[i].id == g_plistAt) g_wantId = 2000 + (uint32_t)i, g_fid = 0;
        g_plistAt.clear();
    }
    g_viewTop = y + 62;
    if (big) return list(v, 2000, [v](size_t i) { playFrom(v, i); });
    clipView(true);
    float ly = g_viewTop + 6 - g_scroll;
    const auto all = std::make_shared<const std::vector<Vid>>(v);  // partagée : la recopier pour chaque ligne prenait 4 ms par dessin
    for (size_t i = 0; i < v.size(); i++) ly += small(2000 + (uint32_t)i, v[i], ly, [all, i] { playFrom(*all, i); });
    clipView(false);
    ahead(v, g_fid - 2000);
}
static void drawYt() {
    header("ViceTV");
    if (!g_query.empty()) pill(1000, g_query, kText, true, [] { typing(false); }), chips(1150, {T("Vidéos"), T("Playlists")}, g_ytKind, 20, 150, [](int i) { g_ytKind = i; }), g_viewTop = 200;
    else {
        pill(1000, T("Rechercher une vidéo"), kGrey, false, [] { typing(false); });
        chips(1100, ytChips(), g_chip, 20, 150, [](int i) { g_chip = i; });
        g_viewTop = 200;
    }
    cards(ytFeed(), 2000);
}
static void drawTw() {
    header("Twitch");
    pill(1200, T("Chercher une chaîne"), kGrey, false, [] { typing(true); });
    chips(1250, {T("En direct"), T("Toutes les chaînes")}, g_twChip, 20, 150, [](int i) { g_twChip = i; });
    g_viewTop = 200;
    if (!g_twChip) return cards(feed("tw", 90000, twitchTop), 2000);
    const std::vector<Vid> v = chanList();
    clipView(true);
    float y = g_viewTop + 6 - g_scroll;
    for (size_t i = 0; i < v.size(); i++) y += small(4500 + (uint32_t)i, v[i], y, [l = v[i].id] { openChan(l); });
    clipView(false);
    if (v.empty()) spinner(256, 440, 26, kAccent);
}
static std::vector<Vid> favList() {  // qui est en direct en ce moment ?
    auto f = feed("fav", 45000, [list = g_fav](std::vector<Vid>& v, std::string&) { v = list; twitchStatus(v); return true; });
    std::vector<Vid> s;
    {
        std::lock_guard<std::mutex> l(f->mx);
        s = f->v;
    }
    std::vector<Vid> v;
    if (g_favChip == 1) {
        for (auto& w : g_watched) {
            Vid x = w.v;
            if (resumeAt(x) > 0) x.meta = clockText(w.pos) + T(" sur ") + clockText(w.dur);
            for (auto& y : s) if (x.kind == 1 && y.kind == 1 && x.id == y.id) x = y;
            v.push_back(x);
        }
        return g_favShown = v;
    }
    for (auto& x : g_fav) if ((x.kind == 5) == (g_favChip == 2)) v.push_back(x);
    for (auto& x : v) for (auto& y : s) if (x.kind == 1 && y.kind == 1 && x.id == y.id) x = y;
    std::stable_sort(v.begin(), v.end(), [](const Vid& a, const Vid& b) { return (a.kind == 1 ? a.live ? 0 : 1 : 2) < (b.kind == 1 ? b.live ? 0 : 1 : 2); });
    return g_favShown = v;
}
static void openMine(size_t i) {
    const std::vector<Vid> v = g_favShown;
    if (g_favChip != 1 || i >= v.size()) return openFrom(v, i);
    if (v[i].kind == 1 && !v[i].live) return openChan(v[i].id);
    Vid x = v[i];
    x.meta.clear();
    g_queue.clear(), playItem(x);  // l'historique n'est pas une liste de lecture
}
static void mineTop() {  // favoris, historique, playlists ; et de quoi vider l'historique
    chips(1260, {T("Favoris"), T("Historique"), T("Playlists")}, g_favChip, g_big ? 136 : 20, g_big ? 94 : 96, [](int i) { g_favChip = i; });
    if (g_favChip != 1 || g_watched.empty()) return;
    const float w = measure(T("Tout effacer"), 17, 1) + 34, x = (g_big ? 1240 : 492) - w, y = g_big ? 30 : 32;
    const bool f = wd(1270, x, y, w, 40, false, [] { g_watched.clear(), saveWatched(), g_fid = 0, note(T("Historique effacé")); });
    rbox(x, y, w, 40, f ? 0x2B313DFF : kCard, 20);
    if (f) ring(x, y, w, 40, kAccent, 20, 2.5f);
    txtMid(T("Tout effacer"), x + w / 2, y + 20, 17, f ? kText : kGrey, 1);
}
static void mineEmpty(float cx, float y) {
    icon(g_favChip == 1 ? IcReplay : g_favChip == 2 ? IcVideo : IcHeart, cx - 32, y, 64, kLine);
    txtMid(g_favChip == 1 ? T("Rien pour l'instant") : g_favChip == 2 ? T("Aucune playlist gardée") : T("Aucun favori"), cx, y + 96, 22, kText, 1);
    float ly = y + 118;
    for (auto& s : wrap(g_favChip == 1 ? T("Tes vidéos regardées arrivent ici") : g_favChip == 2 ? T("Cherche une playlist sur YouTube, ou copie son lien, puis le cœur") : T("Le cœur d'une vidéo ou d'un direct l'ajoute ici"), 17, 0, g_big ? 700 : 440, 2)) txt(s, cx, ly, 17, kGrey, 1, 0), ly += 24;
}
static void drawFav() {
    header(T("Mes vidéos"));
    mineTop();
    g_viewTop = 144;
    const std::vector<Vid> v = favList();
    clipView(true);
    float y = g_viewTop + 6 - g_scroll;
    int kind = -1;
    for (size_t i = 0; i < v.size(); i++) {
        if (!g_favChip && ((v[i].kind == 1) != (kind == 1) || kind < 0)) txtMid(v[i].kind == 1 ? T("Chaînes Twitch") : T("Vidéos"), 24, y + 20, 18, kGrey, 0, 2), y += 42;
        kind = v[i].kind;
        y += small(4000 + (uint32_t)i, v[i], y, [i] { openMine(i); });
    }
    clipView(false);
    ahead(v, g_fid - 4000);
    if (v.empty()) mineEmpty(256, 360);
}
// ---- Une version plus récente ? On demande une fois par partie à GitHub ; rien ne se télécharge tout seul.
static std::mutex* g_vmx = new std::mutex;
static std::string g_newer;
static std::string newVersion() { std::lock_guard<std::mutex> l(*g_vmx); return g_newer; }
static void checkVersion() {
    std::thread([] {
        Sleep(30000);
        const std::string v = latestVersion();
        int a = 0, b = 0, x = 0, y = 0;
        sscanf(v.c_str(), "%d.%d", &a, &b), sscanf(kVersion, "%d.%d", &x, &y);
        tvLog("version publiée : %s", v.empty() ? "inconnue" : v.c_str());
        if (a * 1000 + b <= x * 1000 + y) return;
        std::lock_guard<std::mutex> l(*g_vmx);
        g_newer = v;
    }).detach();
}
static void tellVersion() {  // dite une seule fois par version ; la ligne des Réglages, elle, reste
    static bool done = false;
    if (done) return;
    const std::string v = newVersion();
    if (v.empty()) return;
    done = true;
    const std::wstring f = g_paths.dir + L"\\version.txt";
    if (trim(readAll(f)) == v) return;
    writeAll(f, v);
    showNotification(("ViceTV " + v + T(" est sortie ! Réglages, tout en bas")).c_str());
}
static float g_sx = 20, g_sw = 472, g_sh = 62;  // où sont les lignes des réglages
static void setting(uint32_t id, int ic, const char* name, const std::string& value, float& y, std::function<bool(int)> side, std::function<void()> act) {
    const float H = g_sh, m = H / 2;
    const bool f = wd(id, g_sx, y, g_sw, H, false, act ? act : [side] { side(1); }, side);
    rbox(g_sx, y, g_sw, H, f ? 0x262C37FF : kCard, 16);
    if (f) ring(g_sx, y, g_sw, H, kAccent, 16, 2.5f);
    icon(ic, g_sx + 18, y + m - 14, 28, kGrey);
    const float r = g_sx + g_sw - 30, w = measure(value, 19, 1);
    txtFit(name, g_sx + 64, y + m, 20, kText, 0, 1, g_sw - 94 - w - (side ? 40 : 10));
    if (side && f) txtMid("‹", r + 12 - w - 34, y + m - 2, 26, kAccent, 1), txtMid("›", r + 12, y + m - 2, 26, kAccent, 1);
    txtMid(value, r - (side && f ? 4 : 0), y + m, 19, f ? kText : kGrey, 2);
    y += H + (g_big ? 6 : 8);
}
static void drawSet() {
    if (g_big) txtMid(T("Réglages"), 136, 52, 32, kText, 0, 2);
    else header(T("Réglages"));
    float y = 96;
    const bool adjust = g_tvOn && !g_remote && g_ecran != Ecran::Oui;
    const std::string nv = newVersion();
    const int rows = 12 + (g_set.inside != 0) + adjust + !nv.empty();
    g_sh = g_big ? std::min(52.f, 590.f / rows - 6) : std::min(62.f, 714.f / rows - 8);  // tout tient au-dessus de la barre du bas
    if (adjust) setting(6006, IcMove, T("Ajuster l'image sur cette télé"), "", y, nullptr, [] { g_fix = true; });
    setting(6009, IcGlobe, T("Langue"), kLangs[g_lang].name, y, [](int d) {
        const int at = g_lang == 1 ? 0 : g_lang == 0 ? 1 : g_lang, to = (at + d + kLangCount) % kLangCount;  // l'anglais d'abord
        g_lang = to == 0 ? 1 : to == 1 ? 0 : to, g_chip = 0, g_latin = false, g_dirty = true;
        g_feeds.clear(), saveSettings();  // les listes sont redemandées dans la nouvelle langue
        return true;
    }, nullptr);
    setting(6000, IcQuality, T("Qualité"), std::to_string(g_set.quality) + "p", y, [](int d) {
        const int q[4] = {360, 480, 720, 1080};
        int i = g_set.quality == 360 ? 0 : g_set.quality == 480 ? 1 : g_set.quality == 720 ? 2 : 3;
        g_set.quality = q[(i + d + 4) % 4], saveSettings();
        return true;
    }, nullptr);
    setting(6001, IcVolume, T("Volume"), std::to_string(g_set.volume) + " %", y, [](int d) { g_set.volume = std::clamp(g_set.volume + d * 5, 0, 100), saveSettings(); return true; }, nullptr);
    setting(6012, IcVolume, T("Volume automatique"), g_set.level ? T("Oui") : T("Non"), y, [](int) { g_set.level = !g_set.level, saveSettings(); return true; }, nullptr);
    setting(6002, IcKey, T("Touche de l'appli"), g_set.keyName, y, [](int d) {
        const char* k[] = {"F5", "F1", "B", "P", "M"};  // T sert au mode Spooner de Kerosene
        int i = 0;
        for (int j = 0; j < 5; j++) if (g_set.keyName == k[j]) i = j;
        setKey(k[(i + d + 5) % 5]), saveSettings();
        return true;
    }, nullptr);
    setting(6013, IcPause, T("Pause / arrêt : LB + RB"), g_set.pad ? T("Oui") : T("Non"), y, [](int) { g_set.pad = !g_set.pad, saveSettings(); return true; }, nullptr);
    setting(6007, IcTv, T("Image sur la télé"), g_set.inside ? T("Intégrée") : T("Par-dessus"), y, [](int) { g_set.inside = !g_set.inside, saveSettings(), g_ecranAgain = true; return true; }, nullptr);
    if (g_set.inside) {
        const char* f[] = {T("Auto"), T("Entier"), T("Bas"), T("Haut"), T("Centre"), "4:3", "21:9"};
        setting(6014, IcFull, T("Format de la télé"), f[g_set.format], y, [](int d) { g_set.format = (g_set.format + d + 7) % 7, saveSettings(), ecranFormat(g_set.format); return true; }, nullptr);
    }
    if (g_set.inside) setting(6008, IcQuality, T("Lumière de la télé"), g_set.light == 1 ? T("Plus claire") : g_set.light == 2 ? T("Plus sombre") : T("Normale"), y, [](int d) { g_set.light = (g_set.light + d + 3) % 3, saveSettings(), ecranLumiere(g_set.light); return true; }, nullptr);
    else setting(6003, IcTv, T("Stabilité sur la télé"), T("Niveau ") + std::to_string(g_set.delay), y, [](int d) { g_set.delay = (g_set.delay + d + 4) % 4, saveSettings(); return true; }, nullptr);
    setting(6010, IcReplay, T("Enchaîner les vidéos"), g_set.chain ? T("Oui") : T("Non"), y, [](int) { g_set.chain = !g_set.chain, g_nextAt = 0, saveSettings(); return true; }, nullptr);
    setting(6015, IcGlobe, T("Moteur de recherche"), kSearch[g_set.search].name, y, [](int d) { g_set.search = (g_set.search + d + kSearchCount) % kSearchCount, saveSettings(); return true; }, nullptr);
    setting(6004, IcLink, T("Lire le lien copié"), "", y, nullptr, [] {
        const std::string c = clipboard();
        if (goodLink(c)) playLink(c);
        else note(T("Copie d'abord un lien YouTube ou Twitch"));
    });
    setting(6005, IcErase, T("Effacer mes recherches"), std::to_string(g_history.size()), y, nullptr, [] { g_history.clear(), saveHistory(), note(T("Recherches effacées")); });
    if (!nv.empty()) setting(6011, IcDown, (T("Nouvelle version ") + nv + T(" : voir la page")).c_str(), "", y, nullptr, [] {
        std::thread([] { ShellExecuteW(nullptr, L"open", L"https://github.com/xolde50-spec/ViceTV/releases/latest", nullptr, nullptr, SW_SHOWNORMAL); }).detach();
        note(T("Page ouverte dans ton navigateur"));
    });
    txtMid(std::string("ViceTV ") + kVersion + "  ·  " + T("créé par xolde"), g_sx + g_sw / 2, y + (g_big ? 14 : 22), 15, kDim, 1, 0);
}
static void bottomBar() {
    const bool playing = g_player->state() != PS::Idle;
    if (playing) {
        const float y = 856;
        rbox(0, y - 6, 512, 78, kBar);
        const bool a = wd(1300, 12, y, 360, 66, false, [] { go(Play, 5000); });
        rbox(12, y, 488, 64, a ? 0x2B313DFF : kCard, 14);
        if (a) ring(12, y, 364, 64, kAccent, 14, 2.5f);
        if (g_cur.kind == 1) avatar(g_cur, 24, y + 9, 46);
        else pic(g_cur.thumb, 22, y + 8, 86, 48, 8, kLine);
        const float x = g_cur.kind == 1 ? 82 : 120;
        const std::string t = g_player->title();
        txtMid(fit(t.empty() ? g_cur.title : t, 17, 1, 366 - x), x, y + 22, 17, kText);
        const PS st = g_player->state();
        rbox(x, y + 36, 19, 19, kAccent, 9.5f), txtMid("B", x + 9.5f, y + 45.5f, 12.5f, kWhite, 1, 2);
        txtMid(fit(std::string(T("gardé : revenir")) + "  ·  " + std::string(st == PS::Resolving || st == PS::Buffering ? T("Chargement…") : st == PS::Error ? T("Erreur") : g_player->paused() ? T("En pause") : g_outTo == OnTv || g_outTo == OnGame ? T("Sur la télé") : g_outTo == InCorner ? T("Dans le coin") : g_outTo == Radio ? T("À la radio") : g_player->live() ? T("En direct") : clockText(g_player->position())), 14.5f, 0, 340 - x), x + 25, y + 45, 14.5f, kGrey, 0, 0);
        const bool p = wd(1301, 378, y, 58, 64, false, [] { g_player->setPaused(!g_player->paused()); });
        if (p) ring(381, y + 6, 52, 52, kAccent, 26, 2.5f);
        icon(g_player->paused() ? IcPlay : IcPause, 392, y + 10, 30, kWhite);
        const bool q = wd(1302, 438, y, 58, 64, false, [] { stopAll(), g_fid = 0, note(T("Vidéo arrêtée"), 1800); });
        if (q) ring(441, y + 6, 52, 52, kAccent, 26, 2.5f);
        icon(IcClose, 453, y + 11, 28, kWhite);
        if ((g_tab != TabFav && !webOpened()) || g_page != Tabs) txtMid("X", 467, y + 52, 13, kGrey, 1);
    }
    rbox(0, 928, 512, 96, kBar);
    rbox(0, 928, 512, 1.5f, kLine);
    const char* names[kTabs] = {"YouTube", "Twitch", T("Mes vidéos"), "Web", T("Réglages")};
    const int ics[kTabs] = {IcVideo, IcLive, IcHeart, IcGlobe, IcGear};
    for (int i = 0; i < kTabs; i++) {
        const float x = i * 102.4f;
        const bool f = wd(1400 + i, x + 6, 936, 90.4f, 72, false, [i] { tabTo((Tab)i); });
        if (f) rbox(x + 6, 936, 90.4f, 70, 0x2B313DFF, 18), ring(x + 6, 936, 90.4f, 70, kAccent, 18, 2.5f);
        const uint32_t c = g_tab == i ? kAccent : f ? kText : kGrey;
        icon(i == 2 && g_tab == 2 ? IcHeartFull : ics[i], x + 36.2f, 942, 30, c);
        txtFit(names[i], x + 51.2f, 988, 15, c, 1, 1, 94);
    }
}
// Le clavier à l'écran. En russe, une touche passe aux lettres latines ; en chinois, japonais et coréen, seulement les latines (YouTube comprend).
static bool russian() { return !strcmp(kLangs[g_lang].code, "ru"); }
static int layers() { return russian() ? 4 : 3; }
static const char* layerName() { static const char* const n[] = {"ABC", "#+=", "abc", "abc"}; return g_layer == 2 && russian() ? "абв" : n[g_layer]; }  // ce que donnera la touche
static const std::vector<std::vector<std::string>>& keyRows() {
    static const char* const all[][4] = {{"1234567890", "azertyuiop", "qsdfghjklm", "wxcvbn_-'."}, {"1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm_-."}, {"1234567890", "qwertyuiop", "asdfghjklñ", "zxcvbnm_-."},
                                         {"1234567890ß", "qwertzuiopü", "asdfghjklöä", "yxcvbnm_-."}, {"1234567890", "qwertyuiop", "asdfghjklç", "zxcvbnm_-."}, {"1234567890", "йцукенгшщзхъ", "фывапролджэё", "ячсмитьбю-."},
                                         {"1234567890", "qwertyuıopğü", "asdfghjklşi", "zxcvbnmöç_-."}, {"1234567890", "@#€&*()/+=", "!?:;\"%$<>~", "[]{}|\\^_-."}};
    static const int of[kLangCount] = {0, 1, 2, 3, 4, 1, 1, 5, 6, 1, 1, 1};
    static std::map<int, std::vector<std::vector<std::string>>> known;
    int k = of[g_lang];
    if ((g_typeTw && k > 1) || (g_latin && k == 5)) k = 1;  // un nom de chaîne n'a que des lettres simples
    if (g_typeWeb && k == 5 && g_layer != 3) k = 1;
    if (g_typeWeb && g_layer == 2) k = 7;
    const bool upper = g_typeWeb && g_layer == 1;
    auto& v = known[k + (upper ? 10 : 0)];
    if (v.empty()) for (const char* row : all[k]) {
        std::string r = row;
        if (upper) {
            std::wstring w = wide(r);
            CharUpperW(&w[0]);
            r = utf8(w);
        }
        const auto at = letters(r);
        std::vector<std::string> one;
        for (size_t i = 0; i + 1 < at.size(); i++) one.push_back(r.substr(at[i], at[i + 1] - at[i]));
        v.push_back(one);
    }
    return v;
}
static bool twoAlphabets() { return g_typeWeb || (!g_typeTw && russian()); }
static void typedText(float x, float y, float size, float w) {  // ce qui est écrit, la fin d'abord ; un mot de passe reste caché
    std::string s = g_text;
    if (g_typeSecret) { const size_t n = letters(s).size() - 1; s.clear(); for (size_t i = 0; i < n; i++) s += "•"; }
    while (!s.empty() && measure(s, size, 1) > w) s = s.substr(letters(s)[1]);
    if (!s.empty()) txtMid(s, x, y, size, kText);
    rbox(x + 2 + (s.empty() ? -4 : measure(s, size, 1)), y - size * 0.62f, 2.5f, size * 1.24f, kAccent);
}
static const char* typeHint() { return g_typeWeb == 1 ? T("Adresse ou recherche") : g_typeWeb ? T("Écris ici") : nullptr; }
static std::vector<std::string> proposals(bool& old) {
    // propositions, ou dernières recherches
    std::vector<std::string> v;
    if (g_typeWeb) {
        if (g_typeWeb == 1) for (auto& s : g_sites) if (s.find(trim(g_text)) != std::string::npos) v.push_back(s);
    } else if (g_typeTw) {
        std::string t = trim(g_text);
        for (char& c : t) c = c == ' ' ? '_' : (char)tolower((unsigned char)c);
        const auto all = knownChans();
        for (auto& c : all) if (c.rfind(t, 0) == 0) v.push_back(c);  // les noms connus qui commencent pareil
        if (goodChannel(t) && std::find(v.begin(), v.end(), t) == v.end()) v.push_back(t);
        for (auto& c : all) if (c.rfind(t, 0) != 0 && c.find(t) != std::string::npos) v.push_back(c);
    } else if (trim(g_text).empty()) v = g_history, old = true;
    else {
        std::lock_guard<std::mutex> l(g_sug->mx);
        v = g_sug->v;
    }
    return v;
}
static void drawType() {
    rbox(20, 34, 472, 56, kCard, 28);
    ring(20, 34, 472, 56, kAccent, 28, 2.5f);
    icon(g_typeWeb ? IcGlobe : g_typeTw ? IcLive : IcSearch, 40, 50, 24, kGrey);
    typedText(78, 62, 22, 380);
    if (g_text.empty()) txtMid(typeHint() ? typeHint() : g_typeTw ? T("Nom de la chaîne Twitch") : T("Rechercher sur YouTube"), 80, 62, 20, kDim, 0, 0);
    bool old = false;
    std::vector<std::string> v = proposals(old);
    if (v.size() > 7) v.resize(7);
    float y = 108;
    if (old && !v.empty()) txtMid(T("Récentes"), 28, y + 14, 16, kDim, 0, 2), y += 32;
    for (size_t i = 0; i < v.size() && y < 540; i++, y += 58) {
        const std::string w = v[i];
        const bool f = wd(3100 + (uint32_t)i, 12, y, 488, 54, false, [w] { submit(w); });
        if (f) rbox(12, y, 488, 54, 0x262C37FF, 14), ring(12, y, 488, 54, kAccent, 14, 2.5f);
        icon(g_typeWeb ? IcGlobe : old ? IcReplay : g_typeTw ? IcLive : IcSearch, 30, y + 15, 24, kDim);
        txtMid(fit(w, 20, 1, 400), 72, y + 27, 20, kText);
    }
    rbox(0, 590, 512, 434, kBar);
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < (int)keyRows()[r].size(); c++) {
            const float step = 492.f / std::max<size_t>(keyRows()[r].size(), 10), w = step - 4.2f, x = 11 + c * step, ky = 606 + r * 76.f;
            const std::string ch = keyRows()[r][c];
            const bool f = wd(r == 1 && c == 0 ? 3000 : 3200 + r * 16 + c, x, ky, w, 66, false, [ch] { if (g_text.size() < textMax()) g_text += ch, suggestSoon(); });
            rbox(x, ky, w, 66, f ? kAccent : kLine, 10);
            txtMid(ch, x + w / 2, ky + 32, 24, kWhite, 1);
        }
    struct { const char* t; int ic; float x, w; } k[4] = {{T("Retour"), IcDown, 11, 84}, {T("espace"), -1, 99.4f, twoAlphabets() ? 118.f : 193.f}, {"", IcErase, 296.8f, 88}, {"OK", -1, 388.6f, 110}};
    for (int i = 0; i < 4; i++) {
        const bool f = wd(3300 + i, k[i].x, 912, k[i].w, 70, false, [i] {
            if (i == 0) back();
            else if (i == 1) g_text += ' ', suggestSoon();
            else if (i == 2) eraseLetter(), suggestSoon();
            else submit(g_text);
        });
        if (i == 3) fade(k[i].x, 912, k[i].w, 70, kAccent, kAccent2, true, 10);
        else rbox(k[i].x, 912, k[i].w, 70, f ? kAccent : kLine, 10);
        if (f && i == 3) ring(k[i].x, 912, k[i].w, 70, kWhite, 10, 3);
        if (k[i].ic >= 0) icon(k[i].ic, k[i].x + k[i].w / 2 - 14, 933, 28, kWhite);
        else txtFit(k[i].t, k[i].x + k[i].w / 2, 947, i == 3 ? 22 : 18, kWhite, 1, 1, k[i].w - 12);
    }
    if (twoAlphabets()) {
        const bool f = wd(3310, 221.6f, 912, 71, 70, false, [] { if (g_typeWeb) g_layer = (g_layer + 1) % layers(); else g_latin = !g_latin; });
        rbox(221.6f, 912, 71, 70, f ? kAccent : kLine, 10), txtMid(g_typeWeb ? layerName() : g_latin ? "АБВ" : "ABC", 257, 947, 18, kWhite, 1);
    }
}
// ---- Avance rapide : la flèche gardée, de plus en plus vite. On ne rouvre la vidéo qu'au moment de lâcher.
static double g_scrub = -1;         // là où on va, ou -1
static int g_scrubDir = 0;
static double shownPos() { return g_scrub >= 0 ? g_scrub : g_player->position(); }
static void scrubText(float cx, float cy, float size) {
    if (g_scrub < 0) return;
    const std::string t = clockText(g_scrub), d = g_player->duration() > 0 ? T(" sur ") + clockText(g_player->duration()) : "";
    const float w = std::max(measure(t, size, 2), measure(d, size * 0.42f, 1)) + size * 1.9f;
    rbox(cx - w / 2, cy - size * 0.95f, w, size * 1.9f, 0x000000B8, size * 0.4f);
    txtMid(g_scrubDir > 0 ? "»" : "«", g_scrubDir > 0 ? cx + w / 2 - size * 0.42f : cx - w / 2 + size * 0.42f, cy - size * 0.26f, size * 0.9f, kAccent, 1, 2);
    txtMid(t, cx, cy - size * 0.2f, size, kWhite, 1, 2), txtMid(d, cx, cy + size * 0.55f, size * 0.42f, kGrey, 1);
}
static std::string endText() {
    if (!g_nextAt) return T("Terminé");
    const ULONGLONG now = GetTickCount64();
    return T("Suivante dans ") + std::to_string(g_nextAt > now ? (g_nextAt - now + 999) / 1000 : 0);
}
static void roundButton(uint32_t id, int ic, float cx, float cy, float r, bool main, std::function<void()> act) {
    const bool f = wd(id, cx - r, cy - r, r * 2, r * 2, false, act);
    if (main) fade(cx - r, cy - r, r * 2, r * 2, kAccent, kAccent2, false, r);
    else rbox(cx - r, cy - r, r * 2, r * 2, kCard, r);
    if (f) ring(cx - r - 5, cy - r - 5, r * 2 + 10, r * 2 + 10, main ? kWhite : kAccent, r + 5, 3);
    icon(ic, cx - r * 0.55f, cy - r * 0.55f, r * 1.1f, kWhite);
}
static std::string openText(PS st) {  // une pub ouvre la vidéo : YouTube ne la donne qu'après quelques secondes
    const int n = st == PS::Resolving ? g_player->waitLeft() : 0;
    return n ? T("YouTube fait patienter : ") + std::to_string(n) + " s" : std::string(st == PS::Resolving ? T("Ouverture…") : T("Chargement…"));
}
static void drawPlay() {
    const PS st = g_player->state();
    const bool live = g_player->live() || (g_cur.live && st != PS::Playing), wait = st == PS::Resolving || st == PS::Buffering;
    rbox(0, 0, 512, 316, 0x000000FF);
    if (st == PS::Playing && g_outTo == OnPhone && g_vtex >= 0 && g_vserial && !g_mute) {
        drawImage(g_vtex, PX(0), PY(28), PW(512), PH(288), 1);
        drawRect(PX(0), PY(27), PW(1), PH(0.5f), 0x10101000u | (0x40 + (uint32_t)(g_vserial & 63)));  // change à chaque image, pour que ViceHook repeigne
        if (g_player->paused()) rbox(0, 28, 512, 288, 0x00000070), icon(IcPause, 226, 142, 60, kWhite);
    } else {
        pic(g_cur.thumb, 0, 28, 512, 288, 0, 0x14171DFF);
        rbox(0, 28, 512, 288, st == PS::Error ? 0x000000C8 : 0x00000090);
        if (wait) spinner(256, 160, 30), txtMid(openText(st), 256, 222, 18, kText, 1);
        else {
            icon(st == PS::Error ? IcClose : st == PS::Ended ? IcReplay : g_outTo == OnTv || g_outTo == OnGame ? IcTv : g_outTo == Radio ? IcRadio : IcPip, 232, 120, 48, kWhite);
            float ey = 198;
            if (st == PS::Error) for (auto& s : wrap(g_player->error(), 19, 1, 440, 3)) txtMid(s, 256, ey, 19, kText, 1), ey += 26;
            else txtMid(st == PS::Ended ? endText() : std::string(g_outTo == OnTv || g_outTo == OnGame ? T("Lecture sur la télé") : g_outTo == Full ? T("Lecture en plein écran") : g_outTo == Radio ? T("Mode radio : juste le son") : g_outTo == Land ? T("Lecture en paysage") : T("Lecture dans le coin de l'écran")), 256, 198, 19, kText, 1);
        }
    }
    scrubText(256, 172, 54);
    float y = 336;
    if (live) {
        const float lw = std::max(86.f, measure(T("DIRECT"), 15, 2) + 24);
        rbox(20, y, lw, 27, kRed, 7);
        txtMid(T("DIRECT"), 20 + lw / 2, y + 13.5f, 15, kWhite, 1, 2);
        txtMid(fit(g_cur.meta, 16, 0, 370), 120, y + 13.5f, 16, kGrey, 0, 0);
    } else {
        const double d = g_player->duration(), p = std::clamp(shownPos(), 0.0, std::max(d, 0.0));
        const float k = d > 0 ? (float)(p / d) : 0;
        const bool f = wd(5001, 20, y - 6, 472, 20, false, [] {}, [](int s) { g_player->seek(g_player->position() + s * 10); return true; });
        rbox(20, y + 2, 472, f ? 8 : 5, kLine, f ? 4 : 2.5f);
        if (k > 0.004f) fade(20, y + 2, 472 * k, f ? 8 : 5, kAccent, kAccent2, true, std::min(f ? 4.f : 2.5f, 236 * k));
        const float r = f ? 11 : 6;
        rbox(20 + 472 * k - r, y + (f ? 6 : 4.5f) - r, r * 2, r * 2, kWhite, r);
        txt(clockText(p), 20, y + 16, 15.5f, kGrey, 0, 0);
        txt(d > 0 ? clockText(d) : g_cur.len, 492, y + 16, 15.5f, kGrey, 2, 0);
    }
    const std::string t = g_player->title();
    y = 384;
    for (auto& l : wrap(t.empty() || g_cur.kind == 1 ? g_cur.title : t, 22, 1, 472, 2)) txt(l, 20, y, 22, kText), y += 29;
    const std::string login = g_cur.kind == 1 ? g_cur.id : g_cur.login;
    if (!login.empty()) {
        const bool cf = wd(5006, 12, 446, 410, 58, false, [login] { openChan(login); });
        if (cf) rbox(12, 446, 410, 58, 0x262C37FF, 29), ring(12, 446, 410, 58, kAccent, 29, 2.5f);
    }
    avatar(g_cur, 20, 452, 46);
    const std::string ch = g_cur.channel.empty() ? g_player->channel() : g_cur.channel;
    txtMid(fit(ch, 19, 1, 330), 80, live ? 475 : 465, 19, kText);
    if (!live) txtMid(fit(g_cur.meta, 15.5f, 0, 330), 80, 489, 15.5f, kGrey, 0, 0);
    const Vid cur = g_cur;
    const bool fav = isFav(cur);
    const bool hf = wd(5002, 440, 449, 52, 52, false, [cur, ch, t] { Vid v = cur; if (v.channel.empty()) v.channel = ch; if (v.kind != 1 && !t.empty()) v.title = t; toggleFav(v); });
    rbox(440, 449, 52, 52, kCard, 26);
    if (hf) ring(436, 445, 60, 60, kAccent, 30, 3);
    icon(fav ? IcHeartFull : IcHeart, 452, 461, 28, fav ? kAccent : kWhite);

    const bool again = st == PS::Error || st == PS::Ended;
    roundButton(5000, again ? IcReplay : g_player->paused() ? IcPlay : IcPause, 256, 570, 42, true, [again, cur] {
        if (again) playItem(cur);
        else g_player->setPaused(!g_player->paused());
    });
    if (!live) {
        roundButton(5003, canRestart() ? IcReplay : IcBack, 136, 570, 31, false, stepBack);
        roundButton(5004, IcFwd, 376, 570, 31, false, [] { g_player->seek(g_player->position() + 10); });
    }
    // où regarder
    y = 642;
    auto wideButton = [&](uint32_t id, int ic, const char* s, float x, float w, std::function<void()> act, bool on = false) {
        const bool f = wd(id, x, y, w, 54, false, act);
        if (on) fade(x, y, w, 54, kAccent, kAccent2, true, 16);
        else rbox(x, y, w, 54, f ? 0x2B313DFF : kCard, 16);
        if (f) ring(x, y, w, 54, on ? kWhite : kAccent, 16, 2.5f);
        const float tw = std::min(measure(s, 17.5f, 1), w - 56);
        icon(ic, x + (w - tw - 34) / 2, y + 15, 24, on ? kWhite : kGrey);
        txtFit(s, x + (w - tw - 34) / 2 + 34, y + 27, 17.5f, kText, 0, 1, tw + 1);
    };
    if (g_remote) {
        wideButton(5024, IcPhone, T("Regarder sur le téléphone"), 20, 308, [] { leaveTv(true); });
        wideButton(5025, IcRadio, T("Radio"), 338, 154, [] { leaveTv(true), setOut(Radio); });
        y = 720;
    } else {
    rbox(20, 642, 472, 64, kCard, 18);
    const char* n[3] = {T("Téléphone"), T("Télé"), T("Coin")};
    const int ics[3] = {IcPhone, IcTv, IcPip};
    for (int i = 0; i < 3; i++) {
        const float x = 26 + i * 154.f, w = 152;
        const bool f = wd(5010 + i, x, 648, w, 52, false, [i] { GameTv t; if (i == OnTv && tvNearby(t)) toTv(); else setOut((Out)i); });
        if ((int)g_outTo == i) fade(x, 648, w, 52, kAccent, kAccent2, true, 14);
        if (f) ring(x, 648, w, 52, (int)g_outTo == i ? kWhite : kAccent, 14, 2.5f);
        const float tw = std::min(measure(n[i], 17, 1), w - 52);
        icon(ics[i], x + (w - tw - 32) / 2, 662, 24, kWhite);
        txtFit(n[i], x + (w - tw - 32) / 2 + 32, 674, 17, kWhite, 0, 1, tw + 1);
    }
        y = 720;
    if (g_outTo == OnTv) wideButton(5020, IcFull, T("Voir de face"), 20, 231, focusTv), wideButton(5021, IcMove, T("Replacer"), 261, 231, startPlace), y += 66;
    wideButton(5022, IcCount, T("Paysage"), 20, 150, [] { setOut(Land); });
    wideButton(5023, IcFull, T("Plein écran"), 180, 162, [] { setOut(Full); });
    const bool radio = g_outTo == Radio;
    wideButton(5025, IcRadio, T("Radio"), 352, 140, [radio] { setOut(radio ? OnPhone : Radio); }, radio);
    y += 66;
    }
    const bool vf = wd(5030, 20, y, 306, 54, false, [] {}, [](int d) { g_set.volume = std::clamp(g_set.volume + d * 5, 0, 100), saveSettings(); return true; });
    rbox(20, y, 306, 54, vf ? 0x2B313DFF : kCard, 16);
    if (vf) ring(20, y, 306, 54, kAccent, 16, 2.5f);
    icon(IcVolume, 34, y + 14, 26, kGrey);
    rbox(74, y + 24, 190, 6, kLine, 3);
    if (g_set.volume) fade(74, y + 24, 1.9f * g_set.volume, 6, kAccent, kAccent2, true, std::min(3.f, 0.95f * g_set.volume));
    rbox(74 + 1.9f * g_set.volume - 9, y + 18, 18, 18, kWhite, 9);
    txtMid(std::to_string(g_set.volume), 314, y + 27, 18, kText, 2);
    wideButton(5041, IcClose, T("Arrêter"), 338, 154, [] { stopAll(), back(); });
    if (!g_queue.empty() && g_outTo != OnTv) {
        const Vid next = g_queue[0];
        txtMid(T("À suivre"), 24, 876, 16, kGrey, 0, 2);
        g_viewTop = 0, g_viewBottom = 1024;
        small(5050, next, 894, [] { if (!g_queue.empty()) playFrom(std::vector<Vid>(g_queue), 0); });
        if (g_fid == 5050 && GetTickCount64() - g_fidAt > 450) resolveAhead(next, qualityFor(next));
    }
}
// ---- Le format télé : 1280 x 720, vu depuis le canapé
static bool playingNow() { return g_player->state() != PS::Idle; }
static void subsOnly(const Vid& v, float x, float y) {  // Twitch la garde pour les abonnés de la chaîne
    if (v.kind != 3 || v.meta.rfind(T("Abonnés"), 0) != 0) return;
    rbox(x, y, 88, 26, 0x5B2FB5FF, 7);
    txtMid(T("ABONNÉS"), x + 44, y + 13, 14, kWhite, 1, 2);
}
static float gridCard(uint32_t id, const Vid& v, float x, float y, std::function<void()> act) {
    const float w = 352, h = 198;
    const bool f = wd(id, x, y, w, 304, true, std::move(act));
    if (y > g_viewBottom || y + 310 < g_viewTop) return 322;
    if (v.kind == 1 && !v.live) {  // une chaîne hors ligne : son visage
        fade(x, y, w, h, 0x232834FF, 0x171A22FF, false, 14);
        avatar(v, x + w / 2 - 50, y + h / 2 - 50, 100);
        badge(T("HORS LIGNE"), x + w - 10, y + h - 10, 0x000000A0);
    } else {
        pic(v.thumb, x, y, (int)w, (int)h, 14);
        if (v.live) {
            const std::string l = v.kind ? "LIVE" : T("DIRECT");
            const float lw = std::max(74.f, measure(l, 15, 2) + 20);
            rbox(x + 12, y + 12, lw, 26, kRed, 7);
            txtMid(l, x + 12 + lw / 2, y + 25, 15, kWhite, 1, 2);
        } else if (!v.len.empty()) badge(v.len, x + w - 10, y + h - (resumeAt(v) > 0 ? 16 : 10), 0x000000C8);
        if (v.kind == 5) rbox(x + w / 2 - 34, y + h / 2 - 34, 68, 68, 0x000000A0, 34), icon(IcPlay, x + w / 2 - 20, y + h / 2 - 20, 40, kWhite);
        progress(v, x, y + h - 9, w);
        subsOnly(v, x + 12, y + 12);
    }
    if (f) ring(x - 6, y - 6, w + 12, h + 12, kAccent, 19, 4);
    float tx = x, tw = w;
    if (v.kind != 1 || v.live) if (!v.avatar.empty()) avatar(v, x, y + h + 12, 40), tx += 52, tw -= 52;
    float ty = y + h + 6;
    if (v.kind == 1 && !v.live) txt(fit(v.channel, 20, 1, tw), tx, ty, 20, f ? kWhite : kText), ty += 27;
    else for (auto& s : wrap(v.title, 19, 1, tw, 2)) txt(s, tx, ty, 19, f ? kWhite : kText), ty += 25;
    if (v.kind != 1 || v.live) txt(fit(v.channel, 16, 1, tw), tx, ty + 1, 16, kGrey), ty += 22;
    txt(fit(v.meta, 15.5f, 0, tw), tx, ty + 1, 15.5f, kDim, 0, 0);
    return 322;
}
static void rail() {
    rbox(0, 0, 104, 720, kBar);
    rbox(103, 0, 1, 720, kLine);
    logo(26, 26, 52);
    const char* names[kTabs] = {"YouTube", "Twitch", T("Mes vidéos"), "Web", T("Réglages")};
    const int ics[kTabs] = {IcVideo, IcLive, IcHeart, IcGlobe, IcGear};
    for (int i = 0; i < kTabs; i++) {
        const float y = 106 + i * 81.f;
        const bool f = wd(1400 + i, 10, y, 84, 74, false, [i] { tabTo((Tab)i); }), on = g_page == Chan ? i == TabTw : g_tab == i && (g_page == Tabs || g_page == Plist);
        if (f || on) rbox(10, y, 84, 74, f ? 0x2B313DFF : 0x1D212AFF, 18);
        if (f) ring(10, y, 84, 74, kAccent, 18, 3);
        icon(on && i == 2 ? IcHeartFull : ics[i], 36, y + 11, 32, on ? kAccent : f ? kText : kGrey);
        txtFit(names[i], 52, y + 57, 14.5f, on ? kAccent : f ? kText : kGrey, 1, 1, 80);
    }
    if (playingNow()) {
        const bool q = wd(1302, 10, 524, 84, 82, false, [] { stopAll(), g_fid = 0, note(T("Vidéo arrêtée"), 1800); });
        rbox(10, 524, 84, 82, q ? 0x2B313DFF : kCard, 18);
        if (q) ring(10, 524, 84, 82, kAccent, 18, 3);
        icon(IcClose, 37, 538, 30, q ? kText : kGrey);
        txtFit(T("Quitter"), 52, 587, 14.5f, q ? kText : kGrey, 1, 1, 80);
        const bool f = wd(1300, 10, 616, 84, 82, false, [] { go(Play, 5000); });
        fade(10, 616, 84, 82, kAccent, kAccent2, false, 18);
        if (f) ring(6, 612, 92, 90, kWhite, 22, 3);
        icon(IcPlay, 35, 630, 34, kWhite);
        txtFit(T("Lecture"), 52, 679, 14.5f, kWhite, 1, 1, 80);
        rbox(74, 611, 24, 24, kWhite, 12), txtMid("Y", 86, 623, 14, kAccent, 1, 2);
    }
}
static void bigPill(uint32_t id, const std::string& s, uint32_t c, bool erase, bool twitch) {
    const bool f = wd(id, 136, 26, 560, 52, false, [twitch] { typing(twitch); });
    rbox(136, 26, 560, 52, f ? 0x2B313DFF : kCard, 26);
    if (f) ring(136, 26, 560, 52, kAccent, 26, 3);
    icon(IcSearch, 156, 39, 26, kGrey);
    txtMid(fit(s, 21, 1, 440), 196, 52, 21, c);
    if (erase) icon(IcClose, 652, 41, 22, kGrey);
    txtFit(g_set.keyName + T(" : rendre la main     Garder appuyée : tout arrêter"), 1240, 52, 16, kDim, 2, 0, 520);
}
static void drawWeb();
static void bigTabs() {
    rail();
    g_viewBottom = 720;
    if (g_tab == TabYt) {
        if (!g_query.empty()) bigPill(1000, g_query, kText, true, false), chips(1150, {T("Vidéos"), T("Playlists")}, g_ytKind, 136, 94, [](int i) { g_ytKind = i; }), g_viewTop = 142;
        else bigPill(1000, T("Rechercher une vidéo"), kGrey, false, false), chips(1100, ytChips(), g_chip, 136, 94, [](int i) { g_chip = i; }), g_viewTop = 142;
        cards(ytFeed(), 2000);
    } else if (g_tab == TabTw) {
        bigPill(1200, T("Chercher une chaîne"), kGrey, false, true);
        chips(1250, {T("En direct"), T("Toutes les chaînes")}, g_twChip, 136, 94, [](int i) { g_twChip = i; });
        g_viewTop = 142;
        if (!g_twChip) cards(feed("tw", 90000, twitchTop), 2000);
        else {
            const std::vector<Vid> v = chanList();
            list(v, 4500, [v](size_t i) { openChan(v[i].id); });
            if (v.empty()) spinner(688, 400, 26, kAccent);
        }
    } else if (g_tab == TabFav) {
        txtMid(T("Mes vidéos"), 136, 52, 32, kText, 0, 2);
        mineTop();
        g_viewTop = 142;
        const std::vector<Vid> v = favList();
        list(v, 4000, [](size_t i) { openMine(i); });
        if (v.empty()) mineEmpty(688, 270);
    } else if (g_tab == TabWeb) drawWeb();
    else g_sx = 136, g_sw = 760, drawSet(), g_sx = 20, g_sw = 472;
}
static void bigType() {
    rail();
    rbox(136, 26, 1104, 62, kCard, 31);
    ring(136, 26, 1104, 62, kAccent, 31, 3);
    icon(g_typeWeb ? IcGlobe : g_typeTw ? IcLive : IcSearch, 158, 44, 26, kGrey);
    typedText(200, 57, 26, 960);
    if (g_text.empty()) txtMid(typeHint() ? typeHint() : g_typeTw ? T("Nom de la chaîne Twitch, en direct ou pas") : T("Rechercher sur YouTube"), 204, 57, 23, kDim, 0, 0);
    bool old = false;
    std::vector<std::string> v = proposals(old);
    if (v.size() > 8) v.resize(8);
    for (size_t i = 0; i < v.size(); i++) {
        const std::string w = v[i];
        const float y = 112 + i * 72.f;
        const bool f = wd(3100 + (uint32_t)i, 846, y, 394, 62, false, [w] { submit(w); });
        rbox(846, y, 394, 62, f ? 0x2B313DFF : kCard, 16);
        if (f) ring(846, y, 394, 62, kAccent, 16, 3);
        icon(g_typeWeb ? IcGlobe : old ? IcReplay : g_typeTw ? IcLive : IcSearch, 866, y + 18, 26, kDim);
        txtMid(fit(w, 20, 1, 310), 908, y + 31, 20, kText);
    }
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < (int)keyRows()[r].size(); c++) {
            const float step = 690.f / std::max<size_t>(keyRows()[r].size(), 10), w = step - 7, x = 136 + c * step, y = 130 + r * 96.f;
            const std::string ch = keyRows()[r][c];
            const bool f = wd(r == 1 && c == 0 ? 3000 : 3200 + r * 16 + c, x, y, w, 86, false, [ch] { if (g_text.size() < textMax()) g_text += ch, suggestSoon(); });
            rbox(x, y, w, 86, f ? kAccent : kLine, 13);
            txtMid(ch, x + w / 2, y + 42, 32, kWhite, 1);
        }
    struct { const char* t; int ic; float x, w; } k[4] = {{"", IcDown, 136, 131}, {T("espace"), -1, 274, twoAlphabets() ? 160.f : 269.f}, {"", IcErase, 550, 131}, {"OK", -1, 688, 131}};
    for (int i = 0; i < 4; i++) {
        const bool f = wd(3300 + i, k[i].x, 514, k[i].w, 86, false, [i] {
            if (i == 0) back();
            else if (i == 1) g_text += ' ', suggestSoon();
            else if (i == 2) eraseLetter(), suggestSoon();
            else submit(g_text);
        });
        if (i == 3) fade(k[i].x, 514, k[i].w, 86, kAccent, kAccent2, true, 13);
        else rbox(k[i].x, 514, k[i].w, 86, f ? kAccent : kLine, 13);
        if (f && i == 3) ring(k[i].x, 514, k[i].w, 86, kWhite, 13, 4);
        if (k[i].ic >= 0) icon(k[i].ic, k[i].x + k[i].w / 2 - 18, 539, 36, kWhite);
        else txtFit(k[i].t, k[i].x + k[i].w / 2, 556, i == 3 ? 28 : 22, kWhite, 1, 1, k[i].w - 16);
    }
    if (twoAlphabets()) {
        const bool f = wd(3310, 441, 514, 102, 86, false, [] { if (g_typeWeb) g_layer = (g_layer + 1) % layers(); else g_latin = !g_latin; });
        rbox(441, 514, 102, 86, f ? kAccent : kLine, 13), txtMid(g_typeWeb ? layerName() : g_latin ? "АБВ" : "ABC", 492, 556, 24, kWhite, 1);
    }
}
static bool running() { const PS st = g_player->state(); return st == PS::Playing || st == PS::Buffering || st == PS::Resolving; }
static void say(const std::string& s) { if (g_on) note(s, 1800); else showNotification((T("ViceTV : ") + s).c_str()); }
static void pauseFlip() {
    if (g_player->state() != PS::Playing) return;
    g_player->setPaused(!g_player->paused()), g_ctlAt = GetTickCount64(), g_dirty = true;
    say(g_player->paused() ? T("Pause") : T("Lecture"));
}
static bool controlsUp() {  // les boutons du lecteur s'effacent tout seuls
    return g_player->state() != PS::Playing || g_player->paused() || GetTickCount64() - g_ctlAt < 4500 || g_scrub >= 0;
}
static void bigPlay() {
    const PS st = g_player->state();
    const bool wait = st == PS::Resolving || st == PS::Buffering, live = g_player->live() || (g_cur.live && st != PS::Playing);
    if (st != PS::Playing) {
        pic(g_cur.thumb, 0, 0, 1280, 720, 0, 0x0B0D11FF);
        rbox(0, 0, 1280, 720, st == PS::Error || st == PS::Ended ? 0x000000D0 : 0x00000098);
        if (wait) spinner(640, 330, 44), txtMid(openText(st), 640, 416, 23, kText, 1);
        else icon(st == PS::Error ? IcClose : IcReplay, 604, 280, 72, kWhite), txtMid(st == PS::Error ? g_player->error() : endText(), 640, 392, 25, kText, 1);
    }
    if (!controlsUp()) return;
    scrubText(640, 330, 84);
    const bool full = g_tvOn ? g_tvFull : g_outTo == Full;
    if (st == PS::Playing) fade(0, 0, 1280, 170, 0x000000C0, 0x00000000, false), fade(0, 430, 1280, 290, 0x00000000, 0x000000E0, false);
    const std::string t = g_player->title(), login = g_cur.kind == 1 ? g_cur.id : g_cur.login;
    avatar(g_cur, 40, 34, 64);
    txtMid(fit(t.empty() || g_cur.kind == 1 ? g_cur.title : t, 28, 1, 1080), 124, 52, 28, kWhite);
    txtMid(fit((g_cur.channel.empty() ? g_player->channel() : g_cur.channel) + (g_cur.meta.empty() ? "" : "   ·   " + g_cur.meta), 19, 0, 1080), 124, 84, 19, 0xD5D9E2FF, 0, 0);
    if (live) {
        const float lw = std::max(96.f, measure(T("DIRECT"), 17, 2) + 28);
        rbox(40, 556, lw, 32, kRed, 8);
        txtMid(T("DIRECT"), 40 + lw / 2, 572, 17, kWhite, 1, 2);
    } else {
        const double d = g_player->duration(), p = std::clamp(shownPos(), 0.0, std::max(d, 0.0));
        const float k = d > 0 ? (float)(p / d) : 0;
        const bool f = wd(5001, 40, 558, 1200, 26, false, [] {}, [](int s) { g_player->seek(g_player->position() + s * (g_player->duration() > 3600 ? 60 : 10)); return true; });
        rbox(40, 567, 1200, f ? 10 : 6, 0xFFFFFF50, f ? 5 : 3);
        if (k > 0.002f) fade(40, 567, 1200 * k, f ? 10 : 6, kAccent, kAccent2, true, std::min(f ? 5.f : 3.f, 600 * k));
        const float r = f ? 14 : 8;
        rbox(40 + 1200 * k - r, (f ? 572 : 570) - r, r * 2, r * 2, kWhite, r);
        txtMid(clockText(p), 40, 540, 18, kText), txtMid(d > 0 ? clockText(d) : g_cur.len, 1240, 540, 18, kText, 2);
    }
    const bool again = st == PS::Error || st == PS::Ended;
    const Vid cur = g_cur;
    float x = 78;
    auto button = [&](uint32_t id, int ic, bool main, std::function<void()> act) { roundButton(id, ic, x, 646, main ? 38 : 31, main, std::move(act)), x += main ? 92 : 80; };
    button(5000, again ? IcReplay : g_player->paused() ? IcPlay : IcPause, true, [again, cur] { if (again) playItem(cur); else g_player->setPaused(!g_player->paused()); });
    if (!live) button(5003, canRestart() ? IcReplay : IcBack, false, stepBack), button(5004, IcFwd, false, [] { g_player->seek(g_player->position() + 10); });
    button(5002, isFav(cur) ? IcHeartFull : IcHeart, false, [cur] { toggleFav(cur); });
    button(5060, full && !g_tvOn ? IcCount : full ? IcDown : IcFull, false, [] { if (g_tvOn) g_tvFull = !g_tvFull; else setOut(g_outTo == Full ? Land : Full); });
    auto wide = [&](uint32_t id, int ic, const std::string& s, std::function<void()> act) {
        const float tw = measure(s, 18, 1), w = tw + 68;
        const bool f = wd(id, x - 31, 618, w, 56, false, std::move(act));
        rbox(x - 31, 618, w, 56, f ? 0x2B313DFF : kCard, 28);
        if (f) ring(x - 35, 614, w + 8, 64, kAccent, 32, 3);
        icon(ic, x - 13, 633, 26, kWhite);
        txtMid(s, x + 21, 646, 18, kText);
        x += w + 14;
    };
    if (!login.empty()) wide(5006, IcLive, T("Chaîne"), [login] { openChan(login); });
    if (!g_queue.empty()) wide(5050, IcPlay, T("Suivante"), [] { if (!g_queue.empty()) openFrom(std::vector<Vid>(g_queue), 0); });
    wide(5041, IcClose, T("Arrêter"), [] { stopAll(), back(); });
    const bool vf = wd(5030, 960, 618, 280, 56, false, [] {}, [](int d) { g_set.volume = std::clamp(g_set.volume + d * 5, 0, 100), saveSettings(); return true; });
    rbox(960, 618, 280, 56, vf ? 0x2B313DFF : kCard, 28);
    if (vf) ring(956, 614, 288, 64, kAccent, 32, 3);
    icon(IcVolume, 978, 633, 26, kGrey);
    rbox(1016, 643, 150, 6, kLine, 3);
    if (g_set.volume) fade(1016, 643, 1.5f * g_set.volume, 6, kAccent, kAccent2, true, std::min(3.f, 0.75f * g_set.volume));
    rbox(1016 + 1.5f * g_set.volume - 9, 637, 18, 18, kWhite, 9);
    txtMid(std::to_string(g_set.volume), 1222, 646, 18, kText, 2);
    const std::string k = g_set.keyName;
    txtMid(g_tvOn ? std::string(g_tvFull ? T("Retour ou F : revenir à la télé     ") : T("Retour : la liste     F : plein écran     ")) + k + T(" : rendre la main, la vidéo continue     ") + k + T(" gardée : tout arrêter")
                  : g_outTo == Full ? T("Retour : le téléphone     F : paysage     ") + k + T(" : fermer") : T("Retour : le téléphone     F : plein écran     ") + k + T(" : jouer en regardant     ") + k + T(" gardée : tout arrêter"), 640, 700, 15, 0xC3C8D2FF, 1, 0);
}
static void fixPage() {  // pour poser les bords de l'image pile sur ceux de l'écran
    rbox(0, 0, 1280, 720, 0x12151BFF);
    for (int i = 1; i < 16; i++) rbox(i * 80.f, 0, 1, 720, kLine);
    for (int i = 1; i < 9; i++) rbox(0, i * 80.f, 1280, 1, kLine);
    ring(0, 0, 1280, 720, kAccent, 0, 10);
    logo(580, 150, 120);
    txtMid(T("Colle le cadre rose aux bords de l'écran"), 640, 330, 34, kWhite, 1, 2);
    txtMid(T("Flèches : déplacer"), 640, 396, 25, kText, 1);
    txtMid(T("P et M, ou RB et LB : agrandir, réduire"), 640, 436, 25, kText, 1);
    txtMid(T("O et L, ou Y et X : seulement la hauteur"), 640, 476, 25, kText, 1);
    txtMid(T("Entrée ou A : c'est bon, gardé pour toutes les télés de ce modèle"), 640, 536, 25, kAccent, 1);
}
// ---- Le petit navigateur : l'écran. Le travail se fait dans web.cpp
static WebInfo g_web;               // relu à chaque image, tant que l'onglet est devant
static bool g_webCur = false;       // un curseur libre, pour ce que la croix n'atteint pas
static float g_curX = 0.5f, g_curY = 0.4f;
static bool webOpened() { return g_page == Tabs && g_tab == TabWeb && !g_web.home; }
static bool webEditing() { return g_on && webOpened() && g_fid == 7000 && g_web.edit && g_web.dialog.empty(); }
static void webType(int what) {     // 1 : une adresse, 2 : le champ choisi dans la page
    g_typeWeb = what, g_typeTw = false, g_layer = 0;
    g_typeSecret = what == 2 && g_web.secret, g_typeSend = what == 2 && g_web.solo;
    g_text = what == 2 ? g_web.value : "";
    go(Type, 3000);
}
static void webGo(const std::string& url) { g_webCur = false, g_fid = 0, g_wantId = 7000, webOpen(url), g_web = webInfo(), g_dirty = true; }
static void webSubmit(const std::string& s) {
    const int what = g_typeWeb;
    if (what == 1 && trim(s).empty()) return;
    goBack();
    if (what == 1) return webGo(webAddress(s, g_set.search));
    webText(s, true, g_typeSend), g_text.clear();
    g_wantId = 7000;
}
static bool webStep(int dx, int dy) {  // la croix, dans la page. Faux : elle sort de la page
    if (!webOpened() || !g_web.error.empty()) return false;
    if (g_webCur) return true;         // webFrame() fait glisser le curseur
    webMove(dx, dy);
    return true;
}
static bool webLeave() {               // B : la page d'avant
    if (!webOpened()) return false;
    if (g_webCur) g_webCur = false;
    else if (!g_web.on) webHome(), g_web = webInfo();
    else webBack();
    return true;
}
static void saveSites() {
    std::string s;
    for (auto& i : g_sites) s += i + "\r\n";
    writeAll(g_paths.dir + L"\\sites.txt", s);
}
static std::string hostOf(const std::string& u) {
    const size_t a = u.find("://");
    if (a == std::string::npos) return "";
    std::string h = u.substr(a + 3);
    h = h.substr(0, h.find_first_of("/?#"));
    return h.rfind("www.", 0) == 0 ? h.substr(4) : h;
}
static void webErased() { webErase(), g_sites.clear(), saveSites(), g_web = webInfo(), g_fid = 0, note(T("Sites et connexions effacés")); }
static void webBar(float x, float y, float w) {  // l'adresse, recharger
    const float h = g_big ? 48.f : 42.f, z = g_big ? 20.f : 18.f, pw = w - h - 8;
    const bool f = wd(7001, x, y, pw, h, false, [] { webType(1); });
    rbox(x, y, pw, h, f ? 0x2B313DFF : kCard, h / 2);
    if (f) ring(x, y, pw, h, kAccent, h / 2, 2.5f);
    if (g_web.loading) spinner(x + h / 2 + 2, y + h / 2, 10, kAccent);
    else icon(IcGlobe, x + h / 2 - 9, y + h / 2 - 11, 22, kGrey);
    const std::string host = hostOf(g_web.url);
    txtMid(fit(!webIsSearch(host) || g_web.title.empty() || g_web.title.rfind("http", 0) == 0 ? host : g_web.title, z, 1, pw - h - 30), x + h + 6, y + h / 2, z, kText);
    const bool r = wd(7002, x + w - h, y, h, h, false, [] { webGo(g_web.url); });
    rbox(x + w - h, y, h, h, r ? 0x2B313DFF : kCard, h / 2);
    if (r) ring(x + w - h, y, h, h, kAccent, h / 2, 2.5f);
    icon(IcReplay, x + w - h / 2 - 11, y + h / 2 - 11, 22, kGrey);
}
static void webStart() {  // la page de départ : les derniers sites, et quelques idées
    const bool b = g_big;
    if (b) {
        const bool f = wd(7001, 136, 26, 1104, 52, false, [] { webType(1); });
        rbox(136, 26, 1104, 52, f ? 0x2B313DFF : kCard, 26);
        if (f) ring(136, 26, 1104, 52, kAccent, 26, 3);
        icon(IcGlobe, 156, 39, 26, kGrey), txtMid(T("Adresse ou recherche"), 196, 52, 21, kGrey);
    } else header("Web"), pill(7001, T("Adresse ou recherche"), kGrey, false, [] { webType(1); });
    const std::string wiki = std::string(kLangs[g_lang].code).substr(0, 2) + ".wikipedia.org";
    const std::vector<std::pair<std::string, std::string>> ideas = {{kSearch[g_set.search].name, kSearch[g_set.search].site}, {"Wikipedia", wiki}, {"Reddit", "www.reddit.com"}, {"GTA 6 Mods", "gta6-mods.fr"}};
    float y = b ? 110 : 158;
    auto row = [&](uint32_t id, const std::string& s, const std::string& url, float x, float w, float h) {
        const bool f = wd(id, x, y, w, h - 6, false, [url] { webGo(webAddress(url, g_set.search)); });
        rbox(x, y, w, h - 6, f ? 0x262C37FF : kCard, 14);
        if (f) ring(x, y, w, h - 6, kAccent, 14, 2.5f);
        icon(IcGlobe, x + 16, y + (h - 6) / 2 - 12, 24, f ? kText : kDim);
        txtMid(fit(s, b ? 21.f : 19.f, 1, w - 70), x + 54, y + (h - 6) / 2, b ? 21.f : 19.f, kText);
        y += h;
    };
    const float x = b ? 136.f : 20.f, w = b ? 540.f : 472.f, h = b ? 62.f : 54.f;
    if (!g_sites.empty()) {
        txtMid(T("Récents"), x + 6, y + 10, 17, kDim, 0, 2), y += 30;
        for (size_t i = 0; i < g_sites.size() && i < (b ? 8 : 5); i++) row(7100 + (uint32_t)i, g_sites[i], g_sites[i], x, w, h);
        y += 10;
    }
    if (b && !g_sites.empty()) y = 110;
    const float x2 = b && !g_sites.empty() ? 700.f : x;
    txtMid(T("Idées"), x2 + 6, y + 10, 17, kDim, 0, 2), y += 30;
    for (size_t i = 0; i < ideas.size(); i++) row(7200 + (uint32_t)i, ideas[i].first, ideas[i].second, x2, w, h);
    if (g_sites.empty()) return;
    y += 10;
    const float tw = measure(T("Tout effacer"), 17, 1) + 40;
    const bool f = wd(7300, x2, y, tw, 42, false, webErased);
    rbox(x2, y, tw, 42, f ? 0x2B313DFF : kCard, 21);
    if (f) ring(x2, y, tw, 42, kAccent, 21, 2.5f);
    txtMid(T("Tout effacer"), x2 + tw / 2, y + 21, 17, f ? kText : kGrey, 1);
}
static void drawWeb() {
    g_viewTop = 0;
    if (g_web.home) return webStart();
    const bool b = g_big;
    const float x = b ? 104.f : 0.f, y = b ? 84.f : 100.f, w = b ? 1176.f : 512.f, h = b ? 636.f : g_viewBottom - 100;
    webBar(b ? 120.f : 14.f, b ? 18.f : 26.f, b ? 700.f : 484.f);
    const char* tip = g_webCur ? T("Croix : curseur   A : cliquer   X : fini") : g_web.edit || g_web.frame ? T("A : ouvrir   Y : écrire   X : curseur   B : retour") : T("A : ouvrir   X : curseur   B : retour");
    if (b) txtFit(tip, 1256, 42, 16, kDim, 2, 0, 420);
    else txtFit(tip, 256, 84, 14.5f, kDim, 1, 0, 480);
    const bool f = wd(7000, x, y, w, h, false, [] {
        if (!g_web.error.empty()) return webGo(g_web.url);
        if (g_webCur) webClickAt(g_curX, g_curY); else webClick();
    });
    const auto p = webPicture();
    static std::shared_ptr<const Bits> shown;  // gardée jusqu'à la suivante : deux images n'ont jamais la même adresse
    if (!g_web.error.empty()) {
        rbox(x, y, w, h, kBg);
        icon(IcGlobe, x + w / 2 - 32, y + h / 2 - 110, 64, kLine);
        float ty = y + h / 2 - 20;
        for (auto& s : wrap(g_web.error, 22, 1, w - 60, 3)) txtMid(s, x + w / 2, ty, 22, kText, 1), ty += 30;
        const float bw = measure(T("Réessayer"), 19, 1) + 60;
        fade(x + w / 2 - bw / 2, ty + 14, bw, 50, kAccent, kAccent2, true, 25);
        if (f) ring(x + w / 2 - bw / 2 - 4, ty + 10, bw + 8, 58, kWhite, 29, 3);
        txtMid(T("Réessayer"), x + w / 2, ty + 39, 19, kWhite, 1);
    } else if (!p) spinner(x + w / 2, y + h / 2, 26, kAccent);
    else if (!g_mute) {
        shown = p;
        if (b) bits(p, x, y, w, h);
        else {
            static std::map<int, std::pair<int, uint64_t>> tex;  // une par hauteur de vue
            auto& t = tex.emplace(p->w << 12 | p->h, std::make_pair(-1, 0ull)).first->second;
            if (t.first < 0) t.first = createTextureFromPixels(p->px.data(), p->w, p->h), t.second = g_web.serial;
            else if (t.second != g_web.serial) setTexturePixels(t.first, p->px.data(), p->w, p->h), t.second = g_web.serial;
            if (t.first >= 0) drawImage(t.first, PX(x), PY(y), PW(w), PH(h), 1);
        }
    }
    if (p && f && g_web.error.empty()) {
        clipOn(x, y, w, h);
        if (g_webCur) {
            const float cx = x + g_curX * w, cy = y + g_curY * h;
            rbox(cx - 13, cy - 13, 26, 26, 0x000000A0, 13), ring(cx - 13, cy - 13, 26, 26, kWhite, 13, 3), rbox(cx - 4, cy - 4, 8, 8, kAccent, 4);
        } else if (g_web.sel) {
            const float a = x + g_web.x * w - 4, c = y + g_web.y * h - 4, cw = g_web.w * w + 8, ch = g_web.h * h + 8;
            ring(a, c, cw, ch, kAccent, std::min(9.f, ch / 2), 3.5f);
        }
        clipOff();
    }
    if (!g_web.dialog.empty()) {
        const float bw = std::min(w - 40, 620.f), bx = x + (w - bw) / 2;
        const auto& l = wrap(g_web.dialog, 19, 1, bw - 50, 6);
        const float bh = l.size() * 27 + 92, by = y + (h - bh) / 2;
        rbox(x, y, w, h, 0x00000098), rbox(bx, by, bw, bh, kCard, 20);
        float ty = by + 24;
        for (auto& s : l) txt(s, bx + 25, ty, 19, kText), ty += 27;
        txtMid(g_web.ask ? std::string("A : ") + "OK     B : " + T("Retour") : "A : OK", bx + bw / 2, by + bh - 30, 18, kAccent, 1);
    }
}
static void drawPage() {
    g_wd.clear();
    if (g_big) {
        if (g_fix) return fixPage();
        if (g_page != Play) rbox(0, 0, 1280, 720, kBg);
        if (g_page == Tabs) bigTabs();
        else if (g_page == Type) bigType();
        else if (g_page == Chan) rail(), g_viewBottom = 720, drawChan();
        else if (g_page == Plist) rail(), g_viewBottom = 720, drawList();
        else bigPlay();
    } else {
        rbox(0, 0, 512, 1024, kBg);
        g_viewBottom = playingNow() ? 850.f : 928.f;
        if (g_page == Tabs) {
            if (g_tab == TabYt) drawYt();
            else if (g_tab == TabTw) drawTw();
            else if (g_tab == TabFav) drawFav();
            else if (g_tab == TabWeb) drawWeb();
            else drawSet();
            bottomBar();
        } else if (g_page == Type) drawType();
        else if (g_page == Chan) drawChan(), bottomBar();
        else if (g_page == Plist) drawList(), bottomBar();
        else drawPlay();
    }
    if (GetTickCount64() < g_noteEnd) {
        const float cx = g_big ? 640.f : 256.f, y = g_big ? 480.f : 866.f, z = g_big ? 22.f : 18.f, w = std::min(g_big ? 900.f : 472.f, measure(g_note, z, 1) + 48);
        rbox(cx - w / 2, y, w, z + 30, 0x343B48FF, z / 2 + 15);
        txtMid(fit(g_note, z, 1, w - 30), cx, y + z / 2 + 15, z, kWhite, 1);
    }
}
static void choose() {  // la sélection : celle voulue, sinon la première de la page (la liste avant la barre du bas)
    bool there = false;
    for (auto& w : g_wd) there |= w.id == g_fid;
    const bool late = there && g_auto && g_fid < 2000;  // la liste vient d'arriver
    if ((!there || late) && !g_wd.empty()) {
        const Wd* pick = nullptr;
        for (auto& w : g_wd) if (w.id == g_wantId) pick = &w;
        if (!pick) for (auto& w : g_wd) if ((w.scroll && w.id != 5050) || w.id == 2800 || w.id == 7000 || (w.id >= 6000 && w.id < 7000) || w.id == 3000 || w.id == 5000) { pick = &w; break; }
        if (!pick) for (auto& w : g_wd) if (w.id == 2850 || w.id == 7001) pick = &w;
        if (pick) focusOn(pick->id);
        else if (!there) focusOn(g_wd[0].id);
    }
}
static void drawApp() {  // la sélection est choisie avant de dessiner : le cadre rose est là dès la première image
    if (!g_fid || (g_auto && g_fid < 2000)) g_mute = true, drawPage(), choose(), g_mute = false;
    const uint32_t was = g_fid;
    drawPage(), choose();
    if (g_fid != was) g_dirty = true;
}

enum { PUp = 0xCB, PDown, PLeft, PRight, PA = 0xC3, PB, PX_, PY_, PRB, PLB };
static void placeKey(DWORD k) {
    if (k == VK_UP || k == PUp) g_aimDy += 0.02f;
    else if (k == VK_DOWN || k == PDown) g_aimDy -= 0.02f;
    else if (k == VK_LEFT || k == PLeft) g_aimDx -= 0.02f;
    else if (k == VK_RIGHT || k == PRight) g_aimDx += 0.02f;
    else if (k == 'P' || k == VK_ADD || k == PRB) g_aimScale = std::min(6.f, g_aimScale * 1.04f);
    else if (k == 'M' || k == VK_SUBTRACT || k == PLB) g_aimScale = std::max(0.2f, g_aimScale / 1.04f);
    else if (k == VK_RETURN || k == PA) {
        if (!g_aimOk) return showNotification(T("ViceTV : vise une télé ou un mur"));
        g_tvs.erase(std::remove_if(g_tvs.begin(), g_tvs.end(), [](const Tv& t) { return len(t.c - g_aim.c) < 0.8f; }), g_tvs.end());
        g_tvs.push_back(g_aim), g_tv = (int)g_tvs.size() - 1;
        saveTvs();
        tvLog("télé posée en %.2f %.2f %.2f, %.2f x %.2f m, %s", g_aim.c.x, g_aim.c.y, g_aim.c.z, g_aim.w, g_aim.h, g_aimAuto ? "objet reconnu" : "à la main");
        g_place = false, own(false);
        showNotification((T("ViceTV : image posée. ") + g_set.keyName + T(" pour l'appli")).c_str());
    } else if (k == VK_BACK || k == VK_ESCAPE || k == PB) {
        g_place = false, own(false);
        if (g_tv < 0) g_outTo = InCorner;
    }
}

static void accept() {
    for (auto& w : g_wd) if (w.id == g_fid) { auto f = w.go; if (f) f(); return; }
}
static void enterTv(const GameTv& tv), saveAdj(), placeScreen();
static bool tvAhead(GameTv& tv);
static void fixKey(DWORD k) {
    Adj& a = g_adj[g_liveModel];
    if (k == VK_UP || k == PUp) a.dy += 0.005f;
    else if (k == VK_DOWN || k == PDown) a.dy -= 0.005f;
    else if (k == VK_LEFT || k == PLeft) a.dx -= 0.005f;
    else if (k == VK_RIGHT || k == PRight) a.dx += 0.005f;
    else if (k == 'P' || k == VK_ADD || k == PRB) a.s *= 1.01f;
    else if (k == 'M' || k == VK_SUBTRACT || k == PLB) a.s /= 1.01f;
    else if (k == 'O' || k == PY_) a.sy *= 1.01f;
    else if (k == 'L' || k == PX_) a.sy /= 1.01f;
    else if (k == VK_RETURN || k == PA || k == VK_BACK || k == VK_ESCAPE || k == PB) g_fix = false, saveAdj(), note(T("Image réglée pour ce modèle de télé"));
    placeScreen();
}
// Les touches arrivent hors du fil des scripts, où le jeu refuse nos appels : on les range, tick() les traite.
struct KeyEv { DWORD k; bool was, alt, ctrl; std::string text; };
static std::mutex* g_kmx;
static std::vector<KeyEv> g_keys;
static std::atomic<ULONGLONG> g_heldAt{0}, g_padAt{0};
static std::atomic<DWORD> g_held{0};       // la flèche ou le bouton gardé appuyé
static std::atomic<ULONGLONG> g_heldFrom{0};
static std::atomic<bool> g_yDown{false}, g_bDown{false};
static std::atomic<int> g_padDid{0};  // LB et RB ensemble : 1 relâchées vite
static void onKey(DWORD k, WORD, BYTE, BOOL, BOOL alt, BOOL was, BOOL up) {
    if (k == (DWORD)g_set.key) { if (up) g_heldAt = 0; else if (!was && k >= VK_F1 && k <= VK_F12) g_heldAt = GetTickCount64(); }
    if (k == PLB || k == PRB) {
        static bool lb = false, rb = false;
        (k == PLB ? lb : rb) = !up;
        if (lb && rb) { if (!g_padAt) g_padAt = GetTickCount64(); }
        else if (const ULONGLONG t = g_padAt.exchange(0); t && GetTickCount64() - t < 700) g_padDid = 1;
    }
    const bool dir = (k >= VK_LEFT && k <= VK_DOWN) || (k >= PUp && k <= PRight) || k == PA || k == VK_RETURN;
    if (dir && !up && !was) g_heldFrom = GetTickCount64(), g_held = k;
    else if (up && k == g_held) g_held = 0;
    if (k == PY_) g_yDown = !up;
    if (k == PB) g_bDown = !up;
    if (up) return;
    if (!was) tvWatchKey(k);
    KeyEv e{k, was != 0, alt != 0, (GetKeyState(VK_CONTROL) & 0x8000) != 0, ""};
    if (k < 0xC3 || k > 0xDA) {
        char b[16];
        const int n = keyToText(k, b, sizeof(b));
        if (n > 0 && n < (int)sizeof(b) && (unsigned char)b[0] >= ' ') e.text.assign(b, n);
    }
    std::lock_guard<std::mutex> l(*g_kmx);
    if (g_keys.size() < 64) g_keys.push_back(e);
}
static bool g_bTap = false;         // B, pareil : court il recule, gardé il revient à la vidéo. Le jeu, lui, ne l'entend pas
static bool inCar() { return PED::IS_PED_IN_ANY_VEHICLE(PLAYER::PLAYER_PED_ID(), FALSE, FALSE, FALSE) != 0; }
static bool g_yTap = false;         // Y vient d'être appuyé dans une liste : court ou gardé ?
static ULONGLONG g_tapAt = 0;       // un premier appui attend peut-être le second
static void appKey() {
    if (g_place) g_place = false, own(false);
    if (g_fix) g_fix = false, saveAdj();
    if (g_tvOn) {  // rendre la main au jeu, ou la reprendre : la vidéo, elle, continue
        g_tvFull = false;
        g_ctlAt = GetTickCount64();
        if (g_remote) return closeApp();
        if (g_phoneUp && !g_on) return remote();
        if (g_on && !playingNow()) return leaveTv();
        return openApp(!g_on);
    }
    GameTv tv;
    if (g_focus) unfocus(), openApp(true), go(Play, 5000);
    else if (g_on) closeApp();
    else if (g_outTo == Land && wide()) openApp(true), g_ctlAt = GetTickCount64(), g_page = Play;
    else if (!g_phoneUp && tvAhead(tv)) enterTv(tv);
    else {
        openApp(true);
        if (playingNow() && g_page != Play && g_page != Type) go(Play, 5000);
    }
}
static void webFrame(ULONGLONG now) {  // à chaque image du jeu
    static int typed = 0, inside = 0, tops = 0, ends = 0, lefts = 0;
    static uint64_t serial = 0;
    static ULONGLONG last = 0, hover = 0, wheel = 0;
    static float hx = 0, hy = 0;
    webTick();
    const double dt = std::min<double>((now - last) / 1000.0, 0.05);
    last = now;
    if (!g_on || g_tab != TabWeb || (g_page != Tabs && !(g_page == Type && g_typeWeb))) return webSleep();
    webWake();
    const bool was = g_web.loading;
    g_web = webInfo();
    if (g_web.home) { typed = g_web.typeNow, inside = g_web.inside, tops = g_web.tops, ends = g_web.ends, lefts = g_web.lefts; return; }
    if (!g_web.on && !g_web.loading && g_web.error.empty() && !g_web.url.empty()) return webOpen(g_web.url);  // Edge s'était arrêté tout seul, après une minute sans servir
    const bool playing = playingNow();
    if (g_big || (g_tvOn && !g_remote)) webView(1176, 636, false);
    else webView(512, playing ? 750 : 828, true);
    if (g_web.serial != serial) serial = g_web.serial, g_dirty = true;
    if (was && !g_web.loading && g_web.error.empty()) {  // une page ouverte pour de bon : son site rejoint les derniers
        std::string h = hostOf(g_web.url);
        if (!h.empty() && g_web.url.rfind("http://", 0) == 0) h = "http://" + h;  // un vieux site, sans https
        if (!h.empty() && !webIsSearch(h) && (g_sites.empty() || g_sites[0] != h)) {
            g_sites.erase(std::remove(g_sites.begin(), g_sites.end(), h), g_sites.end());
            g_sites.insert(g_sites.begin(), h);
            if (g_sites.size() > 8) g_sites.resize(8);
            saveSites();
        }
    }
    if (g_page != Tabs) { typed = g_web.typeNow; return; }
    if (typed != g_web.typeNow) {
        typed = g_web.typeNow;
        if (g_web.edit) webType(2), g_dirty = true;
    }
    if (inside != g_web.inside) inside = g_web.inside, g_webCur = true, g_curX = g_web.x + g_web.w / 2, g_curY = g_web.y + g_web.h / 2, g_dirty = true;
    // contre un bord de la page : la sélection passe à ce qui est autour. Pas en rafale, touche gardée.
    const bool tap = !g_held || now - g_heldFrom < 420;
    if (g_fid == 7000 && !g_webCur && tap) {
        if (tops != g_web.tops) focusOn(7001), g_dirty = true;
        else if (lefts != g_web.lefts && g_tvOn && !g_remote) focusOn(1400 + TabWeb), g_dirty = true;
        else if (ends != g_web.ends && !(g_tvOn && !g_remote)) focusOn(playing ? 1300 : 1400 + TabWeb), g_dirty = true;
    }
    tops = g_web.tops, ends = g_web.ends, lefts = g_web.lefts;
    if (!g_webCur || g_fid != 7000) return;
    const DWORD k = g_held;
    const int dx = k == VK_LEFT || k == PLeft ? -1 : k == VK_RIGHT || k == PRight ? 1 : 0, dy = k == VK_UP || k == PUp ? -1 : k == VK_DOWN || k == PDown ? 1 : 0;
    if (dx || dy) {  // de plus en plus vite ; au bord, la page défile
        const double held = (now - g_heldFrom) / 1000.0, speed = std::min(0.12 + held * 0.5, 0.75) * dt;
        const float asp = g_tvOn && !g_remote ? 1176.f / 636 : 512.f / 828;
        g_curX = std::clamp(g_curX + float(dx * speed / asp), 0.01f, 0.99f), g_curY = std::clamp(g_curY + float(dy * speed), 0.01f, 0.99f);
        if (dy && (g_curY <= 0.011f || g_curY >= 0.989f) && now - wheel > 60) wheel = now, webWheel(g_curX, g_curY, 0, dy * 90.f);
        g_dirty = true;
    }
    if ((g_curX != hx || g_curY != hy) && now - hover > 50) hover = now, hx = g_curX, hy = g_curY, webHover(hx, hy);
}
static bool webKeyDown(const KeyEv& e) {  // vrai : la touche était pour la page
    if (!webOpened()) return false;
    const DWORD k = e.k;
    if (!g_web.dialog.empty()) {
        if (!e.was && (k == PA || k == VK_RETURN)) webAnswer(true);
        else if (!e.was && (k == PB || k == VK_BACK || k == VK_ESCAPE)) webAnswer(!g_web.ask);
        else return k != PLB && k != PRB;
        g_web.dialog.clear();
        return true;
    }
    if (g_fid != 7000) return false;
    if (k == PX_) { if (!e.was) g_webCur = !g_webCur; return true; }
    if (k == PY_ && (g_web.edit || g_web.frame)) { if (!e.was) webType(2); return true; }
    static bool wrote = false;
    if (g_web.edit && (k < 0xC3 || k > 0xDA)) {  // un vrai clavier écrit droit dans la page
        if (k == VK_RETURN && wrote) { if (!e.was) webKey(VK_RETURN), wrote = false; return true; }
        if (k == VK_BACK || k == VK_DELETE || k == VK_TAB) { webKey((int)k); return true; }
        if (k == 'V' && e.ctrl) { const std::string c = clipboard(); if (c.size() < 2000) webText(c, false, false), wrote = true; return true; }
        if (!e.text.empty() && !e.ctrl) { webText(e.text, false, false), wrote = true; return true; }
    }
    wrote = false;
    return k == VK_DELETE;
}
static void handleKey(const KeyEv& e) {
    const DWORD k = e.k;
    const bool was = e.was, alt = e.alt;
    g_dirty = true;
    const bool letter = g_set.key >= 'A' && g_set.key <= 'Z';
    if (k == (DWORD)g_set.key && !(letter && g_on && (g_page == Type || webEditing()))) {
        if (was || alt || (letter && e.ctrl)) return;
        char who[64];
        const int top = inputOwnerTop(who, sizeof(who));
        if (top && top != g_owner) return;  // un autre menu a le clavier
        if (g_player->state() == PS::Playing && !g_place && !g_fix) {  // une vidéo tourne : deux appuis rapides font pause
            if (g_tapAt) return g_tapAt = 0, pauseFlip();
            g_tapAt = GetTickCount64();
            return;
        }
        appKey();
        return;
    }
    if (k >= VK_F1 && k <= VK_F12 && !was) {  // le menu d'un autre mod : on lui laisse la place
        if (g_place) g_place = false, own(false);
        if (g_fix) g_fix = false, saveAdj();
        if (g_focus) unfocus();
        if (!g_on) return;
        if (!g_tvOn || g_remote) return closeApp();
        return playingNow() ? openApp(false) : leaveTv();
    }
    if (g_place) return placeKey(k);
    if (g_fix) return fixKey(k);
    if (k == PY_ && inCar()) return;  // au volant, Y fait descendre : il n'est qu'au jeu
    if (g_on && !was && g_page == Play && (k == 'F' || k == PY_) && g_player->state() != PS::Idle && g_outTo != OnTv) {
        g_ctlAt = GetTickCount64();
        if (g_remote) return pauseFlip();
        if (g_tvOn) g_tvFull = !g_tvFull;
        else setOut(g_outTo == Full ? Land : Full);
        return;
    }
    if (((g_tvOn && !g_remote) || wide()) && g_on && g_page == Play) {
        const bool up = controlsUp();
        g_ctlAt = GetTickCount64();
        if (!up && k != VK_BACK && k != VK_ESCAPE && k != PB) {  // la première touche montre les boutons
            if (k == VK_LEFT || k == PLeft) g_player->seek(g_player->position() - 10);
            else if (k == VK_RIGHT || k == PRight) g_player->seek(g_player->position() + 10);
            else if (k == VK_SPACE) g_player->setPaused(!g_player->paused());
            focusOn(5000);
            return;
        }
    }
    if (g_focus) {
        if (!was && (k == VK_BACK || k == VK_ESCAPE || k == PB || k == VK_RETURN)) unfocus();
        else if (!was && (k == VK_SPACE || k == PA)) g_player->setPaused(!g_player->paused());
        else if (k == VK_UP || k == PUp) g_set.volume = std::min(100, g_set.volume + 5);
        else if (k == VK_DOWN || k == PDown) g_set.volume = std::max(0, g_set.volume - 5);
        else if (k == VK_LEFT || k == PLeft) g_player->seek(g_player->position() - 10);
        else if (k == VK_RIGHT || k == PRight) g_player->seek(g_player->position() + 10);
        return;
    }
    if (!g_on) {
        if (k == PY_ && !was && g_phoneUp && !phoneTileLanded() && phoneOnHome()) g_tvOn ? remote() : openApp(true);  // sans icône, la barre du bas
        return;
    }
    if (webKeyDown(e)) return;
    if (k == VK_UP || k == PUp) move(0, -1);
    else if (k == VK_DOWN || k == PDown) move(0, 1);
    else if (k == VK_LEFT || k == PLeft) move(-1, 0);
    else if (k == VK_RIGHT || k == PRight) move(1, 0);
    else if (k == PA && !was) accept();
    else if (k == PB && !was) { if (g_page != Play && g_page != Type && playingNow()) g_bTap = true; else back(); }
    else if (g_page == Type) {
        if (k == PX_ || k == VK_BACK) eraseLetter(), suggestSoon();
        else if (k == PY_ && !was) g_text += ' ', suggestSoon();
        else if (k == VK_RETURN && !was) {
            bool old = false;
            if (g_fid >= 3100 && g_fid < 3200) accept();
            else if (g_typeTw && !g_typeWeb && trim(g_text).size() > 2 && !goodLink(trim(g_text)) && !proposals(old).empty()) submit(proposals(old)[0]);
            else submit(g_text);
        } else if (k == VK_ESCAPE && !was) back();
        else if (k == 'V' && e.ctrl) { std::string c = clipboard(); if (c.size() < 300) g_text += c, suggestSoon(); }
        else if (k < 0xC3 || k > 0xDA) {
            if (!e.text.empty() && g_text.size() < textMax()) g_text += e.text, suggestSoon(), focusOn(3000);
        }
    } else if (k == VK_RETURN && !was) accept();
    else if (k == PY_ && !was && g_page != Play && playingNow()) g_yTap = true;
    else if (k == 'F' && !was && g_page != Play && playingNow()) go(Play, 5000);
    else if (k == VK_SPACE && !was && g_page != Play && g_player->state() == PS::Playing) g_player->setPaused(!g_player->paused());
    else if ((k == PX_ || k == VK_DELETE) && !was && g_page != Play && g_tab != TabFav && playingNow()) stopAll(), g_fid = 0, note(T("Vidéo arrêtée"), 1800);
    else if ((k == VK_BACK || k == VK_ESCAPE) && !was) back();
    else if ((k == VK_DELETE || k == PX_) && !was) {  // un favori de plus ou de moins, depuis une liste
        if (g_page == Tabs && g_tab == TabFav) {
            for (auto& w : g_wd) if (w.id == g_fid && w.scroll) g_favKey = true;
        }
    } else if (k == VK_SPACE && !was && g_page == Play) g_player->setPaused(!g_player->paused());
    else if ((k == PRB || k == PLB || k == VK_TAB) && !was) sideTab(k == PLB ? -1 : 1);
}

// ---- Viser la télé
static bool probe(V3 a, V3 b, V3& hit, V3& nrm, Entity& ent) {
    alignas(16) uint64_t h[4]{}, e[4]{}, n[4]{}, o[4]{};
    const int id = SHAPETEST::START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE(gv(a), gv(b), -1, PLAYER::PLAYER_PED_ID(), 7);
    SHAPETEST::GET_SHAPE_TEST_RESULT(id, (Any)h, (Any)e, (Any)n, (Any)o, FALSE);
    const float *f = (const float*)e, *g = (const float*)n;
    hit = {f[0], f[1], f[2]}, nrm = {g[0], g[1], g[2]};
    memcpy(&ent, o, sizeof(ent));
    return (h[0] & 0xFF) != 0;
}
static bool fitObject(Entity e, V3 hit, V3 from, Tv& t, bool sure = false, float* depth = nullptr) {  // un objet plat et large : l'image prend sa taille
    if (!e.valid()) return false;
    const uint64_t model = vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e);
    if (!model) return false;
    alignas(16) float mn[4]{}, mx[4]{};
    vh::invoke<void>(0x2FAB58182347222Aull, model, (Any)mn, (Any)mx);
    const float sx = mx[0] - mn[0], sy = mx[1] - mn[1], sz = mx[2] - mn[2];
    auto at = [&](float x, float y, float z) { return v3(ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(e, gv({x, y, z}))); };
    const float cx = (mn[0] + mx[0]) / 2, cy = (mn[1] + mx[1]) / 2, cz = (mn[2] + mx[2]) / 2;
    const V3 mid = at(cx, cy, cz);
    bool thinY = sy <= sx;
    if (sure && std::min(sx, sy) > 0.55f * std::max(sx, sy)) {  // un vieux poste, aussi profond que large : l'écran est du côté du joueur
        const V3 l = from - mid;
        thinY = fabsf(dot(l, norm(at(cx, cy + 1, cz) - mid))) >= fabsf(dot(l, norm(at(cx + 1, cy, cz) - mid)));
    }
    const float w = thinY ? sx : sy, d = thinY ? sy : sx;
    if (depth) *depth = d;
    if (sure ? !(w > 0.15f && w < 6 && sz > 0.12f && sz < 4) : !(w > 0.35f && w < 4.5f && sz > 0.22f && sz < 3.f && d < 0.8f && w > sz * 0.95f)) return false;
    V3 n = norm((thinY ? at(cx, cy + 1, cz) : at(cx + 1, cy, cz)) - mid);
    if (dot(n, from - mid) < 0) n = n * -1;
    t.n = n, t.w = w * 0.955f, t.h = std::min(sz * 0.93f, t.w * 9 / 16);
    const V3 top = at(cx, cy, mx[2]), upv = norm(top - mid);
    t.c = top - upv * (sz * 0.03f + t.h / 2);
    t.c = t.c + n * (dot(hit - t.c, n) + 0.012f);
    return true;
}
static uint64_t modelOf(Entity e) { return e.valid() ? vh::invoke<uint64_t>(0x6DEF2C9A2589560Cull, e) : 0; }
static void saveAdj() {
    std::string s = "; modele largeur hauteur dx dy : reglage de l'image par modele de tele\r\n";
    char b[160];
    for (auto& a : g_adj) snprintf(b, sizeof(b), "%llx %.4f %.4f %.4f %.4f\r\n", (unsigned long long)a.first, a.second.s, a.second.sy, a.second.dx, a.second.dy), s += b;
    writeAll(g_paths.dir + L"\\modeles.txt", s);
}
static void loadAdj() {
    for (const std::string& l : split(readAll(g_paths.dir + L"\\modeles.txt"), "\n")) {
        unsigned long long m;
        Adj a;
        if (sscanf(l.c_str(), "%llx %f %f %f %f", &m, &a.s, &a.sy, &a.dx, &a.dy) == 5 && a.s > 0.2f && a.s < 5 && a.sy > 0.2f && a.sy < 5) g_adj[m] = a;
    }
}
// L'écran d'une télé du jeu : la face avant de l'objet, du côté du joueur
static Tv g_raw;
static bool findScreen(const GameTv& g) {
    const Cam c = gameCam();
    V3 hit, nrm;
    Entity e = g.entity, he;
    float depth = 0;
    Tv t;
    if (g.hasEntity) {
        const V3 at = v3(ENTITY::GET_ENTITY_COORDS(e, FALSE));
        if (!fitObject(e, at, c.pos, t, true, &depth)) return tvLog("écran de la télé : dimensions inattendues (modèle %llX)", (unsigned long long)modelOf(e)), false;
        const V3 mid = t.c + t.n * dot(at - t.c, t.n);
        const bool ok = probe(mid + t.n * (depth / 2 + 0.6f), mid - t.n * (depth / 2), hit, nrm, he) && fabsf(dot(hit - mid, t.n)) < depth / 2 + 0.1f;
        t.c = t.c + t.n * ((ok ? dot(hit - t.c, t.n) : dot(mid - t.c, t.n) + depth / 2) + 0.012f);
    } else {
        if (!probe(c.pos + c.fwd * 0.2f, c.pos + c.fwd * 8, hit, nrm, e) || !fitObject(e, hit, c.pos, t, true, &depth)) return false;
    }
    g_liveModel = modelOf(e), g_raw = t;
    tvLog("caméra : %.2f %.2f %.2f, regard %.2f %.2f %.2f, champ %.0f, joueur à %.1f m", c.pos.x, c.pos.y, c.pos.z, c.fwd.x, c.fwd.y, c.fwd.z, 2 * atanf(c.tanHalf) * 57.29578f, len(playerPos() - t.c));
    tvLog("écran de la télé : modèle %llX, centre %.2f %.2f %.2f, %.2f x %.2f m, profondeur %.2f%s", (unsigned long long)g_liveModel, t.c.x, t.c.y, t.c.z, t.w, t.h, depth, g.hasEntity ? "" : ", trouvée du regard");
    return true;
}
static void placeScreen() {
    const Adj a = g_adj.count(g_liveModel) ? g_adj[g_liveModel] : Adj{};
    g_live = g_raw;
    g_live.w *= a.s, g_live.h *= a.s * a.sy;
    g_live.c = g_live.c + g_live.right() * a.dx + g_live.up() * a.dy;
}
static void aim() {
    const Cam c = gameCam();
    V3 hit, nrm;
    Entity e;
    g_aimOk = probe(c.pos + c.fwd * 0.3f, c.pos + c.fwd * 12, hit, nrm, e);
    if (!g_aimOk) return;
    Tv t;
    g_aimAuto = fitObject(e, hit, c.pos, t);
    if (!g_aimAuto) {
        t.n = norm(nrm);
        if (fabsf(t.n.z) > 0.75f) { g_aimOk = false; return; }  // le sol ou le plafond
        if (dot(t.n, c.pos - hit) < 0) t.n = t.n * -1;
        t.c = hit + t.n * 0.02f;
    }
    t.w *= g_aimScale, t.h *= g_aimScale;
    t.c = t.c + t.right() * g_aimDx + t.up() * g_aimDy;
    g_aim = t;
}


static void showOnTv(const Tv& t, const Cam& cam, float bright, bool video = true, bool ui = false) {
    V3 p[4];
    cornersOf(t, p);
    View v;
    v.mode = 1, v.bright = bright, v.hole = g_phoneUp || (g_on && !g_tvOn), v.video = video, v.ui = ui;
    project(cam, p, v.clip);
    static int bad = 0, seen = 0;
    static bool useGame = false;
    static ULONGLONG next = 0;
    // le jeu sait aussi placer un point à l'écran : on compare, et on le croit si notre calcul est faux
    const float asp = g_aspect;
    if (useGame || (GetTickCount64() > next && seen < 40)) {
        next = GetTickCount64() + 120;
        float s[4][2];
        bool all = true, ours = true;
        for (int i = 0; i < 4; i++) {
            const float w = v.clip[i * 4 + 3];
            ours &= w > 0.2f && fabsf(v.clip[i * 4] / asp / w) < 0.97f && fabsf(v.clip[i * 4 + 1] / w) < 0.97f;
            alignas(16) uint64_t a = 0, b = 0;
            all &= GRAPHICS::GET_SCREEN_COORD_FROM_WORLD_COORD(gv(p[i]), (Any)&a, (Any)&b) != 0;
            memcpy(&s[i][0], &a, 4), memcpy(&s[i][1], &b, 4);
        }
        float err = 0;
        if (all) for (int i = 0; i < 4; i++) {
            const float w = std::max(0.05f, v.clip[i * 4 + 3]);
            err = std::max({err, fabsf(v.clip[i * 4] / asp / w * 0.5f + 0.5f - s[i][0]), fabsf(0.5f - v.clip[i * 4 + 1] / w * 0.5f - s[i][1])});
            if (useGame) v.clip[i * 4] = (s[i][0] * 2 - 1) * asp * w, v.clip[i * 4 + 1] = (1 - s[i][1] * 2) * w, v.clip[i * 4 + 2] = w * 0.5f, v.clip[i * 4 + 3] = w;
        }
        if (!useGame && (all || ours)) {
            seen++, bad += !all || err > 0.03f;
            if (seen <= 3 || seen == 40) tvLog("placement : écart avec le jeu %.4f%s (%d mauvais sur %d), haut gauche %.2f %.2f pour nous, %.2f %.2f pour le jeu", err, all ? "" : ", hors écran pour lui", bad, seen, v.clip[0] / asp / v.clip[3] * 0.5f + 0.5f,
                                               0.5f - v.clip[1] / v.clip[3] * 0.5f, s[0][0], s[0][1]);
            if (seen >= 6 && bad > seen * 0.8f) useGame = true, tvLog("placement : on prend celui du jeu");
        }
    }
    viewSet(v);
}

// Le nom sous l'icône, à la place de celui du jeu, et la barre de secours quand l'icône n'a pas pu être ajoutée.
static int nameLayer() {
    static int l = 0;
    if (l) return l;
    g_ox = g_oy = 0, g_ow = g_oh = 1;
    l = layerBegin(0);
    rbox(178, 870, 156, 57, 0x2A5CAADC, 28);
    txtMid("ViceTV", 256, 898, 27, kWhite, 1);
    layerEnd();
    return l;
}
static int hintLayer() {
    static int l = 0;
    static std::string key;
    if (l && key == g_set.keyName + T("Langue")) return l;
    key = g_set.keyName + T("Langue");
    g_ox = g_oy = 0, g_ow = g_oh = 1;
    l = layerBegin(l);
    rbox(28, 936, 456, 66, 0x0E1015F2, 33);
    logo(37, 945, 48);
    txtMid("ViceTV", 98, 969, 25, kWhite, 0, 2);
    txtMid(std::string("Y  ") + T("ou") + "  " + g_set.keyName, 462, 969, 20, kGrey, 2);
    layerEnd();
    return l;
}
static Mur wall() { return {g_liveModel, gv(g_raw.c), gv(g_raw.n)}; }
static void newBody() {  // l'image est passée sur une autre télé, à la même place : on remesure son écran
    Entity e;
    if (!ecranCorps(e) || !e.valid()) return;
    GameTv t = g_gtv;
    t.entity = e, t.hasEntity = true;
    if (findScreen(t)) placeScreen();
}
static void enterTv(const GameTv& tv) {
    if (g_tvOn) return;
    g_gtv = tv, g_gtv.movieOn = tv.movie >= 0;
    if (!findScreen(tv)) return note(T("L'écran de cette télé n'a pas été trouvé"));
    placeScreen();
    g_tvOn = true, g_liveOk = true, g_fix = false, g_outTo = OnGame;
    unfocus();
    if (g_page != Play || !playingNow()) tabTo(g_tab);
    tvWatchMute(true);
    tvWatchHold(&g_gtv);  // plus de programme derrière
    ecranLumiere(g_set.light), ecranFormat(g_set.format);
    g_ecran = g_set.inside && ecranOuvre(g_gtv, wall()) ? Ecran::Essai : Ecran::Non;
    if (g_ecran == Ecran::Essai && ecranNeuve()) showNotification((std::string(T("ViceTV : ")) + T("Réglage de cette télé, un instant…")).c_str());
    openApp(true);
    g_dirty = true;
    tvLog("ViceTV passe à la télé (Homestead %d)", tv.homestead);
}
static void leaveTv(bool keep) {  // KEEP : la vidéo continue sur le téléphone
    if (!g_tvOn) return;
    const bool phone = keep && g_remote;
    g_tvOn = g_fix = g_remote = g_tvFull = false;
    ecranFerme(g_gtv), g_ecran = Ecran::Non;
    tvWatchHold(nullptr);
    if (phone) unfocus(), g_outTo = OnPhone, g_vserial = 0, g_wantId = 5000, g_dirty = true;
    else stopAll(), tabTo(g_tab);
    tvWatchMute(false);
    openApp(phone);
    viewUi(nullptr), viewSet(View{});
    tvLog("ViceTV quitte la télé%s", phone ? " pour le téléphone" : "");
}
static bool isTv(uint64_t model) {  // toutes les télés du jeu, prop_am_tv_01a à 11a
    static const uint64_t models[] = {0x7B6178E02AEE5083ull, 0x1B1AAAA8EC59CBB0ull, 0x962977A7F240E27Aull, 0x19215DB8D4AB6AAEull, 0xF382DB93570459FFull, 0x3E75232CF60C981Full, 0x43B64B295D4236E7ull,
                                      0x5379173911241AC2ull, 0x5E8929157760868Eull, 0xD7D2BDD6378113FEull, 0xEE565D7A35A64654ull, 0xB7E81CB83D1F4CC7ull, 0xA19E723408A2E419ull, 0x9206695734D015F7ull,
                                      0x739C36B7E3ABD74Bull, 0x420EB3A4618FF6F8ull, 0x7591E9E29B7AEB4Aull, 0x2EDB4C399C8BFAD6ull, 0x672C237754F9D0FFull};
    return std::find(std::begin(models), std::end(models), model) != std::end(models);
}
// Une télé juste devant le joueur, allumée ou pas : celle du jeu, de Homestead, ou une posée avec Kerosene
static GameTv tvOf(Entity e) {  // ce qu'on sait de cette télé
    GameTv t;
    if (!tvWatchOf(e, t)) t.entity = e, t.hasEntity = true, t.movie = -1;
    return t;
}
static bool tvLooked(GameTv& tv) {  // celle que le joueur regarde en face
    const Cam c = gameCam();
    V3 hit, nrm;
    Entity e;
    if (!probe(c.pos + c.fwd * 0.2f, c.pos + c.fwd * 9, hit, nrm, e) || len(hit - playerPos()) > 4.5f || !isTv(modelOf(e))) return false;
    tv = tvOf(e);
    return true;
}
static bool tvAhead(GameTv& tv) { return tvLooked(tv) || tvWatchNow(tv); }
static bool tvNearby(GameTv& tv) {  // celle qu'on regarde, sinon la plus proche au même étage
    if (tvLooked(tv)) return true;
    static std::vector<Entity> all(4096);
    const int n = worldGetAll(VH_WORLD_OBJECTS, all.data(), (int)all.size());
    const V3 me = playerPos();
    const Cam c = gameCam();
    float best = 1e9f;
    auto far_ = [&](Entity e) {  // très loin si elle est à un autre étage
        const V3 p = v3(ENTITY::GET_ENTITY_COORDS(e, FALSE)), d = p - me;
        if (len(d) > 9 || !tvLevel(d.z)) return 1e9f;
        return len(d) * (dot(norm(p - c.pos), c.fwd) > 0.5f ? 1 : 2);  // celle qu'on a devant soi d'abord
    };
    Entity it;
    for (int i = 0; i < std::min<int>(n, (int)all.size()); i++) if (isTv(modelOf(all[i]))) if (const float k = far_(all[i]); k < best) best = k, it = all[i];
    GameTv lit;  // une télé allumée d'un modèle inconnu compte aussi
    if (tvWatchNow(lit) && (best > 1e8f || (lit.hasEntity && far_(lit.entity) < best))) return tv = lit, true;
    if (best > 1e8f) return false;
    tv = tvOf(it);
    return true;
}
// Un mur ou un meuble devant l'écran ? Cinq points, un par image du jeu.
static bool inView(const Tv& t, const Cam& cam) {
    if (len(cam.pos - t.c) < 6) return dot(cam.pos - t.c, t.n) > 0.02f;  // tout près, rien ne la cache
    static ULONGLONG last = 0;
    static int at = 0;
    static bool clear[5] = {true, true, true, true, true};
    if (GetTickCount64() - last > 25) {
        last = GetTickCount64(), at = (at + 1) % 5;
        V3 c[4], hit, nrm, p = t.c;
        Entity e;
        cornersOf(t, c);
        if (at) p = t.c + (c[at - 1] - t.c) * 0.8f;
        clear[at] = !probe(cam.pos, p, hit, nrm, e) || len(hit - p) < 0.35f || len(hit - cam.pos) > len(p - cam.pos) - 0.35f;
    }
    return clear[0] + clear[1] + clear[2] + clear[3] + clear[4] >= 2 && dot(cam.pos - t.c, t.n) > 0.05f;
}
static uint64_t sign(const std::vector<Cmd>& v) {  // la même image que la dernière fois ? inutile de la repeindre
    uint64_t h = 1469598103934665603ull;
    auto add = [&](const void* p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t*)p)[i]) * 1099511628211ull; };
    for (auto& c : v) {
        const void* img = c.img.get();
        add(&c.k, sizeof(c.k)), add(&c.x, 16), add(&c.c, 8), add(&c.r, 12), add(&c.al, 8), add(c.s.data(), c.s.size()), add(&img, sizeof(img));
    }
    return h;
}
static void remoteScreen(PS st) {  // la télé pendant qu'on choisit sur le téléphone
    if (st == PS::Resolving || st == PS::Buffering) {
        pic(g_cur.thumb, 0, 0, 1280, 720, 0, 0x0B0D11FF);
        rbox(0, 0, 1280, 720, 0x00000098);
        spinner(640, 340, 44);
        return;
    }
    rbox(0, 0, 1280, 720, kBg);
    logo(570, 220, 140);
    txtMid(st == PS::Error ? g_player->error() : st == PS::Ended ? endText() : std::string(T("Choisis une vidéo sur ton téléphone")), 640, 430, 30, kText, 1);
}
// ViceTV sur une télé du jeu : une chaîne de plus, juste après celle qu'on quitte
static void gameTv() {
    static ULONGLONG painted = 0, sawIt = 0;
    static uint64_t shown = 0;
    static std::vector<Cam> cams;
    const ULONGLONG now = GetTickCount64();
    tvWatchTick();
    GameTv ch;
    if (tvWatchChange(ch) && !g_tvOn && !g_place && !g_focus && !g_on) enterTv(ch), sawIt = now;
    if (!g_tvOn) { sawIt = now; return; }
    const float far_ = len(playerPos() - g_live.c);
    if (!tvWatchStill(g_gtv)) {
        // le jeu coupe parfois son propre programme derrière le nôtre : tant qu'une vidéo tourne, la télé reste à ViceTV
        const bool there = !g_gtv.homestead && g_gtv.hasEntity && ENTITY::DOES_ENTITY_EXIST(g_gtv.entity) && playingNow();
        if (!there && g_page != Type && !g_fix) return leaveTv();
        g_gtv.homestead = 0, g_gtv.movieOn = false;  // la touche Y sert aussi à écrire : la télé du dessous s'est éteinte, on reste
    }
    if (far_ > 25) return leaveTv();
    // jamais de touches prises par une appli qu'on ne voit pas
    if (g_remote) sawIt = now;
    if (g_on && now - sawIt > 2500) {
        tvLog("télé hors de vue : touches rendues au jeu");
        if (!playingNow()) return leaveTv();
        openApp(false);
        showNotification((g_set.keyName + T(" : reprendre ViceTV. Garde-la appuyée pour tout arrêter")).c_str());
    }

    const PS st = g_player->state();
    const bool video = (st == PS::Playing || st == PS::Ended) && (g_page == Play || g_remote) && !g_fix;
    const bool hidden = (!g_on || g_remote) && video && st == PS::Playing;  // le joueur a repris la main : que la vidéo
    const bool gliding = fabsf(g_scrollTo - g_scroll) > 0.5f || fabsf(g_chipTo - g_chipX) > 0.5f;
    if (!hidden && g_remote) {  // rien ne tourne : un écran d'attente, sans menu
        if (now - painted >= 80) {
            painted = now;
            g_big = true, g_cmd.clear();
            remoteScreen(st);
            g_big = false;
            const uint64_t s = sign(g_cmd);
            if (s != shown) shown = s, canvasSubmit(std::vector<Cmd>(g_cmd));
        }
    } else if (!hidden && (now - painted >= 33) && (g_dirty || gliding || now - painted >= 80)) {
        painted = now, g_dirty = false;
        g_scroll += (g_scrollTo - g_scroll) * 0.45f, g_chipX += (g_chipTo - g_chipX) * 0.45f;
        if (!gliding) g_scroll = g_scrollTo, g_chipX = g_chipTo;
        g_big = true, g_cmd.clear();
        drawApp();
        g_big = false;
        const uint64_t s = sign(g_cmd);
        if (s != shown) shown = s, canvasSubmit(std::vector<Cmd>(g_cmd));
    }
    if (g_ecranAgain) {  // changé dans les réglages
        g_ecranAgain = false;
        if (g_ecran != Ecran::Non) ecranFerme(g_gtv), g_ecran = Ecran::Non;
        if (g_set.inside && ecranOuvre(g_gtv, wall())) g_ecran = Ecran::Essai;
    }
    const Cam cam = gameCam();
    cams.push_back(cam);
    if (cams.size() > 4) cams.erase(cams.begin());
    FrameP f = g_player->frame();
    float vol = g_set.volume / 100.f;
    const bool big = g_tvFull && g_on && g_page == Play;
    if (!big) g_tvFull = false;
    if (g_ecran == Ecran::Essai || g_ecran == Ecran::Oui) {
        float clip[16];
        V3 c[4];
        const bool see = inView(g_live, cam);
        if (see) cornersOf(g_live, c), project(cam, c, clip);
        g_ecran = ecranTick(see && !big ? clip : nullptr, g_aspect, g_phoneUp, [&](float u, float v) {  // ce point de l'écran est-il dégagé ?
            const V3 p = (c[0] * (1 - u) + c[1] * u) * (1 - v) + (c[2] * (1 - u) + c[3] * u) * v, d = p - cam.pos, me = playerPos();
            const V3 off = cam.pos - me;
            const bool own = off.x * off.x + off.y * off.y < 0.36f;  // vue à la première personne
            if (!own) for (int i = 1; i < 12; i++) {  // le joueur, dos à la caméra
                const V3 q = cam.pos + d * (i / 12.f) - me;
                if (q.x * q.x + q.y * q.y < 0.16f && fabsf(q.z) < 1.1f) return false;
            }
            V3 hit, nrm;
            Entity e;
            return !probe(cam.pos, p, hit, nrm, e) || len(hit - p) < 0.35f;
        });
        newBody();
        ecranImage(video ? f : nullptr, hidden ? nullptr : canvasFrame());
        if (g_ecran == Ecran::Rate) note(T("Image posée par-dessus la télé"));
    }
    if (big) {
        sawIt = now;
        View v;
        v.mode = 2, v.rect[2] = v.rect[3] = 1, v.video = video && f, v.ui = true;
        viewFrame(f), viewUi(canvasFrame());
        viewSet(v);
    } else if (g_liveOk) {
        vol *= std::clamp(1 - (far_ - 3) / 15, 0.f, 1.f);
        if (inView(g_live, cam)) {
            const V3 to = norm(g_live.c - cam.pos);
            if (dot(to, cam.fwd) > 0.5f && far_ < 9) sawIt = now;
            viewFrame(f), viewUi(canvasFrame());
            if (g_ecran == Ecran::Essai || g_ecran == Ecran::Oui) viewSet(View{});  // le jeu la montre lui-même
            else showOnTv(g_live, cams[cams.size() - 1 - std::min<size_t>(g_set.delay, cams.size() - 1)], 0.95f, video && f, !hidden);
        } else viewSet(View{});
    } else viewSet(View{});
    g_player->setVolume(vol * vol);
}
// La vidéo en grand : tout l'écran, ou un téléphone couché. Le jeu ne sait pas tourner celui qu'on a en main, on le dessine.
static void wideTick(const FrameP& f, ULONGLONG now) {
    static ULONGLONG painted = 0;
    static uint64_t shown = 0;
    static FrameP first;
    static ULONGLONG since = 0;
    const PS st = g_player->state();
    const bool land = g_outTo == Land, video = f && (st == PS::Playing || st == PS::Ended);
    if (since != g_wideAt) since = g_wideAt, first = canvasFrame(), painted = 0, shown = 0;
    constexpr float kIn = 0.918f, kX = (1280 - 1280 * kIn) / 2, kY = (720 - 720 * kIn) / 2;
    if (now - painted >= 33 && (g_dirty || now - painted >= 80)) {
        painted = now, g_dirty = false;
        g_big = true, g_cmd.clear();
        if (land) {  // le corps du téléphone, et la place de la vidéo
            rbox(0, 0, 1280, 720, 0x3A3F49FF, 70);
            rbox(3, 3, 1274, 714, 0x08090CFF, 67);
            put(Cmd::Hole, kX, kY, 1280 * kIn, 720 * kIn, 0, 0, false, 40);
            rbox(kX / 2 - 5, 355, 10, 10, 0x1B2030FF, 5);  // l'appareil photo
            g_tx = kX, g_ty = kY, g_ts = kIn;
        }
        if (g_on || st != PS::Playing) {
            if (!g_on) g_wd.clear(), bigPlay();
            else drawApp();
        }
        if (land) {  // les coins arrondis, par-dessus tout
            g_tx = g_ty = 0, g_ts = 1;
            ring(kX - 30, kY - 30, 1280 * kIn + 60, 720 * kIn + 60, 0x08090CFF, 70, 30);
        }
        g_big = false;
        const uint64_t s = sign(g_cmd);
        if (s != shown) shown = s, canvasSubmit(std::vector<Cmd>(g_cmd));
    }
    View v;
    v.mode = 2, v.video = video;
    const FrameP ui = canvasFrame();
    v.ui = ui && (ui != first || now - g_wideAt > 300);  // pas l'image d'avant
    if (land) {
        const float t = std::min(1.f, (now - g_wideAt) / 420.f), e = 1 - (1 - t) * (1 - t) * (1 - t);
        const float h = 0.36f + 0.24f * e, w = h * (16 / 9.f) / g_aspect;  // part du téléphone dans la main, debout, et se couche au milieu
        const float cx = 0.80f + (0.5f - 0.80f) * e, cy = 0.66f + (0.67f - 0.66f) * e;
        v.rect[0] = cx - w / 2, v.rect[1] = cy - h / 2, v.rect[2] = w, v.rect[3] = h, v.spin = (1 - e) * 1.5707963f;
        v.inner[0] = kX / 1280, v.inner[1] = kY / 720, v.inner[2] = v.inner[3] = kIn;
        if (!v.ui) v.video = false;
    } else {
        const float w = std::min(1.f, 16 / 9.f / g_aspect), h = std::min(1.f, g_aspect * 9 / 16.f);
        v.rect[0] = (1 - w) / 2, v.rect[1] = (1 - h) / 2, v.rect[2] = w, v.rect[3] = h;
    }
    viewFrame(f), viewUi(ui);
    viewSet(v);
    const float vol = g_set.volume / 100.f;
    g_player->setVolume(vol * vol);
}
// La vidéo d'après : la suite de la liste, ou à défaut le mix que YouTube propose à partir de celle-ci.
static bool peekNext(std::vector<Vid>& q, size_t& at) {
    q = g_queue;
    for (at = 0; at < q.size(); at++) if (q[at].kind != 1 && q[at].kind != 5) return true;
    if (g_cur.kind != 0) return false;
    auto b = listBox("RD" + g_cur.id);
    std::lock_guard<std::mutex> l(b->mx);
    q = b->v;
    for (at = 0; at < q.size(); at++) if (!watched(q[at]) && q[at].id != g_cur.id) return true;
    for (at = 0; at < q.size(); at++) if (q[at].id != g_cur.id) return true;
    return false;
}
static void backToVideo() {  // la page de ce qui passe en ce moment
    if (g_player->state() == PS::Idle || g_page == Play) return;
    go(Play, 5000);
}
static void heldTick(PS st, ULONGLONG now) {  // ce que fait une touche gardée appuyée
    static ULONGLONG last = 0, step = 0, yAt = 0, bAt = 0;
    const double dt = last ? std::min<double>((now - last) / 1000.0, 0.1) : 0;
    last = now;
    const DWORD k = g_held;
    const double held = k ? (now - g_heldFrom) / 1000.0 : 0;
    const bool ok = g_on && !g_place && !g_fix && !g_focus;
    int dx = k == VK_LEFT || k == PLeft ? -1 : k == VK_RIGHT || k == PRight ? 1 : 0;
    const int dy = k == VK_UP || k == PUp ? -1 : k == VK_DOWN || k == PDown ? 1 : 0;
    const bool enter = k == PA || k == VK_RETURN;
    const bool player = ok && g_page == Play && st == PS::Playing && !g_player->live() && g_player->duration() > 0;
    if (enter) dx = g_fid == 5003 ? -1 : g_fid == 5004 ? 1 : 0;  // les boutons -10 et +10 gardés
    if (player && dx && held > 0.4 && (enter || g_fid != 5030)) {
        if (g_scrub < 0) {
            g_scrub = g_player->position();
            if (!enter) focusOn(5001);
        }
        g_scrubDir = dx, g_resumed = 0;
        // 15 secondes par seconde, le double à chaque seconde ; une longue vidéo se traverse en une douzaine de secondes au plus vite
        const double d = g_player->duration(), rate = std::min(15 * std::pow(2.0, held - 0.4), std::max(60.0, d / 10));
        g_scrub = std::clamp(g_scrub + dx * rate * dt, 0.0, std::max(0.0, d - 3));
        g_ctlAt = now, g_dirty = true;
    } else if (g_scrub >= 0) {
        const double to = g_scrub;
        g_scrub = -1, g_ctlAt = now, g_dirty = true;
        if (player || (g_player->state() == PS::Playing && !g_player->live())) g_player->seek(to), tvLog("avance rapide jusqu'à %.0f s", to);
    } else if (ok && (dx || dy) && !enter && held > 0.42 && now - step > (held > 1.6 ? 70u : 120u)) {  // les listes défilent
        step = now, g_dirty = true;
        const bool side = dx && g_page != Play && g_page != Type && g_tab == TabSet && g_page == Tabs;
        const Page p = g_page;
        const Tab t = g_tab;
        if (!side) {
            const uint32_t was = g_fid;
            if (dx && g_page != Type) {  // de côté, on ne change pas d'onglet en rafale
                for (auto& w : g_wd) if (w.id == was && w.scroll && !g_big) return;
            }
            bool list = false, still = false;
            for (auto& w : g_wd) list |= w.id == was && w.scroll;
            move(dx, dy);
            for (auto& w : g_wd) still |= w.id == g_fid && w.scroll;
            if (list && !still) g_held = 0, focusOn(was);  // au bout de la liste, on s'arrête
        }
        if (p != g_page || t != g_tab) g_held = 0;
    }
    if (g_bTap) {
        if (!bAt) bAt = now;
        if (!g_on || g_page == Play || g_page == Type) g_bTap = false, bAt = 0;
        else if (!g_bDown) g_bTap = false, bAt = 0, g_dirty = true, back();
        else if (now - bAt > 350) g_bTap = false, bAt = 0, g_dirty = true, backToVideo();
    }
    // Y dans une liste : un appui revient à la vidéo, gardé il fait pause
    if (g_yTap) {
        if (!yAt) yAt = now;
        const bool list = g_on && g_page != Play && g_page != Type;
        if (!list) g_yTap = false, yAt = 0;
        else if (!g_yDown) g_yTap = false, yAt = 0, backToVideo(), g_dirty = true;
        else if (now - yAt > 450) g_yTap = false, yAt = 0, pauseFlip();
    }
}
static void chainTick(PS st, ULONGLONG now) {
    static PS was = PS::Idle;
    static ULONGLONG kept = 0, looked = 0;
    static bool onPlay = false;
    if (st == PS::Playing && now - kept > 2000) {
        static int n = 0;
        kept = now, keepPlace(++n % 8 == 0);  // sur le disque toutes les 16 secondes
    }
    const bool can = g_set.chain && !g_player->live() && g_cur.kind != 1;
    if (st == PS::Playing && can && g_player->duration() > 0 && g_player->duration() - g_player->position() < 40 && now - looked > 250) {
        looked = now;  // elle se prépare pendant les dernières secondes : pas d'attente entre les deux
        std::vector<Vid> q;
        size_t at;
        if (peekNext(q, at)) resolveAhead(q[at], qualityFor(q[at]));
    }
    if (st == PS::Ended && was != PS::Ended) {
        keepPlace(true);
        onPlay = g_on && g_page == Play;
        g_nextAt = can ? now + 5000 : 0, g_dirty = true;
    }
    was = st;
    if (st != PS::Ended) { if (g_nextAt) g_nextAt = 0; return; }
    if (!g_nextAt) return;
    if (onPlay && (!g_on || g_page != Play) && !g_tvOn && !wide()) { g_nextAt = 0; return; }  // parti voir ailleurs
    if (onPlay && g_on && g_page != Play) { g_nextAt = 0; return; }
    static ULONGLONG drawn = 0;
    if (now - drawn > 250) drawn = now, g_dirty = true;
    std::vector<Vid> q;
    size_t at;
    if (!peekNext(q, at)) { if (now > g_nextAt) g_nextAt = 0, g_dirty = true; return; }
    // En radio personne ne lit le compte à rebours : le titre suivant part dès que son adresse est là.
    static ULONGLONG hop = 0;  // jamais deux fois en 15 secondes : des titres qui s'arrêtent aussitôt ne défilent pas
    const bool wait = g_outTo != Radio || (hop && now - hop < 15000) || !resolveReady(q[at], qualityFor(q[at]));
    if (wait && now < g_nextAt) return resolveAhead(q[at], qualityFor(q[at]));
    hop = now;
    tvLog("enchaînement : %s", q[at].id.c_str());
    playFrom(q, at, g_page != Play);
}
// La radio : le titre s'affiche quand il change.
static void radioTick(PS st) {
    static std::string told;
    if (g_outTo != Radio || st == PS::Idle) return told.clear();
    if (st != PS::Playing || told == g_cur.id) return;
    told = g_cur.id;
    const std::string t = g_player->title();
    if (!g_on) showNotification((T("ViceTV, radio : ") + (t.empty() || g_cur.kind == 1 ? (g_cur.kind == 1 && !g_cur.channel.empty() ? g_cur.channel : g_cur.title) : t)).c_str());
}
static void tick() {
    static ULONGLONG draw = 0, phoneSeen = 0, noTile = 0;
    static int appLayer = 0, panelLayer = 0, up = 0;
    static std::vector<Cam> cams;
    const ULONGLONG now = GetTickCount64();
    const PS st = g_player->state();

    if (g_autoPaused.exchange(false)) g_player->setPaused(false);  // le menu pause est fini
    if (!g_player->paused() || st != PS::Playing) g_pausedSince = now;
    else if (now - g_pausedSince > 900000) stopAll();  // oubliée en pause depuis un quart d'heure

    if (g_set.key >= VK_F1 && g_set.key <= VK_F12) blockGameKey(g_set.key);  // F5 change les commandes de VODKA : ici elle n'est qu'à nous
    std::vector<KeyEv> keys;
    {
        std::lock_guard<std::mutex> l(*g_kmx);
        keys.swap(g_keys);
    }
    for (auto& e : keys) handleKey(e);
    if (const ULONGLONG d = g_heldAt; d && now - d > 800) {  // touche gardée appuyée : tout s'arrête, quoi qu'il arrive
        g_heldAt = 0, g_tapAt = 0;
        g_place = g_fix = false;
        if (g_tvOn) leaveTv();
        else stopAll(), tabTo(g_tab), openApp(false);
        showNotification(T("ViceTV : tout est arrêté"));
    }
    if (g_tapAt && now - g_tapAt > 320 && !g_heldAt) g_tapAt = 0, appKey();  // pas de second appui : l'appli
    if (g_on || !g_set.pad || !playingNow()) g_padAt = 0, g_padDid = 0;  // dans l'appli, ces boutons changent d'onglet ; ailleurs, le joueur peut les couper
    if (g_padDid.exchange(0)) pauseFlip();
    if (const ULONGLONG d = g_padAt; d && now - d > 900) {
        g_padAt = 0;
        if (g_tvOn) leaveTv();
        else stopAll(), tabTo(g_tab);
        showNotification(T("ViceTV : vidéo arrêtée"));
    }
    webFrame(now);
    hush();
    phoneTick();
    heldTick(g_player->state(), now), chainTick(g_player->state(), now), qualityTick(g_player->state(), now), tellVersion();
    g_player->setLevel(g_set.level), g_player->soundOnly(g_outTo == Radio), radioTick(g_player->state());
    gameTv();
    // Un à-coup du jeu fait croire un instant que le téléphone est rangé : il l'est vraiment après huit images sans lui.
    static int gone = 0;
    if (g_ready && phoneScreenOpen()) g_phoneUp = true, gone = 0;
    else if (g_phoneUp && ++gone >= 8) g_phoneUp = false, phoneClosed();
    if (g_phoneUp) phoneSeen = now;
    static bool onPhone = false;  // ouverte sur le téléphone : elle se range avec lui
    if (!g_on || (g_tvOn && !g_remote)) onPhone = false;
    else if (g_phoneUp) onPhone = true;
    else if (onPhone && now - phoneSeen > 400) closeApp();
    if (phoneTileChosen() && g_phoneUp && !g_on && !g_place && !g_focus) g_tvOn ? remote() : (openApp(true), backToVideo()), g_dirty = true;
    // Un yt-dlp tout prêt pèse des dizaines de Mo : deux quand l'appli sert, aucun pendant qu'on regarde ou qu'on écoute, appli fermée.
    resolverWarm(g_on ? 2 : g_phoneUp || g_place || (st != PS::Idle && st != PS::Playing) || (g_openedAt && now - g_openedAt < 60000) ? 1 : 0, g_set.quality);
    if (g_on) g_openedAt = now;
    netImagePump();

    if (g_favKey) {
        g_favKey = false;
        for (auto& w : g_wd) if (w.id == g_fid) {
            const uint32_t k = g_fid - 4000;  // le même ordre que l'écran des favoris
            std::vector<Vid> v = g_favShown;
            if (k < v.size() && g_favChip == 1) {
                g_watched.erase(std::remove_if(g_watched.begin(), g_watched.end(), [&](const Watched& x) { return x.v.kind == v[k].kind && x.v.id == v[k].id; }), g_watched.end());
                saveWatched(), note(T("Retiré de l'historique"));
            } else if (k < v.size()) toggleFav(v[k]);
            break;
        }
    }

    FrameP f = g_player->frame();
    const bool small = g_on && g_page == Play && g_outTo == OnPhone;
    g_lowWanted = small;
    if (small && f && f->serial != g_vserial) {  // le téléphone n'a besoin que de 512 x 288
        static std::vector<uint32_t> mine;
        if (!f->lowOk) lowRes(*f, mine);  // les premières images ; ensuite le lecteur l'a déjà fait
        const std::vector<uint32_t>& px = f->lowOk ? f->low : mine;
        if (g_vtex < 0) g_vtex = createTextureFromPixels(px.data(), 512, 288);
        else setTexturePixels(g_vtex, px.data(), 512, 288);
        g_vserial = f->serial;
        g_dirty = true;
    }

    static bool wideShown = false;
    if (g_on && wide() && g_page != Play) g_outTo = OnPhone, g_dirty = true;  // une autre page : on revient au téléphone
    static ULONGLONG overAt = 0;
    if (!(wide() || g_outTo == Radio) || g_on || (st != PS::Ended && st != PS::Error)) overAt = now;
    else if (now - overAt > 6000) {
        if (g_outTo == Radio && st == PS::Error) showNotification((T("ViceTV, radio : ") + g_player->error()).c_str());
        stopAll();
    }  // finie, et le joueur est passé à autre chose
    const bool big = wide() && !g_tvOn && !g_place;
    if (big) wideTick(f, now);
    // l'appli : sur le téléphone s'il est sorti, sinon dans un panneau
    int want = 0;
    if (big && g_on) {
        static int layer = 0;
        static Out was = OnPhone;
        if (g_phoneUp && (!layer || was != g_outTo)) {
            was = g_outTo;
            g_ox = g_oy = 0, g_ow = g_oh = 1;
            layer = layerBegin(layer);
            rbox(0, 0, 512, 1024, kBg);
            logo(196, 330, 120);
            txtMid(g_outTo == Full ? T("Lecture en plein écran") : T("Lecture en paysage"), 256, 510, 26, kText, 1);
            txtMid(T("Retour : revenir ici"), 256, 556, 18, kGrey, 1, 0);
            layerEnd();
        }
        if (g_phoneUp) want = layer;
    } else if (g_on && (!g_tvOn || g_remote)) {
        const bool phone = g_phoneUp || onPhone;
        const bool gliding = fabsf(g_scrollTo - g_scroll) > 0.5f || fabsf(g_chipTo - g_chipX) > 0.5f;
        if (g_dirty || gliding || now >= draw) {
            draw = now + 80, g_dirty = false;
            g_scroll += (g_scrollTo - g_scroll) * 0.38f, g_chipX += (g_chipTo - g_chipX) * 0.38f;
            if (fabsf(g_scrollTo - g_scroll) <= 0.5f) g_scroll = g_scrollTo;
            int& l = phone ? appLayer : panelLayer;
            if (phone) g_ox = g_oy = 0, g_ow = g_oh = 1;
            else g_oh = 0.84f, g_ow = g_oh * 0.5f / g_aspect, g_ox = 0.985f - g_ow, g_oy = 0.13f;
            l = layerBegin(l);
            clipBegin(g_ox, g_oy, g_ow, g_oh);
            drawApp();
            clipEnd();
            layerEnd();
        }
        if (phone) want = appLayer;
        else if (panelLayer > 0) layerDraw(panelLayer, 0, 0);
    }
    if (!g_phoneUp || phoneTileLanded() || !phoneOnHome()) noTile = now;  // depuis quand l'accueil est là sans notre icône
    if (!want && g_phoneUp && !g_place && !g_focus) {
        if (phoneTileFocused()) want = nameLayer();
        else if (now - noTile > 1500) want = hintLayer();
    }
    if (want != up) phoneScreenShow(want), up = want;
    if (wideShown && !big) viewUi(nullptr), g_dirty = true;
    wideShown = big;
    if (g_tvOn || big) return;

    if (g_place) {
        aim();
        if (g_aimOk) {
            static FrameP grey;
            if (!grey) {
                grey = std::make_shared<Frame>();
                grey->w = 64, grey->h = 36, grey->serial = ~0ull, grey->t = 0, grey->px.resize(64 * 36);
                for (int y = 0; y < 36; y++) for (int x = 0; x < 64; x++) grey->px[y * 64 + x] = x < 1 || y < 1 || x > 62 || y > 34 ? 0xFFF43F6B : (x / 4 + y / 4) % 2 ? 0xFF1D212A : 0xFF2A303B;
            }
            viewFrame(f ? f : grey);
            showOnTv(g_aim, gameCam(), 1);
        } else viewSet(View{});
        g_ox = 0.5f - 0.26f, g_ow = 0.52f, g_oy = 0.035f, g_oh = 0.52f * g_aspect * 2;  // même échelle en largeur et en hauteur
        rbox(0, 0, 512, 62, 0x0E1015E6, 14);
        logo(12, 12, 38);
        txt(!g_aimOk ? T("Vise une télé ou un mur") : g_aimAuto ? T("Télé trouvée : l'image prend sa taille") : T("Vise le milieu de l'écran de la télé"), 62, 7, 17, kWhite);
        txt(T("Entrée / A : poser    P et M / RB et LB : taille    Flèches : déplacer    Retour / B : annuler"), 62, 33, 10.5f, kGrey, 0, 0);
        return;
    }

    const bool playing = st == PS::Playing || st == PS::Ended;
    float vol = g_set.volume / 100.f;
    if (playing && g_outTo == OnTv && g_tv >= 0) {
        const Tv& t = g_tvs[g_tv];
        const float d = len(playerPos() - t.c);
        if (d > 30) {  // parti : inutile de continuer à décoder
            stopAll();
            showNotification(T("ViceTV : tu es loin de la télé, lecture arrêtée"));
            return;
        }
        if (!g_focus) vol *= std::clamp(1 - (d - 3) / 17, 0.f, 1.f);
        const Cam cam = gameCam();
        cams.push_back(cam);
        if (cams.size() > 4) cams.erase(cams.begin());
        if (f && d < 40 && (g_focus || inView(t, cam))) {
            viewFrame(f);
            showOnTv(t, cams[cams.size() - 1 - std::min<size_t>(g_focus ? 0 : g_set.delay, cams.size() - 1)], 0.95f);
        } else viewSet(View{});
    } else if (playing && g_outTo == InCorner && f) {
        View v;
        v.mode = 2;
        v.rect[0] = 0.70f, v.rect[1] = 0.03f, v.rect[2] = 0.28f, v.rect[3] = 0.28f;
        viewFrame(f);
        viewSet(v);
    } else {
        viewSet(View{});
        if (g_focus) unfocus();
    }
    g_player->setVolume(vol * vol);  // l'oreille entend en logarithme
}

static std::atomic<ULONGLONG> g_beat{0};
// ---- Une seule copie à la fois. VISE range les mods dans « plugins » : après une mise à jour, l'ancienne copie y restait et la
// nouvelle allait dans « mods ». Les deux tournaient ensemble : F5 ouvrait celle qui ne jouait rien, sans mettre l'autre en pause.
struct Seul { int version; volatile LONG stop; volatile LONG64 beat; };
extern "C" __declspec(dllexport) Seul ViceTVSeul{};
static std::atomic<bool> g_double{false};
static int versionNumber() { int a = 0, b = 0; sscanf(kVersion, "%d.%d", &a, &b); return a * 1000 + b; }
static bool claimAlone() {  // faux : une copie au moins aussi récente tourne déjà
    static HMODULE all[2048];
    DWORD n = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), all, sizeof(all), &n)) return true;
    for (DWORD i = 0; i < std::min<DWORD>(n / sizeof(HMODULE), 2048); i++) {
        wchar_t p[1024];
        if (all[i] == g_mod || !GetModuleFileNameW(all[i], p, 1024)) continue;
        const wchar_t* f = wcsrchr(p, L'\\');
        f = f ? f + 1 : p;
        const size_t len = wcslen(f);
        if (len < 10 || _wcsnicmp(f, L"ViceTV", 6) || _wcsicmp(f + len - 4, L".asi")) continue;
        if (auto o = (Seul*)(void*)GetProcAddress(all[i], "ViceTVSeul")) {
            if (o->stop || !o->beat || GetTickCount64() - (ULONGLONG)o->beat > 3000) continue;  // arrêtée, ou laissée là par un rechargement des mods
            if (o->version >= ViceTVSeul.version) return false;
            InterlockedExchange(&o->stop, 1);
            tvLog("une copie plus ancienne de ViceTV tournait : arrêtée");
        } else if (!g_double.exchange(true)) {  // 3.5 ou avant : elle ne sait pas s'arrêter seule, ViceHook le fait
            scriptUnregister(all[i]);
            tvLog("ViceTV est installé en double : l'ancienne copie est arrêtée");
        }
    }
    return true;
}
static std::string doubleName() {  // où est l'autre, vu depuis le dossier du jeu
    const std::wstring mine = g_paths.dir.substr(0, g_paths.dir.find_last_of(L'\\')), game = mine.substr(0, mine.find_last_of(L'\\'));
    for (const wchar_t* d : {L"\\plugins", L"\\mods", L"\\scripts", L""})
        if (_wcsicmp((game + d).c_str(), mine.c_str()) && GetFileAttributesW((game + d + L"\\ViceTV.asi").c_str()) != INVALID_FILE_ATTRIBUTES) return utf8((std::wstring(d) + L"\\ViceTV.asi").substr(1));
    return "ViceTV.asi";
}
static void watchdog() {  // le jeu est en pause ou charge : la vidéo attend
    for (int turn = 0;; turn++) {
        Sleep(200);
        if (turn < 600 && turn % 15 == 14 && ViceTVSeul.beat && !ViceTVSeul.stop) claimAlone();  // l'autre peut être chargée après nous
        const ULONGLONG b = g_beat;
        if (b && GetTickCount64() - b > 700 && g_player->state() == PS::Playing && !g_player->paused() && !g_player->live()) g_player->setPaused(true), g_autoPaused = true;
    }
}
static const char* g_miss = nullptr;  // une fonction absente de ce ViceHook
static std::atomic<bool> g_ask{false};
static void onKeyMiss(DWORD k, WORD, BYTE, BOOL, BOOL, BOOL was, BOOL up) { if (k == (DWORD)g_set.key && !was && !up) g_ask = true; }
static void explain() {  // rien ne peut marcher : on le dit une fois au début, puis à chaque appui sur la touche de l'appli
    tvLog("ce ViceHook est incomplet (%s manque) : celui de VISE, ou un trop vieux. ViceTV ne démarre pas", g_miss);
    keyboardHandlerRegister(&onKeyMiss);
    const ULONGLONG t = GetTickCount64();
    for (bool first = true;;) {
        if ((first && GetTickCount64() - t > 8000) || g_ask.exchange(false)) first = false, showNotification(T("ViceTV a besoin du vrai ViceHook (0.29.2 ou plus). Ferme le jeu et relance Installer.bat"));
        WAIT(100);
    }
}
static void scriptMain() {
    if (g_miss) explain();
    LARGE_INTEGER t0, t1, fq;
    QueryPerformanceCounter(&t0), QueryPerformanceFrequency(&fq);
    if (!claimAlone()) {
        tvLog("une autre copie de ViceTV tourne déjà : celle-ci ne fait rien");
        InterlockedExchange(&ViceTVSeul.stop, 1);
        for (;;) WAIT(60000);
    }
    InterlockedExchange64(&ViceTVSeul.beat, (LONG64)GetTickCount64());
    keyboardHandlerRegister(&onKey);
    phoneStart();
    tvWatchStart();
    // Se mettre devant l'image du jeu et ses fonctions de télé prend du temps (ViceHook crée deux cartes graphiques
    // d'essai, et chaque accroche fait le tour des fils de Windows) : à côté, le jeu ne se fige plus au chargement.
    std::thread([] {
        LARGE_INTEGER a, b, c, d, f;
        QueryPerformanceFrequency(&f), QueryPerformanceCounter(&a);
        if (!screenStart()) tvLog("l'image du jeu n'est pas accessible : pas d'affichage sur la télé");
        QueryPerformanceCounter(&b);
        phoneScreenOpen();
        g_ready = true;
        QueryPerformanceCounter(&c);
        tvWatchHooks();
        QueryPerformanceCounter(&d);
        auto ms = [&](LARGE_INTEGER x, LARGE_INTEGER y) { return (y.QuadPart - x.QuadPart) * 1000.0 / f.QuadPart; };
        tvLog("installé à côté du jeu : image %.0f ms, téléphone %.0f ms, télés %.0f ms", ms(a, b), ms(b, c), ms(c, d));
    }).detach();
    inputClaim(g_mod, "ViceTV", &g_set.key, 1, T("ouvrir ViceTV"));
    const bool toUnpack = GetFileAttributesW((g_paths.tools + L"\\yt-dlp.zip").c_str()) != INVALID_FILE_ATTRIBUTES;
    if ((!toUnpack && GetFileAttributesW(ytdlpPath().c_str()) == INVALID_FILE_ATTRIBUTES) || GetFileAttributesW(g_paths.ffmpeg.c_str()) == INVALID_FILE_ATTRIBUTES)
        showNotification(T("ViceTV : il manque yt-dlp ou ffmpeg dans mods\\ViceTV\\tools"));
    ytdlpUnpack();
    {
        Vid v;
        for (auto& w : g_watched) if (w.v.kind == 0) { v = w.v; break; }
        resolvePrepare(v, g_set.quality);
        auto ahead = [](FrameP* o, int n) { return g_player->ahead(o, n); };
        auto shown = [] { return g_player->shown(); };
        ecranSource(ahead, shown), viewSource(ahead, shown);
    }
    checkVersion();
    DeleteFileW((g_paths.dir + L"\\ffmpeg.log").c_str());  // laissé par une ancienne version
    tvLog("ViceTV %s (%s), créé par xolde, prêt : %s ouvre l'appli, %dp, %d favoris, %d télés", kVersion, kLangs[g_lang].code, g_set.keyName.c_str(), g_set.quality, (int)g_fav.size(), (int)g_tvs.size());
    bool told = false;
    for (;;) {
        g_beat = GetTickCount64();
        InterlockedExchange64(&ViceTVSeul.beat, (LONG64)g_beat.load());
        if (ViceTVSeul.stop) {  // une copie plus récente a pris la place
            stopAll(), openApp(false), webClose();
            for (;;) WAIT(60000);
        }
        static bool saidDouble = false;
        if (g_double && !saidDouble) saidDouble = true, showNotification((T("ViceTV est installé en double. Ferme le jeu et supprime ") + doubleName()).c_str());
        tick();
        if (!told) told = true, QueryPerformanceCounter(&t1), tvLog("premier passage : %.0f ms", (t1.QuadPart - t0.QuadPart) * 1000.0 / fq.QuadPart);
        WAIT(0);
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_mod = module;
        g_miss = lateLoad();
        ViceTVSeul.version = versionNumber();
        if (HMODULE o = GetModuleHandleW(L"ViceTV.asi"); !g_miss && o && o != module && !GetProcAddress(o, "ViceTVSeul")) g_double = true, scriptUnregister(o);  // une 3.5 ou plus vieille chargée avant nous : elle ne démarre même pas
        HMODULE pin;  // nos fils tournent encore si ViceHook recharge les mods : le code doit rester là
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&scriptMain, &pin);
        wchar_t p[1024];
        GetModuleFileNameW(module, p, 1024);
        std::wstring d = p;
        d = d.substr(0, d.find_last_of(L"\\/"));
        g_paths.dir = d + L"\\ViceTV";
        g_paths.tools = g_paths.dir + L"\\tools";  // les nôtres, sinon ceux du mod radio
        if (GetFileAttributesW((g_paths.tools + L"\\yt-dlp.exe").c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((g_paths.tools + L"\\yt-dlp.zip").c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((g_paths.tools + L"\\yt-dlp").c_str()) == INVALID_FILE_ATTRIBUTES && GetFileAttributesW((d + L"\\gta6-custom-radio\\tools\\yt-dlp.exe").c_str()) != INVALID_FILE_ATTRIBUTES)
            g_paths.tools = d + L"\\gta6-custom-radio\\tools";
        g_paths.ytdlp = g_paths.tools + L"\\yt-dlp.exe", g_paths.ffmpeg = g_paths.tools + L"\\ffmpeg.exe";
        CreateDirectoryW(g_paths.dir.c_str(), nullptr);
        CreateDirectoryW((g_paths.dir + L"\\cache").c_str(), nullptr);
        g_player = new Player, g_sug = new Suggest, g_kmx = new std::mutex;
        loadSettings(), loadFav(), loadWatched(), loadTvs(), loadAdj();
        for (auto& l : split(readAll(g_paths.dir + L"\\chaines.txt"), "\n")) if (goodChannel(trim(l)) && g_seenChans.size() < 12) g_seenChans.push_back(trim(l));
        for (auto& l : split(readAll(g_paths.dir + L"\\recherches.txt"), "\n")) if (!trim(l).empty() && g_history.size() < 8) g_history.push_back(trim(l));
        for (auto& l : split(readAll(g_paths.dir + L"\\sites.txt"), "\n")) if (!trim(l).empty() && g_sites.size() < 8) g_sites.push_back(trim(l));
        saveSettings();
        scriptRegister(module, scriptMain);
        scriptRegisterAdditionalThread(module, [] { std::thread(watchdog).detach(); });
    } else if (reason == DLL_PROCESS_DETACH) scriptUnregister(module);
    return TRUE;
}
