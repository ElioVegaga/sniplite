/*
 * macos_cli.m
 *
 * A local client owns its reply socket until the requested action finishes.
 * The UI thread never waits for a client, and a second request can query
 * status while an interactive capture or update is still in progress.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef SNIP_CLI_SOCKET
#define SNIP_CLI_SOCKET "sniplite.sock"
#endif

enum { CLI_START = 1, CLI_STATUS, CLI_QUIT, CLI_SETTINGS, CLI_PIN, CLI_PICK, CLI_OCR, CLI_UPDATE, CLI_CAPTURE };
enum { CLI_FULL = 1, CLI_REGION = 2, CLI_CLIP = 4, CLI_AS_PIN = 8, CLI_WAIT = 16,
       CLI_ONCE = 32, CLI_COPY = 64, CLI_INSTALL = 128 };
enum { CLI_FAILED = 1, CLI_USAGE = 2, CLI_ABSENT = 3, CLI_EMPTY = 4, CLI_HOTKEY = 5, CLI_CANCEL = 6 };
typedef struct {
    uint32_t version;
    unsigned char verb, flags, page, json;
    snip_rect_t rect;
    char keys[SNIP_HOTKEY_COUNT][32];
    char path[PATH_MAX];
} cli_request_t;

static bool cli_daemon, cli_once;
static int cli_listener = -1;
static macos_context_t *cli_host;
static cli_request_t cli_pending;
static int cli_waiter = -1;
static NSString *cli_saved;
static double cli_begin;

static bool cli_eq(const char *a, const char *b) {
    return !strcasecmp(a, b);
}

static int cli_format(const char *path) {
    const char *p = strrchr(path, '.');
    if (p && cli_eq(p, ".png")) return SNIP_FORMAT_PNG;
    if (p && (cli_eq(p, ".jpg") || cli_eq(p, ".jpeg"))) return SNIP_FORMAT_JPEG;
    if (p && cli_eq(p, ".bmp")) return SNIP_FORMAT_BMP;
    return -1;
}

static bool cli_rect(const char *p, snip_rect_t *rect) {
    int v[4];
    for (int i = 0; i < 4; ++i) {
        char *end;
        long n = strtol(p, &end, 10);
        if (p == end || *end != (i < 3 ? ',' : 0) || n < -1000000 || n > 1000000) return false;
        v[i] = (int)n;
        p = end + 1;
    }
    *rect = (snip_rect_t){v[0], v[1], v[0]+v[2], v[1]+v[3]};
    return v[2] > 0 && v[3] > 0;
}

static bool cli_parse(int argc, const char **av, cli_request_t *r) {
    static const char *verbs[] = {"start", "status", "quit", "settings", "pin", "pick", "ocr", "update", "capture"};
    static const char *pages[] = {"general", "capture", "pin", "record", "picker", "ocr", "hotkeys",
                                  "permissions", "update", "about", "ocr-install"};
    static const char *keys[] = {"--hotkey", "--copy-hotkey", "--quick-hotkey", "--pin-hotkey", "--toggle-hotkey",
                                 "--pick-hotkey", "--record-hotkey", "--ocr-hotkey", "--ocr-copy-hotkey",
                                 "--long-hotkey", "--window-hotkey"};
    for (int i = 0; i < 9; ++i) if (cli_eq(av[1], verbs[i])) r->verb = i + 1;
    if (cli_eq(av[1], "exit")) r->verb = CLI_QUIT;
    if (cli_eq(av[1], "--settings")) r->verb = CLI_SETTINGS;
    bool bare = !r->verb && av[1][0] == '-';
    if (bare) r->verb = CLI_START;
    if (!r->verb) return false;
    bool have_page = false;
    for (int i = bare ? 1 : 2; i < argc; ++i) {
        const char *p = av[i];
        if (cli_eq(p, "--json")) continue;
        if (r->verb == CLI_START) {
            unsigned j = 0;
            while (j < SNIP_HOTKEY_COUNT && !cli_eq(p, keys[j])) ++j;
            if (j == SNIP_HOTKEY_COUNT || ++i == argc || !*av[i] ||
                strlcpy(r->keys[j], av[i], sizeof(r->keys[j])) >= sizeof(r->keys[j])) return false;
        } else if (r->verb == CLI_SETTINGS && !have_page) {
            unsigned j = 0;
            if (!cli_eq(p, "advanced")) while (j < 11 && !cli_eq(p, pages[j])) ++j;
            if (j >= 11) return false;
            r->page = j;
            have_page = true;
        } else if (r->verb == CLI_OCR && cli_eq(p, "--copy")) r->flags |= CLI_COPY;
        else if (r->verb == CLI_UPDATE && cli_eq(p, "--install")) r->flags |= CLI_INSTALL;
        else if (r->verb == CLI_CAPTURE || r->verb == CLI_PIN) {
            if (r->verb == CLI_PIN || cli_eq(p, "--out")) {
                if (r->verb == CLI_CAPTURE && ++i == argc) return false;
                if (*r->path || !*av[i] || !strncmp(av[i], "--", 2)) return false;
                NSString *path = [NSString stringWithUTF8String:av[i]];
                if (!path) return false;
                NSURL *url = [NSURL fileURLWithPath:path].absoluteURL;
                if (![url getFileSystemRepresentation:r->path maxLength:sizeof(r->path)]) return false;
                if (r->verb == CLI_CAPTURE && !url.hasDirectoryPath && cli_format(r->path) < 0) return false;
            } else if (cli_eq(p, "--clip")) r->flags |= CLI_CLIP;
            else if (cli_eq(p, "--pin")) r->flags |= CLI_AS_PIN;
            else if (cli_eq(p, "--wait")) r->flags |= CLI_WAIT;
            else if (cli_eq(p, "--once")) r->flags |= CLI_ONCE;
            else if (cli_eq(p, "--full")) r->flags |= CLI_FULL;
            else if (cli_eq(p, "--rect") && ++i < argc && !(r->flags & CLI_REGION)) {
                if (!cli_rect(av[i], &r->rect)) return false;
                r->flags |= CLI_REGION;
            } else return false;
        } else return false;
    }
    if ((r->flags & CLI_FULL) && (r->flags & CLI_REGION)) return false;
    if (r->verb == CLI_CAPTURE && !*r->path && !(r->flags & CLI_AS_PIN)) r->flags |= CLI_CLIP;
    return true;
}

static int cli_report(const cli_request_t *r, int code, const char *json) {
    if (r->json) {
        if (json && *json) puts(json);
        else if (code == CLI_USAGE) puts("{\"ok\":false,\"error\":\"invalid arguments\"}");
        else if (code == CLI_ABSENT) puts("{\"running\":false}");
        else puts(code ? "{\"ok\":false}" : "{\"ok\":true}");
    } else if (code == CLI_ABSENT) puts("not running");
    else if (code) fprintf(stderr, "%s\n", code == CLI_USAGE ? "Invalid arguments. Run sniplite --help." :
                           code == CLI_CANCEL ? "Cancelled." : "Command failed.");
    else if (r->verb == CLI_STATUS || r->verb == CLI_START) puts("running");
    else if (json && *json) puts(json);
    return code;
}

static void cli_idle(void) {
    /* Window cleanup and a following pin, recording or OCR panel can be
     * part of the same event. Decide only after that event returns. */
    static bool scheduled;
    if (!cli_once || scheduled) return;
    scheduled = true;
    dispatch_async(dispatch_get_main_queue(), ^{
        scheduled = false;
        if (!cli_once || cli_pending.verb || cli_host->capture_pending || snip_core_is_capturing() ||
            macos_record_state() || macos_long_active() || macos_dialog_active() ||
            [(__bridge NSArray *)cli_host->pin_windows count]) return;
        for (NSWindow *win in NSApp.windows) if (win.visible) return;
        if (macos_ocr_active() || macos_update_active()) {
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC / 2), dispatch_get_main_queue(), ^{ cli_idle(); });
            return;
        }
        [NSApp terminate:nil];
    });
}

static void cli_reply(int fd, uint8_t code, NSDictionary *result) {
    if (fd >= 0) {
        NSData *bytes = result ? [NSJSONSerialization dataWithJSONObject:result options:0 error:nil] : nil;
        if (send(fd, &code, 1, 0) == 1 && bytes.length) send(fd, bytes.bytes, bytes.length, 0);
        close(fd);
    }
}

static NSString *cli_version(void) {
    const char *v = snip_core_version(), *space = strchr(v, ' ');
    return @(space ? space + 1 : v);
}

static NSDictionary *cli_status(void) {
    static const char *names[] = {"capture", "copy", "quick", "pin", "toggle_pins", "picker", "record",
                                  "ocr", "ocr_copy", "long", "window"};
    NSMutableDictionary *keys = [NSMutableDictionary dictionary];
    bool released = g_hotkeys_disabled || g_yielding || snip_core_is_capturing() || cli_once ||
                    snip_core_prefs_recording_key();
    for (unsigned i = 0; i < SNIP_HOTKEY_COUNT; ++i) {
        char label[32] = {0};
        if (!cli_once) snip_core_hotkey_label(i, label);
        bool ok = released || !g_bindings[i].key || g_hotkeys[i] != NULL;
        keys[@(names[i])] = @{@"key":*label ? @(label) : @"none", @"ok":@(ok)};
    }
    macos_timing_t t = cli_host->last;
    id timing = NSNull.null;
    if (t.painted) timing = @{@"total_ms":@((t.painted - t.start) * 1000), @"grab_ms":@((t.grab - t.start) * 1000),
                              @"windows_ms":@((t.ready - t.grab) * 1000), @"focus_ms":@((t.focused - t.ready) * 1000),
                              @"paint_ms":@((t.painted - t.focused) * 1000)};
    return @{@"running":@YES, @"version":cli_version(), @"pid":@(getpid()), @"backend":@"ScreenCaptureKit",
             @"capturing":@((bool)(snip_core_is_capturing() || cli_pending.verb || macos_long_active() ||
                                    cli_host->capture_pending)), @"hotkeys":keys,
             @"pins":@([(__bridge NSArray *)cli_host->pin_windows count]), @"hotkeys_released":@(released),
             @"last_capture":timing, @"recording":@(macos_record_state())};
}

void macos_cli_saved(NSString *file) {
    if (cli_pending.verb) cli_saved = file;
}

static bool cli_crop(snip_rect_t *r) {
    snip_rect_t desktop = {0}, layout[SNIP_MAX_DISPLAYS];
    int count = macos_desktop_layout(NSScreen.screens, layout);
    for (int i = 0; i < count; ++i) {
        snip_rect_t b = layout[i];
        desktop.left = MIN(desktop.left, b.left);
        desktop.top = MIN(desktop.top, b.top);
        desktop.right = MAX(desktop.right, b.right);
        desktop.bottom = MAX(desktop.bottom, b.bottom);
    }
    r->left = MAX(r->left, desktop.left);
    r->top = MAX(r->top, desktop.top);
    r->right = MIN(r->right, desktop.right);
    r->bottom = MIN(r->bottom, desktop.bottom);
    return r->left < r->right && r->top < r->bottom;
}

/* Publish only a complete file. A second writer may claim the requested
 * name while ImageIO runs, so the final rename must itself be exclusive. */
static NSString *cli_save_image(const char *name, const uint32_t *px, int w, int h,
                                const uint8_t *png, size_t length) {
    NSString *path = @(name);
    BOOL folder = NO;
    if ([NSFileManager.defaultManager fileExistsAtPath:path isDirectory:&folder] && !folder) return nil;
    int fmt = folder ? SNIP_FORMAT_PNG : cli_format(name);
    if (fmt < 0) return nil;
    NSString *dir = folder ? path : path.stringByDeletingLastPathComponent;
    NSString *pattern = [dir stringByAppendingPathComponent:@".sniplite.XXXXXX"];
    char temp[PATH_MAX];
    if (![pattern getFileSystemRepresentation:temp maxLength:sizeof(temp)]) return nil;
    int fd = mkstemp(temp);
    if (fd < 0) return nil;
    bool ok = macos_encode_fd(fd, px, w, h, fmt, png, length);
    if (!close(fd) && ok) {
        if (folder) {
            NSURL *file = macos_auto_image(dir, @"png", temp);
            if (file) return file.path;
        } else if (!renamex_np(temp, name, RENAME_EXCL)) return path;
    }
    unlink(temp);
    return nil;
}

static bool cli_captured(void *ctx, int32_t index, snip_rect_t box, const uint32_t *px,
                         const uint8_t *png, size_t length, uint32_t action, bool scrolling) {
    macos_context_t *mac = ctx;
    double elapsed = (CACurrentMediaTime() - cli_begin) * 1000;
    int w = box.right - box.left, h = box.bottom - box.top;
    const cli_request_t *r = &cli_pending;
    bool direct = r->flags & (CLI_FULL | CLI_REGION);
    BOOL saved = action == SNIP_CAPTURE_SAVE, pinned = action == SNIP_CAPTURE_PIN;
    BOOL copied = action == SNIP_CAPTURE_TEXT || (!px && scrolling && action == SNIP_CAPTURE_COPY);
    BOOL ok = action != SNIP_CAPTURE_CANCEL && action != SNIP_CAPTURE_FAILURE;
    if (px && *r->path) {
        cli_saved = cli_save_image(r->path, px, w, h, png, length);
        saved = cli_saved != nil;
        ok &= saved;
    }
    if (px && (r->flags & CLI_CLIP)) {
        copied = png ? macos_copy_hdr(png, length, px, w, h) : macos_clipboard_write_image(mac, px, w, h, w);
        ok &= copied;
    }
    if (px && (r->flags & CLI_AS_PIN)) {
        pinned = macos_pin_image(mac, index, box, px, w, h, w, scrolling || index < 0);
        ok &= pinned;
    }
    if (px && !direct && !saved && !copied && !pinned) {
        macos_notice(macos_label(*r->path ? "Cannot save the image. Check the destination folder." : "Copy failed"));
        return false;
    }
    if (index >= 0 && index < SNIP_MAX_DISPLAYS) {
        box.left += mac->slots[index].origin.x;
        box.top += mac->slots[index].origin.y;
    }
    if (cli_waiter >= 0) {
        static const char *names[] = {"cancel", "copy", "pin", "save", "text", "ocr", "error"};
        uint8_t code = ok ? 0 : !direct && !action ? CLI_CANCEL : CLI_FAILED;
        cli_reply(cli_waiter, code, @{@"ok":@(ok), @"action":scrolling ? @"long" : @(names[action <= SNIP_CAPTURE_FAILURE ? action : 0]),
                  @"x":@(box.left), @"y":@(box.top), @"width":@(w), @"height":@(h),
                  @"grab_ms":direct ? @(elapsed) : NSNull.null, @"file":cli_saved ?: NSNull.null,
                  @"saved":@(saved), @"clipboard":@(copied), @"pinned":@(pinned)});
    }
    cli_saved = nil;
    cli_waiter = -1;
    cli_pending.verb = 0;
    cli_idle();
    return true;
}

static void cli_dispatch(int fd, const cli_request_t *r) {
    macos_context_t *mac = cli_host;
    bool active = cli_pending.verb || mac->capture_pending || snip_core_is_capturing() || macos_long_active() || macos_dialog_active();
    if (r->version != 1 || r->path[sizeof(r->path)-1] ||
        (*r->path && (*r->path != '/' || ![NSString stringWithUTF8String:r->path]))) {
        cli_reply(fd, CLI_USAGE, nil);
        return;
    }
    switch (r->verb) {
    case CLI_STATUS:
    case CLI_START: {
        int code = 0;
        if (r->verb == CLI_START) {
            if (cli_once) return cli_reply(fd, CLI_FAILED, nil);
            if (!snip_core_override_hotkeys(r->keys)) return cli_reply(fd, CLI_USAGE, nil);
            if (snip_core_is_capturing()) {
                g_overlay_pin = snip_core_pin_shortcut();
                macos_sync_event_tap();
            }
            sync_hotkeys(mac->capture_pending || snip_core_is_capturing());
        }
        if (r->verb == CLI_START && !active && !g_hotkeys_disabled && !g_yielding)
            for (unsigned i = 0; i < SNIP_HOTKEY_COUNT; ++i)
                if (g_bindings[i].key && !g_hotkeys[i]) code = CLI_HOTKEY;
        cli_reply(fd, code, r->json ? cli_status() : nil);
        return;
    }
    case CLI_QUIT:
        cli_reply(fd, 0, nil);
        snip_core_on_action(SNIP_ACTION_QUIT);
        return;
    case CLI_SETTINGS:
        if (active || r->page > 10) break;
        macos_settings_show_page(mac, r->page == 10 ? 5 : r->page);
        if (r->page == 10 && macos_ocr_refresh() != 1) macos_ocr_change(YES);
        cli_reply(fd, [(__bridge NSWindow *)mac->prefs_window isVisible] ? 0 : CLI_FAILED, nil);
        return;
    case CLI_PIN: {
        NSURL *file = *r->path ? [NSURL fileURLWithPath:@(r->path)] : nil;
        NSSize size = macos_pin_source(mac, file ? nil : NSPasteboard.generalPasteboard, file);
        BOOL ok = size.width > 0;
        cli_reply(fd, ok ? 0 : file ? CLI_FAILED : CLI_EMPTY,
                  @{@"ok":@(ok), @"width":@(size.width), @"height":@(size.height)});
        return;
    }
    case CLI_PICK:
    case CLI_OCR:
        if (active) break;
        if (r->verb == CLI_OCR && macos_ocr_refresh() != 1) break;
        snip_core_on_action(r->verb == CLI_PICK ? SNIP_ACTION_COLOR_PICK :
                            r->flags & CLI_COPY ? SNIP_ACTION_OCR_COPY : SNIP_ACTION_OCR_SHOW);
        cli_reply(fd, snip_core_is_capturing() ? 0 : CLI_FAILED, nil);
        return;
    case CLI_UPDATE: {
        bool install = r->flags & CLI_INSTALL;
        if (macos_update_command(mac, install, ^(uint32_t state, NSString *tag, BOOL installed) {
            BOOL ok = state == SNIP_UPDATE_LATEST || state == SNIP_UPDATE_AVAILABLE;
            NSString *name = !ok ? @"error" : state == SNIP_UPDATE_AVAILABLE ? @"newer" : @"latest";
            cli_reply(fd, ok ? 0 : CLI_FAILED, @{@"current":cli_version(), @"latest":tag ?: @"",
                      @"state":name, @"installed":@(installed)});
            if (!installed) cli_idle();
        })) return;
        break;
    }
    case CLI_CAPTURE: {
        if (active) break;
        bool direct = r->flags & (CLI_FULL | CLI_REGION);
        cli_pending = *r;
        if ((r->flags & CLI_REGION) && !cli_crop(&cli_pending.rect)) {
            cli_pending.verb = 0;
            cli_reply(fd, CLI_USAGE, nil);
            cli_idle();
            return;
        }
        cli_waiter = fd;
        cli_begin = CACurrentMediaTime();
        bool started = snip_core_capture_to(r->flags & CLI_FULL, r->flags & CLI_REGION ? &cli_pending.rect : NULL, cli_captured, mac);
        if (!cli_pending.verb) return;
        if (started) {
            if (!direct && !(r->flags & CLI_WAIT)) {
                cli_waiter = -1;
                cli_reply(fd, 0, nil);
            }
            return;
        }
        cli_pending.verb = 0;
        cli_waiter = -1;
        break;
    }
    default: break;
    }
    cli_reply(fd, CLI_FAILED, nil);
    cli_idle();
}

/* A per-user directory keeps the endpoint independent of the shell's TMPDIR.
 * The exclusive lock only serializes startup and stale socket replacement. */
static bool cli_address(struct sockaddr_un *addr) {
    addr->sun_family = AF_UNIX;
    addr->sun_len = sizeof(*addr);
    size_t len = confstr(_CS_DARWIN_USER_TEMP_DIR, addr->sun_path, sizeof(addr->sun_path));
    return len && len <= sizeof(addr->sun_path) &&
        strlcat(addr->sun_path, SNIP_CLI_SOCKET, sizeof(addr->sun_path)) < sizeof(addr->sun_path);
}

static bool cli_peer(int fd) {
    uid_t uid;
    gid_t gid;
    int one = 1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    return !getpeereid(fd, &uid, &gid) && uid == geteuid() &&
           !setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
}

static bool cli_serve(macos_context_t *host) {
    struct sockaddr_un addr = {0};
    if (!cli_address(&addr)) return false;
    char name[sizeof(addr.sun_path)+6];
    snprintf(name, sizeof(name), "%s.lock", addr.sun_path);
    int lock = open(name, O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_EXLOCK|O_NONBLOCK, 0600);
    if (lock < 0) return false;
    int listener = socket(AF_UNIX, SOCK_STREAM, 0);
    unlink(addr.sun_path);
    if (listener < 0 || bind(listener, (struct sockaddr *)&addr, sizeof(addr)) || listen(listener, 8)) {
        if (listener >= 0) close(listener);
        close(lock);
        return false;
    }
    /* The lock and listener live exactly as long as this app instance. */
    fcntl(listener, F_SETFD, FD_CLOEXEC);
    fcntl(listener, F_SETFL, O_NONBLOCK);
    cli_listener = listener;
    cli_host = host;
    return true;
}

static void cli_listen(void) {
    static dispatch_source_t source;
    source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, cli_listener, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(source, ^{
        int fd = accept(cli_listener, NULL, NULL);
        if (fd < 0) return;
        if (!cli_peer(fd)) { close(fd); return; }
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
            struct timeval timeout = {2, 0};
            fcntl(fd, F_SETFL, 0);
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
            cli_request_t r;
            if (recv(fd, &r, sizeof(r), MSG_WAITALL) != sizeof(r)) { close(fd); return; }
            fcntl(fd, F_SETFL, O_NONBLOCK);
            dispatch_async(dispatch_get_main_queue(), ^{ cli_dispatch(fd, &r); });
        });
    });
    dispatch_resume(source);
}

static int cli_client(const cli_request_t *r) {
    struct sockaddr_un addr = {0};
    if (!cli_address(&addr)) return cli_report(r, CLI_FAILED, NULL);
    int fd = -1;
    for (int i = 0; i < 250; ++i) {
        fd = socket(AF_UNIX, SOCK_STREAM, 0);
        if (fd < 0) break;
        if (!connect(fd, (struct sockaddr *)&addr, sizeof(addr))) break;
        int err = errno;
        close(fd);
        fd = -1;
        if (err != ENOENT && err != ECONNREFUSED) break;
        if (!i) {
            if (r->verb == CLI_STATUS || r->verb == CLI_QUIT) return cli_report(r, CLI_ABSENT, NULL);
            NSTask *task = [NSTask new];
            task.executableURL = NSBundle.mainBundle.executableURL;
            task.arguments = @[(r->flags & CLI_ONCE) || r->verb == CLI_UPDATE ? @"--cli-once" : @"--cli-daemon"];
            task.standardInput = task.standardOutput = task.standardError = NSFileHandle.fileHandleWithNullDevice;
            if (![task launchAndReturnError:nil]) break;
        }
        usleep(20000);
    }
    uint8_t reply[8192];
    ssize_t n = 0;
    if (fd >= 0) {
        if (!(r->flags & CLI_WAIT)) {
            struct timeval timeout = {r->verb == CLI_UPDATE ? 180 : 30, 0};
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
        }
        if (cli_peer(fd) && send(fd, r, sizeof(*r), 0) == sizeof(*r))
            n = recv(fd, reply, sizeof(reply) - 1, MSG_WAITALL);
        close(fd);
    }
    if (n < 1) return cli_report(r, CLI_FAILED, NULL);
    reply[n] = 0;
    return cli_report(r, reply[0], (char *)reply + 1);
}

static int cli_main(int argc, const char **av) {
    const char *cmd = argc > 1 ? av[1] : NULL;
    cli_once = cmd && cli_eq(cmd, "--cli-once");
    cli_daemon = cli_once || (cmd && cli_eq(cmd, "--cli-daemon"));
    cli_request_t r = {.version = 1};
    if (!cmd || cli_daemon || cli_eq(cmd, "--updated") || cli_eq(cmd, "--recheck-permissions") ||
        !strncmp(cmd, "-psn_", 5) || !strncmp(cmd, "-NS", 3) || !strncmp(cmd, "-Apple", 6)) {
        if (cli_serve(&g_mac_ctx)) return -1;
        if (cli_daemon) return CLI_FAILED;
        r.verb = CLI_SETTINGS;
        r.page = cmd && cli_eq(cmd, "--recheck-permissions") ? 7 : 0;
        return cli_client(&r);
    }
    for (int i = 1; i < argc; ++i) if (cli_eq(av[i], "--json")) r.json = 1;
    if (cli_eq(cmd, "version") || cli_eq(cmd, "--version")) {
        if (r.json) printf("{\"version\":\"%s\"}\n", cli_version().UTF8String);
        else printf("%s (macOS, SIMD=%s)\n", snip_core_version(), snip_core_simd_name());
        return 0;
    }
    if (cli_eq(cmd, "help") || cli_eq(cmd, "--help") || cli_eq(cmd, "-h") || cli_eq(cmd, "/?")) {
        puts("sniplite start [--hotkey KEY] | status | quit | version | settings [page] | pin [image] | pick | ocr [--copy] | update [--install]\n"
             "sniplite capture [--full | --rect x,y,w,h] [--out file|directory] [--clip] [--pin] [--wait] [--once] [--json]");
        return 0;
    }
    return cli_parse(argc, av, &r) ? cli_client(&r) : cli_report(&r, CLI_USAGE, NULL);
}
