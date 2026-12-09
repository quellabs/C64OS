WELCOME TO SIXTYFOUR OS.

This file is on drive A: the disk run.ps1 gives the virtual machine. It is
built from the disk/ folder of the SIXTYFOUR OS source. Put your own files there,
then start run.ps1 with -NewDisk to rebuild the disk.

Try:
  DIR          list the files in the current directory
  DIR *.TXT    list only the text files
  CD NAME      go into a directory (CD .. goes back up, CD / to the top)
  DRIVE        show the selected drive
  DRIVE B      select drive B
  HELP         list all commands

To read or change a text file: LOAD "EDIT.PRG", then RUN.

Sample BASIC programs: LOAD "NAME.BAS", then RUN.
  GUESS.BAS    guess the number the computer is thinking of
  PRIMES.BAS   the prime numbers up to 1000
  COLORS.BAS   the 256 colours of the palette, in SCREEN 13
  LINES.BAS    fans of lines on a 640x480, 32-bit screen

FreeBASIC's headers, which a program reads with #include "file.bi", are
in the BASIC directory (see BASIC/README.TXT there).

In the GAMES directory (CD GAMES first):
  KEEPER.BAS   THE KEEPER'S LIGHT, a text adventure on a lighthouse island
