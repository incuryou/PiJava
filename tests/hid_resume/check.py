"""Linux HID regression. DEVKITPRO=/path/to/sdk python3 -B check.py SOURCE_ROOT FRESH_OUTPUT

Reuses the sibling synthetic MIDlet, the real pause/load paths, and extracts
the Switch control branches. No external ROM, save, or controller required.
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "pause_snapshot"))
import check as lifecycle

ORIGINAL = ("ordinary", "simultaneous", "newheld", "lheld", "focusheld", "preheld")
EXTRA = ("isolated", "fresh-transition", "drop-other", "handoff", "split",
         "swallow", "touch", "multi-touch", "high-bit")


def replace_once(text, old, new):
    if text.count(old) != 1:
        raise ValueError("probe source changed: " + old)
    return text.replace(old, new)


def controls(h):
    def part(a, b):
        return lifecycle.part(h, a, b)

    # Extract the production sample and resume call verbatim. Skip unrelated
    # output, shell services and menu actions. Fail closed on unknown actions.
    cpp = """#include "ui/input_router.h"
static void change_current_game_setting(){check(false,"unexpected settings page");}
"""
    cpp += part("static bool update_keymap_editor(u64 down", "    if((down&(HidNpadButton_L|HidNpadButton_R))")
    cpp += part("    const auto previous_page=g_keymap_editor.page;",
                "    if(g_keymap_editor.page==host_keymap::Page::Keymap && !g_keymap_pro_attempted)")
    cpp += """
    if(result==host_keymap::Result::Close)close_keymap(held,focus_paused);
    else check(result==host_keymap::Result::None,"covered editor path only");
    return false;
}
static u64 last_hold=0;
static void pad(u64 raw,bool focused=true,int contacts=0){
    u64 down=raw & ~last_hold,held=raw;
    struct { int count; } launcher_touch{contacts};
    const auto pad_sample_us=paint_clock_us();
    const bool was_open=g_keymap_editor.open;
    const int starts=field("starts");
    const auto raw_down=down;
"""
    cpp += part("        if(in_game && !focused && !focus_paused)", "        host_lifecycle_poll242();")
    cpp += """
    if(!focused){host_ui::surface_input.resume();return;}
    last_hold=raw;
    const auto modal=host_ui::active_modal(in_game!=0,false,false,false,false,false,g_keymap_editor.open,g_exit_sheet);
"""
    cpp += part("        if(host_ui::surface_input.sample(", "        if(cancel_reload)down|=")
    cpp += part("        g_keymap_blocked &= held;", "        if(g_instant_reload.pending() && (down&HidNpadButton_B))")
    cpp += """
    check(!g_instant_reload.hold_surface()&&!g_exit_sheet&&!g_l3_reload_preflight.active&&!g_pending_l3_save.request,"idle HID path");
    do {
        if(in_game && g_keymap_editor.open) {
"""
    cpp += part("            if(!resume_host_from_l3(down,held,focus_paused||!focused)",
                "                host_io_hook::l3_session().clear();")
    cpp += """
              check(false,"unexpected exit action");
            }
            continue;
        }
"""
    cpp += part("        if(in_game && !g_switch_exit_requested && !VMS_PLAT(g_exit_sheet) && (down&HidNpadButton_StickL))",
                "        if (!in_game) {")
    cpp += part("            if(VMS_EXEC(g_midlet_state)==MidletState::Paused&&!startup_live())\n                block_game_keys(held|down);",
                "            if(try_game_text_input(")
    cpp += part("            static std::set<int> codes;\n            codes=mapped_codes(held);",
                "            if(ks!=last_ks) {")
    cpp += next(x for x in h.splitlines() if "g_keymap_tracker.update(codes,[pad_sample_us]" in x) + "\n"
    cpp += """
    }while(false);
    service();
    std::cout<<"PAD raw_down="<<raw_down<<" raw_held="<<raw<<" filtered_down="<<down<<" filtered_held="<<held
      <<" menu_before="<<was_open<<" menu_after="<<g_keymap_editor.open<<" starts="<<starts<<"->"<<field("starts")
      <<" host="<<VMS_PLAT(g_host_paused)<<" audio_paused="<<VMS_PLAT(g_audio).paused()<<" pressed="<<field("presses")
      <<" contacts="<<contacts<<std::endl;
}
"""
    return cpp.replace("VMS_PLAT(g_exit_sheet)", "g_exit_sheet") + (HERE / "controls.inc").read_text()


def build(src, out, sdk):
    lifecycle.compile_probe(src, out, fixture_only=True)
    h = (src / "src/platform/switch_host.inc").read_text()
    cpp = (out / "probe.cpp").read_text()
    hid = (sdk / "libnx/include/switch/services/hid.h").read_text()
    bits = re.findall(r"(HidNpadButton_\w+)\s*=\s*BITL\((\d+)\)", hid)
    if not bits:
        raise ValueError("libnx HID constants not found")
    constants = [f"constexpr u64 {name}=1ull<<{bit};" for name, bit in bits]
    for direction in ("Up", "Down", "Left", "Right"):
        keys = "|".join("HidNpadButton_" + prefix + direction for prefix in ("", "StickL", "StickR"))
        constants.append(f"constexpr u64 HidNpadButton_Any{direction}={keys};")
    cpp = re.sub(r"^constexpr u64 HidNpadButton_A=.*$", "\n".join(constants), cpp, flags=re.M)
    cpp = re.sub(r"^static constexpr u64 HidNpadButton_X=.*$", "", cpp, flags=re.M)
    cpp = replace_once(cpp, "static struct{void clear(){}}g_keymap_tracker;",
                       "static host_keymap::Tracker g_keymap_tracker;")
    cpp = replace_once(cpp, "static bool standard_game_keys(){return false;}",
                       "static host_keymap::Config g_keymap_active;\n" +
                       lifecycle.part(h, "static bool standard_game_keys() {", "static void block_game_keys("))
    cpp = cpp[:cpp.index("#ifdef PAUSE_PROBE_L3")] + controls(h) + cpp[cpp.index("int main(int argc, char** argv) {"):]
    cpp = replace_once(cpp, '        invoke("requestResume");\n        service();\n        if (host) {',
                       '        if(mode!="host") invoke("requestResume");\n        service();\n        if (host) {')
    before = '    if (paused && mode != "guest-request") {'
    cpp = replace_once(cpp, before, '    if(mode=="live") exercise_extra(false,true,std::string(getenv("SEQUENCE")).substr(6));\n' + before)
    (out / "probe.cpp").write_text(cpp)
    subprocess.run(["g++", "-std=c++17", "-O0", "-g0", "-fexceptions", "-fno-rtti",
                    "--param=ggc-min-expand=15", "--param=ggc-min-heapsize=32768", "-pthread",
                    "-I", src / "src", "-I", src / "tests", "-I", out,
                    "probe.cpp", "puff.o", "-ldl", "-o", "probe"], cwd=out, check=True, timeout=300)


def matrix(src, out, original):
    total = failures = 0
    for sequence in ORIGINAL if original else ("extra-" + name for name in EXTRA):
        print("SEQ", sequence, flush=True)
        base = out / sequence
        base.mkdir()
        for f in ("PauseOwner.jar", "probe"):
            (base / f).symlink_to(out / f)
        os.environ["SEQUENCE"] = sequence
        modes = ("host", "guest") if original else ("host", "guest", "live")
        if sequence == "ordinary":
            modes += ("release", "host-request", "retry")
        for mode in modes:
            for route in ("list", "l3"):
                for jit in ("0", "1"):
                    for slot in ("main", "journal"):
                        status = lifecycle.run_case(src, base, None, mode, route, slot, jit)
                        failures += int(status != "PASS")
                        total += 1
    print(f'{"original" if original else "extended"} run={total} passed={total-failures} failed={failures}', flush=True)
    return failures


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("src", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    src, out = args.src.resolve(), args.out.resolve()
    sdk = Path(os.environ["DEVKITPRO"]).resolve()
    out.mkdir(parents=True, exist_ok=False)
    build(src, out, sdk)
    return int(matrix(src, out, True) + matrix(src, out, False) != 0)


if __name__ == "__main__":
    raise SystemExit(main())
