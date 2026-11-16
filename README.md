# Blueprint Variants

**Status: in development.** Not on ficsit.app yet. The current build (0.1.0, milestone M1) only *reports* what it
would generate; it writes nothing.

Build a machine-array blueprint once with its input and output on one side, tag it, and when you save it in the
Blueprint Designer the mod makes the versions with the input and/or output on the other side for you, straight into
the game's blueprint menu, with no reload and nothing to install besides the mod.

### How it works
Tags go at the end of a blueprint's description:

| Tag on `Foundry Array 3x1 R-R` | Generates |
|---|---|
| `[variants]` | every side the blueprint has splitter/merger rows for |
| `[variants: in]` | `… L-R` (splitter rows reversed: input enters on the other side) |
| `[variants: out]` | `… R-L` (merger rows reversed: output leaves on the other side) |
| `[variants: flow]` or `[variants: in,out]` | `… L-R`, `… R-L` and `… L-L` |

- The name must end in `R-R`, `L-R`, `R-L` or `L-L` (input side, then output side). Any of the four can be the source.
- Only the splitter/merger rows change; machines, lifts, walls and power stay where they are.
- Generated copies are marked `[generated: from R-R #<fingerprint>]` and are never used as sources.
- A copy you've edited by hand is never overwritten, and the source blueprint is never written.

Planned: `[mirror]` for left/right mirrors of roads, tracks and belt connectors (version 1.1).

### Compatibility
- Satisfactory 1.2 (build 517554 or newer) with SML 3.12 or newer.
- Single-player (and the host of a session) for now; multiplayer support is planned for a later release.

### Building
Developed with the Linux SML toolchain (Coffee Stain's Unreal Engine 5.6.1-CSS, msvc-wine). It's a C++-only mod in
the SatisfactoryModLoader starter project's `Mods/` folder: build `FactoryEditor`, then package with Alpakit /
`RunUAT PackagePlugin -dlcname=BlueprintVariants`.

### License
MIT (see `LICENSE`).
