# fbc bug: `Format(0.009, "0.00")` gives `0.00`, not `0.01`

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

`Format` rounds a number to the places its mask has after the point: `Format(0.051, "0.00")` is `0.05`. A number below 1 whose first digit falls at or past the mask's last place is not rounded but dropped to 0, so `Format(0.009, "0.00")` is `0.00` where it should be `0.01`, and `Format(0.09, "0.0")` is `0.0` where it should be `0.1`.

## How to reproduce

```freebasic
#include "string.bi"

'' Without a locale, so that the point is "." everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print Format( 0.009, "0.00" ); " "; Format( 0.09, "0.0" ); " "; _
      Format( 0.0051, "0.00" ); " "; Format( 0.051, "0.00" )
```

**Expected:** `0.01 0.1 0.01 0.05`.

**Actual:** `0.00 0.0 0.00 0.05`.

## Where

`src/rtlib/str_format.c`, `fb_hProcessMask`, for a value between -1 and 1 without an exponent:

```c
/* value between (+|-)0.0..1.0 */
else if( ExpValue < 0 )
{
    /* too small? */
    if( -ExpValue >= pInfo->num_digits_frac )
    {
        ...
        value = 0.0;
        ExpValue = 0;
    }
}
```

`ExpValue` is `floor( log10( value ) ) + 1`: -2 for 0.009. With 2 places, `-ExpValue >= 2` holds and the value is zeroed before `hRound` can round it. The first digit is at the third place, one past the last, so it is the digit that decides the rounding.

## Suggested fix

Drop only values whose first digit is two or more places past the last, and let `hRound` round the rest:

```c
if( -ExpValue > pInfo->num_digits_frac )
```

Then `Format(0.009, "0.00")` is `0.01`, `Format(0.004, "0.00")` stays `0.00` and `Format(0.0009, "0.00")` stays `0.00`.
