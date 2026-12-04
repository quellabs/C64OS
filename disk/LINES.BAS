' LINES.BAS - fans of lines in shifting colours, on a 32-bit screen
'
' LOAD "LINES.BAS" and RUN; press a key to go back to READY.

CONST W = 640
CONST H = 480

DIM AS DOUBLE i, t

SCREENRES W, H, 32

' Two fans, from opposite corners, fading from one colour to another.
FOR i = 0 TO W STEP 8
    t = i / W
    LINE (0, H - 1)-(i, 0), RGB(INT(255 * t), 64, INT(255 * (1 - t)))
    LINE (W - 1, 0)-(W - 1 - i, H - 1), RGB(64, INT(255 * t), INT(255 * (1 - t)))
NEXT

' A frame around it all.
LINE (0, 0)-(W - 1, H - 1), RGB(255, 255, 255), B

LOCATE 2, 3
PRINT "PRESS A KEY";
SLEEP
