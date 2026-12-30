# KerfCAM

Tool paths for plasma cutting, for Linux and Windows. KerfCAM keeps the working layout that SheetCam users know, opens
SheetCam jobs and tool sets, and runs SheetCam post processors (`.scpost`) and Lua plugins.

KerfCAM is written from scratch, with its own code and icons. It is not connected with SheetCam.

> **Dry run first.** Check new output in your controller's preview, and run it with the torch off, before you cut.

![The main window, with parts, tools, operations and layers on the left and a nested job in the middle](docs/screenshots/main.png)

## Download

The [releases page](https://github.com/grebz-dev/KerfCAM/releases) has builds that passed the tests on GitHub.

- **Windows, 64-bit:** unzip `KerfCAM-windows-x86_64.zip` and run `kerfcam.exe`.
- **Linux, 64-bit:** on Ubuntu 24.04 or later, install wxWidgets with `sudo apt install libwxgtk3.2-1t64`, unpack
  `KerfCAM-linux-x86_64.tar.gz` and run `bin/kerfcam`.

## What it does

- Opens DXF and SVG drawings, and keeps their layers.
- Parts, tools, operations and layers in panes on the left, and the drawing in the middle.
- Jet cuts with kerf offset, lead in and lead out, overcut, corner loops, holding tabs, path rules and chained cuts. Also drilling, inserted code, post variables and moves.
- Editing modes for start points, tabs, contours, nesting and alignment.
- Contour editing: move or copy to a layer, join open ends, reverse, delete, and select by type.
- Nesting: linked and separate copies, arrays, snap to grid, lock, mirror and rotate.
- Machine, job and application options, simulation, job report and undo.

[docs/compatibility.md](docs/compatibility.md) says what has been compared with real SheetCam files and what has not.

## Screenshots

| | |
| --- | --- |
| **Nesting** ![Nesting mode with one part selected](docs/screenshots/nesting.png) | **Contour editing** ![Contour mode with all holes selected and its menu open](docs/screenshots/contours.png) |
| **Simulation** ![A job partly cut in the simulation](docs/screenshots/simulation.png) | **Job options** ![Job options, material page](docs/screenshots/job.png) |
| **Tool** ![Tool settings](docs/screenshots/tool.png) | **Cut path** ![Jet cut settings with offset, feed rate and leads](docs/screenshots/cut-path.png) |
| **Path rules** ![Path rules](docs/screenshots/path-rules.png) | **Machine** ![Machine options with the post processor and output settings](docs/screenshots/machine.png) |

## Build on Linux

Debian 13, Ubuntu 24.04 or later:

```sh
sudo apt install build-essential cmake ninja-build libwxgtk3.2-dev
cmake -S . -B build -G Ninja
cmake --build build
build/bin/kerfcam
```

## Build on Windows

Install [MSYS2](https://www.msys2.org), open its **MINGW64** shell, then:

```sh
pacman -S --needed git mingw-w64-x86_64-gcc mingw-w64-x86_64-cmake mingw-w64-x86_64-ninja
cmake -S . -B build -G Ninja -DKERFCAM_FETCH_WX=ON
cmake --build build
```

`KERFCAM_FETCH_WX` downloads and builds wxWidgets the first time, which takes a while. The result in `build/bin` needs no
other DLLs. Copy the `posts` and `plugins` folders along with `kerfcam.exe`.

## Posts and plugins

- Import a post with **Options > Machine > Import post**.
- Import a plugin with **Plugins > Manage plugins > Import plugin**, then restart KerfCAM.
- A plugin can read and change files on your computer, so import only plugins you trust.

## Tests

```sh
ctest --test-dir build --output-on-failure
```

### Make a release

GitHub builds only when you ask for a release, so run the tests on your own computer before you push.

1. Raise the version in `CMakeLists.txt`, commit and push to `main`.
2. On the [release page under Actions](https://github.com/grebz-dev/KerfCAM/actions/workflows/release.yml), choose **Run workflow**.
   Pushing a matching tag, such as `v0.2.0`, does the same.

GitHub builds and tests both packages. It creates the tag and publishes the release only if everything passes, and it stops
if that version is already released.

### Compare with SheetCam

To compare with your own SheetCam output, make one folder for each job with its `.job`, `.scpost` and `.tap`, and an
`options.txt` that holds `--inch` if the job is in inches. Then:

```sh
cmake -S . -B build -DKERFCAM_COMPAT_DIR=/path/to/folders
ctest --test-dir build -R sheetcam_output --output-on-failure
```

## Command line

`kerfcam-cli post job.job machine.scpost -o out.tap` writes code without opening a window. Run it with no arguments for the rest.

## Layout

| Folder | Holds |
| --- | --- |
| `src/core` | Geometry, tool paths, job files, drawing import and the post runner. No window needed. |
| `src/gui` | The desktop program and the plugin host. |
| `src/cli` | The command line program. |
| `posts`, `plugins` | Samples that ship with KerfCAM. |
| `third_party` | Lua 5.1 (MIT licence) and part of wxLua (wxWindows licence). |
