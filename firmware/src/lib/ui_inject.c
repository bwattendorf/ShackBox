/* Inputs as if from the panel: see ui_inject.h. Moved out of app/ui_cmd.c
 * unchanged (2026-12-24, beta.4 batch 0), so that the card apps' kit takes
 * the same words. */
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "dials.h"
#include "keys.h"
#include "lib.h"
#include "remote.h"
#include "ui_inject.h"

/* the remote and the Wi-Fi task put, the gui task takes */
static struct input_event inject[UI_INJECT_N];
static volatile unsigned inject_in, inject_out;

void ui_inject_put(int type, int id, int value, int x, int y)
{
    taskENTER_CRITICAL();               /* two tasks put */
    if (inject_in - inject_out < UI_INJECT_N) {     /* full: the gui task is not taking them */
        inject[inject_in % UI_INJECT_N] = (struct input_event){ type, id, value, x, y, 0 };
        __asm__ volatile("" ::: "memory");  /* the event in place before the count */
        inject_in++;
    }
    taskEXIT_CRITICAL();
}

int ui_inject_get(struct input_event *e)
{
    if (inject_out == inject_in)
        return 0;
    *e = inject[inject_out % UI_INJECT_N];
    __asm__ volatile("" ::: "memory");
    inject_out++;
    return 1;
}

int ui_inject_same_name(const char *typed, const char *name)
{
    for (; *typed && *name; typed++, name++) {
        char a = *typed == '_' ? ' ' : *typed, b = *name;

        if (a >= 'a' && a <= 'z')
            a -= 32;
        if (b >= 'a' && b <= 'z')
            b -= 32;
        if (a != b)
            return 0;
    }
    return !*typed && !*name;
}

int ui_inject_key(const char *name, int down)
{
    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++)
        if (ui_inject_same_name(name, key_name(k))) {
            ui_inject_put(INPUT_KEY, k, down, 0, 0);
            return 1;
        }
    return 0;
}

int ui_inject_cmd(int argc, char **argv)
{
    int ok1, ok2;

    if (argc < 1)
        return 0;
    if (same_text(argv[0], "touch") && (argc == 3 || argc == 4)) {
        uint32_t x = parse_number(argv[1], 10, &ok1), y = parse_number(argv[2], 10, &ok2);
        uint32_t ms = argc == 4 ? parse_number(argv[3], 10, &ok1) : 0;

        if (!ok1 || !ok2 || x >= LCD_W || y >= LCD_H || ms > 5000)
            return 0;
        ui_inject_put(INPUT_TOUCH, TOUCH_DOWN, 0, x, y);
        if (ms)
            vTaskDelay(pdMS_TO_TICKS(ms));
        ui_inject_put(INPUT_TOUCH, TOUCH_UP, 0, x, y);
        return 1;
    }
    if (same_text(argv[0], "key") && (argc == 2 || argc == 3)) {
        uint32_t ms = argc == 3 ? parse_number(argv[2], 10, &ok1) : 0;

        if (argc == 3 && (!ok1 || ms > 5000))
            return 0;
        if (!ui_inject_key(argv[1], 1))
            return 0;
        if (ms)
            vTaskDelay(pdMS_TO_TICKS(ms));
        return ui_inject_key(argv[1], 0);
    }
    if (same_text(argv[0], "dial") && argc == 3) {
        int n = (int)parse_number(argv[2][0] == '-' ? argv[2] + 1 : argv[2], 10, &ok1);

        for (int d = 0; d < DIAL_COUNT; d++)
            if (ok1 && ui_inject_same_name(argv[1], dial_name(d))) {
                ui_inject_put(INPUT_DIAL, d, argv[2][0] == '-' ? -n : n, 0, 0);
                return 1;
            }
        return 0;
    }
    return 0;
}

int ui_remote_input(char *line)
{
    static const char *const how[] = { "down", "move", "up" };
    static const int ids[] = { TOUCH_DOWN, TOUCH_MOVE, TOUCH_UP };
    char *argv[4];
    int argc = 0;

    for (char *p = line; *p && argc < 4; ) {
        while (*p == ' ')
            *p++ = 0;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ')
            p++;
    }
    if (argc == 4 && same_text(argv[0], "touch")) {
        int ok1, ok2;
        uint32_t x = parse_number(argv[2], 10, &ok1), y = parse_number(argv[3], 10, &ok2);

        if (!ok1 || !ok2 || x >= LCD_W || y >= LCD_H)
            return 0;
        for (int i = 0; i < 3; i++)
            if (same_text(argv[1], how[i])) {
                ui_inject_put(INPUT_TOUCH, ids[i], 0, x, y);
                return 1;
            }
        return 0;
    }
    return argc && ((same_text(argv[0], "key") && argc == 2) || same_text(argv[0], "dial")) &&
           ui_inject_cmd(argc, argv);
}
