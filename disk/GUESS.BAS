' GUESS.BAS - guess the number the computer is thinking of
'
' LOAD "GUESS.BAS" and RUN. Type 0 to give up.

CONST TOP = 100

DIM AS DOUBLE secret, guess, tries

RANDOMIZE TIMER
secret = INT(RND * TOP) + 1
PRINT "I'M THINKING OF A NUMBER FROM 1 TO"; TOP; "."
PRINT "TYPE 0 TO GIVE UP."

DO
    INPUT "YOUR GUESS"; guess
    IF guess = 0 THEN
        PRINT "IT WAS"; secret; "."
        END
    END IF

    tries += 1
    IF guess < secret THEN
        PRINT "HIGHER"
    ELSEIF guess > secret THEN
        PRINT "LOWER"
    END IF
LOOP UNTIL guess = secret

celebrate tries
END

SUB celebrate (n AS DOUBLE)
    IF n = 1 THEN
        PRINT "GOT IT IN ONE!"
    ELSE
        PRINT "GOT IT IN"; n; " TRIES!"
    END IF
END SUB
