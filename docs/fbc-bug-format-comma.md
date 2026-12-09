# fbc bug: a `,` at the end of a `Format` mask does not divide by 1000

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Formatted text" and "Where fbc has a bug").*

## Summary

FreeBASIC's manual (KeyPgFormat) says of `,` in a number's mask: a comma just before the decimal point, or at the end of the mask, divides the number by 1000 for each comma. Before the point this works: `Format(1234567, "#,##0,.")` is `1,235.`. At the end of a mask without a point one comma is ignored, and is taken as a thousands separator: `Format(1234567, "#,##0,")` is `1,234,567`, where it should be `1,235`. Two commas at the end divide by a million, as they should.

## How to reproduce

```freebasic
#include "string.bi"

'' Without a locale, so that the separator is "," everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print Format( 1234567, "#,##0," ); " "; Format( 1234567, "#,##0,." ); " "; _
      Format( 1234567, "0,,." ); " "; Format( 1234567, "0,," )
```

**Expected:** `1,235 1,235. 1. 1`.

**Actual:** `1,234,567 1,235. 1. 1`.

## Where

`src/rtlib/str_format.c`, `fb_hProcessMask`, at the end of the first pass:

```c
if( !do_output ) {
    if( !pInfo->has_decimal_point ) {
        if( pInfo->num_digits_omit!=0 ) {
            pInfo->num_digits_omit += 3;
        }
    }
```

`num_digits_omit` has 3 added for the comma at the end only when an earlier pair of commas made it non-zero; whether the mask ends in a comma is not looked at. The `.` case does look, with `last_was_comma`.

## Suggested fix

Add 3 when the mask's last number character was a comma, as the `.` case does:

```c
if( !pInfo->has_decimal_point ) {
    if( last_was_comma ) {
        pInfo->num_digits_omit += 3;
    }
}
```

`last_was_comma` would need to be cleared by the characters that end a run of commas (digit places, text) and kept to the mask's end. Then `"#,##0,"` divides by 1000 and `"0,,"` stays a division by a million.
