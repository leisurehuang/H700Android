/*
 * ROCOS RECOVERY v2 UI for Anbernic RG35XX-H (Allwinner H700)
 *
 * TWRP-like tile launcher on fbdev + evdev. Keypad navigation only, mouse
 * optional. Actions are launched in the background through /recovery/run.sh
 * so the interface and the live log stay responsive during long writes.
 */

#include "lvgl/lvgl.h"
#include "lv_drivers/display/fbdev.h"
#include "lv_drivers/indev/evdev.h"

#include <linux/input.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <dirent.h>
#include <time.h>
#include <errno.h>

#define DEF_W 640
#define DEF_H 480
#define MAX_GP 16
#define LOG_PATH "/tmp/recovery.log"
#define STATUS_PATH "/tmp/recovery-last"
#define RUNNING_PATH "/tmp/recovery-running"
#define DONE_PATH "/tmp/recovery-done"
#define TILE_COUNT 9
#define LOG_TEXT_MAX 8192

static int gp_fds[MAX_GP];
static int gp_count;
static int gp_key;
static lv_indev_state_t gp_state = LV_INDEV_STATE_REL;
static int log_mode;

static lv_obj_t *main_scr;
static lv_obj_t *log_scr;
static lv_obj_t *status_lbl;
static lv_obj_t *preview_lbl;
static lv_obj_t *log_cont;
static lv_obj_t *log_text_lbl;
static lv_obj_t *main_last_focus;
static lv_group_t *main_group;
static lv_group_t *log_group;
static lv_obj_t *main_tiles[TILE_COUNT];
static int main_tile_count;
static int nav_pending;
static lv_obj_t *confirm_scr;
static lv_obj_t *confirm_title_lbl;
static lv_obj_t *confirm_body_lbl;
static lv_obj_t *confirm_cancel_btn;
static lv_group_t *confirm_group;
static const char *confirm_cmd;
static lv_obj_t *confirm_last_focus;
static lv_indev_t *key_indev;

static int log_active;
static int log_follow = 1;
static int busy;
static uint32_t busy_since;

static char preview_last[512];
static char status_last[192];
static char status_buf[192];
static char log_text_last[LOG_TEXT_MAX];
static char log_buf[LOG_TEXT_MAX];

static int bit_set(int nr, const unsigned char *map)
{
    return (map[nr / 8] >> (nr % 8)) & 1;
}

static void gp_open_all(void)
{
    DIR *d = opendir("/dev/input");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strncmp(de->d_name, "event", 5) != 0) continue;
        char path[64];
        snprintf(path, sizeof(path), "/dev/input/%s", de->d_name);
        int fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        unsigned char keys[(KEY_MAX + 7) / 8];
        memset(keys, 0, sizeof(keys));
        if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0) {
            close(fd);
            continue;
        }
        int pointer = bit_set(BTN_MOUSE, keys) && !bit_set(BTN_SOUTH, keys) &&
                      !bit_set(BTN_TL, keys) && !bit_set(KEY_UP, keys);
        if (pointer) {
            close(fd);
            continue;
        }
        if (gp_count < MAX_GP) gp_fds[gp_count++] = fd;
        else close(fd);
    }
    closedir(d);
}

static int map_key(int code)
{
    if (log_mode) {
        switch (code) {
        case BTN_DPAD_UP:
        case KEY_UP:
            return LV_KEY_UP;
        case BTN_DPAD_DOWN:
        case KEY_DOWN:
            return LV_KEY_DOWN;
        case BTN_DPAD_LEFT:
        case KEY_LEFT:
            return LV_KEY_PREV;
        case BTN_DPAD_RIGHT:
        case KEY_RIGHT:
            return LV_KEY_NEXT;
        case BTN_EAST:
        case BTN_NORTH:
        case KEY_BACK:
        case KEY_ESC:
            return LV_KEY_ESC;
        case BTN_SOUTH:
        case KEY_ENTER:
        case KEY_KPENTER:
            return LV_KEY_ENTER;
        case BTN_TL:
        case BTN_WEST:
            return LV_KEY_PREV;
        case BTN_TR:
        case BTN_Z:
            return LV_KEY_NEXT;
        default:
            return 0;
        }
    }

    switch (code) {
    case BTN_EAST:
    case BTN_NORTH:
    case KEY_BACK:
    case KEY_ESC:
        return LV_KEY_ESC;
    case BTN_SOUTH:
    case KEY_ENTER:
    case KEY_KPENTER:
        return LV_KEY_ENTER;
    case BTN_DPAD_UP:
    case KEY_UP:
        return LV_KEY_UP;
    case BTN_DPAD_DOWN:
    case KEY_DOWN:
        return LV_KEY_DOWN;
    case BTN_DPAD_LEFT:
    case KEY_LEFT:
        return LV_KEY_LEFT;
    case BTN_DPAD_RIGHT:
    case KEY_RIGHT:
        return LV_KEY_RIGHT;
    case BTN_TL:
    case BTN_WEST:
        return LV_KEY_PREV;
    case BTN_TR:
    case BTN_Z:
        return LV_KEY_NEXT;
    case BTN_START:
    case BTN_SELECT:
        return LV_KEY_ENTER;
    default:
        return 0;
    }
}

static int is_dir_key(int k)
{
    return k == LV_KEY_UP || k == LV_KEY_DOWN || k == LV_KEY_LEFT || k == LV_KEY_RIGHT;
}

static void gp_dir(int k, int pressed)
{
    if (!pressed) {
        gp_key = 0;
        gp_state = LV_INDEV_STATE_REL;
        return;
    }
    if (!log_mode && lv_scr_act() == main_scr) {
        nav_pending = k;
        gp_key = 0;
        gp_state = LV_INDEV_STATE_REL;
    } else {
        if (!log_mode)
            k = (k == LV_KEY_LEFT || k == LV_KEY_UP) ? LV_KEY_PREV : LV_KEY_NEXT;
        gp_key = k;
        gp_state = LV_INDEV_STATE_PR;
    }
}

static void gp_read(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
    (void)drv;
    struct input_event in;
    int i;
    for (i = 0; i < gp_count; i++) {
        while (read(gp_fds[i], &in, sizeof(in)) > 0) {
            if (in.type == EV_KEY) {
                int k = map_key(in.code);
                if (k == 0) continue;
                if (is_dir_key(k)) gp_dir(k, in.value != 0);
                else {
                    gp_key = k;
                    gp_state = in.value ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
                }
            } else if (in.type == EV_ABS) {
                if (in.code == ABS_HAT0Y || in.code == ABS_HAT1Y) {
                    if (in.value < 0) gp_dir(LV_KEY_UP, 1);
                    else if (in.value > 0) gp_dir(LV_KEY_DOWN, 1);
                    else gp_dir(LV_KEY_UP, 0);
                } else if (in.code == ABS_HAT0X) {
                    if (in.value < 0) gp_dir(LV_KEY_LEFT, 1);
                    else if (in.value > 0) gp_dir(LV_KEY_RIGHT, 1);
                    else gp_dir(LV_KEY_LEFT, 0);
                }
            }
        }
    }
    data->key = gp_key;
    data->state = gp_state;
}

static uint32_t now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

static int runner_alive(void)
{
    FILE *f = fopen(RUNNING_PATH, "r");
    if (!f) return 0;
    long pid = 0;
    if (fscanf(f, "%ld", &pid) != 1) pid = 0;
    fclose(f);
    if (pid <= 0) return 0;
    char p[32];
    snprintf(p, sizeof(p), "/proc/%ld", pid);
    return access(p, F_OK) == 0;
}

static void set_status(const char *txt)
{
    FILE *f = fopen(STATUS_PATH, "w");
    if (!f) return;
    fputs(txt, f);
    fputc('\n', f);
    fclose(f);
}

static void ui_log(const char *fmt, ...)
{
    FILE *f = fopen(LOG_PATH, "a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    fputs("[ui] ", f);
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);
    fclose(f);
}

/* Read the tail of the log. Returns 1 if the file exists. */
static int read_log_tail(char *buf, size_t cap, long maxbytes)
{
    FILE *f = fopen(LOG_PATH, "r");
    if (!f) {
        buf[0] = 0;
        return 0;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    long start = (sz > maxbytes) ? sz - maxbytes : 0;
    if (start < 0) start = 0;
    fseek(f, start, SEEK_SET);
    size_t n = fread(buf, 1, cap - 1, f);
    fclose(f);
    buf[n] = 0;
    if (start > 0) {
        char *nl = strchr(buf, '\n');
        if (nl) memmove(buf, nl + 1, strlen(nl + 1) + 1);
    }
    return 1;
}

static void last_lines(const char *src, int want, char *out, size_t cap)
{
    const char *ptr[64];
    size_t len[64];
    int cnt = 0;
    const char *p = src;

    while (*p && cnt < 64) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (l > 0 && p[l - 1] == '\r') l--;
        if (l > 0) {
            ptr[cnt] = p;
            len[cnt] = l;
            cnt++;
        }
        if (!e) break;
        p = e + 1;
    }

    int first = cnt - want;
    if (first < 0) first = 0;
    size_t o = 0;
    out[0] = 0;
    for (int i = first; i < cnt; i++) {
        if (o + len[i] + 2 >= cap) break;
        memcpy(out + o, ptr[i], len[i]);
        o += len[i];
        if (i < cnt - 1) out[o++] = '\n';
    }
    out[o] = 0;
}

static void update_status(void)
{
    const char *txt = "READY";
    uint32_t color = 0x8fb4d9;

    if (busy) {
        txt = "WORKING...";
        color = 0xe0a35a;
    } else {
        FILE *f = fopen(STATUS_PATH, "r");
        if (f) {
            if (fgets(status_buf, sizeof(status_buf), f)) {
                size_t l = strlen(status_buf);
                while (l > 0 && (status_buf[l - 1] == '\n' || status_buf[l - 1] == '\r'))
                    status_buf[--l] = 0;
                if (l > 0) txt = status_buf;
            }
            fclose(f);
        }
        if (strstr(txt, "FAIL") || strstr(txt, "failed") || strstr(txt, "cannot") ||
            strstr(txt, "mismatch") || strstr(txt, "not found") || strstr(txt, "no update"))
            color = 0xe07a7a;
        else if (strstr(txt, "done") || strstr(txt, "Done") || strstr(txt, "OK"))
            color = 0x7ed08a;
    }

    if (strcmp(txt, status_last) != 0) {
        strncpy(status_last, txt, sizeof(status_last) - 1);
        status_last[sizeof(status_last) - 1] = 0;
        lv_label_set_text(status_lbl, status_last);
        lv_obj_set_style_text_color(status_lbl, lv_color_hex(color), 0);
    }
}

static void update_preview(void)
{
    char tmp[512];
    char out[512];

    read_log_tail(tmp, sizeof(tmp), 512);
    last_lines(tmp, 2, out, sizeof(out));
    if (!out[0]) strcpy(out, "[recovery] UI ready");

    if (strcmp(out, preview_last) != 0) {
        strncpy(preview_last, out, sizeof(preview_last) - 1);
        preview_last[sizeof(preview_last) - 1] = 0;
        lv_label_set_text(preview_lbl, preview_last);
    }
}

static void update_log_screen(void)
{
    if (!log_active || !log_text_lbl) return;

    read_log_tail(log_buf, sizeof(log_buf), LOG_TEXT_MAX - 1);
    if (!log_buf[0]) strcpy(log_buf, "[recovery] log is empty");

    if (strcmp(log_buf, log_text_last) != 0) {
        strncpy(log_text_last, log_buf, sizeof(log_text_last) - 1);
        log_text_last[sizeof(log_text_last) - 1] = 0;
        lv_label_set_text(log_text_lbl, log_text_last);
        lv_obj_update_layout(log_cont);
        if (log_follow) lv_obj_scroll_to_y(log_cont, LV_COORD_MAX, LV_ANIM_OFF);
    } else if (log_follow) {
        lv_obj_scroll_to_y(log_cont, LV_COORD_MAX, LV_ANIM_OFF);
    }
}

static void tick_cb(lv_timer_t *t)
{
    (void)t;

    if (busy) {
        if (access(DONE_PATH, F_OK) == 0) {
            busy = 0;
            unlink(DONE_PATH);
            ui_log("operation finished");
        } else if (now_ms() - busy_since > 2000 && !runner_alive()) {
            busy = 0;
            unlink(RUNNING_PATH);
            unlink(DONE_PATH);
            set_status("FAILED: runner did not start");
            ui_log("runner exited unexpectedly");
        }
    }

    update_status();
    update_preview();
    update_log_screen();
}

static void start_cmd(const char *cmd)
{
    if (!cmd || !cmd[0]) return;
    if (busy) {
        ui_log("busy, ignored: %s", cmd);
        return;
    }

    unlink(DONE_PATH);
    unlink(RUNNING_PATH);
    busy = 1;
    busy_since = now_ms();
    ui_log("run: %s", cmd);

    char line[1200];
    snprintf(line, sizeof(line), "/recovery/run.sh %s >/dev/null 2>&1 &", cmd);
    system(line);

    update_status();
    update_preview();
    lv_refr_now(NULL);
}

/* Move the tile focus by direction instead of group order, so the 3x3 grid
   behaves like a grid: up/down change rows, left/right change columns. */
static void nav_cb(lv_timer_t *t)
{
    (void)t;
    int k = nav_pending;
    if (k == 0) return;
    nav_pending = 0;
    if (lv_scr_act() != main_scr) return;

    lv_obj_t *cur = lv_group_get_focused(main_group);
    int idx = -1;
    for (int i = 0; i < main_tile_count; i++) {
        if (main_tiles[i] == cur) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return;

    int row = idx / 3;
    int col = idx % 3;
    if (k == LV_KEY_UP) {
        if (row > 0) row--;
    } else if (k == LV_KEY_DOWN) {
        if (row < 2) row++;
    } else if (k == LV_KEY_LEFT) {
        if (col > 0) col--;
    } else if (k == LV_KEY_RIGHT) {
        if (col < 2) col++;
    }
    lv_group_focus_obj(main_tiles[row * 3 + col]);
}

static void open_logs(void)
{    main_last_focus = lv_group_get_focused(main_group);
    log_mode = 1;
    log_active = 1;
    log_follow = 1;
    lv_scr_load(log_scr);
    lv_indev_set_group(key_indev, log_group);
    lv_group_focus_obj(log_cont);
    update_log_screen();
    lv_refr_now(NULL);
}

static void close_logs(void)
{
    log_active = 0;
    log_mode = 0;
    lv_scr_load(main_scr);
    lv_indev_set_group(key_indev, main_group);
    if (main_last_focus) lv_group_focus_obj(main_last_focus);
    update_status();
    update_preview();
    lv_refr_now(NULL);
}

typedef struct {
    const char *icon;
    const char *title;
    const char *sub;
    const char *cmd;
    uint32_t accent;
    int is_logs;
    int confirm;
    const char *confirm_title;
    const char *confirm_text;
} tile_def;

static void open_confirm(const char *cmd, const char *title, const char *text)
{
    if (busy) return;
    confirm_cmd = cmd;
    confirm_last_focus = lv_group_get_focused(main_group);
    lv_label_set_text(confirm_title_lbl, title);
    lv_label_set_text(confirm_body_lbl, text);
    lv_scr_load(confirm_scr);
    lv_indev_set_group(key_indev, confirm_group);
    lv_group_focus_obj(confirm_cancel_btn);
    lv_refr_now(NULL);
}

static void close_confirm(void)
{
    confirm_cmd = NULL;
    lv_scr_load(main_scr);
    lv_indev_set_group(key_indev, main_group);
    if (confirm_last_focus) lv_group_focus_obj(confirm_last_focus);
    update_status();
    update_preview();
    lv_refr_now(NULL);
}

static void on_confirm_yes(lv_event_t *e)
{
    (void)e;
    const char *cmd = confirm_cmd;
    close_confirm();
    start_cmd(cmd);
}

static void on_confirm_no(lv_event_t *e)
{
    (void)e;
    close_confirm();
}

static void confirm_key_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_KEY) return;
    uint32_t key = lv_indev_get_key(lv_indev_get_act());
    if (key == LV_KEY_ESC) close_confirm();
}

static void on_tile_click(lv_event_t *e)
{
    const tile_def *d = (const tile_def *)lv_event_get_user_data(e);
    if (busy) {
        ui_log("busy, ignored: %s", d->title);
        return;
    }
    if (d->is_logs) {
        open_logs();
    } else if (d->confirm) {
        open_confirm(d->cmd, d->confirm_title, d->confirm_text);
    } else {
        start_cmd(d->cmd);
    }
}

static void on_back_click(lv_event_t *e)
{
    (void)e;
    close_logs();
}

static void log_key_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_KEY) return;
    uint32_t key = lv_indev_get_key(lv_indev_get_act());
    if (key == LV_KEY_ESC) {
        close_logs();
    } else if (key == LV_KEY_UP || key == LV_KEY_PREV) {
        log_follow = 0;
    } else if (key == LV_KEY_DOWN || key == LV_KEY_NEXT) {
        if (lv_obj_get_scroll_bottom(log_cont) == 0) log_follow = 1;
    }
}

static void back_key_cb(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_KEY) return;
    uint32_t key = lv_indev_get_key(lv_indev_get_act());
    if (key == LV_KEY_ESC) close_logs();
}

static lv_obj_t *add_tile(lv_obj_t *parent, lv_group_t *group, const tile_def *d,
                          lv_coord_t w, lv_coord_t h,
                          lv_style_t *normal, lv_style_t *focus, lv_style_t *pressed)
{
    lv_obj_t *b = lv_btn_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_add_style(b, normal, 0);
    lv_obj_add_style(b, focus, LV_STATE_FOCUSED);
    lv_obj_add_style(b, pressed, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(b, 4, 0);
    lv_obj_set_style_pad_row(b, 2, 0);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ic = lv_label_create(b);
    lv_label_set_text(ic, d->icon);
    lv_obj_set_style_text_font(ic, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ic, lv_color_hex(d->accent), 0);

    lv_obj_t *ti = lv_label_create(b);
    lv_label_set_text(ti, d->title);
    lv_obj_set_style_text_font(ti, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(ti, lv_color_white(), 0);
    lv_obj_set_style_text_align(ti, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *su = lv_label_create(b);
    lv_label_set_text(su, d->sub);
    lv_obj_set_style_text_font(su, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(su, lv_color_hex(0x9aa7b5), 0);
    lv_obj_set_style_text_align(su, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_add_event_cb(b, on_tile_click, LV_EVENT_CLICKED, (void *)d);

    if (group) lv_group_add_obj(group, b);
    return b;
}

static void build_styles(lv_style_t *tile, lv_style_t *focus, lv_style_t *pressed,
                         lv_style_t *small)
{
    lv_style_init(tile);
    lv_style_set_bg_opa(tile, LV_OPA_COVER);
    lv_style_set_bg_color(tile, lv_color_hex(0x232a33));
    lv_style_set_bg_grad_dir(tile, LV_GRAD_DIR_NONE);
    lv_style_set_radius(tile, 8);
    lv_style_set_border_width(tile, 2);
    lv_style_set_border_color(tile, lv_color_hex(0x3a4552));
    lv_style_set_shadow_width(tile, 0);
    lv_style_set_outline_width(tile, 0);
    lv_style_set_text_color(tile, lv_color_white());

    lv_style_init(focus);
    lv_style_set_bg_opa(focus, LV_OPA_COVER);
    lv_style_set_bg_color(focus, lv_color_hex(0x2f6fa8));
    lv_style_set_bg_grad_dir(focus, LV_GRAD_DIR_NONE);
    lv_style_set_border_width(focus, 3);
    lv_style_set_border_color(focus, lv_color_white());
    lv_style_set_outline_width(focus, 0);
    lv_style_set_shadow_width(focus, 0);
    lv_style_set_text_color(focus, lv_color_white());

    lv_style_init(pressed);
    lv_style_set_bg_opa(pressed, LV_OPA_COVER);
    lv_style_set_bg_color(pressed, lv_color_hex(0x245a88));
    lv_style_set_bg_grad_dir(pressed, LV_GRAD_DIR_NONE);
    lv_style_set_border_width(pressed, 3);
    lv_style_set_border_color(pressed, lv_color_white());
    lv_style_set_outline_width(pressed, 0);
    lv_style_set_shadow_width(pressed, 0);

    lv_style_init(small);
    lv_style_set_text_font(small, &lv_font_montserrat_14);
    lv_style_set_text_color(small, lv_color_hex(0x8fb4d9));
}

int main(int argc, char **argv)
{
    const char *mouse = (argc > 1 && argv[1] && argv[1][0]) ? argv[1] : NULL;

    lv_init();
    fbdev_init();

    uint32_t sw = DEF_W, sh = DEF_H;
    fbdev_get_sizes(&sw, &sh, NULL);
    if (sw < 64 || sh < 64) { sw = DEF_W; sh = DEF_H; }

    static lv_disp_draw_buf_t db;
    static lv_color_t buf[DEF_W * 60];
    lv_disp_draw_buf_init(&db, buf, NULL, DEF_W * 60);

    static lv_disp_drv_t dd;
    lv_disp_drv_init(&dd);
    dd.draw_buf = &db;
    dd.flush_cb = fbdev_flush;
    dd.hor_res = sw;
    dd.ver_res = sh;
    lv_disp_drv_register(&dd);

    if (mouse) {
        evdev_init();
        if (evdev_set_file((char *)mouse)) {
            static lv_indev_drv_t mid;
            lv_indev_drv_init(&mid);
            mid.type = LV_INDEV_TYPE_POINTER;
            mid.read_cb = evdev_read;
            lv_indev_t *mi = lv_indev_drv_register(&mid);
            lv_obj_t *cur = lv_obj_create(lv_layer_sys());
            lv_obj_set_size(cur, 12, 12);
            lv_obj_set_style_radius(cur, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(cur, lv_color_white(), 0);
            lv_obj_set_style_bg_opa(cur, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(cur, 0, 0);
            lv_obj_clear_flag(cur, LV_OBJ_FLAG_CLICKABLE);
            lv_indev_set_cursor(mi, cur);
        }
    }

    main_group = lv_group_create();
    log_group = lv_group_create();
    lv_group_set_wrap(main_group, true);
    lv_group_set_wrap(log_group, true);

    gp_open_all();
    static lv_indev_drv_t kid;
    lv_indev_drv_init(&kid);
    kid.type = LV_INDEV_TYPE_KEYPAD;
    kid.read_cb = gp_read;
    key_indev = lv_indev_drv_register(&kid);
    lv_indev_set_group(key_indev, main_group);

    lv_obj_set_style_bg_color(lv_scr_act(), lv_color_hex(0x0f1115), 0);
    lv_obj_set_style_text_color(lv_scr_act(), lv_color_white(), 0);

    static lv_style_t st_tile, st_focus, st_pressed, st_small;
    build_styles(&st_tile, &st_focus, &st_pressed, &st_small);

    static lv_style_t st_danger, st_danger_focus;
    lv_style_init(&st_danger);
    lv_style_set_bg_opa(&st_danger, LV_OPA_COVER);
    lv_style_set_bg_color(&st_danger, lv_color_hex(0x7d3030));
    lv_style_set_bg_grad_dir(&st_danger, LV_GRAD_DIR_NONE);
    lv_style_set_radius(&st_danger, 6);
    lv_style_set_border_width(&st_danger, 2);
    lv_style_set_border_color(&st_danger, lv_color_hex(0xa05050));
    lv_style_set_shadow_width(&st_danger, 0);
    lv_style_set_outline_width(&st_danger, 0);
    lv_style_set_text_color(&st_danger, lv_color_white());

    lv_style_init(&st_danger_focus);
    lv_style_set_bg_opa(&st_danger_focus, LV_OPA_COVER);
    lv_style_set_bg_color(&st_danger_focus, lv_color_hex(0xb44444));
    lv_style_set_bg_grad_dir(&st_danger_focus, LV_GRAD_DIR_NONE);
    lv_style_set_border_width(&st_danger_focus, 3);
    lv_style_set_border_color(&st_danger_focus, lv_color_white());
    lv_style_set_shadow_width(&st_danger_focus, 0);
    lv_style_set_outline_width(&st_danger_focus, 0);
    lv_style_set_text_color(&st_danger_focus, lv_color_white());

    int header_h = 40;
    int footer_h = 22;
    int preview_h = 48;
    int margin = 10;
    int gap = 8;

    int grid_top = header_h + 6;
    int preview_top = sh - footer_h - preview_h - 4;
    int grid_h = preview_top - 4 - grid_top;
    int tile_w = (sw - 2 * margin - 2 * gap) / 3;
    int tile_h = (grid_h - 2 * gap) / 3;

    /* ---------------- main screen ---------------- */
    main_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(main_scr, lv_color_hex(0x0f1115), 0);
    lv_obj_set_style_text_color(main_scr, lv_color_white(), 0);

    lv_obj_t *hdr = lv_obj_create(main_scr);
    lv_obj_set_size(hdr, sw, header_h);
    lv_obj_align(hdr, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(hdr, 0, 0);
    lv_obj_set_style_bg_color(hdr, lv_color_hex(0x181c22), 0);
    lv_obj_set_style_bg_opa(hdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_side(hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(hdr, lv_color_hex(0x2f6fa8), 0);
    lv_obj_set_style_pad_all(hdr, 0, 0);
    lv_obj_clear_flag(hdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *title = lv_label_create(hdr);
    lv_label_set_text(title, "ROCOS RECOVERY");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(title, lv_color_white(), 0);
    lv_obj_align(title, LV_ALIGN_LEFT_MID, 12, 0);

    status_lbl = lv_label_create(hdr);
    lv_label_set_text(status_lbl, "READY");
    lv_label_set_long_mode(status_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_width(status_lbl, sw - 260);
    lv_obj_set_style_text_font(status_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(status_lbl, lv_color_hex(0x8fb4d9), 0);
    lv_obj_set_style_text_align(status_lbl, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(status_lbl, LV_ALIGN_RIGHT_MID, -12, 0);

    lv_obj_t *grid = lv_obj_create(main_scr);
    lv_obj_set_size(grid, sw - 2 * margin, grid_h);
    lv_obj_align(grid, LV_ALIGN_TOP_MID, 0, grid_top);
    lv_obj_set_style_bg_opa(grid, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(grid, 0, 0);
    lv_obj_set_style_pad_all(grid, 0, 0);
    lv_obj_set_style_pad_row(grid, gap, 0);
    lv_obj_set_style_pad_column(grid, gap, 0);
    lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

    static const tile_def tiles[TILE_COUNT] = {
        { LV_SYMBOL_DOWNLOAD, "UPDATE",     "system + vendor", "/recovery/install-update.sh", 0x7ed08a, 0, 1,
          "FLASH UPDATE?",
          "Write system (p5) and vendor (p6)\nfrom the update package on the SD card?\n\nThis replaces the installed system." },
        { LV_SYMBOL_SAVE,     "BACKUP",     "TF1 to TF2",      "/recovery/backup.sh",        0x7fb2e5, 0, 0, NULL, NULL },
        { LV_SYMBOL_UPLOAD,   "RESTORE",    "from TF2",        "/recovery/restore.sh",       0xe0a35a, 0, 1,
          "RESTORE CARD?",
          "Write restore.img.gz over the whole\nSD card?\n\nAll partitions will be erased." },
        { LV_SYMBOL_DRIVE,    "FLASH",      "card image",      "/recovery/flash.sh",         0xe0a35a, 0, 1,
          "FLASH CARD IMAGE?",
          "Write card.img(.gz) over the whole\nSD card?\n\nAll partitions will be erased." },
        { LV_SYMBOL_USB,      "USB",        "mass storage",    "/recovery/ums.sh",           0x7fb2e5, 0, 0, NULL, NULL },
        { LV_SYMBOL_LIST,     "LOGS",       "view activity",   NULL,                         0x7fb2e5, 1, 0, NULL, NULL },
        { LV_SYMBOL_REFRESH,  "REBOOT",     "to Android",      "reboot -f",                  0x7ed08a, 0, 0, NULL, NULL },
        { LV_SYMBOL_SETTINGS, "BOOTLOADER", "fastboot mode",   "/recovery/bin/reboot2 bootloader", 0x9aa7b5, 0, 0, NULL, NULL },
        { LV_SYMBOL_POWER,    "POWER OFF",  "shutdown",        "/recovery/poweroff.sh",      0xe07a7a, 0, 0, NULL, NULL },
    };

    lv_obj_t *first_tile = NULL;
    for (int i = 0; i < TILE_COUNT; i++) {
        lv_obj_t *t = add_tile(grid, main_group, &tiles[i], tile_w, tile_h,
                               &st_tile, &st_focus, &st_pressed);
        main_tiles[i] = t;
        main_tile_count = i + 1;
        if (!first_tile) first_tile = t;
    }
    if (first_tile) lv_group_focus_obj(first_tile);

    lv_obj_t *preview = lv_obj_create(main_scr);
    lv_obj_set_size(preview, sw - 20, preview_h);
    lv_obj_align(preview, LV_ALIGN_TOP_MID, 0, preview_top);
    lv_obj_set_style_radius(preview, 4, 0);
    lv_obj_set_style_bg_color(preview, lv_color_hex(0x12161b), 0);
    lv_obj_set_style_bg_opa(preview, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(preview, 1, 0);
    lv_obj_set_style_border_color(preview, lv_color_hex(0x2a333d), 0);
    lv_obj_set_style_pad_all(preview, 0, 0);
    lv_obj_clear_flag(preview, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *plog = lv_label_create(preview);
    lv_label_set_text(plog, "LOG");
    lv_obj_set_style_text_font(plog, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(plog, lv_color_hex(0x5f7183), 0);
    lv_obj_align(plog, LV_ALIGN_TOP_RIGHT, -8, 4);

    preview_lbl = lv_label_create(preview);
    lv_label_set_long_mode(preview_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(preview_lbl, sw - 70);
    lv_obj_set_height(preview_lbl, preview_h - 6);
    lv_obj_set_style_text_font(preview_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(preview_lbl, lv_color_hex(0xb8c4d0), 0);
    lv_obj_align(preview_lbl, LV_ALIGN_TOP_LEFT, 8, 4);
    lv_label_set_text(preview_lbl, "[recovery] UI ready");
    strcpy(preview_last, "[recovery] UI ready");

    lv_obj_t *footer = lv_label_create(main_scr);
    lv_label_set_text(footer, "ROCOS RECOVERY v2 by gtr85566-coder");
    lv_obj_set_style_text_font(footer, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(footer, lv_color_hex(0x7f93a8), 0);
    lv_obj_set_width(footer, sw);
    lv_obj_set_style_text_align(footer, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -3);

    /* ---------------- log screen ---------------- */
    log_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(log_scr, lv_color_hex(0x0f1115), 0);
    lv_obj_set_style_text_color(log_scr, lv_color_white(), 0);

    lv_obj_t *lhdr = lv_obj_create(log_scr);
    lv_obj_set_size(lhdr, sw, 40);
    lv_obj_align(lhdr, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(lhdr, 0, 0);
    lv_obj_set_style_bg_color(lhdr, lv_color_hex(0x181c22), 0);
    lv_obj_set_style_bg_opa(lhdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(lhdr, 1, 0);
    lv_obj_set_style_border_side(lhdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(lhdr, lv_color_hex(0x2f6fa8), 0);
    lv_obj_set_style_pad_all(lhdr, 0, 0);
    lv_obj_clear_flag(lhdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ltitle = lv_label_create(lhdr);
    lv_label_set_text(ltitle, "RECOVERY LOG");
    lv_obj_set_style_text_font(ltitle, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ltitle, lv_color_white(), 0);
    lv_obj_align(ltitle, LV_ALIGN_LEFT_MID, 12, 0);

    lv_obj_t *lhint = lv_label_create(lhdr);
    lv_label_set_text(lhint, "D-PAD: scroll   B: back");
    lv_obj_set_style_text_font(lhint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lhint, lv_color_hex(0x7f93a8), 0);
    lv_obj_align(lhint, LV_ALIGN_RIGHT_MID, -100, 0);

    lv_obj_t *back = lv_btn_create(lhdr);
    lv_obj_set_size(back, 78, 28);
    lv_obj_align(back, LV_ALIGN_RIGHT_MID, -8, 0);
    lv_obj_add_style(back, &st_tile, 0);
    lv_obj_add_style(back, &st_focus, LV_STATE_FOCUSED);
    lv_obj_add_style(back, &st_pressed, LV_STATE_PRESSED);
    lv_obj_set_style_radius(back, 4, 0);
    lv_obj_clear_flag(back, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(back, on_back_click, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(back, back_key_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(log_group, back);

    lv_obj_t *bl = lv_label_create(back);
    lv_label_set_text(bl, "BACK");
    lv_obj_set_style_text_font(bl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(bl, lv_color_white(), 0);
    lv_obj_center(bl);

    log_cont = lv_obj_create(log_scr);
    lv_obj_set_size(log_cont, sw - 20, sh - 40 - 26);
    lv_obj_align(log_cont, LV_ALIGN_TOP_MID, 0, 44);
    lv_obj_set_style_radius(log_cont, 6, 0);
    lv_obj_set_style_bg_color(log_cont, lv_color_hex(0x12161b), 0);
    lv_obj_set_style_bg_opa(log_cont, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(log_cont, 1, 0);
    lv_obj_set_style_border_color(log_cont, lv_color_hex(0x2a333d), 0);
    lv_obj_set_style_pad_all(log_cont, 8, 0);
    lv_obj_set_scrollbar_mode(log_cont, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_add_event_cb(log_cont, log_key_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(log_group, log_cont);

    log_text_lbl = lv_label_create(log_cont);
    lv_label_set_long_mode(log_text_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(log_text_lbl, sw - 40);
    lv_obj_set_height(log_text_lbl, LV_SIZE_CONTENT);
    lv_obj_set_style_text_font(log_text_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(log_text_lbl, lv_color_hex(0xc8d2dc), 0);
    lv_obj_set_style_text_line_space(log_text_lbl, 1, 0);
    lv_label_set_text(log_text_lbl, "[recovery] log is empty");
    strcpy(log_text_last, "[recovery] log is empty");

    lv_obj_t *lfoot = lv_label_create(log_scr);
    lv_label_set_text(lfoot, "D-PAD scroll   L1/R1 back button   B return");
    lv_obj_set_style_text_font(lfoot, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(lfoot, lv_color_hex(0x5f7183), 0);
    lv_obj_set_width(lfoot, sw);
    lv_obj_set_style_text_align(lfoot, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(lfoot, LV_ALIGN_BOTTOM_MID, 0, -4);

    /* ---------------- confirm screen ---------------- */
    confirm_scr = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(confirm_scr, lv_color_hex(0x0f1115), 0);
    lv_obj_set_style_text_color(confirm_scr, lv_color_white(), 0);

    confirm_group = lv_group_create();
    lv_group_set_wrap(confirm_group, true);

    lv_obj_t *chdr = lv_obj_create(confirm_scr);
    lv_obj_set_size(chdr, sw, 40);
    lv_obj_align(chdr, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_radius(chdr, 0, 0);
    lv_obj_set_style_bg_color(chdr, lv_color_hex(0x181c22), 0);
    lv_obj_set_style_bg_opa(chdr, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chdr, 1, 0);
    lv_obj_set_style_border_side(chdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_color(chdr, lv_color_hex(0x2f6fa8), 0);
    lv_obj_set_style_pad_all(chdr, 0, 0);
    lv_obj_clear_flag(chdr, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *ctitle = lv_label_create(chdr);
    lv_label_set_text(ctitle, "CONFIRM ACTION");
    lv_obj_set_style_text_font(ctitle, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(ctitle, lv_color_white(), 0);
    lv_obj_align(ctitle, LV_ALIGN_LEFT_MID, 12, 0);

    lv_obj_t *panel = lv_obj_create(confirm_scr);
    lv_obj_set_size(panel, 540, 250);
    lv_obj_center(panel);
    lv_obj_set_style_radius(panel, 10, 0);
    lv_obj_set_style_bg_color(panel, lv_color_hex(0x181c22), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(panel, 2, 0);
    lv_obj_set_style_border_color(panel, lv_color_hex(0x2f6fa8), 0);
    lv_obj_set_style_pad_all(panel, 0, 0);
    lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);

    confirm_title_lbl = lv_label_create(panel);
    lv_label_set_text(confirm_title_lbl, "CONFIRM?");
    lv_obj_set_style_text_font(confirm_title_lbl, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(confirm_title_lbl, lv_color_white(), 0);
    lv_obj_align(confirm_title_lbl, LV_ALIGN_TOP_MID, 0, 12);

    confirm_body_lbl = lv_label_create(panel);
    lv_label_set_text(confirm_body_lbl, "");
    lv_label_set_long_mode(confirm_body_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(confirm_body_lbl, 500);
    lv_obj_set_style_text_font(confirm_body_lbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(confirm_body_lbl, lv_color_hex(0xb8c4d0), 0);
    lv_obj_set_style_text_align(confirm_body_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(confirm_body_lbl, LV_ALIGN_TOP_MID, 0, 46);

    confirm_cancel_btn = lv_btn_create(panel);
    lv_obj_set_size(confirm_cancel_btn, 170, 44);
    lv_obj_align(confirm_cancel_btn, LV_ALIGN_BOTTOM_LEFT, 24, -16);
    lv_obj_add_style(confirm_cancel_btn, &st_tile, 0);
    lv_obj_add_style(confirm_cancel_btn, &st_focus, LV_STATE_FOCUSED);
    lv_obj_add_style(confirm_cancel_btn, &st_pressed, LV_STATE_PRESSED);
    lv_obj_set_style_radius(confirm_cancel_btn, 6, 0);
    lv_obj_clear_flag(confirm_cancel_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(confirm_cancel_btn, on_confirm_no, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(confirm_cancel_btn, confirm_key_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(confirm_group, confirm_cancel_btn);

    lv_obj_t *cl = lv_label_create(confirm_cancel_btn);
    lv_label_set_text(cl, "CANCEL");
    lv_obj_set_style_text_font(cl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(cl, lv_color_white(), 0);
    lv_obj_center(cl);

    lv_obj_t *start_btn = lv_btn_create(panel);
    lv_obj_set_size(start_btn, 170, 44);
    lv_obj_align(start_btn, LV_ALIGN_BOTTOM_RIGHT, -24, -16);
    lv_obj_add_style(start_btn, &st_danger, 0);
    lv_obj_add_style(start_btn, &st_danger_focus, LV_STATE_FOCUSED);
    lv_obj_add_style(start_btn, &st_danger_focus, LV_STATE_PRESSED);
    lv_obj_set_style_radius(start_btn, 6, 0);
    lv_obj_clear_flag(start_btn, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(start_btn, on_confirm_yes, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(start_btn, confirm_key_cb, LV_EVENT_KEY, NULL);
    lv_group_add_obj(confirm_group, start_btn);

    lv_obj_t *sl = lv_label_create(start_btn);
    lv_label_set_text(sl, "START");
    lv_obj_set_style_text_font(sl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(sl, lv_color_white(), 0);
    lv_obj_center(sl);

    lv_scr_load(main_scr);
    lv_indev_set_group(key_indev, main_group);

    lv_timer_create(tick_cb, 500, NULL);
    lv_timer_create(nav_cb, 20, NULL);
    update_status();
    update_preview();

    uint32_t prev = now_ms();
    while (1) {
        uint32_t n = now_ms();
        lv_tick_inc(n - prev);
        prev = n;
        lv_timer_handler();
        usleep(5000);
    }
    return 0;
}
