# fbc bug: `Format` puts thousands separators in the wrong places

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

A `,` between the digit places of a `Format` mask divides the whole digits into groups of three. Two cases go wrong:

- A number with more whole digits than the mask has places loses its groups: `Format(1234567, "0,000")` is `1,2340,567` and `Format(99999.5, "0,000.0")` is `990,999.5` (the digits are changed too). `Format(1234, "0,000")`, with as many digits as places, is right: `1,234`.
- A number with fewer digits than `0` places gets no separator in the zeros before it: `Format(1, "0,000")` is `0001`, where it should be `0,001`.

## How to reproduce

```freebasic
#include "string.bi"

'' Without a locale, so that the separator is "," everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print Format( 1234567, "0," ); " "; Format( 1234567, "0,000" ); " "; _
      Format( 99999.5, "0,000.0" )
print Format( 1, "0,000" ); " "; Format( 5, "00,000" ); " "; _
      Format( 1234, "0,000" )
```

**Expected:** `1,234,567 1,234,567 99,999.5` and `0,001 00,005 1,234`.

**Actual:** `1,234,5670 1,2340,567 990,999.5` and `0001 00005 1,234`.

## Where

`src/rtlib/str_format.c`, `fb_hProcessMask`. Before a digit place, the digits there is no place for are written in groups:

```c
} else if( NumSkipFix < 0 ) {
    pszAdd = FixPart + IndexFix;
    if( pInfo->has_thousand_sep ) {
        int remaining = LenFix - IndexFix;
        if( IndexFix != LenFix && (remaining % 3)==0 ) {
            if( did_thousandsep ) {
                did_thousandsep = FALSE;
                LenAdd = 3;
            } ...
```

A whole group of 3 is taken even where fewer than 3 digits are over (`-NumSkipFix`), so the places that follow write the digits a second time or past their group. At a place, the separator goes only where `NumSkipFix==0`:

```c
int remaining = LenFix - IndexFix + NumSkipFix;
if( (remaining % 3)==0 ) {
    if( did_thousandsep ) {
        did_thousandsep = FALSE;
    } else {
        if( NumSkipFix==0 && IndexFix!=0 ) {
```

so none goes between zeros written for missing digits and the digits after them.

## Suggested fix

Take no more than are over: `LenAdd = min( 3, -NumSkipFix )` (and `min( remaining % 3, -NumSkipFix )` in the other branch). At a place, write the separator where `remaining % 3 == 0` once any digit or `0` has been written before it, whether it came from the number or from the mask.
