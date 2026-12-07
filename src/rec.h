/* Recording: DXGI desktop duplication -> NV12 -> Media Foundation H.264/MP4 or WMV9/ASF.
 * The overlay starts `--record` when the user asks for a recording; --record-test
 * is the same path without a window, for measuring and for tests. */
#pragma once
#include "common.h"

#define REC_CLASS L"sniplite.recorder"
#define REC_STATE_PROP L"sniplite.recording.state"
#define WM_APP_REC_CHANGED (WM_APP + 10) /* recorder -> its daemon: refresh an open tray menu */
#define REC_WM_CONTROL (WM_APP + 31)    /* daemon -> recorder: an explicit action */
#define REC_WM_BORDER (WM_APP + 32)     /* daemon -> recorder: show or hide its outline */
enum { REC_IDLE, REC_RUNNING, REC_ON_PAUSE };
enum { REC_CTL_PAUSE, REC_CTL_RESUME, REC_CTL_END };

typedef struct {
    WCHAR path[2 * MAX_PATH + 38]; /* final location, including a retained temporary file */
} RecOutput;

int rec_test_main(int argc, WCHAR **argv); /* sniplite.exe --record-test x y w h seconds out.mp4 */
int rec_main(int argc, WCHAR **argv);      /* --record x y w h file [stop output [daemon [fps quality kbps [border]]]] */
