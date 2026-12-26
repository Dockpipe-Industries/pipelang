# Offline settings exchange

The package exchange test uses three unchanged Apache-2.0 sources from
[PipeKit.Controls](https://github.com/Dockpipe-Industries/pipekit/tree/6116b57f65ddcc24ebc226600ea5f74f5df392a2/packages/PipeKit.Controls/src).
These files are test inputs only. The SDK build and distribution do not need them.
Each host checks the sources against the settings example's package lock before
seeding its private cache. The installed package client performs the offline install.

To refresh the fixture, set PIPEKIT to a local PipeKit checkout containing
the reviewed revision. Run from the PipeLang repository root. For an upgrade,
update the settings example's lock through the package client and select the
matching revision here.

```sh
revision=6116b57f65ddcc24ebc226600ea5f74f5df392a2
git -C "$PIPEKIT" archive "$revision:packages/PipeKit.Controls/src" \
    Filament.pipe Forms/Controls.pview Forms/Controls.pxml |
    tar -x -C workflows/release/assets/settings/PipeKit.Controls/src
```
