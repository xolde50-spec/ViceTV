// Le main.h du SDK de ViceHook, sauf onze fonctions cherchées au démarrage au lieu d'être exigées par Windows.
// VISE remplace ViceHook par sa propre version, où elles manquent : Windows refusait alors de charger ViceTV, sans rien
// dire au joueur. Maintenant ViceTV se charge, voit qu'il en manque et explique quoi faire.
#pragma once
#include <main.h>
#define VH_LATE(F) \
    F(clipBegin) F(clipEnd) F(drawGradient) F(inputOwnerPop) F(inputOwnerPush) F(inputOwnerTop) F(layerBegin) F(layerDraw) F(layerEnd) F(phoneScreenOpen) F(phoneScreenShow)
#define F(n) extern decltype(&::n) late_##n;
VH_LATE(F)
#undef F
const char* lateLoad();  // le nom de la première qui manque, ou rien si tout y est
#ifndef VH_LATE_IMPL
#define clipBegin late_clipBegin
#define clipEnd late_clipEnd
#define drawGradient late_drawGradient
#define inputOwnerPop late_inputOwnerPop
#define inputOwnerPush late_inputOwnerPush
#define inputOwnerTop late_inputOwnerTop
#define layerBegin late_layerBegin
#define layerDraw late_layerDraw
#define layerEnd late_layerEnd
#define phoneScreenOpen late_phoneScreenOpen
#define phoneScreenShow late_phoneScreenShow
#endif
