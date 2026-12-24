Apps for the GUI tests, installed in `/int/apps` by the test command `apps on` (see `src/gui_test.c`):

- `asteroids_demo`: an AppFS app with its binary on the file system (not in AppFS: the host's AppFS is empty and full)
- `blinky`: an ELF applet (only starts on targets with launcher plugins; the host can't start it)
- `calculator`: a Python script app (its interpreter isn't installed); no icon of its own
- `dice`: an AppFS app without a binary (unavailable); no icon of its own

The binaries are placeholders. The icons are copies of icons in `fat/`.
