"""Native fixture inputs shared by the serial and compile-ahead test runners."""
import platform
import sys


def supported(name):
    return name != "JitFallthroughChecks" or (
        sys.platform.startswith("linux") and platform.machine().lower() in ("x86_64", "aarch64"))


def compiler_inputs(name, uses_puff, puff, raster_line):
    objects = [puff] if uses_puff else []
    flags = []
    if raster_line is not None and (uses_puff or name in ("RasterPrimitivesChecks", "RasterLineChecks")):
        flags.append("-DJ2ME_SEPARATE_RASTER_LINE")
        objects.append(raster_line)
    if name in ("MenuAcquireLogChecks", "MenuIoChecks", "MenuPackChecks", "MenuBrowseIoChecks",
                "M3GAsyncImageTargetChecks", "MenuPackFillChecks", "MenuSubmitPolicyChecks", "MenuIconPageChecks", "MenuPageStressChecks"):
        objects.append("-pthread")
    if name == "Compat217Checks":
        objects.append("-Wl,--wrap=statvfs")
    return flags, objects


def invocations(name, root, classes, directory):
    """Return a stable result suffix and argv for each isolated fixture run."""
    api = str(root / "romfs/classes")
    if name == "InstantStateChecks":
        return [("", [str(classes)])]
    if name == "Compat217Checks":
        return [("", [str(classes), api, directory])]
    if name == "MenuSortChecks":
        return [("", [directory])]
    if name == "M3GAsyncImageTargetChecks":
        return [("", [str(classes), api])]
    if name == "Micro3DTargetBridgeChecks":
        return [("", [api])]
    if name == "J2S5PayloadChecks":
        return [("", [str(root / "tests/runtime_fit23/fixtures/finished-thread-fit22.j2s")])]
    if name == "GuardedPeerWaitChecks":
        return [(f"/{key}/{cap}", [str(key), str(cap)]) for key in (53,54,55) for cap in (0,30,60)]
    if name == "NativeGcRecoveryChecks":
        return [("/"+case, [case,str(classes),api]) for case in ("clean","fatal")]
    if name == "StartupDisplayableChecks":
        modes = ("canvas","form","textbox","unfinished","derived","boundaries","monitor","stale")
        return [("/"+case, [case,str(classes),api]) for case in modes]
    return [("", [])]
