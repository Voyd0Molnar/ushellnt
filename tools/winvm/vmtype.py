#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Type text / press keys / screenshot in the WinBoat VM through QMP (US layout).
  vmtype.py text <literal> | keys ret ctrl-a ... | shot out.png
  vmtype.py click X Y [left|right|middle] | move X Y   (screenshot pixels)
  vmtype.py wheel X Y N   (N notches: > 0 up, < 0 down)
  vmtype.py drag X Y X2 Y2   (left button, in small steps)"""
import json, os, socket, subprocess, sys, time
PORT = int(subprocess.run(["podman", "port", "WinBoat", "7149/tcp"], capture_output=True,
                          text=True).stdout.strip().rsplit(":", 1)[1])
BASE = {c: c for c in "abcdefghijklmnopqrstuvwxyz0123456789"}
BASE.update({" ": "spc", "-": "minus", "=": "equal", "[": "bracket_left", "]": "bracket_right",
             "\\": "backslash", ";": "semicolon", "'": "apostrophe", ",": "comma", ".": "dot",
             "/": "slash", "`": "grave_accent"})
SHIFTED = {"!": "1", "@": "2", "#": "3", "$": "4", "%": "5", "^": "6", "&": "7", "*": "8", "(": "9",
           ")": "0", "_": "minus", "+": "equal", "{": "bracket_left", "}": "bracket_right",
           "|": "backslash", ":": "semicolon", '"': "apostrophe", "<": "comma", ">": "dot",
           "?": "slash", "~": "grave_accent"}
def send(f, cmd):
    f.write(json.dumps(cmd) + "\n"); f.flush()
    while True:
        r = json.loads(f.readline())
        if "error" in r: raise SystemExit(r["error"])
        if "return" in r: return r
def combo(f, q):
    send(f, {"execute": "send-key", "arguments": {"keys": [{"type": "qcode", "data": k} for k in q], "hold-time": 30}})
    time.sleep(0.09)
s = socket.create_connection(("127.0.0.1", PORT), timeout=10); f = s.makefile("rw"); f.readline()
send(f, {"execute": "qmp_capabilities"})
cmd, args = sys.argv[1], sys.argv[2:]
if cmd == "text":
    for ch in " ".join(args):
        if ch in BASE: combo(f, [BASE[ch]])
        elif ch.isalpha(): combo(f, ["shift", BASE[ch.lower()]])
        else: combo(f, ["shift", SHIFTED[ch]])
elif cmd == "keys":
    for a in args: combo(f, a.split("-"))
elif cmd in ("click", "move", "wheel", "drag"):
    # Absolute pointer (the VM's USB tablet): 0..32767 over the screen;
    # the screen size comes from the last screenshot.
    W, H = 1280, 800
    try:  # the size of the last screenshot (a PPM: "P6\n<w> <h>\n...")
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "vm-shot.ppm"), "rb") as ppm:
            head = ppm.read(64).split()
            W, H = int(head[1]), int(head[2])
    except (OSError, ValueError, IndexError):
        pass
    def at(x, y):
        return [{"type": "abs", "data": {"axis": "x", "value": int(x) * 32767 // (W - 1)}},
                {"type": "abs", "data": {"axis": "y", "value": int(y) * 32767 // (H - 1)}}]
    x, y = int(args[0]), int(args[1])
    send(f, {"execute": "input-send-event", "arguments": {"events": at(x, y)}})
    time.sleep(0.15)
    if cmd == "drag":
        x2, y2 = int(args[2]), int(args[3])
        def button(down):
            send(f, {"execute": "input-send-event",
                     "arguments": {"events": [{"type": "btn", "data": {"down": down, "button": "left"}}]}})
        button(True)
        time.sleep(0.1)
        for i in range(1, 21):
            send(f, {"execute": "input-send-event",
                     "arguments": {"events": at(x + (x2 - x) * i / 20, y + (y2 - y) * i / 20)}})
            time.sleep(0.03)
        time.sleep(0.1)
        button(False)
    if cmd == "click":
        button = args[2] if len(args) > 2 else "left"
        for down in (True, False):
            send(f, {"execute": "input-send-event",
                     "arguments": {"events": [{"type": "btn", "data": {"down": down, "button": button}}]}})
            time.sleep(0.08)
    if cmd == "wheel":
        n = int(args[2])
        for _ in range(abs(n)):
            for down in (True, False):
                send(f, {"execute": "input-send-event",
                         "arguments": {"events": [{"type": "btn", "data": {"down": down,
                                                   "button": "wheel-up" if n > 0 else "wheel-down"}}]}})
                time.sleep(0.05)
            time.sleep(0.1)
elif cmd == "shot":
    send(f, {"execute": "screendump", "arguments": {"filename": "/tmp/claude-shot.ppm"}})
    tmp = os.path.join(os.path.dirname(os.path.abspath(__file__)), "vm-shot.ppm")
    subprocess.run(["podman", "cp", "WinBoat:/tmp/claude-shot.ppm", tmp], stderr=subprocess.DEVNULL, check=True)
    subprocess.run(["magick", tmp, args[0]], check=True)
s.close()
