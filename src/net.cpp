#include "net.h"
#include "lang.h"
#include <wincodec.h>
#include <winhttp.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <functional>
#include <list>
#include <map>
#include <set>
#include "json.h"
#include "main.h"

static HINTERNET session() {
    static HINTERNET s = [] {
        HINTERNET h = WinHttpOpen(L"Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/149.0.0.0 Safari/537.36",
                                  WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
        DWORD all = WINHTTP_DECOMPRESSION_FLAG_ALL;
        WinHttpSetOption(h, WINHTTP_OPTION_DECOMPRESSION, &all, sizeof(all));
        return h;
    }();
    return s;
}
static HINTERNET hostOf(const std::wstring& name, INTERNET_PORT port) {  // une connexion par site, gardée ouverte
    static std::mutex mx;
    static std::map<std::wstring, HINTERNET> all;
    std::lock_guard<std::mutex> l(mx);
    HINTERNET& h = all[name + L":" + std::to_wstring(port)];
    if (!h) h = WinHttpConnect(session(), name.c_str(), port, 0);
    return h;
}
int http(const std::string& url, const std::string& body, const std::vector<std::string>& headers, std::string& out, int timeoutMs) {
    out.clear();
    std::wstring u = wide(url);
    URL_COMPONENTS c{};
    c.dwStructSize = sizeof(c);
    wchar_t host[256];
    c.lpszHostName = host, c.dwHostNameLength = 256, c.dwUrlPathLength = 1, c.dwExtraInfoLength = 1;
    if (!WinHttpCrackUrl(u.c_str(), 0, 0, &c)) return 0;
    const std::wstring path = c.lpszUrlPath ? std::wstring(c.lpszUrlPath) : L"/";
    HINTERNET h = hostOf(host, c.nPort);
    HINTERNET r = h ? WinHttpOpenRequest(h, body.empty() ? L"GET" : L"POST", path.c_str(), nullptr, nullptr, nullptr, c.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (!r) return 0;
    WinHttpSetTimeouts(r, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    std::wstring hs;
    for (auto& x : headers) hs += wide(x) + L"\r\n";
    DWORD code = 0, n = sizeof(code);
    if (WinHttpSendRequest(r, hs.empty() ? nullptr : hs.c_str(), (DWORD)-1, body.empty() ? nullptr : (void*)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) && WinHttpReceiveResponse(r, nullptr)) {
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
        char b[16384];
        while (out.size() < 8u << 20 && WinHttpReadData(r, b, sizeof(b), &n) && n) out.append(b, n);
    }
    WinHttpCloseHandle(r);
    return (int)code;
}

bool goodChannel(const std::string& s) {
    if (s.empty() || s.size() > 25) return false;
    for (unsigned char c : s) if (!(isalnum(c) || c == '_')) return false;
    return true;
}
bool goodVideo(const std::string& s) {
    if (s.size() != 11) return false;
    for (unsigned char c : s) if (!(isalnum(c) || c == '_' || c == '-')) return false;
    return true;
}
bool goodLink(const std::string& s) {
    if (s.size() > 2000 || (s.rfind("https://", 0) != 0 && s.rfind("http://", 0) != 0)) return false;
    for (unsigned char c : s) if (c <= ' ' || c == '"' || c == '\\') return false;
    return true;
}

// ---- YouTube : recherche
static std::string esc(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += (char)c;
        else o += c < ' ' ? ' ' : (char)c;
    }
    return o;
}
static std::string trimEnd(std::string s) { while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back(); return s; }
static std::string runs(const J& j) {
    if (j["simpleText"]) return j["simpleText"].str();
    std::string s;
    for (auto& r : j["runs"].a) s += r["text"].str();
    return s;
}
static std::string clean(std::string s) {  // espaces insécables et retours à la ligne
    std::string o;
    for (size_t i = 0; i < s.size(); i++) {
        if ((unsigned char)s[i] == 0xC2 && i + 1 < s.size() && (unsigned char)s[i + 1] == 0xA0) o += ' ', i++;
        else if ((unsigned char)s[i] == 0xE2 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0x80 && (unsigned char)s[i + 2] == 0xAF) o += ' ', i += 2;
        else o += (unsigned char)s[i] < ' ' ? ' ' : s[i];
    }
    return o;
}
static void videos(const J& j, std::vector<Vid>& out) {
    if (j.t == J::Arr) for (auto& x : j.a) videos(x, out);
    if (j.t != J::Obj) return;
    for (auto& p : j.o) {
        if (p.first != "videoRenderer") { videos(p.second, out); continue; }
        const J& v = p.second;
        Vid i;
        i.id = v["videoId"].str();
        if (!goodVideo(i.id)) continue;
        i.title = clean(runs(v["title"])), i.channel = clean(runs(v["ownerText"]));
        i.len = runs(v["lengthText"]);
        for (auto& b : v["badges"].a) if (b["metadataBadgeRenderer"]["style"].str().find("LIVE") != std::string::npos) i.live = true;
        for (auto& b : v["thumbnailOverlays"].a) if (b["thumbnailOverlayTimeStatusRenderer"]["style"].str() == "LIVE") i.live = true;
        const std::string views = clean(runs(v["shortViewCountText"])), date = clean(runs(v["publishedTimeText"]));
        i.meta = views + (views.empty() || date.empty() ? "" : "  ·  ") + date;
        for (auto& t : v["thumbnail"]["thumbnails"].a) if (i.thumb.empty() || t["width"].n <= 720) i.thumb = t["url"].str();
        i.avatar = v["channelThumbnailSupportedRenderers"]["channelThumbnailWithLinkRenderer"]["thumbnail"]["thumbnails"][0]["url"].str();
        out.push_back(i);
    }
}
bool youtubeSearch(const std::string& words, const char* params, std::vector<Vid>& out, std::string& err) {
    out.clear();
    const ULONGLONG t0 = GetTickCount64();
    std::string r;
    int code = http("https://www.youtube.com/youtubei/v1/search?prettyPrint=false",
                    std::string("{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"2.20261201.01.00\",\"hl\":\"") + (g_lang ? "en\",\"gl\":\"US" : "fr\",\"gl\":\"FR") + "\"}},\"query\":\"" + esc(words) + "\",\"params\":\"" + params + "\"}",
                    {"Content-Type: application/json"}, r);
    if (code == 200) videos(J::parse(r), out);
    if (out.empty()) {  // YouTube a changé quelque chose : l'outil, plus lent, sait encore faire
        std::wstring cmd = quoteArg(ytdlpPath()) + L" --ignore-config --no-warnings --encoding utf-8 --socket-timeout 15 --flat-playlist --print " +
                           quoteArg(L"%(id)s|~|%(duration_string)s|~|%(live_status)s|~|%(channel)s|~|%(title)s") + L" -- " + quoteArg(L"ytsearch15:" + wide(words));
        std::string o;
        int c2 = runCapture(cmd, o, 30000, nullptr);
        size_t a = 0;
        while (a < o.size()) {
            size_t b = o.find('\n', a);
            if (b == std::string::npos) b = o.size();
            std::string l = o.substr(a, b - a);
            a = b + 1;
            std::vector<std::string> p;
            size_t x = 0, y;
            while ((y = l.find("|~|", x)) != std::string::npos) p.push_back(l.substr(x, y - x)), x = y + 3;
            p.push_back(l.substr(x));
            if (p.size() < 5 || !goodVideo(p[0])) continue;
            Vid i;
            i.id = p[0], i.len = p[1] == "NA" ? "" : p[1], i.live = p[2] == "is_live", i.channel = p[3] == "NA" ? "" : p[3], i.title = clean(p[4]);
            i.thumb = "https://i.ytimg.com/vi/" + i.id + "/mqdefault.jpg";
            out.push_back(i);
        }
        if (out.empty()) err = code == 0 && c2 ? T("Pas de connexion internet") : T("Aucun résultat");
    }
    tvLog("recherche : %d vidéos, http %d, %llu ms", (int)out.size(), code, GetTickCount64() - t0);
    return !out.empty();
}
// ---- YouTube : playlists. Publiques ou non répertoriées ; les privées demandent un compte, que ViceTV n'a pas.
bool goodPlaylist(const std::string& s) {
    if (s.size() < 10 || s.size() > 80) return false;
    for (unsigned char c : s) if (!(isalnum(c) || c == '_' || c == '-')) return false;
    return s != "WL" && s != "LL";
}
static std::string client() { return std::string("{\"context\":{\"client\":{\"clientName\":\"WEB\",\"clientVersion\":\"2.20261201.01.00\",\"hl\":\"") + (g_lang ? "en\",\"gl\":\"US" : "fr\",\"gl\":\"FR") + "\"}},"; }
static void lists(const J& j, std::vector<Vid>& out) {
    if (j.t == J::Arr) for (auto& x : j.a) lists(x, out);
    if (j.t != J::Obj) return;
    for (auto& p : j.o) {
        const J& v = p.second;
        if (p.first != "lockupViewModel") { lists(v, out); continue; }
        if (v["contentType"].str() != "LOCKUP_CONTENT_TYPE_PLAYLIST") continue;
        Vid i;
        i.kind = 5, i.id = v["contentId"].str();
        if (!goodPlaylist(i.id)) continue;
        const J& m = v["metadata"]["lockupMetadataViewModel"];
        const J& t = v["contentImage"]["collectionThumbnailViewModel"]["primaryThumbnail"]["thumbnailViewModel"];
        i.title = clean(m["title"]["content"].str()), i.channel = clean(m["metadata"]["contentMetadataViewModel"]["metadataRows"][0]["metadataParts"][0]["text"]["content"].str());
        for (auto& x : t["image"]["sources"].a) if (i.thumb.empty() || x["width"].n <= 720) i.thumb = x["url"].str();
        for (auto& o : t["overlays"].a) for (auto& b : o["thumbnailOverlayBadgeViewModel"]["thumbnailBadges"].a) if (i.len.empty()) i.len = clean(b["thumbnailBadgeViewModel"]["text"].str());
        out.push_back(i);
    }
}
bool youtubeLists(const std::string& words, std::vector<Vid>& out, std::string& err) {
    out.clear();
    std::string r;
    const int code = http("https://www.youtube.com/youtubei/v1/search?prettyPrint=false", client() + "\"query\":\"" + esc(words) + "\",\"params\":\"EgIQAw%3D%3D\"}", {"Content-Type: application/json"}, r);
    if (code == 200) lists(J::parse(r), out);
    if (out.empty()) err = code ? T("Aucun résultat") : T("Pas de connexion internet");
    tvLog("recherche : %d playlists, http %d", (int)out.size(), code);
    return !out.empty();
}
bool youtubeList(const std::string& id, std::vector<Vid>& out, std::string& title, std::string& err) {
    out.clear();
    if (!goodPlaylist(id)) return err = T("Adresse invalide"), false;
    const ULONGLONG t0 = GetTickCount64();
    // un « mix » (RD et l'identifiant d'une vidéo) n'existe qu'à partir de cette vidéo
    const std::string first = id.rfind("RD", 0) == 0 && goodVideo(id.substr(id.size() - 11)) ? ",\"videoId\":\"" + id.substr(id.size() - 11) + "\"" : "";
    std::string r;
    const int code = http("https://www.youtube.com/youtubei/v1/next?prettyPrint=false", client() + "\"playlistId\":\"" + id + "\"" + first + "}", {"Content-Type: application/json"}, r);
    const J j = J::parse(r);
    const J& p = j["contents"]["twoColumnWatchNextResults"]["playlist"]["playlist"];
    title = clean(p["title"].str());
    for (auto& c : p["contents"].a) {
        const J& v = c["playlistPanelVideoRenderer"];
        Vid i;
        i.id = v["videoId"].str(), i.len = runs(v["lengthText"]);
        if (!goodVideo(i.id) || i.len.empty()) continue;  // supprimée ou privée : pas de durée
        i.title = clean(runs(v["title"])), i.channel = clean(runs(v["longBylineText"]));
        i.thumb = "https://i.ytimg.com/vi/" + i.id + "/mqdefault.jpg";
        out.push_back(i);
    }
    if (out.empty()) err = code == 200 ? T("Playlist vide, privée ou introuvable") : T("Pas de connexion internet");
    tvLog("playlist : %d vidéos, http %d, %llu ms", (int)out.size(), code, GetTickCount64() - t0);
    return !out.empty();
}
std::string latestVersion() {
    std::string r;
#ifdef TESTVER
    const char* at = "http://127.0.0.1:8099/rel.json";
#else
    const char* at = "https://api.github.com/repos/xolde50-spec/ViceTV/releases/latest";
#endif
    if (http(at, "", {"Accept: application/vnd.github+json"}, r, 8000) != 200) return "";
    std::string t = J::parse(r)["tag_name"].str();
    if (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t.erase(0, 1);
    if (t.empty() || t.size() > 8 || t.find_first_not_of("0123456789.") != std::string::npos) return "";
    return t;
}
static std::string urlEnc(const std::string& s) {
    std::string o;
    char b[8];
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
        else snprintf(b, sizeof(b), "%%%02X", c), o += b;
    }
    return o;
}
std::vector<std::string> youtubeSuggest(const std::string& words) {
    std::vector<std::string> v;
    std::string r;
    J j;
    if (http("https://suggestqueries.google.com/complete/search?client=firefox&ds=yt&oe=utf-8&" + std::string(g_lang ? "hl=en&gl=US" : "hl=fr&gl=FR") + "&q=" + urlEnc(words), "", {}, r, 4000) == 200)
        for (auto& s : (j = J::parse(r))[1].a) if (v.size() < 6) v.push_back(clean(s.str()));
    return v;
}

// ---- Twitch
static J gql(const std::string& body) {
    std::string r;
    if (http("https://gql.twitch.tv/gql", body, {"Client-Id: kimne78kx3ncx6brgo4mv6wki5h1ko", "Content-Type: application/json"}, r) != 200) return J();
    return J::parse(r)["data"];
}
static std::string people(double n) {
    char b[32];
    if (n >= 1000) snprintf(b, sizeof(b), "%.1f k", n / 1000);
    else snprintf(b, sizeof(b), "%.0f", n);
    for (char* p = b; *p; p++) if (*p == '.' && !g_lang) *p = ',';
    return b;
}
static void fillLive(Vid& v, const J& s) {
    v.live = true;
    v.title = clean(s["title"].str());
    const std::string g = s["game"]["displayName"].str();
    v.meta = people(s["viewersCount"].n) + T(" spectateurs") + (g.empty() ? "" : "  ·  " + g);
    v.thumb = s["previewImageURL"].str();
}
bool twitchTop(std::vector<Vid>& out, std::string& err) {
    out.clear();
    const ULONGLONG t0 = GetTickCount64();
    J d = gql(std::string("{\"query\":\"query{streams(first:24,options:{sort:VIEWER_COUNT,broadcasterLanguages:[") + (g_lang ? "EN" : "FR") + "]}){edges{node{title viewersCount previewImageURL(width:640,height:360) "
              "broadcaster{login displayName profileImageURL(width:70)} game{displayName}}}}}\"}");
    for (auto& e : d["streams"]["edges"].a) {
        const J& n = e["node"];
        Vid v;
        v.kind = 1, v.id = n["broadcaster"]["login"].str(), v.channel = n["broadcaster"]["displayName"].str(), v.avatar = n["broadcaster"]["profileImageURL"].str();
        if (!goodChannel(v.id)) continue;
        fillLive(v, n);
        out.push_back(v);
    }
    if (out.empty()) err = T("Twitch ne répond pas");
    tvLog("twitch : %d directs, %llu ms", (int)out.size(), GetTickCount64() - t0);
    return !out.empty();
}
void twitchStatus(std::vector<Vid>& u) {
    std::string l;
    for (auto& v : u) if (v.kind == 1 && goodChannel(v.id)) l += (l.empty() ? "\\\"" : ",\\\"") + v.id + "\\\"";
    if (l.empty()) return;
    J d = gql("{\"query\":\"query{users(logins:[" + l + "]){login displayName profileImageURL(width:70) stream{title viewersCount previewImageURL(width:640,height:360) game{displayName}}}}\"}");
    for (auto& n : d["users"].a)
        for (auto& v : u)
            if (v.kind == 1 && v.id == n["login"].str()) {
                v.channel = n["displayName"].str(), v.avatar = n["profileImageURL"].str();
                if (n["stream"].t == J::Obj) fillLive(v, n["stream"]);
                else v.live = false, v.meta = T("Hors ligne"), v.title = v.channel, v.thumb.clear();
            }
}

static std::string count(double n) {  // 850, 9,4 k, 121 k, 1,7 M
    char b[32];
    if (n >= 999500) snprintf(b, sizeof(b), n >= 9950000 ? "%.0f M" : "%.1f M", n / 1e6);
    else if (n >= 1000) snprintf(b, sizeof(b), n >= 9950 ? "%.0f k" : "%.1f k", n / 1000);
    else snprintf(b, sizeof(b), "%.0f", n);
    for (char* p = b; *p; p++) if (*p == '.' && !g_lang) *p = ',';
    return b;
}
static std::string lenText(double t) {
    const int s = (int)t;
    char b[32];
    if (s >= 3600) snprintf(b, sizeof(b), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, sizeof(b), "%d:%02d", s / 60, s % 60);
    return b;
}
static std::string ago(const std::string& iso) {  // 2026-12-22T16:45:08Z -> « il y a 1 jour »
    SYSTEMTIME t{};
    int y, m, d, h, i, s;
    if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &h, &i, &s) != 6) return "";
    t.wYear = y, t.wMonth = m, t.wDay = d, t.wHour = h, t.wMinute = i, t.wSecond = s;
    FILETIME a, b;
    if (!SystemTimeToFileTime(&t, &a)) return "";
    GetSystemTimeAsFileTime(&b);
    const double dt = std::max(0.0, ((double)(uint64_t(b.dwHighDateTime) << 32 | b.dwLowDateTime) - (double)(uint64_t(a.dwHighDateTime) << 32 | a.dwLowDateTime)) / 1e7);
    struct { double unit; const char *one, *more; } u[] = {{31557600, "an", "ans"}, {2629800, "mois", "mois"}, {604800, "semaine", "semaines"}, {86400, "jour", "jours"}, {3600, "heure", "heures"}, {60, "minute", "minutes"}};
    if (g_lang) {
        const char* en[] = {"year", "month", "week", "day", "hour", "minute"};
        for (int k = 0; k < 6; k++) if (const int c = (int)(dt / u[k].unit)) return std::to_string(c) + " " + en[k] + (c > 1 ? "s" : "") + " ago";
        return "just now";
    }
    for (auto& x : u) if (dt >= x.unit) return "il y a " + std::to_string((int)(dt / x.unit)) + " " + (dt / x.unit < 2 ? x.one : x.more);
    return "à l'instant";
}
static std::string join(std::initializer_list<std::string> v) {
    std::string o;
    for (auto& x : v) if (!x.empty()) o += (o.empty() ? "" : "  ·  ") + x;
    return o;
}
static void subsOnly(std::vector<Vid>& v) {  // beaucoup de chaînes gardent leurs rediffusions pour leurs abonnés : autant le dire dans la liste
    std::string q;
    const size_t n = std::min<size_t>(v.size(), 15);  // Twitch n'accepte pas plus de 15 questions d'un coup
    for (size_t i = 0; i < n; i++) q += "v" + std::to_string(i) + ":videoPlaybackAccessToken(id:\\\"" + v[i].id + "\\\",params:{platform:\\\"web\\\",playerBackend:\\\"mediaplayer\\\",playerType:\\\"site\\\"}){value} ";
    if (q.empty()) return;
    J d = gql("{\"query\":\"query{" + q + "}\"}");
    bool no = false;
    for (size_t i = 0; i < v.size(); i++) {
        if (i < n) no = !J::parse(d[("v" + std::to_string(i)).c_str()]["value"].str())["chansub"]["restricted_bitrates"].a.empty();
        if (no) v[i].meta = join({T("Abonnés"), v[i].meta});
    }
}
bool twitchChannel(const std::string& login0, Channel& o, std::string& err) {
    o = Channel{}, err.clear();
    std::string login = login0;
    for (char& c : login) c = (char)tolower((unsigned char)c);
    if (!goodChannel(login)) return err = T("Nom de chaîne invalide"), false;
    const ULONGLONG t0 = GetTickCount64();
    const std::string vid = "{edges{node{id title status lengthSeconds viewCount publishedAt previewThumbnailURL(width:640,height:360) game{displayName}}}} ",
                      clip = "{edges{node{slug title viewCount durationSeconds createdAt thumbnailURL(width:480,height:272) game{displayName}}}} ";
    J d = gql("{\"query\":\"query{user(login:\\\"" + login + "\\\"){displayName description followers{totalCount} profileImageURL(width:70) lastBroadcast{startedAt title game{displayName}} "
              "stream{title viewersCount previewImageURL(width:640,height:360) game{displayName}} vods:videos(first:20,type:ARCHIVE,sort:TIME)" + vid +
              "best:videos(first:20,type:HIGHLIGHT,sort:TIME)" + vid + "clips(first:20,criteria:{period:LAST_MONTH})" + clip + "old:clips(first:20,criteria:{period:ALL_TIME})" + clip + "}}\"}");
    if (!d) return err = T("Twitch ne répond pas"), false;
    const J& u = d["user"];
    if (u.t != J::Obj) return err = T("Cette chaîne n'existe pas"), false;
    o.login = login, o.name = u["displayName"].str(), o.about = clean(u["description"].str()), o.avatar = u["profileImageURL"].str();
    o.followers = count(u["followers"]["totalCount"].n) + " followers";
    const J& lb = u["lastBroadcast"];
    o.last = join({ago(lb["startedAt"].str()), lb["game"]["displayName"].str()});
    auto base = [&](int kind) {
        Vid v;
        v.kind = kind, v.login = login, v.channel = o.name, v.avatar = o.avatar;
        return v;
    };
    if (u["stream"].t == J::Obj) {
        o.live = true, o.stream = base(1), o.stream.id = login;
        fillLive(o.stream, u["stream"]);
    }
    for (auto& e : (u["vods"]["edges"].a.empty() ? u["best"] : u["vods"])["edges"].a) {
        const J& n = e["node"];
        Vid v = base(3);
        v.id = n["id"].str(), v.title = clean(n["title"].str()), v.len = lenText(n["lengthSeconds"].n), v.thumb = n["previewThumbnailURL"].str();
        v.meta = join({n["status"].str() == "RECORDING" ? T("En cours") : "", count(n["viewCount"].n) + T(" vues"), ago(n["publishedAt"].str())});
        if (!v.id.empty() && v.id.find_first_not_of("0123456789") == std::string::npos) o.vods.push_back(v);
    }
    for (auto& e : (u["clips"]["edges"].a.empty() ? u["old"] : u["clips"])["edges"].a) {
        const J& n = e["node"];
        Vid v = base(4);
        v.id = n["slug"].str(), v.title = clean(n["title"].str()), v.len = lenText(n["durationSeconds"].n), v.thumb = n["thumbnailURL"].str();
        v.meta = join({count(n["viewCount"].n) + T(" vues"), ago(n["createdAt"].str())});
        if (!v.id.empty() && v.id.find_first_of("\"\\ ") == std::string::npos) o.clips.push_back(v);
    }
    subsOnly(o.vods);
    tvLog("twitch : chaîne %s, %d rediffusions, %d clips, %llu ms", login.c_str(), (int)o.vods.size(), (int)o.clips.size(), GetTickCount64() - t0);
    return true;
}

// ---- Images
struct Img { int state = 0; std::vector<uint32_t> px; int w = 0, h = 0, tex = -1; ULONGLONG used = 0; };  // 0 demandée, 1 prête, 2 texture, 3 ratée
struct ImgJob { std::string key, url; int w, h, r; bool mem; };
static std::mutex g_im;
static std::condition_variable g_icv;
static std::map<std::string, Img> g_imgs;
struct Mem { std::shared_ptr<const Bits> b; bool busy = true; ULONGLONG used = 0; };
static std::map<std::string, Mem> g_mem;  // celles gardées en mémoire (dessin sur la télé)
constexpr size_t kMemMax = 60;
static std::list<ImgJob> g_jobs;
static std::vector<int> g_freeTex;
static int g_texN = 0;
constexpr int kTexMax = 56;

static bool decode(const std::string& data, int w, int h, int r, std::vector<uint32_t>& px) {
    static thread_local IWICImagingFactory* f = nullptr;
    if (!f) {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    }
    IWICStream* st = nullptr;
    IWICBitmapDecoder* d = nullptr;
    IWICBitmapFrameDecode* fr = nullptr;
    IWICFormatConverter* c = nullptr;
    IWICBitmapScaler* sc = nullptr;
    UINT iw = 0, ih = 0;
    bool ok = SUCCEEDED(f->CreateStream(&st)) && SUCCEEDED(st->InitializeFromMemory((BYTE*)data.data(), (DWORD)data.size())) &&
              SUCCEEDED(f->CreateDecoderFromStream(st, nullptr, WICDecodeMetadataCacheOnDemand, &d)) && SUCCEEDED(d->GetFrame(0, &fr)) && SUCCEEDED(fr->GetSize(&iw, &ih)) && iw && ih;
    if (ok) {
        const float k = std::max(w / float(iw), h / float(ih));  // remplit, le reste est coupé
        const UINT sw = std::max<UINT>(w, lroundf(iw * k)), sh = std::max<UINT>(h, lroundf(ih * k));
        WICRect rc{(INT)(sw - w) / 2, (INT)(sh - h) / 2, w, h};
        px.resize(size_t(w) * h);
        ok = SUCCEEDED(f->CreateFormatConverter(&c)) && SUCCEEDED(c->Initialize(fr, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(f->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(c, sw, sh, WICBitmapInterpolationModeFant)) &&
             SUCCEEDED(sc->CopyPixels(&rc, w * 4, w * h * 4, (BYTE*)px.data()));
    }
    if (sc) sc->Release();
    if (c) c->Release();
    if (fr) fr->Release();
    if (d) d->Release();
    if (st) st->Release();
    if (ok && r > 0)
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                const float cx = x + 0.5f < r ? r - x - 0.5f : x + 0.5f > w - r ? x + 0.5f - (w - r) : 0, cy = y + 0.5f < r ? r - y - 0.5f : y + 0.5f > h - r ? y + 0.5f - (h - r) : 0;
                if (cx <= 0 || cy <= 0) continue;
                const float a = std::clamp(r + 0.5f - std::sqrt(cx * cx + cy * cy), 0.f, 1.f);
                if (a >= 1) continue;
                uint32_t& p = px[size_t(y) * w + x];
                uint32_t o = 0;
                for (int s = 0; s < 32; s += 8) o |= uint32_t(((p >> s) & 255) * a + 0.5f) << s;
                p = o;
            }
    return ok;
}
static bool imageHost(const std::string& u) {  // seulement les sites des vignettes
    for (const char* h : {"https://i.ytimg.com/", "https://i9.ytimg.com/", "https://yt3.ggpht.com/", "https://yt3.googleusercontent.com/", "https://static-cdn.jtvnw.net/"}) if (u.rfind(h, 0) == 0) return true;
    return false;
}
static void imageThread() {
    for (;;) {
        ImgJob j;
        {
            std::unique_lock<std::mutex> l(g_im);
            g_icv.wait(l, [] { return !g_jobs.empty(); });
            j = g_jobs.back();  // la dernière demandée est celle qu'on regarde
            g_jobs.pop_back();
        }
        std::string d;
        std::vector<uint32_t> px;
        auto get = [&](const std::string& u) { return http(u, "", {"Accept: image/jpeg,image/png"}, d, 6000) == 200 && decode(d, j.w, j.h, j.r, px); };
        bool ok = get(j.url);
        const size_t p = j.url.find("ytimg.com/vi/");
        if (!ok && p != std::string::npos && j.url.size() > p + 24) ok = get("https://i.ytimg.com/vi/" + j.url.substr(p + 13, 11) + "/mqdefault.jpg");  // toutes les vidéos ont celle-là
        std::lock_guard<std::mutex> l(g_im);
        if (j.mem) {
            Mem& m = g_mem[j.key];
            m.busy = false, m.used = GetTickCount64();
            if (ok) {
                auto b = std::make_shared<Bits>();
                b->w = j.w, b->h = j.h, b->px.swap(px);
                m.b = b;
            }
            continue;
        }
        Img& i = g_imgs[j.key];
        i.state = ok ? 1 : 3, i.px.swap(px), i.w = j.w, i.h = j.h;
        if (!ok) i.used = GetTickCount64();
    }
}
static std::string imageUrl(const std::string& url0) {  // vide : pas un site de vignettes
    std::string url = url0.rfind("//", 0) == 0 ? "https:" + url0 : url0;
    if (url.find("ytimg.com/") != std::string::npos) url = url.substr(0, url.find('?'));  // avec ses options, YouTube rend parfois du webp, que Windows ne lit pas toujours
    return imageHost(url) ? url : "";
}
static void askImage(const ImgJob& j) {  // g_im est pris
    static bool started = false;
    if (!started) {
        started = true;
        for (int i = 0; i < 4; i++) std::thread(imageThread).detach();
    }
    g_jobs.push_back(j);
    if (g_jobs.size() > 40) {
        if (g_jobs.front().mem) g_mem.erase(g_jobs.front().key);
        else g_imgs.erase(g_jobs.front().key);
        g_jobs.pop_front();
    }
    g_icv.notify_one();
}
std::shared_ptr<const Bits> netBits(const std::string& url0, int w, int h, int r) {
    const std::string url = imageUrl(url0);
    if (url.empty()) return nullptr;
    const std::string key = std::to_string(w) + "x" + std::to_string(h) + "/" + std::to_string(r) + " " + url;
    const ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> l(g_im);
    auto it = g_mem.find(key);
    if (it != g_mem.end() && !it->second.b && !it->second.busy && now - it->second.used > 20000) g_mem.erase(it), it = g_mem.end();  // ratée : on retente
    if (it != g_mem.end()) {
        if (it->second.b) it->second.used = now;
        return it->second.b;
    }
    while (g_mem.size() >= kMemMax) {
        auto old = g_mem.end();
        for (auto q = g_mem.begin(); q != g_mem.end(); ++q) if (!q->second.busy && (old == g_mem.end() || q->second.used < old->second.used)) old = q;
        if (old == g_mem.end()) break;
        g_mem.erase(old);
    }
    g_mem[key].used = now;
    askImage({key, url, w, h, r, true});
    return nullptr;
}
int netImage(const std::string& url0, int w, int h, int r) {
    const std::string url = imageUrl(url0);
    if (url.empty()) return -1;
    const std::string key = std::to_string(w) + "x" + std::to_string(h) + "/" + std::to_string(r) + " " + url;
    std::lock_guard<std::mutex> l(g_im);
    auto it = g_imgs.find(key);
    if (it != g_imgs.end() && it->second.state == 3) {  // ratée : on retente plus tard
        if (GetTickCount64() - it->second.used < 20000) return -1;
        g_imgs.erase(it), it = g_imgs.end();
    }
    if (it == g_imgs.end()) {
        if (g_imgs.size() > 400)
            for (auto q = g_imgs.begin(); q != g_imgs.end();) q = q->second.state == 3 ? g_imgs.erase(q) : std::next(q);
        g_imgs[key].used = GetTickCount64();
        askImage({key, url, w, h, r, false});
        return -1;
    }
    it->second.used = GetTickCount64();
    return it->second.state == 2 ? it->second.tex : -1;
}
void netImagePump() {
    std::lock_guard<std::mutex> l(g_im);
    int n = 0;
    for (auto& p : g_imgs) {
        Img& i = p.second;
        if (i.state != 1) continue;
        if (g_texN < kTexMax) i.tex = createTextureFromPixels(i.px.data(), i.w, i.h), g_texN++;
        else {  // la plus ancienne laisse sa place
            auto old = g_imgs.end();
            for (auto q = g_imgs.begin(); q != g_imgs.end(); ++q) if (q->second.state == 2 && (old == g_imgs.end() || q->second.used < old->second.used)) old = q;
            if (old == g_imgs.end()) return;
            i.tex = old->second.tex;
            g_imgs.erase(old);
            setTexturePixels(i.tex, i.px.data(), i.w, i.h);
        }
        i.state = i.tex >= 0 ? 2 : 3;
        std::vector<uint32_t>().swap(i.px);
        if (++n == 2) return;
    }
}
int solidTexture(const std::vector<uint32_t>& px, int w, int h) { return createTextureFromPixels(px.data(), w, h); }

// ---- L'adresse des flux
static std::vector<std::string> linesOf(const std::string& s) {
    std::vector<std::string> v;
    size_t a = 0;
    while (a < s.size()) {
        size_t b = s.find('\n', a);
        if (b == std::string::npos) b = s.size();
        std::string l = s.substr(a, b - a);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        if (!l.empty()) v.push_back(l);
        a = b + 1;
    }
    return v;
}
// YouTube a demandé une vérification : on ne prépare plus rien d'avance pendant un moment.
static std::atomic<ULONGLONG> g_calm{0};
static bool readTool(const std::string& out, int code, Stream& s) {
    std::vector<std::string> u;
    std::string err;
    for (const std::string& l : linesOf(out)) {
        if (l.rfind("T|", 0) == 0) s.title = clean(l.substr(2));
        else if (l.rfind("C|", 0) == 0) s.channel = l.substr(2) == "NA" ? "" : clean(l.substr(2));
        else if (l.rfind("L|", 0) == 0) s.live = l == "L|True";
        else if (l.rfind("D|", 0) == 0) s.duration = atof(l.c_str() + 2);
        else if (l.rfind("Q|", 0) == 0) { s.height = atoi(l.c_str() + 2); tvLog("YouTube donne du %s (hauteur, images par seconde)", l.c_str() + 2); }
        else if (l.rfind("W|", 0) == 0) {  // une pub ouvre la vidéo : YouTube refuse la lecture tant qu'elle ne serait pas passée
            for (const char* p = l.c_str() + 2; *p;) {
                if (*p < '0' || *p > '9') { p++; continue; }
                char* e = nullptr;
                s.ready = std::max(s.ready, strtoll(p, &e, 10)), p = e;
            }
            if (s.ready > time(nullptr) + 60) s.ready = time(nullptr) + 60;
        } else if (l.rfind("A|", 0) == 0) s.ua = l.substr(2) == "NA" ? "" : l.substr(2);
        else if (l.rfind("http://", 0) == 0 || l.rfind("https://", 0) == 0) u.push_back(l);
        else if (l.rfind("ERROR", 0) == 0) err = l;
    }
    if (!u.empty()) return s.v = u[0], s.a = u.size() > 1 ? u[1] : "", s.at = GetTickCount64(), true;
    auto has = [&](const char* t) { return err.find(t) != std::string::npos; };
    if (has("not a bot")) g_calm = GetTickCount64() + 600000;
    s.error = has("offline") || has("not currently live") ? T("Cette chaîne n'est pas en direct") : has("does not exist") ? T("Cette chaîne n'existe pas") : has("Private") ? T("Vidéo privée")
              : has("confirm your age") ? T("Vidéo réservée aux adultes connectés") : has("subscriber-only") ? T("Réservé aux abonnés de la chaîne") : code == -1 ? T("yt-dlp introuvable (mod radio)")
              : has("getaddrinfo") || has("timed out") ? T("Pas de connexion internet") : has("not a bot") ? T("YouTube demande une vérification : attends quelques minutes") : T("Impossible d'ouvrir cette vidéo");
    if (!err.empty()) tvLog("yt-dlp : %s", err.substr(0, 260).c_str());
    return false;
}
// yt-dlp met plusieurs secondes à démarrer : on en garde deux de tout prêts, arrêtés à « donne-moi une adresse ».
struct Tool {
    HANDLE proc = nullptr, in = nullptr, out = nullptr;
    int quality = 0;
    ULONGLONG born = 0;
};
static std::atomic<int> g_warmN{1};  // un seul au repos, trois quand l'appli sert
static std::mutex g_wm;
static std::vector<Tool> g_warm;
static std::atomic<bool> g_keepWarm{false};
static std::atomic<int> g_warmQ{480};
static std::atomic<int> g_waiting{0};  // quelqu'un a cliqué et attend : tout le reste passe après
// YouTube fait résoudre un petit calcul en JavaScript. vicetv-js (outil/js.cpp) prend la place de deno, cent fois plus gros.
static std::wstring jsArgs() {
    const std::wstring q = g_paths.tools + L"\\vicetv-js.exe";
    static const bool has = GetFileAttributesW(q.c_str()) != INVALID_FILE_ATTRIBUTES;
    return has ? L" --no-js-runtimes --js-runtimes " + quoteArg(L"deno:" + q) : L"";
}
static std::wstring toolCmd(int q) {
    const std::wstring h = std::to_wstring(q);
    // H.264 d'abord : toutes les cartes le décodent sans effort. Pas de limite d'images par seconde : au-dessus de 480p, une
    // vidéo à 60 images n'existe qu'à 60, et on se retrouvait en 480p quel que soit le réglage.
    const std::wstring f = L"bv*[height<=" + h + L"][vcodec^=avc1]+ba[ext=m4a]/b[height<=" + h + L"]/bv*[height<=" + h + L"][vcodec^=vp9]+ba/bv*[height<=" + h + L"]+ba/bv*+ba/b";
    return quoteArg(ytdlpPath()) + L" --ignore-config" + jsArgs() + L" --no-playlist --no-warnings --no-quiet --no-progress --encoding utf-8 --socket-timeout 10 --extractor-retries 1 --cache-dir " +
           quoteArg(g_paths.dir + L"\\cache\\yt") + L" --extractor-args " + quoteArg(L"youtube:skip=translated_subs") + L" -f " + quoteArg(f) +
           L" --print " + quoteArg(L"T|%(title)s") + L" --print " + quoteArg(L"C|%(uploader)s") + L" --print " + quoteArg(L"L|%(is_live)s") + L" --print " + quoteArg(L"D|%(duration)s") +
           L" --print " + quoteArg(L"Q|%(height)s %(fps)s") + L" --print " + quoteArg(L"W|%(available_at)s %(requested_formats.:.available_at)s") + L" --print " + quoteArg(L"A|%(http_headers.User-Agent)s") + L" --print " + quoteArg(L"U|\n%(urls)s") + L" -a -";
}
static void closeTool(Tool& t, bool kill) {
    if (t.proc && kill) killTree(t.proc);
    for (HANDLE* h : {&t.in, &t.out, &t.proc}) if (*h) CloseHandle(*h), *h = nullptr;
}
static bool startTool(Tool& t, int q) {
    t = Tool{};
    t.quality = q, t.born = GetTickCount64();
    return launchPiped(toolCmd(q), t.proc, t.in, t.out);
}
static bool warmReady(const Tool& t) {  // il a écrit « Reading URLs » : démarrage fini
    DWORD n = 0;
    return PeekNamedPipe(t.out, nullptr, 0, nullptr, &n, nullptr) && n > 0;
}
static bool hasTool(int q) {
    std::lock_guard<std::mutex> l(g_wm);
    for (auto& w : g_warm) if (w.quality == q) return true;
    return false;
}
static bool takeTool(Tool& t, int q) {
    {
        std::lock_guard<std::mutex> l(g_wm);
        int best = -1;
        for (int i = 0; i < (int)g_warm.size(); i++)
            if (g_warm[i].quality == q && WaitForSingleObject(g_warm[i].proc, 0) != WAIT_OBJECT_0 && (best < 0 || g_warm[i].born < g_warm[best].born)) best = i;
        if (best >= 0) return t = g_warm[best], g_warm.erase(g_warm.begin() + best), true;
    }
    return startTool(t, q);
}
static void closeLater(Tool t) {  // fermer un programme prend du temps : pas pendant qu'on attend l'image
    std::thread([t]() mutable { closeTool(t, true); }).detach();
}
static void warmThread() {
    bool ff = false;
    ULONGLONG deno = 0;
    for (;;) {
        Sleep(150);
        const bool on = g_keepWarm;
        const int q = g_warmQ;
        std::vector<Tool> bad;
        bool busy = false;
        int have = 0;
        {
            std::lock_guard<std::mutex> l(g_wm);
            for (size_t i = 0; i < g_warm.size();) {
                Tool& t = g_warm[i];
                if (!on || t.quality != q || have >= g_warmN || WaitForSingleObject(t.proc, 0) == WAIT_OBJECT_0) bad.push_back(t), g_warm.erase(g_warm.begin() + i);
                else busy |= !warmReady(t) && GetTickCount64() - t.born < 15000, have++, i++;
            }
        }
        for (Tool& t : bad) closeTool(t, true);
        if (!on) { ff = false; Sleep(350); continue; }
        if (busy || g_waiting) continue;  // un à la fois, et jamais pendant qu'une vidéo s'ouvre
        if (have < g_warmN) {
            Tool t;
            if (!startTool(t, q)) { Sleep(5000); continue; }
            std::lock_guard<std::mutex> l(g_wm);
            g_warm.push_back(t);
        } else if (!ff) {  // ffmpeg est gros : lu une fois d'avance, il démarre ensuite sans attendre le disque
            ff = true;
            std::string o;
            runCapture(quoteArg(g_paths.ffmpeg) + L" -hide_banner -version", o, 10000, nullptr);
        } else if (g_warmN > 1 && GetTickCount64() - deno > 300000 && jsArgs().empty()) {  // pareil pour deno, dont yt-dlp a parfois besoin
            deno = GetTickCount64() + 1;
            std::string o;
            runCapture(quoteArg(g_paths.tools + L"\\deno.exe") + L" eval 0", o, 10000, nullptr);
        }
    }
}
void resolverWarm(int n, int q) {  // N : combien de yt-dlp prêts à répondre. Zéro quand personne ne regarde : le jeu garde tout son PC
    g_warmN = std::max(n, 1), g_warmQ = q, g_keepWarm = n > 0;
    static bool started = false;
    if (n > 0 && !started) started = true, std::thread(warmThread).detach();
}
static bool byTools(const std::string& url, int q, Stream& s, const std::function<bool(bool)>& cancelled, const std::function<bool()>& urgent) {
    // aucun outil prêt : un court instant pour voir si le choix tient, un démarrage coûte cher
    for (int i = 0; i < 10 && !hasTool(q); i++) {
        if (cancelled(true)) return false;
        Sleep(15);
    }
    Tool t;
    const ULONGLONG t0 = GetTickCount64();
    if (!takeTool(t, q)) return s.error = T("yt-dlp introuvable (mod radio)"), false;
    const ULONGLONG age = t0 > t.born ? t0 - t.born : 0;
    bool ready = warmReady(t), raised = false, ok = false;
    ULONGLONG readyAt = t0, seen = 0;
    const std::string line = url + "\n";
    DWORD n = 0;
    WriteFile(t.in, line.data(), (DWORD)line.size(), &n, nullptr);
    CloseHandle(t.in), t.in = nullptr;
    std::string out, steps;
    size_t read = 0;
    int code = 0;
    while (!ok) {
        if (cancelled(false) || GetTickCount64() - t0 > 45000) break;
        if (!raised && urgent()) raised = true, raiseTree(t.proc);
        DWORD avail = 0, got = 0;
        char b[4096];
        const bool alive = PeekNamedPipe(t.out, nullptr, 0, nullptr, &avail, nullptr);
        if (alive && avail) {
            if (!ready) ready = true, readyAt = GetTickCount64();
            if (ReadFile(t.out, b, std::min<DWORD>(avail, sizeof(b)), &got, nullptr)) out.append(b, got);
            for (size_t e; (e = out.find('\n', read)) != std::string::npos; read = e + 1) {  // le journal dira quelle étape traîne
                const std::string l = out.substr(read, e - read);
                const size_t p = l.find(": ");
                if (l[0] != '[' || p == std::string::npos || steps.size() > 700) continue;
                char w[16];
                snprintf(w, sizeof(w), " | +%.1f ", (GetTickCount64() - t0) / 1000.0);
                steps += w + trimEnd(l.substr(p + 2, 48));
            }
            continue;
        }
        // toutes les adresses sont là : inutile d'attendre que le programme se ferme
        const size_t u = out.find("\nU|");
        const bool full = u != std::string::npos && out.back() == '\n' && out.find("http", u) != std::string::npos;
        if (alive && !full) { Sleep(10); continue; }
        if (alive && !seen) { seen = GetTickCount64(); Sleep(10); continue; }  // un tour de plus, au cas où la deuxième adresse suivrait
        DWORD ec = 0;
        if (!alive) WaitForSingleObject(t.proc, 1000), GetExitCodeProcess(t.proc, &ec);
        Stream r;
        ok = readTool(out, code = (int)ec, r);
        s = r;
        const ULONGLONG now = GetTickCount64();
        tvLog("yt-dlp : %s en %.1f s (lancé %.1f s avant, %.1f s de démarrage en plus)%s", ok ? "adresse trouvée" : "échec", (now - t0) / 1000.0, age / 1000.0, (readyAt - t0) / 1000.0, steps.c_str());
        break;
    }
    closeLater(t);
    const std::wstring last = g_paths.dir + L"\\cache\\js\\dernier.txt";
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    FILETIME nowF{};
    GetSystemTimeAsFileTime(&nowF);
    auto t64 = [](const FILETIME& f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; };
    if (ok && GetFileAttributesExW(last.c_str(), GetFileExInfoStandard, &fa) && t64(nowF) - t64(fa.ftLastWriteTime) < (GetTickCount64() - t0 + 500) * 10000) {
        char b[120] = "";
        if (FILE* f = _wfopen(last.c_str(), L"rb")) b[fread(b, 1, sizeof(b) - 1, f)] = 0, fclose(f), tvLog("calcul de YouTube : %s", b);
    }
    if (!ok && s.error.empty()) s.error = T("Impossible d'ouvrir cette vidéo");
    return ok;
}

// ---- Twitch : comme le lecteur du site, un jeton puis la liste des qualités
#define SITE "params:{platform:\\\"web\\\",playerBackend:\\\"mediaplayer\\\",playerType:\\\"site\\\"}"
static std::string bestLine(const std::string& m, int q, int* got = nullptr) {
    int best = -1, low = 100000, h = 0;
    std::string bestUrl, lowUrl;
    bool only = false;
    for (const std::string& l : linesOf(m)) {
        if (!q && l.rfind("#EXT-X-STREAM-INF", 0) == 0 && l.find("VIDEO=\"audio_only\"") != std::string::npos) { only = true; continue; }  // la radio
        if (only && l[0] != '#') { if (got) *got = 0; return l; }
        if (l.rfind("#EXT-X-STREAM-INF", 0) == 0) {
            size_t p = l.find("RESOLUTION="), x = p == std::string::npos ? p : l.find('x', p);
            h = x == std::string::npos ? 0 : atoi(l.c_str() + x + 1);
        } else if (l[0] != '#' && h) {
            if (h <= q && h > best) best = h, bestUrl = l;
            if (h < low) low = h, lowUrl = l;
            h = 0;
        }
    }
    if (got) *got = best > 0 ? best : low;
    return best > 0 ? bestUrl : lowUrl;
}
static std::string refusal(const std::string& m, const char* subs) {  // Twitch dit non : on le dit, sans insister
    const std::string e = J::parse(m)[0]["error_code"].str();
    if (e.empty()) return "";
    tvLog("twitch refuse : %s", e.c_str());
    return e.find("geo") != std::string::npos ? T("Pas autorisé dans ce pays") : e.find("entitlement") != std::string::npos || e.find("restricted") != std::string::npos ? subs : T("Twitch refuse cette lecture");
}
static bool byTwitch(const std::string& login, int q, Stream& s) {
    J d = gql("{\"query\":\"query{user(login:\\\"" + login + "\\\"){id displayName stream{title}} streamPlaybackAccessToken(channelName:\\\"" + login + "\\\"," SITE "){value signature}}\"}");
    if (!d) return false;
    if (d["user"].t != J::Obj) return s.error = T("Cette chaîne n'existe pas"), false;
    if (d["user"]["stream"].t != J::Obj) return s.error = T("Cette chaîne n'est pas en direct"), false;
    const std::string tok = d["streamPlaybackAccessToken"]["value"].str(), sig = d["streamPlaybackAccessToken"]["signature"].str();
    std::string m;
    if (tok.empty()) return false;
    if (http("https://usher.ttvnw.net/api/channel/hls/" + login + ".m3u8?allow_source=true" + (q ? "" : "&allow_audio_only=true") + "&fast_bread=true&p=" + std::to_string(GetTickCount64() % 9999999) +
             "&player_backend=mediaplayer&playlist_include_framerate=true&supported_codecs=h264&sig=" + sig + "&token=" + urlEnc(tok), "", {}, m) != 200)
        return s.error = refusal(m, T("Ce direct est réservé aux abonnés")), false;
    s.v = bestLine(m, q, &s.height);
    if (s.v.empty()) return false;
    s.live = true, s.title = clean(d["user"]["stream"]["title"].str()), s.channel = d["user"]["displayName"].str(), s.at = GetTickCount64();
    return true;
}
static bool byVod(const std::string& id, int q, Stream& s) {
    J d = gql("{\"query\":\"query{video(id:\\\"" + id + "\\\"){title lengthSeconds owner{displayName}} videoPlaybackAccessToken(id:\\\"" + id + "\\\"," SITE "){value signature}}\"}");
    if (!d) return s.error = T("Twitch ne répond pas"), false;
    if (d["video"].t != J::Obj) return s.error = T("Cette rediffusion n'existe plus"), false;
    std::string m;
    if (http("https://usher.ttvnw.net/vod/" + id + ".m3u8?allow_source=true" + (q ? "" : "&allow_audio_only=true") + "&player_backend=mediaplayer&playlist_include_framerate=true&supported_codecs=h264&sig=" +
             d["videoPlaybackAccessToken"]["signature"].str() + "&token=" + urlEnc(d["videoPlaybackAccessToken"]["value"].str()), "", {}, m) != 200) {
        s.error = refusal(m, T("Rediffusion réservée aux abonnés"));
        if (s.error.empty()) s.error = T("Twitch ne répond pas");
        return false;
    }
    s.v = bestLine(m, q, &s.height);
    if (s.v.empty()) return s.error = T("Impossible d'ouvrir cette rediffusion"), false;
    s.title = clean(d["video"]["title"].str()), s.channel = d["video"]["owner"]["displayName"].str(), s.duration = d["video"]["lengthSeconds"].n, s.at = GetTickCount64();
    return true;
}
static bool byClip(const std::string& slug, int q, Stream& s) {
    J d = gql("{\"query\":\"query{clip(slug:\\\"" + slug + "\\\"){title durationSeconds broadcaster{displayName} playbackAccessToken(" SITE "){value signature} videoQualities{quality sourceURL}}}\"}");
    if (!d) return s.error = T("Twitch ne répond pas"), false;
    const J& c = d["clip"];
    int best = -1, low = 100000;
    std::string bu, lu;
    for (auto& v : c["videoQualities"].a) {
        const int h = atoi(v["quality"].str().c_str());
        if (h <= q && h > best) best = h, bu = v["sourceURL"].str();
        if (h < low) low = h, lu = v["sourceURL"].str();
    }
    if (bu.empty()) bu = lu;
    if (bu.empty()) return s.error = T("Ce clip n'existe plus"), false;
    s.v = bu + "?sig=" + c["playbackAccessToken"]["signature"].str() + "&token=" + urlEnc(c["playbackAccessToken"]["value"].str());
    s.title = clean(c["title"].str()), s.channel = c["broadcaster"]["displayName"].str(), s.duration = c["durationSeconds"].n, s.at = GetTickCount64();
    return true;
}
static bool goodId(const std::string& s) {
    if (s.empty() || s.size() > 120) return false;
    for (unsigned char c : s) if (!(isalnum(c) || c == '_' || c == '-')) return false;
    return true;
}
static Vid seen(Vid v) {  // un lien vers une rediffusion ou un clip : pas besoin de yt-dlp
    if (v.kind != 2 || v.id.find("twitch.tv/") == std::string::npos) return v;
    auto after = [&](const char* k) {
        const size_t p = v.id.find(k);
        return p == std::string::npos ? std::string() : v.id.substr(p + strlen(k), v.id.find_first_of("/?#&", p + strlen(k)) - p - strlen(k));
    };
    std::string x = after("/videos/");
    if (goodId(x) && x.find_first_not_of("0123456789") == std::string::npos) return v.kind = 3, v.id = x, v;
    x = after("clips.twitch.tv/");
    if (!goodId(x)) x = after("/clip/");
    if (goodId(x)) v.kind = 4, v.id = x;
    return v;
}

// ---- Les adresses déjà trouvées. Celles de YouTube disent quand elles expirent ; les dernières restent sur le disque.
struct Known { Stream s; long long until = 0, used = 0; bool keep = false; };
static std::mutex g_rm;
static std::map<std::string, Known> g_known;
static std::string keyOf(const Vid& v, int q) { return std::to_string(v.kind) + "/" + v.id + "/" + std::to_string(q) + (v.kind == 0 ? "p" : ""); }  // « p » : les adresses d'avant la 3.2 pouvaient être en 480p
static long long expiry(const std::string& u) {
    for (const char* k : {"expire=", "/expire/"}) {
        const size_t p = u.find(k);
        if (p != std::string::npos) return atoll(u.c_str() + p + strlen(k));
    }
    return 0;
}
static std::wstring knownFile() { return g_paths.dir + L"\\cache\\adresses.txt"; }
static void saveKnown() {  // g_rm est pris
    std::vector<std::pair<long long, std::string>> v;
    for (auto& k : g_known) {
        if (!k.second.keep) continue;
        std::string l = k.first + "\t" + std::to_string(k.second.until);
        l += "\t" + std::to_string((int)k.second.s.duration);
        for (std::string x : {k.second.s.title, k.second.s.channel, k.second.s.ua, k.second.s.v, k.second.s.a}) {
            for (char& c : x) if (c == '\t' || c == '\n' || c == '\r') c = ' ';
            l += "\t" + x;
        }
        v.push_back({-k.second.used, l + "\n"});
    }
    std::sort(v.begin(), v.end());
    if (v.size() > 40) v.resize(40);
    if (FILE* f = _wfopen(knownFile().c_str(), L"wb")) {
        for (auto& x : v) fwrite(x.second.data(), 1, x.second.size(), f);
        fclose(f);
    }
}
static void loadKnown() {  // g_rm est pris
    static bool done = false;
    if (done) return;
    done = true;
    std::string s;
    if (FILE* f = _wfopen(knownFile().c_str(), L"rb")) {
        char b[4096];
        for (size_t n; (n = fread(b, 1, sizeof(b), f)) > 0 && s.size() < 1u << 20;) s.append(b, n);
        fclose(f);
    }
    const long long now = time(nullptr);
    long long rank = now;
    size_t a = 0;
    for (size_t b; (b = s.find('\n', a)) != std::string::npos; a = b + 1) {
        std::vector<std::string> p;
        size_t x = a, y;
        while ((y = s.find('\t', x)) < b) p.push_back(s.substr(x, y - x)), x = y + 1;
        p.push_back(s.substr(x, b - x));
        if (p.size() != 8 || !goodLink(p[6]) || (!p[7].empty() && !goodLink(p[7]))) continue;
        Known k;
        k.until = atoll(p[1].c_str()), k.used = rank--, k.keep = true;
        k.s.duration = atof(p[2].c_str()), k.s.title = p[3], k.s.channel = p[4], k.s.ua = p[5], k.s.v = p[6], k.s.a = p[7], k.s.at = 1;
        if (k.until > now) g_known[p[0]] = k;
    }
}
static Known* known(const Vid& v, int q) {  // g_rm est pris
    loadKnown();
    auto it = g_known.find(keyOf(v, q));
    if (it == g_known.end()) return nullptr;
    if (it->second.until <= time(nullptr)) return g_known.erase(it), nullptr;
    return &it->second;
}
static void learn(const Vid& v, int q, const Stream& s) {  // g_rm est pris
    loadKnown();
    const long long now = time(nullptr);
    Known k;
    k.s = s, k.used = now;
    const long long e = expiry(s.v);
    // il faut qu'elle tienne jusqu'au bout de la vidéo
    k.until = s.live ? now + 180 : v.kind >= 3 ? now + 7200 : e ? e - 300 - (long long)s.duration : now + 1800;
    k.keep = v.kind == 0 && !s.live && e;
    if (k.until <= now) return;
    if (g_known.size() >= 80) {
        auto old = g_known.begin();
        for (auto i = g_known.begin(); i != g_known.end(); ++i) if (i->second.used < old->second.used) old = i;
        g_known.erase(old);
    }
    g_known[keyOf(v, q)] = k;
    if (k.keep) saveKnown();
}
void resolveForget(const Vid& v0, int q) {
    std::lock_guard<std::mutex> l(g_rm);
    auto it = g_known.find(keyOf(seen(v0), q));
    if (it == g_known.end()) return;
    const bool keep = it->second.keep;
    g_known.erase(it);
    if (keep) saveKnown();
}

// Une recherche d'adresse, dans son propre fil. Elle continue tant que quelqu'un l'attend ; la dernière abandonnée a
// encore 4 s : fermer puis rouvrir la même vidéo ne recommence pas tout. Une préparation cède dès qu'on clique ailleurs.
struct Want {
    bool busy = true, ok = false, ahead = false;
    int users = 0;
    ULONGLONG left = 0;
    Stream s;
    std::condition_variable cv;
};
typedef std::shared_ptr<Want> WantP;
static std::map<std::string, WantP> g_wants;           // en cours
static std::map<std::string, ULONGLONG> g_failed;      // préparations ratées : inutile de recommencer en boucle
static WantP g_lastLeft;
static int g_ahead = 0;
static void work(WantP w, Vid v, int q) {
    const ULONGLONG t0 = GetTickCount64();
    Stream r;
    bool ok = false;
    auto forget = [&] {
        auto it = g_wants.find(keyOf(v, q));
        if (it != g_wants.end() && it->second == w) g_wants.erase(it);
    };
    auto cancelled = [&](bool now) {  // NOW : rien n'est lancé, inutile d'attendre un retour
        std::lock_guard<std::mutex> l(g_rm);
        if (w->users || (w->ahead && !g_waiting) || (!now && w == g_lastLeft && GetTickCount64() - w->left < 4000)) return false;
        forget();  // celui qui revient maintenant repart de zéro
        return true;
    };
    auto urgent = [&] { std::lock_guard<std::mutex> l(g_rm); return w->users > 0; };
    if (v.kind == 1) {
        ok = byTwitch(v.id, q, r);
        if (!ok && r.error.empty() && !cancelled(true)) ok = byTools("https://www.twitch.tv/" + v.id, q, r, cancelled, urgent);
    } else if (v.kind == 3) ok = byVod(v.id, q, r);
    else if (v.kind == 4) ok = byClip(v.id, q, r);
    else if (!cancelled(true)) ok = byTools(v.kind == 0 ? "https://www.youtube.com/watch?v=" + v.id : v.id, q, r, cancelled, urgent);
    if (ok && (v.kind == 1 || v.kind >= 3)) tvLog("twitch : adresse en %llu ms, %dp demandé, %dp reçu", GetTickCount64() - t0, q, r.height);
    std::lock_guard<std::mutex> l(g_rm);
    w->s = r, w->ok = ok, w->busy = false;
    if (w->ahead) g_ahead--;
    if (g_lastLeft == w) g_lastLeft.reset();
    if (ok) learn(v, q, r);
    else if (w->ahead && !r.error.empty()) {
        if (g_failed.size() > 200) g_failed.clear();
        g_failed[keyOf(v, q)] = GetTickCount64();
    }
    forget();
    w->cv.notify_all();
}
static WantP begin(const Vid& v, int q, bool ahead) {  // g_rm est pris
    WantP w = std::make_shared<Want>();
    w->ahead = ahead;
    if (ahead) g_ahead++;
    g_wants[keyOf(v, q)] = w;
    std::thread(work, w, v, q).detach();
    return w;
}
bool resolveStream(const Vid& v0, int q, Stream& s, const std::atomic<bool>* cancel) {
    const ULONGLONG t0 = GetTickCount64();
    const Vid v = seen(v0);
    if (v.kind == 3 || v.kind == 4 ? !goodId(v.id) : v.kind == 1 ? !goodChannel(v.id) : v.kind == 0 ? !goodVideo(v.id) : !goodLink(v.id)) return s.error = T("Adresse invalide"), false;
    std::unique_lock<std::mutex> l(g_rm);
    if (Known* k = known(v, q)) {
        k->used = time(nullptr);
        s = k->s;
        tvLog("adresse déjà connue");
        return true;
    }
    g_failed.erase(keyOf(v, q));
    auto it = g_wants.find(keyOf(v, q));
    WantP w = it != g_wants.end() ? it->second : nullptr;
    if (w) w->users++;
    g_waiting++;  // avant de commencer : la préparation d'une autre vidéo s'arrête
    if (!w) w = begin(v, q, false), w->users++;
    const bool shared = w->ahead;
    while (w->busy && !(cancel && *cancel)) w->cv.wait_for(l, std::chrono::milliseconds(15));
    w->users--, g_waiting--;
    if (w->busy) {
        if (!w->users) w->left = GetTickCount64(), g_lastLeft = w;
        return false;
    }
    s = w->s;
    if (shared) tvLog("adresse préparée d'avance, %llu ms d'attente", GetTickCount64() - t0);
    return w->ok;
}
bool resolveReady(const Vid& v0, int q) {
    const Vid v = seen(v0);
    std::lock_guard<std::mutex> l(g_rm);
    const Known* k = known(v, q);
    return k && (!k->s.ready || time(nullptr) > k->s.ready);
}
void resolveAhead(const Vid& v0, int q) {
    const Vid v = seen(v0);
    const std::string key = keyOf(v, q);
    const ULONGLONG now = GetTickCount64();
    std::lock_guard<std::mutex> l(g_rm);
    static std::string last;
    static ULONGLONG since = 0, asked = 0;
    if (last != key || now - asked > 1500) last = key, since = now;
    asked = now;
    if (g_waiting || g_wants.count(key) || known(v, q)) return;
    auto f = g_failed.find(key);
    if (f != g_failed.end() && now - f->second < 300000) return;
    // yt-dlp : une seule préparation à la fois, si on s'arrête vraiment sur la vidéo, et si YouTube est d'accord
    if ((v.kind == 0 || v.kind == 2) && (now - since < 350 || now < g_calm)) return;
    if (g_ahead < 1) begin(v, q, true);
}
void resolvePrepare(const Vid& v0, int q) {  // le lecteur de YouTube change souvent : on prépare le nouveau au chargement, pas quand le joueur attend sa vidéo
    std::thread([v0, q] {
        Sleep(12000);
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        FILETIME n{};
        GetSystemTimeAsFileTime(&n);
        auto t64 = [](const FILETIME& f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; };
        if (jsArgs().empty() || (GetFileAttributesExW((g_paths.dir + L"\\cache\\js\\dernier.txt").c_str(), GetFileExInfoStandard, &fa) && t64(n) - t64(fa.ftLastWriteTime) < 6 * 36000000000ull)) return;
        std::lock_guard<std::mutex> l(g_rm);
        Vid v = v0;
        if (v.kind != 0 || !goodVideo(v.id) || known(v, q)) v = Vid{}, v.id = "jNQXAC9IVRw";  // la toute première vidéo de YouTube
        if (g_waiting || g_ahead > 0 || GetTickCount64() < g_calm || known(v, q)) return;
        tvLog("préparation du lecteur YouTube");
        begin(v, q, true);
    }).detach();
}
