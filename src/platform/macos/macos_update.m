/*
 * macos_update.m
 *
 * A verified replacement is staged on the application's own volume. The
 * original stays in place until both the release and bundle checks pass.
 */

#import "macos_platform.h"
#import <CommonCrypto/CommonDigest.h>
#import <Security/Security.h>
#include <stdio.h>
#include <sys/stat.h>

#define REPO @"https://github.com/MrTangLuyao/sniplite"
#define ASSET "sniplite-macOS-arm64.dmg"

static BOOL busy(macos_context_t *mac) {
    return mac->capture_pending || snip_core_is_capturing() || macos_record_state() ||
           macos_long_active() || [(__bridge NSArray *)mac->pin_windows count];
}

/* Preserve a signed installation's designated requirement. The local test
 * builds use ad hoc signatures, which change with every executable. */
static BOOL valid_bundle(NSURL *current, NSURL *candidate, NSString *tag) {
    struct stat st;
    if (lstat(candidate.fileSystemRepresentation, &st) || !S_ISDIR(st.st_mode)) return NO;
    NSBundle *app = [NSBundle bundleWithURL:candidate];
    if (![app.bundleIdentifier isEqualToString:[NSBundle bundleWithURL:current].bundleIdentifier] ||
        ![app.executableURL.lastPathComponent isEqualToString:@"sniplite"] ||
        ![[app objectForInfoDictionaryKey:@"CFBundleShortVersionString"] isEqualToString:[tag substringFromIndex:1]]) return NO;

    SecStaticCodeRef old = NULL, next = NULL;
    SecRequirementRef requirement = NULL;
    CFDictionaryRef info = NULL;
    BOOL ok = SecStaticCodeCreateWithPath((__bridge CFURLRef)current, 0, &old) == errSecSuccess &&
              SecStaticCodeCreateWithPath((__bridge CFURLRef)candidate, 0, &next) == errSecSuccess &&
              SecCodeCopySigningInformation(old, kSecCSSigningInformation, &info) == errSecSuccess;
    if (ok) {
        NSNumber *flags = ((__bridge NSDictionary *)info)[(__bridge NSString *)kSecCodeInfoFlags];
        ok = (flags.unsignedIntValue & kSecCodeSignatureAdhoc) ||
             SecCodeCopyDesignatedRequirement(old, 0, &requirement) == errSecSuccess;
        ok = ok && SecStaticCodeCheckValidity(next, kSecCSStrictValidate | kSecCSCheckAllArchitectures |
                                               kSecCSRestrictSymlinks, requirement) == errSecSuccess;
    }
    if (info) CFRelease(info);
    if (old) CFRelease(old);
    if (next) CFRelease(next);
    if (requirement) CFRelease(requirement);
    return ok;
}

static BOOL disk_image(NSArray<NSString *> *args) {
    NSTask *task = [NSTask new];
    task.executableURL = [NSURL fileURLWithPath:@"/usr/bin/hdiutil"];
    task.arguments = args;
    task.standardInput = NSFileHandle.fileHandleWithNullDevice;
    if (![task launchAndReturnError:nil]) return NO;
    [task waitUntilExit];
    return task.terminationStatus == 0;
}

/* Mount only after the release digest matches. Copy just the app to the
 * installation volume. No Finder window or Applications link is needed. */
static BOOL unpack(NSURL *image, NSURL *candidate) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *volume = [fm.temporaryDirectory URLByAppendingPathComponent:NSUUID.UUID.UUIDString];
    if (!disk_image(@[@"attach", @"-quiet", @"-readonly", @"-nobrowse", @"-noautoopen",
                      @"-owners", @"off", @"-mountpoint", volume.path, image.path])) return NO;
    NSURL *source = [volume URLByAppendingPathComponent:@"sniplite.app"];
    struct stat st;
    BOOL copied = !lstat(source.fileSystemRepresentation, &st) && S_ISDIR(st.st_mode) &&
                  [fm copyItemAtURL:source toURL:candidate error:nil];
    BOOL detached = disk_image(@[@"detach", @"-quiet", volume.path]) ||
                    disk_image(@[@"detach", @"-quiet", @"-force", volume.path]);
    return copied && detached;
}

static BOOL matches(NSURL *image, uint32_t size, NSData *digest) {
    NSData *bytes = [NSData dataWithContentsOfURL:image options:NSDataReadingMappedAlways error:nil];
    uint8_t actual[CC_SHA256_DIGEST_LENGTH];
    return bytes.length == size && digest.length == sizeof(actual) &&
           CC_SHA256(bytes.bytes, size, actual) && !memcmp(actual, digest.bytes, sizeof(actual));
}

/* The CLI owns the same single-flight check as Preferences. A successful
 * download is not an installation until the verified swap and relaunch. */
static void (^command_result)(uint32_t, NSString *, BOOL);
static macos_context_t *install_after_check;
static NSString *command_tag;
static bool updating;

bool macos_update_active(void) {
    return updating;
}

static void report_update(uint32_t status, BOOL installed) {
    if (!command_result) return;
    command_result(status, command_tag, installed);
    command_result = nil;
    command_tag = nil;
    install_after_check = NULL;
}

static void finish(uint32_t error, NSString *location) {
    dispatch_async(dispatch_get_main_queue(), ^{
        updating = false;
        uint32_t status = snip_update_end(error, location.UTF8String);
        macos_preferences_refresh();
        if (!command_result) return;
        if (status == SNIP_UPDATE_AVAILABLE || status == SNIP_UPDATE_LATEST)
            command_tag = location.lastPathComponent;
        if (install_after_check && status == SNIP_UPDATE_AVAILABLE)
            macos_update_start(install_after_check, true);
        else report_update(status, NO);
    });
}

static BOOL swap_apps(NSURL *a, NSURL *b) {
    return renamex_np(a.fileSystemRepresentation, b.fileSystemRepresentation, RENAME_SWAP) == 0;
}

static void install(macos_context_t *mac, NSURL *archive, NSString *tag) {
    NSFileManager *fm = NSFileManager.defaultManager;
    NSURL *current = NSBundle.mainBundle.bundleURL;
    NSURL *stage = [fm URLForDirectory:NSItemReplacementDirectory inDomain:NSUserDomainMask
                     appropriateForURL:current create:YES error:nil];
    if (!stage) return finish(SNIP_UPDATE_INSTALL_ERROR, nil);
    NSURL *candidate = [stage URLByAppendingPathComponent:@"sniplite.app"];
    BOOL valid = unpack(archive, candidate) && valid_bundle(current, candidate, tag);
    dispatch_async(dispatch_get_main_queue(), ^{
        uint32_t error = SNIP_UPDATE_INVALID;
        if (valid && busy(mac)) error = SNIP_UPDATE_BUSY;
        else if (valid) {
            error = SNIP_UPDATE_INSTALL_ERROR;
            if (swap_apps(current, candidate)) {
                if (macos_relaunch(@"--updated", NULL)) {
                    [fm removeItemAtURL:stage error:nil];
                    report_update(SNIP_UPDATE_AVAILABLE, YES);
                    [NSApp terminate:nil];
                    return;
                }
                if (!swap_apps(current, candidate)) {
                    /* Leave the previous copy in staging if rollback failed. */
                    return finish(error, nil);
                }
            }
        }
        [fm removeItemAtURL:stage error:nil];
        finish(error, nil);
    });
}

static NSMutableURLRequest *request(NSString *url) {
    NSMutableURLRequest *r = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:url]
        cachePolicy:NSURLRequestReloadIgnoringLocalCacheData timeoutInterval:20];
    [r setValue:@"sniplite" forHTTPHeaderField:@"User-Agent"];
    return r;
}

static void download(macos_context_t *mac, NSString *tag) {
    NSString *api = [@"https://api.github.com/repos/MrTangLuyao/sniplite/releases/tags/" stringByAppendingString:tag];
    NSURLSession *session = NSURLSession.sharedSession;
    [[session dataTaskWithRequest:request(api) completionHandler:^(NSData *data, NSURLResponse *r, NSError *error) {
        if (error || [(NSHTTPURLResponse *)r statusCode] != 200) return finish(SNIP_UPDATE_NETWORK, nil);
        uint8_t sha[32];
        uint32_t size = snip_update_asset(data.bytes, data.length, tag.UTF8String, ASSET, sha);
        if (!size) return finish(SNIP_UPDATE_INVALID, nil);
        NSData *digest = [NSData dataWithBytes:sha length:sizeof(sha)];
        NSString *url = [NSString stringWithFormat:REPO @"/releases/download/%@/" @ASSET, tag];
        [[session downloadTaskWithRequest:request(url) completionHandler:^(NSURL *file, NSURLResponse *res, NSError *err) {
            if (err || !file || [(NSHTTPURLResponse *)res statusCode] != 200 || ![res.URL.scheme isEqualToString:@"https"])
                return finish(SNIP_UPDATE_NETWORK, nil);
            if (!matches(file, size, digest)) return finish(SNIP_UPDATE_INVALID, nil);
            install(mac, file, tag);
        }] resume];
    }] resume];
}

static bool start_update(macos_context_t *mac, bool install_now) {
    char tag[24];
    if (!snip_update_begin(install_now, tag)) return false;
    updating = true;
    macos_preferences_refresh();
    if (install_now) {
        if (busy(mac)) finish(SNIP_UPDATE_BUSY, nil);
        else download(mac, [NSString stringWithUTF8String:tag]);
        return true;
    }
    NSMutableURLRequest *req = request(REPO @"/releases/latest");
    req.HTTPMethod = @"HEAD";
    [[NSURLSession.sharedSession dataTaskWithRequest:req completionHandler:^(NSData *data, NSURLResponse *r, NSError *err) {
        (void)data;
        if (err || [(NSHTTPURLResponse *)r statusCode] != 200) return finish(SNIP_UPDATE_NETWORK, nil);
        finish(0, r.URL.absoluteString);
    }] resume];
    return true;
}

void macos_update_start(macos_context_t *mac, bool install_now) {
    start_update(mac, install_now);
}

bool macos_update_command(macos_context_t *mac, bool install_now,
                          void (^complete)(uint32_t, NSString *, BOOL)) {
    if (command_result || !start_update(mac, false)) return false;
    command_result = complete;
    install_after_check = install_now ? mac : NULL;
    return true;
}

void macos_update_schedule(macos_context_t *mac) {
    static NSTimer *timer;
    if (snip_update_auto() == (timer != nil)) return;
    [timer invalidate];
    timer = nil;
    if (!snip_update_auto()) return;
    timer = [NSTimer scheduledTimerWithTimeInterval:86400 repeats:YES block:^(NSTimer *tick) {
        (void)tick;
        macos_update_start(mac, false);
    }];
    timer.fireDate = [NSDate dateWithTimeIntervalSinceNow:15];
    timer.tolerance = 5;
}
