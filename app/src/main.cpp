// Theme Studio - app PS4 (OpenOrbis) para bajar e instalar temas personalizados.
// Base de pantalla, mando, red y actualizacion: McStore (mismo autor).
//
// Version 1: menu minimalista (2 columnas), lista de temas del repo (temas.json) que se bajan a /data/pkg,
// y autoactualizacion igual que McStore (VERSION + app_update.json en la raiz del repo, L3).
// Texto sin tildes: la fuente de la app es ASCII.
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <sys/stat.h>
#include <atomic>
#include <thread>

#include "platform.h"
#include "gfx.h"
#include "net.h"

#ifndef APP_VERSION
#define APP_VERSION "1.00"
#endif
// Catalogo de temas del repo. app_update.json se busca en la misma carpeta (como McStore con catalog.json).
#ifndef CATALOG_URL
#define CATALOG_URL "https://raw.githubusercontent.com/Y4ll/-ps4-theme-maker/main/temas.json"
#endif
#define APP_PKG_PREFIX "ThemeStudio-"
#define PKG_DIR "/data/pkg"
#define MAX_THEMES 60
#define MAX_JSON (512 * 1024)

// ---------- estilos (colores intercambiables) ----------
static uint32_t C_BG, C_BG2, C_PANEL, C_PANEL2, C_TEXT, C_DIM, C_ACC, C_ACC2, C_OK, C_ERR;
static int g_style = 0;
#define NSTYLES 2
static const char *STYLE_NAME[NSTYLES] = {"Dorado y negro", "Azul y negro"};

static void apply_style(int s) {
    uint32_t gold = RGB(212, 175, 55), blue = RGB(30, 155, 255);
    C_BG = RGB(6, 6, 9);
    C_BG2 = s == 0 ? RGB(22, 18, 6) : RGB(6, 14, 30);
    C_PANEL = RGB(17, 18, 26);
    C_PANEL2 = RGB(30, 32, 44);
    C_TEXT = RGB(245, 245, 245);
    C_DIM = RGB(150, 153, 168);
    C_ACC = s == 0 ? gold : blue;
    C_ACC2 = s == 0 ? blue : gold;
    C_OK = RGB(90, 210, 140);
    C_ERR = RGB(255, 95, 95);
}

// ---------- estado ----------
enum { S_MENU, S_THEMES, S_ABOUT, S_CREATE, S_WALLCAT, S_WALLRES, S_NAME };
static int g_scr = S_MENU;
static int g_sel = 0, g_top = 0;
static char g_status[260] = "";
static uint32_t g_statusCol;
static char g_updHint[48] = "";  // "Nueva version X (L3)" cuando hay actualizacion
static Item g_all[MAX_THEMES];     // catalogo completo (temas.json)
static int g_allN = 0;
static Item g_themes[MAX_THEMES];  // lo que se ve: todos o solo los animados
static int g_themeN = 0;
static int g_filter = 0;           // 0 = todos, 1 = solo animados
static bool g_themesLoaded = false;

static void set_status(uint32_t col, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void set_status(uint32_t col, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_status, sizeof(g_status), fmt, ap);
    va_end(ap);
    g_statusCol = col;
}

static void mkdir_p(const char *dir) {
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s", dir);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
}

#include "creator.h"

static void fmt_size(long b, char *out, size_t cap) {
    if (b <= 0) snprintf(out, cap, "?");
    else if (b < 1024) snprintf(out, cap, "%ld B", b);
    else if (b < 1024 * 1024) snprintf(out, cap, "%.1f KB", b / 1024.0);
    else snprintf(out, cap, "%.1f MB", b / 1048576.0);
}

// ---------- configuracion (solo el estilo) ----------
static void config_save() {
    mkdir_p(plat_data_dir());
    char p[300];
    snprintf(p, sizeof(p), "%s/config.txt", plat_data_dir());
    FILE *f = fopen(p, "wb");
    if (!f) return;
    fprintf(f, "style=%d\n", g_style);
    fclose(f);
}

static void config_load() {
    char p[300], line[80];
    snprintf(p, sizeof(p), "%s/config.txt", plat_data_dir());
    FILE *f = fopen(p, "rb");
    if (!f) return;
    while (fgets(line, sizeof(line), f)) {
        int v;
        if (sscanf(line, "style=%d", &v) == 1 && v >= 0 && v < NSTYLES) g_style = v;
    }
    fclose(f);
}

// ---------- trabajos de red (en un hilo, para no congelar la pantalla) ----------
// kind 1 = lista de temas (temas.json), 2 = descargar un archivo (tema o PKG de la app), 3 = buscar actualizacion de la app
struct Job {
    std::atomic<int> running;
    std::atomic<bool> cancel;
    std::atomic<long> done, total;
    int kind;
    char url[420];
    char finalPath[420];
    int ok;
    char err[200];
    char *raw;
};
static Job g_j;
static bool g_active = false;
static bool g_silent = false;     // la busqueda de version corre sin ventana (al abrir la app)
static bool g_pkgDl = false;      // true si la descarga en curso es el PKG de la propia app
static char g_dlName[96] = "";
static uint64_t g_jobStart = 0;

static bool job_progress(long done, long total, void *) {
    g_j.done = done;
    g_j.total = total;
    return !g_j.cancel.load();
}

static void job_main() {
    Job &j = g_j;
    if (j.kind == 2) {
        char part[440];
        snprintf(part, sizeof(part), "%s.part", j.finalPath);
        FILE *fp = fopen(part, "wb");
        if (!fp) {
            snprintf(j.err, sizeof(j.err), "No se pudo crear %s", part);
        } else {
            int st = fetch(j.url, NULL, NULL, 0, fp, job_progress, NULL, j.err, sizeof(j.err));
            fclose(fp);
            if (st != 200) {
                remove(part);
                if (!j.err[0]) snprintf(j.err, sizeof(j.err), "HTTP %d", st);
            } else {
                remove(j.finalPath);
                if (rename(part, j.finalPath) == 0) j.ok = 1;
                else snprintf(j.err, sizeof(j.err), "No se pudo renombrar a %s", j.finalPath);
            }
        }
    } else {
        char *json = NULL;
        long len = 0;
        int st = fetch(j.url, &json, &len, MAX_JSON, NULL, job_progress, NULL, j.err, sizeof(j.err));
        if (st == 200 && json) { j.raw = json; j.ok = 1; }
        else {
            free(json);
            if (!j.err[0]) snprintf(j.err, sizeof(j.err), "HTTP %d", st);
        }
    }
    j.running = 0;  // lo ultimo: despues de esto el hilo principal puede leer todo
}

static bool job_start(int kind, const char *url, const char *finalPath, const char *dlName) {
    if (g_active) return false;
    g_j.cancel = false;
    g_j.done = 0;
    g_j.total = 0;
    g_j.kind = kind;
    snprintf(g_j.url, sizeof(g_j.url), "%s", url);
    snprintf(g_j.finalPath, sizeof(g_j.finalPath), "%s", finalPath ? finalPath : "");
    g_j.ok = 0;
    g_j.err[0] = 0;
    g_j.raw = NULL;
    snprintf(g_dlName, sizeof(g_dlName), "%s", dlName ? dlName : "");
    g_j.running = 1;
    g_active = true;
    g_jobStart = plat_ms();
    try {
        std::thread(job_main).detach();
    } catch (...) {
        g_active = false;
        g_j.running = 0;
        set_status(C_ERR, "No se pudo iniciar el hilo de red");
        return false;
    }
    return true;
}

static void job_cancel() {
    if (g_active) g_j.cancel = true;  // el hilo termina solo; job_poll limpia
}

// ---------- actualizacion de la propia app (copiado de McStore) ----------
// Formato de app_update.json: [{"name":"1.01","summary":"que cambia","url":"ThemeStudio.pkg","size":123456}]
// La actualizacion NO se instala sola: se baja a /data/pkg y se instala desde Package Installer.
struct AppUpd { bool avail; char ver[32]; char url[420]; long size; };
static AppUpd g_upd = {false, "", "", 0};

static int ver_cmp(const char *x, const char *y) {  // >0 si x es mas nueva que y
    int a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
    sscanf(x, "%d.%d.%d", &a[0], &a[1], &a[2]);
    sscanf(y, "%d.%d.%d", &b[0], &b[1], &b[2]);
    for (int i = 0; i < 3; i++)
        if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    return 0;
}

// Al abrir la app borra de /data/pkg lo que ya se uso:
//  - ThemeStudio-X.pkg con version <= la actual (la app ya esta actualizada), como McStore.
//  - Tema-*.pkg (temas bajados en una sesion anterior): para instalarlos hay que salir de la app a Package Installer,
//    asi que al volver a abrirla ya estan instalados. Tambien los .part de descargas cortadas.
static int g_cleaned = 0;
static void pkg_cleanup_cb(const char *name, void *) {
    char p[300];
    snprintf(p, sizeof(p), "%s/%s", PKG_DIR, name);
    size_t n = strlen(name), pl = strlen(APP_PKG_PREFIX);
    if (!strncmp(name, "Tema-", 5) && ((n > 4 && !strcmp(name + n - 4, ".pkg")) || (n > 9 && !strcmp(name + n - 9, ".pkg.part")))) {
        if (remove(p) == 0) g_cleaned++;
        return;
    }
    if (strncmp(name, APP_PKG_PREFIX, pl) || !strstr(name, ".pkg")) return;
    if (ver_cmp(name + pl, APP_VERSION) <= 0 && remove(p) == 0) g_cleaned++;
}
static void pkg_cleanup() { plat_listdir(PKG_DIR, pkg_cleanup_cb, NULL); }

static void check_app_update() {
    if (g_active) return;
    if (g_upd.avail) {
        // segunda pulsacion: bajar el PKG nuevo a /data/pkg (se instala luego desde Package Installer)
        mkdir_p(PKG_DIR);
        char fp[300], nm[96];
        snprintf(fp, sizeof(fp), "%s/%s%s.pkg", PKG_DIR, APP_PKG_PREFIX, g_upd.ver);
        snprintf(nm, sizeof(nm), "Theme Studio %s (PKG)", g_upd.ver);
        g_pkgDl = true;
        if (job_start(2, g_upd.url, fp, nm)) {
            g_j.total = g_upd.size;
            set_status(C_TEXT, "Descargando Theme Studio %s...", g_upd.ver);
        }
        return;
    }
    char url[420];
    resolve_url(CATALOG_URL, "app_update.json", url, sizeof(url));
    { size_t L = strlen(url); snprintf(url + L, sizeof(url) - L, "?nc=%ld", (long)time(NULL)); }  // sin cache de GitHub
    if (!g_silent) set_status(C_TEXT, "Buscando actualizacion de Theme Studio...");
    job_start(3, url, NULL, NULL);
}

static bool is_animated(const Item &it) { return strncmp(it.summary, "Tema animado", 12) == 0; }

// Copia de g_all a g_themes segun el filtro (sin volver a bajar el json).
static void apply_filter() {
    g_themeN = 0;
    for (int i = 0; i < g_allN; i++)
        if (g_filter == 0 || is_animated(g_all[i])) g_themes[g_themeN++] = g_all[i];
    g_sel = 0;
    g_top = 0;
}

static void theme_list_load() {
    if (g_active) return;
    set_status(C_TEXT, "Cargando temas del repo...");
    char url[460];
    snprintf(url, sizeof(url), "%s?nc=%ld", CATALOG_URL, (long)time(NULL));  // ?nc= evita la copia en cache de GitHub (unos 5 min)
    job_start(1, url, NULL, NULL);
}

static void theme_download_item(const Item &it) {
    if (g_active) return;
    if (!it.url[0]) { set_status(C_ERR, "Ese tema no trae URL."); return; }
    char url[420], base[120], fp[300];
    resolve_url(CATALOG_URL, it.url, url, sizeof(url));
    safe_filename(it.name[0] ? it.name : it.id, base, sizeof(base));
    for (char *q = base; *q; q++)
        if (*q == ' ') *q = '_';
    mkdir_p(PKG_DIR);
    snprintf(fp, sizeof(fp), "%s/Tema-%s.pkg", PKG_DIR, base);
    g_pkgDl = false;
    if (job_start(2, url, fp, it.name)) {
        g_j.total = it.size;
        set_status(C_TEXT, "Descargando %s...", it.name);
    }
}

static void theme_download(int idx) {
    if (idx < 0 || idx >= g_themeN) return;
    theme_download_item(g_themes[idx]);
}

// Termino el trabajo de red: aplica el resultado en el hilo principal.
static void job_poll() {
    if (!g_active || g_j.running.load()) return;
    g_active = false;
    int kind = g_j.kind;
    bool silent = g_silent;
    g_silent = false;
    if (g_j.cancel.load()) {
        free(g_j.raw);
        g_j.raw = NULL;
        g_pkgDl = false;
        set_status(C_DIM, "Cancelado.");
        return;
    }
    if (kind == 1) {
        if (g_j.ok) {
            g_allN = parse_items(g_j.raw, g_all, MAX_THEMES);
            g_themesLoaded = true;
            apply_filter();
            if (g_themeN) set_status(C_OK, "%d tema(s). X: bajar el PKG a /data/pkg.", g_themeN);
            else if (g_filter) set_status(C_DIM, "Todavia no hay temas animados. Crea uno con el generador (Actions, tipo animated).");
            else set_status(C_DIM, "Todavia no hay temas en el repo (temas.json vacio).");
        } else {
            set_status(C_ERR, "No pude cargar los temas: %s", g_j.err);
        }
    } else if (kind == 2) {
        if (g_j.ok) {
            if (g_pkgDl) set_status(C_OK, "Listo: instala ThemeStudio-%s.pkg desde Package Installer.", g_upd.ver);
            else set_status(C_OK, "Tema en /data/pkg. Instalalo con Package Installer; al reabrir la app se borra solo.");
        } else {
            set_status(C_ERR, "Fallo la descarga: %s", g_j.err);
        }
        g_pkgDl = false;
    } else if (kind == 4) {  // buscar fondos (Wallhaven)
        if (g_j.ok) {
            g_wpN = wp_parse(g_j.raw);
            g_sel = 0;
            g_top = 0;
            if (g_wpN) { g_scr = S_WALLRES; set_status(C_OK, "%d fondos. X: usar este fondo. L1/R1: otra pagina.", g_wpN); }
            else set_status(C_DIM, "No encontre fondos en esa pagina. Prueba otra categoria.");
        } else {
            set_status(C_ERR, "No pude buscar fondos: %s", g_j.err);
        }
    } else if (kind == 3) {
        if (!g_j.ok) {
            if (!silent) set_status(C_ERR, "No pude mirar GitHub: %s (falta app_update.json en tu repo?)", g_j.err);
        } else {
            Item *u = new Item[2];
            int n = parse_items(g_j.raw, u, 2);
            if (n == 0) {
                if (!silent) set_status(C_ERR, "app_update.json no tiene datos.");
            } else if (ver_cmp(u[0].name, APP_VERSION) > 0 && u[0].url[0]) {
                g_upd.avail = true;
                snprintf(g_upd.ver, sizeof(g_upd.ver), "%s", u[0].name);
                resolve_url(g_j.url, u[0].url, g_upd.url, sizeof(g_upd.url));
                g_upd.size = u[0].size;
                snprintf(g_updHint, sizeof(g_updHint), "Nueva version %s (L3)", u[0].name);
                set_status(C_OK, "Hay version nueva %s (tienes %s): %s. Pulsa L3 para bajar el PKG.", u[0].name, APP_VERSION, u[0].summary);
            } else {
                g_upd.avail = false;
                g_updHint[0] = 0;
                if (!silent) set_status(C_OK, "Theme Studio %s esta al dia.", APP_VERSION);
            }
            delete[] u;
        }
    }
    free(g_j.raw);
    g_j.raw = NULL;
}

// ---------- dibujo ----------
static uint32_t *g_bg = NULL;
static int g_bgStyle = -1;

static void build_bg() {
    if (!g_bg) g_bg = (uint32_t *)malloc((size_t)SCREEN_W * SCREEN_H * 4);
    if (!g_bg) return;
    uint32_t *keep = FB;
    FB = g_bg;
    fill_vgrad(0, 0, SCREEN_W, SCREEN_H, C_BG, C_BG2);
    FB = keep;
    g_bgStyle = g_style;
}

static void triangle(int cx, int baseY, int halfW, int h, uint32_t c) {
    for (int i = 0; i < h; i++) {
        int w = halfW * i / h;
        fill(cx - w, baseY - h + i, w * 2 + 1, 1, c);
    }
}

static void wrap_text(int x, int y, const char *s, int cols, int scale, uint32_t col, int maxLines) {
    char line[160];
    int lines = 0;
    while (*s && lines < maxLines) {
        int n = (int)strlen(s);
        if (n > cols) {
            n = cols;
            while (n > 0 && s[n] != ' ') n--;
            if (n == 0) n = cols;
        }
        if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
        memcpy(line, s, n);
        line[n] = 0;
        text(x, y + lines * 16 * scale + lines * 6, line, scale, col);
        s += n;
        while (*s == ' ') s++;
        lines++;
    }
}

static void draw_header(const char *sub) {
    text(80, 44, "THEME STUDIO", 5, C_ACC);
    text(84, 128, sub, 2, C_DIM);
    char v[32];
    snprintf(v, sizeof(v), "v%s", APP_VERSION);
    text(SCREEN_W - 80 - text_w(v, 2), 52, v, 2, C_DIM);
    if (g_updHint[0]) {
        int w = text_w(g_updHint, 2) + 28;
        fill(SCREEN_W - 80 - w, 90, w, 40, C_ACC);
        text(SCREEN_W - 80 - w + 14, 100, g_updHint, 2, C_BG);
    }
    fill(80, 168, SCREEN_W - 160, 3, C_ACC);
}

static void draw_footer(const char *hints) {
    if (g_status[0]) text(80, 972, g_status, 2, g_statusCol, 108);
    text(80, 1020, hints, 2, C_DIM, 108);
}

static void draw_preview_box(int x, int y, int w, int h) {
    fill(x - 4, y - 4, w + 8, h + 8, C_ACC);
    fill_vgrad(x, y, w, h, RGB(8, 10, 18), C_ACC2 == RGB(30, 155, 255) ? RGB(14, 60, 110) : RGB(70, 55, 10));
    triangle(x + w / 3, y + h - 60, w / 4, h / 2, C_PANEL2);
    triangle(x + w / 2 + 80, y + h - 60, w / 3, h / 3, C_PANEL);
    fill(x, y + h - 60, w, 60, C_PANEL);
    int r = 34;
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        fill(x + w - 150 - dx, y + 70 + dy, dx * 2 + 1, 1, C_ACC);
    }
}

static bool g_usbOn = false;
static char g_usbDiag[80] = "";
static int g_mx = SCREEN_W / 2, g_my = SCREEN_H / 2, g_mshow = 0;

#define MENU_N 9
static const char *MENU_LABEL[MENU_N] = {"Crear tema", "Foto desde iPhone", "Buscar fondos", "Mis temas", "Temas animados", "Estilo", "Buscar actualizacion", "Teclado y raton", "Acerca de"};
static const char *MENU_DESC[MENU_N] = {
    "Crea un tema normal o animado con tu foto, GIF o video. Eliges modo, velocidad, oscurecer, desenfoque y color. Se crea aqui mismo en la PS4, sin GitHub.",
    "Sube una foto, GIF o video desde el iPhone (Safari) a la PS4 por la red wifi, como en McStore. Despues pulsa CREAR TEMA.",
    "Elige un fondo de pantalla por categoria (Wallhaven) y usalo como tema. Sin vista previa: se ve el codigo y la resolucion.",
    "Lista los temas de tu repo y baja el PKG a /data/pkg. Instalalo con Package Installer; la app borra el PKG al abrirse de nuevo.",
    "Solo los temas animados (GIF/video) hechos con el generador. Baja el PKG a /data/pkg; instalalo con Package Installer y aplicalo a mano en Ajustes > Temas.",
    "Cambia los colores de la app. X para alternar entre los estilos.",
    "Mira GitHub por una version nueva de Theme Studio. Tambien con L3. Una segunda pulsacion baja el PKG a /data/pkg.",
    "Activa un teclado y un raton USB conectados a la PS4. Clic izquierdo elige, clic derecho vuelve, la rueda sube y baja. Se apaga al cerrar la app.",
    "Version, repo y como se instala un tema.",
};

static void draw_menu() {
    draw_header("Temas personalizados para PS4");
    int x = 80, y = 200, w = 720, rh = 84;
    for (int i = 0; i < MENU_N; i++) {
        bool sel = i == g_sel;
        int ry = y + i * rh;
        if (sel) {
            fill(x, ry, w, rh - 10, C_PANEL2);
            fill(x, ry, 10, rh - 10, C_ACC);
        } else {
            fill(x, ry, w, rh - 10, C_PANEL);
        }
        char lb[96];
        if (i == 5) snprintf(lb, sizeof(lb), "Estilo: %s", STYLE_NAME[g_style]);
        else if (i == 7) snprintf(lb, sizeof(lb), "Teclado y raton: %s", g_usbOn ? "Si" : "No");
        else snprintf(lb, sizeof(lb), "%s", MENU_LABEL[i]);
        text(x + 36, ry + 18, lb, 3, sel ? C_TEXT : C_DIM, 26);
    }
    int px = 880, py = 210, pw = 960, ph = 540;
    draw_preview_box(px, py, pw, ph);
    text(px + 24, py + ph - 48, "Vista previa", 2, C_DIM);
    wrap_text(px, py + ph + 36, MENU_DESC[g_sel], 58, 2, C_TEXT, 4);
    if (g_usbOn && g_sel == 7) text(px, py + ph + 200, g_usbDiag, 2, C_ACC, 58);
    draw_footer("Arriba/Abajo: mover   X: elegir   L3: buscar actualizacion");
}

static void draw_themes() {
    draw_header(g_filter ? "Temas animados (repo)" : "Mis temas (repo)");
    int x = 80, y = 210, w = 720, rh = 72, rows = 9;
    if (!g_themesLoaded) {
        text(x, y + 20, g_active ? "Cargando..." : "No se cargo la lista. Triangulo: reintentar.", 2, C_DIM);
    } else if (g_themeN == 0) {
        text(x, y + 20, g_filter ? "Todavia no hay temas animados." : "Todavia no hay temas en el repo.", 2, C_DIM);
    }
    for (int i = 0; i < rows && g_top + i < g_themeN; i++) {
        int idx = g_top + i, ry = y + i * rh;
        bool sel = idx == g_sel;
        fill(x, ry, w, rh - 8, sel ? C_PANEL2 : C_PANEL);
        if (sel) fill(x, ry, 10, rh - 8, C_ACC);
        text(x + 30, ry + 16, g_themes[idx].name[0] ? g_themes[idx].name : g_themes[idx].id, 2, sel ? C_TEXT : C_DIM, 40);
    }
    int px = 880, py = 210, pw = 960, ph = 540;
    draw_preview_box(px, py, pw, ph);
    if (g_themeN > 0 && g_sel < g_themeN) {
        const Item &it = g_themes[g_sel];
        char sz[24], s[200];
        fmt_size(it.size, sz, sizeof(sz));
        text(px + 24, py + ph - 48, it.name[0] ? it.name : it.id, 2, C_TEXT, 70);
        snprintf(s, sizeof(s), "Tamano: %s", sz);
        text(px, py + ph + 36, s, 2, C_ACC);
        wrap_text(px, py + ph + 80, it.summary[0] ? it.summary : "Tema de PS4 hecho con tu generador.", 58, 2, C_TEXT, 3);
    }
    draw_footer("X: bajar PKG   Cuadro: borrar PKG   Triangulo: recargar   Circulo: volver");
}

// ---------- crear tema ----------
#define CR_ROWS 9

static void short_src(char *out, size_t cap) {
    std::lock_guard<std::mutex> lk(g_crMx);
    if (g_crFile[0]) snprintf(out, cap, "%s", g_crFile);
    else if (g_crUrl[0]) {
        const char *sl = strrchr(g_crUrl, '/');
        snprintf(out, cap, "web: %s", sl ? sl + 1 : g_crUrl);
    } else snprintf(out, cap, "sin elegir");
}

// Ejemplo de la pantalla de Ajustes con el color elegido
static void draw_menu_example(int x, int y, int w, int h) {
    const unsigned char *c = CR_MENU_RGB[g_cr.menu];
    const uint32_t tc = g_cr.menu == 17 ? RGB(128, 128, 128) : C_TEXT;
    fill(x - 4, y - 4, w + 8, h + 8, C_ACC);
    fill(x, y, w, h, RGB(c[0], c[1], c[2]));
    text(x + 60, y + 36, "Ajustes", 4, tc);
    fill(x + 24, y + 96, w - 48, 2, tc);
    static const char *IT[5] = {"Accesibilidad", "Gestion de cuentas", "Red", "Notificaciones", "Almacenamiento"};
    for (int i = 0; i < 5; i++) {
        int ry = y + 118 + i * 68;
        fill(x + 150, ry + 8, 36, 36, tc);
        text(x + 214, ry + 14, IT[i], 3, tc);
        if (i == 1) {  // fila marcada
            fill(x + 130, ry - 4, w - 260, 3, tc); fill(x + 130, ry + 58, w - 260, 3, tc);
            fill(x + 130, ry - 4, 3, 65, tc); fill(x + w - 133, ry - 4, 3, 65, tc);
        } else fill(x + 214, ry + 58, w - 360, 1, C_DIM);
    }
}

// Vista previa: como quedan los iconos en el menu de la PS4
struct IcThumb { int w, h; std::vector<uint32_t> px; std::vector<uint8_t> al; };
static IcThumb ic_thumb(const std::vector<uint8_t> &data, int w, int h, bool crop) {
    IcThumb t;
    t.w = w; t.h = h;
    imgdec::Img im;
    std::string err;
    if (data.size() < 8 || !imgdec::decode_any(data.data(), data.size(), im, err) || im.w < 1 || im.h < 1) { t.w = t.h = 0; return t; }
    t.px.resize((size_t)w * h);
    t.al.resize((size_t)w * h, 255);
    int cw = im.w, ch = im.h;
    if (crop) { if (cw * h > ch * w) cw = ch * w / h; else ch = cw * h / w; }
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            size_t s = (size_t)((im.h - ch) / 2 + y * ch / h) * im.w + (im.w - cw) / 2 + x * cw / w;
            const uint8_t *p = &im.px[s * 3];
            t.px[(size_t)y * w + x] = RGB(p[0], p[1], p[2]);
            if (!im.al.empty()) t.al[(size_t)y * w + x] = im.al[s];
        }
    return t;
}
static void ic_blend(int x0, int y0, const IcThumb &t) {
    for (int y = 0; y < t.h; y++)
        for (int x = 0; x < t.w; x++) {
            int a = t.al[(size_t)y * t.w + x], X = x0 + x, Y = y0 + y;
            if (!a || X < 0 || X >= SCREEN_W || Y < 0 || Y >= SCREEN_H) continue;
            uint32_t s = t.px[(size_t)y * t.w + x], &d = FB[(size_t)Y * SCREEN_W + X];
            if (a == 255) { d = s; continue; }
            int r = ((s >> 16) & 255) + (int)((d >> 16) & 255) * (255 - a) / 255;  // s ya viene multiplicado
            int g = ((s >> 8) & 255) + (int)((d >> 8) & 255) * (255 - a) / 255;
            int b = (s & 255) + (int)(d & 255) * (255 - a) / 255;
            d = RGB(r > 255 ? 255 : r, g > 255 ? 255 : g, b > 255 ? 255 : b);
        }
}
static bool ic_light() { return g_cr.icons == 2 || g_cr.icons == 3; }

// Miniaturas de Wallhaven: se bajan en un hilo aparte, una a la vez.
static std::atomic<int> g_thBusy(0);
static std::string g_thUrl;                 // la que se esta bajando
static std::vector<uint8_t> g_thData;       // lo escribe el hilo antes de poner g_thBusy a 0
static std::vector<std::pair<std::string, IcThumb> > g_thCache;
static void th_main(std::string url) {
    char *buf = NULL, err[200] = "";
    long len = 0;
    int st = fetch(url.c_str(), &buf, &len, 3000000, NULL, NULL, NULL, err, sizeof(err));
    g_thData.clear();
    if (st == 200 && buf && len > 0) g_thData.assign((const uint8_t *)buf, (const uint8_t *)buf + len);
    free(buf);
    g_thBusy = 0;
}
// miniatura ya escalada, o NULL mientras se baja. w == 0: no se pudo.
static const IcThumb *th_get(const char *url, int w, int h) {
    if (!url[0]) return NULL;
    if (!g_thBusy.load() && !g_thUrl.empty()) {  // termino una descarga
        if (g_thCache.size() >= 8) g_thCache.erase(g_thCache.begin());
        g_thCache.push_back({g_thUrl, ic_thumb(g_thData, w, h, true)});
        g_thUrl.clear();
    }
    for (size_t i = 0; i < g_thCache.size(); i++)
        if (g_thCache[i].first == url) return &g_thCache[i].second;
    if (!g_thBusy.load() && g_thUrl.empty()) {
        g_thUrl = url;
        g_thBusy = 1;
        try { std::thread(th_main, g_thUrl).detach(); } catch (...) { g_thBusy = 0; g_thData.clear(); }
    }
    return NULL;
}
static char g_chosenThumb[120] = "", g_chosenUrl[220] = "";  // fondo elegido en Buscar fondos

static void draw_icons_example(int x, int y, int w, int h, const char *thumbUrl = NULL) {
    static int pack = -1, gen = -1;
    static std::string bgName = "?";
    static IcThumb bg, th[19];
    std::string file;
    { std::lock_guard<std::mutex> lk(g_crMx); file = g_crFile; }
    if (file != bgName) {
        bgName = file;
        std::vector<uint8_t> d;
        if (!file.empty()) {
            char p[400];
            snprintf(p, sizeof(p), "%s/inputs/%s", plat_data_dir(), file.c_str());
            FILE *f = fopen(p, "rb");
            if (f) {
                uint8_t b[8192];
                size_t r;
                while ((r = fread(b, 1, sizeof(b), f)) > 0 && d.size() < 8000000) d.insert(d.end(), b, b + r);
                fclose(f);
                if (d.size() >= 8000000) d.clear();
            }
        }
        bg = ic_thumb(d, w, h, true);
    }
    if (pack != g_cr.icons || gen != g_icGen.load()) {
        pack = g_cr.icons;
        gen = g_icGen.load();
        IcFiles files;
        ic_files(pack, files);
        for (int i = 0; i < 19; i++) {
            char want[80];
            if (i < 9) snprintf(want, sizeof(want), "texture/function_icon/%s.png", IC_FUNC[i]);
            else snprintf(want, sizeof(want), "texture/content_icon/%s.png", IC_CONTENT[i - 9]);
            th[i] = IcThumb();
            th[i].w = th[i].h = 0;
            for (size_t k = 0; k < files.size(); k++)
                if (files[k].first == want) { th[i] = ic_thumb(files[k].second, i < 9 ? 72 : 150, i < 9 ? 72 : 150, false); break; }
        }
    }
    fill(x - 4, y - 4, w + 8, h + 8, C_ACC);
    if (!thumbUrl && file.empty() && g_chosenThumb[0]) {
        std::lock_guard<std::mutex> lk(g_crMx);
        if (!strcmp(g_crUrl, g_chosenUrl)) thumbUrl = g_chosenThumb;
    }
    const IcThumb *web = thumbUrl ? th_get(thumbUrl, w, h) : NULL;
    if (web && web->w) ic_blend(x, y, *web);
    else if (bg.w && !thumbUrl) ic_blend(x, y, bg);
    else fill(x, y, w, h, ic_light() ? RGB(235, 235, 238) : RGB(14, 18, 34));
    for (int i = 0; i < 9; i++) {  // barra de arriba
        int ix = x + 40 + i * 100, iy = y + 24;
        if (th[i].w) ic_blend(ix, iy, th[i]);
        else fill(ix + 18, iy + 18, 36, 36, C_DIM);
    }
    for (int i = 0; i < 9; i++) {  // cuadros (5 + 4; "disco capa" es una capa, no se muestra)
        int ix = x + 45 + (i % 5) * 180, iy = y + 140 + (i / 5) * 180;
        if (th[9 + i].w) ic_blend(ix, iy, th[9 + i]);
        else { fill(ix, iy, 150, 150, C_PANEL2); text(ix + 40, iy + 66, "PS4", 3, C_DIM); }
    }
}

// ---------- teclado para el nombre del tema ----------
#define KB_COLS 10
#define KB_CHARS 40
#define KB_N (KB_CHARS + 3)  // + espacio, borrar, listo
static const char KB_TXT[KB_CHARS + 1] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ-.0123456789_!";
static char g_kbName[41] = "";
static int g_kbLower = 0;

static void draw_name() {
    draw_header("Nombre del tema");
    fill(360, 200, 1200, 90, C_PANEL2);
    char s[60];
    snprintf(s, sizeof(s), "%s_", g_kbName);
    text(390, 230, s, 4, C_TEXT, 44);
    for (int i = 0; i < KB_CHARS; i++) {
        int x = 360 + (i % KB_COLS) * 120, y = 340 + (i / KB_COLS) * 110;
        fill(x, y, 108, 96, i == g_sel ? C_ACC : C_PANEL);
        char c = KB_TXT[i];
        if (g_kbLower && c >= 'A' && c <= 'Z') c = (char)(c + 32);
        char k[2] = {c, 0};
        text(x + 38, y + 30, k, 4, i == g_sel ? C_PANEL : C_TEXT);
    }
    static const char *B[3] = {"ESPACIO", "BORRAR", "LISTO"};
    for (int i = 0; i < 3; i++) {
        int x = 360 + i * 400, y = 340 + 4 * 110;
        bool sel = g_sel == KB_CHARS + i;
        fill(x, y, 388, 96, sel ? C_ACC : C_PANEL);
        text(x + 110, y + 34, B[i], 3, sel ? C_PANEL : C_TEXT);
    }
    text(360, 900, "Si lo dejas vacio, el nombre es automatico.", 2, C_DIM);
    draw_footer("X: escribir   Cuadro: borrar   L1: mayus/minus   Triangulo: vaciar   Circulo: cancelar");
}

static void kb_open() {
    std::lock_guard<std::mutex> lk(g_crMx);
    snprintf(g_kbName, sizeof(g_kbName), "%s", g_crName);
    g_scr = S_NAME;
    g_sel = 0;
}
static void kb_close(bool save) {
    if (save) {
        std::string n = g_kbName;
        while (!n.empty() && n.back() == ' ') n.pop_back();
        while (!n.empty() && n[0] == ' ') n.erase(0, 1);
        std::lock_guard<std::mutex> lk(g_crMx);
        snprintf(g_crName, sizeof(g_crName), "%s", n.c_str());
    }
    g_scr = S_CREATE;
    g_sel = 7;
}
static void input_name(uint32_t p) {
    int row = g_sel < KB_CHARS ? g_sel / KB_COLS : 4;
    int col = g_sel < KB_CHARS ? g_sel % KB_COLS : (g_sel - KB_CHARS) * 4;
    if (p & (BTN_LEFT | BTN_RIGHT)) {
        int d = (p & BTN_RIGHT) ? 1 : -1;
        g_sel = (g_sel + d + KB_N) % KB_N;
    } else if (p & (BTN_UP | BTN_DOWN)) {
        row = (row + ((p & BTN_DOWN) ? 1 : 4)) % 5;
        g_sel = row < 4 ? row * KB_COLS + col : KB_CHARS + (col < 4 ? 0 : col < 7 ? 1 : 2);
    }
    size_t len = strlen(g_kbName);
    char add = 0;
    bool del = (p & BTN_SQUARE) != 0;
    if (p & BTN_L1) g_kbLower = !g_kbLower;
    if (p & BTN_TRIANGLE) { g_kbName[0] = 0; return; }
    if (p & BTN_CIRCLE) { kb_close(false); return; }
    if (p & BTN_CROSS) {
        if (g_sel < KB_CHARS) {
            add = KB_TXT[g_sel];
            if (g_kbLower && add >= 'A' && add <= 'Z') add = (char)(add + 32);
        } else if (g_sel == KB_CHARS) add = ' ';
        else if (g_sel == KB_CHARS + 1) del = true;
        else { kb_close(true); return; }
    }
    if (del && len) g_kbName[len - 1] = 0;
    else if (add && len + 1 < sizeof(g_kbName)) { g_kbName[len] = add; g_kbName[len + 1] = 0; }
}

static void draw_create() {
    draw_header("Crear tema normal o animado");
    int x = 80, y = 200, w = 720, rh = 76;
    char src[140];
    short_src(src, sizeof(src));
    for (int i = 0; i < CR_ROWS; i++) {
        bool sel = i == g_sel, off = false;
        int ry = y + i * rh;
        fill(x, ry, w, rh - 8, sel ? C_PANEL2 : C_PANEL);
        if (sel) fill(x, ry, 10, rh - 8, C_ACC);
        char lb[160];
        switch (i) {
            case 0: snprintf(lb, sizeof(lb), "Modo:  < %s >", CR_MODE[g_cr.mode]); break;
            case 1: snprintf(lb, sizeof(lb), "Oscurecer:  < %s >", CR_DARKEN[g_cr.darken]); break;
            case 2: snprintf(lb, sizeof(lb), "Desenfoque:  < %s >", CR_BLUR[g_cr.blur]); break;
            case 3: snprintf(lb, sizeof(lb), "Color de seleccion:  < %s >", CR_ACCENT[g_cr.accent]); break;
            case 4: snprintf(lb, sizeof(lb), "Menu:  < %s >", CR_MENU[g_cr.menu]); break;
            case 5: snprintf(lb, sizeof(lb), "Iconos:  < %s >", IC_PACK[g_cr.icons]); break;
            case 6: snprintf(lb, sizeof(lb), "Fondo:  %.20s", src); break;
            case 7: {
                std::lock_guard<std::mutex> lk(g_crMx);
                snprintf(lb, sizeof(lb), "Nombre:  %s", g_crName[0] ? g_crName : "(automatico)");
                break;
            }
            default: snprintf(lb, sizeof(lb), "CREAR TEMA"); break;
        }
        uint32_t col = off ? C_DIM : (i == 8 ? C_ACC : (sel ? C_TEXT : C_DIM));
        text(x + 36, ry + 20, lb, 3, col, 36);
    }
    int px = 880, py = 200, pw = 960, ph = 540;
    bool theme = false;
    if (g_sel == 4) draw_menu_example(px, py, pw, ph);
    else if (g_sel == 5 || g_crFile[0] || (g_crUrl[0] && !strcmp(g_crUrl, g_chosenUrl))) draw_icons_example(px, py, pw, ph), theme = true;
    else draw_preview_box(px, py, pw, ph);
    if (theme) text(px + 24, py + ph - 32, "Asi quedaria el tema (aproximado)", 2, ic_light() ? RGB(40, 40, 50) : C_TEXT);
    else text(px + 24, py + ph - 48, g_sel == 4 ? "Ejemplo aproximado de Ajustes" : "Vista previa (ilustrativa)", 2, g_sel == 4 ? (g_cr.menu == 17 ? RGB(128, 128, 128) : C_TEXT) : C_DIM);
    char s[200];
    snprintf(s, sizeof(s), "Iconos subidos desde el iPhone: %d", ic_count());
    text(px, py + ph + 24, s, 2, C_TEXT, 58);
    int port = g_csPort.load();
    if (port) snprintf(s, sizeof(s), "iPhone: abre Safari en http://%s:%d", g_csIp, port);
    else snprintf(s, sizeof(s), "iPhone: abriendo el servidor...");
    text(px, py + ph + 64, s, 2, C_ACC, 58);
    char m[240];
    cr_get_msg(m, sizeof(m));
    if (m[0]) wrap_text(px, py + ph + 104, m, 58, 2, g_crState.load() == 4 ? C_ERR : (g_crState.load() == 3 ? C_OK : C_TEXT), 3);
    draw_footer("Izq/Der: cambiar   X: elegir/crear   Triangulo: borrar fondo   Cuadro: cancelar espera   Circulo: volver");
}

static void draw_wallcat() {
    draw_header("Buscar fondos (Wallhaven)");
    int y = 200, w = 354, rh = 60;
    for (int i = 0; i < WP_NCATS; i++) {
        bool sel = i == g_sel;
        int x = 80 + (i / 12) * 366, ry = y + (i % 12) * rh;
        fill(x, ry, w, rh - 8, sel ? C_PANEL2 : C_PANEL);
        if (sel) fill(x, ry, 10, rh - 8, C_ACC);
        text(x + 28, ry + 14, WP_CATS[i].label, 3, sel ? C_TEXT : C_DIM, 18);
    }
    int px = 880, py = 200, pw = 960, ph = 540;
    draw_preview_box(px, py, pw, ph);
    wrap_text(px, py + ph + 36, "Fondos 16:9 de al menos 1920x1080, solo contenido seguro. Elige una categoria con X, luego un fondo de la lista.", 58, 2, C_TEXT, 4);
    draw_footer("Flechas: mover   X: buscar   Circulo: volver");
}

static void draw_wallres() {
    char hd[80];
    snprintf(hd, sizeof(hd), "Fondos: %s  (pagina %d)", WP_CATS[g_wpCat].label, g_wpPage);
    draw_header(hd);
    int x = 80, y = 200, w = 720, rh = 72, rows = 9;
    for (int i = 0; i < rows && g_top + i < g_wpN; i++) {
        int idx = g_top + i, ry = y + i * rh;
        bool sel = idx == g_sel;
        fill(x, ry, w, rh - 8, sel ? C_PANEL2 : C_PANEL);
        if (sel) fill(x, ry, 10, rh - 8, C_ACC);
        char lb[80];
        snprintf(lb, sizeof(lb), "%s   %s", g_wp[idx].id, g_wp[idx].res);
        text(x + 30, ry + 16, lb, 2, sel ? C_TEXT : C_DIM, 40);
    }
    int px = 880, py = 200, pw = 960, ph = 540;
    if (g_sel < g_wpN) {
        draw_icons_example(px, py, pw, ph, g_wp[g_sel].thumb);
        char s[200];
        snprintf(s, sizeof(s), "wallhaven %s  %s", g_wp[g_sel].id, g_wp[g_sel].res);
        text(px, py + ph + 36, s, 2, C_TEXT, 70);
        text(px, py + ph + 72, g_thBusy.load() ? "Cargando la vista previa..." : "Asi quedaria el tema (aproximado).", 2, C_DIM, 60);
    }
    draw_footer("X: usar este fondo   L1/R1: pagina   Circulo: categorias");
}

static void draw_about() {
    draw_header("Acerca de");
    int y = 220;
    text(80, y, "Theme Studio", 4, C_TEXT);
    char s[160];
    snprintf(s, sizeof(s), "Version %s", APP_VERSION);
    text(80, y + 80, s, 3, C_ACC);
    text(80, y + 160, "Repo: Y4ll/-ps4-theme-maker", 2, C_TEXT);
    text(80, y + 210, "Como instalar un tema:", 2, C_ACC);
    text(80, y + 250, "1) Mis temas > X para bajar el PKG a /data/pkg.", 2, C_TEXT);
    text(80, y + 290, "2) Instalalo con Package Installer (GoldHEN).", 2, C_TEXT);
    text(80, y + 330, "3) Ajustes > Temas > Seleccionar tema > Personalizado.", 2, C_TEXT);
    text(80, y + 390, "Es un fpkg: el tema no sobrevive a un reinicio y se aplica a mano.", 2, C_DIM);
    text(80, y + 440, "La app se actualiza como McStore: L3 busca, L3 otra vez baja el PKG.", 2, C_DIM);
    text(80, y + 490, "Iconos: Phosphor (MIT), phosphoricons.com", 2, C_DIM);
    draw_footer("Circulo: volver");
}

static void fmt_secs(char *out, size_t cap) {
    snprintf(out, cap, "%lus", (unsigned long)((plat_ms() - g_jobStart) / 1000));
}

static void draw_busy() {
    if (!g_active || g_silent) return;
    int w = 1300, h = 240, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    fill(x - 4, y - 4, w + 8, h + 8, C_ACC);
    fill(x, y, w, h, C_PANEL);
    char secs[16], s[160];
    fmt_secs(secs, sizeof(secs));
    if (g_dlName[0]) {
        text(x + 40, y + 30, "Descargando", 2, C_ACC);
        text(x + 40, y + 70, g_dlName, 2, C_TEXT, 70);
        int bx = x + 40, by = y + 120, bw = w - 80, bh = 30;
        long dn = g_j.done.load(), tt = g_j.total.load();
        fill(bx, by, bw, bh, C_BG);
        if (tt > 0) fill(bx, by, (int)((long long)bw * (dn > tt ? tt : dn) / tt), bh, C_OK);
        char a1[24], b1[24];
        fmt_size(dn, a1, sizeof(a1));
        fmt_size(tt, b1, sizeof(b1));
        snprintf(s, sizeof(s), "%s / %s   %s   (Circulo: cancelar)", a1, b1, secs);
        text(bx, by + 50, s, 2, C_DIM);
    } else {
        text(x + 40, y + 30, g_j.kind == 3 ? "Buscando actualizacion de Theme Studio..." : g_j.kind == 4 ? "Buscando fondos..." : "Cargando temas...", 2, C_ACC);
        snprintf(s, sizeof(s), g_j.kind == 4 ? "Conectando con Wallhaven   %s" : "Conectando con GitHub   %s", secs);
        text(x + 40, y + 80, s, 2, C_TEXT);
        text(x + 40, y + 130, "Circulo: cancelar", 2, C_DIM);
        if ((plat_ms() - g_jobStart) / 1000 >= 6) text(x + 40, y + 175, "Tarda mucho: revisa tu conexion a internet.", 2, C_ERR);
    }
}

static int clampi(int v, int lo, int hi);
// ---------- teclado y raton USB ----------
// fila bajo el puntero (-1 = ninguna)
static int list_row(int y0, int step, int n) {
    if (g_mx < 80 || g_mx >= 800 || g_my < y0) return -1;
    int i = (g_my - y0) / step;
    return (i < n && (g_my - y0) % step < step - 8) ? i : -1;
}
static int mouse_hit() {
    if (g_scr == S_MENU) return list_row(200, 84, MENU_N);
    if (g_scr == S_CREATE) return list_row(200, 76, CR_ROWS);
    if (g_scr == S_WALLCAT) {
        if (g_mx < 80 || g_mx >= 800 || g_my < 200 || g_my >= 200 + 12 * 60) return -1;
        int i = (g_mx - 80) / 366 * 12 + (g_my - 200) / 60;
        return i < WP_NCATS ? i : -1;
    }
    if (g_scr == S_WALLRES) { int i = list_row(200, 72, 9); return i >= 0 && g_top + i < g_wpN ? g_top + i : -1; }
    if (g_scr == S_THEMES) { int i = list_row(210, 72, 9); return i >= 0 && g_top + i < g_themeN ? g_top + i : -1; }
    if (g_scr == S_NAME) {
        for (int i = 0; i < KB_N; i++) {
            int x = i < KB_CHARS ? 360 + (i % KB_COLS) * 120 : 360 + (i - KB_CHARS) * 400;
            int y = i < KB_CHARS ? 340 + (i / KB_COLS) * 110 : 780;
            int w = i < KB_CHARS ? 108 : 388;
            if (g_mx >= x && g_mx < x + w && g_my >= y && g_my < y + 96) return i;
        }
    }
    return -1;
}
// letra de una tecla (codigo HID, distribucion inglesa); 0 = no es una letra
static char usb_char(int k, bool shift, bool caps) {
    if (k >= 4 && k <= 29) return (char)(((shift != caps) ? 'A' : 'a') + k - 4);
    if (k >= 30 && k <= 38) return shift && k == 30 ? '!' : (char)('1' + k - 30);
    if (k == 39 || k == 98) return '0';
    if (k >= 89 && k <= 97) return (char)('1' + k - 89);
    if (k == 44) return ' ';
    if (k == 45) return shift ? '_' : '-';
    if (k == 55 || k == 99) return '.';
    return 0;
}
static uint32_t usb_input(uint32_t p) {
    if (!g_usbOn) return p;
    static uint32_t prevBtn = 0;
    static uint16_t prevKeys[32];
    static int prevN = 0, held = 0, wheelAcc = 0;
    PlatUsb u;
    plat_usb_read(&u);
    if (u.dx || u.dy || u.mbuttons || u.wheel) g_mshow = 600;
    if (p) g_mshow = 0;
    g_mx = clampi(g_mx + u.dx * 3 / 2, 0, SCREEN_W - 1);
    g_my = clampi(g_my + u.dy * 3 / 2, 0, SCREEN_H - 1);
    uint32_t click = u.mbuttons & ~prevBtn;
    prevBtn = u.mbuttons;
    int hit = mouse_hit();
    if ((u.dx || u.dy) && hit >= 0) g_sel = hit;
    if ((click & 1) && hit >= 0) { g_sel = hit; p |= BTN_CROSS; }
    if (click & 2) p |= BTN_CIRCLE;
    wheelAcc += u.wheel;
    if (wheelAcc > 0) { p |= BTN_UP; wheelAcc = 0; }
    else if (wheelAcc < 0) { p |= BTN_DOWN; wheelAcc = 0; }
    bool shift = (u.mods & (2 | 32)) != 0, caps = (u.locks & 2) != 0, any = false;
    for (int i = 0; i < u.nkeys; i++) {
        int k = u.keys[i];
        bool old = false;
        for (int j = 0; j < prevN; j++) old = old || prevKeys[j] == k;
        // flechas y borrar se repiten si se dejan apretadas
        bool repeat = old && (k == 42 || (k >= 79 && k <= 82)) && held > 24 && held % 4 == 0;
        if (old) any = true;
        if (old && !repeat) continue;
        if (k == 82) p |= BTN_UP;
        else if (k == 81) p |= BTN_DOWN;
        else if (k == 80) p |= BTN_LEFT;
        else if (k == 79) p |= BTN_RIGHT;
        else if (g_scr == S_NAME) {
            size_t len = strlen(g_kbName);
            char c = usb_char(k, shift, caps);
            if (k == 40 || k == 88) kb_close(true);
            else if (k == 41) kb_close(false);
            else if (k == 42) { if (len) g_kbName[len - 1] = 0; }
            else if (c && len + 1 < sizeof(g_kbName)) { g_kbName[len] = c; g_kbName[len + 1] = 0; }
        } else if (k == 40 || k == 88) p |= BTN_CROSS;
        else if (k == 41 || k == 42) p |= BTN_CIRCLE;
    }
    held = any ? held + 1 : 0;
    prevN = u.nkeys;
    memcpy(prevKeys, u.keys, sizeof(prevKeys));
    return p;
}

static void render() {
    gfx_begin();
    if (g_bgStyle != g_style) build_bg();
    if (g_bg) memcpy(FB, g_bg, (size_t)SCREEN_W * SCREEN_H * 4);
    else fill_vgrad(0, 0, SCREEN_W, SCREEN_H, C_BG, C_BG2);
    if (g_scr == S_THEMES) draw_themes();
    else if (g_scr == S_NAME) draw_name();
    else if (g_scr == S_ABOUT) draw_about();
    else if (g_scr == S_CREATE) draw_create();
    else if (g_scr == S_WALLCAT) draw_wallcat();
    else if (g_scr == S_WALLRES) draw_wallres();
    else draw_menu();
    draw_busy();
    if (g_usbOn && g_mshow > 0) {  // puntero
        g_mshow--;
        for (int i = 0; i < 30; i++) {
            int w = i < 22 ? i * 2 / 3 + 1 : (30 - i);
            fill(g_mx - 2, g_my + i, w + 4, 1, RGB(20, 20, 24));
            if (i > 1 && i < 28) fill(g_mx, g_my + i, w, 1, RGB(255, 255, 255));
        }
    }
    plat_present();
}

// ---------- entrada (igual que McStore, sin sonidos) ----------
static uint32_t g_prev = 0;
static int g_hold[16];

static uint32_t poll_input() {
    uint32_t cur = plat_buttons();
    uint32_t pressed = cur & ~g_prev;
    const uint32_t repeatable = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_L1 | BTN_R1;
    const uint32_t slow = BTN_L2 | BTN_L3 | BTN_R3;  // solo cuentan si se mantienen ~0.15 s
    pressed &= ~slow;
    for (int i = 0; i < 16; i++) {
        uint32_t bit = 1u << i;
        if (!(cur & bit)) { g_hold[i] = 0; continue; }
        g_hold[i]++;
        if ((repeatable & bit) && g_hold[i] > 20 && (g_hold[i] - 20) % 4 == 0) pressed |= bit;
        if ((slow & bit) && g_hold[i] == 9) pressed |= bit;
    }
    g_prev = cur;
    return pressed;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void input_menu(uint32_t p) {
    if (p & BTN_DOWN) g_sel = clampi(g_sel + 1, 0, MENU_N - 1);
    if (p & BTN_UP) g_sel = clampi(g_sel - 1, 0, MENU_N - 1);
    if (p & BTN_L3) { check_app_update(); return; }
    if (!(p & BTN_CROSS)) return;
    switch (g_sel) {
        case 0:
        case 1:
            g_scr = S_CREATE;
            g_sel = g_sel == 1 ? 6 : 0;  // "Foto desde iPhone" cae en la fila del fondo
            cs_start();
            break;
        case 2:
            g_scr = S_WALLCAT;
            g_sel = g_wpCat;
            break;
        case 3:
        case 4:
            g_filter = g_sel == 4 ? 1 : 0;  // 0 = todos, 1 = solo animados
            g_scr = S_THEMES;
            g_sel = 0;
            g_top = 0;
            if (!g_themesLoaded) theme_list_load();
            else apply_filter();
            break;
        case 5:
            g_style = (g_style + 1) % NSTYLES;
            apply_style(g_style);
            config_save();
            set_status(C_OK, "Estilo: %s", STYLE_NAME[g_style]);
            break;
        case 6: check_app_update(); break;
        case 7:
            g_usbOn = !g_usbOn;
            if (g_usbOn) plat_usb_open(g_usbDiag, sizeof(g_usbDiag));
            break;
        case 8: g_scr = S_ABOUT; break;
    }
}

static void wall_search(int cat, int page) {
    char url[400];
    g_wpCat = cat;
    g_wpPage = page;
    wp_search_url(url, sizeof(url), cat, page);
    set_status(C_TEXT, "Buscando fondos de %s...", WP_CATS[cat].label);
    job_start(4, url, NULL, NULL);
}

static void input_create(uint32_t p) {
    if (p & BTN_DOWN) g_sel = clampi(g_sel + 1, 0, CR_ROWS - 1);
    if (p & BTN_UP) g_sel = clampi(g_sel - 1, 0, CR_ROWS - 1);
    int d = (p & BTN_RIGHT) ? 1 : (p & BTN_LEFT) ? -1 : 0;
    if (d) {
        switch (g_sel) {
            case 0: g_cr.mode = clampi(g_cr.mode + d, 0, 1); break;
            case 1: g_cr.darken = clampi(g_cr.darken + d, 0, 3); break;
            case 2: g_cr.blur = clampi(g_cr.blur + d, 0, 3); break;
            case 3: g_cr.accent = clampi(g_cr.accent + d, 0, 3); break;
            case 4: g_cr.menu = clampi(g_cr.menu + d, 0, 17); break;
            case 5: g_cr.icons = clampi(g_cr.icons + d, 0, 5); break;
        }
    }
    if (p & BTN_CIRCLE) { cs_stop(); g_scr = S_MENU; g_sel = 0; return; }
    if (p & BTN_SQUARE) { g_crCancel = 1; }
    if (p & BTN_TRIANGLE) {
        std::lock_guard<std::mutex> lk(g_crMx);
        g_crFile[0] = 0; g_crUrl[0] = 0; g_crName[0] = 0;
    }
    if (p & BTN_L3) { check_app_update(); return; }
    if (p & BTN_CROSS) {
        if (g_sel == 6) { g_scr = S_WALLCAT; g_sel = g_wpCat; }
        else if (g_sel == 7) kb_open();
        else if (g_sel == 8) cr_begin();
        else if (g_sel < 6) { int dd = 1; switch (g_sel) {  // X tambien cambia al siguiente valor (y vuelve al primero)
            case 0: g_cr.mode = (g_cr.mode + dd) % 2; break;
            case 1: g_cr.darken = (g_cr.darken + dd) % 4; break;
            case 2: g_cr.blur = (g_cr.blur + dd) % 4; break;
            case 3: g_cr.accent = (g_cr.accent + dd) % 4; break;
            case 4: g_cr.menu = (g_cr.menu + dd) % 18; break;
            case 5: g_cr.icons = (g_cr.icons + dd) % 6; break;
        } }
    }
}

static void input_wallcat(uint32_t p) {
    if (p & BTN_DOWN) g_sel = clampi(g_sel + 1, 0, WP_NCATS - 1);
    if (p & BTN_UP) g_sel = clampi(g_sel - 1, 0, WP_NCATS - 1);
    if ((p & BTN_RIGHT) && g_sel + 12 < WP_NCATS) g_sel += 12;
    if ((p & BTN_LEFT) && g_sel >= 12) g_sel -= 12;
    if (p & BTN_CIRCLE) { g_scr = S_MENU; g_sel = 2; return; }
    if (p & BTN_CROSS) wall_search(g_sel, 1);
}

static void input_wallres(uint32_t p) {
    int last = g_wpN ? g_wpN - 1 : 0;
    if (p & BTN_DOWN) g_sel = clampi(g_sel + 1, 0, last);
    if (p & BTN_UP) g_sel = clampi(g_sel - 1, 0, last);
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + 9) g_top = g_sel - 8;
    if (p & BTN_CIRCLE) { g_scr = S_WALLCAT; g_sel = g_wpCat; return; }
    if (p & BTN_R1) wall_search(g_wpCat, g_wpPage + 1);
    if ((p & BTN_L1) && g_wpPage > 1) wall_search(g_wpCat, g_wpPage - 1);
    if ((p & BTN_CROSS) && g_sel < g_wpN) {
        int pick = g_sel;
        wp_choose(pick);
        snprintf(g_chosenThumb, sizeof(g_chosenThumb), "%s", g_wp[pick].thumb);
        snprintf(g_chosenUrl, sizeof(g_chosenUrl), "%s", g_wp[pick].url);
        g_scr = S_CREATE;
        g_sel = 8;  // listo para CREAR TEMA
        cs_start();
        set_status(C_OK, "Fondo elegido: wallhaven %s. Ajusta las opciones y pulsa CREAR TEMA.", g_wp[pick].id);
    }
}

static void input_themes(uint32_t p) {
    int last = g_themeN ? g_themeN - 1 : 0;
    if (p & BTN_DOWN) g_sel = clampi(g_sel + 1, 0, last);
    if (p & BTN_UP) g_sel = clampi(g_sel - 1, 0, last);
    if (g_sel < g_top) g_top = g_sel;
    if (g_sel >= g_top + 9) g_top = g_sel - 8;
    if (p & BTN_CIRCLE) { g_scr = S_MENU; g_sel = 0; return; }
    if (p & BTN_TRIANGLE) theme_list_load();
    if (p & BTN_SQUARE) {
        g_cleaned = 0;
        pkg_cleanup();
        if (g_cleaned) set_status(C_OK, "Borrados %d PKG de /data/pkg.", g_cleaned);
        else set_status(C_DIM, "No hay PKG de temas para borrar.");
    }
    if (p & BTN_L3) check_app_update();
    if (p & BTN_CROSS) theme_download(g_sel);
}

int main(void) {
    apply_style(0);
    g_statusCol = C_DIM;
    ic_preload();
    if (!plat_init()) {
        for (;;) plat_sleep_ms(1000);  // sin video no hay nada que mostrar
    }
    mkdir_p(plat_data_dir());
    config_load();
    apply_style(g_style);
    g_statusCol = C_DIM;
    pkg_cleanup();
    // Aviso de version nueva al abrir, sin molestar (como McStore).
    g_silent = true;
    check_app_update();
    if (!g_active) g_silent = false;

    for (;;) {
        uint32_t p = usb_input(poll_input());
        job_poll();
        if (g_crReady.load() && !g_active) {  // el tema pedido ya esta en GitHub: bajarlo
            g_crReady = 0;
            g_themesLoaded = false;
            theme_download_item(g_crItem);
        }
        if (g_active && !g_silent) {
            if (p & BTN_CIRCLE) job_cancel();
        } else if (g_scr == S_THEMES) input_themes(p);
        else if (g_scr == S_CREATE) input_create(p);
        else if (g_scr == S_WALLCAT) input_wallcat(p);
        else if (g_scr == S_WALLRES) input_wallres(p);
        else if (g_scr == S_NAME) input_name(p);
        else if (g_scr == S_ABOUT) { if (p & BTN_CIRCLE) g_scr = S_MENU; }
        else input_menu(p);
        render();
    }
    return 0;
}
