//
// package.zig
//
// Windows distributions share one verified OCR directory. Only the two
// packaging steps need the pinned sources, models and NSIS compiler.
//

const std = @import("std");
const Io = std.Io;
const mem = std.mem;
const Archive = @import("archive.zig");
const Build = @This();

const revision = "a3e91f9501757fa226a70f9a4577f32d4174cf0a";
const sources = "ocr-build/" ++ revision ++ "/";
const models = "ocr-2/sniplite_ocr.zip";
const payload = "ocr-build/payload.zip";
const manifest = "ocr-build/ocr_manifest.h";
const module = "sniplite-ocr.dll";
const max_archive = 16 * 1024 * 1024;

io: Io,
arena: mem.Allocator,
out: Io.Dir,
root: []const u8,
zig: []const u8,

fn path(b: Build, sub: []const u8) ![]const u8 {
    // NSIS requires native separators even inside a command-line definition.
    return std.fs.path.resolve(b.arena, &.{ b.root, sub });
}

fn run(b: Build, argv: []const []const u8) !void {
    var child = std.process.spawn(b.io, .{ .argv = argv }) catch |err| {
        std.log.err("Cannot start {s}: {s}", .{ argv[0], @errorName(err) });
        return err;
    };
    if (!(try child.wait(b.io)).success()) {
        std.log.err("{s} failed", .{argv[0]});
        return error.ToolFailed;
    }
}

fn verified(b: Build, local: ?Io.Dir, file: []const u8, cache: []const u8, url: []const u8, expected: []const u8) ![]const u8 {
    errdefer std.log.err("Could not verify {s}", .{file});
    const text = !mem.eql(u8, cache, models);
    const limit: Io.Limit = .limited(if (text) 1024 * 1024 else 12_000_000);
    var save = local != null;
    const raw = if (local) |dir|
        try dir.readFileAlloc(b.io, file, b.arena, limit)
    else
        b.out.readFileAlloc(b.io, cache, b.arena, limit) catch |err| blk: {
            if (err != error.FileNotFound) return err;
            const result = try std.process.run(b.arena, b.io, .{
                .argv = &.{ "curl.exe", "--disable", "-fsSL", "--proto", "=https", "--max-time", "90", url },
                .stdout_limit = limit,
            });
            if (!result.term.success()) {
                std.log.err("{s}", .{result.stderr});
                return error.DownloadFailed;
            }
            save = true;
            break :blk result.stdout;
        };
    // Git for Windows may have checked out CRLF instead of the original LF.
    const bytes = if (text) try mem.replaceOwned(u8, b.arena, raw, "\r\n", "\n") else raw;
    if (!mem.eql(u8, &std.fmt.bytesToHex(Archive.digest(bytes), .lower), expected))
        return error.UnexpectedDigest;
    if (save) {
        var tmp = try b.out.createFileAtomic(b.io, cache, .{ .replace = true });
        defer tmp.deinit(b.io);
        try tmp.file.writeStreamingAll(b.io, bytes);
        try tmp.replace(b.io);
    }
    return bytes;
}

fn prepare(b: Build, checkout: ?[]const u8) !void {
    try b.out.createDirPath(b.io, sources);
    try b.out.createDirPath(b.io, "ocr-2");
    const local = if (checkout) |dir| try Io.Dir.cwd().openDir(b.io, dir, .{}) else null;
    defer if (local) |dir| dir.close(b.io);
    const source_url = "https://raw.githubusercontent.com/MrTangLuyao/sniplite/" ++ revision ++ "/";
    inline for (.{
        .{ "src/ocr.c", "2810dee705624fef8b001d4607f6dc4f8ca1034d880a4f086458e67d795d0448" },
        .{ "src/ocr.h", "c183fb8680587da07d954933ba45200a64974fb09f6f2088169bb8ea86693b4a" },
        .{ "src/common.h", "cccd833fc05729ba9431ed30faccd3d821543fb7aae3fd93483379994891345e" },
        .{ "src/ort.h", "304795fd8f7657aa8f618a73efbd24cc37eb72372aa6f8bdd0a5751c673b34a5" },
        .{ "LICENSE", "55075ebeaa07ace7432f87b6e7b6ea439415adee1deb18681e5c0c0fd3d89df5" },
    }) |source| {
        const cached = comptime sources ++ std.fs.path.basename(source[0]);
        _ = try b.verified(local, source[0], cached, source_url ++ source[0], source[1]);
    }
    const model_url = "https://github.com/MrTangLuyao/sniplite/releases/download/ocr-2/sniplite_ocr.zip";
    const model_hash = "95f755e54b201f0276e6e024300ff9185486774301cdfdeae57dc874caffb29e";
    const data = try b.verified(null, models, models, model_url, model_hash);

    // Bind the exact model names. System DLLs cannot come from the writable model directory.
    var engine: []const u8 = try b.out.readFileAlloc(b.io, sources ++ "ocr.c", b.arena, .limited(1024 * 1024));
    inline for (.{
        .{ "*det*.onnx", "PP-OCRv6_det_tiny.onnx" },
        .{ "*rec*.onnx", "PP-OCRv6_rec_tiny.onnx" },
        .{ "LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32", "LOAD_LIBRARY_SEARCH_SYSTEM32" },
    }) |change| {
        if (!mem.containsAtLeast(u8, engine, 1, change[0])) return error.UnexpectedSource;
        engine = try mem.replaceOwned(u8, b.arena, engine, change[0], change[1]);
    }
    try b.out.writeFile(b.io, .{ .sub_path = sources ++ "engine.c", .data = engine });
    // zig fmt: off
    try b.run(&.{
        b.zig, "cc", "-target", "x86_64-windows-gnu", "-mcpu=baseline", "-Oz", "-shared", "-s",
        "-ffunction-sections", "-fdata-sections", "-I", try b.path(sources),
        "src/platform/windows/ocr/module.c", "-luser32", "-o", try b.path(sources ++ module),
    });
    // zig fmt: on

    var archive = try Archive.init(b.arena, data);
    try archive.add("ocr/" ++ module, try b.out.readFileAlloc(b.io, sources ++ module, b.arena, .limited(1024 * 1024)));
    try archive.add("ocr/LICENSE-sniplite.txt", try b.out.readFileAlloc(b.io, sources ++ "LICENSE", b.arena, .limited(65536)));
    const length = archive.data.written().len;
    const bytes = try archive.finish();
    const header = try b.inspect(payload, bytes, length, null);
    try b.out.writeFile(b.io, .{ .sub_path = manifest, .data = header });
}

fn inspect(b: Build, file: []const u8, bytes: []const u8, length: usize, app: ?[]const u8) ![]const u8 {
    const ocr = try b.out.createDirPathOpen(b.io, "ocr", .{ .open_options = .{ .iterate = true } });
    defer ocr.close(b.io);
    try b.out.writeFile(b.io, .{ .sub_path = file, .data = bytes });
    const input = try b.out.openFile(b.io, file, .{});
    defer input.close(b.io);
    return Archive.manifest(b.io, b.arena, input, bytes[0..length], ocr, app);
}

fn package(b: Build, limit: usize, nsis: []const u8) !void {
    const plain = "bin/sniplite.exe";
    const offline = "offline/bin/sniplite.exe";
    for ([_][]const u8{ plain, offline }) |file| {
        const size = (try b.out.statFile(b.io, file, .{})).size;
        if (size > limit) {
            std.log.err("{s} exceeds size budget ({d} > {d} bytes)", .{ file, size, limit });
            return error.ExecutableTooLarge;
        }
    }
    const app = try b.out.readFileAlloc(b.io, offline, b.arena, .limited(limit + 1));
    const data = try b.out.readFileAlloc(b.io, payload, b.arena, .limited(max_archive));
    var archive = try Archive.init(b.arena, data);
    const length = archive.data.written().len;
    try archive.add("sniplite.exe", app);
    const bytes = try archive.finish();
    if (app.len + bytes.len > max_archive) return error.PackageTooLarge;
    const bundle = "ocr-build/bundle.zip";
    defer b.out.deleteFile(b.io, bundle) catch {};
    const header = try b.inspect(bundle, bytes, length, app);
    const expected = try b.out.readFileAlloc(b.io, manifest, b.arena, .limited(65536));
    if (!mem.eql(u8, header, expected)) return error.ManifestChanged;

    // Finish compiling and verifying all three editions before replacing any output.
    try b.installer(nsis, offline);
    try b.out.createDirPath(b.io, "packages");
    var portable = try b.out.createFileAtomic(b.io, "packages/sniplite-ocr.exe", .{ .replace = true });
    defer portable.deinit(b.io);
    try portable.file.writeStreamingAll(b.io, app);
    try portable.file.writeStreamingAll(b.io, bytes);
    try b.out.copyFile(plain, b.out, "packages/sniplite.exe", b.io, .{});
    try portable.replace(b.io);
    const setup = "sniplite_win_setup_amd64.exe";
    try b.out.rename("ocr-build/" ++ setup, b.out, "packages/" ++ setup, b.io);
}

fn installer(b: Build, nsis: []const u8, offline: []const u8) !void {
    const console = try b.path("ocr-build/sniplite.com");
    const object = try b.path("ocr-build/console.obj");
    // The C compiler needs the Windows SDK headers. Omit the CRT at link time only.
    // zig fmt: off
    try b.run(&.{
        b.zig, "cc", "-target", "x86_64-windows-gnu", "-mcpu=baseline", "-Oz",
        "-c", "scripts/windows/console.c", "-o", object,
    });
    try b.run(&.{
        b.zig, "cc", "-target", "x86_64-windows-gnu", "-s", "-nostdlib",
        "-Wl,--entry,mainCRTStartup", "-Wl,--subsystem,console", object, "-lkernel32", "-o", console,
    });
    try b.run(&.{
        nsis, "/V2", "/INPUTCHARSET", "UTF8",
        try std.fmt.allocPrint(b.arena, "/DAPP={s}", .{try b.path(offline)}),
        try std.fmt.allocPrint(b.arena, "/DOCR={s}", .{try b.path("ocr")}),
        try std.fmt.allocPrint(b.arena, "/DOUT={s}", .{try b.path("ocr-build")}),
        try std.fmt.allocPrint(b.arena, "/DCONSOLE={s}", .{console}),
        "/DVERSION=2.0", "/DFILEVERSION=2.0.0.0", "scripts/windows/setup.nsi",
    });
    // zig fmt: on
}

pub fn main(init: std.process.Init) !void {
    const arena = init.arena.allocator();
    const args = try init.minimal.args.toSlice(arena);
    if (args.len < 4) return error.MissingBuildArguments;
    const out = try Io.Dir.cwd().createDirPathOpen(init.io, args[2], .{});
    defer out.close(init.io);
    const b = Build{
        .io = init.io,
        .arena = arena,
        .out = out,
        .root = try out.realPathFileAlloc(init.io, ".", arena),
        .zig = args[3],
    };
    if (mem.eql(u8, args[1], "prepare")) return b.prepare(if (args.len > 4) args[4] else null);
    if (!mem.eql(u8, args[1], "package") or args.len < 5) return error.MissingBuildArguments;
    const nsis = if (args.len > 5) args[5] else blk: {
        if (init.environ_map.get("ProgramFiles(x86)")) |base| {
            const path_name = try std.fs.path.join(arena, &.{ base, "NSIS", "makensis.exe" });
            if (Io.Dir.cwd().access(init.io, path_name, .{})) |_| break :blk path_name else |_| {}
        }
        break :blk "makensis.exe";
    };
    try b.package(try std.fmt.parseInt(usize, args[4], 10), nsis);
}
