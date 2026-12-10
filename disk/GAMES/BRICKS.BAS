' BRICKS.BAS - knock down the wall
'
' @CD:GAMES, LOAD "BRICKS.BAS" and RUN.
'
' Move the bat with the mouse, or with the left and right arrow keys.
' A click or the space bar serves the ball, ESC ends the game.
'
' It shows how a game is made: two pages, so that nothing flickers, keys
' that are held down (MULTIKEY), the mouse, pictures and sound.

#INCLUDE "fbgfx.bi" ' the keys' names, such as FB.SC_LEFT

CONST W = 640, H = 480

' The wall: where it starts, and the room each brick has.
CONST COLS = 10, ROWS = 6
CONST WALLX = 20, WALLY = 70
CONST CELLW = 60, CELLH = 22

CONST BATY = 440, BATH = 10, BATW = 90
CONST BATSTEP = 8           ' pixels a frame, with the keys
CONST R = 6                 ' the ball's radius

ENUM Phases
    SERVING                 ' the ball lies on the bat
    PLAYING
    OVER                    ' the last ball is lost
END ENUM

TYPE BallType
    AS SINGLE x, y          ' its middle
    AS SINGLE vx, vy        ' how far it moves each frame
END TYPE

DIM SHARED AS BallType ball
DIM SHARED AS LONG wall(0 TO COLS - 1, 0 TO ROWS - 1)   ' 1: a brick
DIM SHARED AS LONG bricksLeft
DIM SHARED AS SINGLE batX                               ' its left edge
DIM SHARED AS LONG score, best, balls, level, phase
DIM SHARED AS LONG fire                                 ' 1: just pressed
DIM SHARED AS LONG quit
DIM SHARED AS ANY PTR backdrop, ballPicture

' The colours of the rows of bricks, from the top.
DIM SHARED AS ULONG colours(0 TO ROWS - 1) = { _
    RGB(230, 70, 80), RGB(240, 140, 60), RGB(240, 210, 80), _
    RGB(90, 200, 110), RGB(80, 160, 240), RGB(160, 110, 230) }

DECLARE SUB MakePictures()
DECLARE SUB NewGame()
DECLARE SUB NewWall()
DECLARE SUB ReadPlayer()
DECLARE SUB Serve()
DECLARE SUB MoveBall()
DECLARE SUB LoseBall()
DECLARE SUB DrawAll()
DECLARE SUB Middle(y AS LONG, text AS STRING)

' ---- The game

DIM AS LONG page = 1

SCREENRES W, H, 32, 2
SETMOUSE , , 0              ' no pointer: the bat follows the mouse
MakePictures
NewGame

DO
    ReadPlayer

    SELECT CASE phase
    CASE SERVING
        ball.x = batX + BATW / 2
        ball.y = BATY - R
        IF fire THEN Serve
    CASE PLAYING
        MoveBall
    CASE OVER
        IF fire THEN NewGame
    END SELECT

    ' Draw on the page that is hidden, then show it.
    SCREENSET page, 1 - page
    DrawAll
    SCREENSET page, page
    SCREENSYNC
    page = 1 - page
LOOP UNTIL quit

IMAGEDESTROY backdrop
IMAGEDESTROY ballPicture
SixtyFour.Silence()

' ---- Starting

' Draws the pictures: the sky behind it all, and the ball.
SUB MakePictures()
    backdrop = IMAGECREATE(W, H)
    FOR y AS LONG = 0 TO H - 1
        LINE backdrop, (0, y)-(W - 1, y), RGB(10 + y \ 16, 10 + y \ 24, 30 + y \ 8)
    NEXT
    FOR i AS LONG = 1 TO 150
        PSET backdrop, (INT(RND * W), INT(RND * H)), RGB(150, 150, 190)
    NEXT

    ' What IMAGECREATE leaves around the ball is see-through.
    ballPicture = IMAGECREATE(R * 2 + 1, R * 2 + 1)
    CIRCLE ballPicture, (R, R), R, RGB(210, 210, 220), , , , F
    CIRCLE ballPicture, (R - 2, R - 2), 2, RGB(255, 255, 255), , , , F
END SUB

SUB NewGame()
    score = 0
    balls = 3
    level = 1
    batX = (W - BATW) / 2
    NewWall

    SixtyFour.Silence()
    SixtyFour.Instrument(1, "SQUARE")
    SixtyFour.Play(1, "T160 V70 O4 L8 C E G >C <G >C4")
END SUB

SUB NewWall()
    FOR row AS LONG = 0 TO ROWS - 1
        FOR col AS LONG = 0 TO COLS - 1
            wall(col, row) = 1
        NEXT
    NEXT
    bricksLeft = COLS * ROWS
    phase = SERVING
END SUB

' ---- The player

' Moves the bat, and sees whether the player serves or stops.
SUB ReadPlayer()
    STATIC AS LONG lastX = -1, wasDown
    DIM AS LONG x, y, wheel, buttons = 0, down
    DIM AS STRING k

    ' The mouse has the bat only when it moves, so that the keys can too.
    ' Without a mouse, GETMOUSE does not give 0.
    IF GETMOUSE(x, y, wheel, buttons) = 0 THEN
        IF lastX >= 0 AND x <> lastX THEN batX = x - BATW / 2
        lastX = x
    ELSE
        buttons = 0
    END IF

    IF MULTIKEY(FB.SC_LEFT) THEN batX -= BATSTEP
    IF MULTIKEY(FB.SC_RIGHT) THEN batX += BATSTEP
    IF batX < 0 THEN batX = 0
    IF batX > W - BATW THEN batX = W - BATW

    ' Only a fresh press counts, not a button that is still down.
    IF (buttons AND 1) OR MULTIKEY(FB.SC_SPACE) THEN down = 1
    fire = 0
    IF down = 1 AND wasDown = 0 THEN fire = 1
    wasDown = down

    ' Keys pressed wait for INKEY as well: take them all.
    DO
        k = INKEY
        IF k = CHR(27) THEN quit = 1
    LOOP WHILE LEN(k)
END SUB

' How far the ball moves each frame: a little more each level.
FUNCTION Speed() AS SINGLE
    DIM AS SINGLE s = 5 + level * 0.5
    IF s > 9 THEN s = 9
    RETURN s
END FUNCTION

' Sends the ball up from the bat, the more sideways the further from the
' bat's middle it is.
SUB Bounce()
    DIM AS SINGLE angle = (ball.x - batX - BATW / 2) / (BATW / 2)
    ball.vx = Speed() * SIN(angle)
    ball.vy = -Speed() * COS(angle)
END SUB

SUB Serve()
    phase = PLAYING
    ball.x += 15 * (RND - .5)
    Bounce
    SixtyFour.Sound(440, 30)
END SUB

' ---- The ball

' Takes away the brick at a place.
' Returns 1 if there was one, else 0.
FUNCTION HitPoint(x AS SINGLE, y AS SINGLE) AS LONG
    DIM AS LONG col = INT((x - WALLX) / CELLW), row = INT((y - WALLY) / CELLH)
    IF col < 0 OR col >= COLS OR row < 0 OR row >= ROWS THEN RETURN 0
    IF wall(col, row) = 0 THEN RETURN 0

    wall(col, row) = 0
    bricksLeft -= 1
    score += (ROWS - row) * 10
    IF score > best THEN best = score
    SixtyFour.Sound(900 - row * 80, 40)
    RETURN 1
END FUNCTION

' Takes away a brick that one of the ball's corners is in.
' Returns 1 if there was one, else 0.
FUNCTION HitBrick() AS LONG
    FOR sideX AS LONG = -1 TO 1 STEP 2
        FOR sideY AS LONG = -1 TO 1 STEP 2
            IF HitPoint(ball.x + sideX * R, ball.y + sideY * R) THEN RETURN 1
        NEXT
    NEXT
    RETURN 0
END FUNCTION

' Moves the ball half of a frame's way, first sideways, then up or down:
' that tells which way it bounces.
SUB MoveHalf()
    ball.x += ball.vx / 2
    IF ball.x < R THEN ball.x = R: ball.vx = ABS(ball.vx)
    IF ball.x > W - R THEN ball.x = W - R: ball.vx = -ABS(ball.vx)
    IF HitBrick() THEN ball.x -= ball.vx / 2: ball.vx = -ball.vx

    ball.y += ball.vy / 2
    IF ball.y < R THEN ball.y = R: ball.vy = ABS(ball.vy)
    IF HitBrick() THEN ball.y -= ball.vy / 2: ball.vy = -ball.vy

    ' The bat, if the ball comes down on it.
    IF ball.vy > 0 AND ball.y + R >= BATY AND ball.y < BATY + BATH _
       AND ball.x > batX - R AND ball.x < batX + BATW + R THEN
        ball.y = BATY - R
        Bounce
        SixtyFour.Sound(220, 30)
    END IF
END SUB

SUB MoveBall()
    MoveHalf
    MoveHalf

    IF bricksLeft = 0 THEN
        level += 1
        NewWall
        SixtyFour.Play(1, "T180 V70 O4 L16 C E G >C E G >C4")
    ELSEIF ball.y > H + R THEN
        LoseBall
    END IF
END SUB

SUB LoseBall()
    balls -= 1
    IF balls > 0 THEN
        phase = SERVING
        SixtyFour.Play(1, "T160 V70 O3 L8 E C")
    ELSE
        phase = OVER
        SixtyFour.Play(1, "T100 V70 O3 L8 G F E D C2")
    END IF
END SUB

' ---- Drawing

SUB DrawAll()
    PUT (0, 0), backdrop, PSET

    FOR row AS LONG = 0 TO ROWS - 1
        FOR col AS LONG = 0 TO COLS - 1
            IF wall(col, row) THEN
                DIM AS LONG x = WALLX + col * CELLW, y = WALLY + row * CELLH
                LINE (x + 2, y + 2)-(x + CELLW - 3, y + CELLH - 3), colours(row), BF
                LINE (x + 2, y + 2)-(x + CELLW - 3, y + 2), RGB(255, 255, 255)
            END IF
        NEXT
    NEXT

    LINE (batX, BATY)-(batX + BATW - 1, BATY + BATH - 1), RGB(220, 220, 235), BF
    LINE (batX, BATY + BATH - 2)-(batX + BATW - 1, BATY + BATH - 1), RGB(120, 120, 150), BF
    IF phase <> OVER THEN PUT (ball.x - R, ball.y - R), ballPicture, TRANS

    DRAW STRING (20, 20), "SCORE " & score
    DRAW STRING (180, 20), "BEST " & best
    DRAW STRING (340, 20), "LEVEL " & level
    DRAW STRING (W - 20 - 7 * 8, 20), "BALLS " & balls

    IF phase = SERVING THEN Middle(300, "CLICK OR PRESS SPACE TO SERVE")
    IF phase = OVER THEN
        Middle(280, "GAME OVER")
        Middle(300, "CLICK OR PRESS SPACE TO PLAY AGAIN, ESC TO STOP")
    END IF
END SUB

' Writes a line of text in the middle of the screen.
SUB Middle(y AS LONG, text AS STRING)
    DRAW STRING ((W - LEN(text) * 8) / 2, y), text
END SUB
