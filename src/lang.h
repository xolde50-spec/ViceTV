#pragma once
// Les langues. Les textes sont écrits en français dans le code ; T() rend leur version dans la langue choisie.
#include <string>
constexpr int kLangCount = 12;
struct Lang { const char *code, *name, *hl, *gl, *twitch; bool comma; };  // comma : 1,5 et pas 1.5
extern const Lang kLangs[kLangCount];
extern int g_lang;                              // 0 français, 1 anglais (la base), puis les autres
const char* T(const char* fr);
int langNamed(const std::string& code);         // l'anglais si le code n'est pas connu
std::string agoText(int unit, int n);           // « il y a 3 jours » ; unit : 0 année, 1 mois, 2 semaine, 3 jour, 4 heure, 5 minute
