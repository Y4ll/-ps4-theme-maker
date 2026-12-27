// Implementación para PS4 (OpenOrbis): video, mando y reloj.
#include "platform.h"

#include <orbis/libkernel.h>
#include <orbis/VideoOut.h>
#include <orbis/Pad.h>
#include <orbis/UserService.h>
#include <orbis/Http.h>
#include <orbis/Ssl.h>
#include <orbis/Net.h>
#include <orbis/Sysmodule.h>
#include <thread>
#include <stdlib.h>
#include <string.h>

#ifndef ORBIS_PAD_BUTTON_R3
#define ORBIS_PAD_BUTTON_R3 0x00000004
#endif
#ifndef ORBIS_PAD_BUTTON_TOUCH_PAD
#define ORBIS_PAD_BUTTON_TOUCH_PAD 0x00100000
#endif

static int g_video = -1;
static OrbisKernelEqueue g_eq;
static uint32_t *g_fb[2];
static int g_cur = 0;
static int g_frame = 0;
static int g_pad = -1;

// ---------- red / HTTPS (mismos pasos que el ejemplo net_http de OpenOrbis) ----------
#define NET_POOLSIZE (4 * 1024)
static int g_netMem = 0, g_httpCtx = 0, g_sslCtx = 0;
static bool g_httpOk = false;

static int skip_ssl_callback(int, unsigned int, void *const[], int, void *) {
    return 1;  // aceptar el certificado (la PS4 trae autoridades antiguas)
}

static bool https_init() {
    if (sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET) < 0) return false;
    if (sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP) < 0) return false;
    if (sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL) < 0) return false;
    sceNetInit();
    int r = sceNetPoolCreate("themestudioNet", NET_POOLSIZE, 0);
    if (r < 0) return false;
    g_netMem = r;
    r = sceSslInit(SSL_POOLSIZE);
    if (r < 0) return false;
    g_sslCtx = r;
    r = sceHttpInit(g_netMem, g_sslCtx, LIBHTTP_POOLSIZE);
    if (r < 0) return false;
    g_httpCtx = r;
    return true;
}

struct HttpIds {
    int tpl = 0, conn = 0, req = 0;
    ~HttpIds() {
        if (req > 0) sceHttpDeleteRequest(req);
        if (conn > 0) sceHttpDeleteConnection(conn);
        if (tpl > 0) sceHttpDeleteTemplate(tpl);
    }
};

int plat_https_get(const char *url, char **out_buf, long *out_len, long max_len,
                   FILE *fp, PlatProgressCb cb, void *ctx, char *err, size_t errcap) {
    if (!g_httpOk) { snprintf(err, errcap, "no se pudo iniciar la red HTTPS"); return -1; }

    HttpIds h;
    h.tpl = sceHttpCreateTemplate(g_httpCtx, "Mozilla/5.0 (PLAYSTATION 4; 1.00)", ORBIS_HTTP_VERSION_1_1, 1);
    if (h.tpl < 0) { snprintf(err, errcap, "HTTP: plantilla 0x%08X", (unsigned)h.tpl); h.tpl = 0; return -1; }
    sceHttpsSetSslCallback(h.tpl, skip_ssl_callback, NULL);
    sceHttpSetResolveTimeOut(h.tpl, 15 * 1000 * 1000);
    sceHttpSetConnectTimeOut(h.tpl, 15 * 1000 * 1000);

    h.conn = sceHttpCreateConnectionWithURL(h.tpl, url, 1);
    if (h.conn < 0) { snprintf(err, errcap, "no se pudo conectar (0x%08X)", (unsigned)h.conn); h.conn = 0; return -1; }
    h.req = sceHttpCreateRequestWithURL(h.conn, ORBIS_METHOD_GET, url, 0);
    if (h.req < 0) { snprintf(err, errcap, "peticion invalida (0x%08X)", (unsigned)h.req); h.req = 0; return -1; }

    int r = sceHttpSendRequest(h.req, NULL, 0);
    if (r < 0) { snprintf(err, errcap, "sin respuesta (0x%08X): revisa tu internet", (unsigned)r); return -1; }

    int32_t status = 0;
    if (sceHttpGetStatusCode(h.req, &status) < 0) { snprintf(err, errcap, "respuesta HTTP invalida"); return -1; }
    if (status != 200) { snprintf(err, errcap, "el servidor respondio HTTP %d", (int)status); return status; }

    long total = -1;
    int lenType = 0;
    uint64_t lenVal = 0;
    if (sceHttpGetResponseContentLength(h.req, &lenType, &lenVal) >= 0 && lenType == ORBIS_HTTP_CONTENTLEN_EXIST)
        total = (long)lenVal;

    char *buf = NULL;
    long got = 0;
    if (out_buf) {
        buf = (char *)malloc((size_t)max_len + 1);
        if (!buf) { snprintf(err, errcap, "sin memoria"); return -1; }
    }
    char *chunk = (char *)malloc(64 * 1024);
    if (!chunk) { free(buf); snprintf(err, errcap, "sin memoria"); return -1; }

    bool ok = true;
    long last_cb = 0;
    for (;;) {
        int n = sceHttpReadData(h.req, chunk, 64 * 1024);
        if (n < 0) { snprintf(err, errcap, "conexion interrumpida (0x%08X)", (unsigned)n); ok = false; break; }
        if (n == 0) break;
        if (buf) {
            if (got + n > max_len) { snprintf(err, errcap, "respuesta demasiado grande"); ok = false; break; }
            memcpy(buf + got, chunk, (size_t)n);
        } else if (fwrite(chunk, 1, (size_t)n, fp) != (size_t)n) {
            snprintf(err, errcap, "error al escribir el archivo (disco lleno?)");
            ok = false;
            break;
        }
        got += n;
        if (cb && (got - last_cb >= 32768 || (total >= 0 && got >= total))) {
            last_cb = got;
            if (!cb(got, total, ctx)) { snprintf(err, errcap, "descarga cancelada"); ok = false; break; }
        }
    }
    free(chunk);
    if (ok && total >= 0 && got < total) {
        snprintf(err, errcap, "descarga incompleta (%ld de %ld bytes)", got, total);
        ok = false;
    }
    if (!ok) { free(buf); return -1; }
    if (out_buf) { buf[got] = 0; *out_buf = buf; *out_len = got; }
    return 200;
}

// Salir del sandbox de la app para poder leer /app_tmp (donde Minecraft monta sus datos).
// Mismo metodo que Homebrew Store (LightningMods/PS4-Store, GPLv3): se carga Media/jb.prx y se llama jailbreak_me().
static int g_jb = -100;
static void jailbreak_try() {
    int m = sceKernelLoadStartModule("/app0/Media/jb.prx", 0, NULL, 0, 0, 0);
    if (m < 0) { g_jb = m; return; }
    int (*fn)(void) = NULL;
    if (sceKernelDlsym(m, "jailbreak_me", (void **)&fn) < 0 || !fn) { g_jb = -101; return; }
    g_jb = fn();
}
int plat_jb_status() { return g_jb; }

bool plat_init() {
    jailbreak_try();  // si falla no es fatal: la app sigue, pero no podra instalar en Minecraft
    g_video = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, 0);
    if (g_video < 0) return false;

    if (sceKernelCreateEqueue(&g_eq, "themestudio flip") < 0) return false;
    sceVideoOutAddFlipEvent(g_eq, g_video, 0);

    // Memoria de video: 2 buffers de 1920x1080x4 (~16,6 MB) dentro de 32 MB alineados a 2 MB.
    const size_t fbSize = (size_t)SCREEN_W * SCREEN_H * 4;
    const size_t total = 0x2000000;
    const size_t align = 0x200000;
    off_t off = 0;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), total, align, 3, &off) < 0) return false;
    void *mem = NULL;
    if (sceKernelMapDirectMemory(&mem, total, 0x33, 0, off, align) < 0) return false;

    g_fb[0] = (uint32_t *)mem;
    g_fb[1] = (uint32_t *)((char *)mem + fbSize);

    OrbisVideoOutBufferAttribute attr;
    sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, SCREEN_W, SCREEN_H, SCREEN_W);
    void *addrs[2] = {g_fb[0], g_fb[1]};
    if (sceVideoOutRegisterBuffers(g_video, 0, addrs, 2, &attr) != 0) return false;
    sceVideoOutSetFlipRate(g_video, 0);

    g_httpOk = https_init();  // si falla, solo el modo GitHub queda sin red

    // Mando del usuario principal.
    if (scePadInit() != 0) return false;
    OrbisUserServiceInitializeParams p;
    p.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&p);
    int32_t uid = 0;
    sceUserServiceGetInitialUser(&uid);
    g_pad = scePadOpen(uid, 0, 0, NULL);
    return g_pad >= 0;
}

uint32_t plat_buttons() {
    OrbisPadData d;
    if (g_pad < 0 || scePadReadState(g_pad, &d) != 0) return 0;
    uint32_t b = d.buttons, m = 0;
    if (b & ORBIS_PAD_BUTTON_UP) m |= BTN_UP;
    if (b & ORBIS_PAD_BUTTON_DOWN) m |= BTN_DOWN;
    if (b & ORBIS_PAD_BUTTON_LEFT) m |= BTN_LEFT;
    if (b & ORBIS_PAD_BUTTON_RIGHT) m |= BTN_RIGHT;
    if (b & ORBIS_PAD_BUTTON_CROSS) m |= BTN_CROSS;
    if (b & ORBIS_PAD_BUTTON_CIRCLE) m |= BTN_CIRCLE;
    if (b & ORBIS_PAD_BUTTON_SQUARE) m |= BTN_SQUARE;
    if (b & ORBIS_PAD_BUTTON_TRIANGLE) m |= BTN_TRIANGLE;
    if (b & ORBIS_PAD_BUTTON_L1) m |= BTN_L1;
    if (b & ORBIS_PAD_BUTTON_R1) m |= BTN_R1;
    if (b & ORBIS_PAD_BUTTON_OPTIONS) m |= BTN_OPTIONS;
    if (b & ORBIS_PAD_BUTTON_R2) m |= BTN_R2;
    if (b & ORBIS_PAD_BUTTON_L2) m |= BTN_L2;
    if (b & ORBIS_PAD_BUTTON_L3) m |= BTN_L3;
    if (b & ORBIS_PAD_BUTTON_R3) m |= BTN_R3;
    if (b & ORBIS_PAD_BUTTON_TOUCH_PAD) m |= BTN_TOUCH;
    // stick izquierdo como cruceta (zona muerta amplia para que no se mueva solo)
    if (d.leftStick.y < 50) m |= BTN_UP;
    if (d.leftStick.y > 205) m |= BTN_DOWN;
    if (d.leftStick.x < 50) m |= BTN_LEFT;
    if (d.leftStick.x > 205) m |= BTN_RIGHT;
    return m;
}

uint32_t *plat_framebuffer() { return g_fb[g_cur]; }

void plat_present() {
    sceVideoOutSubmitFlip(g_video, g_cur, ORBIS_VIDEO_OUT_FLIP_VSYNC, g_frame);
    for (;;) {
        OrbisVideoOutFlipStatus st;
        sceVideoOutGetFlipStatus(g_video, &st);
        if (st.flipArg == g_frame) break;
        OrbisKernelEvent evt;
        int count;
        if (sceKernelWaitEqueue(g_eq, &evt, 1, &count, 0) != 0) break;
    }
    g_frame++;
    g_cur ^= 1;
}

void plat_sleep_ms(int ms) { sceKernelUsleep((uint32_t)ms * 1000u); }
uint64_t plat_ms() { return sceKernelGetProcessTime() / 1000u; }
const char *plat_data_dir() { return "/data/themestudio"; }
const char *plat_apptmp_dir() { return "/app_tmp"; }

bool plat_stat(const char *path, bool *isDir, long *size) {
    OrbisKernelStat st;
    if (sceKernelStat(path, &st) < 0) return false;
    *isDir = (st.st_mode & 0170000) == 0040000;
    *size = (long)st.st_size;
    return true;
}

// Listado de carpetas con las llamadas del kernel (la PS4 es FreeBSD 9: struct dirent antigua).
bool plat_listdir(const char *path, PlatDirCb cb, void *ctx) {
    int fd = sceKernelOpen(path, 0x00020000 /* O_RDONLY | O_DIRECTORY */, 0);
    if (fd < 0) return false;
    char *buf = (char *)malloc(8192);
    if (!buf) { sceKernelClose(fd); return false; }
    for (;;) {
        int n = sceKernelGetdents(fd, buf, 8192);
        if (n <= 0) break;
        int off = 0;
        while (off + 8 <= n) {
            // d_fileno (4) | d_reclen (2) | d_type (1) | d_namlen (1) | d_name
            unsigned short reclen = *(unsigned short *)(buf + off + 4);
            unsigned char namlen = *(unsigned char *)(buf + off + 7);
            if (reclen < 8) break;
            char name[256];
            if (namlen > 255) namlen = 255;
            memcpy(name, buf + off + 8, namlen);
            name[namlen] = 0;
            if (strcmp(name, ".") && strcmp(name, "..")) cb(name, ctx);
            off += reclen;
        }
    }
    free(buf);
    sceKernelClose(fd);
    return true;
}

// Declaraciones propias (con nombre de simbolo real) para no depender de la version de la cabecera
// SystemService.h del toolchain: en algunas versiones estas funciones estan declaradas como void.
struct McLncAppParam {
    uint32_t size;
    uint32_t user_id;
    uint32_t app_opt;
    uint64_t crash_report;
    uint32_t flag;
};
extern "C" int32_t mcs_big_app_id(void) __asm__("sceSystemServiceGetAppIdOfBigApp");
extern "C" int32_t mcs_launch_app(const char *title_id, const char *argv[], McLncAppParam *param) __asm__("sceSystemServiceLaunchApp");

// El juego grande (Minecraft) queda suspendido en segundo plano cuando se abre McStore desde el menu.
// mcs_big_app_id devuelve el AppId del juego, o un valor <= 0 si no hay ninguno. SIN PROBAR en consola real.
bool plat_game_in_background() { return mcs_big_app_id() > 0; }

int plat_resume_game(const char *cusa) {
    McLncAppParam p;
    memset(&p, 0, sizeof(p));
    p.size = sizeof(p);
    int32_t uid = 0;
    sceUserServiceGetInitialUser(&uid);
    p.user_id = (uint32_t)uid;
    return mcs_launch_app(cusa, NULL, &p);
}
int plat_big_app_id() { return mcs_big_app_id(); }

extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int userId, int type, int index, unsigned len, unsigned freq, unsigned param);
int sceAudioOutClose(int handle);
int sceAudioOutOutput(int handle, const void *ptr);
}

// ---------- audio (hilo propio; abre el puerto solo mientras hay sonido) ----------
static bool (*s_auRender)(int16_t *, int) = nullptr;

static void *audio_thread(void *) {
    static int16_t buf[256];
    int h = -1;
    uint64_t idleSince = 0, retryAt = 0;
    sceAudioOutInit();
    for (;;) {
        bool snd = s_auRender ? s_auRender(buf, 256) : false;
        if (!snd) {
            if (h >= 0) {
                if (plat_ms() - idleSince > 1500) { sceAudioOutClose(h); h = -1; }
                else sceAudioOutOutput(h, buf);  // silencio: mantiene el ritmo
            }
            if (h < 0) sceKernelUsleep(15000);
            continue;
        }
        idleSince = plat_ms();
        if (h < 0) {
            if (plat_ms() < retryAt) { sceKernelUsleep(15000); continue; }
            // usuario sistema (0xFF), puerto MAIN (0), formato S16 mono (0)
            h = sceAudioOutOpen(0xFF, 0, 0, 256, 48000, 0);
            if (h < 0) { h = -1; retryAt = plat_ms() + 3000; continue; }
        }
        sceAudioOutOutput(h, buf);
    }
    return nullptr;
}

void plat_audio_start(bool (*render)(int16_t *, int)) {
    if (s_auRender) return;
    s_auRender = render;
    try { std::thread(audio_thread, (void *)nullptr).detach(); } catch (...) { s_auRender = nullptr; }
}

// ---------- PUT https con cabecera Authorization (para publicar packs en GitHub) ----------
// Se enlaza por nombre de simbolo para no depender de como se llame la constante/firma en la cabecera del SDK.
extern "C" int mc_AddReqHeader(int id, const char *name, const char *value, unsigned mode) __asm__("sceHttpAddRequestHeader");

int plat_https_put(const char *url, const char *token, const char *body, long blen, char *resp, size_t respcap, char *err, size_t errcap) {
    if (!g_httpOk) { snprintf(err, errcap, "no se pudo iniciar la red HTTPS"); return -1; }
    if (resp && respcap) resp[0] = 0;
    HttpIds h;
    h.tpl = sceHttpCreateTemplate(g_httpCtx, "ThemeStudio/1.0 (PLAYSTATION 4)", ORBIS_HTTP_VERSION_1_1, 1);
    if (h.tpl < 0) { snprintf(err, errcap, "HTTP: plantilla 0x%08X", (unsigned)h.tpl); h.tpl = 0; return -1; }
    sceHttpsSetSslCallback(h.tpl, skip_ssl_callback, NULL);
    sceHttpSetResolveTimeOut(h.tpl, 15 * 1000 * 1000);
    sceHttpSetConnectTimeOut(h.tpl, 15 * 1000 * 1000);
    h.conn = sceHttpCreateConnectionWithURL(h.tpl, url, 1);
    if (h.conn < 0) { snprintf(err, errcap, "no se pudo conectar (0x%08X)", (unsigned)h.conn); h.conn = 0; return -1; }
    h.req = sceHttpCreateRequestWithURL(h.conn, (decltype(ORBIS_METHOD_GET))4 /* PUT */, url, (uint64_t)blen);
    if (h.req < 0) { snprintf(err, errcap, "peticion invalida (0x%08X)", (unsigned)h.req); h.req = 0; return -1; }
    char auth[300];
    snprintf(auth, sizeof(auth), "Bearer %s", token);
    mc_AddReqHeader(h.req, "Authorization", auth, 0);
    mc_AddReqHeader(h.req, "Accept", "application/vnd.github+json", 0);
    mc_AddReqHeader(h.req, "Content-Type", "application/json", 0);
    int r = sceHttpSendRequest(h.req, body, (size_t)blen);
    if (r < 0) { snprintf(err, errcap, "sin respuesta (0x%08X): revisa tu internet", (unsigned)r); return -1; }
    int32_t status = 0;
    if (sceHttpGetStatusCode(h.req, &status) < 0) { snprintf(err, errcap, "respuesta HTTP invalida"); return -1; }
    if (resp && respcap > 1) {
        long got = 0;
        for (;;) {
            char tmp[1024];
            int n = sceHttpReadData(h.req, tmp, sizeof(tmp));
            if (n <= 0) break;
            if (got + n < (long)respcap - 1) { memcpy(resp + got, tmp, (size_t)n); got += n; }
        }
        resp[got] = 0;
    }
    return (int)status;
}

// ---------- teclado y raton USB ----------
// Todo se busca en tiempo de ejecucion: si algo no esta, la app sigue funcionando solo con el mando.
struct UsbMouseRec { uint64_t time; uint8_t connected; uint8_t pad[3]; uint32_t buttons; int32_t x, y, wheel, tilt; uint8_t reserve[8]; };
static int (*p_mInit)(void) = NULL;
static int (*p_mOpen)(int, int, int, void *) = NULL;
static int (*p_mRead)(int, void *, int) = NULL;
static int (*p_kInit)(void) = NULL;
static int (*p_kOpen)(int, int, int, void *) = NULL;
static int (*p_kRead)(int, void *) = NULL;
static int g_mouse = -1, g_kbd = -1;

static int usb_module(const char *name) {
    static const char *DIR[2] = {"/system/common/lib/", "/system/priv/lib/"};
    for (int i = 0; i < 2; i++) {
        char p[128];
        snprintf(p, sizeof(p), "%s%s", DIR[i], name);
        int m = sceKernelLoadStartModule(p, 0, NULL, 0, 0, 0);
        if (m >= 0) return m;
    }
    return -1;
}

void plat_usb_open(char *diag, size_t cap) {
    OrbisUserServiceInitializeParams ip;
    ip.priority = ORBIS_KERNEL_PRIO_FIFO_LOWEST;
    sceUserServiceInitialize(&ip);
    int32_t uid = 0;
    sceUserServiceGetInitialUser(&uid);
    int me = 0, ke = 0;
    if (g_mouse < 0) {
        sceSysmoduleLoadModule((OrbisSysModule)0x00A9);
        int m = usb_module("libSceMouse.sprx");
        if (m < 0 || sceKernelDlsym(m, "sceMouseInit", (void **)&p_mInit) < 0 || sceKernelDlsym(m, "sceMouseOpen", (void **)&p_mOpen) < 0 ||
            sceKernelDlsym(m, "sceMouseRead", (void **)&p_mRead) < 0 || !p_mInit || !p_mOpen || !p_mRead) me = -1;
        else {
            me = p_mInit();
            uint8_t par[8] = {1, 0, 0, 0, 0, 0, 0, 0};  // 1 = juntar todos los ratones
            if (me >= 0) { me = p_mOpen(uid, 0, 0, par); if (me >= 0) g_mouse = me; }
        }
    }
    if (g_kbd < 0) {
        sceSysmoduleLoadModule((OrbisSysModule)0x0106);
        int m = usb_module("libSceKeyboard.sprx");
        if (m < 0 || sceKernelDlsym(m, "sceKeyboardInit", (void **)&p_kInit) < 0 || sceKernelDlsym(m, "sceKeyboardOpen", (void **)&p_kOpen) < 0 ||
            sceKernelDlsym(m, "sceKeyboardReadState", (void **)&p_kRead) < 0 || !p_kInit || !p_kOpen || !p_kRead) ke = -1;
        else {
            ke = p_kInit();
            if (ke >= 0) { ke = p_kOpen(uid, 0, 0, NULL); if (ke >= 0) g_kbd = ke; }
        }
    }
    char a[24], b[24];
    if (g_mouse >= 0) snprintf(a, sizeof(a), "listo"); else snprintf(a, sizeof(a), "error %08X", (unsigned)me);
    if (g_kbd >= 0) snprintf(b, sizeof(b), "listo"); else snprintf(b, sizeof(b), "error %08X", (unsigned)ke);
    snprintf(diag, cap, "Raton: %s   Teclado: %s", a, b);
}

void plat_usb_read(PlatUsb *u) {
    static uint32_t held = 0;
    memset(u, 0, sizeof(*u));
    if (g_mouse >= 0) {
        static UsbMouseRec rec[64];
        int n = p_mRead(g_mouse, rec, 16);
        for (int i = 0; i < n && i < 16; i++) {
            if (!rec[i].connected) { held = 0; continue; }
            u->dx += rec[i].x;
            u->dy += rec[i].y;
            u->wheel += rec[i].wheel;
            held = rec[i].buttons;
            u->mbuttons |= held;  // no perder un clic corto entre dos cuadros
        }
        u->mbuttons |= held;
    }
    if (g_kbd >= 0) {
        static union { uint8_t raw[512]; uint32_t align; } k;
        memset(k.raw, 0, sizeof(k.raw));
        if (p_kRead(g_kbd, k.raw) == 0) {
            // timestamp(4) relleno(12) unk(4) nkeys(4) locks(4) mods(4) keycodes[32]
            int32_t nk;
            memcpy(&nk, k.raw + 20, 4);
            memcpy(&u->locks, k.raw + 24, 4);
            memcpy(&u->mods, k.raw + 28, 4);
            if (nk < 0 || nk > 32) nk = 0;
            for (int i = 0; i < nk; i++) {
                uint16_t c;
                memcpy(&c, k.raw + 32 + i * 2, 2);
                if (c) u->keys[u->nkeys++] = c;
            }
        }
    }
}
