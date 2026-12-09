FREEBASIC'S HEADERS

The .bi files in this directory are FreeBASIC's own headers, as FreeBASIC
1.10.1 has them in its inc directory, copied unchanged:

  file.bi      FILECOPY, FILEEXISTS, FILELEN and the other file functions,
               and the fbFileMode... and fbFileEncod... constants
  datetime.bi  DATESERIAL, DATEVALUE, YEAR, NOW, DATEADD and the other
               date and time functions, and the fbSunday... and
               fbFirst... constants
  string.bi    FORMAT, which writes a number or a date as a mask says
  vbcompat.bi  Visual Basic's names (vbTab, vbCrLf, vbSunday, ...),
               and datetime.bi, string.bi, dir.bi and file.bi
  dir.bi       the attributes DIR takes and gives (fbDirectory, ...)
  fblimits.bi  the smallest and largest value of each number type
               (FB.MAX_VALUE_INTEGER, ...)
  fbgfx.bi     the graphics constants (GFX_..., the key scan codes
               SC_...), the EVENT record, and the IMAGE header of what
               IMAGECREATE makes (FB.IMAGE, ...)

A program reads one with #include "file.bi". When the name is not found
where the program is, BASIC looks here, on device 8, whichever drive the
program is on, as FreeBASIC's compiler looks in its inc directory.

FreeBASIC is free software: its compiler is under the GNU General Public
License (GPL.TXT), its run-time library under the GNU Lesser General
Public License (LGPL.TXT), with an exception that allows linking it into
programs of any licence. See https://www.freebasic.net for FreeBASIC.
