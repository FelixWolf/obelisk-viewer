#!/usr/bin/env python3
"""Tries Obelisk Viewer's OSC endpoints, from this computer.

The viewer listens on 127.0.0.1:9000 and sends to 127.0.0.1:9001 (Settings >
Network > OSC; turn OSC on there first). This script is the other side: it
listens on 9001 and sends to 9000.

    python3 osc_test.py selftest          # osc.py on its own, no viewer
    python3 osc_test.py smoke             # read values, pose a bone (only you see it)
    python3 osc_test.py listen            # print what the viewer sends
    python3 osc_test.py query             # /avatar/global, position, rotation, region
    python3 osc_test.py bone mHead        # a joint's position and rotation
    python3 osc_test.py nod               # /avatar/bone/mHead/rotation, then let go
    python3 osc_test.py reach             # /avatar/bone/mWristLeft/ik, then let go
    python3 osc_test.py eyes [seconds]    # /tracking/eye/...: look around, blink
    python3 osc_test.py lids AMOUNT [seconds]  # hold EyesClosedAmount (1 shut; more: further)
    python3 osc_test.py walk [seconds]    # /input/MoveForward
    python3 osc_test.py turn [seconds]    # /input/LookHorizontal
    python3 osc_test.py jump
    python3 osc_test.py typing [seconds]  # /obelisk/typing
    python3 osc_test.py gesture NAME [seconds]
    python3 osc_test.py chat CHANNEL TEXT # /obelisk/chat (channel 0: people nearby read it)
    python3 osc_test.py chatbox TEXT [--send]

Chat, gestures, walking and typing are seen by people nearby; the bone poses
only by you. Eye tracking turns your eyes for you (in third person), and
others see your eyes and head turn towards where they look.
"""

import argparse
import math
import queue
import socket
import struct
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from osc import OSCSerializer, IMMEDIATELY, timeTagToUnix, unixToTimeTag  # noqa: E402

HOST = "127.0.0.1"


class Viewer:
    """Sends to the viewer, and keeps what it sends back."""

    def __init__(self, listen_port, send_port):
        self.serializer = OSCSerializer()
        self.send_port = send_port
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        try:
            self.socket.bind((HOST, listen_port))
        except OSError as e:
            sys.exit(f"Can't listen on {HOST}:{listen_port}: {e}")
        self.socket.settimeout(0.1)
        self.received = queue.Queue()
        self.running = True
        self.thread = threading.Thread(target=self._receive, daemon=True)
        self.thread.start()

    def _receive(self):
        while self.running:
            try:
                data, _ = self.socket.recvfrom(65536)
            except socket.timeout:
                continue
            except OSError:
                break
            try:
                _, messages = self.serializer.unbundle(data)
            except ValueError as e:
                print(f"  (not OSC: {e})")
                continue
            for address, params in messages:
                self.received.put((time.monotonic(), address, params))

    def send(self, address, *params):
        self.socket.sendto(self.serializer.encode(address, *params), (HOST, self.send_port))

    def wait_for(self, address, timeout=2.0):
        """The next message to `address` (others are printed); None on timeout."""
        end = time.monotonic() + timeout
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return None
            try:
                _, got, params = self.received.get(timeout=left)
            except queue.Empty:
                return None
            if got == address:
                return params
            print(f"  (also) {got} {params}")

    def ask(self, address, timeout=2.0):
        self.send(address)
        params = self.wait_for(address, timeout)
        if params is None:
            print(f"{address}: no answer")
        else:
            print(f"{address}: {params}")
        return params

    def drain(self, quiet=False):
        while True:
            try:
                _, address, params = self.received.get_nowait()
            except queue.Empty:
                return
            if not quiet:
                print(f"  {address} {params}")

    def close(self):
        self.running = False
        self.thread.join()
        self.socket.close()


def hold(viewer, address, seconds, value=1):
    viewer.send(address, value)
    time.sleep(seconds)
    viewer.send(address, 0)


def quaternion(axis, degrees):
    """[x, y, z, w] turning `degrees` about `axis`."""
    half = math.radians(degrees) / 2
    x, y, z = axis
    s = math.sin(half)
    return [x * s, y * s, z * s, math.cos(half)]


# --- Commands -------------------------------------------------------------------

def cmd_selftest(_args):
    """osc.py against the bytes the viewer's own tests expect."""
    s = OSCSerializer()
    failures = 0

    def check(name, ok):
        nonlocal failures
        print(("ok    " if ok else "FAIL  ") + name)
        failures += 0 if ok else 1

    check("bool message bytes",
          s.encode("/avatar/parameters/OGB/Pen/TouchSelfClose", True).hex() ==
          "2f6176617461722f706172616d65746572732f4f47422f50656e2f546f75636853656c66436c"
          "6f73650000002c540000")
    every = s.encode("/a", 1, 0.5, "abcd", b"\x01\x02\x03", False, None)
    check("every type's bytes",
          every.hex() == "2f6100002c69667362464e00000000013f00000061626364000000000000000301020300")
    check("every type round trip",
          s.decode(every) == ("/a", [1, 0.5, "abcd", b"\x01\x02\x03", False, None]))
    check("T at the very end", s.decode(s.encode("/t", True)) == ("/t", [True]))

    arrays = s.encode("/v", 2, [1.0, 2.0], "x")
    check("array tags ,i[ff]s", arrays[4:11] == b",i[ff]s")
    check("arrays round trip", s.decode(arrays) == ("/v", [2, [1.0, 2.0], "x"]))
    check("nested arrays", s.decode(s.encode("/n", [1, [2, [3]]])) == ("/n", [[1, [2, [3]]]]))
    check("utf-8 text", s.decode(s.encode("/s", "héllo ✨")) == ("/s", ["héllo ✨"]))
    check("no type tags", s.decode(b"/ping\0\0\0") == ("/ping", []))

    bundle = s.bundle(("/a", 1), ("/b", False))
    ts, messages = s.unbundle(bundle)
    check("bundle, immediately", ts == 0.0 and messages == [("/a", [1]), ("/b", [False])])
    check("time tag is NTP's", struct.unpack_from(">Q", bundle, 8)[0] == IMMEDIATELY)
    now = time.time()
    check("time tag round trip", abs(timeTagToUnix(unixToTimeTag(now)) - now) < 1e-6)
    inner = s.bundle(("/c",), ("/d",))
    outer = bytearray(s.bundle(("/a",), ("/b",)))
    outer += struct.pack(">i", len(inner)) + inner
    _, nested = s.unbundle(bytes(outer))
    check("nested bundles", [a for a, _ in nested] == ["/a", "/b", "/c", "/d"])

    for bad, name in [(b"/a\0\0,i\0\0\0\0", "int cut short"),
                      (b"/a\0\0,[\0\0", "unclosed array"),
                      (b"/a\0\0,z\0\0", "unknown tag")]:
        try:
            s.decode(bad)
            check(f"refuses {name}", False)
        except ValueError:
            check(f"refuses {name}", True)

    print(f"\n{'all passed' if failures == 0 else f'{failures} failed'}")
    return 1 if failures else 0


def cmd_listen(viewer, _args):
    print("Listening; Ctrl+C to stop.")
    try:
        while True:
            try:
                when, address, params = viewer.received.get(timeout=0.5)
            except queue.Empty:
                continue
            print(f"{time.strftime('%H:%M:%S')} {address} {params}")
    except KeyboardInterrupt:
        pass
    return 0


def cmd_query(viewer, _args):
    answers = [viewer.ask(a) for a in
               ("/avatar/global", "/avatar/position", "/avatar/rotation", "/avatar/region")]
    if all(a is None for a in answers):
        print("\nNo answers: is OSC on, and are you logged in?")
        return 1
    return 0


def cmd_bone(viewer, args):
    position = viewer.ask(f"/avatar/bone/{args.name}/position")
    rotation = viewer.ask(f"/avatar/bone/{args.name}/rotation")
    return 0 if position is not None and rotation is not None else 1


def cmd_nod(viewer, args):
    address = "/avatar/bone/mHead/rotation"
    print("Nodding (only you see it)...")
    end = time.monotonic() + args.seconds
    while time.monotonic() < end:
        angle = 20 * math.sin((time.monotonic() % 1.0) * 2 * math.pi)
        viewer.send(address, quaternion((0, 1, 0), angle))  # about the left axis: a nod
        time.sleep(1 / 30)
    viewer.send(address, None)
    print("Let go.")
    return 0


def cmd_reach(viewer, args):
    address = "/avatar/bone/mWristLeft/ik"
    print("Reaching out with the left hand (only you see it)...")
    end = time.monotonic() + args.seconds
    while time.monotonic() < end:
        t = (time.monotonic() % 2.0) * math.pi
        # Avatar space: +X forward, +Y left, +Z up, meters from the root.
        target = [0.35, 0.25 + 0.1 * math.cos(t), 0.35 + 0.1 * math.sin(t)]
        viewer.send(address, 3, target)
        time.sleep(1 / 30)
    viewer.send(address, None)
    print("Let go.")
    return 0


def cmd_eyes(viewer, args):
    """Looks round in a circle, crossing and blinking now and then."""
    print("Eye tracking: looking around (third person to see it)...")
    end = time.monotonic() + args.seconds
    while time.monotonic() < end:
        t = time.monotonic()
        phase = (t % 4.0) / 4.0
        if phase < 0.5:
            # A circle, pitch down and yaw right positive (degrees).
            a = phase * 4 * math.pi
            viewer.send("/tracking/eye/CenterPitchYaw", [15 * math.sin(a), 25 * math.cos(a)])
        elif phase < 0.75:
            # Cross-eyed at 15 cm.
            viewer.send("/tracking/eye/CenterPitchYawDist", [0.0, 0.0, 0.15])
        else:
            # Each eye its own way (Unity axes: +x right, +y up, +z forward).
            viewer.send("/tracking/eye/LeftRightVec", [-0.4, 0.0, 0.9, 0.4, 0.0, 0.9])
        # A blink about every 3 seconds, 0.15 s long.
        viewer.send("/tracking/eye/EyesClosedAmount", 1.0 if (t % 3.0) < 0.15 else 0.0)
        time.sleep(1 / 30)
    print("Stopped; the viewer goes back to its own eyes 10 seconds after.")
    return 0


def cmd_lids(viewer, args):
    """Holds the eyes at an amount closed, to tune the eyelids' angles."""
    print(f"EyesClosedAmount {args.amount} for {args.seconds} s (then open)...")
    end = time.monotonic() + args.seconds
    while time.monotonic() < end:
        viewer.send("/tracking/eye/EyesClosedAmount", args.amount)
        time.sleep(0.1)
    viewer.send("/tracking/eye/EyesClosedAmount", 0.0)
    return 0


def cmd_walk(viewer, args):
    print(f"Walking forward for {args.seconds} s...")
    hold(viewer, "/input/MoveForward", args.seconds)
    return 0


def cmd_turn(viewer, args):
    print(f"Turning right for {args.seconds} s...")
    hold(viewer, "/input/LookHorizontal", args.seconds, 1.0)
    viewer.send("/input/LookHorizontal", 0.0)
    return 0


def cmd_jump(viewer, _args):
    hold(viewer, "/input/Jump", 0.3)
    return 0


def cmd_typing(viewer, args):
    print(f"Typing for {args.seconds} s...")
    viewer.send("/obelisk/typing", 1)
    time.sleep(args.seconds)
    viewer.send("/obelisk/typing", 0)
    return 0


def cmd_gesture(viewer, args):
    address = f"/avatar/gesture/{args.name}"
    viewer.drain(quiet=True)
    viewer.send(address, 1)
    started = viewer.wait_for(address, timeout=5.0)
    print(f"{address}: {started}")
    if started != [1]:
        print("It didn't start: is it one of your active gestures?")
        viewer.send(address, 0)
        return 1
    time.sleep(args.seconds)
    viewer.send(address, 0)  # the key let go
    print("Let go; waiting for it to end...")
    ended = viewer.wait_for(address, timeout=35.0)
    print(f"{address}: {ended}")
    return 0 if ended == [0] else 1


def cmd_chat(viewer, args):
    viewer.send("/obelisk/chat", [args.channel, args.text])
    print(f"Said on channel {args.channel}.")
    return 0


def cmd_chatbox(viewer, args):
    viewer.send("/chatbox/input", args.text, args.send)
    print("Said." if args.send else "Put in the chat field.")
    return 0


def cmd_smoke(viewer, args):
    """What's safe to try anywhere: reading values, and a pose only you see."""
    failures = 0
    print("-- values")
    failures += cmd_query(viewer, args)
    print("-- a bone")
    args.name = "mHead"
    failures += cmd_bone(viewer, args)
    print("-- a pose")
    viewer.send("/avatar/bone/mHead/rotation", quaternion((0, 0, 1), 30))
    time.sleep(0.5)
    turned = viewer.ask("/avatar/bone/mHead/rotation")
    viewer.send("/avatar/bone/mHead/rotation", None)
    print("(the head turned 30 degrees left, then let go)" if turned else "")
    print("-- an unknown gesture answers 0")
    viewer.send("/avatar/gesture/no_such_gesture_here", 1)
    answer = viewer.wait_for("/avatar/gesture/no_such_gesture_here")
    print(f"/avatar/gesture/no_such_gesture_here: {answer}")
    failures += 0 if answer == [0] else 1
    print(f"\n{'all answered' if failures == 0 else f'{failures} without answers'}")
    return 1 if failures else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--listen-port", type=int, default=9001,
                        help="where the viewer sends (its send port; default 9001)")
    parser.add_argument("--send-port", type=int, default=9000,
                        help="where the viewer listens (its listen port; default 9000)")
    commands = parser.add_subparsers(dest="command", required=True)

    commands.add_parser("selftest")
    commands.add_parser("smoke")
    commands.add_parser("listen")
    commands.add_parser("query")
    p = commands.add_parser("bone")
    p.add_argument("name")
    for name, default in (("nod", 3.0), ("reach", 4.0), ("eyes", 8.0), ("walk", 1.0), ("turn", 1.0),
                          ("typing", 3.0)):
        p = commands.add_parser(name)
        p.add_argument("seconds", type=float, nargs="?", default=default)
    p = commands.add_parser("lids")
    p.add_argument("amount", type=float)
    p.add_argument("seconds", type=float, nargs="?", default=10.0)
    commands.add_parser("jump")
    p = commands.add_parser("gesture")
    p.add_argument("name")
    p.add_argument("seconds", type=float, nargs="?", default=1.0,
                   help="how long the key is held")
    p = commands.add_parser("chat")
    p.add_argument("channel", type=int)
    p.add_argument("text")
    p = commands.add_parser("chatbox")
    p.add_argument("text")
    p.add_argument("--send", action="store_true", help="say it (else it's put in the field)")

    args = parser.parse_args()
    if args.command == "selftest":
        return cmd_selftest(args)

    viewer = Viewer(args.listen_port, args.send_port)
    try:
        return globals()[f"cmd_{args.command}"](viewer, args)
    finally:
        time.sleep(0.1)  # let the last send go
        viewer.close()


if __name__ == "__main__":
    sys.exit(main())
