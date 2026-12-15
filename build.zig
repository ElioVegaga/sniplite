//
// build.zig
//
// Unified cross-platform Zig build graph for macOS and Windows.
//

const std = @import("std");

// Resource generators always run on the build host, including cross builds.
fn host_tool(b: *std.Build, name: []const u8, source: []const u8) *std.Build.Step.Compile {
    return b.addExecutable(.{
        .name = name,
        .root_module = b.createModule(.{
            .root_source_file = b.path(source),
            .target = b.graph.host,
        }),
    });
}

// Attach architecture-appropriate hand-scheduled SIMD assembly to a module.
fn add_simd_assembly(b: *std.Build, mod: *std.Build.Module, arch: std.Target.Cpu.Arch) void {
    switch (arch) {
        .aarch64 => mod.addAssemblyFile(b.path("src/core/asm/arm64/pixel_neon.S")),
        .x86_64 => mod.addAssemblyFile(b.path("src/core/asm/x86_64/pixel_avx2.S")),
        else => {},
    }
}

// Build the shared core and the selected native host.
pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{
        .default_target = if (b.graph.host.result.os.tag == .windows)
            .{ .cpu_arch = .x86_64, .os_tag = .windows, .abi = .gnu, .cpu_model = .baseline }
        else
            .{},
    });
    const optimize: std.builtin.Optimize = b.option(std.builtin.Optimize, "optimize", "Optimization mode (default: small)") orelse switch (b.graph.release_mode) {
        .fast => .fast,
        .safe => .safe,
        else => .small,
    };
    const is_release = (optimize != .debug);
    const os_tag = target.result.os.tag;
    const arch = target.result.cpu.arch;
    const generate = b.addRunArtifact(host_tool(b, "labels", "scripts/labels.zig"));
    generate.addFileArg(b.path("src/core/labels.tsv"));
    generate.addFileArg(b.path(if (os_tag == .macos) "src/platform/macos/labels.tsv" else "src/platform/windows/labels.tsv"));
    const labels = b.createModule(.{ .root_source_file = generate.addOutputFileArg2("labels.zig", .{}) });
    _ = generate.addOutputFileArg2("labels.zlib", .{});

    // Match the app bundle's deployment target even on newer build hosts.
    var app_target = target;
    if (os_tag == .macos and target.query.os_version_min == null) {
        var query = target.query;
        query.os_tag = .macos;
        query.os_version_min = .{ .semver = .{ .major = 14, .minor = 0, .patch = 0 } };
        app_target = b.resolveTargetQuery(query);
    }

    // 1. Shared Zig core static library (exports snip_core_* via C ABI).
    const core_mod = b.createModule(.{
        .root_source_file = b.path("src/core/main.zig"),
        .target = app_target,
        .optimize = optimize,
        .link_libc = true,
        .strip = is_release,
        .unwind_tables = if (is_release and os_tag != .windows) .none else null,
    });
    add_simd_assembly(b, core_mod, arch);
    core_mod.addImport("labels", labels);

    const core_lib = b.addLibrary(.{
        .name = "sniplite_core",
        .linkage = .static,
        .root_module = core_mod,
    });
    if (compact_windows(app_target, optimize)) {
        core_lib.lto = .full;
        core_mod.omit_frame_pointer = true;
    }
    core_lib.link_function_sections = is_release;
    core_lib.link_data_sections = is_release;
    b.step("core", "Build the shared core library").dependOn(&b.addInstallArtifact(core_lib, .{}).step);

    // 2. Native platform executable linking the shared Zig core.
    const package = b.step("package", "Build distribution packages for the current platform");
    const prefix = b.graph.path(.install_prefix, "");
    // Report size growth without forcing slower code into a release.
    const target_bytes: usize = if (os_tag == .windows) 500 * 1024 else 560 * 1024;
    const budget = b.fmt("{d}", .{target_bytes});
    if (os_tag == .macos) {
        // Apple's linker coalesces Objective-C metadata and compact unwind
        // entries. Keep the same Zig core and build graph for both platforms.
        core_lib.bundle_compiler_rt = true;
        const link = b.addSystemCommand(&.{ "xcrun", "clang", "-arch", if (arch == .aarch64) "arm64" else "x86_64", "-mmacosx-version-min=14.0", "-fobjc-arc", "-Wall", "-Wextra" });
        if (is_release) {
            // Share the arm64 objc_msgSend tail across selector stubs.
            if (arch == .aarch64) link.addArg("-Wl,-objc_stubs_small");
            link.addArgs(&.{ if (optimize == .fast) "-O3" else "-Oz", "-fvisibility=hidden", "-Wl,-dead_strip", "-Wl,-dead_strip_dylibs", "-Wl,-no_exported_symbols", "-Wl,-x" });
        } else link.addArg("-g");
        link.addArg("-I");
        link.addDirectoryArg(b.path("include"));
        for ([_][]const u8{ "snip_core", "snip_types", "snip_platform" }) |name|
            link.addFileInput(b.path(b.fmt("include/{s}.h", .{name})));
        link.addFileInput(b.path("src/platform/macos/macos_platform.h"));
        link.addArg("-lz");
        for ([_][]const u8{ "main", "config", "update", "permissions", "capture", "compositor", "text", "image", "io", "ocr", "record" }) |name|
            link.addFileArg(b.path(b.fmt("src/platform/macos/macos_{s}.m", .{name})));
        link.addArtifactArg2(core_lib, .{});
        for ([_][]const u8{
            "Cocoa",                  "Security",         "QuartzCore",   "CoreGraphics",      "CoreVideo",
            "CoreMedia",              "AVFoundation",     "AudioToolbox", "CoreText",          "ImageIO",
            "UniformTypeIdentifiers", "ScreenCaptureKit", "Carbon",       "ServiceManagement", "ApplicationServices",
        }) |framework| link.addArgs(&.{ "-framework", framework });
        link.addArg("-o");
        const binary = link.addOutputFileArg2("sniplite", .{});
        b.getInstallStep().dependOn(&b.addInstallBinFile(binary, "sniplite").step);

        const icon = b.addRunArtifact(host_tool(b, "icon", "scripts/macos/icon.zig"));
        icon.addFileArg(b.path("res/sniplite.ico"));
        const bundle = b.addSystemCommand(&.{ "bash", "scripts/macos/package.sh" });
        bundle.addFileArg(binary);
        bundle.addFileArg(icon.addOutputFileArg2("sniplite.icns", .{}));
        bundle.addDirectoryArg(prefix);
        bundle.addArg(budget);
        bundle.step.dependOn(b.getInstallStep());
        package.dependOn(&bundle.step);
    } else if (os_tag == .windows) {
        const packager = host_tool(b, "package", "scripts/windows/package.zig");
        const ids = generate.addOutputFileArg2("win_labels.h", .{});
        const plain = windows_app(b, app_target, optimize, core_lib);
        plain.root_module.addIncludePath(ids.dirname());
        b.installArtifact(plain);

        const dist = windows_step(b, packager, "package");
        dist.addArg(budget);
        if (b.option([]const u8, "makensis", "Path to the NSIS compiler")) |path|
            dist.addArg(path);
        dist.step.dependOn(&b.addInstallBinFile(plain.getEmittedBin(), "sniplite.exe").step);
        package.dependOn(&dist.step);
    } else {
        package.dependOn(&b.addFail("Packaging requires Windows or macOS").step);
    }
}

fn windows_step(b: *std.Build, packager: *std.Build.Step.Compile, stage: []const u8) *std.Build.Step.Run {
    const run = b.addRunArtifact(packager);
    run.addArg(stage);
    run.addDirectoryArg(b.graph.path(.install_prefix, ""));
    run.addArg(b.graph.zig_exe);
    return run;
}

fn compact_windows(target: std.Build.ResolvedTarget, optimize: std.builtin.Optimize) bool {
    const t = target.result;
    return optimize == .small and t.os.tag == .windows and t.cpu.arch == .x86_64 and t.abi == .gnu;
}

fn windows_app(
    b: *std.Build,
    app_target: std.Build.ResolvedTarget,
    optimize: std.builtin.Optimize,
    core_lib: *std.Build.Step.Compile,
) *std.Build.Step.Compile {
    const is_release = optimize != .debug;
    const app_mod = b.createModule(.{
        .target = app_target,
        .optimize = optimize,
        .link_libc = true,
        .strip = is_release,
    });
    app_mod.addIncludePath(b.path("include"));

    const app = b.addExecutable(.{
        .name = "sniplite",
        .root_module = app_mod,
    });
    app.root_module.linkLibrary(core_lib);
    if (is_release) app.link_gc_sections = true;

    const small = compact_windows(app_target, optimize);
    if (small) {
        // Zig's COFF runtime groups unrelated float conversions and transcendental
        // functions into one object. Only three helpers are missing from UCRT.
        app.bundle_compiler_rt = false;
        app_mod.addAssemblyFile(b.path("src/platform/windows/win_probe.S"));
        app_mod.addCSourceFile(.{
            .file = b.path("src/platform/windows/win_rt.c"),
            .flags = &.{ "-Oz", "-fno-builtin-sinf", "-fno-builtin-cosf" },
        });
    }
    const win_flags = [_][]const u8{
        "-std=c11",
        if (optimize == .fast) "-O3" else "-Oz",
        "-ffunction-sections",
        "-fdata-sections",
        "-Wall",
        "-Wextra",
        "-D_WIN32_WINNT=0x0A00",
        "-DWINVER=0x0A00",
    };
    app_mod.addCSourceFiles(.{
        .files = &.{
            "src/platform/windows/win_main.c",
            "src/platform/windows/win_config.c",
            "src/platform/windows/win_update.c",
            "src/platform/windows/win_cli.c",
            "src/platform/windows/win_capture.c",
            "src/platform/windows/win_bitmap.c",
            "src/platform/windows/win_compositor.c",
            "src/platform/windows/win_present.c",
            "src/platform/windows/win_text.c",
            "src/platform/windows/win_io.c",
            "src/platform/windows/win_preferences.c",
            "src/platform/windows/win_record.c",
            "src/platform/windows/win_record_ui.c",
            "src/platform/windows/win_wgc.c",
            "src/platform/windows/win_hdr.c",
            "src/platform/windows/win_ocr.c",
            "src/platform/windows/win_offline.c",
            "src/platform/windows/ocr/module.c",
        },
        .flags = if (small) &(win_flags ++ [_][]const u8{ "-flto", "-fomit-frame-pointer" }) else &win_flags,
    });
    app_mod.addWin32ResourceFile(.{
        .file = b.path("src/platform/windows/sniplite.rc"),
        .include_paths = &.{b.path("res")},
    });
    app_mod.linkSystemLibrary("kernel32", .{});
    app_mod.linkSystemLibrary("winhttp", .{});
    app_mod.linkSystemLibrary("bcrypt", .{});
    app_mod.linkSystemLibrary("user32", .{});
    app_mod.linkSystemLibrary("gdi32", .{});
    app_mod.linkSystemLibrary("dwmapi", .{});
    app_mod.linkSystemLibrary("uxtheme", .{});
    app_mod.linkSystemLibrary("shell32", .{});
    app_mod.linkSystemLibrary("comdlg32", .{});
    app_mod.linkSystemLibrary("advapi32", .{});
    app_mod.linkSystemLibrary("imm32", .{});
    app_mod.linkSystemLibrary("ole32", .{});
    app_mod.linkSystemLibrary("uuid", .{});
    app_mod.linkSystemLibrary("api-ms-win-core-winrt-l1-1-0", .{});
    app_mod.linkSystemLibrary("api-ms-win-core-winrt-string-l1-1-0", .{});
    app.subsystem = .windows;
    return app;
}
