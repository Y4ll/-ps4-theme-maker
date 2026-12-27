// Crear temas desde la propia app (base: upload.h de McStore).
//
// Flujo:
//  1) La PS4 abre una pagina web (puerto 8080). Desde el iPhone se sube una foto/GIF/video (o se pega la URL de una imagen).
//     Tambien se puede elegir un fondo en "Buscar fondos" (Wallhaven): solo se guarda su URL, la PS4 no decodifica imagenes.
//  2) Con las opciones de la pantalla (modo, oscurecer, desenfoque, colores) la app sube el archivo a
//     inputs/subidas/ del repo y escribe inputs/pedido.json con el token de GitHub guardado en la PS4.
//  3) Ese push dispara el workflow "Build PS4 theme" (Actions), que crea el .pkg y lo publica en temas/ + temas.json.
//  4) La app espera a que aparezca el tema en temas.json y lo baja a /data/pkg.
// Todo se hace dentro de la PS4 (imgtheme.h): sin GitHub ni token.
#pragma once
#include <atomic>
#include <mutex>
#include <thread>
#include <pthread.h>
#include <time.h>
#include "imgtheme.h"

#pragma weak getsockname
#pragma weak bind
#pragma weak listen
#pragma weak accept

#define CR_PORT_FIRST 8080
#define CR_MAX_VIDEO (1500L * 1024L * 1024L)  // videos: se guardan en disco y se leen ahi
#define CR_MAX_FILE (25L * 1024L * 1024L)   // GitHub (API de contenidos) + RAM de la PS4
#define CR_WAIT_MS (20L * 60L * 1000L)      // cuanto espera a que GitHub termine el tema

// iconos propios que se suben desde el iPhone (10 cuadros de contenido y 9 de la barra de arriba)
static const char *IC_CONTENT[10] = {"browser", "gallery", "library", "folder", "shareplay", "tvvideo", "livefromps", "usbmusic", "disc", "discoverlay"};
static const char *IC_FUNC[9] = {"notification", "friend", "message", "party", "trophy", "event", "community", "setting", "power"};

// "c_browser" / "f_trophy" / "f_trophy_glow" -> ruta dentro del tema; false si no es un nombre permitido
static bool ic_path(const char *key, char *out, size_t cap) {
    char k[60];
    for (int i = 0; i < 10; i++) { snprintf(k, sizeof(k), "c_%s", IC_CONTENT[i]); if (!strcmp(key, k)) { snprintf(out, cap, "texture/content_icon/%s.png", IC_CONTENT[i]); return true; } }
    for (int i = 0; i < 9; i++)
        for (int g = 0; g < 2; g++) {
            snprintf(k, sizeof(k), "f_%s%s", IC_FUNC[i], g ? "_glow" : "");
            if (!strcmp(key, k)) { snprintf(out, cap, "texture/function_icon/%s%s.png", IC_FUNC[i], g ? "_glow" : ""); return true; }
        }
    return false;
}
static std::vector<std::string> ic_keys() {
    std::vector<std::string> v;
    for (int i = 0; i < 10; i++) v.push_back(std::string("c_") + IC_CONTENT[i]);
    for (int i = 0; i < 9; i++) { v.push_back(std::string("f_") + IC_FUNC[i]); v.push_back(std::string("f_") + IC_FUNC[i] + "_glow"); }
    return v;
}
static void ic_file(const char *key, char *out, size_t cap) { snprintf(out, cap, "%s/icons/%s.png", plat_data_dir(), key); }
static int ic_count() {
    int n = 0;
    std::vector<std::string> v = ic_keys();
    for (size_t i = 0; i < v.size(); i++) {
        if (v[i].find("_glow") != std::string::npos) continue;
        char p[400];
        ic_file(v[i].c_str(), p, sizeof(p));
        FILE *f = fopen(p, "rb");
        if (f) { n++; fclose(f); }
    }
    return n;
}
static void ic_clear() {
    std::vector<std::string> v = ic_keys();
    for (size_t i = 0; i < v.size(); i++) { char p[400]; ic_file(v[i].c_str(), p, sizeof(p)); remove(p); }
}
static void ic_load(std::vector<std::pair<std::string, std::vector<uint8_t> > > &out) {
    std::vector<std::string> v = ic_keys();
    for (size_t i = 0; i < v.size(); i++) {
        char p[400], path[80];
        ic_file(v[i].c_str(), p, sizeof(p));
        FILE *f = fopen(p, "rb");
        if (!f) continue;
        std::vector<uint8_t> d;
        uint8_t b[8192];
        size_t r;
        while ((r = fread(b, 1, sizeof(b), f)) > 0 && d.size() < 2000000) d.insert(d.end(), b, b + r);
        fclose(f);
        if (ic_path(v[i].c_str(), path, sizeof(path)) && d.size() > 8) out.push_back({path, d});
    }
}

// ---------- opciones (se cambian con el mando) ----------
// juegos de iconos: 0 = los que se subieron desde el iPhone, 1 y 2 = incluidos en la app, 3 = los de la PS4
static const char *IC_PACK[6] = {"Mis iconos", "Negros", "Blancos", "Angel dorado", "Demonio", "Los de la PS4"};
static std::atomic<int> g_icGen(0);  // cambia al subir o borrar iconos
typedef std::vector<std::pair<std::string, std::vector<uint8_t> > > IcFiles;
static IcFiles g_icPacks[4];
static std::vector<uint8_t> ic_read(const char *p) {
    std::vector<uint8_t> d;
    FILE *f = fopen(p, "rb");
    if (!f) return d;
    uint8_t b[8192];
    size_t r;
    while ((r = fread(b, 1, sizeof(b), f)) > 0 && d.size() < 2000000) d.insert(d.end(), b, b + r);
    fclose(f);
    return d;
}
// se llama antes de salir del sandbox: despues /app0 puede no estar
static void ic_preload() {
    static const char *DIR[4] = {"negro", "blanco", "angel", "demonio"};
    const char *base = getenv("TS_ASSETS");
    if (!base) base = "/app0/Media";
    std::vector<std::string> v = ic_keys();
    for (int k = 0; k < 4; k++)
        for (size_t i = 0; i < v.size(); i++) {
            char p[400], path[80];
            snprintf(p, sizeof(p), "%s/%s_%s.png", base, DIR[k], v[i].c_str());
            std::vector<uint8_t> d = ic_read(p);
            if (d.size() > 8 && ic_path(v[i].c_str(), path, sizeof(path))) g_icPacks[k].push_back({path, d});
        }
}
static void ic_files(int pack, IcFiles &out) {
    if (pack == 0) ic_load(out);
    else if (pack >= 1 && pack <= 4) out = g_icPacks[pack - 1];
}

struct CrOpts { int mode, speed, darken, blur, accent, menu, icons; };
static CrOpts g_cr = {0, 1, 0, 0, 0, 0};
// color de la pantalla de Ajustes (themecolor 0..7 de Sony, mas "casi negro"). Los RGB son aproximados, para la vista previa.
static const char *CR_MENU[18] = {"Azul (normal)", "Rosa", "Rojo", "Azul marino", "Gris oscuro", "Dorado", "Celeste acero", "Morado", "Casi negro", "Verde", "Verde oscuro", "Turquesa", "Naranja", "Vino", "Cafe", "Fucsia", "Negro total", "Blanco total"};
static const unsigned char CR_MENU_RGB[18][3] = {{16, 40, 200}, {196, 60, 128}, {164, 24, 34}, {14, 26, 84}, {54, 56, 62}, {158, 120, 36}, {98, 128, 176}, {98, 42, 158}, {8, 8, 11}, {18, 140, 70}, {10, 70, 40}, {0, 140, 150}, {220, 100, 20}, {100, 16, 40}, {90, 55, 30}, {210, 20, 140}, {0, 0, 0}, {255, 255, 255}};
static const char *CR_MODE[2] = {"Normal", "Animado (960x544, ida y vuelta)"};
static const double CR_DUR_V[6] = {2, 3, 4, 6, 10, 0};  // segundos de video que se usan (0 = todo)
static const char *CR_SPEED[5] = {"60 fps", "Rapido", "Medio", "Lento", "Como el original"};
static const char *CR_SPEED_V[5] = {"0.0167", "0.05", "0.1", "0.2", "0.1"};
static const char *CR_DARKEN[4] = {"0%", "15%", "30%", "45%"};
static const int CR_DARKEN_V[4] = {0, 15, 30, 45};
static const char *CR_BLUR[4] = {"Ninguno", "Suave", "Medio", "Fuerte"};
static const int CR_BLUR_V[4] = {0, 3, 6, 10};
static const char *CR_ACCENT[4] = {"Azul", "Dorado", "Blanco", "Rojo"};
static const char *CR_ACCENT_V[4] = {"blue", "gold", "white", "red"};

// ---------- estado compartido (hilos del servidor y del envio) ----------
static std::mutex g_crMx;
static char g_crFile[120] = "";   // archivo recibido del iPhone (en <datos>/inputs)
static char g_crUrl[300] = "";    // URL de imagen (Buscar fondos o pegada en la pagina)
static char g_crName[48] = "";    // nombre del tema
static char g_crMsg[220] = "";    // ultimo mensaje de progreso
static std::atomic<int> g_crState(0);   // 0 nada, 1 enviando, 2 esperando a GitHub, 3 listo, 4 error
static std::atomic<int> g_crCancel(0);
static std::atomic<int> g_crReady(0);   // 1 = el tema ya esta en temas.json: el hilo principal lo baja
static Item g_crItem;
static char g_crTag[32] = "";

static std::atomic<int> g_csRun(0), g_csAlive(0), g_csPort(0), g_csCount(0);
static std::atomic<long> g_csCur(0), g_csTot(0);
static char g_csIp[24] = "";

static void cr_msg(int state, const char *fmt, const char *a = "") {
    std::lock_guard<std::mutex> lk(g_crMx);
    snprintf(g_crMsg, sizeof(g_crMsg), fmt, a);
    if (state >= 0) g_crState = state;
}

static void cr_get_msg(char *out, size_t cap) {
    std::lock_guard<std::mutex> lk(g_crMx);
    snprintf(out, cap, "%s", g_crMsg);
}

// Solo letras, numeros, espacio, "-" y "_" (nombre del tema). Si queda vacio devuelve false.
static bool cr_clean_name(const char *in, char *out, size_t cap) {
    size_t o = 0;
    for (; *in && o + 1 < cap; in++) {
        char c = *in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ' || c == '-' || c == '_') out[o++] = c;
    }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    return o > 0;
}

// Nombre de archivo seguro para guardar y para el repo: [A-Za-z0-9._-]
static void cr_clean_file(const char *in, char *out, size_t cap) {
    size_t o = 0;
    for (; *in && o + 1 < cap; in++) {
        char c = *in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_') out[o++] = c;
        else if (c == ' ') out[o++] = '_';
    }
    out[o] = 0;
    size_t lead = 0;
    while (out[lead] == '.') lead++;          // sin puntos al inicio (nada de "..")
    if (lead) memmove(out, out + lead, o - lead + 1);
    if (!out[0]) snprintf(out, cap, "foto");
}

static const char *cr_ext(const char *name) {
    const char *q = strchr(name, '?');
    size_t n = q ? (size_t)(q - name) : strlen(name);
    while (n && name[n - 1] != '.' && name[n - 1] != '/') n--;
    return (n && name[n - 1] == '.') ? name + n - 1 : "";
}

static bool cr_ext_is(const char *name, const char *const *list, int n) {
    const char *e = cr_ext(name);
    char low[12];
    size_t k = 0;
    for (; e[k] && e[k] != '?' && k < sizeof(low) - 1; k++) low[k] = (char)((e[k] >= 'A' && e[k] <= 'Z') ? e[k] + 32 : e[k]);
    low[k] = 0;
    for (int i = 0; i < n; i++) if (!strcmp(low, list[i])) return true;
    return false;
}
static bool cr_is_image_or_video(const char *name) {
    static const char *ok[] = {".jpg", ".jpeg", ".png", ".webp", ".gif", ".mp4", ".mov", ".webm", ".m4v"};
    return cr_ext_is(name, ok, 9);
}
static bool cr_is_video(const char *name) {
    static const char *ok[] = {".mp4", ".mov", ".m4v"};
    return cr_ext_is(name, ok, 3);
}
static bool cr_is_animated_src(const char *name) {
    static const char *ok[] = {".gif", ".mp4", ".mov", ".webm", ".m4v"};
    return cr_ext_is(name, ok, 5);
}

// ---------- token y repositorio (mismo sistema que el "modo creador" de McStore) ----------
static void cr_token_path(char *out, size_t cap) { snprintf(out, cap, "%s/github_token.txt", plat_data_dir()); }

static bool cr_token_read(char *tok, size_t cap) {
    char p[300];
    cr_token_path(p, sizeof(p));
    FILE *f = fopen(p, "r");
    if (!f) return false;
    char line[200] = "";
    if (!fgets(line, sizeof(line), f)) line[0] = 0;
    fclose(f);
    size_t o = 0;
    for (char *c = line; *c && o + 1 < cap; c++)
        if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-') tok[o++] = *c;
    tok[o] = 0;
    return o >= 20;
}

// OWNER/REPO sale de CATALOG_URL (https://raw.githubusercontent.com/OWNER/REPO/main/temas.json)
static bool cr_repo(char *out, size_t cap) {
    const char *p = strstr(CATALOG_URL, "githubusercontent.com/");
    if (!p) return false;
    p += 22;
    const char *s1 = strchr(p, '/');
    if (!s1) return false;
    const char *s2 = strchr(s1 + 1, '/');
    if (!s2) return false;
    snprintf(out, cap, "%.*s", (int)(s2 - p), p);
    return true;
}

static void cr_b64(char *dst, size_t *w, const unsigned char *in, size_t n) {
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = *w;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
        dst[o++] = T[(v >> 18) & 63];
        dst[o++] = T[(v >> 12) & 63];
        dst[o++] = i + 1 < n ? T[(v >> 6) & 63] : '=';
        dst[o++] = i + 2 < n ? T[v & 63] : '=';
    }
    *w = o;
}

// Sube (o reemplaza) un archivo del repo con la API de contenidos de GitHub. repoPath p. ej. "inputs/pedido.json".
static bool cr_gh_put(const char *repo, const char *tok, const char *repoPath, const unsigned char *data, size_t n,
                      const char *msg, char *err, size_t ecap) {
    char enc[400], url[600];
    urlenc(repoPath, enc, sizeof(enc), true);
    snprintf(url, sizeof(url), "https://api.github.com/repos/%s/contents/%s", repo, enc);
    // si ya existe, GitHub pide su "sha" para reemplazarlo
    char sha[64] = "";
    char *cur = NULL;
    long cl = 0;
    char e2[100];
    char urlRef[700];
    snprintf(urlRef, sizeof(urlRef), "%s?ref=main", url);
    if (fetch(urlRef, &cur, &cl, 200000, NULL, NULL, NULL, e2, sizeof(e2)) == 200 && cur) {
        const char *s = strstr(cur, "\"sha\"");
        if (s) {
            s = strchr(s + 5, '"');
            if (s) { s++; const char *e = strchr(s, '"'); if (e && e - s < 63) { memcpy(sha, s, (size_t)(e - s)); sha[e - s] = 0; } }
        }
    }
    free(cur);
    size_t cap = n / 3 * 4 + 700;
    char *body = (char *)malloc(cap);
    if (!body) { snprintf(err, ecap, "sin memoria"); return false; }
    size_t w = (size_t)snprintf(body, 300, "{\"message\":\"%s\",\"branch\":\"main\",", msg);
    if (sha[0]) w += (size_t)snprintf(body + w, 100, "\"sha\":\"%s\",", sha);
    w += (size_t)snprintf(body + w, 20, "\"content\":\"");
    cr_b64(body, &w, data, n);
    w += (size_t)snprintf(body + w, 8, "\"}");
    char resp[400];
    int st = plat_https_put(url, tok, body, (long)w, resp, sizeof(resp), err, ecap);
    free(body);
    if (st == 200 || st == 201) return true;
    if (st > 0) {
        const char *m = strstr(resp, "\"message\"");
        char t[120] = "";
        if (m && (m = strchr(m + 9, '"')) && (m = strchr(m + 1, '"'))) { m++; const char *e = strchr(m, '"'); snprintf(t, sizeof(t), "%.*s", e ? (int)(e - m) : 100, m); }
        if (st == 401 || st == 403) snprintf(err, ecap, "GitHub rechazo el token (%d): %s", st, t);
        else snprintf(err, ecap, "GitHub respondio %d: %s", st, t);
    }
    return false;
}

// ---------- hilo: crea el tema dentro de la PS4 (sin GitHub ni token) ----------
struct CrJob {
    char id[24], name[48], file[120], url[300];
    CrOpts o;
};
static CrJob g_crJob;

static void cr_worker() {
    CrJob J = g_crJob;
    char err[220] = "";
    Bytes data;
    std::vector<Bytes> frames;
    int fn = 0, fi = 0, durMs = 0;
    char videoPath[460] = "";
    if (J.file[0] && sscanf(J.file, "frame_%d_%d_%d.jpg", &fi, &fn, &durMs) == 3 && fn >= 1 && fn <= 256) {  // video convertido por el iPhone
        for (int i = 0; i < fn; i++) {
            char lp[400];
            snprintf(lp, sizeof(lp), "%s/inputs/frame_%02d_%d_%d.jpg", plat_data_dir(), i, fn, durMs);
            FILE *f = fopen(lp, "rb");
            if (!f) { char em[120]; snprintf(em, sizeof(em), "Faltan cuadros del video (%d de %d). Sube el video otra vez.", i, fn); cr_msg(4, "%s", em); return; }
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fseek(f, 0, SEEK_SET);
            Bytes b((size_t)(sz > 0 ? sz : 0));
            if (sz <= 0 || fread(b.data(), 1, b.size(), f) != b.size()) { fclose(f); cr_msg(4, "No pude leer un cuadro del video."); return; }
            fclose(f);
            frames.push_back(b);
        }
        data = frames[0];
    } else if (J.file[0] && cr_is_video(J.file)) {  // video: se lee directo del disco
        snprintf(videoPath, sizeof(videoPath), "%s/inputs/%s", plat_data_dir(), J.file);
    } else if (J.file[0]) {
        char lp[400];
        snprintf(lp, sizeof(lp), "%s/inputs/%s", plat_data_dir(), J.file);
        FILE *f = fopen(lp, "rb");
        if (!f) { cr_msg(4, "No encuentro el archivo recibido. Subelo otra vez desde el iPhone."); return; }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (sz <= 0 || sz > CR_MAX_FILE) { fclose(f); cr_msg(4, "El archivo pesa mas de 25 MB. Usa uno mas pequeno."); return; }
        data.resize((size_t)sz);
        size_t rd = fread(data.data(), 1, (size_t)sz, f);
        fclose(f);
        if (rd != (size_t)sz) { cr_msg(4, "No se pudo leer el archivo."); return; }
    } else {
        cr_msg(1, "Bajando la imagen...");
        char *buf = NULL;
        long len = 0;
        int st = fetch(J.url, &buf, &len, CR_MAX_FILE, NULL, NULL, NULL, err, sizeof(err));
        if (st != 200 || !buf || len <= 0) { free(buf); cr_msg(4, "No pude bajar la imagen: %s", err[0] ? err : "error de red"); return; }
        data.assign((unsigned char *)buf, (unsigned char *)buf + len);
        free(buf);
    }
    if (g_crCancel.load()) { cr_msg(0, "Cancelado."); return; }
    ithm::Opts op;
    op.animated = J.o.mode == 1;
    // 64 cuadros de 960x544 (4 atlas, unos 16 MB): 2.7 s del video hacia adelante y de regreso
    op.speed = 0.1;
    op.maxSec = 64 / 24.0;
    op.realSec = (durMs > 0 && fn > 0) ? durMs / 1000.0 : -1;  // siempre dura lo mismo que el video/GIF
    op.darken = CR_DARKEN_V[J.o.darken];
    op.blur = CR_BLUR_V[J.o.blur];
    op.accent = J.o.accent;
    op.menu = J.o.menu;
    if (videoPath[0]) {
        op.videoPath = videoPath;
        op.cancel = []() { return g_crCancel.load() != 0; };
    }
    char base[80];
    {
        size_t k = 0;
        for (const char *q = J.name; *q && k + 1 < sizeof(base); q++) base[k++] = (isalnum((unsigned char)*q) || *q == '-') ? *q : '_';
        base[k] = 0;
        if (!k) snprintf(base, sizeof(base), "%s", J.id);
    }
    mkdir_p(PKG_DIR);
    char out[300];
    snprintf(out, sizeof(out), "%s/Tema-%s.pkg", PKG_DIR, base);
    std::string e2;
    ic_files(J.o.icons, op.extra);
    bool ok = ithm::make_theme(data, J.name, op, out, [](const char *m) { cr_msg(1, "%s", m); }, e2, NULL, frames.empty() ? NULL : &frames);
    if (videoPath[0] && ok) remove(videoPath);  // el video pesa mucho: se borra al terminar bien
    if (!ok) { cr_msg(4, "%s", e2.c_str()); return; }
    cr_msg(3, "Listo: Tema-%s.pkg en /data/pkg. Instalalo con Package Installer y aplicalo en Ajustes > Temas > Personalizado.", base);
}

static void cr_begin() {
    if (g_crState.load() == 1) return;
    CrJob &J = g_crJob;
    memset(&J, 0, sizeof(J));
    {
        std::lock_guard<std::mutex> lk(g_crMx);
        snprintf(J.file, sizeof(J.file), "%s", g_crFile);
        snprintf(J.url, sizeof(J.url), "%s", g_crUrl);
        snprintf(J.name, sizeof(J.name), "%s", g_crName);
    }
    if (!J.file[0] && !J.url[0]) { cr_msg(4, "Elige un fondo: sube una foto desde el iPhone o usa Buscar fondos."); return; }
    snprintf(J.id, sizeof(J.id), "t%ld", (long)time(NULL));
    if (!J.name[0]) snprintf(J.name, sizeof(J.name), "Tema %s", J.id + (strlen(J.id) > 5 ? strlen(J.id) - 5 : 0));
    J.o = g_cr;
    g_crCancel = 0;
    g_crReady = 0;
    cr_msg(1, "Preparando...");
    try {
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 16 * 1024 * 1024);  // el decodificador de video necesita pila grande
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_t th;
        if (pthread_create(&th, &at, [](void *) -> void * {
                try { cr_worker(); } catch (const std::exception &e) { cr_msg(4, "Error interno: %s", e.what()); } catch (...) { cr_msg(4, "Error interno al crear el tema."); }
                return NULL;
            }, NULL) != 0) cr_msg(4, "No se pudo iniciar la creacion.");
        pthread_attr_destroy(&at);
    } catch (...) { cr_msg(4, "No se pudo iniciar la creacion."); }
}

// ---------- servidor web para el iPhone ----------
static void cs_find_ip() {
    snprintf(g_csIp, sizeof(g_csIp), "?");
    if (!getsockname) return;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(53);
    unsigned char *b = (unsigned char *)&a.sin_addr;
    b[0] = 8; b[1] = 8; b[2] = 8; b[3] = 8;
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) == 0) {
        struct sockaddr_in me;
        socklen_t l = sizeof(me);
        memset(&me, 0, sizeof(me));
        if (getsockname(fd, (struct sockaddr *)&me, &l) == 0) {
            unsigned char *m = (unsigned char *)&me.sin_addr;
            if (m[0] | m[1] | m[2] | m[3]) snprintf(g_csIp, sizeof(g_csIp), "%d.%d.%d.%d", m[0], m[1], m[2], m[3]);
        }
    }
    close(fd);
}

static const char CS_PAGE[] =
    "<!doctype html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'><title>Theme Studio</title><style>\n"
    "body{font-family:-apple-system,Helvetica,Arial,sans-serif;background:#07070a;color:#f5f5f5;margin:0;padding:22px;max-width:640px;margin:auto}\n"
    "h1{color:#d4af37;margin:.2em 0}p{color:#9a9ca8}\n"
    "label.b,button{display:block;width:100%;box-sizing:border-box;padding:16px;margin:12px 0;border:0;border-radius:12px;font-size:18px;text-align:center;background:#d4af37;color:#141006;font-weight:700}\n"
    "button.s{background:#1e9bff;color:#fff}button[disabled]{opacity:.4}input[type=file]{display:none}\n"
    "select{width:100%;padding:14px;border-radius:10px;background:#14151c;color:#eee;font-size:16px}input[type=text],input[type=password]{width:100%;box-sizing:border-box;padding:14px;margin:6px 0;border-radius:10px;border:1px solid #3a3f4b;background:#14151c;color:#eee;font-size:16px}\n"
    ".f{background:#14151c;border-radius:10px;padding:10px 12px;margin:8px 0;word-break:break-all}\n"
    ".bar{height:8px;background:#2a2d38;border-radius:4px;margin-top:6px}.bar i{display:block;height:8px;background:#d4af37;border-radius:4px;width:0}\n"
    ".ok{color:#5ad28c}.er{color:#ff6b6b}summary{color:#d4af37;font-weight:700;margin:14px 0}\n"
    "</style></head><body>\n"
    "<h1>Theme Studio</h1><p>Elige la foto, el GIF o el video (MP4/MOV, cualquier duracion) y sube el archivo a la PS4: ella lo lee y crea el tema. Las opciones (modo, oscurecer, desenfoque, colores) se cambian en la pantalla de la PS4.</p>\n"
    "<input id=nm type=text maxlength=40 placeholder='Nombre del tema' autocapitalize=words>\n"
    "<label class=b for=f>1. Elegir foto, GIF o video</label><input id=f type=file accept='image/*,video/*'>\n"
    "<div id=l></div><button id=go disabled>2. Subir a la PS4</button>\n"
    "<button class=s id=gv type=button>Si un video falla: convertirlo en el iPhone (usa 10 s)</button>\n"
    "<details><summary>O pega la direccion (URL https) de una imagen</summary>\n"
    "<input id=u type=text placeholder='https://...' autocapitalize=off autocorrect=off><button class=s id=gu type=button>Usar esta direccion</button></details>\n"
    "<details id=ic><summary>3. Mis iconos (opcional)</summary>\n"
    "<p>Pon tus propias fotos en los iconos del menu. Se guardan en la PS4 y van en los temas que crees despues.</p>\n"
    "<select id=sh><option value=r>Esquinas redondas</option><option value=c>Circulo</option><option value=q>Cuadrado</option></select>\n"
    "<label class=b for=all>Una foto para todos</label><input id=all type=file accept='image/*'>\n"
    "<label class=b for=hj>Hoja con todos (4 columnas)</label><input id=hj type=file accept='image/*'>\n"
    "<p>La hoja lleva 18 iconos en 4 columnas y 5 filas, en el mismo orden de la lista de abajo (sin Disco capa).</p>\n"
    "<p>O elige uno por uno (toca el nombre):</p><div id=il></div>\n"
    "<button class=s id=bo type=button>Borrar mis iconos</button></details>\n"
    "<p id=t></p><p id=st class=ok></p>\n"
    "<script>\n"
    "var f=document.getElementById('f'),l=document.getElementById('l'),go=document.getElementById('go'),t=document.getElementById('t'),nm=document.getElementById('nm'),st=document.getElementById('st');\n"
    "function q(){return encodeURIComponent(nm.value.trim())}\n"
    "f.onchange=function(){l.innerHTML='';if(f.files.length){var d=document.createElement('div');d.className='f';\n"
    "d.innerHTML=f.files[0].name+' ('+Math.round(f.files[0].size/1024)+' KB)<div class=bar><i></i></div>';l.appendChild(d)}go.disabled=!f.files.length};\n"
    "function vid(file,done){var v=document.createElement('video');v.muted=true;v.playsInline=true;v.preload='auto';v.src=URL.createObjectURL(file);\n"
    "v.onerror=function(){done(null,'Este video no se puede leer en el iPhone')};\n"
    "v.onloadedmetadata=function(){var d=v.duration;if(!isFinite(d)||d<=0){done(null,'No pude leer la duracion del video');return}\n"
    "var span=Math.min(d,10),n=Math.max(2,Math.min(256,Math.round(span*30))),W=960,H=540,cv=document.createElement('canvas');cv.width=W;cv.height=H;var cx=cv.getContext('2d'),i=0,nm0=q();\n"
    "function up(b,k){var x=new XMLHttpRequest();x.open('PUT','/up?name=frame_'+(k<10?'0':'')+k+'_'+n+'_'+Math.round(span*1000)+'.jpg&tema='+nm0);x.onload=function(){if(x.status==200){i++;nxt()}else done(null,x.responseText)};x.onerror=function(){done(null,'Error de red')};x.send(b)}\n"
    "function nxt(){if(i>=n){done(true);return}t.textContent='Procesando el video en el iPhone: '+i+'/'+n;v.currentTime=Math.min(d-0.05,i*span/n)}\n"
    "v.onseeked=function(){var sw=v.videoWidth,sh=v.videoHeight,a=W/H,cw=sw,ch=sh;if(sw/sh>a)cw=sh*a;else ch=sw/a;cx.drawImage(v,(sw-cw)/2,(sh-ch)/2,cw,ch,0,0,W,H);cv.toBlob(function(b){up(b,i)},'image/jpeg',0.85)};\n"
    "nxt()}}\n"
    "function conv(file,done){var im=new Image();im.onload=function(){var m=Math.min(1,2560/Math.max(im.naturalWidth,im.naturalHeight)),c=document.createElement('canvas');c.width=Math.round(im.naturalWidth*m);c.height=Math.round(im.naturalHeight*m);c.getContext('2d').drawImage(im,0,0,c.width,c.height);c.toBlob(function(b){done(b)},'image/jpeg',0.9)};im.onerror=function(){done(null)};im.src=URL.createObjectURL(file)}\n"
    "function sendf(blob,name){var d=l.children[0],bar=d.querySelector('i'),x=new XMLHttpRequest();x.open('PUT','/up?name='+encodeURIComponent(name)+'&tema='+q());\n"
    "x.upload.onprogress=function(e){if(e.lengthComputable)bar.style.width=(100*e.loaded/e.total)+'%'};\n"
    "x.onload=function(){if(x.status==200){bar.style.width='100%';t.innerHTML='<b class=ok>Listo. Ahora en la PS4 elige las opciones y pulsa CREAR TEMA.</b>'}else{t.innerHTML='<span class=er>'+x.responseText+'</span>'}go.disabled=false};\n"
    "x.onerror=function(){t.innerHTML='<span class=er>Error de red</span>';go.disabled=false};x.send(blob)}\n"
    "go.onclick=function(){go.disabled=true;t.textContent='';var ty=f.files[0].type,nmf=f.files[0].name;if(ty.indexOf('image')==0&&!/^image\\/(jpeg|png|gif)$/.test(ty)){t.textContent='Convirtiendo la foto a JPG...';conv(f.files[0],function(b){if(!b){go.disabled=false;t.innerHTML='<span class=er>No pude leer esa foto</span>';return}sendf(b,nmf.replace(/\\.[^.]*$/,'')+'.jpg')});return}if(f.files[0].type.indexOf('video')==0&&!/\\.(mp4|mov|m4v)$/i.test(nmf)){vid(f.files[0],function(ok,e){go.disabled=false;t.innerHTML=ok?'<b class=ok>Listo. Ahora en la PS4 elige las opciones y pulsa CREAR TEMA.</b>':'<span class=er>'+e+'</span>'});return}\n"
    "var d=l.children[0],bar=d.querySelector('i'),x=new XMLHttpRequest();\n"
    "x.open('PUT','/up?name='+encodeURIComponent(f.files[0].name)+'&tema='+q());\n"
    "x.upload.onprogress=function(e){if(e.lengthComputable)bar.style.width=(100*e.loaded/e.total)+'%'};\n"
    "x.onload=function(){if(x.status==200){bar.style.width='100%';t.innerHTML='<b class=ok>Listo. Ahora en la PS4 elige las opciones y pulsa CREAR TEMA.</b>'}else{t.innerHTML='<span class=er>'+x.responseText+'</span>'}go.disabled=false};\n"
    "x.onerror=function(){t.innerHTML='<span class=er>Error de red</span>';go.disabled=false};x.send(f.files[0])};\n"
    "document.getElementById('gv').onclick=function(){if(!f.files.length||f.files[0].type.indexOf('video')!=0){t.innerHTML='<span class=er>Primero elige un video</span>';return}go.disabled=true;vid(f.files[0],function(ok,e){go.disabled=false;t.innerHTML=ok?'<b class=ok>Listo. Ahora en la PS4 elige las opciones y pulsa CREAR TEMA.</b>':'<span class=er>'+e+'</span>'})};\n"
    "document.getElementById('gu').onclick=function(){var v=document.getElementById('u').value.trim();var x=new XMLHttpRequest();x.open('PUT','/url?tema='+q());\n"
    "x.onload=function(){t.innerHTML=x.status==200?'<b class=ok>Direccion guardada. En la PS4 pulsa CREAR TEMA.</b>':'<span class=er>'+x.responseText+'</span>'};x.send(v)};\n"
    "var IC=[['c_browser','Navegador'],['c_gallery','Galeria'],['c_library','Biblioteca'],['c_folder','Carpeta'],['c_shareplay','Share Play'],['c_tvvideo','TV y video'],['c_livefromps','Live'],['c_usbmusic','Musica USB'],['c_disc','Disco'],['c_discoverlay','Disco (capa)'],['f_notification','Notificaciones'],['f_friend','Amigos'],['f_message','Mensajes'],['f_party','Fiesta'],['f_trophy','Trofeos'],['f_event','Eventos'],['f_community','Comunidad'],['f_setting','Ajustes'],['f_power','Encendido']];\n"
    "function draw(im,size,pad,label,glow){var c=document.createElement('canvas');c.width=c.height=size;var x=c.getContext('2d'),w=size-2*pad,s=document.getElementById('sh').value;\n"
    "function path(){x.beginPath();if(s=='c')x.arc(size/2,size/2,w/2,0,7);else{var r=s=='r'?w*0.18:0;x.moveTo(pad+r,pad);x.arcTo(pad+w,pad,pad+w,pad+w,r);x.arcTo(pad+w,pad+w,pad,pad+w,r);x.arcTo(pad,pad+w,pad,pad,r);x.arcTo(pad,pad,pad+w,pad,r)}x.closePath()}\n"
    "if(glow){x.shadowColor='#fff';x.shadowBlur=pad*1.5;path();x.fillStyle='#fff';x.fill();x.shadowBlur=0}\n"
    "x.save();path();x.clip();var W=im.naturalWidth||im.width,H=im.naturalHeight||im.height,m=Math.min(W,H);x.drawImage(im,(W-m)/2,(H-m)/2,m,m,pad,pad,w,w);\n"
    "if(label){x.fillStyle='rgba(0,0,0,0.6)';x.fillRect(pad,size*0.72,w,size*0.2);x.fillStyle='#fff';x.font='bold '+Math.round(size*0.09)+'px sans-serif';x.textAlign='center';x.fillText(label,size/2,size*0.85)}x.restore();return c}\n"
    "function put(k,c,done){c.toBlob(function(b){var x=new XMLHttpRequest();x.open('PUT','/icono?n='+k);x.onload=function(){done(x.status==200)};x.onerror=function(){done(false)};x.send(b)},'image/png')}\n"
    "function send1(k,im,label,done){if(k.charAt(0)=='c'){put(k,draw(im,512,0,label,false),done);return}put(k,draw(im,128,8,'',false),function(ok){if(!ok){done(false);return}put(k+'_glow',draw(im,152,20,'',true),done)})}\n"
    "function load(file,cb){var im=new Image();im.onload=function(){cb(im)};im.onerror=function(){t.innerHTML='<span class=er>No pude leer esa foto</span>'};im.src=URL.createObjectURL(file)}\n"
    "IC.forEach(function(e){var d=document.createElement('label');d.className='f';d.style.display='block';d.textContent=e[1];var i=document.createElement('input');i.type='file';i.accept='image/*';i.style.display='none';d.appendChild(i);document.getElementById('il').appendChild(d);\n"
    "i.onchange=function(){if(!i.files.length)return;load(i.files[0],function(im){send1(e[0],im,'',function(ok){t.innerHTML=ok?'<b class=ok>Icono guardado: '+e[1]+'</b>':'<span class=er>No se pudo guardar</span>';if(ok){var p=d.querySelector('canvas')||d.appendChild(document.createElement('canvas'));p.width=p.height=64;p.style.cssText='float:right;width:32px';p.getContext('2d').drawImage(draw(im,128,0,'',false),0,0,64,64)}})})}});\n"
    "document.getElementById('all').onchange=function(){var f2=this.files[0];if(!f2)return;load(f2,function(im){var n=0;function nxt(){if(n>=IC.length){t.innerHTML='<b class=ok>Listos los '+n+' iconos. Ahora crea el tema en la PS4.</b>';return}t.textContent='Guardando iconos '+(n+1)+'/'+IC.length;send1(IC[n][0],im,IC[n][1],function(ok){if(!ok){t.innerHTML='<span class=er>No se pudo guardar</span>';return}n++;nxt()})}nxt()})};\n"
    "function cv(a,b){var c=document.createElement('canvas');c.width=a;c.height=b;return c}\n"
    "function rows(im){var W=im.naturalWidth,H=im.naturalHeight,c=cv(W,H),x=c.getContext('2d');x.drawImage(im,0,0);var d=x.getImageData(0,0,W,H).data,pr=[],y,i,n;\n"
    "for(y=0;y<H;y++){n=0;for(i=0;i<W;i+=2){var q=(y*W+i)*4;if(d[q]*0.3+d[q+1]*0.59+d[q+2]*0.11>110)n++}pr.push(n)}\n"
    "var best=1e12,bo=0,bp=H/5;for(var p=H/5*0.85;p<=H/5*1.02;p+=0.5)for(var o=-Math.round(p*0.15);o<=p*0.15;o+=2){var s=0;for(var k=1;k<5;k++){var u=Math.round(o+p*k);s+=(pr[u-2]||0)+(pr[u]||0)+(pr[u+2]||0)}if(s<best){best=s;bo=o;bp=p}}\n"
    "return {o:bo,p:bp,dark:d[0]+d[1]+d[2]<120}}\n"
    "function cell(im,r,i){var w=im.naturalWidth/4,y0=i<4?0:r.o+r.p*Math.floor(i/4),y1=Math.min(im.naturalHeight,r.o+r.p*(Math.floor(i/4)+1)),h=y1-y0,m=Math.round(Math.max(w,h)),c=cv(m,m),x=c.getContext('2d');\n"
    "if(r.dark){x.fillStyle='#000';x.fillRect(0,0,m,m)}x.drawImage(im,(i%4)*w,y0,w,h,(m-w)/2,(m-h)/2,w,h);return c}\n"
    "function top1(src){var c=cv(128,128),x=c.getContext('2d');x.drawImage(src,4,4,120,120);var g=x.getImageData(0,0,128,128),d=g.data;\n"
    "for(var q=0;q<d.length;q+=4){var a=(d[q]*0.3+d[q+1]*0.59+d[q+2]*0.11-18)*2.2;d[q+3]=Math.min(d[q+3],a<0?0:a>255?255:a)}x.putImageData(g,0,0);return c}\n"
    "function halo(ic){var c=cv(152,152),x=c.getContext('2d');x.shadowColor='#fff';x.shadowBlur=10;x.drawImage(ic,12,12);x.shadowBlur=0;x.drawImage(ic,12,12);return c}\n"
    "function sendSheet(im){var r=rows(im),L=IC.filter(function(e){return e[0]!='c_discoverlay'}),n=0;\n"
    "function fail(){t.innerHTML='<span class=er>No se pudo guardar</span>'}\n"
    "function nxt(){if(n>=L.length){t.innerHTML='<b class=ok>Listos los '+n+' iconos de la hoja. Ahora crea el tema en la PS4.</b>';return}t.textContent='Guardando iconos '+(n+1)+'/'+L.length;\n"
    "var k=L[n][0],c=cell(im,r,n);function ok(v){if(!v){fail();return}n++;nxt()}\n"
    "if(k.charAt(0)=='c'||!r.dark){send1(k,c,'',ok);return}var ic=top1(c);put(k,ic,function(v){if(!v){fail();return}put(k+'_glow',halo(ic),ok)})}nxt()}\n"
    "document.getElementById('hj').onchange=function(){if(this.files[0])load(this.files[0],sendSheet);this.value=''};\n"
    "document.getElementById('bo').onclick=function(){var x=new XMLHttpRequest();x.open('PUT','/iconos-borrar');x.onload=function(){t.innerHTML='<b class=ok>Iconos borrados.</b>'};x.send('')};\n"
    "setInterval(function(){fetch('/estado').then(function(r){return r.text()}).then(function(x){st.textContent=x;if(x.indexOf('HEVC')>=0&&!window.ah&&f.files.length&&f.files[0].type.indexOf('video')==0){window.ah=1;t.textContent='Video HEVC: convirtiendolo aqui en el iPhone...';go.disabled=true;vid(f.files[0],function(ok,e){go.disabled=false;t.innerHTML=ok?'<b class=ok>Listo. Ahora en la PS4 pulsa CREAR TEMA otra vez.</b>':'<span class=er>'+e+'</span>'})}}).catch(function(){})},3000);\n"
    "</script></body></html>\n";

static void cs_reply(int fd, int code, const char *type, const char *body, size_t blen) {
    char h[200];
    int n = snprintf(h, sizeof(h), "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %d\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n", code,
                     code == 200 ? "OK" : "ERR", type, (int)blen);
    send_all(fd, h, (size_t)n);
    if (blen) send_all(fd, body, blen);
}

static int cs_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// Valor de un parametro de la peticion ("name" en /up?name=x&tema=y), decodificado.
static bool cs_param(const char *req, const char *key, char *out, size_t cap) {
    const char *u = strchr(req, ' ');   // salta el metodo ("PUT ")
    if (!u) return false;
    u++;
    const char *sp = strchr(u, ' ');    // fin de la direccion
    const char *q = strchr(u, '?');
    if (!q || (sp && q > sp)) return false;
    char pat[24];
    snprintf(pat, sizeof(pat), "%s=", key);
    for (const char *p = q + 1; p && (!sp || p < sp); ) {
        if (!strncmp(p, pat, strlen(pat))) {
            p += strlen(pat);
            size_t o = 0;
            for (; *p && *p != ' ' && *p != '&' && o + 1 < cap; p++) {
                if (*p == '%' && cs_hex(p[1]) >= 0 && cs_hex(p[2]) >= 0) { out[o++] = (char)(cs_hex(p[1]) * 16 + cs_hex(p[2])); p += 2; }
                else out[o++] = *p == '+' ? ' ' : *p;
            }
            out[o] = 0;
            return true;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    return false;
}

static void cs_set_name_from_req(const char *req) {
    char raw[120], nm[48];
    if (cs_param(req, "tema", raw, sizeof(raw)) && cr_clean_name(raw, nm, sizeof(nm))) {
        std::lock_guard<std::mutex> lk(g_crMx);
        snprintf(g_crName, sizeof(g_crName), "%s", nm);
    }
}

static void cs_client(int fd) {
    struct timeval tv;
    tv.tv_sec = 20;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    char *buf = (char *)malloc(65536 + 1);
    if (!buf) { close(fd); return; }
    int have = 0, hdrEnd = -1;
    while (have < 8192 && hdrEnd < 0) {
        ssize_t r = recv(fd, buf + have, (size_t)(8192 - have), 0);
        if (r <= 0) break;
        have += (int)r;
        buf[have] = 0;
        const char *e = strstr(buf, "\r\n\r\n");
        if (e) hdrEnd = (int)(e - buf) + 4;
    }
    if (hdrEnd < 0) { free(buf); close(fd); return; }
    buf[hdrEnd - 2] = 0;  // cabeceras como texto
    long clen = -1;
    header_has(buf, "Content-Length:", &clen);
    if (!strncmp(buf, "GET ", 4)) {
        if (!strncmp(buf + 4, "/ ", 2) || !strncmp(buf + 4, "/index", 6)) cs_reply(fd, 200, "text/html; charset=utf-8", CS_PAGE, sizeof(CS_PAGE) - 1);
        else if (!strncmp(buf + 4, "/info", 5)) { char t[200]; cs_reply(fd, 200, "text/plain", cr_token_read(t, sizeof(t)) ? "1" : "0", 1); }
        else if (!strncmp(buf + 4, "/estado", 7)) { char m[240]; cr_get_msg(m, sizeof(m)); cs_reply(fd, 200, "text/plain; charset=utf-8", m, strlen(m)); }
        else cs_reply(fd, 404, "text/plain", "no", 2);
    } else if (!strncmp(buf, "PUT /token", 10)) {
        char tk[220] = "";
        if (clen > 0 && clen < 200) {
            int got = have - hdrEnd > clen ? (int)clen : have - hdrEnd;
            if (got > 0) memcpy(tk, buf + hdrEnd, (size_t)got);
            while (got < clen) {
                ssize_t r = recv(fd, tk + got, (size_t)(clen - got), 0);
                if (r <= 0) break;
                got += (int)r;
            }
            tk[got < 210 ? got : 210] = 0;
        }
        char p[300];
        cr_token_path(p, sizeof(p));
        char clean[220];
        size_t keep = 0;
        for (char *c = tk; *c; c++)
            if ((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-') clean[keep++] = *c;
        clean[keep] = 0;
        FILE *f = keep >= 20 ? fopen(p, "w") : NULL;
        if (f) { fprintf(f, "%s\n", clean); fclose(f); cs_reply(fd, 200, "text/plain", "ok", 2); cr_msg(-1, "%s", "Token guardado en la PS4."); }
        else cs_reply(fd, 400, "text/plain", "token no valido", 15);
    } else if (!strncmp(buf, "PUT /url", 8)) {
        char u[320] = "";
        if (clen > 0 && clen < 300) {
            int got = have - hdrEnd > clen ? (int)clen : have - hdrEnd;
            if (got > 0) memcpy(u, buf + hdrEnd, (size_t)got);
            while (got < clen) {
                ssize_t r = recv(fd, u + got, (size_t)(clen - got), 0);
                if (r <= 0) break;
                got += (int)r;
            }
            u[got < 310 ? got : 310] = 0;
        }
        if (strncmp(u, "https://", 8) || strchr(u, '"') || strchr(u, '\\') || strlen(u) < 12) {
            cs_reply(fd, 400, "text/plain", "La direccion debe empezar por https://", 38);
        } else {
            cs_set_name_from_req(buf);
            { std::lock_guard<std::mutex> lk(g_crMx); snprintf(g_crUrl, sizeof(g_crUrl), "%s", u); g_crFile[0] = 0; }
            cs_reply(fd, 200, "text/plain", "ok", 2);
            cr_msg(-1, "%s", "Direccion de imagen recibida.");
            g_csCount++;
        }
    } else if (!strncmp(buf, "PUT /iconos-borrar", 18)) {
        ic_clear();
        g_icGen++;
        cs_reply(fd, 200, "text/plain", "ok", 2);
        cr_msg(-1, "%s", "Iconos propios borrados.");
    } else if (!strncmp(buf, "PUT /icono?n=", 13)) {
        char key[60], path[80];
        if (!cs_param(buf, "n", key, sizeof(key))) key[0] = 0;
        if (!ic_path(key, path, sizeof(path)) || clen < 8 || clen > 1500000) {
            cs_reply(fd, 400, "text/plain", "icono no valido", 15);
        } else {
            std::vector<uint8_t> d((size_t)clen);
            long got = have - hdrEnd > clen ? clen : have - hdrEnd;
            if (got > 0) memcpy(&d[0], buf + hdrEnd, (size_t)got);
            while (got < clen) {
                ssize_t r = recv(fd, &d[(size_t)got], (size_t)(clen - got), 0);
                if (r <= 0) break;
                got += r;
            }
            char dir[300], fin[400];
            snprintf(dir, sizeof(dir), "%s/icons", plat_data_dir());
            mkdir_p(dir);
            ic_file(key, fin, sizeof(fin));
            FILE *fp = got == clen && !memcmp(&d[0], "\x89PNG", 4) ? fopen(fin, "wb") : NULL;
            bool ok = fp && fwrite(&d[0], 1, d.size(), fp) == d.size();
            if (fp) fclose(fp);
            if (ok) { g_icGen++; cs_reply(fd, 200, "text/plain", "ok", 2); cr_msg(-1, "%s", "Icono propio recibido."); }
            else { remove(fin); cs_reply(fd, 500, "text/plain", "no se pudo guardar", 18); }
        }
    } else if (!strncmp(buf, "PUT /up?name=", 13)) {
        char raw[300], name[120];
        if (!cs_param(buf, "name", raw, sizeof(raw))) raw[0] = 0;
        cr_clean_file(raw, name, sizeof(name));
        if (!cr_is_image_or_video(name)) {
            cs_reply(fd, 400, "text/plain", "Usa jpg, png, webp, gif o mp4/mov", 33);
            cr_msg(-1, "Rechazado (tipo no permitido): %.100s", name);
        } else if (clen <= 0 || clen > (cr_is_video(name) ? CR_MAX_VIDEO : CR_MAX_FILE)) {
            cs_reply(fd, 400, "text/plain", "Archivo demasiado grande (fotos 25 MB, videos 1.5 GB)", 52);
            cr_msg(-1, "%s", "Rechazado: el archivo es demasiado grande.");
        } else {
            char dir[300], part[460], fin[460];
            snprintf(dir, sizeof(dir), "%s/inputs", plat_data_dir());
            mkdir_p(dir);
            snprintf(part, sizeof(part), "%s/%s.part", dir, name);
            snprintf(fin, sizeof(fin), "%s/%s", dir, name);
            FILE *fp = fopen(part, "wb");
            bool ok = fp != NULL;
            long got = 0;
            g_csCur = 0;
            g_csTot = clen;
            if (ok && have > hdrEnd) {
                long first = have - hdrEnd;
                if (first > clen) first = clen;
                ok = fwrite(buf + hdrEnd, 1, (size_t)first, fp) == (size_t)first;
                got = first;
            }
            while (ok && got < clen) {
                long want = clen - got < 65536 ? clen - got : 65536;
                ssize_t r = recv(fd, buf, (size_t)want, 0);
                if (r <= 0) { ok = false; break; }
                if (fwrite(buf, 1, (size_t)r, fp) != (size_t)r) { ok = false; break; }
                got += r;
                g_csCur = got;
            }
            if (fp) fclose(fp);
            if (ok) { remove(fin); ok = rename(part, fin) == 0; }
            if (ok) {
                cs_set_name_from_req(buf);
                { std::lock_guard<std::mutex> lk(g_crMx); snprintf(g_crFile, sizeof(g_crFile), "%s", name); g_crUrl[0] = 0; }
                cs_reply(fd, 200, "text/plain", "ok", 2);
                cr_msg(-1, "Recibido: %.100s", name);
                g_csCount++;
            } else {
                remove(part);
                cs_reply(fd, 500, "text/plain", "No se pudo guardar el archivo", 29);
                cr_msg(-1, "Fallo al recibir: %.100s", name);
            }
        }
    } else {
        cs_reply(fd, 404, "text/plain", "no", 2);
    }
    free(buf);
    close(fd);
}

static void cs_server() {
    g_csAlive = 1;
    int lfd = socket(AF_INET, SOCK_STREAM, 0);
    int port = 0;
    if (lfd >= 0 && bind && listen && accept) {
        int one = 1;
        setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        for (int p = CR_PORT_FIRST; p < CR_PORT_FIRST + 10 && !port; p++) {
            struct sockaddr_in a;
            memset(&a, 0, sizeof(a));
            a.sin_family = AF_INET;
            a.sin_port = htons((unsigned short)p);
            if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) == 0 && listen(lfd, 4) == 0) port = p;
        }
    }
    if (!port) {
        cr_msg(-1, "%s", "No se pudo abrir el servidor para el iPhone (red no disponible?).");
        if (lfd >= 0) close(lfd);
        g_csPort = 0;
        g_csRun = 0;
        g_csAlive = 0;
        return;
    }
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 0;
    setsockopt(lfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    g_csPort = port;
    while (g_csRun.load()) {
        int c = accept(lfd, NULL, NULL);
        if (c < 0) continue;
        try { std::thread(cs_client, c).detach(); } catch (...) { close(c); }
    }
    close(lfd);
    g_csPort = 0;
    g_csAlive = 0;
}

static void cs_start() {
    g_csRun = 1;
    cs_find_ip();
    if (g_csAlive.load()) return;  // el hilo anterior sigue sirviendo
    g_csAlive = 1;
    try { std::thread(cs_server).detach(); } catch (...) { g_csAlive = 0; g_csRun = 0; cr_msg(-1, "%s", "No se pudo iniciar el servidor."); }
}
static void cs_stop() { g_csRun = 0; }

// ---------- Buscar fondos (Wallhaven, sin clave, solo contenido seguro) ----------
struct WpCat { const char *label, *term; };
static const WpCat WP_CATS[] = {
    {"Naturaleza", "nature"}, {"Espacio", "space"}, {"Ciudad noche", "city+night"}, {"Autos", "cars"},
    {"Anime", "anime"}, {"Videojuegos", "gaming"}, {"Abstracto", "abstract"}, {"Minimalista", "minimalist"},
    {"Animales", "animals"}, {"Playa", "beach"}, {"Montanas", "mountains"}, {"Neon", "neon"},
    {"Angeles", "angel"}, {"Demonios", "demon"}, {"Oscuro", "dark"}, {"Blanco", "white"},
    {"Negro", "black"}, {"Dragones", "dragon"}, {"Samurai", "samurai"}, {"Fantasia", "fantasy+art"},
    {"Cyberpunk", "cyberpunk"}, {"Galaxia", "galaxy"}, {"Lluvia", "rain"}, {"Atardecer", "sunset"},
};
#define WP_NCATS ((int)(sizeof(WP_CATS) / sizeof(WP_CATS[0])))
#define WP_MAX 24
struct Wp { char url[220]; char res[16]; char id[16]; char thumb[120]; };
static Wp g_wp[WP_MAX];
static int g_wpN = 0;
static int g_wpCat = 0, g_wpPage = 1;

static void wp_search_url(char *out, size_t cap, int cat, int page) {
    snprintf(out, cap, "https://wallhaven.cc/api/v1/search?q=%s&categories=110&purity=100&atleast=1920x1080&ratios=16x9&sorting=toplist&topRange=1y&page=%d",
             WP_CATS[cat].term, page);
}

static int wp_parse(const char *json) {
    int n = 0;
    const char *p = json;
    while (n < WP_MAX) {
        const char *r = strstr(p, "\"resolution\":\"");
        if (!r) break;
        const char *pa = strstr(r, "\"path\":\"");
        if (!pa) break;
        Wp &w = g_wp[n];
        memset(&w, 0, sizeof(w));
        r += 14;
        size_t k = 0;
        while (*r && *r != '"' && k + 1 < sizeof(w.res)) w.res[k++] = *r++;
        // id: ultimo "id":" antes de la resolucion
        const char *idp = NULL;
        for (const char *s = p; (s = strstr(s, "\"id\":\"")) && s < r; s += 6) idp = s;
        if (idp) { idp += 6; k = 0; while (*idp && *idp != '"' && k + 1 < sizeof(w.id)) w.id[k++] = *idp++; }
        pa += 8;
        k = 0;
        while (*pa && *pa != '"' && k + 1 < sizeof(w.url)) {
            if (*pa == '\\' && pa[1] == '/') { w.url[k++] = '/'; pa += 2; }
            else if (*pa == '\\') pa += 2;
            else w.url[k++] = *pa++;
        }
        // miniatura para la vista previa: "thumbs":{"large":"https:\/\/th.wallhaven.cc\/..."
        const char *th = strstr(pa, "\"large\":\""), *next = strstr(pa, "\"resolution\":\"");
        if (th && (!next || th < next)) {
            th += 9;
            k = 0;
            while (*th && *th != '"' && k + 1 < sizeof(w.thumb)) {
                if (*th == '\\') th++;
                if (*th) w.thumb[k++] = *th++;
            }
        }
        if (!strncmp(w.url, "https://", 8) && w.id[0]) n++;
        p = pa;
    }
    return n;
}

// Elegir el fondo numero i de la lista de resultados.
static void wp_choose(int i) {
    if (i < 0 || i >= g_wpN) return;
    std::lock_guard<std::mutex> lk(g_crMx);
    snprintf(g_crUrl, sizeof(g_crUrl), "%s", g_wp[i].url);
    g_crFile[0] = 0;
    if (!g_crName[0]) snprintf(g_crName, sizeof(g_crName), "%s %s", WP_CATS[g_wpCat].label, g_wp[i].id);
}
