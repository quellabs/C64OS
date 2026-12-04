' COLORS.BAS - the 256 colours of the 8-bit palette, 16 to a row
'
' LOAD "COLORS.BAS" and RUN; press a key to go back to READY.

DIM AS DOUBLE c, x, y

SCREEN 13
PRINT "THE 256 COLOURS OF THE PALETTE"

' Colour c is the box in column c MOD 16 of row c \ 16.
FOR c = 0 TO 255
    x = 32 + (c MOD 16) * 16
    y = 20 + (c \ 16) * 10
    LINE (x, y)-(x + 14, y + 8), c, BF
NEXT

LOCATE 24, 1
PRINT "PRESS A KEY";
SLEEP
