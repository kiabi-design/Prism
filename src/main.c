// Prism PS4 — диагностика этапа 1.
// Проверяет: HTTPS, поддержку Range, запись на USB.
// Имена функций — из OpenOrbis PS4 SDK. Если компилятор ругается,
// пришлите лог: поправлю по вашим заголовкам.

#include <orbis/libkernel.h>
#include <orbis/Http.h>
#include <orbis/Ssl.h>
#include <orbis/SystemService.h>
#include <orbis/Sysmodule.h>
#include <orbis/Pad.h>
#include <orbis/Debug.h>

#include <stdio.h>
#include <string.h>

#define TEST_URL   "https://superpsx.com/XXXXX"   // замените на вашу ссылку (ключ можно заменить на XXX)
#define LOG_DIR    "/mnt/usb0/prism"               // выбранный носитель
#define LOG_FILE   LOG_DIR "/diag.log"
#define TEST_FILE  LOG_DIR "/write_test.bin"

static int logfd = -1;

static void logmsg(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    printf("%s", buf);
    if (logfd >= 0) {
        sceKernelWrite(logfd, buf, strlen(buf));
        sceKernelFsync(logfd);
    }
}

static int openLog(void) {
    sceKernelMkdir("/mnt/usb0/prism", 0777);
    logfd = sceKernelOpen(LOG_FILE, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
    return logfd;
}

static void checkStorage(void) {
    const char *mounts[] = {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/data"};
    for (int i = 0; i < 5; i++) {
        SceKernelStat st;
        int r = sceKernelStat(mounts[i], &st);
        logmsg("[storage] %s: %s\n", mounts[i], r == 0 ? "есть" : "нет");
    }
}

static int testWrite(void) {
    const char data[16] = "PRISM-WRITE-OK!";
    char back[16] = {0};
    int fd = sceKernelOpen(TEST_FILE, SCE_KERNEL_O_WRONLY | SCE_KERNEL_O_CREAT | SCE_KERNEL_O_TRUNC, 0777);
    if (fd < 0) { logmsg("[write] не открылся файл: %x\n", fd); return -1; }
    sceKernelWrite(fd, data, 16);
    sceKernelClose(fd);

    fd = sceKernelOpen(TEST_FILE, SCE_KERNEL_O_RDONLY, 0);
    if (fd < 0) { logmsg("[write] не открылся на чтение\n"); return -1; }
    sceKernelRead(fd, back, 16);
    sceKernelClose(fd);

    int ok = memcmp(data, back, 16) == 0;
    logmsg("[write] запись/чтение: %s\n", ok ? "OK" : "ОШИБКА");
    return ok ? 0 : -1;
}

static void checkHttpsRange(void) {
    int http = 0, ssl = 0;
    sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);
    sceSysmoduleLoadModule(SCE_SYSMODULE_SSL);
    ssl = sceSslInit(256 * 1024);
    http = sceHttpInit(ssl, 0, 0, 0);
    logmsg("[http] ssl=%x http=%x\n", ssl, http);

    int tpl = sceHttpCreateTemplate(http, "PrismPS4/0.1", SCE_HTTP_VERSION_1_1, 1);
    int conn = sceHttpCreateConnectionWithURL(tpl, TEST_URL, 1);
    int req = sceHttpCreateRequestWithURL(conn, SCE_HTTP_METHOD_GET, TEST_URL, 0);
    if (req < 0) { logmsg("[http] запрос не создан: %x\n", req); return; }

    sceHttpAddRequestHeader(req, "Range", "bytes=0-15", SCE_HTTP_HEADER_OVERWRITE);
    sceHttpAddRequestHeader(req, "Accept-Encoding", "identity", SCE_HTTP_HEADER_OVERWRITE);

    int r = sceHttpSendRequest(req, NULL, 0);
    if (r < 0) { logmsg("[http] отправка не удалась: %x\n", r); return; }

    int code = 0;
    sceHttpGetStatusCode(req, &code);
    logmsg("[http] статус: %d\n", code);

    char cr[128] = {0};
    void *val = NULL; size_t len = 0;
    if (sceHttpGetAllResponseHeaders(req, &val, &len) == 0 && val) {
        logmsg("[http] заголовки:\n%.*s\n", (int)len, (char *)val);
    }
    logmsg("[http] Range: %s\n", code == 206 ? "ПОДДЕРЖИВАЕТСЯ" : "НЕ подтверждён");

    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tpl);
    sceHttpTerm(http);
    sceSslTerm(ssl);
}

int main(void) {
    openLog();
    logmsg("=== Prism PS4 diag ===\n");
    checkStorage();
    testWrite();
    checkHttpsRange();
    logmsg("=== конец ===\n");
    sceKernelSleep(60);   // чтобы успеть прочитать экран
    if (logfd >= 0) sceKernelClose(logfd);
    return 0;
}
