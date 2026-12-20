---
name: New graphics card
about: Your GeForce 8, 9, 100, 200 or 300 series card is not on the supported list
title: "Card: <model>"
labels: card
---

Thank you! This is how it goes (`INSTALL.TXT` section 10 in the kit
has it in full):

1. You try the driver with your card: it might just work.
2. You send us your results here, whether it worked or not, with the
   two files below.
3. If it all works, your card goes on the supported list.
4. If something does not work yet, we look into it with you, and we
   may ask for your card's BIOS file.

**Card** (maker, model, memory) and its PCI ID (regedit,
`HKEY_LOCAL_MACHINE\Enum\PCI\`, the key that starts with
`VEN_10DE&DEV_`):

**NV50INFO.ZIP**: run NV50INFO in plain DOS on the PC with the card
and attach the `NV50INFO.ZIP` it writes (drag it into this box). It is
in the kit's `CARDINFO` folder and on the release page as
`NV50INFO-<version>.zip`. Its `README.TXT` says how to run it. Your
card's BIOS is not in the ZIP: NV50INFO keeps it in
`NV50INFO\FIRMWARE`. Keep that folder and leave it out here. We ask
for it if we need it. If NV50INFO does not run, say what it showed (a
photo of the screen is fine).

**Did you try the driver?** If your card is one of the cards
`C:\W98NV50\TRY\NV50TRY.INF` offers, install it from there and tell us
what happened. If you did not try it, say so: the report alone helps
too.

**The driver's log**: Start > Run > `C:\W98NV50\NVLOG` before you
restart, then attach `C:\NVLOG.TXT`. If Windows did not come up with
the driver, run NVLOG once Windows runs again: the top of the file
says why the last start failed.

**What worked and what did not**:

- The desktop at your resolution:
- Each screen and how it is connected:
- The fan and the temperature (the GeForce tab's Fan group): does the
  fan get faster when the card gets warm, and how warm does it get in
  a game?
- A full-screen DOS box (Alt+Enter):
- Games (name, Direct3D, OpenGL or DOS, how they ran):
- The test programs in `BENCH`, if you ran them (`D3DTEST`,
  `D3D8TEST`, `GLTEST`: their results are in the log):

**The PC** (mainboard, CPU, memory, DirectX version):

**Can you test builds on it?** On a real Windows 98 PC, in a Linux PC
with QEMU, or both:
