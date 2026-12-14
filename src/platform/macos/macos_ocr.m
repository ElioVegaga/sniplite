/*
 * macos_ocr.m
 *
 * The optional OCR-2 package lives outside the signed app. Check the release
 * before unpacking and the four inputs again before starting a worker.
 * The serial queue owns the worker, its socket and all changes on disk.
 */

#import "macos_platform.h"
#import <CommonCrypto/CommonDigest.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#define OCR_URL @"https://github.com/MrTangLuyao/sniplite/releases/download/ocr-2/sniplite_ocr_macos_arm64.zip"

static const struct {
    const char *name;
    size_t size;
    const char *digest;
} resources[] = {
    { "sniplite-ocr", 69088, "ddf222b1c3df422da619a90beafe5df00eadb22874928ce9154218013587297a" },
    { "libonnxruntime.1.dylib", 37078368, "ba0a017179df8e7b31f261b59c3c17f3aad62c488fa156acb4251e9186701ad7" },
    { "PP-OCRv6_det_tiny.onnx", 1829618, "f42c0fbd294d95eac1a550e131b277dac97462c8025fa4b6c3cec1b7894bd3d5" },
    { "PP-OCRv6_rec_tiny.onnx", 4489813, "e16e242de5937ad92609223f19bc2aff3727ee40b095f996907c24749bad251b" },
};

static dispatch_queue_t worker_queue(void) {
    static dispatch_queue_t queue;
    static dispatch_once_t once;
    dispatch_once(&once, ^{
        queue = dispatch_queue_create("sniplite.ocr", dispatch_queue_attr_make_with_qos_class(
            DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INITIATED, 0));
    });
    return queue;
}

static NSURL *ocr_directory;

static NSURL *module_directory(void) {
    if (!ocr_directory) {
        NSURL *root = [NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory
                                                         inDomains:NSUserDomainMask].firstObject;
        ocr_directory = [root URLByAppendingPathComponent:@"sniplite/ocr-2" isDirectory:NO];
    }
    return ocr_directory;
}

static BOOL matches(NSURL *file, size_t size, const char *expected) {
    NSData *data = [NSData dataWithContentsOfURL:file options:NSDataReadingMappedAlways error:NULL];
    unsigned char sha[CC_SHA256_DIGEST_LENGTH];
    if (data.length != size || !CC_SHA256(data.bytes, (CC_LONG)size, sha)) return NO;
    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof sha; i++)
        if (hex[sha[i] >> 4] != expected[2*i] || hex[sha[i] & 15] != expected[2*i+1]) return NO;
    return YES;
}

/* On startup only read metadata. Hashing the models and runtime is confined
 * to the worker queue, and is not repeated for a live session. */
static BOOL available(NSURL *dir, BOOL verify) {
    struct stat st;
    if (!dir || lstat(dir.path.fileSystemRepresentation, &st) || !S_ISDIR(st.st_mode)) return NO;
    for (size_t i = 0; i < sizeof resources / sizeof *resources; i++) {
        NSURL *file = [dir URLByAppendingPathComponent:@(resources[i].name)];
        if (lstat(file.fileSystemRepresentation, &st) || !S_ISREG(st.st_mode) ||
            (size_t)st.st_size != resources[i].size || (!i && !(st.st_mode & S_IXUSR)) ||
            (verify && !matches(file, resources[i].size, resources[i].digest))) return NO;
    }
    return YES;
}

static NSTask *worker;
static int channel = -1;
static unsigned generation;

static void stop_worker(void) {
    if (channel >= 0) close(channel);
    channel = -1;
    worker = nil;
    generation++;
}

static BOOL start_worker(NSURL *dir) {
    if (worker.running) return YES;
    stop_worker();
    if (!available(dir, YES)) return NO;
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, pair)) return NO;
    int one = 1;
    struct timeval timeout = { .tv_sec = 60 };
    NSFileHandle *child = [[NSFileHandle alloc] initWithFileDescriptor:pair[1] closeOnDealloc:YES];
    NSTask *task = [NSTask new];
    task.executableURL = [dir URLByAppendingPathComponent:@(resources[0].name)];
    task.standardInput = child;
    task.standardOutput = child;
    BOOL launched = fcntl(pair[0], F_SETFD, FD_CLOEXEC) == 0 &&
        !setsockopt(pair[0], SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one) &&
        !setsockopt(pair[0], SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout) &&
        !setsockopt(pair[0], SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) &&
        [task launchAndReturnError:NULL];
    [child closeAndReturnError:NULL];
    if (!launched) {
        close(pair[0]);
        return NO;
    }
    worker = task;
    channel = pair[0];
    return YES;
}

/* Preserve unknown files if the directory has been used for anything else. */
static BOOL owned_directory(NSURL *dir) {
    struct stat st;
    if (lstat(dir.path.fileSystemRepresentation, &st) || !S_ISDIR(st.st_mode)) return NO;
    NSArray *files = [NSFileManager.defaultManager contentsOfDirectoryAtPath:dir.path error:NULL];
    if (!files) return NO;
    NSArray *notices = @[@"LICENSE-onnxruntime.txt", @"LICENSE-PaddleOCR.txt", @"LICENSE-sniplite.txt",
                         @"ThirdPartyNotices-onnxruntime.txt", @"NOTICE.txt", @".DS_Store"];
    for (NSString *name in files) {
        if (lstat([dir URLByAppendingPathComponent:name].fileSystemRepresentation, &st) ||
            !S_ISREG(st.st_mode)) return NO;
        BOOL known = [notices containsObject:name];
        for (size_t i = 0; !known && i < sizeof resources / sizeof *resources; i++)
            known = [name isEqualToString:@(resources[i].name)];
        if (!known) return NO;
    }
    return YES;
}

static BOOL install_module(NSURL *dir, NSURL *zip) {
    if (!dir || !matches(zip, 15782494, "02cb21163e98f46fb746a5580d4b64b060cff6e8f794a536e22ae6280ec86c8b"))
        return NO;
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *stage = [dir.URLByDeletingLastPathComponent URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    if (![fm createDirectoryAtURL:stage withIntermediateDirectories:YES
                      attributes:@{NSFilePosixPermissions: @0700} error:NULL]) return NO;
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/unzip"];
    task.arguments = @[@"-q", zip.path, @"-d", stage.path];
    task.standardInput = NSFileHandle.fileHandleWithNullDevice;
    BOOL ok = [task launchAndReturnError:NULL];
    if (ok) {
        [task waitUntilExit];
        NSURL *source = [stage URLByAppendingPathComponent:@"ocr"];
        ok = !task.terminationStatus && available(source, YES);
        if (ok) {
            stop_worker();
            int mode = owned_directory(dir) ? RENAME_SWAP : RENAME_EXCL;
            ok = renamex_np(source.fileSystemRepresentation, dir.fileSystemRepresentation, mode) == 0;
        }
    }
    [fm removeItemAtURL:stage error:NULL];
    return ok;
}

static BOOL remove_module(NSURL *dir) {
    if (!dir || !owned_directory(dir)) return NO;
    stop_worker();
    return [NSFileManager.defaultManager removeItemAtURL:dir error:NULL];
}

/* Preferences and completion blocks run on the main thread. */
static BOOL installing, removing, failed;
static unsigned pending_ocr;

bool macos_ocr_active(void) {
    return installing || removing || pending_ocr;
}

int macos_ocr_refresh(void) {
    int state = installing ? 2 : removing ? 0 : failed ? 3 : available(module_directory(), NO);
    snip_core_ocr_state(state);
    return state;
}

static void finish_change(BOOL ok) {
    dispatch_async(dispatch_get_main_queue(), ^{
        failed = installing && !ok;
        installing = removing = NO;
        macos_preferences_refresh();
        if (!ok) macos_notice(macos_label("Could not change the OCR files."));
    });
}

void macos_ocr_change(BOOL install) {
    if (installing || removing) return;
    NSURL *dir = module_directory();
    if (!install) {
        removing = YES;
        macos_preferences_refresh();
        dispatch_async(worker_queue(), ^{ finish_change(remove_module(dir)); });
        return;
    }
    installing = YES;
    macos_preferences_refresh();
    NSMutableURLRequest *request = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:OCR_URL]
        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:60];
    [request setValue:@"sniplite" forHTTPHeaderField:@"User-Agent"];
    [[NSURLSession.sharedSession downloadTaskWithRequest:request completionHandler:
        ^(NSURL *file, NSURLResponse *response, NSError *error) {
            if (error || !file || ![response isKindOfClass:NSHTTPURLResponse.class] ||
                [(NSHTTPURLResponse *)response statusCode] != 200 || ![response.URL.scheme isEqualToString:@"https"])
                return finish_change(NO);
            /* The temporary file is valid only for the lifetime of this callback. */
            dispatch_sync(worker_queue(), ^{ finish_change(install_module(dir, file)); });
        }] resume];
}

static NSData *exchange(NSData *request) {
    const uint8_t *p = request.bytes;
    for (size_t left = request.length; left;) {
        ssize_t n = write(channel, p, left);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return nil;
        p += n;
        left -= n;
    }
    uint8_t buffer[8192];
    NSMutableData *line = [NSMutableData data];
    while (line.length < 16 * 1024 * 1024) {
        ssize_t n = read(channel, buffer, sizeof buffer);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return nil;
        [line appendBytes:buffer length:(size_t)n];
        if (buffer[n-1] == '\n') return line;
    }
    return nil;
}

/* The worker has already sorted the boxes into reading order. Use the
 * shared formatter for tables, keeping the same cutoff as Windows. */
static NSData *format_rows(NSData *data, int w, int h, BOOL table) {
    __attribute__((objc_precise_lifetime)) NSArray *rows =
        [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
    if (![rows isKindOfClass:NSArray.class] || rows.count > 4000) return nil;
    if (!rows.count) return NSData.data;

    size_t count = rows.count;
    table = table && count > 1 && count <= 1024;
    size_t bytes = count * (sizeof(snip_rect_t) + sizeof(char *) + sizeof(size_t));
    snip_rect_t *rects = malloc(bytes);
    if (!rects) return nil;
    const char **texts = (const char **)(rects + count);
    size_t *lens = (size_t *)(texts + count);
    NSData *result = nil;
    size_t cap = 1;
    for (size_t i = 0; i < count; ++i) {
        NSArray *row = rows[i];
        if (![row isKindOfClass:NSArray.class] || row.count != 5 ||
            ![row[4] isKindOfClass:NSString.class]) goto done;
        for (int j = 0; j < 4; ++j)
            if (![row[j] isKindOfClass:NSNumber.class]) goto done;
        snip_rect_t r = { [row[0] intValue], [row[1] intValue], [row[2] intValue], [row[3] intValue] };
        if (r.left < 0 || r.top < 0 || r.right > w || r.bottom > h ||
            r.left >= r.right || r.top >= r.bottom) goto done;
        rects[i] = r;
        texts[i] = [row[4] UTF8String];
        lens[i] = [row[4] lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
        if (!texts[i] || !lens[i]) goto done;
        cap += lens[i] + (table ? 65 : 1);
    }

    char *text = malloc(cap);
    if (text) {
        size_t length = table ? snip_core_format_ocr_table(rects, texts, lens, count, text, cap) : 0;
        if (!length) {
            for (size_t i = 0; i < count; i++) {
                if (i) text[length++] = '\n';
                memcpy(text + length, texts[i], lens[i]);
                length += lens[i];
            }
            text[length] = 0;
        }
        result = [NSData dataWithBytesNoCopy:text length:length freeWhenDone:YES];
    }
done:
    free(rects);
    return result;
}

static NSData *recognize(NSURL *dir, NSData *request, int w, int h, BOOL table) {
    if (!start_worker(dir)) return nil;
    NSData *line = exchange(request);
    NSData *text = line ? format_rows(line, w, h, table) : nil;
    if (!text) {
        if (worker.running) [worker terminate];
        stop_worker();
        return nil;
    }
    unsigned token = ++generation;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 30 * NSEC_PER_SEC), worker_queue(), ^{
        if (token == generation) stop_worker();
    });
    return text;
}

/* The caller's image expires on return. Send a packed frame over a private
 * socket so cropped pixels never touch the filesystem or network. */
static NSData *frame(const uint32_t *px, int w, int h, int stride) {
    if (!px || w <= 0 || h <= 0 || stride < w || (size_t)w*h > (1u << 28)) return nil;
    size_t bytes = ((size_t)w*h + 2) * sizeof(uint32_t);
    uint32_t *data = malloc(bytes);
    if (!data) return nil;
    data[0] = (uint32_t)w;
    data[1] = (uint32_t)h;
    if (w == stride) memcpy(data + 2, px, (size_t)w*h * sizeof(uint32_t));
    else for (int y = 0; y < h; y++)
        memcpy(data + 2 + (size_t)y*w, px + (size_t)y*stride, (size_t)w * sizeof(uint32_t));
    return [NSData dataWithBytesNoCopy:data length:bytes freeWhenDone:YES];
}

bool macos_ocr_request(const uint32_t *px, int w, int h, int stride, void (^complete)(NSData *)) {
    if (removing || installing || failed) return false;
    NSData *request = frame(px, w, h, stride);
    if (!request) return false;
    NSURL *dir = module_directory();
    BOOL table = snip_core_settings().ocr_table;
    ++pending_ocr;
    dispatch_async(worker_queue(), ^{
        @autoreleasepool {
            NSData *text = recognize(dir, request, w, h, table);
            BOOL broken = !text && !available(dir, YES);
            dispatch_async(dispatch_get_main_queue(), ^{
                --pending_ocr;
                if (broken && !removing && !installing) {
                    failed = YES;
                    macos_preferences_refresh();
                }
                complete(text);
            });
        }
    });
    return true;
}
