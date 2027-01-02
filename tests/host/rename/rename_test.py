#!/usr/bin/env python3
# Tries giving a fan another name, and choosing its inverter connection, against a real broker (mosquitto), with the
# firmware's own code (board_main.cpp), also with the power going at every single write in between.
#   python3 rename_test.py [folder for the build]      needs g++, mosquitto and mosquitto_pub/_sub
# SPDX-License-Identifier: GPL-3.0-or-later
import json, os, shutil, socket, subprocess, sys, tempfile, threading, time
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = sys.argv[1] if len(sys.argv) > 1 else tempfile.mkdtemp()
SPEED = 10
boards = []


class Broker:
    def __init__(self, port=0):
        with socket.socket() as s:
            if not port: s.bind(("127.0.0.1", 0))
            self.port = port or s.getsockname()[1]
        self.dir = tempfile.mkdtemp()
        conf = self.dir + "/m.conf"
        open(conf, "w").write(f"listener {self.port} 127.0.0.1\nallow_anonymous true\n")
        self.p = subprocess.Popen(["mosquitto", "-c", conf], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(100):
            try: socket.create_connection(("127.0.0.1", self.port), 1).close(); break
            except OSError: time.sleep(.02)

    def put(self, topic, v, retain=True):
        a = ["mosquitto_pub", "-p", str(self.port), "-t", topic] + (["-r"] if retain else [])
        subprocess.run(a + (["-n"] if v == "" else ["-m", str(v)]), check=True)

    def kept(self):
        r = subprocess.run(["mosquitto_sub", "-p", str(self.port), "-t", "#", "--retained-only", "-W", "1", "-F", "%t\t%x"],
                           capture_output=True, text=True).stdout
        return {t: bytes.fromhex(x).decode() for t, x in (l.split("\t") for l in r.splitlines())}

    def close(self): self.p.terminate(); self.p.wait(); shutil.rmtree(self.dir)


class Board:
    def __init__(self, broker, mac, flash=None, **saved):
        if not flash and not saved: saved = {"wiring": 1}
        self.flash = flash or tempfile.mkdtemp(dir=broker.dir)
        for k, v in saved.items(): open(f"{self.flash}/fan.{k}", "w").write(str(v))
        self.lines = []
        self.p = subprocess.Popen([OUT + "/board"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
                                  env=dict(os.environ, MAC4=mac, FLASH=self.flash, PORT=str(broker.port), SPEED=str(SPEED)))
        self.t = threading.Thread(target=lambda: self.lines.extend(l.strip() for l in self.p.stdout), daemon=True)
        self.t.start(); boards.append(self)

    def say(self, s):
        try: self.p.stdin.write(s + "\n")
        except (BrokenPipeError, OSError): pass

    def notes_left(self): return [f for f in ("fan.newname", "fan.oldnames") if os.path.exists(self.flash + "/" + f)]

    def wait(self, text, secs=6):
        end = time.time() + secs
        while time.time() < end:
            if any(text in l for l in self.lines): return True
            if self.p.poll() is not None: self.t.join(1); return any(text in l for l in self.lines)
            time.sleep(.01)
        return False

    def off(self): self.p.kill(); self.p.wait(); self.t.join(1); return self.flash


def under(kept, name): return {t: v for t, v in kept.items() if t.startswith(f"farm/fans/{name}/")}
def check(ok, what, *more):
    if not ok: raise AssertionError(f"{what}: {more}")
def done(b): check(b.wait("cleared up"), "not cleared up", b.lines)


def new_board(b, cut=0):
    """A brand-new board, used a while as fan-3b02, then named from Home Assistant."""
    x = Board(b, "3b02"); check(x.wait("announced"), "no start", x.lines)
    for t, v in (("config/ondelay", 33), ("config/pwmmax", 444), ("cmd2/triggertemp", 7.5), ("cmd/speed", 50), ("cmd/run", 1), ("config/kwdiv", 12.25)):
        b.put("farm/fans/fan-3b02/" + t, v)
    check(x.wait("FAN ON"), "not on", x.lines); time.sleep(.7)      # saved 5 s after the last command
    if cut: x.say(f"cut {cut}")
    b.put("farm/fans/dev/3b02/name", "bin1")
    return x, "fan-3b02", "bin1"

def named_board(b, cut=0):
    """A board with a name gets another one on its page; an earlier fan's messages are still under that one."""
    for t, v in (("cmd/run", 0), ("cmd/speed", 5), ("config/rpin", 4), ("cmd/pwmmax", 1), ("config/ondelay", 99)): b.put("farm/fans/bin1/" + t, v)
    x = Board(b, "3b02"); x.say("page bin0"); check(x.wait("announced"), "no start", x.lines)
    done(x); x.lines.clear()
    for t, v in (("config/ondelay", 33), ("config/pwmmax", 444), ("cmd2/triggertemp", 7.5), ("cmd/speed", 50), ("cmd/run", 1), ("config/kwdiv", 12.25)):
        b.put("farm/fans/bin0/" + t, v)
    check(x.wait("FAN ON"), "not on", x.lines); time.sleep(.7)      # saved 5 s after the last command
    if cut: x.say(f"cut {cut}")
    x.say("page bin1")
    return x, "bin0", "bin1"

def settled(b, x, old, new):
    k = b.kept()
    check(not under(k, old), "left under the old name", under(k, old))
    check(not x.notes_left(), "notes left in flash", x.notes_left())
    want = {"cmd/run": "1", "cmd/speed": "50", "cmd/pwm": "222", "cmd/ondelay": "33", "cmd/pwmmax": "444", "cmd2/triggertemp": "7.5",
            "config/kwdiv": "12.25", "config/wiring": "1", "state/speed": "50", "owner": "3b02"}
    got = under(k, new)
    for t, v in want.items(): check(got.get(f"farm/fans/{new}/{t}") == v, t, got.get(f"farm/fans/{new}/{t}"), v)
    check(got.get(f"farm/fans/{new}/state/run") in ("1", "2"), "state/run", got)       # 2 = waiting for the start delay
    check(not any(t.endswith(("config/pwmmax", "config/ondelay")) for t in got) and not any(t.endswith("/sync") for t in k), "extras", got)
    check(f"farm/fans/{new}/" in k["homeassistant/device/farmfan_3b02/config"], "Home Assistant")
    check(f'"name":"{new}"' in k["farm/fans/dev/3b02/info"], "info")
    check("FAN OFF" not in x.lines and "RESTART" not in x.lines, "the fan was touched", x.lines)

def rename(how, cut=0):
    b = Broker()
    try:
        x, old, new = how(b, cut)
        if cut:
            if not x.wait("CUT", 2.5): return None          # the rename has fewer writes than this
            seen = x.lines; f = x.off(); x = Board(b, "3b02", f)
            check(x.wait("announced"), "no restart", x.lines)
            end = time.time() + 6
            while time.time() < end and (x.notes_left() or not any("topics farm/fans/" + new in l for l in x.lines)): time.sleep(.02)
            time.sleep(.3)
            x.lines += seen
        else: done(x); time.sleep(.1)
        try: settled(b, x, old, new)
        except AssertionError as e: raise AssertionError(f"{x.lines} {e}")
        finally: x.off()
        return True
    finally: b.close()

def other_cases():
    b = Broker()
    try:
        # A board fails; a new one gets its name and carries on with its settings.
        a = Board(b, "aaaa"); a.say("page bin5"); done(a)
        b.put("farm/fans/bin5/config/ondelay", 44); b.put("farm/fans/bin5/cmd/run", 1); b.put("farm/fans/bin5/cmd/speed", 60)
        check(a.wait("FAN ON"), "a")
        fa = a.off(); time.sleep(.2)
        n = Board(b, "bbbb"); n.wait("announced"); b.put("farm/fans/dev/bbbb/name", "bin5"); done(n); time.sleep(.1)
        k = b.kept(); g = under(k, "bin5")
        check(g["farm/fans/bin5/cmd/ondelay"] == "44" and g["farm/fans/bin5/state/ondelay"] == "44" and g["farm/fans/bin5/owner"] == "bbbb", "takes over", g)
        check("FAN ON" in n.lines, "runs on", n.lines)
        check(not any("aaaa" in t for t in k) and not under(k, "fan-bbbb"), "the old unit's entries", k)
        # A third one is given that name by mistake: nothing of the live fan's changes, now or when it is corrected.
        c = Board(b, "cccc"); c.say("page bin8"); done(c); c.lines.clear()
        c.say("page bin5"); check(c.wait("is in use by unit bbbb"), "no warning", c.lines); done(c)
        c.lines.clear(); c.say("page bin9"); check(c.wait("belongs to unit bbbb"), "c", c.lines); time.sleep(.1)
        k = b.kept(); g2 = under(k, "bin5")
        check(g2["farm/fans/bin5/owner"] == "bbbb" and g2["farm/fans/bin5/cmd/run"] == "1" and g2["farm/fans/bin5/cmd/speed"] == "60", "the live fan's", g2)
        check("FAN OFF" not in n.lines and not under(k, "bin8") and under(k, "bin9"), "live fan touched", n.lines)
        c.off()
        # The failed one comes back, still with the name: it leaves the other one's mark alone.
        a = Board(b, "aaaa", fa); check(a.wait("is also used by unit bbbb"), "a back", a.lines); a.wait("announced"); time.sleep(.2)
        check(b.kept()["farm/fans/bin5/owner"] == "bbbb", "mark"); a.off()
        n.off()
        # Named on its page twice without a broker: only the last name is used, and all before it are cleared.
        d = Board(b, "dddd"); d.say("page bin6"); done(d); b2port = d.off()
        d = Board(type("B", (), {"dir": b.dir, "port": 1}), "dddd", b2port); d.say("page bin7"); time.sleep(.2); d.say("page bin10"); time.sleep(.2); d.off()
        d = Board(b, "dddd", b2port); done(d); time.sleep(.8); k = b.kept()
        check(not under(k, "bin6") and not under(k, "bin7") and under(k, "bin10") and not d.notes_left() and k["farm/fans/dev/dddd/name"] == "bin10", "twice", d.lines)
        # The old sketch's topics have no mark: a new board without a name takes them over once that one is off.
        for t, v in (("cmd/run", 0), ("cmd/speed", 20), ("msg/msg", "Not connected!")): b.put("farm/fans/bin11/" + t, v)
        e = Board(b, "eeee"); e.wait("announced"); b.put("farm/fans/dev/eeee/name", "bin11"); done(e); time.sleep(.1)
        check(under(b.kept(), "bin11")["farm/fans/bin11/state/speed"] == "20", "old sketch", e.lines); e.off(); d.off()
    finally: b.close()

def with_node_red():
    """Something that answers a cleared setting by writing under the old name again, as Node-RED does."""
    b = Broker()
    try:
        x, old, new = new_board(b)
        s = subprocess.Popen(["mosquitto_sub", "-p", str(b.port), "-t", "farm/fans/fan-3b02/cmd2/+", "-R", "-F", "%t\t%l"], stdout=subprocess.PIPE, text=True)
        def echo():
            for l in s.stdout:
                t, n = l.split("\t")
                if int(n) == 0: b.put(t.replace("cmd2", "state"), "0"); b.put("farm/fans/fan-3b02/cmd/run", "0")
        threading.Thread(target=echo, daemon=True).start()
        done(x); time.sleep(.2); s.kill(); settled(b, x, old, new); x.off()
    finally: b.close()


def wiring_cases():
    def pins(x, since=0): return [l for l in x.lines[since:] if l.startswith("PIN")]
    def kept(x, name): return {t.split("/", 3)[3]: v for t, v in under(b.kept(), name).items()}
    b = Broker()
    try:
        # A board without one, on a broker that holds a run command: it drives nothing.
        for t, v in (("cmd/run", 1), ("cmd/speed", 50), ("cmd2/mode", 2), ("cmd/pwmmax", 1023)): b.put("farm/fans/fan-1111/" + t, v)
        x = Board(b, "1111", ondelay=5); check(x.wait("announced"), "no start", x.lines); time.sleep(1)
        check(not any(l.startswith(("PIN", "PWM", "FAN ON")) for l in x.lines), "driven before a choice", x.lines)
        ha = json.loads(b.kept()["homeassistant/device/farmfan_1111/config"])["components"]
        check(ha["wiring"]["options"][0] == "Not chosen" and len(ha["wiring"]["options"]) == 5 and ha["rpin"] == {"platform": "select"}, "Home Assistant", ha["wiring"])
        # Chosen: the kept run command and mode don't count, and the on-when-Low output never goes Low.
        b.put("farm/fans/fan-1111/config/wiring", 3); check(x.wait("RESTART"), "no restart", x.lines)
        time.sleep(2.5); k = kept(x, "fan-1111")
        check(pins(x) == ["PIN 14 HIGH", "PIN 12 LOW"], "outputs off", pins(x))
        check((k["cmd/run"], k["cmd2/mode"], k["cmd/pwmmax"], k["config/wiring"], k["state/run"], k["state/mode"]) == ("0", "0", "600", "3", "0", "0"), "a clean start", k)
        check(json.loads(k["state/config"])["wiring"] == 3 and not os.path.exists(x.flash + "/fan.wnew"), "done", k)
        # Running: a change is refused, and a restart doesn't touch the output.
        b.put("farm/fans/fan-1111/cmd/run", 1); check(x.wait("PIN 14 LOW"), "runs", x.lines); n = len(x.lines)
        b.put("farm/fans/fan-1111/config/wiring", 1); check(x.wait("Stop the fan first"), "not refused", x.lines); time.sleep(.3)
        check(kept(x, "fan-1111")["config/wiring"] == "3", "put back"); x.say("wiring 2"); time.sleep(.1)
        check("RESTART" not in x.lines[n:], "restarted", x.lines[n:])
        x.say("restart"); check(x.wait("held through the restart"), "held", x.lines); time.sleep(.8)
        check(not [l for l in pins(x, n) if "14" in l] and kept(x, "fan-1111")["state/run"] == "1", "the run output moved", x.lines[n:])
        # Stopped, changed, and told to run before the restart: it stays stopped.
        b.put("farm/fans/fan-1111/cmd/run", 0); check(x.wait("PIN 14 HIGH"), "stops"); time.sleep(.1); n = len(x.lines)
        x.say("wiring 1"); x.say("run"); b.put("farm/fans/fan-1111/cmd/run", 1); time.sleep(2.5)
        check("FAN ON" not in x.lines[n:] and "PIN 12 HIGH" not in x.lines and kept(x, "fan-1111")["cmd/run"] == "0", "started", x.lines[n:])
        b.put("farm/fans/fan-1111/cmd/run", 1); check(x.wait("PIN 12 HIGH"), "runs with the new one", x.lines); x.off()
        # The choice is the board's: one kept for its name doesn't change it. Separate pins from before test-30 are taken over.
        for t, v in (("config/wiring", 1), ("config/rpin", 14), ("cmd/run", 1), ("cmd/speed", 50)): b.put("farm/fans/fan-2222/" + t, v)
        y = Board(b, "2222", rpin=14, rhigh=0, ppin=12, pwmtype=0, pwmmax=600, ondelay=5); check(y.wait("PIN 14 LOW"), "old pins", y.lines); time.sleep(.5)
        k = kept(y, "fan-2222"); check(k["config/wiring"] == "3" and "config/rpin" not in k and "RESTART" not in y.lines, "its own", k, y.lines); y.off()
        # Given the name of a fan with the other kind of speed signal: not its output at 100 %.
        for t, v in (("cmd/run", 0), ("cmd/pwmtype", 1), ("cmd/pwmmax", 1023)): b.put("farm/fans/bin3/" + t, v)
        z = Board(b, "3333", wiring=1, pwmmax=600); z.wait("announced"); b.put("farm/fans/dev/3333/name", "bin3"); done(z); z.off()
        check(under(b.kept(), "bin3")["farm/fans/bin3/cmd/pwmmax"] == "600", "output at 100 %", z.lines)
        # A new board takes the connection over from the one it replaces, with its output at 100 %, and starts stopped.
        a = Board(b, "4444"); a.say("page bin4"); done(a); b.put("farm/fans/bin4/cmd/pwmmax", 700); b.put("farm/fans/bin4/cmd/run", 1); a.wait("FAN ON"); a.off()
        c = Board(b, "5555", ondelay=5); c.wait("announced"); b.put("farm/fans/dev/5555/name", "bin4"); check(c.wait("RESTART"), "takes it over", c.lines); time.sleep(2.5); c.off()
        k = under(b.kept(), "bin4"); check(k["farm/fans/bin4/cmd/pwmmax"] == "700" and k["farm/fans/bin4/cmd/run"] == "0" and "FAN ON" not in c.lines, "replaced", c.lines, k)
    finally: b.close()

# ---- Modbus: against the pretend inverter (fake_inverter.h) ----
def modbus(mac, std=0, **more):
    """A fan over Modbus, running at 50 %."""
    b = Broker(); name = "farm/fans/fan-" + mac
    x = Board(b, mac, **{"wiring": 4, "ondelay": 5, "pwmmax": 1023, **more}); x.say(f"inv std {std}")
    check(x.wait("announced"), "no start", x.lines)
    b.put(name + "/cmd/speed", 50); b.put(name + "/cmd/run", 1)
    check(x.wait("INV RUN"), "doesn't run", x.lines); time.sleep(.8)
    check([l for l in x.lines if l.startswith("INV")] == ["INV SPEED 4995", "INV RUN"], "start", x.lines)
    x.lines.clear()
    return b, x, lambda: {t.split("/", 3)[3]: v for t, v in under(b.kept(), "fan-" + mac).items()}
def inv(x): return [l for l in x.lines if l.startswith("INV") and "SPEED" not in l]

def modbus_plain():
    b, x, k = modbus("a001")
    v = json.loads(k()["state/inverter"]); check(v["link"] == 1 and v["hz"] == 30.0 and v["amps"] == 10.4 and v["fault"] == "None" and k()["state/kw"] == "3.5" and k()["state/run"] == "1", "readings", k())
    ha = json.loads(b.kept()["homeassistant/device/farmfan_a001/config"])["components"]; check("unit_of_measurement" in ha["hz"] and "value_template" in ha["fault"], "ha", ha)
    b.put("farm/fans/fan-a001/config/wiring", 1); check(x.wait("Stop the fan first"), "change refused", x.lines)
    x.say("restart"); check(x.wait("carrying on"), "restart", x.lines); time.sleep(.8); check(not inv(x) and k()["state/run"] == "1", "a restart touched it", x.lines)
    f = x.off(); time.sleep(.3); x = Board(b, "a001", f); check(x.wait("carrying on"), "board power cut", x.lines); time.sleep(.8); check(not inv(x) and k()["state/run"] == "1" and k()["cmd/run"] == "1", "its power cut touched it", x.lines)
    b.put("farm/fans/fan-a001/cmd/run", 0); check(x.wait("INV STOP told"), "stop", x.lines); time.sleep(.4); check(k()["state/run"] == "0", "stopped", x.lines)
    x.lines.clear(); x.say("restart"); time.sleep(1.5); check(not inv(x), "a restart started it", x.lines)
    x.say("inv start"); time.sleep(.6); check(k()["state/run"] == "1" and k()["cmd/run"] == "1", "started at the inverter", k())
    x.say("inv stop"); check(x.wait("stopped at the inverter"), "STOP key", x.lines); time.sleep(1.5); check(inv(x) == ["INV RUN", "INV STOP key"] and k()["cmd/run"] == "0", "STOP key", x.lines)
    x.off(); b.close()

def modbus_power():
    b, x, k = modbus("a002", 1)
    x.say("inv power 0"); x.say("inv power 1"); check(x.wait("it was off"), "off for a moment", x.lines); x.lines.clear(); check(x.wait("INV RUN"), "goes on", x.lines); time.sleep(.3); x.lines.clear()
    f = x.off(); i = open(f + "/inverter", "rb").read(); open(f + "/inverter", "wb").write(i[:8] + bytes(4) * 6 + i[32:])      # both lose power
    x = Board(b, "a002", f); t = time.time()
    check(x.wait("INV RUN"), "after a power failure", x.lines); check(time.time() - t > .4, "the start delay"); time.sleep(.8); check(k()["state/run"] == "1", "runs"); x.lines.clear()
    x.say("inv power 0"); time.sleep(.5); check(k()["state/run"] == "1" and json.loads(k()["state/inverter"])["link"] == 0, "off", k())
    x.say("inv power 1"); check(x.wait("it was off"), "inverter off and on", x.lines); t = time.time(); check(x.wait("INV RUN"), "again", x.lines); check(time.time() - t > .35, "the start delay"); time.sleep(.3)
    check(any(l.startswith("INV SPEED 4995") for l in x.lines), "the speed again", x.lines); x.off(); b.close()

def modbus_cable():
    b, x, k = modbus("a003", nocont=10)
    x.say("inv cable 0"); time.sleep(.6); x.say("inv cable 1"); time.sleep(.4); check(not inv(x), "loose for 6 s", x.lines)
    x.say("inv cable 0"); check(x.wait("INV STOP no contact"), "guard", x.lines); x.say("inv cable 1"); check(x.wait("INV RUN"), "goes on", x.lines); time.sleep(.5); x.lines.clear()
    x.say("inv cable 0"); time.sleep(.3); b.put("farm/fans/fan-a003/cmd/run", 0); time.sleep(.2); check(k()["state/run"] == "1", "can't have heard the stop", k())
    b.put("farm/fans/fan-a003/cmd/run", 1); time.sleep(.1); x.say("inv cable 1"); time.sleep(.5); check(not inv(x) and k()["state/run"] == "1", "stop taken back", x.lines)
    x.say("inv cable 0"); time.sleep(.3); b.put("farm/fans/fan-a003/cmd/run", 0); time.sleep(.1); x.say("inv cable 1"); check(x.wait("INV STOP told"), "late stop", x.lines); time.sleep(.3); check(k()["state/run"] == "0", "late stop", k())
    b.put("farm/fans/fan-a003/cmd/run", 1); x.lines.clear(); check(x.wait("INV RUN"), "run", x.lines); time.sleep(.7); f = x.off(); time.sleep(1.2)      # the board dies: the inverter stops
    x = Board(b, "a003", f); check(x.wait("INV RUN"), "after the board was away", x.lines); check(inv(x) == ["INV STOP no contact", "INV RUN"], "board away", x.lines)
    x.off(); b.close()

def modbus_broker():
    b, x, k = modbus("a004"); b.put("farm/fans/fan-a004/cmd2/mode", 1); time.sleep(.1); port = b.port
    b.p.terminate(); b.p.wait(); check(x.wait("connection to the broker lost"), "lost", x.lines); time.sleep(1); check(not inv(x), "losing the broker touched it", x.lines)
    x.say("inv stop"); check(x.wait("the mode is now manual"), "mode", x.lines)
    b2 = Broker(port); b2.put("farm/fans/fan-a004/cmd/run", 1); b2.put("farm/fans/fan-a004/cmd2/mode", 1)
    check(x.wait("announced"), "back", x.lines); time.sleep(1.5); g = under(b2.kept(), "fan-a004")
    check(inv(x) == ["INV STOP key"] and g["farm/fans/fan-a004/cmd/run"] == "0" and g["farm/fans/fan-a004/cmd2/mode"] == "0", "a kept run command started it", x.lines, g)
    b2.put("farm/fans/fan-a004/cmd/run", 1); check(x.wait("INV RUN"), "by hand", x.lines); time.sleep(.3); x.lines.clear()
    x.say("inv fault 15"); check(x.wait("External fault, Err15"), "fault", x.lines); time.sleep(1.2); check(inv(x) == ["INV STOP fault"], "started on a fault", x.lines)
    b2.put("farm/fans/fan-a004/cmd/run", 1); check(x.wait("INV RUN"), "reset and run", x.lines); time.sleep(.3); x.lines.clear()
    for i in range(4): x.say("inv fault 9"); time.sleep(1.5)
    check(inv(x).count("INV RUN") == 3, "a power dip, three times an hour", x.lines); x.off(); b2.close(); shutil.rmtree(b.dir)

def modbus_choice():
    b = Broker(); b.put("farm/fans/fan-a005/cmd/run", 1)
    x = Board(b, "a005", ondelay=5); x.say("inv start"); check(x.wait("announced"), "no start", x.lines)
    b.put("farm/fans/fan-a005/config/wiring", 4); check(x.wait("carrying on"), "chosen with the inverter running by hand", x.lines); time.sleep(1.2)
    g = under(b.kept(), "fan-a005"); check(inv(x) == ["INV RUN"] and "SPEED" not in str(x.lines) and g["farm/fans/fan-a005/cmd/run"] == "1" and g["farm/fans/fan-a005/state/run"] == "1", "left alone", x.lines, g); x.off()
    b.put("farm/fans/fan-a006/cmd/run", 1); y = Board(b, "a006", ondelay=5); check(y.wait("announced"), "no start", y.lines)
    y.say("wiring 4"); time.sleep(3); g = under(b.kept(), "fan-a006"); check(not inv(y) and not any(l.startswith("PIN 12") for l in y.lines) and g["farm/fans/fan-a006/cmd/run"] == "0", "started by the choice", y.lines, g); y.off(); b.close()


def wiring_cut(what, n):
    """The power goes at any write while a connection is chosen, with a run command and a mode kept: never a start."""
    b = Broker()
    try:
        for t, v in (("cmd/run", 1), ("cmd2/mode", 2)): b.put("farm/fans/fan-6666/" + t, v)
        x = Board(b, "6666", ondelay=5); check(x.wait("announced"), "no start", x.lines); time.sleep(.1)
        x.say(f"{what} {n}"); x.say("wiring 1")
        if not x.wait("CUT", 2): x.off(); return None
        seen = x.lines; f = x.off(); x = Board(b, "6666", f); x.wait("announced"); time.sleep(2); x.off()
        check("FAN ON" not in seen + x.lines and "PIN 12 HIGH" not in seen + x.lines, "started", seen, x.lines)
        if "PIN 12 LOW" in x.lines: check(b.kept()["farm/fans/fan-6666/cmd/run"] == "0", "kept run command", seen, x.lines)
        return True
    finally: b.close()


subprocess.run([HERE + "/build.sh", OUT], check=True)
fails = 0
def run(name, f):
    global fails
    try: r = f()
    except Exception as e: fails += 1; print(f"FAILED {name}: {e}"); return False
    return r
with ThreadPoolExecutor(8) as ex:
    jobs = {"new board": lambda: rename(new_board), "named board": lambda: rename(named_board), "other cases": other_cases, "inverter connection": wiring_cases,
            "modbus": modbus_plain, "modbus, power": modbus_power, "modbus, cable": modbus_cable, "modbus, broker and faults": modbus_broker, "modbus, chosen": modbus_choice, "answers under the old name": with_node_red}
    if os.environ.get("ONLY"): jobs = {n: f for n, f in jobs.items() if os.environ["ONLY"] in n}
    for n, r in [(n, ex.submit(run, n, f)) for n, f in jobs.items()]: r.result(); print("done:", n)
    for how in () if os.environ.get("ONLY") else (new_board, named_board):
        rs = [ex.submit(run, f"{how.__name__}, power cut at write {c}", lambda c=c: rename(how, c)) for c in range(1, int(os.environ.get("CUTS", 130)))]
        print(f"{how.__name__}: {sum(r.result() is True for r in rs)} power cuts at different points survived")
    for what in () if os.environ.get("ONLY") else ("flashcut", "cut"):
        rs = [ex.submit(run, f"inverter connection, {what} {c}", lambda c=c: wiring_cut(what, c)) for c in range(1, 60)]
        print(f"inverter connection, {what}: {sum(r.result() is True for r in rs)} power cuts at different points survived")
for x in boards: x.p.kill()
print("FAILED" if fails else "ok"); sys.exit(1 if fails else 0)
