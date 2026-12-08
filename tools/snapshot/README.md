# Display screenshots

Renders every display page on the device with LVGL's snapshot API and sends
the pixels over the USB serial log; two scripts on the computer turn them
into GIFs. Nothing here is in the normal firmware: `snapshot.yaml` (repo
root) is `dev.yaml` plus `snapshot_pkg.yaml`.

| File | Purpose |
|---|---|
| `components/lvsnap/` | External component: enables `LV_USE_SNAPSHOT`; `lvsnap::dump(obj, name, bpp)` and `lvsnap::page(screen, name)` (the page and the top layer) log the pixels, run-length encoded, as numbered base64 lines |
| `snapshot_pkg.yaml` | Two diagnostic buttons in HA: **Screenshot All Pages** (shows each page, fills in sample texts, dumps it; logs `SNAPS DONE` at the end) and **Screenshot Current Page** (dumps what is on the display, named after its page) |
| `recv.py` | Reads the log from USB, checks the line numbers and pixel counts, writes one `.rgba` file per dump |
| `togif.py` | Composites the top layer over each page, masks it to the round display, writes GIFs (`settings_full`, the whole settings list, unmasked) |

## Steps

The Watcher must be on this computer's USB (the back port): the log is on
`/dev/ttyACM1`. The first build after switching between `dev.yaml` and
`snapshot.yaml` recompiles LVGL (a few minutes).

```bash
./venv/bin/esphome compile snapshot.yaml
./venv/bin/esphome upload snapshot.yaml --device /dev/ttyACM1
python3 tools/snapshot/recv.py /tmp/snaps 900      # then press a Screenshot button in HA
./venv/bin/python -I tools/snapshot/togif.py /tmp/snaps screenshots
./venv/bin/esphome run dev.yaml --device /dev/ttyACM1   # normal firmware back
```

With `recv.py` running, press **Screenshot All Pages** or **Screenshot
Current Page** on the device page in HA. All pages takes about 5 minutes at
115200 baud (the camera picture is most of it), and recv.py stops at its
`SNAPS DONE`; with Current Page it keeps listening (for more presses) until
its time is up. recv.py prints `OK` or `BAD` for each dump. At 921600 baud
the log came through corrupted, so it stays at 115200.

To capture your own camera picture and its description: take the picture
in the Camera app, press **Screenshot Current Page** while the description
is on the reply page (saved as `assistant_speaking`), and again once it is
back on the camera page (`camera_picture`).

* "busy" opening `/dev/ttyACM1` just after plugging in: ModemManager is
  probing the port; retry after a few seconds
* `snapshot_pkg.yaml` sets the texts of the assistant pages (heard question,
  reply, error) and the battery notice to samples; the radar and aircraft
  details are live; the camera takes a real picture and the AI Task
  describes it (HA must be connected), shown on the reply page
  (`camera_description`)
* to capture only some pages, copy `snapshot_pkg.yaml`, trim `snap_all`, and
  point `snapshot.yaml` at the copy
