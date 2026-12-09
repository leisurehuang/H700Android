/*
 * ROC OS native charge screen (issue #1, 2026-12-06).
 *
 * healthd's minui graphics never initialize in H700 charger boots: the BSP
 * build leaves the animation gated behind healthd_config->screen_on, whose
 * battery properties keep the gate closed, so healthd_draw stays null and
 * fb0 is never opened (the process's input/battery loops keep running). The
 * 2026-12-04 fix therefore painted fb0 with a shell script, but that path
 * runs a long enforcing-mode chain (shebang interpreter load, four toybox
 * fork/execs, rootfs frame reads) whose on-device enforcing behavior was
 * never re-probed after the last policy grant. This binary draws the same
 * frames with plain syscalls, reusing the one exec path proven live on
 * device: init -> seclabel u:r:charger:s0 -> execve (the same mechanism that
 * runs vendor.charger). Every access it needs is already granted by the
 * compiled policy: entrypoint/init execute on roc_charge_screen_exec,
 * charger read on sysfs_batteryinfo, charger write on graphics_device fb0,
 * charger write on kmsg_device. Like vendor.charger itself, the binary is
 * dynamic; its linker/libc reads are stock `domain` grants that vendor.charger
 * already exercises on device.
 *
 * The rendered frames are byte-identical to the committed
 * device/roc/h700-common/charger/charge_{0..5}.raw.gz (640x480 BGRA, gray
 * battery outline + green level fill + yellow bolt, no text);
 * tools/test_charge_screen_geometry.py compiles this file on the host and
 * diffs all six levels against those frames.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define FB_PATH "/dev/graphics/fb0"
#define CAPACITY_PATH "/sys/class/power_supply/axp2202-battery/capacity"
#define KMSG_PATH "/dev/kmsg"

#define FB_WIDTH 640
#define FB_HEIGHT 480
#define FB_BYTES (FB_WIDTH * FB_HEIGHT * 4)
#define LEVEL_COUNT 6
#define PAINT_INTERVAL_SECONDS 2

/* Frame palette, BGRA byte order (matches the committed .raw.gz frames). */
static const unsigned char kBlack[4] = {0x00, 0x00, 0x00, 0xFF};
static const unsigned char kGray[4] = {0xAA, 0xAA, 0xAA, 0xFF};
static const unsigned char kGreen[4] = {0x5A, 0xC8, 0x5A, 0xFF};
static const unsigned char kBolt[4] = {0x00, 0xD2, 0xFF, 0xFF};

struct rect {
    int x0, y0, x1, y1;
};

/* Gray battery outline: 6px frame plus the terminal cap on the right. */
static const struct rect kGrayRects[] = {
    {208, 183, 402, 188}, /* top edge */
    {208, 292, 402, 297}, /* bottom edge */
    {208, 183, 213, 297}, /* left edge */
    {397, 183, 402, 297}, /* right edge */
    {397, 220, 416, 260}, /* terminal cap */
};
#define GRAY_RECT_COUNT (sizeof(kGrayRects) / sizeof(kGrayRects[0]))

/* Battery interior the level fill may cover. The fill runs from FILL_X0 to
 * FILL_RIGHT_BASE at level 0 and to FILL_X1_FULL (== FILL_RIGHT_BASE +
 * FILL_SPAN) at the top level; round-half-up on the span keeps every level
 * identical to the committed frames. */
#define FILL_X0 220
#define FILL_RIGHT_BASE 233
#define FILL_X1_FULL 375
#define FILL_Y0 195
#define FILL_Y1 285

struct bolt_span {
    int y, x0, x1;
};

#include "lightning.inc"

static void fill_rect(unsigned char *buf, const struct rect *r,
                      const unsigned char color[4]) {
    for (int y = r->y0; y <= r->y1; y++) {
        unsigned char *row = buf + ((size_t)y * FB_WIDTH + r->x0) * 4;
        for (int x = r->x0; x <= r->x1; x++) {
            memcpy(row, color, 4);
            row += 4;
        }
    }
}

/* Byte-for-byte identical to charge_{0..5}.raw.gz (verified by the geometry
 * selftest). level must be within [0, LEVEL_COUNT). */
static void render_frame(unsigned level, unsigned char *buf) {
    fill_rect(buf, &(struct rect){0, 0, FB_WIDTH - 1, FB_HEIGHT - 1}, kBlack);
    for (size_t i = 0; i < GRAY_RECT_COUNT; i++) {
        fill_rect(buf, &kGrayRects[i], kGray);
    }
    struct rect fill = {FILL_X0, FILL_Y0,
                        FILL_RIGHT_BASE +
                            ((FILL_X1_FULL - FILL_RIGHT_BASE) * (int)level +
                             (LEVEL_COUNT - 1) / 2) /
                                (LEVEL_COUNT - 1),
                        FILL_Y1};
    fill_rect(buf, &fill, kGreen);
    for (size_t i = 0; i < LIGHTNING_SPAN_COUNT; i++) {
        const struct bolt_span *span = &kLightning[i];
        fill_rect(buf, &(struct rect){span->x0, span->y, span->x1, span->y},
                  kBolt);
    }
}

static void log_kmsg(const char *message) {
    int fd = open(KMSG_PATH, O_WRONLY);
    if (fd < 0) {
        return;
    }
    dprintf(fd, "roc-charge-screen: %s\n", message);
    close(fd);
}

/* 0..100, or 0 when the value cannot be read yet (script parity). */
static unsigned read_capacity(void) {
    char buf[16];
    int fd = open(CAPACITY_PATH, O_RDONLY);
    if (fd < 0) {
        return 0;
    }
    ssize_t got = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (got <= 0) {
        return 0;
    }
    buf[got] = '\0';
    int value = 0;
    if (sscanf(buf, "%d", &value) != 1 || value < 0) {
        return 0;
    }
    if (value > 100) {
        return 100;
    }
    return (unsigned)value;
}

/* Repaint exactly like the validated script: two full-frame writes from
 * offset 0, so page0 holds the frame however the fb window is arranged. */
static int paint_frame(int fd, const unsigned char *buf) {
    for (int pass = 0; pass < 2; pass++) {
        if (lseek(fd, 0, SEEK_SET) < 0) {
            return -1;
        }
        size_t done = 0;
        while (done < FB_BYTES) {
            ssize_t wrote = write(fd, buf + done, FB_BYTES - done);
            if (wrote <= 0) {
                if (wrote < 0 && errno == EINTR) {
                    continue;
                }
                return -1;
            }
            done += (size_t)wrote;
        }
    }
    return 0;
}

static int run_selftest(const char *dir) {
    unsigned char *buf = malloc(FB_BYTES);
    if (buf == NULL) {
        return 2;
    }
    for (unsigned level = 0; level < LEVEL_COUNT; level++) {
        render_frame(level, buf);
        char path[512];
        snprintf(path, sizeof(path), "%s/level_%u.bgra", dir, level);
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd < 0) {
            free(buf);
            return 2;
        }
        size_t done = 0;
        while (done < FB_BYTES) {
            ssize_t wrote = write(fd, buf + done, FB_BYTES - done);
            if (wrote <= 0) {
                close(fd);
                free(buf);
                return 2;
            }
            done += (size_t)wrote;
        }
        close(fd);
    }
    free(buf);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 3 && strcmp(argv[1], "--selftest") == 0) {
        return run_selftest(argv[2]);
    }

    static unsigned char frame[FB_BYTES];
    unsigned last_level = LEVEL_COUNT; /* force the first paint */
    int fb = -1;

    for (;;) {
        unsigned cap = read_capacity();
        /* Same mapping as the script: 0..100 -> 0..5 with integer math. */
        unsigned level = cap * LEVEL_COUNT / 101;
        if (level >= LEVEL_COUNT) {
            level = LEVEL_COUNT - 1;
        }
        if (level != last_level) {
            if (fb < 0) {
                fb = open(FB_PATH, O_WRONLY);
            }
            if (fb >= 0) {
                render_frame(level, frame);
                if (paint_frame(fb, frame) < 0) {
                    log_kmsg("fb0 paint failed; reopening");
                    close(fb);
                    fb = -1;
                }
            }
            last_level = level;
        }
        struct timespec pause = {PAINT_INTERVAL_SECONDS, 0};
        nanosleep(&pause, NULL);
    }
}
