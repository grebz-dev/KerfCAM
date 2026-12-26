# How closely KerfCAM matches SheetCam

SheetCam's own program was not used or taken apart to write KerfCAM. Its behaviour was worked out from the manual, from
public posts and plugins, and from jobs that people published with the `.tap` files SheetCam made from them.

## Compared with real output

Eleven published jobs with a `.tap` were compared. Line numbers and the sign of zero were ignored.

| Result | Jobs |
| --- | --- |
| Same line for line | 7. The post's `refDistance` had to be set to 25 instead of the published 75, which is a value inferred from the `.tap` files. |
| Same apart from one `G01` line with no movement | 1, a plate marker and plasma job in inches. The post's `markerX` had to be set to 78 instead of 79. |
| Same cuts, but made with another version of the post that writes an extra `G00 Z` line | 1 |
| Cannot be compared fully, because the job was edited after its `.tap` was made | 2. The offset paths that can still be compared agree. |

These jobs use inside, outside and no offset, perpendicular lead ins, circles, slots, mirrored and rotated parts, a plate
marker and two posts. They are small, one-part jobs.

## Not yet compared

- Jobs with several nested parts, linked copies or an array.
- Holding tabs, corner loops, path rules, chained cuts, overcut, lead outs and the remnant cutoff.
- The cutting order SheetCam picks for a new job. A job that already holds its order keeps it. A new one can be cut in a different order.
- The names of path rules other than "before the end" and "on small circles". The other names in the job file are guesses.
- Holding tabs that are already in a SheetCam job. KerfCAM keeps its own tabs in the job file, which SheetCam ignores.
- Whether SheetCam can open a job that KerfCAM saved.
- Wiggle and moving pierces are kept in the job file but are not used in the output.

## Plugins

SheetCam plugins are Lua scripts that call `wx.*` and `sc.*`. KerfCAM has the `wx.*` functions through wxLua, and these parts of `sc.*`:

- menus and actions
- parts, operations and tools
- the drawing view and its bitmap
- unit constants

A plugin that asks for something else stops with a message that names it. Some plugins cannot run:

- Plugins that load a Windows DLL, such as machine links and the rotary plasma plugin. They cannot run on Linux, and KerfCAM does not load their DLLs on Windows.
- Plugins compiled with "Compile Lua macro", which have not been tested.

`plugins/RotaryPlasma/rotaryhelper.lua` is a small stand-in, so posts that load the rotary helper still work for flat sheets.

## Rules measured from SheetCam's output

- An arc lead in is a quarter turn whose radius is 0.64 of the stated length.
- A lead that does not fit is shortened by 20 percent until it does.
- When a cut starts at a corner that points away from the waste, the start moves back by half the lead length.
- Arcs shorter than the post's `minArcSize` are written as moves, and moves shorter than 0.01 mm are left out.
- `post.ArcAsMoves` rounds a signed count, so counter-clockwise arcs get one segment fewer than clockwise ones.
