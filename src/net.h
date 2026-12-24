#pragma once
#include "player.h"
// Une requête https. BODY vide : GET. Rend le code http (0 : pas de réponse).
int http(const std::string& url, const std::string& body, const std::vector<std::string>& headers, std::string& out, int timeoutMs = 8000);

struct Vid {  // une vidéo YouTube, un direct Twitch ou un lien
    int kind = 0;  // 0 YouTube, 1 direct Twitch (id : la chaîne), 2 lien, 3 rediffusion Twitch (id : son numéro), 4 clip Twitch (id : son nom), 5 playlist YouTube
    std::string login;  // la chaîne Twitch d'une rediffusion ou d'un clip
    std::string id, title, channel, meta, len, thumb, avatar;
    bool live = false;
};
bool goodChannel(const std::string& s);
bool goodVideo(const std::string& s);
bool goodLink(const std::string& s);
bool youtubeSearch(const std::string& words, const char* params, std::vector<Vid>& out, std::string& err);
bool goodPlaylist(const std::string& s);
bool youtubeLists(const std::string& words, std::vector<Vid>& out, std::string& err);  // des playlists
bool youtubeList(const std::string& id, std::vector<Vid>& out, std::string& title, std::string& err);  // ce qu'il y a dedans
std::string latestVersion();  // la dernière version publiée de ViceTV, « 2.8 », ou rien
std::vector<std::string> youtubeSuggest(const std::string& words);
bool twitchTop(std::vector<Vid>& out, std::string& err);
void twitchStatus(std::vector<Vid>& users);  // remplit live, titre, spectateurs, vignettes

struct Channel {  // la page d'une chaîne Twitch, en direct ou pas
    std::string login, name, about, followers, avatar, last;  // last : « il y a 2 jours · Just Chatting »
    bool live = false;
    Vid stream;                      // si elle est en direct
    std::vector<Vid> vods, clips;    // rediffusions (la plus récente d'abord), meilleurs clips
};
bool twitchChannel(const std::string& login, Channel& out, std::string& err);

// Une image du web, mise à la taille W x H, coins arrondis de RADIUS pixels. Rend une texture ViceHook, ou -1.
int netImage(const std::string& url, int w, int h, int radius);
struct Bits { int w = 0, h = 0; std::vector<uint32_t> px; };  // BGRA prémultiplié
std::shared_ptr<const Bits> netBits(const std::string& url, int w, int h, int radius);  // la même, en mémoire : pour le dessin sur la télé
void netImagePump();  // fil des scripts, une fois par image du jeu
int solidTexture(const std::vector<uint32_t>& px, int w, int h);

struct Stream { std::string v, a, ua, title, channel, error; bool live = false; double duration = 0; ULONGLONG at = 0; long long ready = 0; int height = 0; };  // READY : l'heure à partir de laquelle le site laisse lire
// L'adresse du flux : du cache, d'une recherche déjà en cours, ou d'une nouvelle. Bloque.
bool resolveStream(const Vid& v, int quality, Stream& s, const std::atomic<bool>* cancel);
bool resolveReady(const Vid& v, int quality);  // l'adresse est déjà connue
void resolveAhead(const Vid& v, int quality);  // la prépare sans attendre
void resolvePrepare(const Vid& v, int quality);  // au chargement du jeu : le calcul de YouTube, une fois pour toutes
void resolverWarm(int n, int quality);       // garde yt-dlp démarré, prêt à recevoir une adresse
void resolveForget(const Vid& v, int quality);
