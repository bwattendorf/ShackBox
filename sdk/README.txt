The ShackBox SDK @VERSION@
==========================

Write your own app for an IC-705 that runs ShackBox. Receive only.

    python3 sdk.py compiler                    once: gets the free ARM compiler
    python3 sdk.py new MYAPP --maker "MY CALL" a new app in the folder MYAPP
    python3 sdk.py build MYAPP                 makes MYAPP/build/MYAPP.BIN
    python3 sdk.py test MYAPP                  runs it on this PC, with pictures
    python3 sdk.py copy MYAPP E:\              puts it on the radio's SD card

On Windows type "py" for "python3". "test" needs Linux, or WSL on Windows.

Read docs/MAKE_AN_APP.md first: it starts from nothing.

An app has full control of the radio's hardware. The SDK offers no transmit,
but that is not a lock. Only run apps from people you trust.

    docs/       the guide, and the plan (what is stable, what may change)
    examples/   counter (touch keys and dials), rtty_rx (a receiver),
                notes (a file on the card), fmdata (the raw FM signal)
    template/   what "new" starts from
    include/    what your app may use
    lib/        the kit and the receivers, built
    kit/        the kit's source, to read
    tools/      what sdk.py uses
    licenses/   the licence of every part

PC-tested, radio check pending.
