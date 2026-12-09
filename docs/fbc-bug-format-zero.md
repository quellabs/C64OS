# fbc bug: `Format` of 0 differs from that of other numbers below 1

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

`#` in a `Format` mask writes a digit only where the number has one, so `Format(0.4, "#")` is `""`. 0 itself is written with a whole part `0`, as if `#` were `0`: `Format(0, "#")` is `0` and `Format(0, "#.##")` is `0.`. Worse, a mask with `+` writes a NUL character for the sign of 0: `Format(0, "+0")` is `CHR(0) + "0"`. A number that the mask's places round to 0 (`Format(0.001, "#.##")`) gets the same results.

## How to reproduce

```freebasic
#include "string.bi"

'' Without a locale, so that the point is "." everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print "["; Format( 0, "#" ); "] ["; Format( 0.4, "#" ); "]"
print "["; Format( 0, "#.##" ); "] ["; Format( 0.001, "#.##" ); "]"
print Len( Format( 0, "+0" ) ); Asc( Format( 0, "+0" ) )
```

**Expected:** `[] []`, `[.] [.]` and ` 2 43` (`+0`).

**Actual:** `[0] []`, `[0.] [0.]` and ` 2 0`.

## Where

`src/rtlib/str_format.c`, `fb_hGetNumberParts`:

```c
if( ullFix==0 && neg ) {
    pachFixPart[0] = 0;
    len_fix = 0;
    chSign = '-';
} else if( ullFix==0 && number > 0.0 ) {
    pachFixPart[0] = 0;
    len_fix = 0;
    chSign = '+';
} else {
    if( neg ) {
        chSign = '-';
    } else if( ullFix > 0 ) {
        chSign = '+';
    } else {
        chSign = '\0';
    }
    len_fix = sprintf( pachFixPart, "%" FB_LL_FMTMOD "u", ullFix );
}
```

A number between -1 and 1 gets an empty whole part, and the sign `-` or `+`, except 0, which falls into the last branch: its whole part is `"0"` and its sign `'\0'`. `fb_hProcessMask` writes that whole part for a `#` place and that sign for a `+`. `fb_hBuildDouble` (`Format` without a mask) does want `"0"` for 0.

## Suggested fix

Give `fb_hGetNumberParts` a flag, set by `fb_hProcessMask` and clear for `fb_hBuildDouble`, that makes 0 as a number above 0 is:

```c
} else if( ullFix==0 && (number > 0.0 || for_mask) ) {
    pachFixPart[0] = 0;
    len_fix = 0;
    chSign = '+';
}
```

Then `Format(0, "#")` is `""`, `Format(0, "#.##")` is `.`, `Format(0, "0.00")` stays `0.00` and `Format(0, "+0")` is `+0`. `Format(0)` stays `0`.
