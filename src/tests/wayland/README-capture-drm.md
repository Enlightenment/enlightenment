# Checking screen capture on a real wl_drm session

The suites run the capture code on the headless backend only. On the real
DRM canvas of the `wl_drm` module (an EFL with
`ecore_evas_gl_drm_render_node_get()`, which defines
`HAVE_ECORE_EVAS_GL_DRM_DEVICE_FRAMES` in `config.h`) it has not been run:
no card and no DRM master were available where it was written. This is what
to try by hand, on a spare VT, in about 30 minutes. Do not do it in your
live session: E takes the card.

Out of scope here: rotated outputs (a snapshot, in shared memory only),
`wl_wl` and `wl_x11`, more than one GPU, the software `drm` engine, and
client buffers lifted onto KMS planes: with `E_USE_HARDWARE_PLANES` set in
E's environment (off by default, `src/bin/e_pixmap.c`) they leave a hole in
the captured frames of an output.

## Setup

`$P` is the prefix the EFL with `ecore_evas_gl_drm_render_node_get()` is
installed in. `build` is a build of this tree with
`-Dwl=true -Dtests=true`.

```sh
ninja -C build        # read its last line
grep DEVICE_FRAMES build/config.h        # must show the define
```

The clients whose name ends in `_dmabuf_frames` are only built when
`HAVE_ECORE_EVAS_GL_DRM_TARGET` is defined in `config.h` and gbm is found
(`src/tests/wayland/meson.build`); the other `_dmabuf` clients need gbm
only. Check that they exist, or the checks below that use them cannot run:

```sh
grep DRM_TARGET build/config.h
ls build/src/tests/wayland/test_wl_*_dmabuf*
```

All commands run from the root of the source tree. On the spare VT,
logged in as the user that owns the seat (no X, no other compositor):

```sh
export PATH=$P/bin:$PATH LD_LIBRARY_PATH=$P/lib/<multiarch>
RUNDIR=$(mktemp -d "$XDG_RUNTIME_DIR/e-capture.XXXXXX"); chmod 700 "$RUNDIR"
echo "$RUNDIR"
E_TEST_BACKEND=drm E_TEST_COMP_ENGINE=gl E_TEST_MODULE=wl_test,conf_randr \
    sh build/src/tests/e-test-compositor "$RUNDIR" \
    >"$RUNDIR/enlightenment.log" 2>&1
```

`e-test-compositor` stages the build with `meson install --destdir` and
starts that E with a private `HOME` and the `wltest` profile, as the suites
do; `E_TEST_BACKEND=drm` is passed on as `E_WL_FORCE=drm`. Whether E
starts under a private `XDG_RUNTIME_DIR` on a logind seat is not verified.

The clients need E's private `wl_test` protocol (the `wl_test` module,
loaded above) and a permission file for the capture protocols that they
write themselves. They cannot capture an ordinary session as they are.
From another shell (ssh, so the VT stays on E), with `RUNDIR` as echoed:

```sh
export PATH=$P/bin:$PATH LD_LIBRARY_PATH=$P/lib/<multiarch>
export XDG_RUNTIME_DIR=$RUNDIR
for s in "$RUNDIR"/wayland-*; do
    [ -S "$s" ] && WAYLAND_DISPLAY=$(basename "$s") && break
done
export WAYLAND_DISPLAY
export E_TEST_PRIVILEGES_DIR=$RUNDIR/.e/e/wayland-privileges
T=build/src/tests/wayland
# A client first checks that the capture globals are hidden from it, then
# grants itself the privilege for its own binary, and E keeps that grant: a
# second run of any client fails with "hidden: ..." unless the grants of the
# earlier runs are gone. Run every client through this, loops included.
run() { rm -f "$E_TEST_PRIVILEGES_DIR"/test-capture-*.desktop; "$@"; }
```

Each client exits 0 and prints `<name>: ok` on a pass, 77 when it skips.
`E_TEST_WAIT_SECONDS` raises the time it waits for an event (10 s by
default). They draw their own windows and read the screen back through
`wl_test`. A client names the case that failed.

The output clients run, after the cases about capture, two that make
outputs of their own with `wl_test`, which no real monitor setup was
meant for: `removed` (adds a zone and removes it again; it fails with
`removed: N outputs, wanted 2` when E has two real outputs) and, in the
dmabuf-frames build, `many outputs` (adds zones, wants `MANY_ZONES + 1`
outputs). In the dmabuf-frames client they are the last two cases. In the
shared memory client `removed` is followed by one case, `truncated window`,
which a failure of `removed` skips. A failure that names them, after every
earlier case passed, is not a finding about the fast path. What they do on
a real monitor is not verified. No client can run the cases of the output
without them, except `E_TEST_CAPTURE_ONLY=bench` (check 9) and `=resize`
(which resizes the output through `wl_test`: not verified on hardware).

A third-party capturer (`wayvnc`, OBS through xdg-desktop-portal, `grim`)
may speak ext-image-copy-capture-v1: not verified, and E has to know them
as privileged clients, which the wltest profile does not do.

## Checks

1. E came up on the canvas of the device, with GL.

   ```sh
   run env E_TEST_GL=1 E_TEST_ENGINE=gl_drm $T/test_wl_engine
   ```

   Pass: `test-engine: ok` (it fails if E fell back to the buffer engine,
   to another engine, or does not offer `zwp_linux_dmabuf_v1`).
   `grep -i "err\|gbm" "$RUNDIR/enlightenment.log"` shows nothing about a
   gbm device, now or after any of the checks below. Pass: no ERR line from
   gl_drm. The first capture makes a second canvas on the render node of the
   GPU of the card, which has to share the gbm device of the screen.

2. The render node beside the card can be opened by the session user. The
   capture canvas draws on it (EFL's `render_node_get` finds it from the
   card), and it is the likeliest thing to differ on a real machine.

   ```sh
   ls -l /dev/dri/card* /dev/dri/renderD*
   run $T/test_wl_capture_window
   grep -i "err\|render node\|cannot be drawn\|eglMakeCurrent\|BAD_MATCH" \
       "$RUNDIR/enlightenment.log"
   ```

   Pass: the user can read and write the `renderD*` node of the GPU of the
   card (owner, group `render` or an ACL, checked with `id`), and the
   client prints `ok`, and the log has no ERR from gl_drm or EGL at that
   first capture (`eglMakeCurrent` or `BAD_MATCH` is the sign of a context
   made on a gbm device that is not the one of the screen). A warning
   `the GPU of the main canvas has no render node` (logged once) or
   `... cannot be drawn on with GL` means capture quietly stays on the
   snapshot and shared memory: that is a finding on a machine that has a
   render node.

3. The modifier and the plane count of the frames of the device. The
   scanout buffers are made by the driver, and their layout is the one
   thing no test could see: a frame of a modifier that the capture canvas
   cannot import is the likeliest failure of the dmabuf path. Nothing prints
   them today. The least invasive way that works from the source is a
   temporary line in `e_comp_canvas_frame_dmabuf_get()`
   (`src/bin/e_comp_canvas.c`), after the call to
   `ecore_evas_gl_drm_frame_dmabuf_get()` succeeds, to rebuild with:

   ```c
   INF("device frame: modifier %#llx, %u planes",
       (unsigned long long)out.modifier, out.plane_count);
   ```

   Start E (above) with `EINA_LOG_LEVELS=e:3` exported, which
   `e-test-compositor` may or may not pass on (not verified; look for the
   line in the log), then run one of the dmabuf-frames clients of check 8.
   Record the value: `0x00ffffffffffffff` is DRM_FORMAT_MOD_INVALID (the
   driver gave none), a vendor value is a tiled or compressed layout, and
   more than one plane means an auxiliary surface. Pass: the clients of
   checks 6 to 8 pass with whatever it is, and the pixels are right in
   them. Do not commit the line.

4. 60 fps kept with a full-screen shared memory capture of the output. The
   read back of the screen for a shared memory frame is synchronous on the
   main loop of E, so this is where the cost shows. Start an animating
   client of your own (any: a terminal scrolling, a client with its own
   frame counter; none is supplied), and watch it with no capture running.
   Then:

   ```sh
   while :; do
       run env E_TEST_CAPTURE_ONLY=bench $T/test_wl_capture_output
   done
   ```

   Stop it with Ctrl+C. Pass: each run prints `bench WxH: ... ms from
   request to ready`, and the animation stays at the refresh rate of the
   monitor, as it did with no capture running. Write down the ms and the
   refresh rate if it does not: a drop is a finding about the readback, not
   a failure of the feature.

5. Blank and wake while capturing. With the loop of check 9 (below)
   running, blank
   the screen (DPMS or a screensaver), wait 10 s, wake it with a key or the
   pointer. Pass: the screen comes back, E has no new ERR, and the loop
   captures again and its benches succeed. Not verified how to blank it
   under the wltest profile: it sets `screensaver_enable` to 0, and E's
   DPMS follows that setting (`src/bin/e_dpms.c`), so it does not blank
   by itself, and nothing in the profile binds a key to it. Turning the
   screensaver on in the screen setup of E is the way to try, not verified.

6. Window to a dmabuf, content right, modifiers.

   ```sh
   run env E_TEST_GL=1 $T/test_wl_capture_dmabuf
   ```

   In this check and the next, `E_TEST_GL=1` makes E not offering dmabuf or
   not drawing with GL a failure; without it that is a skip (exit 77),
   which hides what is being checked. A 77 here is a failure. Pass:
   `test-capture-dmabuf: ok`, with a `modifier ... advertised` line for
   each modifier E offers, and `tested` for each that gbm can allocate;
   `offered, not tested` lines are acceptable, a failure of "offers N
   modifiers ... and gbm can make none" is not. The offered modifiers are
   those of the capture canvas, not of the scanout buffers (check 3).

7. Window, shared memory and dmabuf.

   ```sh
   run $T/test_wl_capture_window
   run env E_TEST_GL=1 $T/test_wl_capture_window_dmabuf
   run env E_TEST_GL=1 E_TEST_CAPTURE_DMABUF=1 \
       $T/test_wl_capture_window_dmabuf_frames
   ```

   The last is the same cases, frames drawn into dmabufs. Pass: `ok` for
   each, no 77.

8. Output, shared memory and dmabuf. The clients capture the first
   `wl_output` only.

   ```sh
   run $T/test_wl_capture_output
   run env E_TEST_GL=1 E_TEST_CAPTURE_DMABUF=1 \
       $T/test_wl_capture_output_dmabuf_frames
   ```

   Pass: `ok` for each, or a failure that names `removed:` or
   `many outputs:` only (see above).

9. Speed, no tearing, 60 fps kept. Start an animating client of your own
   on the screen, then run the benches, each in a loop:

   ```sh
   while :; do
       run env E_TEST_GL=1 E_TEST_CAPTURE_DMABUF=1 E_TEST_CAPTURE_ONLY=bench \
           $T/test_wl_capture_output_dmabuf_frames
   done
   ```

   and the same with `test_wl_capture_window_dmabuf_frames`
   (`E_TEST_CAPTURE_BENCH_REUSE=1` for a capturer that keeps its buffer).
   Each run of a bench is 100 frames. Pass: each prints
   `bench WxH: ... ms from request to ready ... frames drawn per frame
   captured`, with about one frame drawn per frame captured, in every
   iteration; the animation shows no tear and stays at the refresh rate of
   the monitor, as it does with no capture running. Stop a loop with
   Ctrl+C.

10. A capturer that stops reading. Run the loop of 9 in the background of
    another shell, with `E_TEST_WAIT_SECONDS=30` added to its `env`, and
    stop the client that is running at that moment:

    ```sh
    ( while :; do
          run env E_TEST_GL=1 E_TEST_CAPTURE_DMABUF=1 \
              E_TEST_CAPTURE_ONLY=bench E_TEST_WAIT_SECONDS=30 \
              $T/test_wl_capture_output_dmabuf_frames
      done ) &
    LOOP=$!
    until PID=$(pgrep -n -f '[t]est_wl_capture_output_dmabuf_frames') &&
          kill -STOP "$PID" 2>/dev/null; do sleep 0.05; done
    sleep 10
    kill -CONT "$PID"
    ```

    The `until` retries until it stops a client that is alive, since a
    bench ends within a few seconds and the loop starts the next one.
    Pass: the screen (the animating client, the pointer) keeps updating
    throughout, and the loop goes on after `-CONT`. End it with
    `kill $LOOP; pkill -f '[t]est_wl_capture_output_dmabuf_frames'`.

11. VT switch. With the loop of 9 running (`E_TEST_WAIT_SECONDS=30` too),
    switch away (Ctrl+Alt+F<n>, or `chvt`) and back after 10 s. Pass: E and
    the loop are alive and the screen updates after the return, the benches
    succeed again, and the log has no new ERR. What the benches do while
    away is not specified.

12. Mode change and unplug/replug. Unplugging a monitor already loses
    buffers with no capture at all, so first do it with none: change the
    mode of the output (the screen setup dialog of `conf_randr`, which the
    wltest profile does not give a way to open: not verified how), then
    unplug and replug the monitor, and note what E and the screen do and
    what its log says. Then do the same with the loop of 9 running. Pass:
    E stays up, the loop runs again once the output is back, content right
    as in check 8, and nothing differs from the run with no capture, log
    included. Any difference is the finding. E does not recreate its device
    canvas, so no ERR about a gbm device should come; one here is a finding.

13. Two outputs, if you have them: plug the second monitor before starting
    E. ecore_evas drives one output only on this engine, and did before
    the capture work: the first output updates, the second is expected not
    to, with or without capture. Pass: the first output updates while the
    loop of 9 runs, and the second does what it does with no capture. Check
    8 is expected to fail in `removed` here (see above), after the cases
    before it passed. The clients capture only the first output; capturing
    the second needs a capturer that picks an output (not verified).

14. Rotation falls back to shared memory. Rotate the output to 90 (the
    screen setup of `conf_randr`, as in 12) and run:

    ```sh
    EV='ext_image_copy_capture_session_v1[@#][0-9]+\.dmabuf_(device|format)'
    run env WAYLAND_DEBUG=1 E_TEST_CAPTURE_ONLY=bench \
        $T/test_wl_capture_output 2>&1 | grep -E "$EV|bench"
    ```

    The session events are `dmabuf_device` and `dmabuf_format` of
    `ext_image_copy_capture_session_v1` (the protocol XML); a plain `grep
    dmabuf` would also match the `wl_registry.global` line that announces
    `zwp_linux_dmabuf_v1`, which is there in both cases. Pass: no
    `dmabuf_device` or `dmabuf_format` event on that session and the bench
    prints its line (shared memory frames). Rotate back to 0 and run it
    again: the events are there. Not verified: a dmabuf frame of a session
    opened before the rotation failing without a crash, since no client
    keeps one session across a rotation (a bench is 100 frames); and how
    the capture looks (rotated or not) while rotated.

Stop E with Ctrl+C on its VT, or `kill` it. Keep `$RUNDIR/enlightenment.log`
and `$RUNDIR/.e` if something failed, and say which of the checks above did.
