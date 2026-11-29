// Prism PS4 — диагностика этапа 1.
// Проверяет: хранилище, запись, сеть, HTTPS с Range.
// Лог пишется в /data/prism/diag.log.

#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>
#include <orbis/Net.h>
#include <orbis/Http.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>

#define PRISM_O_RDONLY 0x0000
#define PRISM_O_WRONLY 0x0001
#define PRISM_O_CREAT  0x0200
#define PRISM_O_TRUNC  0x0400

// SCE_HTTP_HEADER_OVERWRITE = 1
#define PRISM_HTTP_HEADER_OVERWRITE 1

#define PRISM_MOD_NET  ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_NET  & 0xFFFF))
#define PRISM_MOD_SSL  ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_SSL  & 0xFFFF))
#define PRISM_MOD_HTTP ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_HTTP & 0xFFFF))

#define PRISM_NET_POOL_SIZE 0x20000

#define TEST_URL "https://superpsx.com/XXXXX"   // замените на вашу ссылку (ключ можно заменить на XXX)

// /data/prism работает (проверено логом), остальные — запасные.
static const char *CANDIDATE_DIRS[] = {
    "/data/prism",
    "/mnt/usb0/prism",
    "/mnt/usb1/prism",
};
#define N_DIRS (sizeof(CANDIDATE_DIRS) / sizeof(CANDIDATE_DIRS[0]))

static char g_dir[128] = "";
static char g_testPath[160] = "";
static int logfd = -1;

static char pending[8192];
static size_t pendingLen = 0;

static void logmsg(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("%s", buf);
    size_t n = strlen(buf);
    if (logfd >= 0) {
        sceKernelWrite(logfd, buf, n);
    } else if (pendingLen + n < sizeof(pending)) {
        memcpy(pending + pendingLen, buf, n);
        pendingLen += n;
    }
}

static bool tryDir(const char *dir) {
    int mk = sceKernelMkdir(dir, 0777);
    char probe[200];
    snprintf(probe, sizeof(probe), "%s/.probe", dir);
    int fd = sceKernelOpen(probe, PRISM_O_WRONLY | PRISM_O_CREAT | PRISM_O_TRUNC, 0777);
    logmsg("[dir] %s: mkdir=%x open=%x\n", dir, mk, fd);
    if (fd < 0) return false;
    sceKernelWrite(fd, "ok", 2);
    sceKernelClose(fd);
    strncpy(g_dir, dir, sizeof(g_dir) - 1);
    return true;
}

static void openLog(void) {
    bool found = false;
    for (size_t i = 0; i < N_DIRS && !found; i++) {
        found = tryDir(CANDIDATE_DIRS[i]);
    }
    if (!found) {
        printf("[dir] нет доступной папки\n");
        return;
    }
    char logPath[200];
    snprintf(logPath, sizeof(logPath), "%s/diag.log", g_dir);
    snprintf(g_testPath, sizeof(g_testPath), "%s/write_test.bin", g_dir);
    logfd = sceKernelOpen(logPath, PRISM_O_WRONLY | PRISM_O_CREAT | PRISM_O_TRUNC, 0777);
    if (logfd >= 0 && pendingLen > 0) {
        sceKernelWrite(logfd, pending, pendingLen);
        pendingLen = 0;
    }
    printf("[dir] папка логов: %s, файл лога: %x\n", g_dir, logfd);
}

static void checkStorage(void) {
    const char *paths[] = {"/data", "/mnt/usb0", "/mnt/usb1", "/app0"};
    for (int i = 0; i < 4; i++) {
        int fd = sceKernelOpen(paths[i], PRISM_O_RDONLY, 0);
        logmsg("[storage] %s: %s (%x)\n", paths[i], fd >= 0 ? "есть" : "нет", fd);
        if (fd >= 0) sceKernelClose(fd);
    }
}

static int testWrite(void) {
    if (g_testPath[0] == '\0') {
        logmsg("[write] пропущено: нет папки\n");
        return -1;
    }
    const char data[16] = "PRISM-WRITE-OK!";
    char back[16] = {0};
    int fd = sceKernelOpen(g_testPath, PRISM_O_WRONLY | PRISM_O_CREAT | PRISM_O_TRUNC, 0777);
    if (fd < 0) {
        logmsg("[write] файл не открылся для записи: %x\n", fd);
        return -1;
    }
    sceKernelWrite(fd, data, 16);
    sceKernelClose(fd);

    fd = sceKernelOpen(g_testPath, PRISM_O_RDONLY, 0);
    if (fd < 0) {
        logmsg("[write] файл не открылся для чтения: %x\n", fd);
        return -1;
    }
    sceKernelRead(fd, back, 16);
    sceKernelClose(fd);

    bool ok = memcmp(data, back, 16) == 0;
    logmsg("[write] запись/чтение: %s\n", ok ? "OK" : "ОШИБКА");
    return ok ? 0 : -1;
}

static void checkHttpsRange(void) {
    int m1 = sceSysmoduleLoadModule(PRISM_MOD_NET);
    int m2 = sceSysmoduleLoadModule(PRISM_MOD_SSL);
    int m3 = sceSysmoduleLoadModule(PRISM_MOD_HTTP);
    logmsg("[sysmodule] net=%x ssl=%x http=%x (0 = OK)\n", m1, m2, m3);

    int netInit = sceNetInit();
    int pool = sceNetPoolCreate("prism", PRISM_NET_POOL_SIZE, 0);
    logmsg("[net] init=%x pool=%x\n", netInit, pool);
    if (pool < 0) {
        logmsg("[net] пул не создан, HTTP невозможен\n");
        return;
    }

    int ssl = sceSslInit(256 * 1024);
    int http = sceHttpInit(pool, ssl, PRISM_NET_POOL_SIZE);
    logmsg("[http] ssl=%x http=%x\n", ssl, http);
    if (ssl < 0 || http < 0) {
        logmsg("[http] инициализация не удалась\n");
        sceNetPoolDestroy(pool);
        sceNetTerm();
        return;
    }

    int tpl = sceHttpCreateTemplate(http, "PrismPS4/0.1", ORBIS_HTTP_VERSION_1_1, 1);
    int conn = sceHttpCreateConnectionWithURL(tpl, TEST_URL, true);
    int req = sceHttpCreateRequestWithURL(conn, ORBIS_METHOD_GET, TEST_URL, 0);
    if (req < 0) {
        logmsg("[http] запрос не создан: %x\n", req);
        return;
    }

    sceHttpAddRequestHeader(req, "Range", "bytes=0-15", PRISM_HTTP_HEADER_OVERWRITE);
    sceHttpAddRequestHeader(req, "Accept-Encoding", "identity", PRISM_HTTP_HEADER_OVERWRITE);

    int r = sceHttpSendRequest(req, NULL, 0);
    if (r < 0) {
        logmsg("[http] отправка не удалась: %x\n", r);
        return;
    }

    int code = 0;
    sceHttpGetStatusCode(req, &code);
    logmsg("[http] статус: %d\n", code);
    logmsg("[http] Range: %s\n", code == 206 ? "ПОДДЕРЖИВАЕТСЯ" : "НЕ подтверждён");

    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tpl);
    sceHttpTerm(http);
    sceSslTerm(ssl);
    sceNetPoolDestroy(pool);
    sceNetTerm();
}

int main(void) {
    logmsg("=== Prism PS4 diag ===\n");
    openLog();
    checkStorage();
    testWrite();
    checkHttpsRange();
    logmsg("=== конец ===\n");
    sceKernelSleep(60);
    if (logfd >= 0) sceKernelClose(logfd);
    return 0;
}