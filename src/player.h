// Lecteur : yt-dlp trouve l'adresse du flux, ffmpeg le décode avec la carte graphique, l'image et le son arrivent
// par deux tuyaux. Le son sert d'horloge. Aucun navigateur.
#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

std::wstring wide(const std::string& s);
std::string utf8(const std::wstring& s);
void tvLog(const char* fmt, ...);
void diskRun(std::function<void()> job);  // écrit sur le disque sans faire attendre le jeu, dans l'ordre demandé

struct Paths { std::wstring dir, ytdlp, ffmpeg, tools; };
extern Paths g_paths;
std::wstring ytdlpPath();              // la version dépliée si elle est là : elle démarre bien plus vite
void ytdlpUnpack();                    // déplie yt-dlp.zip, une fois, dans son propre fil

// Lance un programme caché et rend ce qu'il écrit. Le rend plus tôt si CANCEL passe à vrai.
bool launchPiped(const std::wstring& cmd, HANDLE& proc, HANDLE& in, HANDLE& out);  // entrée et sortie par tuyaux
void killTree(HANDLE proc);
void raiseTree(HANDLE proc);  // priorité normale, enfants compris
int runCapture(const std::wstring& cmd, std::string& out, DWORD timeoutMs, const std::atomic<bool>* cancel);
std::wstring quoteArg(const std::wstring& a);

// Une image. La vidéo reste comme ffmpeg la donne (NV12, dans YUV : un octet et demi par point au lieu de quatre) ; elle
// n'est mise en couleurs qu'à l'endroit où elle sert. L'appli dessinée, elle, est déjà en couleurs dans PX.
struct Frame { int w, h; std::vector<uint32_t> px; double t; uint64_t serial; std::vector<uint32_t> low; bool lowOk = false; std::vector<uint8_t> yuv; };  // LOW : la même en 512 x 288, pour le téléphone
void frameRow(const Frame& f, int y, uint32_t* out);  // la ligne Y en couleurs, bleu d'abord
void lowRes(const Frame& f, std::vector<uint32_t>& o);
extern std::atomic<bool> g_lowWanted;  // la vidéo est sur le téléphone
typedef std::shared_ptr<Frame> FrameP;
extern std::atomic<int> g_lateFrames;  // images montrées par le lecteur, mais pas encore prêtes au moment du dessin

enum class PS { Idle, Resolving, Buffering, Playing, Ended, Error };

struct Vid;
struct Stream;
class Loud;
class Player {
public:
    ~Player() { stop(); }
    void play(const Vid& v, int quality, double from = 0);
    void stop();
    void seek(double t);
    void setPaused(bool p);
    bool paused() const { return m_paused; }
    void soundOnly(bool on);  // la radio : le son seul, rien à décoder ni à dessiner. À dire à chaque tour, ça ne coûte rien
    bool radio() const { return m_sound; }
    void setVolume(float v) { m_volume = v; }
    void setLevel(bool on) { m_level = on; }  // volume automatique : toutes les vidéos au même niveau
    PS state() const { return m_state; }
    bool live() const { return m_live; }
    int quality() const { return m_quality; }
    double duration() const { return m_duration; }
    double position() const { return m_base + m_clock; }
    std::string title() { std::lock_guard<std::mutex> l(m_mx); return m_title; }
    std::string channel() { std::lock_guard<std::mutex> l(m_mx); return m_channel; }
    std::string error() { std::lock_guard<std::mutex> l(m_mx); return m_error; }
    FrameP frame();  // l'image du moment (la même tant qu'elle ne change pas)
    int waitLeft() const { const ULONGLONG t = m_readyAt, n = GetTickCount64(); return t > n ? int((t - n + 999) / 1000) : 0; }  // secondes à patienter, demandées par le site
    uint64_t shown() const { return m_shown; }  // numéro de l'image du moment
    int ahead(FrameP* out, int n);              // l'image du moment puis les suivantes, pour les préparer d'avance
    int dropped() const { return m_dropped; }
private:
    struct Run;
    void begin(double from, bool resolved, int delay);
    void drop(PS next);
    bool put(Run& r, PS s);
    void main(std::shared_ptr<Run> r, double from, bool resolved, int quality);
    bool resolve(Run& r, int quality);
    bool patient(Run& r, ULONGLONG ms);
    void fail(Run& r, const std::string& why);
    std::mutex m_ctl;   // play, stop, seek
    std::mutex m_mx;    // textes et images
    std::shared_ptr<Run> m_run;
    std::shared_ptr<Vid> m_vid;
    std::shared_ptr<Loud> m_loud;                        // le niveau de la vidéo en cours
    std::map<std::string, std::shared_ptr<Loud>> m_louds;  // et celui des précédentes
    std::string m_title, m_channel, m_error, m_v, m_a, m_ua;
    FrameP m_now, m_next[2];
    int m_quality = 480;
    ULONGLONG m_seekAt = 0;
    std::atomic<ULONGLONG> m_clickAt{0}, m_readyAt{0};
    std::atomic<PS> m_state{PS::Idle};
    std::atomic<bool> m_live{false}, m_paused{false}, m_sound{false}, m_soundNow{false}, m_level{true};
    std::atomic<double> m_duration{0}, m_base{0}, m_clock{0};
    std::atomic<float> m_volume{0.8f};
    std::atomic<int> m_dropped{0};
    std::atomic<uint64_t> m_serial{0}, m_shown{0};
};
