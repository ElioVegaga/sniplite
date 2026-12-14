/*
 * win_cli.h
 *
 * Typed requests for the local instance. No command strings cross the window boundary.
 */

#pragma once
#include "win_platform.h"

#define TIMER_LAUNCH 1753
bool win_cli_server(win_context_t *win, const char *arg);
HWND win_cli_find(bool wait);
int win_cli_run(void);
DWORD win_update_cli(bool install, char tag[24], bool *done);
bool win_cli_finished(win_context_t *win);
void win_cli_capture_mode(bool fast);
const char *win_capture_backend(void);
unsigned win_cli_hotkeys(bool apply, bool *released);
LRESULT win_cli_receive(win_context_t *win, HWND caller, const COPYDATASTRUCT *data);
