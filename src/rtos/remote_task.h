/* The remote task of FreeRTOS programs (remote_task.c). */
#ifndef REMOTE_TASK_H
#define REMOTE_TASK_H

/* more commands for the console (@cmds stays), and @started (or 0), run
 * in the remote task once the card is open; before remote_task_start() */
struct remote_command;
void remote_task_extend(const struct remote_command *cmds, int n, void (*started)(void));

/* @poll (or 0) runs in the remote task, the card's owner, every turn of its
 * loop: work of the program's own with the card; before remote_task_start() */
void remote_task_poll(void (*poll)(void));

/* the task, at priority 1; @banner on the port, @more_info (or 0) adds to
 * "info". Before vTaskStartScheduler(). */
void remote_task_start(const char *banner, void (*more_info)(void));

/* the last thing remote access did, for the program's screen: returns
 * enum remote_event + 1, 0 if nothing new since the last call */
int remote_note(char *text, int size);

/* Restart the program, as the console's "restart" (the settings saved,
 * the modules told, then BOOT.BIN starts APP.BIN again), from any task:
 * the remote task does it once the card is free. Returns at once. */
void remote_task_restart(void);
/* the remote task: the settings saved and the program's work stopped, as
 * "restart", then BOOT.BIN, which starts the app \IC-705\APPS\@file
 * (app/apps.h, docs/APPS.md); returns only if BOOT.BIN cannot be loaded */
void remote_task_run_app(const char *file);

/* the program provides it: switch off, from any task ("off") */
void __attribute__((noreturn)) app_switch_off(void);

/* the program provides it: its own modules stopped before BOOT.BIN starts
 * again ("boot", "restart"), in the remote task */
void app_leaving(void);

#endif
