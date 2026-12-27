# The 5x7 font of the test pages

`font5x7.txt` holds the letters of JJ1BBY's app SDK (ic_cfw_apps,
`sdk/src/font5x7.c`, commit 21cd2a48, SDK 0.2.3): 95 lines for the
characters 32 to 126, seven rows each, bit 4 the left dot. Only the host
tests use it, to draw a page as the radio would. The apps carry no font:
the SDK draws their text.

Licence: MIT, `LICENSE` beside this file, copied from `sdk/LICENSE`.
