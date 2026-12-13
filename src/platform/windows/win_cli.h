/*
 * win_cli.h
 *
 * Typed requests for the local instance. No command strings cross the window boundary.
 */

#pragma once
#include "win_platform.h"

#define WM_CLI_RESULT (WM_APP + 72)
int win_cli_parse(void);
int win_cli_forward(HWND daemon);
int win_cli_start(win_context_t *win);
bool win_cli_finished(win_context_t *win);
int win_cli_exit_code(void);
LRESULT win_cli_receive(win_context_t *win, const COPYDATASTRUCT *data);
LRESULT win_cli_result(DWORD pid);
