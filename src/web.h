#pragma once
// Le petit navigateur. Rien de plus dans le mod : c'est l'Edge déjà présent dans Windows, lancé sans fenêtre et piloté par
// deux tuyaux privés. Il ne tourne que pendant qu'on s'en sert, et meurt avec le jeu.
#include "net.h"
struct WebInfo {
    std::string url, title, error, dialog;  // DIALOG : la page pose une question
    bool ask = false;                       // cette question attend oui ou non
    bool on = false, loading = false, home = true;
    bool sel = false;                       // un élément est choisi, à cette place (0 à 1 de la vue)
    float x = 0, y = 0, w = 0, h = 0;
    bool edit = false, secret = false;      // on peut y écrire ; c'est un mot de passe
    bool frame = false;                     // une page dans la page a la main : on ne sait pas si on peut y écrire
    bool solo = false;                      // le seul champ de son formulaire, ou une recherche : OK l'envoie
    int tops = 0, ends = 0, lefts = 0;      // augmentent quand on pousse contre le haut, le bas ou la gauche de la page
    int typeNow = 0;                        // augmente quand un champ vient de s'ouvrir : le clavier peut s'afficher
    int inside = 0;                         // augmente quand on entre dans une page dans la page : la croix n'y voit rien, le curseur si
    std::string value;                      // ce qu'il contient déjà
    uint64_t serial = 0;                    // change avec l'image
};
void webOpen(const std::string& url);              // démarre Edge s'il le faut
void webView(int w, int h, bool phone);            // la taille de la vue en pixels, et si la page se présente comme sur un téléphone
void webSleep();                                   // l'appli est fermée : silence, plus d'images
void webWake();                                    // elle est rouverte : la page est là où on l'a laissée
void webClose();                                   // Edge s'arrête
void webErase();                                   // et oublie tout : cookies, connexions, cache
void webHome();                                    // retour à la page d'accueil du navigateur
void webTick();                                    // fil des scripts, à chaque image du jeu
WebInfo webInfo();
std::shared_ptr<const Bits> webPicture();
void webMove(int dx, int dy);                      // l'élément voisin, sinon la page défile
void webClick();                                   // l'élément choisi
void webClickAt(float x, float y);                 // un point de la vue, 0 à 1
void webHover(float x, float y);
void webWheel(float x, float y, float dx, float dy);
void webBack();                                    // la page d'avant, ou l'accueil
void webReload();
void webText(const std::string& s, bool replace, bool enter);
void webKey(int vk);                               // Entrée, Tab, effacer, flèches
void webAnswer(bool yes);                          // la réponse à DIALOG
extern const struct WebSearch { const char *name, *code, *site, *ask; } kSearch[];  // les moteurs de recherche au choix
constexpr int kSearchCount = 3;
bool webIsSearch(const std::string& host);         // le site de l'un d'eux
std::string webAddress(const std::string& typed, int search);  // ce qui a été tapé devient une adresse, ou une recherche
