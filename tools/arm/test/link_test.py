#!/usr/bin/env python3
"""link_test.py OUT -- the console program with an off-screen Mesa context instead of SDL's video half (testsdl.c, testgame.c), from the objects build.py
made, for qemu-arm. The EGL headers come from KHR (an SDL source's src/video/khronos)."""
import os, re, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, os.path.dirname(HERE))
import build as B
out = sys.argv[1]; D = os.environ.get("DOOM64_OUT", B.OUT); W = os.path.join(D, "test"); os.makedirs(W, exist_ok=True)
SDL = os.environ.get("DOOM64_SDL", os.path.expanduser("~/arm/sdl"))
base = B.ZIG + B.CFLAGS + ["-D" + d for d in B.DEFS]
plat = ["-I" + os.path.join(B.ROOT, p) for p in ("Platform/arm", "Platform/arm/gl")] + ["-I" + SDL]
def cc(path, inc):
    o = os.path.join(W, os.path.basename(path) + ".o"); subprocess.check_call(base + inc + ["-c", path, "-o", o], cwd=B.ROOT); return o
src = open(os.path.join(HERE, "testsdl.c")).read()
sdl = sum([["--redefine-sym", "SDL_%s=TS_%s" % (n, n)] for n in sorted(set(re.findall(r"\bTS_(\w+)\(", src)))], [])
objs = [cc(os.path.join(HERE, "testsdl.c"), ["-I", os.environ.get("KHR", SDL)] + plat), cc(os.path.join(HERE, "testgame.c"), ["-I" + os.path.join(B.ROOT, p) for p in ("Platform/arm/game", "Platform/arm", "src")])]
for s in B.sources() + B.HOST + B.PLATFORM + B.opus():
    b = s.replace("/", "__") + ".o"; o = os.path.join(D, "obj", b); red = []
    if s in B.PLATFORM: red = list(sdl)
    if s.endswith("doom_arm.c"): red = ["--redefine-sym", "arm_frame_done=T_frame_done", "--redefine-sym", "arm_pad_read=T_pad"]
    if s == "src/d_main.c": red = ["--redefine-sym", "D_SplashScreen=T_splash"]
    if s == "src/w_wad.c": red = ["--redefine-sym", "R_ShowNotice=T_notice"]
    if s.endswith("arm_sys.c"): red += ["--redefine-sym", "arm_audio_init=T_audio_init"]
    if red: n = os.path.join(W, b); subprocess.check_call(["arm-linux-gnueabihf-objcopy"] + red + [o, n]); o = n
    objs.append(o)
r = subprocess.run(B.ZIG + ["-o", out] + objs + [os.path.join(SDL, "libSDL2.a"), "-Wl,--image-base=0x20000000", "-Wl,--gc-sections", "-L" + os.path.join(D, "stub"), "-Wl,--no-as-needed", "-l:libmali.so.1", "-lm", "-lpthread", "-ldl", "-lrt"], capture_output=True, text=True)
if r.returncode: print(r.stderr[-4000:]); sys.exit(1)
print("linked", out)
