# fbc bug: `DateValue("Dec 31, 99")` reads the year 99, not 1999

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Dates and times" and "Where fbc has a bug").*

## Summary

`DateValue` and `IsDate` read a year written with two digits as a year of the 1900s: `"12/31/99"` and `"31 Dec 99"` are 31 December 1999. A date written month first, `"Dec 31, 99"`, is the exception: with a space after the comma, as dates are usually written, the year is 99 AD. Without the space, `"Dec 31,99"`, it is 1999 again.

## How to reproduce

```freebasic
#include "datetime.bi"

'' Without a locale, so that the dates are read month first everywhere.
declare sub I18nSet alias "fb_I18nSet"( byval as long )
I18nSet 0

print Year( DateValue( "Dec 31,99" ) ); _
      Year( DateValue( "Dec 31, 99" ) ); _
      Year( DateValue( "12/31/99" ) ); _
      Year( DateValue( "31 Dec 99" ) ); _
      Year( DateValue( "Dec 31,  99" ) )
```

Compile with `fbc datevalueyear.bas` and run it.

**Expected:** ` 1999 1999 1999 1999 1999`.

**Actual:** ` 1999 99 1999 1999 99`.

## Where

`src/rtlib/time_parsedate.c`, `fb_hDateParse`, the branch for a date that starts with a month's name:

```c
if( *text==',' ) {
    size_t year_size;
    year = strtol( ++text, &endptr, 10 );
    year_size = endptr - text;
    if( year_size > 0 ) {
        if( year_size==2 )
            year += 1900;
```

`strtol` passes over the white space before the number, but `year_size` counts from where `strtol` started, so the space after the comma is counted as a digit: `" 99"` has a size of 3, and 1900 is not added. The other forms skip the white space before calling `strtol`:

```c
/* read year */
if( result ) {
    size_t year_size;
    /* skip white spaces */
    while ( isspace( *text ) )
        ++text;
    year = strtol( text, &endptr, 10 );
    year_size = endptr - text;
```

## Suggested fix

Skip the white space before reading the year in the month-first branch too:

```c
if( *text==',' ) {
    size_t year_size;
    ++text;
    /* skip white spaces */
    while ( isspace( *text ) )
        ++text;
    year = strtol( text, &endptr, 10 );
    year_size = endptr - text;
```

Then:

| Text | Before | After |
|---|---|---|
| `"Dec 31,99"` | 1999 | 1999 |
| `"Dec 31, 99"` | 99 | 1999 |
| `"Dec 31,  99"` | 99 | 1999 |
| `"Dec 31, 1999"` | 1999 | 1999 |
| `"12/31/99"`, `"31 Dec 99"` | 1999 | 1999 |

No date written with a four-digit year changes.
