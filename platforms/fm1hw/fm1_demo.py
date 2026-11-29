#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""A demo for a camera, on the FM-1 or on the Cardputer Zero with the same timeline (to cut between them): a song (a .krs file
given with --song, sent over the console unsaved; no song is built into Fune) plays from its first scene while a timeline turns the pages, tracks and knobs over the console, on the song's own beat.
Nothing is saved: the song is loaded again at the end, so every knob turned is put back. Optionally the FM-1's own sound is
recorded at the same time (its USB audio, with sox).

  ~/fm1-venv/bin/python platforms/fm1hw/fm1_demo.py TIMELINE.txt --dry-run --bpm 98
  ~/fm1-venv/bin/python platforms/fm1hw/fm1_demo.py TIMELINE.txt --song SONG.krs --countdown 5 --record take1.wav
  ~/fm1-venv/bin/python platforms/fm1hw/fm1_demo.py TIMELINE.txt --song SONG.krs --ssh pi@zero.local --countdown 5
  ~/fm1-venv/bin/python platforms/fm1hw/fm1_demo.py TIMELINE.txt --song SONG.krs --tcp 5799      (Fune --console 5799 here)

Where it plays (docs/DEMO_VIDEO.md):
  (default)          the FM-1 over USB (its console: the first /dev/cu.usbmodem* whose stat says stage=, or --port)
  --ssh USER@HOST    a Cardputer Zero: Fune is started there with its console (`fune --console PORT`, the screen and keys
                     as the launcher's) through ssh, the port forwarded; it quits when this ends. Quit the launcher's Fune first.
                     --remote CMD starts another Fune there (a dev build) in place of the installed one. The launcher
                     (--launcher, harbour-shell.service) holds the LCD: it is stopped first and started again after
  --tcp [HOST:]PORT  a Fune already running with --console PORT (a computer: a rehearsal of the timeline)

The timeline: one line a cue, "BAR[.BEAT] COMMAND", bars from 1 (the song's first scene), beats 1..4 (a fraction is fine:
3.2.5). COMMAND is any console line (page synth, track 2, btn seq, knob k1 3, note 60 100) or
  sweep KNOB DELTA BEATS [STEP]  DELTA detents spread evenly over BEATS, STEP a command (default 1; the FM-1's console
                             answers a command in ~100 ms, so keep them >= 0.17 beat apart at 98 BPM)
  stop                       the end: the song stops there (else at the end of the timeline's last bar + 1)
"#" starts a comment. Options:
  --song FILE        the song: a .krs file sent over the console (songput, songdata, songload), unsaved: the same song on
                     every device. Else --slot N: a slot whose name holds --expect
  --countdown S      S seconds to start the camera, counted on the terminal, before PLAY
  --record FILE      the FM-1's sound to FILE (sox, --audio-device, default "Felucca": the FM-1's USB audio), from a second
                     before PLAY to two after the end
  --until BAR        stop after BAR (a rehearsal of the start)
  --start-at EPOCH   PLAY at that wall-clock moment (Unix seconds; the countdown ends there): two devices side by side, each
                     run by its own fm1_demo.py on this computer with the same EPOCH, load their songs in their own time and
                     start together:  T=$(( $(date +%s) + 45 ))  then both commands with --start-at $T
The PLAY LED (the FM-1) and the first note mark the start in both the camera's picture and the recording."""
import argparse
import glob
import re
import shutil
import socket
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))


def parse_timeline(path):
    cues = []
    for n, raw in enumerate(Path(path).read_text(encoding="utf-8").splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        m = re.match(r"^(\d+)(?:\.(\d+(?:\.\d+)?))?\s+(.+)$", line)
        if not m:
            sys.exit(f"{path}:{n}: want 'BAR[.BEAT] COMMAND': {raw!r}")
        bar, beat, cmd = int(m.group(1)), float(m.group(2) or 1), m.group(3).split()
        if bar < 1 or not 1 <= beat < 5:
            sys.exit(f"{path}:{n}: bar from 1, beat 1..4: {raw!r}")
        at = (bar - 1) * 4 + (beat - 1)   # in beats from PLAY
        if cmd[0] == "sweep":
            if len(cmd) not in (4, 5):
                sys.exit(f"{path}:{n}: sweep KNOB DELTA BEATS [STEP]")
            knob, delta, beats = cmd[1], int(cmd[2]), float(cmd[3])
            step = int(cmd[4]) if len(cmd) == 5 else 1   # detents a command: the FM-1's console takes ~100 ms a command
            k = max(1, abs(delta) // step)
            for i in range(k):   # evenly over the beats
                d = abs(delta) * (i + 1) // k - abs(delta) * i // k
                cues.append((at + beats * i / k, f"knob {knob} {d if delta > 0 else -d}", n))
        else:
            cues.append((at, " ".join(cmd), n))
    cues.sort(key=lambda c: c[0])
    return cues


class Tcp:
    """the SDL builds' console (platforms/sdl/console.c): a line a command, a line a reply"""

    def __init__(self, host, port, wait=0.0):
        # (an ssh forward takes the connection at once and drops it while Fune is still starting on the other side: so
        # connect and ask again until it answers)
        t_end = time.monotonic() + max(wait, 15)
        self.pending, self.refused = [], []
        while True:
            self.buf = b""
            try:
                self.s = socket.create_connection((host, port), timeout=2)
                self.s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                if self.ask("ver", timeout=3).startswith("ver"):
                    return
                self.s.close()
            except OSError:
                pass
            if time.monotonic() > t_end:
                sys.exit(f"no Fune console answers at {host}:{port} (started with --console {port}?)")
            time.sleep(0.5)

    def send(self, cmd, tag):
        """a timeline's command without waiting for its reply (over ssh a reply takes ~50 ms: a sweep's commands would queue
        up late); the replies are read as they come, each against its command (tag), the refused ones kept"""
        self.s.sendall((cmd + "\n").encode())
        self.pending.append(tag)
        self.drain(0.0)

    def drain(self, timeout):
        t_end = time.monotonic() + timeout
        while self.pending:
            while b"\n" in self.buf and self.pending:
                line, _, self.buf = self.buf.partition(b"\n")
                rep, tag = line.decode(errors="replace").strip(), self.pending.pop(0)
                if not rep or rep.startswith("err"):
                    self.refused.append((tag, rep))
            if not self.pending:
                break
            self.s.settimeout(max(0.0, t_end - time.monotonic()) or 0.0)
            try:
                chunk = self.s.recv(4096)
            except (BlockingIOError, socket.timeout, OSError):
                if time.monotonic() >= t_end:
                    break
                continue
            if not chunk:
                break
            self.buf += chunk

    def ask(self, cmd, timeout=1.5):
        if getattr(self, "pending", None):
            self.drain(timeout)   # (the sent commands' replies first)
        self.s.sendall((cmd + "\n").encode())
        t_end = time.monotonic() + timeout
        while b"\n" not in self.buf and time.monotonic() < t_end:
            self.s.settimeout(max(0.01, t_end - time.monotonic()))
            try:
                chunk = self.s.recv(4096)
            except OSError:
                break
            if not chunk:
                break
            self.buf += chunk
        line, _, self.buf = self.buf.partition(b"\n")
        return line.decode(errors="replace").strip()

    def close(self):
        self.s.close()


class Serial:
    """the FM-1's console (fm1_console.c) over USB"""

    def __init__(self, port):
        from fm1_con import open_console, ask
        self._ask = ask
        self.s = open_console(port)

    def ask(self, cmd, timeout=1.5):
        return self._ask(self.s, cmd, timeout)

    def close(self):
        self.s.close()


def probe_port():
    from fm1_con import open_console, ask
    for p in sorted(glob.glob("/dev/cu.usbmodem*")):
        try:
            with open_console(p) as s:
                if "stage=" in ask(s, "stat"):
                    return p
        except Exception:
            pass
    sys.exit("no FM-1 console found (a /dev/cu.usbmodem* whose stat says stage=): is it connected and running Fune?")


def send_song(con, data):
    """a song file into the app, unsaved (the console's songput, songdata, songload: the FM-1's and the SDL builds'); its name"""
    rep = con.ask(f"songput {len(data)}")
    if not rep.startswith("ok"):
        sys.exit(f"songput refused ({rep or 'no reply'})")
    for i in range(0, len(data), 24):
        rep = con.ask(f"songdata {data[i:i + 24].hex()}")
        if not rep.startswith("ok"):
            sys.exit(f"songdata refused ({rep or 'no reply'})")
    rep = con.ask("songload")
    if not rep.startswith("ok"):
        sys.exit(f"songload refused ({rep or 'no reply'}): not a song file of this Fune?")
    m = re.search(r"name=(\S*)", rep)
    return m.group(1) if m and m.group(1) else "(unnamed)"


def stat_field(rep, key):
    m = re.search(r"\b%s=(-?\d+)" % key, rep)
    return int(m.group(1)) if m else None


def launcher_back(host, unit):
    """the Zero's launcher started again once Fune has quit (pgrep -x: never a pattern that matches this ssh's own shell)"""
    if not unit:
        return
    r = subprocess.run(["ssh", host, "for i in $(seq 50); do pgrep -x kreisel >/dev/null || break; sleep 0.2; done; "
                        f"systemctl --user start {unit} && systemctl --user is-active {unit}"], capture_output=True, text=True)
    print(f"{host}: {unit} " + ("started again" if r.stdout.strip().endswith("active") and "inactive" not in r.stdout
                                else f"NOT started again ({(r.stdout + r.stderr).strip()[-120:]}): reboot the Zero"))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("timeline")
    ap.add_argument("--song", type=Path, help="a .krs song file, sent unsaved")
    ap.add_argument("--slot", type=int, help="else a song slot (1..6)")
    ap.add_argument("--expect", default="")
    ap.add_argument("--bpm", type=int, default=0, help="for --dry-run (else read from the device)")
    ap.add_argument("--countdown", type=int, default=0)
    ap.add_argument("--start-at", type=float, default=0.0,
                    help="PLAY at this wall-clock moment (Unix seconds): two devices, each run by its own fm1_demo.py, start together")
    ap.add_argument("--record")
    ap.add_argument("--audio-device", default="Felucca")
    ap.add_argument("--until", type=int, default=0)
    ap.add_argument("--port")
    ap.add_argument("--ssh", help="USER@HOST: a Cardputer Zero")
    ap.add_argument("--tcp", help="[HOST:]PORT: a Fune running with --console PORT")
    ap.add_argument("--console-port", type=int, default=5799)
    ap.add_argument("--launcher", default="harbour-shell.service",
                    help="with --ssh: the launcher's user unit there, stopped while Fune runs (it holds the screen) and started "
                         "again after, if it was running ('' for none)")
    ap.add_argument("--remote", default="/usr/share/APPLaunch/bin/fune",
                    help="with --ssh: the Fune started there (default the installed one; a dev build: "
                         "'XDG_DATA_HOME=~/fune-dev/data ~/fune-dev/fune', its own songs and plugins)")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args()

    if not a.dry_run and bool(a.song) == bool(a.slot):
        sys.exit("the song: --song FILE (a .krs) or --slot N")
    song = a.song.read_bytes() if a.song else b""
    cues = parse_timeline(a.timeline)
    end_beat = next((c[0] for c in cues if c[1] == "stop"), None)
    if end_beat is None:
        end_beat = (int(max(c[0] for c in cues) // 4) + 1) * 4 if cues else 4
    if a.until:
        end_beat = min(end_beat, a.until * 4)
    cues = [c for c in cues if c[0] < end_beat and c[1] != "stop"]

    if a.dry_run:
        bpm = a.bpm or 98
        spb = 60.0 / bpm
        for at, cmd, n in cues:
            print(f"{int(at // 4) + 1:3d}.{at % 4 + 1:<5.3g} {at * spb:7.2f}s  {cmd}")
        print(f"end: bar {int(end_beat // 4) + 1}, {end_beat * spb:.1f} s at {bpm} BPM; {len(cues)} commands")
        return

    cues = sorted(cues + [(b * 4 + 2, "?scene", 0) for b in range(0, int(end_beat // 4), 8)], key=lambda c: c[0])
    remote = None
    launcher = None
    if a.ssh:   # Fune started on the Zero with its console, the port forwarded here
        p = a.console_port
        if a.launcher:   # (the launcher draws to the LCD too: stopped cleanly, its unit's own way, so it does not fail over)
            st = subprocess.run(["ssh", a.ssh, f"systemctl --user is-active {a.launcher}"], capture_output=True, text=True)
            if st.stdout.strip() == "active":
                launcher = a.launcher
                subprocess.run(["ssh", a.ssh, f"systemctl --user stop {a.launcher}"], check=True,
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                print(f"{a.ssh}: {a.launcher} stopped (started again at the end)")
        remote = subprocess.Popen(["ssh", "-tt", "-o", "ExitOnForwardFailure=yes", "-L", f"{p}:127.0.0.1:{p}", a.ssh,
                                   f"{a.remote} --console {p}"],
                                  stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            con, where = Tcp("127.0.0.1", p, wait=30), f"{a.ssh} (Fune started there)"
        except SystemExit:
            remote.terminate()
            launcher_back(a.ssh, launcher)
            raise
    elif a.tcp:
        host, _, port = a.tcp.rpartition(":")
        con, where = Tcp(host or "127.0.0.1", int(port), wait=2), f"{host or '127.0.0.1'}:{port}"
    else:
        port = a.port or probe_port()
        con, where = Serial(port), port
    rec = None
    try:
        if stat_field(con.ask("stat"), "playing"):
            con.ask("play")   # (stopped first: PLAY below starts from the top)
        if song:
            name = send_song(con, song)
            again = None
        else:
            slot = a.slot
            m = re.search(r"\bs%d=(\S+)" % slot, con.ask("slots"))
            name = m.group(1) if m else ""
            if a.expect and a.expect.lower() not in name.replace("_", " ").lower():
                sys.exit(f"song slot {slot} is {name or '(empty)'!r}, not {a.expect!r}: --slot N, or --expect '' to play it anyway")
            if not con.ask(f"load {slot}").startswith("ok"):
                sys.exit(f"load {slot} refused")
            again = f"load {slot}"
        bpm = stat_field(con.ask("stat"), "bpm") or 120
        spb = 60.0 / bpm
        print(f"{where}: {name}, {bpm} BPM; {len(cues)} commands over {end_beat * spb:.1f} s")
        con.ask("page song")   # PLAY on SONG plays the chain from its first entry (elsewhere the patterns loop)
        def until(epoch):   # (wall clock, sleeping short: time.sleep oversleeps)
            while time.time() < epoch:
                time.sleep(max(0.0, min(epoch - time.time(), 0.005)))
        rec_lead = 1.0 if a.record else 0.0   # (the recording starts a second before PLAY)
        if a.start_at:   # two devices side by side: both PLAY at this moment, whatever their song loads took
            base = a.start_at - rec_lead   # (the countdown ends here)
            if time.time() > base - a.countdown:
                sys.exit(f"--start-at is {time.time() - (base - a.countdown):.1f} s too soon for this device (its song "
                         f"loaded, with the countdown and the recording's lead): give a later moment")
            print(f"  waiting {base - a.countdown - time.time():.1f} s for the start", flush=True)
        for i in range(a.countdown, 0, -1):
            if a.start_at:
                until(base - i)
            print(f"  {i}", flush=True)
            if not a.start_at:
                time.sleep(1)
        if a.start_at:
            until(base)
        if a.record:
            if not shutil.which("sox"):
                sys.exit("sox missing (brew install sox)")
            rec = subprocess.Popen(["sox", "-q", "-t", "coreaudio", a.audio_device, a.record],
                                   stdin=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if a.start_at:
                until(a.start_at)
            else:
                time.sleep(1.0)
            if rec.poll() is not None:
                sys.exit(f"sox could not record from {a.audio_device!r}: {rec.stderr.read().decode(errors='replace')[:200]}")
        if a.start_at:
            until(a.start_at)
        t0, w0 = time.monotonic(), time.time()
        if not con.ask("play").startswith("ok"):
            sys.exit("play refused")
        print(f"  PLAY at {w0:.3f} (the reply {(time.monotonic() - t0) * 1000:.0f} ms later)", flush=True)
        late = 0.0
        try:
            for at, cmd, n in cues:
                due = t0 + at * spb
                while True:   # (sleep short: time.sleep oversleeps)
                    left = due - time.monotonic()
                    if left <= 0:
                        break
                    time.sleep(min(left, 0.005))
                late = max(late, time.monotonic() - due)
                if time.monotonic() - due > 0.08:   # (a command this late shows on the picture: a fifth of a beat at 98 BPM)
                    print(f"  line {n}: {cmd!r} {(time.monotonic() - due) * 1000:.0f} ms late")
                if cmd == "?scene":   # (every 8 bars, mid-bar: where the device says it is, against the timeline)
                    sc = stat_field(con.ask("stat"), "bar")
                    if sc:
                        print(f"  bar {int(at // 4) + 1}: plays bar {sc}" + ("" if sc == int(at // 4) + 1 else "  (off!)"))
                    continue
                if isinstance(con, Tcp):   # (SDL: sent, its reply read later)
                    con.send(cmd, (n, cmd))
                    for (rn, rc), rep in con.refused:
                        print(f"  line {rn}: {rc!r} -> {rep or '(no reply)'}")
                    con.refused.clear()
                    continue
                rep = con.ask(cmd)
                if not rep or rep.startswith("err"):
                    print(f"  line {n}: {cmd!r} -> {rep or '(no reply)'}")
            if isinstance(con, Tcp):
                con.drain(2.0)
                for (rn, rc), rep in con.refused:
                    print(f"  line {rn}: {rc!r} -> {rep or '(no reply)'}")
                if con.pending:
                    print(f"  {len(con.pending)} commands unanswered")
            while time.monotonic() < t0 + end_beat * spb:
                time.sleep(0.01)
        except KeyboardInterrupt:
            print("stopped")
        finally:
            if stat_field(con.ask("stat"), "playing"):
                con.ask("play")
            if again:   # every knob back as the song has it (nothing was saved)
                con.ask(again)
            else:
                send_song(con, song)
            con.ask("page home")
            if rec:
                time.sleep(2.0)
                rec.terminate()
                rec.wait()
                print(f"recorded: {a.record}")
        print(f"done; the latest command {late * 1000:.0f} ms after its beat")
    finally:
        con.close()
        if remote:
            remote.terminate()
            remote.wait()
            launcher_back(a.ssh, launcher)


if __name__ == "__main__":
    main()
