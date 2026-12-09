# fbc bug: `Format` without a mask loses some numbers

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

`Format(x)` without a mask writes a number with up to 11 decimals. It writes nothing, or a wrong number, for three kinds of numbers:

- 2^64 and more: `Format(1e20)` is `""`, `Format(-1e20)` is `-`.
- A fraction that rounds up to 1 at 11 decimals: `Format(2.9999999999999)` is `2`, `Format(0.99999999999999)` is `""`.
- A number that rounds to 0 at 11 decimals: `Format(1e-12)` is `""`, `Format(-1e-12)` is `-`.

## How to reproduce

```freebasic
#include "string.bi"

print "["; Format( 1e20 ); "] ["; Format( -1e20 ); "]"
print "["; Format( 2.9999999999999 ); "] ["; Format( 0.99999999999999 ); "]"
print "["; Format( 1e-12 ); "] ["; Format( -1e-12 ); "]"
```

**Expected:** `[100000000000000000000] [-100000000000000000000]`, `[3] [1]` and `[0] [0]`.

**Actual:** `[] [-]`, `[2] []` and `[] [-]`.

## Where

`src/rtlib/str_format.c`, `fb_hGetNumberParts`, which `fb_hBuildDouble` calls with a precision of 11:

```c
double dblFrac = modf( number, &dblFix );
int neg = (number < 0.0);
unsigned long long ullFix = (unsigned long long) (neg ? -dblFix : dblFix);
...
len_frac = sprintf( pachFracPart, "%.*f", precision, dblFrac );
```

- The conversion of a whole part of 2^64 or more to `unsigned long long` is undefined in C; the result here is 0, which the function takes for a number below 1, with an empty whole part.
- `sprintf` rounds the fraction 0.9999999999999 to `"1.00000000000"`. The code then skips the first character and the point and keeps the decimals, all zeros; the carry into the whole part is lost.
- A fraction that rounds to `"0.00000000000"` leaves no decimals, and a whole part of 0 below 1 is written empty, so nothing (or the sign) is left.

## Suggested fix

In `fb_hBuildDouble`:

- Write numbers of 2^64 and more with `"%.0f"` (or with 16 significant digits and zeros, as `Str` does).
- When the fraction's text starts with `1`, add 1 to the whole part (subtract for a negative number) and keep no decimals.
- When the result has neither whole digits nor decimals, write `0`, without a sign.
