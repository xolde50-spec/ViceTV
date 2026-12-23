#pragma once
// Le dessin de l'appli en format télé : la liste des formes est peinte par un fil à part, dans une image de 1280 x 720
// que la carte graphique pose sur l'écran de la télé, par-dessus la vidéo.
#include "net.h"
struct Cmd {
    enum K { Box, Fade, Ring, Text, Image, ClipOn, ClipOff, Hole } k;  // Hole : laisse voir ce qui est dessous
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t c = 0, c2 = 0;      // 0xRRGGBBAA
    float r = 0, line = 0, op = 1;
    bool across = false;
    int al = 0, weight = 1;
    std::string s;
    std::shared_ptr<const Bits> img;
};
constexpr int kCanvasW = 1280, kCanvasH = 720;
void canvasSubmit(std::vector<Cmd>&& list);   // la dernière demandée gagne
FrameP canvasFrame();                         // la dernière peinte (prémultipliée)
float canvasWidth(const std::string& s, float size, int weight);  // largeur exacte d'un texte
FrameP canvasPaint(const std::vector<Cmd>& list);
