<!-- The base branch is devel, not main (CONTRIBUTING.md "How code gets
in"). Only a release and an urgent fix go to main. -->

## What and why

<!-- One topic per pull request. What does it change, and why? Link the
issue it closes ("Closes #12"). -->

## Tested

<!-- CI builds and runs `make test`. What it cannot check is the card:
say what ran where. No card? Say so, and we test it for you. -->

- [ ] `make test` passes
- [ ] `make hw-test` passes (changes to the core or anything that writes to the card)
- Card(s): <!-- e.g. GeForce GTS 250, GeForce 8800 GT -->
- Where: <!-- the VM, a real PC, or both -->
- Test programs and games: <!-- e.g. d3dtest, gltest, Quake III, 3DMark2001 SE -->

## Documents

- [ ] The documents this change touches are updated in this pull request
- [ ] What users notice has a line in the next version's section of `RELEASE-NOTES.md`
- [ ] A game result is in `GAMES.md`
