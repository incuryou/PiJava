#!/usr/bin/env python3
"""Rebuild Java APIs, matching bundled examples, and the desktop VM or Switch NRO.

Each bundled JAR whose name matches examples/<name> is recompiled independently.
Manifest and all non-class resources are preserved byte for byte. Bundled JARs
without matching sources are retained unchanged and listed in the build output.
Mix/Wide.class and Old/Jsr.class are explicit hand-written bytecode fixtures,
retained unchanged; all other classes in matching examples are replaced.
"""
import json
import argparse
from contextlib import contextmanager
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
VERSION = "0.2.130-R53-f3d-V8-menu-r4-fit12"
# NACP has only 15 usable UTF-8 bytes.
NACP_VERSION = "0.2.130-R53-F12"
# These legacy raw-opcode regression fixtures deliberately have no Java source.
EXAMPLE_BYTECODE_FIXTURES = {"Mix.jar": ("Wide.class",), "Old.jar": ("Jsr.class",)}


class BuildError(Exception):
    pass


def executable(name):
    found = shutil.which(str(name))
    if not found:
        raise BuildError("required executable not found: " + str(name))
    return found


def run(label, arguments):
    print(label, flush=True)
    print("COMMAND " + json.dumps([str(arg) for arg in arguments]), flush=True)
    subprocess.run([str(arg) for arg in arguments], cwd=ROOT, check=True)


def java_compiler(override):
    if override:
        return [executable(override)]
    javac = shutil.which("javac")
    if javac:
        return [javac]
    java = executable("java")
    probe = subprocess.run([java, "-m", "jdk.compiler/com.sun.tools.javac.Main", "-version"],
                           cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if probe.returncode:
        raise BuildError("javac is missing and java has no jdk.compiler module; install a JDK")
    return [java, "-m", "jdk.compiler/com.sun.tools.javac.Main"]


@contextmanager
def build_lock():
    BUILD.mkdir(parents=True, exist_ok=True)
    # Native compilation and ROMFS staging must see the same Java generation.
    with (BUILD / ".build.lock").open("a+b") as lock:
        lock.seek(0)
        try:
            if os.name == "nt":
                import msvcrt
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise BuildError("Another build is using this source tree") from error
        yield


def invalidate_release_report():
    """Called under build_lock, before any release inputs are replaced."""
    report = BUILD / "release-verification.json"
    if report.is_symlink() or (report.exists() and not report.is_file()):
        raise BuildError("Expected a regular release-verification.json")
    if not report.exists() or not report.stat().st_size:
        return
    try:
        prior = json.loads(report.read_bytes())
    except ValueError as error:
        raise BuildError("Invalid existing release-verification.json") from error
    if not isinstance(prior, dict) or not isinstance(prior.get("passed"), bool):
        raise BuildError("Expected a verification report at " + str(report))
    if prior["passed"]:
        if not isinstance(prior.get("nro_sha256"), str):
            raise BuildError("Unexpected positive report at " + str(report))
        # Remove only the generated default verdict. Named --out snapshots
        # are historical evidence and are never scanned or changed by builds.
        report.unlink()


def rebuild_java(compiler):
    with build_lock():
        _rebuild_java(compiler)


def _rebuild_java(compiler):
    from java_api_metadata import outputs

    sources = sorted((ROOT / "java").rglob("*.java"))
    if not sources:
        raise BuildError("no bundled Java sources found")
    # An empty bootclasspath prevents accidental linkage against the host JDK.
    # Compile everything at once so java.lang and the rest come from this tree.
    temporary = Path(tempfile.mkdtemp(prefix="java-", dir=BUILD))
    remove_work = True
    try:
        boot = temporary / "empty-bootclasspath"
        classes = temporary / "classes"
        boot.mkdir()
        classes.mkdir()
        run("Rebuilding bundled Java library (Java 8 bytecode)", compiler + [
            "-source", "8", "-target", "8", "-encoding", "UTF-8",
            "-bootclasspath", boot, "-classpath", boot,
            "-sourcepath", ROOT / "java", "-d", classes,
        ] + sources)
        try:
            metadata, reviewed = outputs(ROOT, classes, temporary / "reference")
        except (ValueError, RuntimeError, zipfile.BadZipFile) as error:
            raise BuildError(str(error)) from error

        changes = [(ROOT / "romfs" / "classes", classes)]
        for index, (path, content) in enumerate(metadata.items()):
            data = content.encode("utf-8")
            if not path.is_file() or path.read_bytes() != data:
                staged = temporary / f"metadata-{index}"
                staged.write_bytes(data)
                changes.append((path, staged))
        invalidate_release_report()
        applied = []
        retired = []
        archive = None
        try:
            # The desktop VM loads external romfs/classes at run time. Preserve an older
            # executable away from its launch path if its Java bindings are superseded.
            if len(changes) > 1:
                for executable in (BUILD / "j2mevm", BUILD / "j2mevm.exe"):
                    if not executable.is_file():
                        continue
                    if archive is None:
                        archive = Path(tempfile.mkdtemp(prefix="superseded-java-", dir=BUILD))
                    backup = archive / executable.name
                    executable.rename(backup)
                    retired.append((executable, backup))
            for index, (path, staged) in enumerate(changes):
                previous = temporary / f"previous-{index}"
                if path.exists():
                    path.rename(previous)
                applied.append((path, staged, previous))
                staged.rename(path)
        except OSError:
            try:
                for path, staged, previous in reversed(applied):
                    if path.exists():
                        path.rename(staged)
                    if previous.exists():
                        previous.rename(path)
                for path, backup in reversed(retired):
                    backup.rename(path)
            except OSError as error:
                remove_work = False
                raise BuildError(f"Java output rollback failed; recovery files are in {temporary}: {error}") from error
            raise
    finally:
        if remove_work:
            shutil.rmtree(temporary)
    print("Rebuilt romfs/classes and API metadata from all bundled Java sources", flush=True)
    if archive is not None:
        print(f"Superseded desktop binaries are in {archive}", flush=True)
    if not reviewed:
        print("M3G native API trust disabled because the Java sources differ from the reviewed set", flush=True)


def verify_frozen_java():
    from java_api_metadata import outputs

    with tempfile.TemporaryDirectory(prefix="java-verify-", dir=BUILD) as directory:
        try:
            metadata, _ = outputs(ROOT, ROOT / "romfs/classes", Path(directory), frozen=True)
        except (ValueError, RuntimeError, zipfile.BadZipFile) as error:
            raise BuildError(str(error)) from error
        for path, expected in metadata.items():
            if not path.is_file() or path.read_text(encoding="utf-8") != expected:
                raise BuildError(f"Frozen Java API metadata differs: {path.relative_to(ROOT)}. Rebuild the Java API.")
    print("Verified frozen Java API classes and metadata", flush=True)


def rebuild_examples(compiler):
    examples = ROOT / "examples"
    library = ROOT / "romfs" / "classes"
    directories = {path.name.lower(): path for path in examples.iterdir() if path.is_dir()}
    jars = sorted((ROOT / "romfs" / "jar").glob("*.jar"))
    preserved = []
    with tempfile.TemporaryDirectory(prefix="examples-", dir=BUILD) as temporary:
        staging = Path(temporary)
        replacements = []
        for jar in jars:
            source_dir = directories.get(jar.stem.lower())
            sources = sorted(source_dir.rglob("*.java")) if source_dir else []
            if not sources:
                preserved.append(jar.name)
                continue
            classes = staging / jar.stem / "classes"
            classes.mkdir(parents=True)
            fixtures = EXAMPLE_BYTECODE_FIXTURES.get(jar.name, ())
            fixture_dir = staging / jar.stem / "fixtures"
            fixture_dir.mkdir()
            with zipfile.ZipFile(jar) as original:
                for name in fixtures:
                    if name not in original.namelist():
                        raise BuildError("missing intentional bytecode fixture: " + jar.name + "/" + name)
                    (fixture_dir / name).write_bytes(original.read(name))
            classpath = os.pathsep.join((str(library), str(fixture_dir)))
            run("Rebuilding example " + jar.stem, compiler + [
                "-source", "8", "-target", "8", "-encoding", "UTF-8",
                "-bootclasspath", library, "-classpath", classpath,
                "-sourcepath", source_dir, "-implicit:none", "-d", classes,
            ] + sources)
            # Replace the entire class set: an overlay would retain removed inner classes.
            entries = {}
            with zipfile.ZipFile(jar) as original:
                for entry in original.infolist():
                    if not entry.filename.endswith(".class") or entry.filename in fixtures:
                        entries[entry.filename] = original.read(entry)
            for compiled in sorted(classes.rglob("*.class")):
                entries[compiled.relative_to(classes).as_posix()] = compiled.read_bytes()
            rebuilt = staging / jar.name
            with zipfile.ZipFile(rebuilt, "w", compression=zipfile.ZIP_STORED) as archive:
                names = sorted(entries, key=lambda name: (name != "META-INF/MANIFEST.MF", name))
                for name in names:
                    info = zipfile.ZipInfo(name, date_time=(1980, 1, 1, 0, 0, 0))
                    info.create_system = 3
                    info.external_attr = (0o40755 if name.endswith("/") else 0o100644) << 16
                    archive.writestr(info, entries[name])
            replacements.append((rebuilt, jar))
        # Compile every matching example before changing any bundled JAR.
        for rebuilt, destination in replacements:
            rebuilt.replace(destination)
    print("Rebuilt " + str(len(replacements)) + " bundled example JARs", flush=True)
    if preserved:
        print("Retained bundled JARs without matching source: " + ", ".join(preserved), flush=True)


def desktop(cc, cxx, guarded_clock_yield=False, resource_worker_idle=False,
            canvas_deadline_wait60=False, guarded_clock_yield60=False, elapsed_yield60=False,
            array_period_poll60=False, tight_field_clock60=False, deadline_yield60=False,
            published_clock60=False, palette_lookup60=False, resource_worker_idle60=False,
            audio_worker_idle60=False, compact_small_monospace=False, hidden_canvas_idle60=False,
            canvas_yield_deadline60=False, offline_connect_retry60=False, zero_sleep_deadline60=False,
            loader_retry60=False, experimental_indexed_array_read=False, input_edge_idle60=False):
    trial = ["-DJ2ME_OPT_GUARDED_CLOCK_YIELD=1"] if guarded_clock_yield else []
    if resource_worker_idle:
        trial.append("-DJ2ME_OPT_RESOURCE_WORKER_IDLE=1")
    if resource_worker_idle60:
        trial.append("-DJ2ME_OPT_RESOURCE_WORKER_IDLE60=1")
    if audio_worker_idle60:
        trial.append("-DJ2ME_OPT_AUDIO_WORKER_IDLE60=1")
    if input_edge_idle60:
        trial.append("-DJ2ME_OPT_INPUT_EDGE_IDLE60=1")
    if hidden_canvas_idle60:
        trial.append("-DJ2ME_OPT_HIDDEN_CANVAS_IDLE60=1")
    if canvas_yield_deadline60:
        trial.append("-DJ2ME_OPT_CANVAS_YIELD_DEADLINE60=1")
    if offline_connect_retry60:
        trial.append("-DJ2ME_OPT_OFFLINE_CONNECT_RETRY60=1")
    if zero_sleep_deadline60:
        trial.append("-DJ2ME_OPT_ZERO_SLEEP_DEADLINE60=1")
    if loader_retry60:
        trial.append("-DJ2ME_OPT_LOADER_RETRY60=1")
    if compact_small_monospace:
        trial.append("-DJ2ME_OPT_COMPACT_SMALL_MONOSPACE=1")
    if canvas_deadline_wait60:
        trial.append("-DJ2ME_OPT_CANVAS_DEADLINE_WAIT60=1")
    if guarded_clock_yield60:
        trial.append("-DJ2ME_OPT_GUARDED_CLOCK_YIELD60=1")
    if elapsed_yield60:
        trial.append("-DJ2ME_OPT_ELAPSED_YIELD60=1")
    if array_period_poll60:
        trial.append("-DJ2ME_OPT_ARRAY_PERIOD_POLL60=1")
    if tight_field_clock60:
        trial.append("-DJ2ME_OPT_TIGHT_FIELD_CLOCK60=1")
    if deadline_yield60:
        trial.append("-DJ2ME_OPT_DEADLINE_YIELD60=1")
    if published_clock60:
        trial.append("-DJ2ME_OPT_PUBLISHED_CLOCK60=1")
    if palette_lookup60:
        trial.append("-DJ2ME_OPT_PALETTE_LOOKUP60=1")
    if experimental_indexed_array_read:
        trial.append("-DJ2ME_EXPERIMENTAL_INDEXED_ARRAY_READ=1")
    objects = BUILD / "desktop"
    objects.mkdir(parents=True, exist_ok=True)
    cxx_flags = ["-O2", "-ffile-prefix-map=" + str(ROOT) + "=.", "-std=c++17", "-fno-exceptions",
                 "-I" + str(ROOT / "src")]
    run("Compiling desktop VM", [cxx, *trial, *cxx_flags, "-DJ2ME_VERSION=\"" + VERSION + "\"",
        "-DJ2ME_SEPARATE_RASTER_LINE", "-c", ROOT / "src/j2mevm.cpp", "-o", objects / "j2mevm.o"])
    run("Compiling desktop raster lines", [cxx, *cxx_flags, "-c", ROOT / "src/raster_line.cpp",
        "-o", objects / "raster_line.o"])
    run("Compiling DEFLATE helper", [cc, "-O2", "-ffile-prefix-map=" + str(ROOT) + "=.", "-std=c11", "-c", ROOT / "src" / "puff.c",
        "-o", objects / "puff.o"])
    output = BUILD / "j2mevm"
    run("Linking desktop VM", [cxx, objects / "j2mevm.o", objects / "raster_line.o", objects / "puff.o", "-ldl", "-o", output])
    print("Built " + str(output), flush=True)


def switch_tools(no_nacp):
    configured = os.environ.get("DEVKITPRO")
    if not configured:
        raise BuildError("--switch requires DEVKITPRO pointing to your devkitPro installation")
    dkp = Path(configured).expanduser().resolve()
    required_files = [dkp / "libnx" / "switch.specs", dkp / "libnx" / "switch.ld",
                      dkp / "libnx" / "include" / "switch.h", dkp / "libnx" / "lib" / "libnx.a"]
    programs = {
        "cc": dkp / "devkitA64" / "bin" / "aarch64-none-elf-gcc",
        "cxx": dkp / "devkitA64" / "bin" / "aarch64-none-elf-g++",
        "romfs": dkp / "tools" / "bin" / "build_romfs",
        "nro": dkp / "tools" / "bin" / "elf2nro",
    }
    if not no_nacp:
        programs["nacp"] = dkp / "tools" / "bin" / "nacptool"
    missing = [str(path) for path in required_files if not path.is_file()]
    for name, path in list(programs.items()):
        if not path.is_file() or not os.access(path, os.X_OK):
            missing.append(str(path))
        else:
            programs[name] = str(path)
    if missing:
        raise BuildError("--switch requires devkitA64, libnx, and switch-tools; missing:\n  "
                         + "\n  ".join(missing))
    return dkp, programs


def verify_nro(path, nacp_expected, icon_path=None):
    with path.open("rb") as binary:
        header = binary.read(0x80)
        if len(header) != 0x80 or header[0x10:0x14] != b"NRO0":
            raise BuildError("elf2nro output has no valid NRO header")
        asset_start = struct.unpack_from("<I", header, 0x18)[0]
        binary.seek(asset_start)
        assets = binary.read(0x38)
        if len(assets) != 0x38 or assets[:4] != b"ASET":
            raise BuildError("NRO asset header is missing")
        nacp_offset, nacp_size, romfs_offset, romfs_size = struct.unpack_from("<QQQQ", assets, 0x18)
        size = path.stat().st_size
        if icon_path is not None:
            icon_offset, icon_size = struct.unpack_from("<QQ", assets, 8)
            icon = icon_path.read_bytes()
            if not icon or icon_size != len(icon) or icon_offset < 0x38 or asset_start + icon_offset + icon_size > size:
                raise BuildError("NRO does not contain the expected icon")
            binary.seek(asset_start + icon_offset)
            if binary.read(icon_size) != icon:
                raise BuildError("Embedded NRO icon differs from source asset")
        if romfs_size == 0 or romfs_offset < 0x38 or asset_start + romfs_offset + romfs_size > size:
            raise BuildError("NRO does not contain a valid nonempty embedded ROMFS")
        if nacp_expected and (nacp_size != 0x4000 or nacp_offset < 0x38
                              or asset_start + nacp_offset + nacp_size > size):
            raise BuildError("NRO does not contain a valid embedded NACP")


def stage_switch_romfs(destination):
    """Production Switch classes, bitmap fonts, skins and shaders; no example JARs."""
    # Stage separately so desktop regression fixtures remain available.
    if destination.exists():
        shutil.rmtree(destination)
    destination.mkdir(parents=True)
    for directory in ("classes", "font", "skins", "ui", "shaders"):
        if directory == "shaders" and not (ROOT / "romfs" / directory).exists():
            continue
        shutil.copytree(ROOT / "romfs" / directory, destination / directory)
    return destination


def write_generated(path, text):
    # Preserve identical CRLF/LF source pins; a UI build must not reformat them.
    if path.exists() and path.read_bytes().replace(b"\r\n", b"\n") == text.encode("utf-8"):
        return
    path.write_text(text, encoding="utf-8")


def build_filter_shaders(dkp):
    """Offline only: ship DKSH modules, never a runtime GLSL compiler."""
    uam = executable(dkp / "tools/bin/uam")
    output = ROOT / "romfs/shaders"
    output.mkdir(parents=True, exist_ok=True)
    expanded = BUILD / "switch/shaders"
    expanded.mkdir(parents=True, exist_ok=True)
    math = (ROOT / "src/presentation/gpu_filter_math.inc").read_text()
    pins = ["#pragma once", "// Generated by tools/build.py from the exact UAM stage outputs.",
            "// Runtime accepts only these complete modules before deko3d parses DKSH.",
            "namespace j2me_present { namespace gpu_filter {",
            "struct ShaderAsset { unsigned bytes; const char* sha256; };"]
    for stage in ("vert", "frag"):
        source = (ROOT / ("shaders/filter." + stage)).read_text()
        source = source.replace('#include "gpu_filter_math.inc"', math)
        path = expanded / ("filter." + stage)
        path.write_text(source)
        module = output / ("filter." + stage + ".dksh")
        run("Compiling offline GPU filter " + stage, [uam, "-s", stage, "-o", module, path])
        data = module.read_bytes()
        pins.append('constexpr ShaderAsset ' + stage + '_asset = {' + str(len(data)) + ', "' + hashlib.sha256(data).hexdigest() + '"};')
    pins += ["}}", ""]
    write_generated(ROOT / "src/presentation/gpu_filter_assets.h", "\n".join(pins))
    m3g_pins = ['#pragma once', '// Generated from complete, stage-specific UAM modules.',
                'namespace m3g_gpu { namespace shader_assets {']
    for name, stage in (("m3g", "vert"), ("m3g", "frag"), ("m3g_skin", "comp")):
        module = output / (name + "." + stage + ".dksh")
        run("Compiling M3G GPU " + stage, [uam, "-s", stage, "-o", module,
                                         ROOT / "shaders" / (name + "." + stage)])
        data = module.read_bytes()
        m3g_pins.append('constexpr j2me_present::gpu_filter::ShaderAsset ' + stage +
                        ' = {' + str(len(data)) + ', "' + hashlib.sha256(data).hexdigest() + '"};')
    m3g_pins += ['}}', '']
    write_generated(ROOT / "src/m3g_gpu_shader_assets.h", "\n".join(m3g_pins))



def switch(dkp, tools, args):
    objects = BUILD / "switch"
    objects.mkdir(parents=True, exist_ok=True)
    arch = ["-march=armv8-a+crc+crypto", "-mtune=cortex-a57", "-mtp=soft", "-fPIE"]
    common = ["-O2", "-ffp-contract=off", "-g1", "-DJ2ME_VERSION=\"" + VERSION + "\"", "-ffile-prefix-map=" + str(ROOT) + "=.", "-fstack-usage", "-ffunction-sections", "-fdata-sections", "-D__SWITCH__"] + arch
    # Keep the SDK's absolute path out of DWARF and the GNU Build ID.
    # Only GCC's collection thresholds change; native optimization stays at -O2.
    common += ["-fdebug-prefix-map=" + str(dkp) + "=/opt/devkitpro",
               "--param=ggc-min-expand=15", "--param=ggc-min-heapsize=32768"]
    if args.guarded_clock_yield:
        common.append("-DJ2ME_OPT_GUARDED_CLOCK_YIELD=1")
    if args.canvas_deadline_wait60:
        common.append("-DJ2ME_OPT_CANVAS_DEADLINE_WAIT60=1")
    if args.guarded_clock_yield60:
        common.append("-DJ2ME_OPT_GUARDED_CLOCK_YIELD60=1")
    if args.elapsed_yield60:
        common.append("-DJ2ME_OPT_ELAPSED_YIELD60=1")
    if args.array_period_poll60:
        common.append("-DJ2ME_OPT_ARRAY_PERIOD_POLL60=1")
    if args.tight_field_clock60:
        common.append("-DJ2ME_OPT_TIGHT_FIELD_CLOCK60=1")
    if args.deadline_yield60:
        common.append("-DJ2ME_OPT_DEADLINE_YIELD60=1")
    if args.published_clock60:
        common.append("-DJ2ME_OPT_PUBLISHED_CLOCK60=1")
    if args.palette_lookup60:
        common.append("-DJ2ME_OPT_PALETTE_LOOKUP60=1")
    if args.experimental_indexed_array_read:
        common.append("-DJ2ME_EXPERIMENTAL_INDEXED_ARRAY_READ=1")
    if args.resource_worker_idle60:
        common.append("-DJ2ME_OPT_RESOURCE_WORKER_IDLE60=1")
    if args.audio_worker_idle60:
        common.append("-DJ2ME_OPT_AUDIO_WORKER_IDLE60=1")
    if args.input_edge_idle60:
        common.append("-DJ2ME_OPT_INPUT_EDGE_IDLE60=1")
    if args.hidden_canvas_idle60:
        common.append("-DJ2ME_OPT_HIDDEN_CANVAS_IDLE60=1")
    if args.canvas_yield_deadline60:
        common.append("-DJ2ME_OPT_CANVAS_YIELD_DEADLINE60=1")
    if args.offline_connect_retry60:
        common.append("-DJ2ME_OPT_OFFLINE_CONNECT_RETRY60=1")
    if args.zero_sleep_deadline60:
        common.append("-DJ2ME_OPT_ZERO_SLEEP_DEADLINE60=1")
    if args.loader_retry60:
        common.append("-DJ2ME_OPT_LOADER_RETRY60=1")
    if args.compact_small_monospace:
        common.append("-DJ2ME_OPT_COMPACT_SMALL_MONOSPACE=1")
    gpu = not args.switch_cpu_only
    if gpu:
        for required in [dkp / 'libnx/include/deko3d.h', dkp / 'libnx/lib/libdeko3d.a']:
            if not required.is_file():
                raise BuildError('GPU presentation build requires deko3d; install switch-dev/deko3d or pass --switch-cpu-only: ' + str(required))
        common.append('-DJ2ME_ENABLE_DEKO3D')
        build_filter_shaders(dkp)
    portlibs=dkp/"portlibs"/"switch"
    for lib in ("avformat","avcodec","avutil","swresample","dav1d","bz2","z"):
        if not (portlibs/"lib"/("lib"+lib+".a")).is_file():
            raise BuildError("Compressed audio backend requires devkitPro library: "+lib)
    includes = ["-I" + str(dkp / "libnx" / "include"), "-I" + str(ROOT / "src"), "-I"+str(portlibs/"include")]
    cxx_flags = common + includes + ["-std=gnu++17", "-fno-rtti"]
    run("Compiling Switch VM", [tools["cxx"], *cxx_flags, "-fexceptions", "-DJ2ME_SEPARATE_RASTER_LINE",
        "-c", ROOT / "src/j2mevm.cpp", "-o", objects / "j2mevm.o"])
    run("Compiling Switch raster lines", [tools["cxx"], *cxx_flags, "-fno-exceptions",
        "-c", ROOT / "src/raster_line.cpp", "-o", objects / "raster_line.o"])
    run("Compiling Switch DEFLATE helper", [tools["cc"]] + common + [
        "-std=gnu11", "-c", ROOT / "src" / "puff.c", "-o", objects / "puff.o"])
    elf = objects / "j2mevm.elf"
    run("Linking Switch ELF", [tools["cxx"]] + arch + [
        "-specs=" + str(dkp / "libnx" / "switch.specs"), objects / "j2mevm.o", objects / "raster_line.o", objects / "puff.o",
        "-L" + str(dkp / "libnx" / "lib")] + (["-ldeko3d"] if gpu else []) + ["-L"+str(portlibs/"lib"),"-Wl,--start-group","-lavformat","-lavcodec","-lswresample","-lavutil","-ldav1d","-lbz2","-lz","-Wl,--end-group","-lnx", "-o", elf])
    romfs = objects / "romfs.bin"
    romfs.unlink(missing_ok=True)
    release_assets = stage_switch_romfs(objects / "romfs-release")
    run("Packing production ROMFS without example JARs", [tools["romfs"], release_assets, romfs])
    if not romfs.is_file() or romfs.stat().st_size == 0:
        raise BuildError("build_romfs did not create a nonempty ROMFS image")
    output = BUILD / ("J2me-vm-" + VERSION + ".nro")
    icon = ROOT / "assets" / "icon.jpg"
    if not icon.is_file():
        raise BuildError("Missing app icon: " + str(icon))
    arguments = [tools["nro"], elf, output, "--romfs=" + str(romfs), "--icon=" + str(icon)]
    if not args.no_nacp:
        nacp = objects / "j2mevm.nacp"
        nacp.unlink(missing_ok=True)
        run("Creating NACP metadata", [tools["nacp"], "--create", args.app_title,
            args.app_author, NACP_VERSION, nacp])
        arguments.append("--nacp=" + str(nacp))
    output.unlink(missing_ok=True)
    run("Creating Switch NRO", arguments)
    verify_nro(output, not args.no_nacp, icon)
    print("Built " + str(output), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--switch", action="store_true", help="build Switch NRO instead of desktop VM; requires DEVKITPRO")
    parser.add_argument("--switch-cpu-only", action="store_true", help="omit optional deko3d presentation backend from Switch build")
    parser.add_argument("--guarded-clock-yield", action="store_true", help="enable the experimental bounded idle wait in Native mode guarded clock/yield loops")
    parser.add_argument("--resource-worker-idle", action="store_true", help="build the Linux-only Native experiment; opt in at run time with J2ME_RESOURCE_WORKER_IDLE=1")
    parser.add_argument("--resource-worker-idle60", action="store_true", help="defer verified idle resource workers in 60 fps mode")
    parser.add_argument("--audio-worker-idle60", action="store_true", help="defer verified idle audio command workers in 60 fps mode")
    parser.add_argument("--input-edge-idle60", action="store_true", help="defer stationary input-edge polls at 60 fps")
    parser.add_argument("--hidden-canvas-idle60", action="store_true", help="defer verified read-only worker loops while their Canvas is hidden at 60 fps")
    parser.add_argument("--canvas-yield-deadline60", action="store_true", help="bound host waits in verified visible Canvas deadline-yield loops at 60 fps")
    parser.add_argument("--offline-connect-retry60", action="store_true", help="back off repeated failures from the bundled offline Connector at 60 fps")
    parser.add_argument("--zero-sleep-deadline60", action="store_true", help="bound host waits in verified zero-sleep deadline loops at 60 fps")
    parser.add_argument("--loader-retry60", action="store_true", help="defer repeated loader retries when the original progress counter stalls at 60 fps")
    parser.add_argument("--compact-small-monospace", action="store_true", help="use compact horizontal cells for MIDP small monospace fonts")
    parser.add_argument("--canvas-deadline-wait60", action="store_true", help="enable bounded uncontended Canvas deadline waits in 60 fps mode")
    parser.add_argument("--guarded-clock-yield60", action="store_true", help="enable bounded clock and yield waits in verified 60 fps loops")
    parser.add_argument("--elapsed-yield60", action="store_true", help="enable bounded clock waits in verified elapsed-time yield loops")
    parser.add_argument("--array-period-poll60", action="store_true", help="enable experimental idle waits in verified 60 fps array-period loops")
    parser.add_argument("--tight-field-clock60", action="store_true", help="enable bounded waits in verified 60 fps elapsed-time clock loops")
    parser.add_argument("--deadline-yield60", action="store_true", help="enable bounded waits before verified original yield loop deadlines at 60 fps")
    parser.add_argument("--published-clock60", action="store_true", help="enable bounded waits before verified tight clock loops that publish the sampled time at 60 fps")
    parser.add_argument("--palette-lookup60", action="store_true", help="batch verified byte-to-palette loops in 60 fps paint callbacks")
    parser.add_argument("--experimental-indexed-array-read", action="store_true", help="experiment with interpreter index/array-load fusion; lookahead can slow arithmetic-heavy methods")
    parser.add_argument("--frozen-java", action="store_true", help="validate and reuse supplied romfs/classes and API metadata; skip Java and example rebuilds")
    parser.add_argument("--javac", metavar="EXECUTABLE", help="Java compiler executable (default: javac, then java jdk.compiler)")
    parser.add_argument("--cc", default=os.environ.get("CC", "gcc"), metavar="EXECUTABLE", help="desktop C compiler")
    parser.add_argument("--cxx", default=os.environ.get("CXX", "g++"), metavar="EXECUTABLE", help="desktop C++ compiler")
    parser.add_argument("--no-nacp", action="store_true", help="omit optional Switch application metadata")
    parser.add_argument("--app-title", default="Pi Java模拟器", help="Switch NACP title")
    parser.add_argument("--app-author", default="乔治的蛋", help="Switch NACP author")
    args = parser.parse_args()
    try:
        if args.resource_worker_idle and (args.switch or not sys.platform.startswith("linux")):
            raise BuildError("--resource-worker-idle is available only for Linux desktop builds")
        if args.switch:
            dkp, tools = switch_tools(args.no_nacp)
            os.environ["DEVKITPRO"] = str(dkp)
            from check_switch_env import inspect_toolchain
            try:
                environment = inspect_toolchain(dkp, not args.switch_cpu_only, not args.no_nacp)
            except (ValueError, subprocess.SubprocessError) as error:
                raise BuildError(str(error)) from error
        else:
            cc, cxx = executable(args.cc), executable(args.cxx)
        if any(not (ROOT / item['path']).is_file() for item in json.loads((ROOT/'assets-reuse.json').read_text())['files']):
            raise BuildError("Original font dependencies missing. Run: python3 tools/restore_assets.py /path/to/your-original-0.2.31-source.zip")
        with build_lock():
            if args.switch:
                invalidate_release_report()
                (BUILD / "switch-toolchain.json").write_text(json.dumps(environment, indent=2) + "\n")
            if args.frozen_java:
                verify_frozen_java()
            else:
                compiler = java_compiler(args.javac)
                _rebuild_java(compiler)
                if not args.switch:
                    rebuild_examples(compiler)
            if args.switch:
                switch(dkp, tools, args)
            else:
                desktop(cc, cxx, args.guarded_clock_yield, args.resource_worker_idle,
                        args.canvas_deadline_wait60, args.guarded_clock_yield60, args.elapsed_yield60,
                        args.array_period_poll60, args.tight_field_clock60, args.deadline_yield60, args.published_clock60,
                        args.palette_lookup60, args.resource_worker_idle60, args.audio_worker_idle60,
                        args.compact_small_monospace, args.hidden_canvas_idle60, args.canvas_yield_deadline60,
                        args.offline_connect_retry60, args.zero_sleep_deadline60, args.loader_retry60,
                        experimental_indexed_array_read=args.experimental_indexed_array_read, input_edge_idle60=args.input_edge_idle60)
    except subprocess.CalledProcessError as error:
        print("Build failed: " + Path(error.cmd[0]).name + " exited with status " + str(error.returncode), file=sys.stderr)
        return 1
    except (BuildError, OSError) as error:
        print("Build failed: " + str(error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
