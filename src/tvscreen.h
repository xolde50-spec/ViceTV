#pragma once
// L'image de ViceTV dans l'écran même de la télé : une surface du jeu, accrochée à l'objet comme celle de son
// téléphone, qu'on remplit à chaque image. Elle suit donc la télé, passe derrière les meubles et ne flotte pas.
#include <d3d12.h>
#include <functional>
#include "tvwatch.h"
#include "screen.h"
#include "vh.h"
enum class Ecran { Non, Essai, Oui, Rate };
struct Mur { uint64_t model = 0; Vector3 c{}, n{}; };  // l'écran de la télé visée : son modèle, son centre, sa face
bool ecranOuvre(const GameTv& tv, const Mur& m);  // fil des scripts : crée la surface et l'accroche
bool ecranCorps(Entity& e);                // vrai une fois quand l'image a changé de télé (une jumelle prend la place d'un décor)
bool ecranNeuve();                         // première fois sur ce modèle : l'essai peut durer quelques secondes
void ecranFerme(const GameTv& tv);
Ecran ecranTick(const float* clip, float aspect, bool phone, const std::function<bool(float, float)>& clear);  // les quatre coins de l'écran vus par la caméra (nul : hors champ), pour vérifier que l'image y est
void ecranImage(FrameP video, FrameP ui);  // ce qu'il doit montrer
void ecranLumiere(int n);
void ecranFormat(int n);                   // 0 auto, 1 entier, 2 bas, 3 haut, 4 centre, 5 en 4:3, 6 en 21:9
// AHEAD : l'image du moment et les suivantes ; SHOWN : le numéro de celle du moment
void ecranSource(std::function<int(FrameP*, int)> ahead, std::function<uint64_t()> shown);
void ecranPresent(const VhPresent* in);        // fil du dessin
