// Theme Studio: texto solo en espanol (sin tabla de traduccion). gfx.h llama a tr() al dibujar.
#pragma once
static int g_lang = 0;
static inline const char *tr(const char *s) { return s; }
