' PRIMES.BAS - the prime numbers up to 1000, by the sieve of Eratosthenes
'
' LOAD "PRIMES.BAS" and RUN.

CONST TOP = 1000

DIM composite(TOP) AS DOUBLE
DIM AS DOUBLE i, found

sieve composite()

' What the sieve left standing is prime.
FOR i = 2 TO TOP
    IF NOT composite(i) THEN
        PRINT i,
        found += 1
    END IF
NEXT
PRINT
PRINT found; " PRIMES UP TO"; TOP
END

' Crosses out every multiple of every prime, starting at its square: the
' smaller multiples were crossed out by the smaller primes already.
SUB sieve (crossed() AS DOUBLE)
    DIM AS DOUBLE p, m
    FOR p = 2 TO SQR(UBOUND(crossed))
        IF NOT crossed(p) THEN
            FOR m = p * p TO UBOUND(crossed) STEP p
                crossed(m) = -1
            NEXT
        END IF
    NEXT
END SUB
