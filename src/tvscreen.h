#pragma once
// L'image de ViceTV dans l'écran même de la télé : une surface du jeu, accrochée à l'objet comme celle de son
// téléphone, qu'on remplit à chaque image. Elle suit donc la télé, passe derrière les meubles et ne flotte pas.
#include <d3d12.h>
#include "tvwatch.h"
#include "screen.h"
#include "main.h"
enum class Ecran { Non, Essai, Oui, Rate };
bool ecranOuvre(const GameTv& tv);         // fil des scripts : crée la surface et l'accroche
void ecranFerme(const GameTv& tv);
Ecran ecranTick(const float* clip, float aspect);  // les quatre coins de l'écran vus par la caméra (nul : hors champ), pour vérifier que l'image y est
void ecranImage(FrameP video, FrameP ui);  // ce qu'il doit montrer
void ecranLumiere(int n);
void ecranPresent(const VhPresent* in);        // fil du dessin
