// L'image dans le jeu : un rectangle posé sur la télé (ou dans un coin de l'écran), dessiné par la carte graphique
// dans l'image du jeu. Une texture, deux triangles.
#pragma once
#include <functional>
#include "player.h"

struct V3 { float x = 0, y = 0, z = 0; };
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float len(V3 a);
V3 norm(V3 a);

struct Cam { V3 pos, right, up, fwd; float tanHalf = 0.5f; };
Cam camFrom(V3 pos, V3 rotDeg, float fovDeg);

struct Tv {  // centre, normale (vers le spectateur), taille en mètres
    V3 c, n;
    float w = 1.2f, h = 0.675f;
    V3 right() const;  // la droite de l'image, vue par le spectateur
    V3 up() const;
};

struct View {
    int mode = 0;       // 0 rien, 1 télé, 2 coin de l'écran
    float clip[16]{};   // télé : 4 coins x,y (à diviser par l'aspect),z,w ; haut gauche, haut droite, bas gauche, bas droite
    float rect[4]{};    // coin : x, y, w, h de 0 à 1
    float inner[4]{0, 0, 1, 1};  // la place de la vidéo dans ce rectangle
    float spin = 0;     // coin : tourné de tant, en radians
    float bright = 1;
    bool hole = false;  // laisser voir le téléphone
    bool video = true, ui = false;  // la vidéo, et l'appli par-dessus
};
void viewSet(const View& v);        // fil des scripts, à chaque image du jeu
void viewFrame(FrameP f);
void viewSource(std::function<int(FrameP*, int)> ahead, std::function<uint64_t()> shown);  // la vidéo, prise directement au lecteur           // la dernière image de la vidéo (ou rien)
void viewUi(FrameP f);              // l'appli en format télé
void cornersOf(const Tv& t, V3 out[4]);
void project(const Cam& c, const V3 p[4], float out[16]);
bool screenStart();                 // branche le dessin
int screenDrawn();
extern std::atomic<float> g_aspect;       // largeur / hauteur de l'image du jeu
