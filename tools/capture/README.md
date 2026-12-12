# tools/capture: frames of the card's output

Here you find host-side programs that judge what the capture device
delivers. They are optional: they need a USB capture device on the card's digital output
and `tools/vm/capd.py` holding its stream (docs/environment.md 5.14).
Single frames come from `tools/vm/capshot.py`, and how the capture path
is used in a session is in [docs/tools.md](../../docs/tools.md).

| Program | What | Needs |
| --- | --- | --- |
| `capwatch.py --box X,Y,W,H [--ref FRAME] [--seconds N] [--thresh T] [--out DIR] [--max-saved K]` | a client of capd's `stream.sock`, so capd stays the device's one reader: every frame's box (e.g. a game's status bar) against a reference frame, the frames that differ counted and the first few saved with the frame before, nothing else kept. It catches one-frame glitches a single `capshot` misses: the display start caught between its registers in a DOS box (`docs/hw/display.md` "Release and DOS boxes"), frames from a wrong page in `VBEPACE`. It sees every second frame of a 60 Hz picture | capture device, capd |
| `compare.py golden.png actual.png [threshold]` | image diff of a golden image against a capture: the mean absolute per-channel difference and the fraction of pixels over 8/255, exit 1 above the threshold (default 2.0). It resizes the capture to the golden image's size | `python3-pil` |

`compare.py` is the judge `tests/sdk/README.md` names for the planned
golden-image comparisons. No golden images exist (docs/testing.md 5).
