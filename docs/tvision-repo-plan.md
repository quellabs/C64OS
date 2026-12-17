# Plan: Turbo Vision for FreeBASIC in a repo of its own

Status: plan, not built.

The BASIC port of Turbo Vision (`disk/BASIC/tvision.bi` and
`disk/BASIC/TVISION/`, see [Turbo Vision in BASIC](tvision-basic.md)) already
runs under plain fbc on a PC (`fbc TVDEMO.BAS -i BASIC`) as well as on
SIXTYFOUR OS. It is a FreeBASIC library, not one for SIXTYFOUR OS alone. The
plan is to give it a repo of its own, so FreeBASIC users who never boot
SIXTYFOUR OS can find and use it, and to bring it back into this repo as a
git subtree. With a subtree a plain clone of C64OS still has everything, and
`build.ps1` copies `disk/` onto the image as before.

## The include search order

fbc looks for an `#include` first in the folder of the file that includes
it, then as the name is written, then in the `-i` folders (`fbIncludeFile`
in fbc's `src/compiler/fb.bas`). SIXTYFOUR OS's BASIC looks in the current
folder and then in device 8's `/BASIC/` folder (`include_text` in
`src/basic/program.c`), never next to the including file. That is why
`tvision.bi` sits in `BASIC/` and includes `"TVISION/CONST.BI"`. A library
that lives in one folder of its own needs fbc's order, so fixing that comes
first. It is a FreeBASIC compatibility fix in its own right.

The work is done on a branch `tvision-fb` from master.

## Step 0: decisions

1. The repo's name and owner, such as `quellabs/tvision-fb` or
   `quellabs/freebasic-tvision`.
2. Its licence. A public repo needs one, and C64OS has no LICENSE file.
3. Where the demos go. Moving `TVDEMO.BAS` and `TVHELLO.BAS` into the
   library folder is the recommendation. Keeping them at the disk root
   leaves the library repo without examples, or with second copies.
4. How the library knows where it runs. Today any platform other than
   Win32, Unix or DOS counts as SIXTYFOUR OS (`TV_FBC_WINDOW` in
   `SCREEN.BI`). The recommendation is for BASIC to define
   `__FB_SIXTYFOUR__`, in the style of fbc's own `__FB_WIN32__` and the
   others, so the library can say what it means.

## Step 1: `#include` looks next to the including file first (C64OS)

- `include_text` in `src/basic/program.c` is given the path of the file the
  `#include` is in and tries `<its folder>/<name>` first, then the name as
  written, then `/BASIC/`, the order fbc uses.
- The preprocessor passes on which file the `#include` is in (it keeps the
  files in `pr->files`).
- `#include once` goes by the path the file was found at, as fbc's does,
  not by the name alone. Two different `CONST.BI` files in two folders are
  then two files.
- Tests in `tests/basic`: an include found next to the includer, which one
  wins when the name is in both places, and folders within folders.
- `docs/basic.md` describes the search order.
- One commit of its own; it is worth having even without the split.

## Step 2: the library in one folder, `disk/BASIC/TVISION/`

- `disk/BASIC/tvision.bi` moves to `TVISION/TVISION.BI`, and its includes
  become `"CONST.BI"` and so on: found next to it by fbc, and by BASIC
  after step 1.
- A new `disk/BASIC/tvision.bi` of one line, `#include "TVISION/TVISION.BI"`,
  keeps existing programs and `fbc ... -i BASIC` working.
- `disk/TVDEMO.BAS` and `disk/TVHELLO.BAS` move into `TVISION/` and include
  `"TVISION.BI"`. They go straight into the folder, not into an `EXAMPLES`
  folder below it: the test drive (`tests/basic/drive.c`) copies only one
  level of folders below `BASIC/`.
- `docs/tvision-basic.md` moves to `TVISION/README.MD`, the library repo's
  README. A short pointer stays in `docs/`, and the links in
  `docs/basic.md`, `docs/tvision.md` and `disk/README.TXT` follow.
- The header comments say "Turbo Vision for FreeBASIC", with SIXTYFOUR OS as
  one of the places it runs. If step 0.4 says so, BASIC defines
  `__FB_SIXTYFOUR__` and `SCREEN.BI` and `FILEDLG.BI` test that in place of
  `TV_FBC_WINDOW`.
- Every `#include` matches the case of the file's name exactly: fbc on
  Linux sees case, FAT and Windows do not.
- A `LICENSE` file in the folder.
- `tests/basic/test_tvision.c` follows the new paths (the demos, and the
  file dialog's listing, which now shows other files).
- Checked: `build.ps1` with all its tests, `fbc TVDEMO.BAS` on the PC, and
  TVDEMO in QEMU.

## Step 3: splitting off the history

- `git subtree split --prefix=disk/BASIC/TVISION -b tvision-fb-split`.
- The library has about nine commits. Before step 2 the split history holds
  only the `.BI` files that were in the folder, not `tvision.bi`, the demos
  or the documentation. That is acceptable. Starting the repo from one
  commit instead would make later subtree pushes line up less cleanly.
- The split commits' messages are read through: some speak of interpreter
  changes that are not in the new repo.

## Step 4: publishing

- The GitHub repo is created, `tvision-fb-split` pushed to it as `main`, and
  a remote added here: `git remote add tvision-fb <url>`.
- The library repo gets CI (GitHub Actions): FreeBASIC installed on Ubuntu,
  the demos built with fbc. That also catches includes whose case is wrong.
- `tvision-fb` is merged into master.

## Step 5: working with it afterwards

- The library is changed here as before. Library commits are kept apart
  from interpreter commits, so the library repo's history reads well.
- Publishing: `git subtree push --prefix=disk/BASIC/TVISION tvision-fb main`.
- Taking in outside contributions:
  `git subtree pull --prefix=disk/BASIC/TVISION tvision-fb main --squash`.
- These commands are written down here (README or `docs/tvision.md`).

## Risks

- Step 1 changes where every program's includes are found. A program that
  counted on a file in the current folder winning over one next to the
  includer would change. That is unlikely, since fbc works the same way.
- Step 2 moves the demos: `LOAD "TVDEMO.BAS"` from the disk root no longer
  finds them; they are in `BASIC/TVISION/`.
- Steps 1 to 3 stay local and can be undone. Step 4 is the public one.
