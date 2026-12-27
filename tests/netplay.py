#!/usr/bin/env python3
"""Two "cars" in one network find each other and play a deathmatch: tests/netplay.c, twice. Linux only.

  python tests/netplay.py        needs: pip install ziglang; unshare, nsenter and ip (util-linux, iproute2)

Each car has a network of its own beside the Wi-Fi, with the default route, as head units do. The checksum of the
players after every tic has to be the same in both, else the games have come apart. Not tested here: Winsock, the
packet filter and the list of adapters of a real unit (src/firewall.c, src/lan.c)."""
import glob
import os
import re
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(HERE, "build", "netplay")
EXE = os.path.join(OUT, "car")
WS2 = "WSAStartup WSAGetLastError socket bind closesocket ioctlsocket setsockopt sendto recvfrom gethostbyname".split()
ALONE, HOST, JOIN, BACK, GAME = 1001, 1002, 1003, 1004, 1100
OFF, MENU, SEARCH, WAIT = 0, 1, 2, 3
UP, LEFT, FIRE, F10 = 0xAD, 0xAC, 0xA3, 0xC4


def build():
    inc = os.path.join(OUT, "inc")
    os.makedirs(inc, exist_ok=True)
    spec = open(os.path.join(HERE, "ihu", "ws2.spec")).read()
    protos = [ln for ln in spec.splitlines() if ln.endswith(");") and ln[0] != "#"]
    assert sorted(re.search(r"(\w+)\(", p)[1] for p in protos) == sorted(WS2), "ws2.spec has other functions now"
    with open(os.path.join(inc, "imports_ws2.h"), "w") as f:
        f.write("\n".join(["#define %s ws_%s" % (n, n) for n in WS2] + protos) + "\n")
    open(os.path.join(inc, "SDL_mixer.h"), "w").close()      # i_sound.c asks for it and needs nothing from it
    cc = [sys.executable, "-m", "ziglang", "cc", "-target", "x86-linux-musl", "-O1", "-g", "-w", "-I", inc, "-I", os.path.join(HERE, "engine"), "-I", os.path.join(HERE, "src"),
          "-fsigned-char", "-fwrapv", "-fno-strict-aliasing", "-fno-sanitize=undefined", "-DFEATURE_SOUND", "-DDOOMGENERIC_RESX=320", "-DDOOMGENERIC_RESY=200"]
    files = [(f, []) for f in glob.glob(os.path.join(HERE, "engine", "*.c"))] + [(os.path.join(HERE, "src", f), []) for f in ("game.c", "lobby.c", "sound.c")]
    files.append((os.path.join(HERE, "tests", "netplay.c"), []))
    jobs = []
    for f, extra in files:
        name = os.path.basename(f)
        if name == "m_menu.c": extra = ["-DI_Quit=game_quit"]
        if name == "i_system.c": extra = ["-Dsystem=no_system", "-Dexit=engine_exit"]
        jobs.append(cc + extra + ["-c", f, "-o", os.path.join(OUT, name + ".o")])
    with ThreadPoolExecutor(8) as pool:
        for r in pool.map(lambda j: subprocess.run(j, capture_output=True, text=True), jobs):
            if r.returncode: sys.exit(r.stderr)
    subprocess.check_call(cc + ["-static", "-o", EXE] + [j[-1] for j in jobs] + ["-lm", "-lpthread"])


class Car:
    def __init__(self, name, pid, **env):
        home = os.path.join(OUT, sys.argv[1], name)
        os.makedirs(home, exist_ok=True)
        self.name, self.tics, self.lobby, self.at, self.failed = name, {}, None, {}, False
        self.err = open(os.path.join(home, "stderr.txt"), "w")
        self.p = subprocess.Popen(["nsenter", "-t", str(pid), "-n", EXE, os.path.join(HERE, "wad", "doom1.wad")], cwd=home, env=dict(os.environ, **env),
                                  stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.err, text=True, bufsize=1)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for ln in self.p.stdout:
            kind, _, rest = ln.rstrip("\n").partition(" ")
            if kind == "tic":
                n, players, total = rest.split()
                self.tics[int(n)] = (int(players), total)
            elif kind == "lobby":
                state, _, text = rest.partition(" ")
                games, _, note = text.partition("|")
                self.lobby = (int(state), [g for g in games.split(",")], note)
            elif kind == "at":
                self.at = {k: int(v) for k, v in (x.split("=") for x in rest.split())}
            elif kind == "failed":
                self.failed = True

    def say(self, text): self.p.stdin.write(text + "\n")
    def tap(self, code): self.say("key %d 1" % code)
    def hold(self, code, seconds): self.say("key %d 1" % code); time.sleep(seconds); self.say("key %d 0" % code); time.sleep(0.15)
    def state(self): return self.lobby and self.lobby[0]
    def end(self): self.p.kill(); self.p.wait(); self.err.close()

    def quit_game(self):
        """F10, yes. Not through the menu, which opens where it was left"""
        self.hold(F10, .1)
        self.hold(FIRE, .1)


fails = []


def check(what, ok):
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    if not ok: fails.append(what)
    return ok


def until(test, seconds=15):
    end = time.time() + seconds
    while time.time() < end:
        try:
            if test(): return True
        except (KeyError, IndexError): pass
        time.sleep(0.05)
    return False


def same(a, b, what, least=100):
    both = sorted(set(a.tics) & set(b.tics))
    two = [t for t in both if a.tics[t][0] == b.tics[t][0] == 2]
    bad = [t for t in both if a.tics[t] != b.tics[t]]
    check("%s: %d tics with two players, the same in both%s" % (what, len(two), ", but not from tic %d on" % bad[0] if bad else ""), len(two) >= least and not bad)


def meet(host, guest, what):
    host.tics.clear(); guest.tics.clear()
    host.tap(HOST)
    check(what + ": the host waits", until(lambda: host.state() == WAIT))
    if guest.state() != SEARCH: guest.tap(JOIN)
    t = time.time()
    if not check(what + ": the guest finds it", until(lambda: guest.state() == SEARCH and guest.lobby[1][0].startswith("JOIN 192.168.43."))): return
    print("      after %.1f s, %s" % (time.time() - t, guest.lobby[1][0]))
    guest.tap(GAME)
    check(what + ": both are in a deathmatch", until(lambda: all(c.at["net"] and c.at["connected"] and c.at["dm"] == 1 and c.at["level"] and c.tics for c in (host, guest))))
    check(what + ": as two different players", until(lambda: (host.at["me"], guest.at["me"]) == (0, 1), 3))


def play(a, b):
    for _ in range(2):
        a.say("key %d 1" % UP); b.say("key %d 1" % LEFT); b.hold(FIRE, 1); a.hold(FIRE, .5)
        a.say("key %d 0" % UP); b.say("key %d 0" % LEFT); b.hold(UP, .7)


def to_menu(car, what):
    return check(what, until(lambda: car.state() == MENU))


# The parts do not depend on each other and run side by side.

def rematch(new):
    a, b = new(0, "xc40"), new(1, "xc60")
    b.tap(JOIN); time.sleep(3)
    check("nobody hosts: the list is empty, and the search goes on", b.state() == SEARCH and not any(b.lobby[1]))
    a.tap(JOIN); check("the other one searches too", until(lambda: a.state() == SEARCH))
    a.tap(BACK); to_menu(a, "and goes back")            # hosting after a search has to change to the right port
    meet(a, b, "first game"); play(a, b); same(a, b, "first game")
    a.say("place 0"); before = b.at["gametic"]; time.sleep(2)
    check("one car puts the app away: the other's game goes on", b.at["gametic"] - before > 40 and b.at["connected"] and a.at["halted"])
    a.say("place 2"); play(b, a); same(a, b, "and still")
    b.quit_game(); to_menu(b, "the guest quits: back in the start menu")
    check("the host plays on alone", until(lambda: a.tics[max(a.tics)][0] == 1))
    a.quit_game(); to_menu(a, "the host quits: back in the start menu")
    b.tap(JOIN); time.sleep(3)
    check("a host that has quit is not found", b.state() == SEARCH and not any(b.lobby[1]))
    b.tap(BACK); to_menu(b, "back")
    meet(b, a, "roles changed"); play(a, b); same(a, b, "roles changed")
    b.quit_game(); to_menu(b, "this time the host quits first")
    check("the guest plays on alone", until(lambda: a.tics[max(a.tics)][0] == 1))
    a.quit_game(); to_menu(a, "the guest quits")


def lost(new):
    a, b = new(0, "xc40"), new(1, "xc60")
    a.tap(HOST); b.tap(JOIN)
    check("a host is found", until(lambda: b.lobby[1][0]))
    a.tap(BACK); to_menu(a, "hosting is called off")
    check("and it leaves the list", until(lambda: b.state() == SEARCH and not any(b.lobby[1])))
    a.tap(HOST); check("it hosts again and is found", until(lambda: any(b.lobby[1])))
    a.p.kill(); b.tap(GAME)
    check("a host that is gone: the guest is told, in the start menu", until(lambda: b.state() == MENU and b.lobby[2] != ""))
    b.tap(ALONE)
    check("single player still works", until(lambda: b.state() == OFF and not b.at["net"] and not b.at["dm"]))


def quiet(new):
    a, b = new(0, "xc40", NO_BROADCAST="1"), new(1, "xc60", NO_BROADCAST="1")
    meet(a, b, "hotspot without broadcasts"); play(a, b); same(a, b, "hotspot without broadcasts")


PARTS = {"rematch": rematch, "lost": lost, "quiet": quiet}


def inside(part):
    """in a user and network namespace of its own"""
    sh = lambda *c: subprocess.check_call(c)
    holders = [subprocess.Popen(["unshare", "-n", "sleep", "600"]) for _ in range(2)]
    time.sleep(0.3)
    sh("ip", "link", "add", "va", "type", "veth", "peer", "name", "vb")
    for i, (h, v, wifi) in enumerate(zip(holders, ("va", "vb"), ("192.168.43.17", "192.168.43.202"))):
        pid = str(h.pid)
        sh("ip", "link", "set", v, "netns", pid, "name", "wifi0")
        there = lambda *c: sh("nsenter", "-t", pid, "-n", "ip", *c)
        there("link", "set", "lo", "up")
        there("link", "add", "car0", "type", "dummy")
        there("addr", "add", "10.0.%d.1/24" % i, "dev", "car0")
        there("link", "set", "car0", "up")
        there("addr", "add", wifi + "/24", "dev", "wifi0", "broadcast", "192.168.43.255")
        there("link", "set", "wifi0", "up")
        there("route", "add", "default", "dev", "car0")
    cars = []

    def new(i, name, **env):
        c = Car(name, holders[i].pid, **env)
        cars.append(c)
        check("%s: the start menu comes" % name, until(lambda: c.state() == MENU))
        return c
    try:
        part(new)
        check("no game has stopped with an error", not any(c.failed for c in cars))
    finally:
        for c in cars: c.end()
        for h in holders: h.kill()
    sys.exit("FAILED: %s" % fails if fails else 0)


if __name__ == "__main__":
    if len(sys.argv) == 2: inside(PARTS[sys.argv[1]])
    build()
    runs = {p: subprocess.Popen(["unshare", "-Urn", sys.executable, os.path.abspath(__file__), p], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) for p in PARTS}
    bad = []
    for name, run in runs.items():
        print("---- %s\n%s" % (name, run.communicate()[0]), end="")
        if run.returncode: bad.append(name)
    sys.exit("FAILED: %s" % bad if bad else 0)
