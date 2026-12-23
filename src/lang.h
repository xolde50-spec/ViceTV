#pragma once
// Français ou anglais. Les textes sont écrits en français dans le code ; T() rend leur version anglaise si besoin.
extern int g_lang;                 // 0 français, 1 anglais
const char* T(const char* fr);
int langOfWindows();               // la langue de Windows, pour une première installation
