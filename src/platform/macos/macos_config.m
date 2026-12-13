/*
 * macos_config.m
 *
 * Resolve the selected INI once. Write a sibling first so readers always
 * see a complete file and a failed save leaves the original untouched.
 */

#import "macos_platform.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static NSString *active_config, *import_to;

static NSString *default_config_path(void) {
    NSString *base = [NSSearchPathForDirectoriesInDomains(NSApplicationSupportDirectory, NSUserDomainMask, YES) firstObject];
    NSString *dir = [base stringByAppendingPathComponent:@"sniplite"];
    return [dir stringByAppendingPathComponent:@"sniplite.ini"];
}

enum { config_limit = 1024 * 1024 };

/* Never wait on a pipe or follow a symlink. An absent file is a new INI,
 * while a failed or partial read must prevent any subsequent merge. */
char *snip_config_read(const char *path, size_t *size) {
    *size = 0;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? calloc(1, 1) : NULL;

    char *text = NULL;
    struct stat st;
    if (!fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_size >= 0 && st.st_size <= config_limit) {
        size_t length = (size_t)st.st_size, used = 0;
        text = malloc(length + 1);
        while (text) {
            ssize_t n = read(fd, text + used, length + 1 - used);
            if (n < 0 && errno == EINTR) continue;
            if (!n && used == length) {
                text[used] = 0;
                *size = used;
                break;
            }
            if (n <= 0 || (size_t)n > length - used) {
                free(text);
                text = NULL;
                break;
            }
            used += (size_t)n;
        }
    }
    close(fd);
    return text;
}

/* A new location must never overwrite a file that appeared during the copy.
 * For normal saves, keep the original permissions and reject symlinks. */
static bool write_config(const char *path, const char *utf8, size_t size, bool create) {
    if (!path || !*path || !utf8 || !size || size > config_limit) return false;
    struct stat st;
    bool exists = lstat(path, &st) == 0;
    if (exists) {
        if (create || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || access(path, W_OK)) return false;
    } else {
        if (errno != ENOENT) return false;
        /* First launch only reads. Create the default folder on first edit. */
        NSString *base = default_config_path();
        if ([base isEqualToString:@(path)] &&
            ![NSFileManager.defaultManager createDirectoryAtPath:base.stringByDeletingLastPathComponent
                withIntermediateDirectories:YES attributes:nil error:NULL]) return false;
    }

    char tmp[PATH_MAX];
    int n = snprintf(tmp, sizeof(tmp), "%s.XXXXXX", path);
    if (n < 0 || (size_t)n >= sizeof(tmp)) return false;
    int fd = mkstemp(tmp);
    if (fd < 0) return false;
    while (size) {
        ssize_t written = write(fd, utf8, size);
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) break;
        utf8 += written;
        size -= (size_t)written;
    }
    bool ok = !size && (!exists || !fchmod(fd, st.st_mode & 0777));
    if (close(fd) == 0 && ok && !renamex_np(tmp, path, exists ? 0 : RENAME_EXCL)) return true;
    unlink(tmp);
    return false;
}

bool snip_config_replace(const char *path, const char *utf8, size_t size) {
    if (!import_to || !path || strcmp(path, active_config.UTF8String))
        return write_config(path, utf8, size, false);

    /* Save the merged preview settings under the stable name on first edit.
     * Do not modify the preview file or displace a competing installation. */
    if (!write_config(import_to.fileSystemRepresentation, utf8, size, true)) return false;
    active_config = import_to;
    import_to = nil;
    return true;
}

static BOOL config_file_ok(NSString *path) {
    size_t size;
    char *text = snip_config_read(path.fileSystemRepresentation, &size);
    BOOL ok = size && snip_core_config_valid(text, size);
    free(text);
    return ok;
}

BOOL macos_use_config_directory(NSString *dir) {
    NSString *base = default_config_path();
    BOOL original = [dir isEqualToString:base.stringByDeletingLastPathComponent];
    NSString *next = original ? base : [dir stringByAppendingPathComponent:@"sniplite.ini"];
    if ([next isEqualToString:active_config]) return YES;
    if ([next lengthOfBytesUsingEncoding:NSUTF8StringEncoding] >= 1023) return NO;
    if (!config_file_ok(next)) {
        char *text = malloc(config_limit);
        if (!text) return NO;
        size_t size = snip_core_config_snapshot(text, config_limit);
        BOOL saved = write_config(next.fileSystemRepresentation, text, size, true);
        free(text);
        if (!saved) return NO;
    }
    NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
    [defaults removeObjectForKey:@"sniplite-next.config"];
    if (original) [defaults removeObjectForKey:@"sniplite.config"];
    else [defaults setObject:next forKey:@"sniplite.config"];
    active_config = next;
    import_to = nil;
    snip_core_reload_config();
    return YES;
}

/* Respect an explicit folder choice. Prefer an existing 1.x INI in that
 * directory, otherwise read the preview INI until the first successful save. */
static NSString *resolve_config(NSString *base, NSUserDefaults *defaults) {
    NSString *file = [defaults stringForKey:@"sniplite.config"];
    if (file.isAbsolutePath && [file.lastPathComponent isEqualToString:@"sniplite.ini"] && config_file_ok(file))
        return file;

    NSString *old = [defaults stringForKey:@"sniplite-next.config"];
    if (old.isAbsolutePath && [old.lastPathComponent isEqualToString:@"sniplite-next.ini"]) {
        NSString *next = [old.stringByDeletingLastPathComponent stringByAppendingPathComponent:@"sniplite.ini"];
        if (config_file_ok(next)) return next;
        if (config_file_ok(old)) {
            import_to = next;
            return old;
        }
    }
    NSString *support = base.stringByDeletingLastPathComponent.stringByDeletingLastPathComponent;
    old = [support stringByAppendingPathComponent:@"sniplite-next/sniplite.ini"];
    if (![NSFileManager.defaultManager fileExistsAtPath:base] && config_file_ok(old)) {
        import_to = base;
        return old;
    }
    return base;
}

size_t macos_config_path(void *ctx, char *out_path, size_t out_cap) {
    (void)ctx;
    if (!active_config) active_config = resolve_config(default_config_path(), NSUserDefaults.standardUserDefaults);
    const char *utf8 = active_config.UTF8String;
    if (!utf8 || !out_path) return 0;
    size_t len = strlen(utf8);
    if (len >= out_cap) return 0;
    memcpy(out_path, utf8, len + 1);
    return len;
}
