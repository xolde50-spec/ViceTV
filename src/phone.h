#pragma once
#include <cstdint>
constexpr uint32_t joaat(const char* t) {
    uint32_t h = 0;
    for (; *t; t++) h += (unsigned char)(*t >= 'A' && *t <= 'Z' ? *t + 32 : *t), h += h << 10, h ^= h >> 6;
    h += h << 3, h ^= h >> 11;
    return h + (h << 15);
}
void phoneStart();            // fil des scripts : écoute le téléphone
void phoneTick();             // fil des scripts, à chaque image du jeu
bool phoneTileLanded();       // notre icône est dans la grille
bool phoneTileFocused();      // elle est sélectionnée
bool phoneTileChosen();       // elle vient d'être choisie (vrai une fois)
bool phoneOnHome();           // l'écran d'accueil du téléphone est devant
void phoneClosed();           // le téléphone est rangé : tout ce qu'on savait de son écran est oublié
