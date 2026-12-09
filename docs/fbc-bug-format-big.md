# fbc bug: `Format` writes wrong digits for big numbers, and hangs on infinity

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

- A number of 10^19 or more with a mask without an exponent is written with wrong digits: `Format(7e300, "0")` starts `70000000000002109440`, and `Format(123.456e20, "#,##0")` is `12,345,600,000,000,005,120,000`. `Str` of these numbers shows `7e+300` and `1.23456e+022`; the digits after the 16th mean nothing, and should be zeros.
- `Format` never returns for an infinite number with a mask that has an exponent (`"0.00E+00"`) or is a date's (`"yyyy"`), and for date masks with numbers as big as 1e20.
- `Format` of a number that is not a number (NaN) without a mask gives text such as `9223372036854775808.#IND`.

## How to reproduce

```freebasic
#include "string.bi"

'' Without a locale, so that the separator is "," everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print Left( Format( 7e300, "0" ), 20 )
print Format( 123.456e20, "#,##0" )

dim as double z = 0
print Format( 1 / z, "0.00E+00" )   '' never returns
```

**Expected:** `70000000000000000000`, `12,345,600,000,000,000,000,000`, then infinity written as `Str` writes it.

**Actual:** `70000000000002109440`, `12,345,600,000,000,005,120,000`, then the program hangs.

## Where

`src/rtlib/str_format.c`, `fb_hProcessMask`:

```c
/* too big to fit on a long long? */
if( ExpValue > FB_MAXFIXLEN )
{
    ExpValue -= FB_MAXFIXLEN;
    value *= pow( 10.0, -ExpValue );
}
```

The number is scaled down by a power of ten to fit an `unsigned long long`, and the zeros taken off are appended after it. `pow( 10.0, -n )` is not exact (mingw's pow multiplies `1/10` by itself, so the error grows with n), and the scaled number has more digits than a double holds, so its last digits come out wrong.

For infinity with an exponent, the loop

```c
while (value >= 18446744073709551616.0) {
    value /= 10.0;
    ExpValue += 1;
}
```

never ends, as infinity divided by 10 is infinity. The date code's loops over days, months and years never end for infinity and for huge serial numbers either.

## Suggested fix

- For numbers of 10^19 and more, write the first 16 (or 17) significant digits, from `sprintf( "%.*e" )`, and zeros after them, instead of scaling by `pow`.
- Test `isfinite( value )` at the start of `fb_hStrFormat` and, when it fails, return `Str`'s text for the value (`1.#INF`, `-1.#INF`, `-1.#IND`) whatever the mask.
- In the date code, give `Format` with a serial number outside the range `DateSerial` can make the same treatment (or return `""` and set an error).
