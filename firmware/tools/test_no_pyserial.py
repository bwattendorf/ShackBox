#!/usr/bin/env python3
"""Host test of the tools in the release download that use the USB cable
(tools/ic705_update.py, tools/eeprom_backup.py) on a PC without the Python
package pyserial (#282): both are run as a user runs them, with the
package hidden. Over the cable each says in one line what is missing and
the command that installs it, never a Python traceback; over Wi-Fi (--host,
--tcp) each works without it, here against a fake network console on this
computer. And docs/INSTALL.md names the package before the first command
that needs it. No radio, no serial port.

    python3 tools/test_no_pyserial.py

Prints "test_no_pyserial: N checks, M failed" as the other tests do.
"""
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOP = HERE.parent.parent
sys.path.insert(0, str(HERE))
import test_ic705_update as T  # noqa: E402  (its fake console)

UPDATE = HERE / "ic705_update.py"
BACKUPS = (HERE / "eeprom_backup" / "eeprom_backup.py",         # the same file twice: the
           TOP / "tools" / "eeprom_backup" / "eeprom_backup.py")    # release takes the second
checks = failed = 0


def ok(cond, what):
    global checks, failed
    checks += 1
    if not cond:
        failed += 1
        print("FAIL: " + what)


def run(hide, tool, *args):
    """@tool run by this Python with pyserial hidden by @hide, a folder of
    packages looked at before the installed ones: (exit status, what it
    printed, what it said on stderr)"""
    env = dict(os.environ, PYTHONPATH=str(hide), IC705_HUB_HTTP="1")     # no hub there: nobody's port is asked for
    p = subprocess.run([sys.executable, str(tool), *args], capture_output=True, text=True, timeout=60, env=env,
                       stdin=subprocess.DEVNULL, cwd=str(hide))
    return p.returncode, p.stdout, p.stderr


class NetConsole:
    """The radio's network console (TCP 7050) with a password, on this
    computer: test_ic705_update's fake console behind a socket. "restart"
    ends the connection, as the radio's does."""

    PASSWORD = b"secret"

    def __init__(self):
        self.console = T.FakeConsole(True)
        self.console.files["LOG.TXT"] = bytes(range(256)) * 300
        self.console.local = False
        self.listener = socket.create_server(("127.0.0.1", 0))
        self.host = "127.0.0.1:%d" % self.listener.getsockname()[1]
        threading.Thread(target=self.serve, daemon=True).start()

    def serve(self):
        while True:
            try:
                c, _ = self.listener.accept()
            except OSError:
                return
            with c:
                self.session(c)

    def session(self, c):
        c.sendall(b"password: ")
        said = b""
        while not said.endswith(b"\r"):
            said += c.recv(1)
        if said != self.PASSWORD + b"\r":
            c.sendall(b"\r\nwrong password\r\n")
            return
        while True:
            self.send(c)
            got = c.recv(4096)
            if not got:
                return
            self.console.write(got)
            if got == b"restart\r":
                self.console.out = bytearray(b"restart\r\nrestarting\r\n")
                self.send(c)
                return

    def send(self, c):
        while self.console.out:
            c.sendall(self.console.read(1000))


def one_line(name, tool, hide, *args):
    status, out, err = run(hide, tool, *args)
    lines = err.strip().splitlines()
    ok(status != 0 and "Traceback" not in err, "%s: no Python traceback (%d %r)" % (name, status, err[-300:]))
    ok(len(lines) == 1 and not out.strip(), "%s: one line (%r %r)" % (name, out, err[-300:]))
    ok("pyserial is not installed" in err, "%s: what is missing (%r)" % (name, err[-300:]))
    ok(bool(re.search(r"(-m pip install .*\bpyserial\b|apt install python3-serial\b)", err)),
       "%s: the command that installs it (%r)" % (name, err[-300:]))
    return err


def over_the_cable(hide):
    for args in (("--ls",), ("--port", "COM5", "--ls"), ("--time",), ("APP.BIN", "--restart")):
        err = one_line("ic705_update.py " + " ".join(args), UPDATE, hide, *args)
        ok("--host" in err, "ic705_update.py: --host works without it, and it says so (%r)" % err[-300:])
    status, out, err = run(hide, UPDATE, "--help")
    ok(status == 0 and "--host" in out, "ic705_update.py --help needs no pyserial (%r)" % err[-300:])
    for tool in BACKUPS:
        err = one_line("%s --serial" % tool.relative_to(TOP), tool, hide, "--serial", "COM5")
        ok("--tcp" in err, "eeprom_backup.py: --tcp works without it, and it says so (%r)" % err[-300:])


def over_wifi(hide):
    """both tools over the network, without pyserial"""
    for tool in BACKUPS:
        status, out, err = run(hide, tool, "--tcp", "127.0.0.1:1")
        ok(status != 0 and "pyserial" not in err and "refused" in err,
           "%s --tcp: as far as the network (%r)" % (tool.relative_to(TOP), err[-300:]))
    net = NetConsole()
    to = ("--host", net.host, "--password", "secret")
    status, out, err = run(hide, UPDATE, *to, "--cmd", "echo hello")
    ok(status == 0 and "hello" in out, "--host --cmd: the radio's answer (%d %r %r)" % (status, out, err[-300:]))
    app = hide / "A.BIN"
    T.program(app, 200000)
    status, out, err = run(hide, UPDATE, *to, str(app) + "=APP.BIN", "--restart")
    ok(status == 0 and "restarting" in out, "--host --restart (%d %r %r)" % (status, out, err[-300:]))
    ok(net.console.card.get("APP.BIN") == app.read_bytes(), "--host: APP.BIN arrives whole")
    status, out, err = run(hide, UPDATE, *to, "--get", "LOG.TXT", "--out", str(hide / "log"))
    ok(status == 0 and (hide / "log").is_file() and (hide / "log").read_bytes() == net.console.files["LOG.TXT"],
       "--host --get LOG.TXT: the file (%d %r %r)" % (status, out, err[-300:]))
    status, out, err = run(hide, UPDATE, "--host", net.host, "--password", "wrong", "--ls")
    ok(status != 0 and "pyserial" not in err, "--host, a wrong password: refused (%d %r)" % (status, err[-300:]))
    net.listener.close()


def out_of_reach(hide):
    """a radio that is not there, a wrong address: one plain line, with and
    without pyserial"""
    s = socket.create_server(("127.0.0.1", 0))
    shut = "127.0.0.1:%d" % s.getsockname()[1]
    s.close()
    (hide / "nothing").mkdir()
    for where in (hide, hide / "nothing"):
        for host, word in ((shut, "takes no console connection"), ("no-such-radio.invalid", "IP address"),
                           ("http://192.168.1.50/", "IP address"), ("192.168.1.50:99999", "IP address")):
            status, out, err = run(where, UPDATE, "--host", host, "--ls")
            ok(status != 0 and "Traceback" not in err, "--host %s: no Python traceback (%r)" % (host, err[-300:]))
            ok(word in err.strip().splitlines()[-1], "--host %s: what to look at (%r)" % (host, err[-300:]))
            ok(len(err.strip().splitlines()) == 1 or "usage" in err, "--host %s: one line (%r)" % (host, err[-300:]))
    sys.path.insert(0, str(UPDATE.parent))
    import ic705_update as m
    said = m.no_radio("socket://192.168.1.50:7050", TimeoutError("timed out"))
    ok(said.startswith("no answer from 192.168.1.50"), "a radio that is off: %r" % said)
    ok("COM5" in m.no_radio("COM5", OSError("could not open")), "a port that does not open")


def the_command(hide):
    """the install command is for the Python that runs the tool"""
    for tool in (UPDATE, BACKUPS[1]):
        code = ("import sys; sys.path.insert(0, %r); import %s as m\n"
                "def said(**k):\n"
                "    print(m.pip_command(**k))\n"
                % (str(tool.parent), tool.stem))
        cases = (
            # (how it was started, what is expected)
            ("said(how='python', managed=False)", "python -m pip install pyserial"),
            ("said(how='python3', managed=False)", "python3 -m pip install pyserial"),
            ("said(how=r'C:\\Py\\python.exe', managed=False, launcher=(3, 12))",
             "py -3.12 -m pip install --user pyserial"),
            ("said(how=r'C:\\Py\\python.exe', managed=False, launcher=None)",
             r"C:\Py\python.exe -m pip install pyserial"),
            ("said(how=r'C:\\My Py\\python.exe', managed=False, launcher=None)",
             r'"C:\My Py\python.exe" -m pip install pyserial'),
            ("said(how='python3', managed=True, apt=True)", "sudo apt install python3-serial"),
            ("said(how='python3', managed=True, apt=False)",
             "python3 -m pip install --user --break-system-packages pyserial"),
        )
        p = subprocess.run([sys.executable, "-c", code + "\n".join(c for c, _ in cases)], capture_output=True,
                           text=True, timeout=60, env=dict(os.environ, PYTHONPATH=str(hide)))
        got = p.stdout.splitlines()
        for i, (case, want) in enumerate(cases):
            ok(i < len(got) and got[i] == want, "%s: %s: %r, not %r %s" % (
                tool.name, case, got[i] if i < len(got) else None, want, p.stderr[-200:]))


def install_guide():
    md = (TOP / "docs" / "INSTALL.md").read_text(encoding="utf-8")
    first = min(m.start() for m in re.finditer(r"python3 tools/(ic705_update|eeprom_backup)\.py", md))
    named = md.find("pip install")
    ok(0 <= named < first and "pyserial" in md[named:first],
       "INSTALL.md: the package and its install command before the first command that needs it")


def main():
    ok(BACKUPS[0].read_bytes() == BACKUPS[1].read_bytes(), "the two eeprom_backup.py are one")
    with tempfile.TemporaryDirectory() as d:
        hide = Path(d)
        (hide / "serial").mkdir()
        (hide / "serial" / "__init__.py").write_text(
            "raise ModuleNotFoundError(\"No module named 'serial'\", name='serial')\n")
        over_the_cable(hide)
        over_wifi(hide)
        out_of_reach(hide)
        the_command(hide)
    install_guide()
    print("test_no_pyserial: %d checks, %d failed" % (checks, failed))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
