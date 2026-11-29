// Prism PS4 — диагностика этапа 1.
// Проверяет: флешку, запись на флешку, HTTPS с Range.
// Лог пишется в /mnt/usb0/prism/diag.log и выводится на экран.

#include <stdbool.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>
#include <orbis/Http.h>
#include <orbis/Ssl.h>
#include <orbis/Sysmodule.h>

// Флаги открытия файла (совпадают с BSD/Linux)
#define PRISM_O_RDONLY 0x0000
#define PRISM_O_WRONLY 0x0001
#define PRISM_O_CREAT  0x0200
#define PRISM_O_TRUNC  0x0400

// SCE_HTTP_HEADER_OVERWRITE = 1
#define PRISM_HTTP_HEADER_OVERWRITE 1

// Публичная sceSysmoduleLoadModule принимает uint16_t id.
// Младшие 16 бит внутренних констант ORBIS_SYSMODULE_INTERNAL_* — номер модуля.
#define PRISM_MOD_NET  ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_NET  & 0xFFFF))
#define PRISM_MOD_SSL  ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_SSL  & 0xFFFF))
#define PRISM_MOD_HTTP ((uint16_t)(ORBIS_SYSMODULE_INTERNAL_HTTP & 0xFFFF))

#define TEST_URL  "https://superpsx.com/XXXXX"   // замените на вашу ссылку (ключ можно заменить на XXX)
#define LOG_DIR   "/mnt/usb0/prism"
#define LOG_FILE  LOG_DIR "/diag.log"
#define TEST_FILE LOG_DIR "/write_test.bin"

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
    }
}

static void openLog(void) {
    sceKernelMkdir(LOG_DIR, 0777);
    logfd = sceKernelOpen(LOG_FILE, PRISM_O_WRONLY | PRISM_O_CREAT | PRISM_O_TRUNC, 0777);
}

static void checkStorage(void) {
    const char *paths[] = {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/data"};
    for (int i = 0; i < 5; i++) {
        int fd = sceKernelOpen(paths[i], PRISM_O_RDONLY, 0);
        logmsg("[storage] %s: %s\n", paths[i], fd >= 0 ? "есть" : "нет");
        if (fd >= 0) sceKernelClose(fd);
    }
}

static int testWrite(void) {
    const char data[16] = "PRISM-WRITE-OK!";
    char back[16] = {0};
    int fd = sceKernelOpen(TEST_FILE, PRISM_O_WRONLY | PRISM_O_CREAT | PRISM_O_TRUNC, 0777);
    if (fd < 0) {
        logmsg("[write] файл не открылся для записи\n");
        return -1;
    }
    sceKernelWrite(fd, data, 16);
    sceKernelClose(fd);

    fd = sceKernelOpen(TEST_FILE, PRISM_O_RDONLY, 0);
    if (fd < 0) {
        logmsg("[write] файл не открылся для чтения\n");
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

    int ssl = sceSslInit(256 * 1024);
    // memId = 0: пул сети нужно создать через sceNet* (пример в samples/net_http SDK).
    int http = sceHttpInit(0, ssl, 0);
    logmsg("[http] ssl=%x http=%x\n", ssl, http);
    if (ssl < 0 || http < 0) {
        logmsg("[http] инициализация не удалась\n");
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
}

int main(void) {
    openLog();
    logmsg("=== Prism PS4 diag ===\n");
    checkStorage();
    testWrite();
    checkHttpsRange();
    logmsg("=== конец ===\n");
    sceKernelSleep(60);
    if (logfd >= 0) sceKernelClose(logfd);
    return 0;
}