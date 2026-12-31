#!/usr/bin/env python3
"""Build the console port (ARM Linux: glibc 2.29, hard-float, Cortex-A7) with zig cc.

    python3 tools/arm/build.py [--jobs N] [--check] [--sdl DIR] [--file REGEX]

Output: build/arm/doom64.arm (nothing from the ROM is in it; what it plays is the data folder, tools/arm/data.py).
Needs `pip install ziglang`, a static SDL2 for ARM (tools/arm/build_sdl.sh) and Opus's source in build/ (tools/arm/get_opus.sh)."""
import argparse, json, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = os.path.join(ROOT, "build", "arm")
ZIG = [sys.executable, "-m", "ziglang", "cc", "-target", "arm-linux-gnueabihf.2.29", "-mcpu=cortex_a7"]
PROJECT = json.load(open(os.path.join(ROOT, "rxdk.project.json")))["configurations"]["Release"]

# what the console's own files take the place of
GONE = re.compile(r"^(Platform/xbox/.*|src/(r_data|r_phase2|r_phase3|r_lights|i_main|s_sound|sndwav|bc5_decoder)\.c)$")
PLATFORM = ["Platform/arm/" + f for f in ("doom_draw.c", "gpu_draw_arm.c", "arm_sys.c", "arm_window.c", "arm_pads.c", "arm_audio.c", "snd_mix_arm.c", "arm_save.c", "gl_shim.c", "drm_shim.c")]
HOST = ["Platform/arm/" + f for f in ("doom_arm.c", "r_data_arm.c", "r_world_arm.c", "r_sky_arm.c", "hud_arm.c", "s_sound_arm.c")]      # (with the game's headers)
OPUS = "build/opus-1.5.2"
OPUSDEFS = ["OPUS_BUILD", "FIXED_POINT=1", "DISABLE_FLOAT_API", "VAR_ARRAYS", "HAVE_LRINT", "HAVE_LRINTF", "OPUS_ARM_ASM", "OPUS_ARM_INLINE_ASM", "OPUS_ARM_INLINE_EDSP",
            "OPUS_ARM_INLINE_MEDIA", "OPUS_ARM_INLINE_NEON", "OPUS_ARM_MAY_HAVE_NEON_INTR", "OPUS_ARM_PRESUME_NEON_INTR"]
CFLAGS = ["-O2", "-g1", "-ffp-contract=off", "-fno-strict-aliasing", "-fwrapv", "-fsigned-char", "-fno-common", "-mfloat-abi=hard", "-mfpu=neon-vfpv4",
          "-ffunction-sections", "-fdata-sections", "-fno-math-errno", "-fno-stack-protector", "-w",
          "-Wno-error=int-conversion", "-Wno-error=incompatible-pointer-types", "-Wno-error=implicit-function-declaration", "-Wno-error=implicit-int",
          "-Wno-error=incompatible-function-pointer-types", "-Wno-error=return-mismatch"]
DEFS = PROJECT["defines"] + ["TARGET_ARM=1", "_GNU_SOURCE"]


def sources():
    return [s for s in PROJECT["sources"] if not GONE.match(s)]


def opus():
    """the decoder's sources, by Opus's own lists"""
    out = []
    for mk, names in (("celt_sources.mk", ("CELT_SOURCES", "CELT_SOURCES_ARM_NEON_INTR")), ("silk_sources.mk", ("SILK_SOURCES", "SILK_SOURCES_ARM_NEON_INTR", "SILK_SOURCES_FIXED", "SILK_SOURCES_FIXED_ARM_NEON_INTR")),
                      ("opus_sources.mk", ("OPUS_SOURCES",))):
        text = open(os.path.join(ROOT, OPUS, mk)).read().replace("\\\n", " ")
        for n in names:
            m = re.search(r"^%s *= *(.*)$" % n, text, re.M)
            out += [OPUS + "/" + s for s in m.group(1).split()] if m else []
    return [s for s in out if not re.search(r"encoder|enc_API|_enc|encode|repacketizer|multistream|projection|mapping_matrix|src/analysis|mlp", s) or re.search(r"silk/(dec|.*_dec)", s)]


def command(src, obj, sdl, extra=()):
    inc = lambda ps: ["-I" + (p if os.path.isabs(p) else os.path.join(ROOT, p)) for p in ps]
    defs = DEFS
    if src.startswith(OPUS):
        c = ["-std=gnu11"] + inc([OPUS + "/" + d for d in ("include", "celt", "silk", "silk/fixed", "src", ".")])
        defs = OPUSDEFS
    elif src in PLATFORM:
        c = ["-std=gnu23"] + inc(["Platform/arm", "Platform/arm/gl", OPUS + "/include", sdl])
    else:
        c = ["-std=gnu17"] + inc(["Platform/arm/game", "Platform/arm", "src", "Platform/arm/gl"])
    return ZIG + CFLAGS + ["-D" + d for d in defs] + list(extra) + c + ["-c", src, "-o", obj, "-MD", "-MF", obj + ".d"]


def fresh(obj, cmd):
    try:
        if open(obj + ".cmd").read() != "\n".join(cmd):
            return False
        t = os.path.getmtime(obj)
        deps = open(obj + ".d").read().replace("\\\n", " ").split(":", 1)[1].split()
        return all(os.path.getmtime(d if os.path.isabs(d) else os.path.join(ROOT, d)) <= t for d in deps)
    except (OSError, IndexError):
        return False


def build(jobs, sdl, check=False, only=None, extra=(), out=OUT):
    obj = os.path.join(out, "obj")
    os.makedirs(obj, exist_ok=True)
    srcs = sources() + HOST + PLATFORM + opus()

    def comp(s):
        o = os.path.join(obj, s.replace("/", "__") + ".o")
        cmd = command(s, o, sdl, extra)
        if fresh(o, cmd):
            return s, o, 0, ""
        r = subprocess.run(cmd, capture_output=True, text=True, cwd=ROOT)
        if r.returncode == 0:
            open(o + ".cmd", "w").write("\n".join(cmd))
        return s, o, r.returncode, r.stderr
    todo = [s for s in srcs if not only or re.search(only, s)]
    bad, objs = 0, []
    with ThreadPoolExecutor(jobs) as ex:
        for s, o, rc, err in ex.map(comp, todo):
            objs.append(o)
            if rc:
                bad += 1
                print("FAIL", s)
                print("\n".join([l for l in err.splitlines() if "error" in l][:8]))
    if bad or check or only:
        print("compiled %d, failed %d" % (len(todo) - bad, bad))
        return None if bad else objs
    exe = os.path.join(out, "doom64.arm")
    # SDL's KMS/DRM driver calls libdrm, gbm and EGL; on the console all of those come from libmali.so.1. The program names it as a library it needs; for the
    # link, a stand-in of that name exports whatever the first link found undefined (the real one is used at run time).
    stub = os.path.join(out, "stub")
    os.makedirs(stub, exist_ok=True)
    rsp = os.path.join(out, "objs.rsp")
    open(rsp, "w").write("\n".join('"%s"' % o for o in objs) + "\n")

    def link(names):
        with open(os.path.join(stub, "stub.c"), "w") as f:
            f.write("int doom64_mali_stub;\n" + "".join("void %s(void){}\n" % n for n in names))
        subprocess.run(ZIG + ["-shared", "-Wl,-soname,libmali.so.1", "-o", os.path.join(stub, "libmali.so.1"), os.path.join(stub, "stub.c")], check=True)
        return subprocess.run(ZIG + ["-o", exe, "@" + rsp, os.path.join(sdl, "libSDL2.a"), "-Wl,--image-base=0x20000000", "-Wl,--gc-sections", "-L" + stub,
                              "-Wl,--no-as-needed", "-l:libmali.so.1", "-lm", "-lpthread", "-ldl", "-lrt"], capture_output=True, text=True)
    r = link([])
    if r.returncode:
        names = sorted(set(re.findall(r"undefined symbol: (\w+)", r.stderr)))
        if names and all(re.match(r"(drm|gbm_|egl|EGL)", n) for n in names):
            r = link(names)
        elif names:
            print("undefined:", " ".join(names))
            return None
    if r.returncode:
        print("\n".join(r.stderr.splitlines()[:40]))
        return None
    # the one with the symbols is for reading crash reports (tools/arm/test/where.sh); the console gets the same program without them
    os.replace(exe, exe + ".sym")
    subprocess.run([os.environ.get("STRIP", "arm-linux-gnueabihf-strip"), "-s", "-o", exe, exe + ".sym"], check=True)
    print("linked %s, %d bytes" % (exe, os.path.getsize(exe)))
    return objs


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--jobs", type=int, default=os.cpu_count() or 2)
    ap.add_argument("--check", action="store_true", help="compile only")
    ap.add_argument("--file", help="compile only what matches")
    ap.add_argument("--sdl", default=os.environ.get("DOOM64_SDL", os.path.expanduser("~/arm/sdl")))
    a = ap.parse_args()
    if not build(a.jobs, a.sdl, a.check, a.file):
        sys.exit(1)


if __name__ == "__main__":
    main()
