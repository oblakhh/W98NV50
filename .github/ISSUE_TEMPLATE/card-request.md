---
name: New graphics card
about: You own a GeForce 8, 9, 100, 200 or 300 series card the driver does not support yet
title: "Card: <model>"
labels: card
---

**Card** (maker, model, memory):

**NV50INFO.ZIP**: run NV50INFO in plain DOS on the PC with the card and
attach the `NV50INFO.ZIP` it writes here (drag it into this box). It
comes as `NV50INFO-<version>.zip` on the release page and in the kit's
`CARDINFO` folder. Its `README.TXT` says how to run it. Your card's
BIOS is not in the ZIP: NV50INFO keeps it in `NV50INFO\FIRMWARE`.
Keep that folder and leave it out here. We ask for it if we need it.

**If NV50INFO does not run**: what it said (a photo of the screen is
fine), and the card's PCI ID instead (regedit,
`HKEY_LOCAL_MACHINE\Enum\PCI\`, the key that starts with
`VEN_10DE&DEV_`):

**Can you test builds on it?** On a real Windows 98 PC, in a Linux PC
with QEMU, or both:

**Anything else you know** (the PC, other systems on it, a register
dump taken under Linux with nouveau):
