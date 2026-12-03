#!/usr/bin/env python3
"""Check the fixed physical input windows. --vm uses the normal Linux desktop interpreter."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import build


def run(directory, vm, games):
    directory.mkdir(parents=True, exist_ok=True)
    root = build.ROOT
    cxx = os.environ.get("CXX", "g++")
    flags = ["-O2", "-std=c++17"]
    compiler_dir = root
    if os.name == "nt":
        manifest = subprocess.check_output([cxx, "-print-file-name=default-manifest.o"], text=True).strip()
        if " " in manifest and Path(manifest).is_file():
            compiler_dir = Path(manifest).resolve().parent
            flags.insert(0, "-B./")
    standalone = directory / ("gesture-checks.exe" if os.name == "nt" else "gesture-checks")
    subprocess.run([cxx, *flags, root / "tests/native_gesture_checks.cpp", "-o", standalone], cwd=compiler_dir, check=True)
    subprocess.run([standalone], cwd=directory, check=True)
    if not vm:
        return
    classes = directory / "classes"
    classes.mkdir(exist_ok=True)
    api = root / "romfs/classes"
    subprocess.run([*build.java_compiler(None), "-source", "8", "-target", "8", "-bootclasspath", api,
                    "-classpath", api, "-d", classes, root / "tests/java/NativeGestureTimestampFixture.java"],
                   cwd=directory, check=True)
    puff = directory / "puff.o"
    subprocess.run([os.environ.get("CC", "gcc"), "-O2", "-c", root / "src/puff.c", "-o", puff], check=True)
    program = directory / "gesture-vm"
    subprocess.run([cxx, *flags, "-fno-exceptions", root / "tests/native_gesture_vm_checks.cpp",
                    puff, "-pthread", "-ldl", "-o", program], cwd=compiler_dir, check=True)
    subprocess.run([program, api, classes], cwd=directory, check=True)
    for jar, canvas, updater in games:
        subprocess.run([program, api, Path(jar).resolve(), canvas, updater], cwd=directory, check=True)


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--vm", action="store_true")
    ap.add_argument("--build-dir", type=Path)
    ap.add_argument("--game", nargs=3, action="append", default=[], metavar=("JAR", "CANVAS", "UPDATER"))
    args = ap.parse_args()
    if args.build_dir:
        run(args.build_dir.resolve(), args.vm or bool(args.game), args.game)
    else:
        with tempfile.TemporaryDirectory(prefix="pijava-input-") as tmp:
            run(Path(tmp).resolve(), args.vm or bool(args.game), args.game)
