#!/usr/bin/env python3
"""What every switch-off must do before deep standby (#243).

    python3 tools/test_switch_off.py [SRC]

The radio is "off" in deep standby, and the pins keep their levels there.
Whatever is still powered then draws from the battery for as long as the
radio is off. Two things were left on:

- the Wi-Fi module, when its task did not stop it within the 3 s the
  switch-off waits (or, in a card app, when no note said it was running);
- the charger's full-power mode, which ShackBox needs for its readings
  while on and stock never leaves on.

This test reads the sources: both app_switch_off() functions (ShackBox's in
app/main.c, the card apps' in apps/kit/app_kit.c) must call nwp_off_now()
after the tasks are stopped and before charge_off_run(), and every way from
charge_off_run() into deep standby must pass charger_standby().

Prints "test_switch_off: N checks, M failed" as the C tests do (src/Makefile).
"""
import os
import re
import sys

SRC = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src")
checks = failed = 0


def check(ok, what):
    global checks, failed
    checks += 1
    if not ok:
        failed += 1
        print("FAIL: " + what)


def body(path, name):
    """the text of function @name's body in @path"""
    text = open(os.path.join(SRC, path), encoding="utf-8").read()
    m = re.search(r"^(?:void|int)[^\n;]*\b" + name + r"\(void\)\s*\n\{\n(.*?)^\}", text, re.S | re.M)
    check(m is not None, "%s: %s() not found" % (path, name))
    return m.group(1) if m else ""


def calls(text):
    """the calls in @text in order, comments taken out"""
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.findall(r"\b([A-Za-z_][A-Za-z0-9_]*)\s*\(", text)


for path in ("app/main.c", "apps/kit/app_kit.c"):
    c = calls(body(path, "app_switch_off"))
    if path == "app/main.c":            # ShackBox itself: Bluetooth and the Wi-Fi task's own stop too, as stock
        for name in ("bt_off_wait", "wifi_off_wait"):
            check(name in c and "vTaskSuspendAll" in c and c.index(name) < c.index("vTaskSuspendAll"),
                  "%s: app_switch_off() does not call %s() before the tasks are stopped" % (path, name))
    check("nwp_off_now" in c, "%s: app_switch_off() does not call nwp_off_now()" % path)
    check("charge_off_run" in c, "%s: app_switch_off() does not end in charge_off_run()" % path)
    check("vTaskSuspendAll" in c, "%s: app_switch_off() does not stop the tasks" % path)
    if "nwp_off_now" in c and "charge_off_run" in c and "vTaskSuspendAll" in c:
        check(c.index("vTaskSuspendAll") < c.index("nwp_off_now"),
              "%s: nwp_off_now() before the tasks are stopped (the Wi-Fi task could still use the module)" % path)
        check(c.index("nwp_off_now") < c.index("charge_off_run"),
              "%s: nwp_off_now() after charge_off_run(), which does not come back" % path)
        check(c[-1] == "charge_off_run", "%s: something after charge_off_run()" % path)
    # what takes a task's work is asked before the tasks are stopped: the GNSS
    # receiver stopped and saved (in every app that has it, too)
    check("gps_off_wait" in c, "%s: app_switch_off() does not stop the GNSS receiver (gps_off_wait)" % path)
    if "gps_off_wait" in c and "vTaskSuspendAll" in c:
        check(c.index("gps_off_wait") < c.index("vTaskSuspendAll"),
              "%s: gps_off_wait() after the tasks are stopped: its task cannot answer" % path)

# the battery nearly empty switches off, in ShackBox and in every card app (#296):
# judged once a second after the charger's poll, by AN7 and the transmit flag;
# the power task does it as for the POWER key, the transmitter ended first
def task(path, name):
    m = re.search(r"^static void " + name + r"\(void \*arg\)\s*\n\{\n(.*?)^\}",
                  open(os.path.join(SRC, path), encoding="utf-8").read(), re.S | re.M)
    check(m is not None, "%s: %s() not found" % (path, name))
    return re.sub(r"/\*.*?\*/", "", m.group(1), flags=re.S) if m else ""


for path, judge in (("app/main.c", "batt_low_step"), ("apps/kit/app_kit.c", "kit_batt_second")):
    g, p = task(path, "gui_task"), task(path, "power_task")
    check(re.search(r"charger_poll\(\);.*\b" + judge + r"\([^;{]*\bradio_tx\.on\b", g, re.S) is not None,
          "%s: the gui task does not judge the low battery (%s)" % (path, judge))
    check("radio_vd_mv" in g and "batt_off = 1" in g, "%s: the gui task does not ask for the switch-off at 6.6 V" % path)
    check(re.search(r"if \(batt_off\)\s*app_switch_off\(\);", p) is not None,
          "%s: the power task does not switch off when the battery is nearly empty" % path)
    check(calls(body(path, "app_switch_off"))[:1] == ["tx_leave_for_good"],
          "%s: app_switch_off() does not end the transmission first" % path)

# nwp_off_now()'s wait must not need the scheduler: it is stopped by then
note = open(os.path.join(SRC, "wifi/nwp_note.c"), encoding="utf-8").read()
off = body("wifi/nwp_note.c", "nwp_off_now")
check("vTaskDelay" not in off and "off_wait" in calls(off), "nwp_note.c: nwp_off_now() does not wait busily (off_wait)")
check(re.search(r"^#define\s+off_wait\s+delay_ms\b", note, re.M) is not None,
      "nwp_note.c: on the radio off_wait is not delay_ms (a busy wait)")
oc = calls(off)
check(oc.count("off_wait") == 1 and "pins_input" in oc and oc.index("pins_input") < oc.index("off_wait"),
      "nwp_note.c: nwp_off_now() does not let the SPI pins go before it waits")

# charge_off_run(): every way into deep standby from it (power_off() on the battery
# alone, power_standby() after charging) has charger_standby() before it
run = body("drivers/charge_off.c", "charge_off_run")
c = calls(run)
ways = [i for i, name in enumerate(c) if name in ("power_off", "power_standby")]
check(len(ways) == 2 and c[ways[0]] == "power_off" and c[ways[1]] == "power_standby",
      "charge_off.c: charge_off_run()'s ways into deep standby are not power_off() then power_standby(): %s"
      % [c[i] for i in ways])
last = -1
for i in ways:
    check("charger_standby" in c[last + 1:i], "charge_off.c: %s() without charger_standby() before it" % c[i])
    last = i
# ... and the bus is set up afresh before the first one (a transfer may have been cut short)
check(re.search(r"i2c_riic1\.ready = 0;\s*charger_standby\(\);\s*power_off\(\);", re.sub(r"/\*.*?\*/", "", run, flags=re.S)) is not None,
      "charge_off.c: the plain switch-off is not: the bus afresh, charger_standby(), power_off()")

# charger_standby() writes stock's word, and only without a source
ch = open(os.path.join(SRC, "drivers/charger.c"), encoding="utf-8").read()
check(re.search(r"#define\s+OPTION0_STANDBY\s+0x860F\b", ch) is not None, "charger.c: OPTION0_STANDBY is not 0x860F")
sb = body("drivers/charger.c", "charger_standby")
check("ST_SOURCE" in sb and "OPTION0_STANDBY" in sb, "charger.c: charger_standby() does not look for a source, or does not write the word")

# nothing else in the firmware goes to deep standby past these two
for root, dirs, files in os.walk(SRC):
    dirs[:] = [d for d in dirs if d not in ("tests", "build") and not d.startswith("build")]
    for f in files:
        if not f.endswith(".c"):
            continue
        p = os.path.join(root, f)
        rel = os.path.relpath(p, SRC).replace(os.sep, "/")
        if rel in ("drivers/power.c", "drivers/charge_off.c"):
            continue
        if rel.startswith(("boot/", "hook/", "remote/", "sim/", "third_party/", "lvgl/")):
            continue
        t = re.sub(r"/\*.*?\*/", "", open(p, encoding="utf-8", errors="replace").read(), flags=re.S)
        own = re.search(r"^static\s+void\s+power_off\s*\(", t, re.M) is not None     # a module's own (drivers/bt.c)
        check(re.search(r"\bpower_standby\s*\(", t) is None and (own or re.search(r"\bpower_off\s*\(", t) is None),
              "%s: goes to deep standby by itself (power_off or power_standby): use app_switch_off()" % rel)

print("test_switch_off: %d checks, %d failed" % (checks, failed))
sys.exit(1 if failed else 0)
