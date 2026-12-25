#pragma once
// Les télés du jeu : on écoute ce que le jeu (et Homestead) y fait jouer, pour ajouter ViceTV à leurs chaînes.
#include <windows.h>
#include <cstdint>
#include "types.h"
struct GameTv {
    Entity entity;             // la télé
    bool hasEntity = false;
    int movie = 0;             // la vidéo du jeu qui y passe
    uint32_t media = 0;        // son empreinte, 0 si inconnue
    int homestead = 0;         // 1 ou 2 : c'est Homestead qui la commande, sur cette chaîne
    bool movieOn = false;      // le jeu y passait quelque chose quand on est arrivé
};
void tvWatchStart();           // fil des scripts, une fois
void tvWatchHooks();           // ensuite, sur un fil à part : les accroches
void tvWatchTick();            // fil des scripts, à chaque image du jeu
void tvWatchKey(DWORD vk);     // une touche ou un bouton vient d'être appuyé (n'importe quel fil)
bool tvWatchNow(GameTv& tv);   // une télé allumée, juste devant le joueur
bool tvWatchOf(Entity e, GameTv& tv);  // cette télé-là, si le jeu ou Homestead y passe quelque chose
bool tvLevel(float up);        // à cette hauteur au-dessus du joueur, elle est au même étage que lui
int tvWatchChange(GameTv& tv); // le joueur vient de changer de chaîne sur la télé devant lui : +1, -1, ou 0 (vrai une fois)
bool tvWatchStill(const GameTv& tv);  // elle est toujours là et allumée
void tvWatchMute(bool on);     // coupe le son des vidéos du jeu tant que ViceTV est à l'écran, puis le remet
void tvWatchHold(const GameTv* tv);   // réserve l'écran de cette télé à ViceTV (nul : le rend au jeu)
// Réveiller l'écran d'une télé éteinte : comme Homestead, on y passe un instant une vidéo du jeu, muette
int tvWarmStart();                    // demande la vidéo, -1 si le jeu refuse
bool tvWarmReady(int id);
int tvWarmPut(Entity e, int id);      // la pose et la lance ; ce que répond le jeu
void tvWarmEnd(Entity e, int id);     // la retire
