# SIXTYFOUR OS BASIC

SIXTYFOUR OS BASIC is the language of the `READY.` prompt. It is not the C64's
BASIC V2: it is **FreeBASIC** (whose roots are in QuickBASIC), its own
`-lang fb` dialect, so that FreeBASIC code runs here unchanged, with a few
additions of its own. What it takes from the C64 is the feel: switch on, get `READY.`, type
something, see it happen at once.

This document describes the language as it is built. The last sections
list the design rules, where it differs from FreeBASIC, and what is left
for later.

## The prompt and programs

There are two ways to use BASIC:

- **At `READY.`**: a line runs at once. It may hold several statements
  separated by colons, one-line loops and `IF`s too:

  ```basic
  PRINT "HELLO"
  FOR i AS INTEGER = 1 TO 10: PRINT i; i * i: NEXT
  VAR x = 7: IF x > 5 THEN PRINT "BIG" ELSE PRINT "SMALL"
  ```

  Variables are declared as in a program (see "Declaring variables") and
  keep their values between lines; `NEW` forgets them. A block that goes
  on to the next line (a multi-line `IF`, `SUB`, `DO`, ...) is
  `?BLOCK NOT ALLOWED AT READY ERROR`: programs live in files.

- **In a file**: a program is a plain text file ending in `.BAS`, written
  in an editor (`EDIT.PRG`, or one on the PC). `LOAD "GUESS.BAS"` reads
  the file into memory as it is, unchecked. `RUN` first checks and
  translates the whole program, then runs it, so a typing error anywhere
  is reported before the first line runs, with the file and line:

  ```text
  READY.
  LOAD "GUESS.BAS"
  READY.
  RUN
  ?SYNTAX ERROR IN GUESS.BAS LINE 12
  ```

  `RUN` starts from the beginning every time. When the program ends,
  `READY.` comes back: the program's variables are gone, the prompt's as
  they were. `LOAD` replaces the program in memory; `NEW` removes it and
  the prompt's variables.

`LOAD` takes the whole file name, extension included: `LOAD "GUESS.BAS"`
loads a BASIC program, `LOAD "HELLO.PRG"` a native program (see
[programs.md](programs.md)). A device may follow, as on the C64:
`LOAD "GUESS.BAS",9` loads from device 9 and leaves the device selected
as it was; the program's `#include`s are read from device 9 too, and a
native program is started from there. At READY. the wedge's `/GUESS.BAS`
loads too, and `^GUESS.BAS` loads and runs (see [The wedge](#the-wedge)). Nothing is guessed: a name ending in `.PRG` is
a native program, any other a BASIC one. `RUN` runs either kind; a native
program that crashes says how, as the kernel did:
`?ILLEGAL ADDRESS ERROR AT 04001020`. If `LOAD` fails, no program is left
in memory.

`LOAD`, `RUN`, `CLR` and `NEW` end the line they are on (what follows them
does not run), and only work at `READY.`: a program is started with `LOAD`
and `RUN` there, never by another program. In a program, `LOAD` and `CLR`
are ordinary names (see "The SixtyFour namespace"), `NEW` is `?EXPECTED
IDENTIFIER ERROR` and `RUN` `?ARGUMENT COUNT MISMATCH ERROR`. A program ends with its files closed, the
screen back in text mode and the palette as it was.

STOP, which is CTRL+ESC (the C64's RUN/STOP; PCs have no such key),
stops a running program: `?BREAK IN GUESS.BAS LINE 14`. A native `.PRG`
is stopped too, without a message: it just stops, and `READY.` comes back.

## An example

```basic
' GUESS.BAS - guess a number
CONST TOP = 100

DIM AS DOUBLE secret, guess, tries

RANDOMIZE TIMER
secret = INT(RND * TOP) + 1
PRINT "I'M THINKING OF A NUMBER FROM 1 TO"; TOP

DO
    INPUT "YOUR GUESS"; guess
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
    SixtyFour.Border(RGB(255, 0, 0))
    PRINT "GOT IT IN"; n; " TRIES!"
END SUB
```

## Writing programs

### Lines, case and comments

- One statement per line, or several separated by `:`. A line ending in
  ` _` continues on the next. An error in an operation spread over such
  lines is reported, as in FreeBASIC, on the line of what follows its
  last operand (`x = 1 + _` then `"a"`: the second line).
- **Case does not matter**: `PRINT`, `print` and `Print` are one
  keyword, `Score` and `SCORE` one variable.
- Comments: `'` or `REM` to the end of the line; `/'` ... `'/` around a
  block of lines.
- `#INCLUDE "UTILS.BAS"` reads another file in at that point, so programs
  can share code (see [The preprocessor](#the-preprocessor)). An error in
  an included file names it: `?SYNTAX ERROR IN UTILS.BAS LINE 3`.

### Names

A name starts with a letter or `_` and goes on with letters, digits and
`_` (`_` alone is a line continuation), up to
40 characters, all of which count. Names carry no type marks (no `$` or
`%`): the type comes from the declaration. Keywords cannot be names,
except of a record's fields (see "Records") and of its member procedures,
which may be named as any keyword but FreeBASIC's keywords proper and
operators (`DECLARE FUNCTION get`, `SUB T.open`, then `v.get()`);
`DIM print AS INTEGER` is `?DUPLICATED DEFINITION ERROR`, as in FreeBASIC.

Some built-ins are, as in FreeBASIC, procedures of its run-time library
rather than keywords: `BEEP`, `BIN`, `CHDIR`, `CLS`, `CSRLIN`, `CURDIR`, `DIR`,
`DATE`, `EOF`, `FLIP`, `FRE`, `FREEFILE`, `GETMOUSE`, `HEX`, `IMAGEDESTROY`, `IMAGEINFO`, `INKEY`,
`INP`, `KILL`, `LEFT`, `LOC`, `LOCATE`, `LOF`,
`MKDIR`, `MULTIKEY`, `OCT`, `OUT`, `PCOPY`, `PMAP`, `POS`, `RANDOMIZE`, `RIGHT`, `RMDIR`, `RND`, `RUN`,
`SCREENCOPY`, `SCREENINFO`, `SCREENLIST`, `SCREENLOCK`, `SCREENPTR`, `SCREENRES`,
`SCREENSET`, `SCREENSYNC`, `SCREENUNLOCK`, `SETMOUSE`, `COMMAND`,
`SLEEP`, `SPACE`, `TIME`, `TIMER`, `VAL`,
`VALINT`, `VALLNG`, `VALUINT`, `VALULNG` and `WAIT`. Their
names are free for fields, member procedures, `TYPE`s and labels; inside
a `TYPE`'s member procedures such a member hides the built-in
(`left` is the field). A variable, `CONST` or parameter of such a name
is `?DUPLICATED DEFINITION ERROR`, except in a `TYPE`'s member procedure,
where FreeBASIC looks names up in the `TYPE` first: there a parameter
or variable may be named `left` or `command`, and hides the built-in in
that procedure. `BIN`, `DIR`, `GETMOUSE`, `HEX`, `IMAGEINFO`, `LEFT`, `OCT`,
`POS`, `RIGHT`, `SCREENINFO`, `SLEEP` and the `VAL` functions are
overloaded: a `SUB` or
`FUNCTION` of the program of that name is one more overload, which a call
takes when its arguments fit it (`hex("q")` calls `FUNCTION hex (BYVAL s AS
STRING)`, `hex(255)` the built-in), as are those that overload it in turn
(see "SUBs and FUNCTIONs"); one of another of these names is
`?DUPLICATED DEFINITION ERROR`. Like any `SUB`, those that are statements
may hold their values in parentheses: `CLS()`, `LOCATE(1, 2)`.

Any name or keyword may be written with a type suffix after it, `%`,
`&`, `!`, `#` or `$`, which FreeBASIC reads and then passes over:
`LEFT$` is `LEFT`, `CHR$` is `CHR`, `a%` and `a!` are the variable `a`,
whatever its type, and `IF% a THEN%` is `IF a THEN`. Only `##` is no
suffix. So `PRINT#1, x` is `PRINT 1, x`, to the screen: a file number
needs a space before its `#` (`PRINT #1, x`), as in fbc. Next to a name,
`&` is a suffix too: `a&b` is `a&` and then `b` (`?EXPECTED END-OF-LINE
ERROR`); `a & b` joins.

A suffix gives no type: `DIM a%` or `DIM a$` without `AS` is `?DEFAULT
TYPES OR SUFFIXES ARE ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB
ERROR`, and so is a parameter without `AS`, with a suffix or not (`SUB
p(a%)`, `SUB p(a)`). With `AS` the suffix may be any: `DIM a% AS STRING`
is a `STRING`. A `SUB` named with a suffix is `?INVALID CHARACTER ERROR`
(`SUB T.m%` too) and a field `?SYNTAX ERROR`, as in fbc. Next to each
other, string literals are one: `"a" "b"` is `"ab"`.

### Types

The types are FreeBASIC's (as 64-bit FreeBASIC has them):

| Type | Holds | Starts as |
|---|---|---|
| `INTEGER`, `LONGINT` | a whole number of 64 bits, -9223372036854775808 to 9223372036854775807 | `0` |
| `LONG`, `SHORT`, `BYTE` | a whole number of 32, 16 or 8 bits | `0` |
| `UINTEGER`, `ULONGINT`, `ULONG`, `USHORT`, `UBYTE` | the same sizes without a sign: 0 up to 18446744073709551615, 4294967295, 65535, 255 | `0` |
| `DOUBLE` | a 64-bit floating-point number, 16 digits shown | `0` |
| `SINGLE` | a 32-bit floating-point number, 7 digits shown | `0` |
| `BOOLEAN` | true or false, 8 bits | `false` |
| `STRING` | text of any length (as memory allows) | `""` |
| `STRING * n` | text of n characters, padded with 0 characters (see below) | n 0 characters |
| `ZSTRING * n` | text of up to n - 1 characters, ended by a 0 character | `""` |

As in FreeBASIC, `UNSIGNED BYTE`, `UNSIGNED SHORT`, `UNSIGNED INTEGER`,
`UNSIGNED LONG` and `UNSIGNED LONGINT` are other names of `UBYTE` ...
`ULONGINT` (`UNSIGNED` before any other type is `?SYNTAX ERROR`), and
`INTEGER<bits>` and `UINTEGER<bits>` the whole number of that many bits:
`INTEGER<32>` is a `LONG`, `UINTEGER<8>` a `UBYTE`. The bits are a
constant (a `CONST` too; `?EXPECTED CONSTANT ERROR` otherwise) of 8, 16,
32 or 64 (`?INVALID SIZE ERROR` otherwise), rounded to a whole number
first. With a `CONST` `B = 16` above it, `INTEGER<B>` is a `SHORT` in
overloaded procedures' parameters too: `SUB f(a AS INTEGER<B>)` and
`SUB f(a AS SHORT)` are the same (`?DUPLICATED DEFINITION ERROR`).

`TYPEOF(x)` is the type of `x`, wherever a type is written: `DIM y AS
TYPEOF(x)`, `CAST(TYPEOF(x), 1)`, `SIZEOF(TYPEOF(x))`, a parameter's or
result's type, a field's. As in FreeBASIC:

- `x` may be a type (`TYPEOF(INTEGER)`, `TYPEOF(T)` of a `TYPE` or
  `ENUM`); a variable, array (its elements), field or `CONST`, of its
  declared type (a `STRING * 4` stays one); or any other expression, of
  its value's type: `TYPEOF(1.5)` is a `DOUBLE`, `TYPEOF(b + b)` of a
  `BYTE` `b` an `INTEGER`, `TYPEOF("ab")` a `ZSTRING * 3`.
- Of a pointer (`TYPEOF(p)`, `TYPEOF(@n)`) it is a pointer to the same
  type, `CONST` kept; `TYPEOF(x) PTR` points to `x`'s type: with `p` an
  `INTEGER PTR`, an `INTEGER PTR PTR`.
- `TYPEOF(s) * n` of a string type is that string with length n; of any
  other `?SYNTAX ERROR`. `CONST TYPEOF(...)` is `?EXPECTED IDENTIFIER
  ERROR`, `TYPEOF(CONST INTEGER)` a `CONST INTEGER`.
- Names in `x` are looked up where `TYPEOF` stands, so must be declared
  above it (`DIM x AS TYPEOF(x)` is `?VARIABLE NOT DECLARED ERROR`).
  `TYPEOF` as a value is `?EXPECTED END-OF-LINE ERROR` (`PRINT
  TYPEOF(1)`); a program may not declare the name `TYPEOF`.

In a procedure's parameters, `TYPEOF` is resolved where the procedure
stands, as in FreeBASIC, outside it: a parameter's type sees no
parameter of its own procedure (`SUB f(a AS INTEGER, b AS TYPEOF(a))`
is `?VARIABLE NOT DECLARED ERROR`, or the type of a `SHARED` `a` above),
and in a member procedure only the `STATIC` fields (`?ONLY STATIC
MEMBERS CAN BE ACCESSED ... ERROR`). Overloads, a definition and its
`DECLARE`, and member procedures are compared by the types their
parameters resolve to: `TYPEOF(n + 1)` with `n` an `INTEGER` is the
same as `INTEGER` (`?DUPLICATED DEFINITION ERROR` for two overloads
that take it), and defines a `DECLARE` that says `INTEGER`.

Numbers behave as in FreeBASIC:

- A value put into a whole-number variable is rounded (halves to even:
  2.5 becomes 2) and keeps the bits the type holds, without an error:
  `300` in a `BYTE` is `44`, `-1` in a `UBYTE` `255`,
  `9223372036854775807 + 1` is `-9223372036854775808`. A floating-point
  number too big for the type becomes what the processor makes of it
  (`-9223372036854775808` for an `INTEGER`).
- An operator works on at least `INTEGER` or `UINTEGER` (two `BYTE`s add
  to an `INTEGER`: `100 + 100` is `200`), on a `DOUBLE` or `SINGLE` or
  an unsigned type when either side is one (`u > -1` is false for a
  `UINTEGER u`). `/` and `^` always work on floating-point numbers; `\`,
  `MOD`, `AND` and the other bitwise operators on whole numbers. Minus in
  front of an unsigned number gives a signed one.
- Floating-point maths is never an error: `1 / 0` is an infinity, printed
  `1.#INF` (`-1.#INF` below zero); a result with no value, such as `0 / 0`
  or `SQR(-1)`, prints `-1.#IND` or `1.#QNAN`, as FreeBASIC on Windows
  does. `\` or `MOD` by 0 is `?DIVISION BY ZERO ERROR`, found before the
  program runs for a constant 0.
- `PRINT` puts a space before a number that is not negative, where its
  sign would go; an unsigned number has no sign, so no space.

A `BOOLEAN` is FreeBASIC's:

- `TRUE` and `FALSE` are its constants: names, not keywords. A program
  may declare its own with `CONST` (`CONST TRUE = -1`), but not use them
  otherwise.
- `PRINT`, `STR`, `&` and `WRITE` show it as `true` or `false` (no space
  in front). As a number it is -1 or 0: a number put into it is `true`
  unless 0, and it put into a number is -1 or 0.
- `NOT`, `AND`, `OR`, `XOR`, `EQV`, `IMP`, `ANDALSO`, `ORELSE`, `=` and
  `<>` of two `BOOLEAN`s give a `BOOLEAN`; with a number on one side they
  work on the numbers (`TRUE AND 1` is 1). Other operators, a `FOR`
  loop's variable and the functions on numbers (`ABS`, `SQR`, ...) take
  no `BOOLEAN`: `?TYPE MISMATCH ERROR` or `?INVALID DATA TYPES ERROR`, as
  in fbc. A comparison is still an `INTEGER`, -1 or 0 (`(1 = 1) = TRUE`
  is `true`).
- `CBOOL(x)` converts to it; a string is `true` when it is `"true"` (any
  case) or a number other than 0 (`CBOOL("2")`), as `READ`, `INPUT` and
  `INPUT #` read one.

Fixed-length strings are FreeBASIC's:

- `DIM s AS STRING * 5` holds 5 characters: a longer string put into it
  keeps its first 5, a shorter one is padded with 0 characters
  (`CHR(0)`). `ZSTRING * 5` holds 4 and the ending 0 character; a string
  put into it keeps only what precedes its first 0 character. The length
  is a constant expression, 1 or more, rounded (`STRING * 2.7` holds 3);
  one not constant is `?EXPECTED CONSTANT ERROR`, 0 or less `?SYNTAX
  ERROR`. In `DIM s AS STRING * 5 = "hello"` the `=` gives the starting
  value; a comparison in the length goes in parentheses.
- Read, a `STRING * n` stops at its first 0 character, as `&`, `+`,
  comparisons, `SELECT CASE`, `PRINT USING` and putting it into another
  string read it: after `s = "ab"`, `s = "ab"` is true and `s & "!"` is
  `"ab!"`. The string functions (`LEFT`, `RIGHT`, `MID`, `INSTR`, `UCASE`,
  `LCASE`, `LTRIM`, `RTRIM`, `TRIM`, `ASC`, `STR`, `VAL` and the like),
  `PRINT` and `WRITE` take all n characters, as fbc hands them to its
  run-time functions: `LEN(s)` is n, `MID(s, 2)` has the 0 characters
  too, `PRINT s` prints them. `RTRIM` and `TRIM` drop trailing 0
  characters with the spaces, of any string, as in fbc. A `ZSTRING * n`
  always stops at its 0 character: `LEN(z)` is its text's length.
- They may be variables, arrays, a `TYPE`'s fields and `STATIC` fields;
  `TYPE Name AS STRING * 8` names one. A `TYPE` with them still takes
  `(...)` starting values, as its records hold their text. A `REDIM` of
  an array of them keeps its length, whatever it says, but not another
  kind of string (`?DUPLICATED DEFINITION ERROR`). Neither `CONST`
  (`?INVALID DATA TYPES ERROR`) nor `CAST` (`CAST(STRING * 3, x)`) takes
  one; `CAST(ZSTRING * n, x)` takes a string in quotes, a string `CONST`
  or a `ZSTRING * n` as it is, anything else is `?TYPE MISMATCH ERROR`.
- A `STRING * n` passed to a `BYREF STRING` parameter is copied into a
  `STRING` of the procedure's, and what is left there is put back when
  the call ends; a `ZSTRING * n`'s is lost, as in fbc. `SWAP` with one
  fits each value to where it goes. A parameter cannot be one
  (`?FIXED-LENGTH STRING COMBINED WITH BYREF (NOT SUPPORTED) ERROR`, or
  `?ILLEGAL SPECIFICATION ERROR` for `BYVAL` or through a `TYPE` alias),
  but an array parameter may be of `ZSTRING * n`, given such an array of
  the same n (else `?TYPE MISMATCH ERROR`); a `FUNCTION` cannot return
  one (`?FIXED-LEN STRINGS CANNOT BE RETURNED FROM FUNCTIONS ERROR`).
  `ZSTRING` without a length is only what a pointer points to (`ZSTRING
  PTR`, see Pointers); any other use is `?EXPECTED POINTER ERROR`. `*`
  after any other type is `?SYNTAX ERROR`.

Records of your own, made of these, are declared with `TYPE` (see
"Records" below).

A number written without a fraction or exponent is an `INTEGER`; one of 10
digits past 2147483647 (up to 4294967295) a `UINTEGER`, as one past
9223372036854775807; one with a fraction or exponent a `DOUBLE`, as in
fbc. A suffix gives the type: `5U` (`UINTEGER`), `5L` (`LONG`), `5UL`,
`5LL` (`LONGINT`), `5ULL`, `5%` (`INTEGER`), `5&` (`LONG`), `2.5!` or
`2.5F` (`SINGLE`), `3#` or `3D` (`DOUBLE`). `&H`, `&O` and `&B` numbers
are `INTEGER`s of the bits written: `&HFFFFFFFFFFFFFFFF` is `-1`. `VAR`
and a `CONST` without a type take the value's type.

Numbers are written `42`, `-3.5`, `1.5E3`; hex numbers `&H10000`, octal
`&O17` and binary `&B1010`, as in FreeBASIC. Hex may also be written
`$10000` or `0x10000`, as at today's `READY.`. Strings are written
`"HELLO"`; a quote inside one is written twice (`"SAY ""HI"""`), as in
FreeBASIC. `$"HELLO"`, a string without escapes, is the same string
(`__FB_QUOTE__` writes them so). A string the line ends in, without its
closing quote, ends there, as in FreeBASIC (which warns).

With `!` before it, a string is *escaped*, as in FreeBASIC: a backslash
starts an escape sequence, which stands for one character.

| Escape | Character |
|---|---|
| `\a`, `\b`, `\f`, `\r`, `\t`, `\v` | bell (7), backspace (8), form feed (12), carriage return (13), tab (9), vertical tab (11) |
| `\n`, `\l` | line feed (10) |
| `\\`, `\"`, `\'` | the backslash, the quote (which does not end the string), the apostrophe |
| `\65` | up to 3 decimal digits: `CHR(65)`; above 255 it is 255 |
| `\&h41`, `\x41` | up to 2 hexadecimal digits |
| `\&o101`, `\&b1000001` | up to 3 octal or 8 binary digits |
| `\u0041`, `\U00000041` | 4 or 8 hexadecimal digits, a Unicode character: up to `\u00FF` that byte, any above `?`, as a `STRING` holds no others |
| `\` and any other character | that character: `\q` is `q`, `\&q` too |

`PRINT !"NAME\tAGE"` writes a tab. Each string of joined ones keeps its
own kind: `!"a" "\n"` is `a`, a backslash and `n`. Escapes are read
wherever a string is written: in `DATA`, `#define`, `#if` (`#if !"\n" =
"\n"` is false), and `#include !"name"`, whose name, as in FreeBASIC, is
taken as written. A string in quotes is a `ZSTRING`, so a 0 character in
one (`!"a\0b"`) ends it: its value is `"a"`, while `SIZEOF` and
`TYPEOF` count it whole (`ZSTRING * 4`).

### Declaring variables

**Every variable is declared before use**, with its type, in a program and
at `READY.` alike. A mistyped name is then an error (in a program, one that
`RUN` reports before the program starts:
`?VARIABLE NOT DECLARED ERROR IN GUESS.BAS LINE 9`), instead of silently
being a new variable.

```basic
DIM score AS DOUBLE
DIM AS STRING first_name, last_name     ' several of one type
DIM lives AS DOUBLE = 3                 ' with a starting value
VAR title = "MAZE"                      ' the type from the value: STRING
CONST SIZE = 320                        ' cannot change
CONST AS LONG LOW = 1, HIGH = 9         ' several CONSTs of one type
FOR i AS INTEGER = 1 TO 10              ' a loop variable declared by FOR,
NEXT                                    ' for this loop only
```

A `CONST` has its value from where it stands on, also where a `GOTO`
jumps past it, as FreeBASIC knows it before the program runs. Its type
is written after its name (`CONST k AS BYTE = 5`), or once after
`CONST` for all its names (`CONST AS LONG a = 1, b = 2`, as FreeBASIC's
`fblimits.bi` writes them); a name then has no `AS` of its own
(`?EXPECTED '=' ERROR`), and `STRING * n` is no type for it (`?INVALID
DATA TYPES ERROR`).

A variable, array, parameter, field or `FUNCTION` result may be declared
`AS CONST type`, as in FreeBASIC: it is read as any other, but nothing may
change it. `DIM limit AS CONST INTEGER = 10` needs its starting value
(`?EXPECTED INITIALIZER ERROR` without; so does `REDIM ... AS CONST
type`), and `limit = 11`, `limit += 1`, `SWAP`, `INPUT`, `LINE INPUT`,
`MID`, `LSET`, `ERASE` and a `FOR i AS CONST INTEGER` loop are `?CANNOT
MODIFY A CONSTANT ERROR`, as is a field of a `CONST` record (`r.x = 1`),
also in `WITH r`; `READ limit` and passing it `BYREF` to a parameter that
is not `CONST` are `?INVALID ASSIGNMENT/CONVERSION ERROR`, and counting
with it in a `FOR` loop `?EXPECTED SCALAR COUNTER ERROR`. `SUB p(BYREF n
AS CONST INTEGER)` takes any `INTEGER`, a `CONST` one too, and promises
not to change it. A field `AS CONST type` needs no starting value, and a
whole record with one may still be assigned. `VAR b = limit` makes `b`
`CONST` too, and so does a `FUNCTION f() AS CONST INTEGER` or
`CAST(CONST INTEGER, x)`; the result of an operation never is (fbc keeps
its left operand's, a bug not copied: see "Where fbc has a bug"). A type
alias may be `CONST`: `TYPE Fixed AS CONST INTEGER`. A definition's
parameters and result must be `CONST` where its `DECLARE`'s are, and
only there (`?TYPE MISMATCH ERROR`, `?RETURN TYPE HERE DOES NOT MATCH
DECLARE PROTOTYPE ERROR`). Overloads may differ in a `BYREF` parameter's
`CONST`: a `CONST` argument takes the `CONST` one, any other the other.

A **reference** is a second name for a variable, as in FreeBASIC:
`DIM BYREF r AS INTEGER = a(2)` makes `r` stand for `a(2)`, so that
`r = 7` changes `a(2)` and `PRINT r` shows it. It refers to a variable,
an array's element or a field, written as it is or in parentheses, and
to the one it named when its `DIM` ran (a `DIM BYREF` in a loop refers
to the next one each time round). `DIM BYREF AS INTEGER r = i, q = j`
makes several, `DIM a AS INTEGER, BYREF r AS INTEGER = a` one of a
list, `VAR BYREF r = x` one of `x`'s type, `STATIC BYREF` one that keeps
referring to what it referred to first, and `DIM SHARED BYREF` one that
procedures see. Its type is that of what it refers to: a number may also
be a whole number or `BOOLEAN` of the same size of either sign, as for a
`BYREF` parameter (`DIM BYREF r AS INTEGER = u`, `u` a `UINTEGER`, reads
`u`'s value as an `INTEGER`); a record one of a `TYPE` that extends the
reference's, which sees only the base's fields, though a `VIRTUAL`
member procedure called on it is the record's own. A `ZSTRING`
reference, without a length, refers to a `ZSTRING * n`. Anything else,
a value that is no variable (`5`, `f()`, a `CONST`) or a `CONST`
variable for a reference that is not `CONST` is `?INVALID DATA TYPES
ERROR`; `DIM BYREF r AS INTEGER` with nothing to refer to is
`?REFERENCE NOT INITIALIZED ERROR`; `r + 1` after the `=` is `?EXPECTED
END-OF-LINE ERROR`, as only a variable is read there; a reference
cannot be an array (`?ARRAY OF REFERENCES - NOT SUPPORTED YET ERROR`,
also for `REDIM BYREF`) nor a `STRING * n` or `ZSTRING * n`
(`?FIXED-LENGTH STRING COMBINED WITH BYREF (NOT SUPPORTED) ERROR`),
cannot be a `FOR` loop's counter (`?EXPECTED SCALAR COUNTER ERROR`, as
a `BYREF` parameter cannot), and a `TYPE` cannot have one as a field
(`?SYNTAX ERROR`). A `SHARED` or `STATIC` reference refers to something
whose place is known before the program runs: a `SHARED` or `STATIC`
variable, or an element of such an array of fixed bounds at constant
indexes (`?EXPECTED CONSTANT ERROR` for anything else; a `SHARED` one
to a `STATIC` variable of the main program `?LOCAL SYMBOLS CAN'T BE
REFERENCED ERROR`). A reference makes and destroys nothing: what it
refers to is destroyed with its own variable. It cannot be made to
refer to something else: `@r` is the address of what it refers to, not a
place to write one.

A reference, or a `BYREF` parameter, to a record's field goes on
referring to it when the record is assigned (`v = w`, `v = f()`,
`v = TYPE(7)`) or swapped (`SWAP v, w`). The record is copied into the
one already there, as FreeBASIC copies its bytes over the old ones, so
`r` then sees the field's new value. One to an element of a dynamic
array that `REDIM`, `REDIM PRESERVE` or `ERASE` then frees or moves is
undefined in FreeBASIC: it points to memory given back. Here it keeps
the value it had, in a place of its own, shared by every reference to
that element, and the array is no longer changed through it.

A variable declared inside a `SUB` or `FUNCTION` belongs to it (see below);
one declared in the main program belongs to the main program, and to
procedures only if declared `DIM SHARED` (`STATIC SHARED` is the same,
and `VAR SHARED name = value` takes its type from its value, as `VAR`
does). As in FreeBASIC, a `SHARED`
variable is made before the program runs, with its starting value: that
value must be known by then (`?EXPECTED CONSTANT ERROR`; a `STRING` has
none, `?VAR-LEN STRINGS CANNOT BE INITIALIZED ERROR`, a `STRING * n` or
a record may). Known then are constants, and addresses as fbc knows them:
of a `SUB` or `FUNCTION` (`@f`, `PROCPTR(f)`), of a `SHARED` or `STATIC`
variable or of such an array's element at constant indexes (`@a(2)`,
`VARPTR(x)`), cast or moved by a constant (`@a(0) + 1`); not a field's
(`@r.x`) or a main program variable's that is not `SHARED`. Its `DIM`
does not make it again when the program passes it (a `GOTO` back over
it keeps its value). An array whose bounds
are known only as the program runs is made where its `DIM` stands. A
`SHARED` record is destroyed when the program ends, after the
destructors below (see "SUBs and FUNCTIONs"). As in FreeBASIC, a variable
declared inside a block (the statements of an `IF`, `FOR`, `DO`, `WHILE`,
`CASE` or `WITH`) is seen only in that block, and may hide one of the same
name outside it. `SCOPE` ... `END SCOPE` makes a block just for that:

```basic
DIM x AS INTEGER = 1
SCOPE
    DIM x AS INTEGER = 2                ' another x, until END SCOPE
    PRINT x                             ' 2
END SCOPE
PRINT x                                 ' 1
```

**At `READY.`** the rule is the same, with one leniency for re-running an
edited line: declaring a name again **with the same type** just assigns the
new value, so `VAR a = 5: PRINT a * 2` can be run as often as you like.
Declaring it again with another type is `?DUPLICATED DEFINITION ERROR`.
A line with an error declares nothing, even what comes before the error.

`SWAP a, b` exchanges the values of two variables, array elements,
fields or what pointers point to (`*p`, `p[i]`): two strings, two records
of one `TYPE`, or two numbers of any types (each value is fitted to the
other's type, as an assignment does). The text two `ZSTRING PTR`s reach
is put each into the other's memory with its 0 byte, as FreeBASIC does;
one that does not fit there (or two that overlap) is `?ILLEGAL ADDRESS
ERROR`, where FreeBASIC writes past it.
Anything else is an error, as in FreeBASIC: `?TYPE MISMATCH ERROR` for a
string and a number, `?INVALID DATA TYPES ERROR` for a `CONST`, a number
or a `FUNCTION`'s value.

`MID(s, start[, length]) = text` puts `text`'s characters over `s`'s,
from character `start` on, as FreeBASIC's `MID` statement does: at most
`length` of them (all of `text` when it is left out or below 0), and never
past `s`'s end, so `s` keeps its length. A `start` outside `s`, or a
`length` of 0, changes nothing. `s = "hello": MID(s, 2) = "EY"` makes it
`"hEYlo"`. On a `STRING * n` it works on all n characters, padding
included, and a `STRING * n` as `text` gives all of its n; a `ZSTRING *
n` only up to its 0 character. A string that is no variable (`MID(s &
"x", 1) = "y"`) is changed and let go. A `CONST` or a string in quotes is
`?CANNOT MODIFY A CONSTANT ERROR`; a number for `s` or `text`, or a
string for `start` or `length`, `?TYPE MISMATCH ERROR`.

`LSET s = text` and `RSET s = text` (or `LSET s, text`) put `text` into
`s` without changing its length, as in FreeBASIC: at its left end
(`LSET`) or its right end (`RSET`), cut to fit, with spaces in the rest.
`s = "abcdef": RSET s = "XY"` makes it `"    XY"`; an empty `s` stays
empty. A `STRING * n` is set in all its n characters, a `ZSTRING * n`
only up to its 0 character, and a `STRING * n` as `text` gives all n.
`LSET r = other` copies a record of the same `TYPE` field by field,
without its `LET` operator. A record of another `TYPE` is copied byte by
byte, as in FreeBASIC: as many bytes as the smaller `TYPE` takes, the
rest of `r` zeros. A `STRING` copied so gets its own copy of the text;
FreeBASIC's would share the other's (see "Known differences"). `RSET` of
a record, a number, or a record and a string mixed is `?INVALID DATA
TYPES ERROR`; a `CONST` or a string in quotes is `?CANNOT MODIFY A
CONSTANT ERROR`.

### Arrays

```basic
DIM scores(10) AS DOUBLE              ' 11 numbers: scores(0) to scores(10)
DIM grid(1 TO 8, 1 TO 8) AS DOUBLE    ' 64 numbers
DIM names() AS STRING                 ' size set later:
REDIM names(5)
REDIM PRESERVE names(20)              ' bigger, keeping what was there
DIM table(ANY, ANY) AS DOUBLE         ' size set later, with 2 dimensions
DIM days(1 TO 3) AS STRING = {"MON", "TUE", "WED"}
DIM board(1, 2) AS INTEGER = {{1, 2, 3}, {4, 5, 6}}
```

Starting values go in braces, a list per dimension with the first
dimension outermost. A list may be shorter than its dimension: the rest
stay `0` or `""`. The bounds of an array with starting values must be
known before the program runs (numbers and `CONST`s); an array sized later
cannot have any (`?VAR-LEN ARRAYS CANNOT BE INITIALIZED ERROR`).

`DIM a()` leaves the number of dimensions to the first `REDIM`;
`DIM a(ANY, ANY)` fixes it. `REDIM` may also declare the array, with its
type: `REDIM a(5) AS INTEGER`, or with the type first for several,
`REDIM AS INTEGER a(5), b(2)`; `REDIM SHARED` declares one that
procedures see too, and must give the type (`?DEFAULT TYPES ...`). It
stands only where `DIM SHARED` does: in the main program, outside any
block. `REDIM` of an existing array may repeat its type, but not give
another (`?DUPLICATED DEFINITION ERROR`, also for `INTEGER` and
`LONGINT`). A name without dimensions is `?EXPECTED ARRAY ERROR` (a
field's `?EXPECTED VAR-LEN ARRAY ERROR`), as in fbc. `REDIM` sizes again
only an array sized later: one of `DIM a()`, a `REDIM`'s, an array
parameter, or one `DIM` sized with bounds known only as the program runs
(`DIM a(n)`), which FreeBASIC makes dynamic too. An array whose bounds
are numbers or `CONST`s is `?EXPECTED VAR-LEN ARRAY ERROR` (`?DUPLICATED
DEFINITION ERROR` when the `REDIM` gives a type), and so is a field that
is no array sized later; a `REDIM` without a type of a name that is no
array, or of one not declared, is `?DEFAULT TYPES ...`, as it would
declare an array of the default type. An index outside the bounds is
`?OUT OF BOUNDS ARRAY ACCESS ERROR`.
`UBOUND(a)` and `LBOUND(a)` give the bounds (`UBOUND(a, 2)` for the second
dimension). As in FreeBASIC, `UBOUND(a, 0)` is the number of dimensions
and `LBOUND(a, 0)` is 1; a dimension the array does not have gives `-1`
and `0`, not an error. Also as in FreeBASIC, a whole array is written `a()` where it is
passed to a `SUB` or `FUNCTION` (`total(scores())`, where `total(scores)`
is `?ARRAY ACCESS, INDEX EXPECTED ERROR`), and `a` in `UBOUND` and
`LBOUND`; anywhere else a whole array is an error, and the `(` of `a()`
ends it as FreeBASIC reads it (`PRINT a()`: `?EXPECTED END-OF-LINE ERROR`;
`UBOUND(a())`: `?EXPECTED ')' ERROR`). `UBOUND` and `LBOUND` of something
else is `?EXPECTED ARRAY ERROR` (of an element, `UBOUND(a(1))`, a
`?TYPE MISMATCH ERROR`; of a number or `CONST`, `?INVALID DATA TYPES
ERROR`).

`ERASE a, b` empties arrays, as in FreeBASIC. One whose bounds are fixed
(`DIM scores(10)`, its bounds known before the program runs) keeps them,
and its elements are `0`, `""` or new records again: the old records'
destructors run, then the new ones' constructors. Any other (`DIM a()`,
one `REDIM` sized, or `DIM a(n)` sized as the program runs) loses its
elements, `UBOUND(a)` is then `-1` and `LBOUND(a)` `0`, until `REDIM`
sizes it again. An array passed to a `SUB` is erased as its own kind. The
arrays are written without indexes or parentheses: `ERASE a()` is
`?EXPECTED END-OF-LINE ERROR`, an element `?TYPE MISMATCH ERROR`, a
number or `CONST` `?INVALID DATA TYPES ERROR`, and anything else
`?EXPECTED ARRAY ERROR`, as fbc says.

### Records

```basic
TYPE Spot
    x AS DOUBLE
    y AS DOUBLE
END TYPE

TYPE Room
    title AS STRING
    exits(1 TO 4) AS INTEGER      ' an array field, of fixed size
    spot AS Spot                  ' a field may be a record too
END TYPE

DIM here AS Room, map(20) AS Room
here.title = "LIGHTHOUSE"
here.exits(2) = 7
map(1) = here                     ' copies the whole record
map(1).spot.x += 1
```

- `TYPE name ... END TYPE` lists the fields as `DIM` does: `name AS
  type`, `name(bounds) AS type` for an array field, several to a line
  (`x AS DOUBLE, y AS DOUBLE` or `AS DOUBLE x, y`), maybe after `DIM`. A
  field may be named as a keyword (`print AS INTEGER`, then `r.print`;
  `end` only before `AS`, `(` or `:`), not as an operator (`AND`, `MOD`,
  `NEW`, `NOT`, `OR`, `XOR`). Its type is any type above or another
  `TYPE`. Like a `SUB`, a `TYPE` may be used above where it is written;
  it cannot be typed at `READY.`.
- A whole-number or `BOOLEAN` field may be a bit field, as in FreeBASIC:
  `name : bits AS type` (or `AS type name : bits`) takes only so many
  bits (see [Bit fields](#bit-fields)).
- `TYPE name FIELD = n` (after `EXTENDS base`, if any) says how tightly
  FreeBASIC packs the fields. It changes nothing here, but `n` must be
  known before the program runs (`?EXPECTED CONSTANT ERROR`), as in fbc.
- A `TYPE` may stand in a block (`SCOPE`, `IF`, a loop) or a `SUB` or
  `FUNCTION`, as in FreeBASIC: only there is it seen, and a `TYPE` of a
  name already seen there is `?DUPLICATED DEFINITION ERROR`. Such a `TYPE`
  has no member procedures, no `STATIC` fields and nothing that needs a
  constructor or destructor: a `STRING` field, a field with a starting
  value, an array field sized later, a field of such a `TYPE`, or
  `EXTENDS OBJECT` (`?OBJECTS WITH DEFAULT [CON|DE]STRUCTORS OR METHODS
  ARE ONLY ALLOWED IN THE MODULE LEVEL ERROR` at its `END TYPE`).
- A `TYPE`'s name is apart from other names, as in FreeBASIC: `DIM r AS
  R` is allowed, as is a `CONST`, `SUB`, `FUNCTION` or label of a
  `TYPE`'s name, or a `TYPE` named `true`. A `TYPE` with member
  procedures, constructors, operators, `STATIC` fields, `CONST`s or a
  base (`EXTENDS`) keeps its name to itself below it: a variable,
  `CONST`, parameter or label of that name there is `?DUPLICATED
  DEFINITION ERROR`; a `SUB` or `FUNCTION`, or a `DIM` where the `TYPE`
  has `STATIC` fields, `?EXPECTED PERIOD ('.') ERROR` (FreeBASIC reads
  the name as the start of `Type.name`).
- A field may have a starting value: `hp AS INTEGER = 10`. A record is
  made with every field at its starting value, else `0`, `""` or a new
  record; `DIM` makes it afresh, as it does each element of an array of
  records. A starting value may use `CONST`s, `DIM SHARED` variables and
  `FUNCTION`s.
- `record.field` reads or changes a field wherever a variable can stand:
  expressions, assignments (`+=` too), `INPUT`, `READ`, a `BYREF`
  argument (a bit field none of the last three: see [Bit
  fields](#bit-fields)). Fields of fields and of array elements work
  alike: `map(i).spot.x`. A field of a `FUNCTION`'s result can be read
  (`origin().x`), not changed.
- `TYPE<Spot>(1, 2)` makes a record on the spot: the values go to the
  fields in order, fields left out are `0`. `TYPE<Spot>(here.spot)` is a
  copy, `TYPE<Spot>()` an empty record. Where the destination makes the
  `TYPE` clear (`DIM`, `=` and `+=`, an argument, `RETURN`, also inside
  operators and `IIF` there) it can be left out: `here.spot = TYPE(1,
  2)`. Where a number or string goes, `TYPE(x)` is just `x` (`n =
  TYPE(5)`; a string for a number is `?INVALID DATA TYPES ERROR`, more
  values `?EXPECTED ')' ERROR`). Anywhere else (`PRINT`, `IF`, `WITH`,
  `SWAP`, a `CONST`, an index, `TYPE(1, 2).x`) it is `?INCOMPLETE TYPE
  ERROR`, as in fbc. `TYPE<Spot>()` or `TYPE()` is `?EXPECTED EXPRESSION
  ERROR` unless the `TYPE` has a constructor, its own or the one
  FreeBASIC makes for it (a `STRING` field, a field with a starting
  value).
- `TYPE<type> value` for a type that is no `TYPE` (`INTEGER`, `STRING`,
  an alias of one, an `ENUM`) is the value as it would start a variable
  of that type: `TYPE<BYTE>(300)` is `44`, `TYPE<BOOLEAN>(1)` true. As in
  FreeBASIC the value is a whole expression, its parentheses its own:
  `TYPE<UBYTE>(255) + 1` is `0`, `TYPE<LONG> 5` is `5`. A string for a
  number or the reverse is `?INVALID DATA TYPES ERROR`, as is
  `TYPE<ANY>`; a `STRING * n` or `ZSTRING * n` `?TYPE MISMATCH ERROR`. It
  is no constant (in a `CONST`: `?EXPECTED CONSTANT ERROR`) and no
  variable (`TYPE<INTEGER>(n) = 3` and `SWAP` of it are `?INVALID DATA
  TYPES ERROR`).
- As in FreeBASIC, a `TYPE` may be named as an unreserved keyword, the
  name of a built-in statement or function (`TYPE print`, then `DIM x AS
  print`). Other keywords (`TYPE TO`, `TYPE INTEGER`), a number or
  nothing are `?EXPECTED IDENTIFIER ERROR`.
- As a starting value, a record's fields can be written in parentheses,
  `DIM s AS Spot = (1, 2)`, `(1)` for the first field alone, and an array
  field's values in braces: with `TYPE Track`, `laps AS INTEGER`,
  `times(1 TO 3) AS DOUBLE`, `DIM t AS Track = (3, {61.5, 60.2})`. These
  nest: `DIM path(1) AS Spot = {(0, 0), (3, 4)}`. Elsewhere `(1, 2)` is
  `?SYNTAX ERROR`.
- A `TYPE` with a `STRING` field, a field with a starting value, an array
  field sized later, or a field of such a `TYPE` has a constructor (made
  by BASIC, as in FreeBASIC): its records made on the spot can only be
  empty or copies, and `Room(...)` calls it as `TYPE<Room>(...)` does. A
  destructor alone gives no constructor. A field with a starting value
  alone gives only a default constructor, so `TYPE<T>(1)` is `?EXPECTED
  ')' ERROR`. Any of the others also gives a copy constructor, so
  `TYPE<Room>("HALL")` is `?NO MATCHING OVERLOADED FUNCTION ERROR` and
  three values or more `?ARGUMENT COUNT MISMATCH ERROR`. A `TYPE` with
  one constructor of its own also gets the copy constructor, so its
  constructor is overloaded. As a starting value, `(value)` is `?INVALID
  DATA TYPES ERROR` and `(values)` `?EXPECTED ')' ERROR`: set the fields
  one by one instead.
- A whole record can be put into another of the same `TYPE` (`a = b`
  copies it), passed to a `SUB` or `FUNCTION`, returned by a `FUNCTION`
  (`FUNCTION origin () AS Spot`), or give a `VAR` its value. Printing,
  comparing or operators on it are `?TYPE MISMATCH ERROR`.
- Records are passed by reference, as strings are: `SUB move (r AS Room,
  x AS DOUBLE)` changes the caller's record; `BYVAL r AS Room` gives the
  `SUB` its own copy. An array of records is passed by reference, like any
  array: `SUB draw_map (rooms() AS Room)`.
- `WITH record ... END WITH` shortens a block that uses one record: in
  it, `.field` is that record's field, read or set. A nested `WITH` uses
  its own record (`WITH .spot`). On a variable, element or field the
  block changes the record; `WITH origin()` works on a copy. A variable
  declared inside the block is the block's own, as in a loop.

  ```basic
  WITH map(1)
      .title = "TOWER"
      .exits(3) = 2
      WITH .spot
          .x = 4: .y = .x * 2
      END WITH
  END WITH
  ```

- An array field's bounds are numbers or `CONST`s written above the
  `TYPE`: `cells(1 TO SIZE) AS STRING`. One sized later has `ANY` for
  each dimension, `items(ANY) AS STRING`, and is sized with `REDIM
  bag.items(1 TO n)` (`PRESERVE` too); in a member procedure `REDIM
  items(1 TO n)` sizes THIS's, unless a local array hides the field.
  Copying the record copies the array.
- An array field goes wherever a whole array does: `UBOUND(bag.items)`,
  or as an argument, `list_all bag.items()`.
- A `TYPE` cannot hold itself, not even through another `TYPE`.
- `TYPE Score AS INTEGER` gives a type another name, usable wherever a
  type is written (`DIM best AS Score`). An alias of a `TYPE` is that
  `TYPE`: `TYPE Place AS Room`. `TYPE AS INTEGER Score, Points` names
  several at once.
- An alias of a name nothing defines, `TYPE FILE AS _iobuf`, is an
  **incomplete type**, as in FreeBASIC, whose headers declare such opaque
  types: it may be named, and a pointer to it (`DIM f AS FILE PTR`) may
  be had, passed, compared and given another pointer's value, but no
  more. A variable, array, parameter, field or `FUNCTION` result of it,
  `SIZEOF` or `NEW` of it, and `*f`, `f->x`, `f[i]`, `WITH *f` or `DELETE
  f` are `?INCOMPLETE TYPE ERROR`; `f + 1`, `f - g` and `f += 1` `?TYPE
  MISMATCH ERROR`. Aliases of the same name in a scope are one type; the
  name itself is none (`DIM p AS _iobuf PTR` is `?EXPECTED IDENTIFIER
  ERROR`). A `TYPE` of the name defined anywhere in the program completes
  it: `TYPE NodeF AS Node` before `TYPE Node`.
- A `TYPE` can have **member procedures**, declared in it with `DECLARE
  SUB name(parameters)` or `DECLARE FUNCTION name(parameters) AS type`
  and written anywhere in the program as `SUB Type.name ... END SUB` with
  the same parameters. They are called for a record:

  ```basic
  TYPE Spot
      x AS DOUBLE
      y AS DOUBLE
      DECLARE SUB move(dx AS DOUBLE, dy AS DOUBLE)
      DECLARE FUNCTION far() AS DOUBLE
  END TYPE

  SUB Spot.move(dx AS DOUBLE, dy AS DOUBLE)
      x += dx
      THIS.y += dy
  END SUB

  FUNCTION Spot.far() AS DOUBLE
      RETURN SQR(x * x + y * y)
  END FUNCTION

  DIM here AS Spot
  here.move 3, 4
  PRINT here.far()
  ```

  Any record will do: an array element, a field, a `FUNCTION`'s result,
  `TYPE<Spot>(1, 2).far()`. Inside, `THIS` is the record called for; its
  fields and member procedures may be named without `THIS.`, unless a
  variable or parameter of the procedure has the name. A member
  `FUNCTION` called without arguments needs no parentheses (`here.far`);
  a member `SUB` gives no value.
- Member procedures may share a name if each takes other arguments
  (overloading), however passed. The call goes to the best fit, as
  FreeBASIC chooses: the same type first, then a number of the same kind
  (a whole number for `INTEGER`, `LONG` and the others; `1.5`, a `DOUBLE`
  or a division for `DOUBLE`), of those the larger type.
- A member procedure declared but never written cannot be called
  (`?UNDEFINED REFERENCE ERROR`).
- In a `TYPE` with member procedures, no field may be named as one of
  FreeBASIC's keywords proper (`END`, `DIM`, `INTEGER`, `IF` and the
  like); a field named as another word (`PRINT`, `LEN`) means the field
  inside the member procedures, as in FreeBASIC, so `PRINT` is lost there.
- A `TYPE` can have **constructors**, which make its records, and a
  **destructor**, which runs when a record is done with. They are declared
  in it with `DECLARE CONSTRUCTOR (parameters)` and `DECLARE DESTRUCTOR
  ()` and written as `CONSTRUCTOR Type (parameters) ... END CONSTRUCTOR`
  and `DESTRUCTOR Type ... END DESTRUCTOR`; inside, `THIS` is the record,
  as in a member procedure. `EXIT CONSTRUCTOR` and `EXIT DESTRUCTOR`
  leave early.

  ```basic
  TYPE Account
      owner AS STRING
      money AS DOUBLE
      DECLARE CONSTRUCTOR ()
      DECLARE CONSTRUCTOR (who AS STRING, start AS DOUBLE)
      DECLARE DESTRUCTOR ()
  END TYPE

  CONSTRUCTOR Account ()
      owner = "NOBODY"
  END CONSTRUCTOR

  CONSTRUCTOR Account (who AS STRING, start AS DOUBLE)
      owner = who
      money = start
  END CONSTRUCTOR

  DESTRUCTOR Account ()
      PRINT "CLOSING "; owner
  END DESTRUCTOR

  DIM nobody AS Account                 ' the constructor without arguments
  DIM ann AS Account = Account("ANN", 10)
  PRINT Account("BOB", 5).money         ' a record made on the spot
  ```

  The constructor the arguments fit runs, as for overloaded member
  procedures. `DIM r AS Type`, arrays, `REDIM` and fields of the `TYPE`
  use the one without arguments; a `TYPE` with constructors but none
  without arguments cannot be made so (`?TYPE OR CLASS HAS NO DEFAULT
  CONSTRUCTOR ERROR`). `DIM r AS Type = value` runs the constructor that
  takes the value. A record copied to start a new one (`DIM b AS Account
  = ann`, a `BYVAL` argument, `RETURN r`, or a `FUNCTION`'s result used to
  start one) goes through a copy constructor, one that takes a record of
  the `TYPE`, if any; else it is copied field by field. Fields get their
  starting values, and records of their own, before the constructor runs.
- A record is destroyed when the block it was made in ends, however: a
  `SUB` or `FUNCTION`, a loop's round (`EXIT` included), `END SCOPE`, or
  the program itself, the last made first; `STATIC` records go when the
  program ends. A `BYVAL` parameter goes when its procedure returns. A
  record that is no variable's (`Account("BOB", 5)`, a `FUNCTION`'s
  result) goes when its statement ends, or for `PRINT` once its item is
  shown. Destroying a record runs the destructor, then destroys its
  fields, the last first; an array's records go the last first. `END` and
  errors destroy nothing, as in FreeBASIC.
- `a = b` copies a record field by field, without constructors or the
  destructor; a record that is no variable's on the right is destroyed
  afterwards. `r = 5` is `?INVALID ASSIGNMENT/CONVERSION ERROR`. A field
  of a record that is no variable's can be set (`f().x = 1`): the record
  is changed, then thrown away, as in FreeBASIC.
- A `TYPE` can have **properties**: names used like fields that run code
  when read or set. A **getter** has a result type and gives the value; a
  **setter** has none and takes the value set. Either may take an index
  first, written in parentheses after the name.

  ```basic
  TYPE Meter
      total AS DOUBLE
      DECLARE PROPERTY reading () AS DOUBLE        ' getter
      DECLARE PROPERTY reading (v AS DOUBLE)       ' setter
      DECLARE PROPERTY digit (i AS INTEGER) AS INTEGER
  END TYPE

  PROPERTY Meter.reading () AS DOUBLE
      PROPERTY = total
  END PROPERTY

  PROPERTY Meter.reading (v AS DOUBLE)
      IF v < 0 THEN EXIT PROPERTY
      total = v
  END PROPERTY

  PROPERTY Meter.digit (i AS INTEGER) AS INTEGER
      RETURN INT(total / 10 ^ i) MOD 10
  END PROPERTY

  DIM m AS Meter
  m.reading = 1234                       ' runs the setter
  PRINT m.reading; m.digit(2)            ' runs the getters: 1234  2
  ```

  `PROPERTY = value`, `RETURN value` or the property's name, `reading =
  value`, sets a getter's result (the name only in a getter without an
  index); a setter leaves with `RETURN` or `EXIT PROPERTY`. Inside member
  procedures a property needs no `THIS.`, like a field. Several setters
  (or getters) of one name may take other types, chosen like overloaded
  member procedures. Only `=` sets a property: `m.reading += 1` is
  `?EXPECTED EXPRESSION ERROR`, as in FreeBASIC; write `m.reading =
  m.reading + 1`. `INPUT` and `READ` cannot fill one (`?EXPECTED
  IDENTIFIER ERROR`). Setting one works out the value before the index.
- A getter may give a record: `m.spot.x` reads a field of it, and
  `m.spot.x = 1` sets a field of that record, then thrown away; but if
  the property also has a setter, fbc reads that as the setter's and
  finds no field (`?UNDEFINED SYMBOL ERROR`).
- Operators can be **overloaded** for records: an `OPERATOR` says what an
  operator does when a record is among its operands. Most stand alone and
  take the operands as parameters, at least one a record; those that
  change their record (`LET` and the compound assignments) are members of
  its `TYPE`, declared in it.

  ```basic
  TYPE Vec
      x AS DOUBLE
      y AS DOUBLE
      DECLARE OPERATOR += (b AS Vec)
      DECLARE OPERATOR LET (n AS DOUBLE)
  END TYPE

  OPERATOR + (a AS Vec, b AS Vec) AS Vec
      RETURN TYPE<Vec>(a.x + b.x, a.y + b.y)
  END OPERATOR

  OPERATOR * (a AS Vec, k AS DOUBLE) AS Vec
      RETURN TYPE<Vec>(a.x * k, a.y * k)
  END OPERATOR

  OPERATOR - (a AS Vec) AS Vec              ' the sign
      RETURN TYPE<Vec>(-a.x, -a.y)
  END OPERATOR

  OPERATOR = (a AS Vec, b AS Vec) AS INTEGER
      RETURN a.x = b.x ANDALSO a.y = b.y
  END OPERATOR

  OPERATOR ABS (a AS Vec) AS DOUBLE
      RETURN SQR(a.x ^ 2 + a.y ^ 2)
  END OPERATOR

  OPERATOR Vec.+= (b AS Vec)
      x += b.x
      y += b.y
  END OPERATOR

  OPERATOR Vec.LET (n AS DOUBLE)
      x = n
      y = n
  END OPERATOR

  DIM a AS Vec = TYPE<Vec>(3, 4), b AS Vec
  b = 1                                  ' LET: b is (1, 1)
  b += a * 2                             ' b is (7, 9)
  PRINT ABS(a); a = b                    ' 5  0
  ```

  The operators overloaded alone are `+ - * / \ ^ & MOD SHL SHR AND OR
  XOR EQV IMP`, the comparisons, the signs `-` and `+` (one parameter),
  `NOT`, and the functions `ABS SGN FIX FRAC INT EXP LOG SIN ASIN COS
  ACOS TAN ATN SQR LEN`. `OPERATOR = value`, `RETURN value` or `EXIT
  OPERATOR` end one, as in a `FUNCTION`; it must give its result type,
  any type for a comparison. Several of one operator may take other
  types; the one fitting the operands is called, as for overloaded
  procedures; the same parameters twice is `?DUPLICATED DEFINITION
  ERROR`, whatever the result. `ANDALSO` and `ORELSE` cannot be
  overloaded, and `<>` is not made of `=`. An operator no `OPERATOR`
  fits converts its record by a `CAST` (below), else is `?TYPE MISMATCH
  ERROR` as before. As for any procedure, a record is passed `BYREF`
  unless `BYVAL` is written, and the operands are worked out the last
  first. `DECLARE OPERATOR` may come first, as for a `SUB`. A record an
  operator makes takes fields and member procedures, `(a + b).x`,
  `(-a).x`, `ABS(a).x`, and `WITH a + b`; after an operation on numbers a
  field is `?EXPECTED END-OF-LINE ERROR`.
- The member operators are the compound assignments (`OPERATOR Vec.+=`,
  `OPERATOR Vec.MOD=`, one parameter each) and `LET`, which `a = value`
  calls when it fits the value. A record of its `TYPE` that no `LET`
  takes is copied as before; any other value is `?INVALID
  ASSIGNMENT/CONVERSION ERROR`. `LET` does not start a record: `DIM r AS
  Vec = 5` needs a constructor. Without its own compound assignment, `a
  += b` is `a = a + b`. They have no result type and leave with `RETURN`
  or `EXIT OPERATOR`. `LET` cannot take a record of its own `TYPE`
  `BYVAL`.
- `CAST` is a member operator without parameters converting a record to
  a number, a string or another record: `OPERATOR Vec.CAST () AS STRING`
  makes `PRINT a` print what it gives. A `TYPE` may have one `CAST` per
  result type. Where a record stands for a number or string, as in
  FreeBASIC, its `CAST` to the wanted type is called: the variable's
  type for `n = a` or `DIM n AS LONG = a`, the parameter's for an
  argument, the `FUNCTION`'s for `RETURN a`, a `STRING` for `PRINT` and
  `WRITE`. Without that exact type, a `CAST` to another number does for
  a number, the one closest to the type wanted (FreeBASIC's ranking: a
  whole number for a whole number, at least as large, the same sign); a
  `STRING` and a number never stand for each other. An operator no
  `OPERATOR` takes converts the record to the other operand's type (`a +
  1` to an `INTEGER`, `"x" + a` to a `STRING`), else, as do a sign, `ABS`
  and the others and a condition (`IF a THEN`), to its most precise
  number (`DOUBLE` before `ULONGINT`, ..., before `BYTE`). Overloads are
  chosen through a `CAST` with FreeBASIC's scores, oddities included: a
  `CAST` to exactly a numeric parameter's type does not count as fitting
  it there. Where no `CAST` does, the error is FreeBASIC's for the place
  (see Errors).
- A `FOR` loop whose variable is a record runs by its `TYPE`'s member
  operators `FOR`, `STEP` and `NEXT`, as in FreeBASIC:

  ```basic
  TYPE Day
      n AS INTEGER
      DECLARE CONSTRUCTOR (n AS INTEGER)
      DECLARE OPERATOR FOR ()
      DECLARE OPERATOR STEP ()
      DECLARE OPERATOR NEXT (last AS Day) AS INTEGER
  END TYPE

  CONSTRUCTOR Day (n AS INTEGER)
      this.n = n
  END CONSTRUCTOR

  OPERATOR Day.FOR ()
  END OPERATOR

  OPERATOR Day.STEP ()
      n += 7                             ' a week at a time
  END OPERATOR

  OPERATOR Day.NEXT (last AS Day) AS INTEGER
      RETURN n <= last.n                 ' go on while not past the end
  END OPERATOR

  FOR d AS Day = 1 TO 30
      PRINT d.n;                         ' 1  8  15  22  29
  NEXT
  ```

  The variable, end and step are records of the `TYPE`: a variable the
  loop declares, and the end and step it keeps, are made by a constructor
  taking the value written (`1`, `30`); else the value is put in by a
  `LET` or copied. Without constructors the step is `1` even unwritten,
  so the `TYPE` needs a `LET` taking it. `FOR` is called once; then while
  `NEXT` gives anything but 0, the body runs and `STEP` is called. With
  `STEP` written, `FOR` and `STEP` take the step and `NEXT` takes it
  after the end; without, none does. A missing one is `?MISSING
  OVERLOADED OPERATOR: FOR ERROR` (`STEP`, `NEXT`), or `... FOR (WITH
  STEP)` when only the other version exists. `EXIT FOR` and `CONTINUE
  FOR` work as usual (`CONTINUE` calls `STEP`); when the loop ends the end
  and step are destroyed, then a variable it declares.
- `PRIVATE:`, `PUBLIC:` and `PROTECTED:` in a `TYPE` say who may use the
  fields and member procedures below them, up to the next one; at first
  all is `PUBLIC`:

  ```basic
  TYPE Account
      DECLARE SUB deposit (amount AS DOUBLE)
      DECLARE FUNCTION balance () AS DOUBLE
  PRIVATE:
      total AS DOUBLE                    ' only Account's own procedures see it
      DECLARE SUB note (text AS STRING)
  END TYPE

  SUB Account.deposit (amount AS DOUBLE)
      total += amount
      note "IN " & amount
  END SUB

  FUNCTION Account.balance () AS DOUBLE
      RETURN total
  END FUNCTION

  SUB Account.note (text AS STRING)
      PRINT text
  END SUB

  DIM a AS Account
  a.deposit 25                           ' IN 25
  PRINT a.balance()                      ' 25
  ```

  A `PRIVATE` member is used only inside the `TYPE`'s own member
  procedures, constructors, properties and operators (on any record of
  the `TYPE`, not only `this`); anywhere else, a global `OPERATOR`
  included, it is `?ILLEGAL MEMBER ACCESS ERROR`: `a.total = 1000` above.
  As in FreeBASIC the best overload is chosen first, then checked: a call
  that fits a `PRIVATE` one best is an error even when a `PUBLIC` one
  also fits. So too a `PRIVATE` `LET`, `CAST`, compound assignment,
  `FOR`, `STEP` or `NEXT` where called, and a `PRIVATE` field given a
  value in `(...)` or `TYPE(...)`. A record made by a `PRIVATE`
  constructor is `?CONSTRUCTOR HAS NO PUBLIC ACCESS ERROR` (`?THE DEFAULT
  CONSTRUCTOR HAS NO PUBLIC ACCESS ERROR` for the one without arguments,
  as `DIM r AS T` calls it), and one declared where a `PRIVATE`
  destructor would destroy it `?DESTRUCTOR HAS NO PUBLIC ACCESS ERROR`,
  at the `DIM` or the field; a `BYVAL` parameter is not checked, as in
  FreeBASIC. Records are copied whatever their fields. `PROTECTED` is
  like `PRIVATE`, but member procedures of a `TYPE` extending it may use
  it too (see inheritance below). The `:` must follow (`?EXPECTED ':'
  ERROR`).
- `STATIC`, `CONST` and `REDIM` in a `TYPE` declare members of the `TYPE`
  itself, not of each record:

  ```basic
  TYPE Counter
      CONST limit = 3                    ' a CONST of the TYPE
      STATIC made AS INTEGER             ' one for all Counters
      n AS INTEGER
      DECLARE CONSTRUCTOR ()
      DECLARE STATIC FUNCTION total () AS INTEGER
  END TYPE

  DIM Counter.made AS INTEGER = 0        ' defines the STATIC field

  CONSTRUCTOR Counter ()
      made += 1
      n = made
  END CONSTRUCTOR

  FUNCTION Counter.total () AS INTEGER   ' no this: only STATIC members
      RETURN made
  END FUNCTION

  DIM a AS Counter, b AS Counter
  PRINT Counter.total(); b.made; Counter.limit   ' 2 2 3
  ```

  A `STATIC` field is only declared in the `TYPE`; `DIM Type.name AS
  type` at the top of the program, outside any block, defines it once,
  with the same type and dimensions (`DIM SHARED` too). It gets its
  starting value before the first line runs, so that value must be known
  before the program runs (`?EXPECTED CONSTANT ERROR`; a `STRING` takes
  none: `?VAR-LEN STRINGS CANNOT BE INITIALIZED ERROR`); a record is
  constructed then and destroyed at the end. One used but never defined
  is `?UNDEFINED REFERENCE ERROR`, as fbc's linker reports it. A value in
  the `TYPE` is `?EXTERN OR COMMON VARIABLES CANNOT BE INITIALIZED
  ERROR`; a second definition `?DECLARATION OUTSIDE THE ORIGINAL
  NAMESPACE OR CLASS ERROR`, one of another type (another keyword type,
  or as many pointers to one) or inside a member procedure
  `?DECLARATION OUTSIDE THE ORIGINAL NAMESPACE ERROR`, one of another
  `TYPE`, or a pointer to another `TYPE` or procedure, `?TYPE MISMATCH
  ERROR`, other
  bounds `?ARRAY BOUNDARIES DO NOT MATCH THE ORIGINAL EXTERN DECLARATION
  ERROR`.

  `STATIC` fields, `CONST`s and `STATIC` member procedures are used as
  `Type.name`; on any record (`b.made`, not worked out: `f().made` does
  not call `f`); by name alone inside the `TYPE`'s member procedures and
  its own field values; and as `.name` in `WITH`. Every `SUB` sees them
  without `SHARED`; records are copied without them. A `STATIC` member
  procedure (`DECLARE STATIC SUB` or `FUNCTION`; its definition may
  repeat `STATIC`) has no `this`: a field there is `?ONLY STATIC MEMBERS
  CAN BE ACCESSED FROM STATIC FUNCTIONS AND PARAMETER INITIALIZERS
  ERROR`, and a member procedure not `STATIC`, called there or as
  `Type.name`, `?MEMBER ISN'T STATIC ERROR`. Constructors, destructors
  and properties cannot be `STATIC` (`?MEMBER CANNOT BE STATIC ERROR`),
  nor `CAST` and the other operators (`?THIS OPERATOR CANNOT BE STATIC
  ERROR`). A `CONST` cannot be changed (`?CANNOT MODIFY A CONSTANT
  ERROR`) and may size a field array or an array outside (`DIM
  a(Counter.limit)`).

  A member procedure declared `CONST` (`DECLARE CONST SUB show ()`, also
  `CONST FUNCTION`, `PROPERTY` and `OPERATOR`) does not change its
  record: its `THIS` is `CONST`, so `x = 1` there is `?CANNOT MODIFY A
  CONSTANT ERROR`. A `CONST` record (`DIM r AS CONST Point = (1, 2)`, a
  `BYREF p AS CONST Point` parameter, `THIS` in a `CONST` member
  procedure) may only call `CONST` ones, getters and `CAST`s included
  (`?CONST UDT CANNOT INVOKE NON-CONST METHOD ERROR`). The definition may
  repeat `CONST` (`CONST SUB Point.show ()`), but not add it where the
  `DECLARE` lacks it (`?CONST USED HERE, BUT NOT THE IN THE DECLARE
  STATEMENT ERROR`). `CONST` comes before `VIRTUAL` or `ABSTRACT` and
  never with `STATIC` (`?SYNTAX ERROR`); it is not for constructors,
  destructors (`?CONST USED ON CONSTRUCTOR (NOT NEEDED) ERROR` and so on)
  or procedures outside a `TYPE` (`?CONST USED ON NON-MEMBER PROCEDURE
  ERROR`). An override is `CONST` exactly where what it overrides is
  (`?OVERRIDE IS NOT A CONST MEMBER LIKE THE OVERRIDDEN METHOD ERROR`,
  `?OVERRIDE IS A CONST MEMBER, BUT THE OVERRIDDEN METHOD IS NOT
  ERROR`). Two member procedures differing only in `CONST` are
  `?DUPLICATED DEFINITION ERROR`.

  `REDIM a(1 TO 3) AS INTEGER` declares a dynamic array field, sized so
  at first; `REDIM r.a(5)` resizes it later, through a pointer too
  (`REDIM p->a(5)`, `REDIM r.next->a(5)`). The access rules hold for
  all of these.
- A `TYPE` may extend another, its base: its records have the base's
  fields first, then its own, and its member procedures, constructors
  and destructor work on both. `BASE` is `this` seen as the base's `TYPE`
  (`BASE.x`, `BASE.show()`, `BASE.BASE.x` for the base's base):

  ```basic
  TYPE Shape EXTENDS OBJECT
      title AS STRING
      DECLARE CONSTRUCTOR ()
      DECLARE CONSTRUCTOR (BYVAL t AS STRING)
      DECLARE ABSTRACT FUNCTION area () AS DOUBLE
      DECLARE VIRTUAL SUB report ()
  END TYPE

  CONSTRUCTOR Shape ()                  ' a base needs one without arguments
      title = "SHAPE"
  END CONSTRUCTOR

  CONSTRUCTOR Shape (BYVAL t AS STRING)
      title = t
  END CONSTRUCTOR

  SUB Shape.report ()
      PRINT title; area()               ' area() of the record's TYPE
  END SUB

  TYPE Square EXTENDS Shape
      side AS DOUBLE
      DECLARE CONSTRUCTOR (BYVAL s AS DOUBLE)
      DECLARE FUNCTION area () AS DOUBLE OVERRIDE
  END TYPE

  CONSTRUCTOR Square (BYVAL s AS DOUBLE)
      BASE("SQUARE")                    ' the base's part, first
      side = s
  END CONSTRUCTOR

  FUNCTION Square.area () AS DOUBLE
      RETURN side * side
  END FUNCTION

  SUB describe (BYREF s AS Shape)
      s.report()
      PRINT s IS Square
  END SUB

  DIM sq AS Square = Square(3)
  describe sq                           ' SQUARE 9, then -1
  ```

  A record is made a part at a time: the base's part (by its constructor
  without arguments, or by `BASE(arguments)`, the first thing a
  constructor does, after labels and `DIM`s that make nothing:
  `?BASE() INITIALIZER NOT AT TOP OF CONSTRUCTOR ERROR`; for a base
  without constructors the arguments are its fields' values), then the
  `TYPE`'s own fields, then the constructor's body. It is destroyed in
  reverse: the destructor, the own fields, then the base's part. A
  record of a derived `TYPE` goes wherever one of the base goes (a
  parameter, an assignment), copying only the base's fields; one of the
  base cannot go where the derived `TYPE` is wanted. Among overloads, the
  nearest base fits best. `(...)` and `TYPE<name>(...)` take the base's
  part first: `TYPE<Derived>((1, 2), 3)`, or flattened,
  `TYPE<Derived>(1, 2, 3)`; a record field without its own parentheses
  takes the values that follow too.

  A constructor may start with `CONSTRUCTOR(arguments)` instead of
  `BASE(arguments)`: the constructor of its `TYPE` the arguments fit
  then makes the whole record, base's part and fields included, before
  the rest of the body runs. It too must come first (`?CONSTRUCTOR()
  CHAIN CALL NOT AT TOP OF CONSTRUCTOR ERROR`); outside a constructor it
  is `?ILLEGAL OUTSIDE A CONSTRUCTOR BLOCK ERROR`.

  As in FreeBASIC, a record's constructor and destructor can be called
  by name. `v.Constructor(arguments)` remakes the record in place from
  zeros, by the constructor the arguments fit (or FreeBASIC's own);
  `v.Destructor()` destroys it, leaving zeros. The record is still
  destroyed when its block ends, so a `Destructor()` is usually followed
  by a `Constructor()`. Through a pointer, `p->Constructor()` makes a
  record in memory the program has taken, and `p->Destructor()` runs the
  destructor of the record's own `TYPE` if it is `VIRTUAL`. Neither gives
  a value (`?SYNTAX ERROR` in an expression); a `TYPE` without one, its
  own or FreeBASIC's, has no such member (`?ELEMENT NOT DEFINED ERROR`).

  A name in the `TYPE` hides the same name in its base, overloads
  included. `TYPE name EXTENDS OBJECT` gives records that know their
  `TYPE` at run time; only those (and `TYPE`s extending them) may have
  `VIRTUAL` and `ABSTRACT` member procedures (`?METHOD DECLARED VIRTUAL,
  BUT UDT DOES NOT EXTEND OBJECT ERROR`) and be tested with `record IS
  Type` (-1 if the record is of that `TYPE` or one extending it; it binds
  tighter than `=`). A call of a `VIRTUAL` procedure runs its override in
  the record's `TYPE`, except on `BASE` and while a base's constructor or
  destructor runs (the base's own then); an override not itself
  `VIRTUAL` is not overridden further. An `ABSTRACT` one has no body, and
  a `TYPE` that does not override all of them makes no records (`?UDT HAS
  UNIMPLEMENTED ABSTRACT METHODS ERROR`). `OVERRIDE` after a `DECLARE`
  checks that it overrides one (`?NOT OVERRIDING ANY VIRTUAL METHOD
  ERROR`); an override has the same parameters and result type.
- Not yet: `IMPLEMENTS` (interfaces, which FreeBASIC lacks too).

### Unions

A `UNION` is a `TYPE` whose fields share their memory, as in FreeBASIC:
each starts at the record's first byte, and the whole takes as much as
its largest field. Writing one field changes what the others read.

```
UNION Word
    whole AS ULONG
    TYPE
        lo AS USHORT
        hi AS USHORT
    END TYPE
END UNION
DIM w AS Word
w.whole = &H12345678
PRINT HEX(w.lo); " "; HEX(w.hi)      ' 5678 1234
```

- `UNION name [FIELD = n] ... END UNION` stands where a `TYPE` may, with
  fields, `STATIC` fields, `CONST`s, `ENUM`s and member procedures. A
  `TYPE` may extend a `UNION`; a `UNION` extends nothing.
- In a `TYPE`, a nameless `UNION ... END UNION` overlays a group of
  fields where it stands among the `TYPE`'s fields; in a `UNION`, a
  nameless `TYPE ... END TYPE` lays its fields one after another. Their
  fields are the record's own: `r.n`. Groups may nest.
- The members share memory, so none may need making or destroying: a
  `STRING` is `?VAR-LEN STRINGS CANNOT BE PART OF UNION'S OR NESTED
  TYPE'S ERROR`, an array sized later `?DYNAMIC ARRAYS CANNOT BE PART
  ...`, and a starting value, a field of a `TYPE` with a constructor
  (its own or FreeBASIC's) and `EXTENDS` `?FIELDS WITH CONSTRUCTORS
  CANNOT BE PART ...`. `STRING * n` and `ZSTRING * n` may.
- A record's values, `(5)` or `TYPE<u>(5)`, go only to the first member
  of each `UNION`; more is `?TOO MANY EXPRESSIONS ERROR`.

### Bit fields

A field of a whole-number type or `BOOLEAN` may take only some of its
type's bits, as in FreeBASIC: `name : bits AS type`, or `AS type name :
bits` among others. Bit fields one after another share their bytes while
their bits fit there, as fbc (and gcc) lay them out, so a record of them
is small and matches what fbc's headers describe, such as an image's
header in `fbgfx.bi`.

```
TYPE Flags
    visible : 1 AS UBYTE
    layer : 3 AS UBYTE
    speed : 4 AS UBYTE
END TYPE
DIM f AS Flags
f.layer = 5: f.speed = 20
PRINT SIZEOF(f); " "; f.layer; " "; f.speed     ' 1 5 4
```

- The size is a number literal, from 1 to the type's bits: `x : 9 AS
  BYTE`, or a bit field of a `SINGLE`, `STRING`, pointer or `ENUM`, is
  `?INVALID BITFIELD ERROR`; `x : 0 AS BYTE` and an array field with a
  size `?SYNTAX ERROR`. Of `3.6`, as of any number, fbc takes the whole
  part. `STATIC` fields have no size (fbc reads `STATIC x : 3 AS LONG` as
  `STATIC x` without a type: `?DEFAULT TYPES OR SUFFIXES ... ERROR`).
- A bit field starts at the first free bit of the bytes the bit fields
  before it took, if it fits there; else it starts bytes of its own, its
  type's, or the padding before them if its bits fit there. Any other
  field ends the run. In a `UNION`, every bit field starts at the first
  bit.
- Read, a bit field gives its bits as a `UINTEGER`, as in fbc: printed
  without a leading space, `x - 5` below 0 a large number. A `BOOLEAN`
  one gives an `INTEGER`, its bits negated: true is -1 (a 2-bit one
  holding 3 is -3, as in fbc).
- Written, a value is converted to the field's type (rounded; a
  `BOOLEAN`'s true all ones), then cut to its bits; the other bits stay.
  `SWAP` swaps two bit fields' values.
- `SIZEOF` and `LEN` of a bit field give the bytes it shares (`2` for a
  `LONG` bit field in a `SHORT` one's bytes), as in fbc.
- A bit field has no address: `@r.bits`, `VARPTR(r.bits)`, `OFFSETOF` of
  one and a reference to one are `?INVALID DATA TYPES ERROR`; a `BYREF`
  argument, `INPUT` or `READ` `?TYPE MISMATCH ERROR`; a `FOR` counter
  `?EXPECTED SCALAR COUNTER ERROR`, as with fbc.

### Enumerations

`ENUM` names a set of whole numbers, as in FreeBASIC:

```
ENUM Colour
    red                                 ' 0
    green = 5
    blue                                ' 6
END ENUM

DIM c AS Colour = blue
PRINT c; Colour.green; red              '  6  5  0
```

- Each element is a `CONST` of the `ENUM`, an `INTEGER`: one without a
  value is one more than the element above, the first 0. Several may
  share a line, separated by commas (`a, b = 10, c`). A value must be a
  number known before the program runs (`?EXPECTED CONSTANT ERROR`, a
  string too); a fraction is rounded to even (`2.5` is 2), and the count
  goes on from there.
- An element is named `Enum.name`, or `name` alone where nothing else has
  the name: any variable, `CONST`, procedure or `TYPE` of the name hides
  it, wherever declared. Two `ENUM`s with an element of the name leave it
  to `Enum.name` (`?AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE RESOLUTION
  REQUIRED ERROR` where used). `ENUM name EXPLICIT` lends no names: its
  elements are only `Enum.name`. Inside the `ENUM`, the elements above a
  value are named alone, `EXPLICIT` or not.
- An `ENUM` is a type: `DIM c AS Colour`, parameters, `FUNCTION` results,
  fields, arrays, `CAST(Colour, 2)` and `TYPE Shade AS Colour` take it.
  Its values are `INTEGER`s; whatever a number goes into, it goes into
  (`c = 7`; `c = 2.7` is 3), and arithmetic on one gives an `INTEGER`.
  `VAR v = red` is of the `ENUM`. A `BYREF` `ENUM` parameter takes an
  `INTEGER` variable, or one of another `ENUM`, as an `INTEGER` one does.
- Among overloads, an `ENUM` parameter takes only its `ENUM`'s values
  (not even an `INTEGER`), and another number parameter takes the `ENUM`
  as an `INTEGER`, less well than an `INTEGER` itself; `SUB p (x AS
  Colour)` and `SUB p (x AS INTEGER)` are two overloads. A non-member
  `OPERATOR` may take an `ENUM` instead of a record; it is called when it
  fits, else the operator works on the numbers.
- The `ENUM`'s name is its own below it, as a `TYPE`'s with `STATIC`
  members is: a `DIM`, `CONST`, `VAR`, `SUB`, `FUNCTION` or `FOR`
  counter of the name is `?EXPECTED PERIOD ('.') ERROR`; a parameter or
  label may have it. A nameless `ENUM` only lends its elements' names.
  `ALIAS "name"` after the name changes nothing here.
- Like a `TYPE`, an `ENUM` may stand in a block or procedure, seen only
  there, but not between `SELECT CASE` and its first `CASE`, nor at
  READY. Its elements are seen from where it stands on; the `ENUM` as a
  type, like a `TYPE`, also above. An element may be named as a keyword
  FreeBASIC does not reserve (`print`), but not in a block or procedure
  (`?DUPLICATED DEFINITION ERROR`); only `Enum.name` names it.
- An `ENUM` without elements is `?AN ENUM, TYPE OR UNION CANNOT BE EMPTY
  ERROR`; one not ended `?EXPECTED 'END ENUM' ERROR`; `END ENUM` outside
  one `?ILLEGAL 'END' ERROR`.
- An `ENUM` may stand inside a `TYPE`, among its fields; it and its
  elements are the `TYPE`'s: `Type.Enum` is the type (`DIM s AS
  Shape.Kind`), `Type.Enum.name` and, unless the `ENUM` is `EXPLICIT`,
  `Type.name` and `record.name` an element (`?UNDEFINED SYMBOL ERROR` for
  a name the `TYPE` lacks). Inside the `TYPE` and its member procedures,
  and those of a `TYPE` extending it, the `ENUM` and its elements are
  named alone, after the `TYPE`'s own members; outside, not. A field may
  share an element's name, not the `ENUM`'s (`?DUPLICATED DEFINITION
  ERROR`), and an `ENUM` is no field: a `TYPE` with nothing else is
  empty.

### Operators

From highest to lowest precedence:

| Operators | Meaning |
|---|---|
| `-` `+` (unary), `NOT` | negation; `NOT` works on the bits |
| `^` | power |
| `*` `/` | multiply, divide |
| `\` | integer division (rounds towards zero) |
| `MOD` | remainder |
| `SHL` `SHR` | shift the bits left, right |
| `+` `-` | add, subtract; `+` also joins two strings |
| `&` | joins strings, turning numbers into text |
| `=` `<>` `<` `>` `<=` `>=` | compare numbers or strings |
| `AND` | |
| `OR` | |
| `XOR` `EQV` `IMP` | |
| `ANDALSO` `ORELSE` | |

As in FreeBASIC, `-` and `+` in front apply to a power (`-2 ^ 2` is
`-(2 ^ 2)`, `2 ^ -1 ^ 2` is `2 ^ -(1 ^ 2)`), and `NOT` to a comparison
(`NOT a = b` is `NOT (a = b)`, and `1 + NOT 0` is `1 + (NOT 0)`).

Comparisons give `-1` for true and `0` for false, and anything that is not
`0` counts as true. `NOT`, `AND`, `OR`, `XOR`, `EQV` and `IMP` work on the
bits of whole numbers, so they serve both as logic and for masks:
`PEEK32($1000) AND $FF`. `SHL` and `SHR` count the bits modulo 64;
`SHR` keeps the sign of a signed number. What type an operator works on
is said under "Types".
`ANDALSO` and `ORELSE` give `-1` or `0`, and work out their right side
only if the left one does not settle it.

Assignment is `x = 5`. Every operator from `^` to `ORELSE` but the
comparisons makes a compound assignment with `=` after it: `x += 1`,
`x MOD= 3`, `x SHL= 1`, `s &= "!"`, as `x = x + 1` and so on. As in
FreeBASIC, `=>` may stand for that `=`, here and wherever a starting
value is given (`x => 5`, `x +=> 1`, `DIM n AS INTEGER => 4`, `FOR i =>
1 TO 3`); it is never a comparison. The target may be written in
parentheses, `(x) = 5`, `(r).x = 1`, and `(r).show` calls a member
procedure. A `SUB` or `FUNCTION` named with one value in parentheses
before `=` is called with a comparison, as FreeBASIC reads it:
`p(1) = 1` calls `p` with `(1) = 1`, which is -1.

### Characters of a string

As in FreeBASIC, `s[i]` is the character at index `i` of a string, as
its code, a `UBYTE`. Counting starts at 0, and the index is rounded as
`CINT` rounds it. `s[i]` can be read and written: `s[0] = 65` makes the
first character `A`. A value written is cut down to a byte, as when it
is put into a `UBYTE` (`s[0] = 321` writes 65). `s[i] += 1` works out
`i` once.

```basic
DIM s AS STRING = "hello"
FOR i AS INTEGER = 0 TO LEN(s) - 1
    s[i] -= 32                     ' "HELLO"
NEXT
```

The string must be a variable, an element (`a(1)[0]`) or a field
(`r.s[1]`, `.s[0]` in `WITH`). It may be a `STRING * n` or a `ZSTRING
* n`, or a string `IIF` picks, which can only be read. `s[i]` can be
swapped with `SWAP`, filled by `READ`, and passed to a
`BYREF` parameter of a number type. A `CONST`, a `FUNCTION`'s value or
an operation has no characters to index, as in FreeBASIC (the errors
are in the table below).

The index runs from 0 to the string's length less 1. For a `STRING *
n` or a `ZSTRING * n` it runs to `n - 1`: places past the text read 0,
and writing one fills the gap with `CHR(0)`. Just past the end is the
`CHR(0)` that ends the string, as in FreeBASIC: it reads 0 and may be
written, which does not change the length. FreeBASIC does not check the
index, and further out it reads or writes whatever memory is there. Here
any other index is `?OUT OF BOUNDS ARRAY ACCESS ERROR`.

### Pointers

A pointer holds the address of a value in memory, as in FreeBASIC on a
64-bit machine: `DIM p AS INTEGER PTR` (or `POINTER`) is one to an
`INTEGER`, 8 bytes, a `UINTEGER` when printed or worked out with.
`ANY PTR` points to nothing known; `PTR PTR` to a pointer. `CONST
INTEGER PTR` points to an `INTEGER` that cannot be changed through it
(`?CANNOT MODIFY A CONSTANT ERROR`).

| Written | Gives |
|---|---|
| `@x`, `VARPTR(x)` | the address of a variable, an element, a field, or what a pointer points to; of a `ZSTRING * n` a `ZSTRING PTR` |
| `STRPTR(s)`, `SADD(s)` | the address of a string's text, a `ZSTRING PTR`; 0 for an empty `STRING` |
| `@"text"` | the address of a string in quotes' text, a `ZSTRING PTR` (also `VARPTR`, `STRPTR`, `SADD`) |
| `*p` | what `p` points to: read, written, passed `BYREF`, as a variable is |
| `p->x`, `p->show()` | a field or member procedure of the record `p` points to: `(*p).x` |
| `p[i]` | what lies `i` values further on: `*(p + i)` |
| `p + n`, `p - n`, `p += n` | `p` moved by `n` of what it points to (an `ANY PTR` by bytes) |
| `p - q` | how many values lie between two pointers of one type, an `INTEGER` |
| `CAST(T PTR, n)` | another pointer, or a whole number of 64 bits (`INTEGER`, `UINTEGER`, `LONGINT`, `ULONGINT`) or a constant 0, as a pointer to `T` |
| `CPTR(T PTR, n)` | the same as `CAST`; what does not convert is `?EXPECTED POINTER ERROR` |

```basic
DIM a(3) AS SHORT = {1, 2, 3, 4}
DIM s AS SHORT PTR = @a(0)
PRINT s[2]; *(s + 3); (s + 3) - s     ' 3 4 3
DIM z AS STRING = "hello"
DIM zp AS ZSTRING PTR = STRPTR(z)
PRINT *zp; zp[1]                      ' helloello
```

A `ZSTRING PTR` points to text ended by a 0 byte: `*zp` is the text up
to it, `zp[i]` the text from `i` on (`(*zp)[i]` is a character's
code). Writing `*zp = "text"` puts the text and the 0 after it there.
Where `*zp` or `zp[i]` meets a number, it is its first character's
code, a `UBYTE`, as in FreeBASIC: `zp[0] = 65` puts in an "A" (a number
is rounded and wrapped as for a `UBYTE`), `zp[i] -= 32`, `zp[i] <> 0`,
`n = zp[1]` and `ABS(*zp)` (the math functions) work with codes; with a
string, `zp[1] + "x"` or `zp[1] & "!"`, it is still the text. It is not
passed to a number parameter (`?TYPE MISMATCH ERROR`, as in fbc): among
overloads it fits one as a `UBYTE` would, so `HEX(*zp)` or a call of the
program's overloads taking numbers chooses one and stops there with
`?TYPE MISMATCH ERROR`; a `STRING` parameter fits it better.

A `ZSTRING PTR` parameter (`BYVAL z AS ZSTRING PTR`, also `CONST`, also
`BYREF`) takes a string too, as in FreeBASIC, and gets the address of its
text: a `STRING` variable's own, so the procedure may change it
(`z[0] = 65`), and 0 for an empty one; a `STRING * n`'s or `ZSTRING *
n`'s characters; a string in quotes' (`""` too, not 0); of any other
string (`s + "x"`, a `FUNCTION`'s result, a `CONST`) a copy's, which the
call may use but not keep. Among overloads it fits almost fully, as in
fbc: a `STRING` parameter fits a `STRING` better, a `ZSTRING PTR` one a
string in quotes or a `ZSTRING * n` better. Other pointer parameters
(`UBYTE PTR`, `ANY PTR`) take no string (`?TYPE MISMATCH ERROR`), nor
does a `ZSTRING PTR` variable (`DIM p AS ZSTRING PTR = s` is `?INVALID
DATA TYPES ERROR`, `p = s` `?INVALID ASSIGNMENT/CONVERSION ERROR`).

Pointers compare with each other and with numbers. A pointer of one type
may be given another's value, or a number's, as fbc allows with a
warning. `p + q`, `n - p`, `p * 2` or `p - q` of different types are
`?TYPE MISMATCH ERROR`, `*n` of a number `?EXPECTED POINTER ERROR`, `*p`
of an `ANY PTR` `?INCOMPLETE TYPE ERROR` and `@` of anything but a
place or a string in quotes `?INVALID DATA TYPES ERROR`, as in FreeBASIC. `SIZEOF(*zp)` of a
`ZSTRING PTR` is 1, a character's.

FreeBASIC does not check what a pointer reaches: past what it points
into, or after that is gone, it reads or writes whatever memory is
there. Here every read and write through a pointer is checked first: a
pointer of 0 is `?NULL POINTER ACCESS ERROR` (FreeBASIC's with `-exx`),
any address outside memory the program owns `?ILLEGAL ADDRESS ERROR`:
past the end of an array or a variable, into an array `REDIM` moved or
`ERASE` freed, a string's old text after it changed, or a variable of a
call that has returned. A reference or `BYREF` parameter into memory
given back is the same error where it is used. Both can be caught with
`ON ERROR`. Working out an address reads nothing: `@p->x` of a pointer
of 0 is the field's offset, which is how `OFFSETOF` works.

A pointer may write any bytes over a `STRING`'s or an array's
descriptor, or over the start of a record that knows its `TYPE`. Where
FreeBASIC would then follow whatever those bytes say, here a `STRING`
whose descriptor is no longer one reads as `""`, such an array as one
not sized yet, and such a record as of the `TYPE` of its place.

### Memory the program takes

A program can take memory of its own, as in FreeBASIC, and reach it
through pointers:

| Written | Does |
|---|---|
| `ALLOCATE(n)` | takes n bytes, an `ANY PTR` to them |
| `CALLOCATE(count[, size])` | takes count times size bytes (size 1 if left out) |
| `REALLOCATE(p, n)` | takes n bytes, with as much of what `p` held as fits, and gives `p` back; `p` of 0 is `ALLOCATE`, n of 0 gives `p` back and is 0 |
| `DEALLOCATE p` | gives the memory back; `p` of 0 does nothing |
| `CLEAR(memory, [value], bytes)` | sets the bytes from `memory` on to the value (its lowest 8 bits, 0 if left out) and gives their address: `memory` is a variable, element, field or `*p` of any type, or a number that is the address; checked as a pointer's reach is |
| `NEW type` | a value of the type, made as a variable without a starting value is (a record by its constructor without arguments); a pointer to it |
| `NEW type(values)` | made from its starting value: a constructor's arguments or the fields' values for a record (`TYPE<type>(values)`), one value for any other type |
| `NEW type[count]` | count values, each made; `{ANY}` after it leaves the memory as it is |
| `NEW(address) type...` | the value(s) made at an address of memory the program has, which is not taken |
| `DELETE p` | the value `p` points to destroyed (a record's destructor runs; the record's own `TYPE`'s, if its destructor is `VIRTUAL`), then the memory given back |
| `DELETE[] p` | every value `NEW type[count]` made there destroyed, the last first, then the memory |

```basic
TYPE node
    v AS INTEGER
    nxt AS node PTR
END TYPE
DIM head AS node PTR
FOR i AS INTEGER = 1 TO 3
    DIM n AS node PTR = NEW node
    n->v = i: n->nxt = head: head = n
NEXT
WHILE head
    PRINT head->v;                 ' 3 2 1
    DIM n AS node PTR = head->nxt
    DELETE head
    head = n
WEND
```

The memory is cleared to zeros (fbc's `ALLOCATE` leaves what was there).
Asking for more than there is gives a pointer of 0, as in FreeBASIC, not
an error; so does `NEW type[count]` with a count below 0. `DEALLOCATE`,
`REALLOCATE` or `DELETE` of anything but such memory, or of memory given
back already, is `?ILLEGAL ADDRESS ERROR`, as is reaching it after that.
What a program does not give back goes when it ends, the strings in it
with it; what a line at `READY.` takes stays until `CLR` or `NEW`.

`NEW` of a `STRING * n` or `ZSTRING * n` is `?THE NEW OPERATOR CANNOT BE
USED WITH FIXED-LENGTH STRINGS ERROR`, starting values after `NEW
type[count]` other than `{ANY}` `?THE NEW[] OPERATOR ONLY SUPPORTS THE {
ANY } INITIALIZATION ERROR`, `NEW type[count]` of a `TYPE` with
constructors but none without arguments `?TYPE OR CLASS HAS NO DEFAULT
CONSTRUCTOR ERROR`, and `DELETE` of anything but a pointer `?EXPECTED
POINTER ERROR`, as in FreeBASIC.

### Procedure pointers

A variable, field, parameter or `FUNCTION` result may hold a SUB or
FUNCTION to call, as in FreeBASIC:

| Written | Is |
|---|---|
| `AS SUB(parameters)` | a pointer to a SUB that takes those parameters |
| `AS FUNCTION(parameters) AS type` | a pointer to a FUNCTION that takes them and gives the type |
| `@name`, `PROCPTR(name)` | the address of a SUB or FUNCTION (`Type.name` for a member procedure) |
| `PROCPTR(name, SUB(...))` | the address of the procedure of the name with exactly that type (or a type's name given by `TYPE name AS SUB(...)`) |
| `PROCPTR(name, ANY)`, `PROCPTR(name, )` | the same as `PROCPTR(name)` |
| `PROCPTR(Type.name, VIRTUAL)` | the slot of a member procedure in its `TYPE`'s table of virtual procedures, an `INTEGER` (see below) |
| `p(arguments)` | a call through `p`; `p()` with none |

The parameters are written as a SUB's are, but may leave out their names
(`SUB(AS INTEGER)`); a value one has is passed for an argument left out,
the pointer type's (not the procedure's). Arguments are checked against
the pointer's type as a call's against a procedure. A FUNCTION's result
may have fields after it (`make(3).x`), and a call may follow any value
that is a procedure pointer: an element, `arr(1)(4)`; a FUNCTION's
result, `pick()(6)`; `PROCPTR(f)(2)`; or `(*p)(x)` for a pointer to
one. `TYPE name AS FUNCTION(...) AS type` gives the type a name. Of
procedures of one name (`OVERLOAD`), `@name` is the one alike to the
pointer it is given to, and else the one declared first.
`PROCPTR(name, type)` picks one by the type written in it: its own
parameters (without `this`), how each is passed, and the result must
all be the type's, also where no other procedure overloads it
(`?NO MATCHING OVERLOADED FUNCTION ERROR` else). A type that is no
procedure pointer's is `?INVALID DATA TYPES ERROR`.

`@Type.name` of a member procedure that is not `STATIC` points to it as
FreeBASIC types it: its first parameter is `BYREF AS Type` (`BYREF AS
CONST Type` for a `CONST` one), the record a call passes as `this`, and
its own parameters follow. In one of the `TYPE`'s member procedures,
`@name` alone is the same. A call through it runs that procedure even
if it is `VIRTUAL`. `@r.name` of a record is the call `r.name()`, as in
FreeBASIC.

```basic
TYPE Counter
    n AS INTEGER
    DECLARE SUB add(BYVAL k AS INTEGER)
END TYPE
SUB Counter.add(BYVAL k AS INTEGER)
    n += k
END SUB
DIM c AS Counter
DIM bump AS SUB(BYREF AS Counter, BYVAL AS INTEGER) = @Counter.add
bump(c, 5): bump(c, 2)
PRINT c.n                                       ' 7
```

```basic
FUNCTION up(a AS INTEGER, b AS INTEGER) AS INTEGER
    RETURN a > b
END FUNCTION
SUB sortby(list() AS INTEGER, BYVAL wrong AS FUNCTION(a AS INTEGER, b AS INTEGER) AS INTEGER)
    FOR i AS INTEGER = LBOUND(list) TO UBOUND(list) - 1
        FOR j AS INTEGER = i + 1 TO UBOUND(list)
            IF wrong(list(i), list(j)) THEN SWAP list(i), list(j)
        NEXT
    NEXT
END SUB
DIM a(4) AS INTEGER = {3, 1, 4, 1, 5}
sortby a(), @up
FOR i AS INTEGER = 0 TO 4: PRINT a(i);: NEXT    ' 1 1 3 4 5
```

A procedure pointer compares with others and with 0, but has no
arithmetic (`p + 1`, `*p`: `?TYPE MISMATCH ERROR`). A call through one
that is 0 is `?NULL POINTER ACCESS ERROR`. One that holds anything but
a procedure whose address the program took, or a procedure of another
type (given through an `ANY PTR`, or `@name` of one that is not alike,
which fbc only warns of), is `?ILLEGAL ADDRESS ERROR` where fbc's call
goes astray. The address of an `ABSTRACT` member procedure is 0.

A record of a `TYPE` that extends `OBJECT` starts with a pointer to its
`TYPE`'s table of virtual procedures, laid out as fbc's: 8 bytes for
each slot, with two before the first (0, and what names the `TYPE`).
Each `VIRTUAL` or `ABSTRACT` member procedure that overrides none gets
the next slot, counted from 0 through the bases first; one that
overrides another takes its slot. A slot holds the address of the
procedure the `TYPE` runs for it, its own or a base's (0 for an
`ABSTRACT` one). `PROCPTR(Type.name, VIRTUAL)` is the slot, a constant;
-1 for a member procedure written without `VIRTUAL` or `ABSTRACT`, also
one that overrides (as fbc gives it). As in the FreeBASIC manual's
examples, a program may call through the table; the record passed as
`this` must be of the procedure's `TYPE` (`?ILLEGAL ADDRESS ERROR`
else). A `VIRTUAL` member procedure declared but never written is
`?UNDEFINED REFERENCE ERROR`, where fbc's linker fails.

```basic
TYPE Shape EXTENDS OBJECT
    DECLARE ABSTRACT FUNCTION area() AS DOUBLE
END TYPE
TYPE Square EXTENDS Shape
    side AS DOUBLE
    DECLARE FUNCTION area() AS DOUBLE OVERRIDE
END TYPE
FUNCTION Square.area() AS DOUBLE
    RETURN side * side
END FUNCTION
DIM q AS Square
q.side = 3
DIM s AS Shape PTR = @q
DIM table AS ANY PTR PTR = *CPTR(ANY PTR PTR PTR, s)
PRINT PROCPTR(Shape.area, VIRTUAL)                     ' 0
PRINT CPTR(FUNCTION(BYREF AS Shape) AS DOUBLE, table[0])(*s)   ' 9
```

## Control flow

```basic
IF a > b THEN PRINT "A"                    ' one line
IF a > b THEN PRINT "A" ELSE PRINT "B"

IF score > high THEN                       ' a block
    high = score
ELSEIF score = high THEN
    PRINT "TIE"
ELSE
    PRINT "TRY AGAIN"
END IF

SELECT CASE key
    CASE "Q", "q"
        running = 0
    CASE "0" TO "9"
        digit = VAL(key)
    CASE IS < " "
        ' a control key
    CASE ELSE
        PRINT key;
END SELECT

FOR i = 10 TO 1 STEP -1
    PRINT i
NEXT

DO WHILE lives > 0        ' or DO UNTIL ..., or the test at the end:
    play                  ' DO ... LOOP WHILE / LOOP UNTIL, or neither
LOOP

WHILE INKEY = ""
WEND
```

- `EXIT FOR`, `EXIT DO`, `EXIT WHILE`, `EXIT SUB`, `EXIT FUNCTION` leave
  the innermost block of that kind.
- `CONTINUE FOR`, `CONTINUE DO`, `CONTINUE WHILE` go on with the next
  round.
- A name and `:` at the start of a line is a label, but calls a `SUB` or
  `FUNCTION` of that name declared above it, as in FreeBASIC (`p: PRINT
  1` calls `p`, then prints).
- `GOTO label` jumps to `label:` on a line of its own, in the same `SUB`,
  `FUNCTION` or main program. As in FreeBASIC it may leave blocks and
  jump into one (`IF`, `ELSEIF`, `ELSE`, `CASE`, `FOR`, `DO`, `WHILE`,
  `WITH`, `SCOPE`), which runs from the label as if it got there itself:
  what starts the block is skipped (a `FOR` keeps its variable and works
  out only its end and step, a loop does its first round untested, an
  `IF` or `SELECT` its part with the label), then the block goes on as
  usual (the next round, or past `END IF`). A `GOTO` may not skip the
  declaration of a local `STRING`, array or record with a constructor
  whose scope holds the label (a `DIM` before the label in a block it
  jumps into, or between the `GOTO` and a label after it): `?BRANCH
  CROSSING LOCAL ARRAY, VAR-LEN STRING OR OBJECT DEFINITION ERROR` on the
  `GOTO`'s line, reported, as by fbc, when the check reaches the
  procedure's `END SUB` or `END FUNCTION`, or for the main program after
  everything else. There is no `GOSUB` (`?ONLY VALID IN -LANG FBLITE OR
  QB ERROR`, as in fbc): use a `SUB`. As in fbc, a label a procedure
  lacks is `?UNDEFINED LABEL ERROR` (without a line) when the check
  reaches its `END SUB` or `END FUNCTION`, or `?BRANCHING TO OTHER
  FUNCTIONS OR TO MODULE-LEVEL ERROR` on the `GOTO`'s line for one of the
  main program's above it; in the main program a `GOTO` to a label it
  lacks (a variable's or procedure's name is none, nor is `left:`, which
  calls `LEFT`) is that error after everything else. `RESTORE` to a
  missing label is `?UNDEFINED LABEL ERROR`, last of all.
- `ON n GOTO first, second, third` jumps to the `n`th label (`n` rounded,
  half to even); for `n` below 1 or past the last label it goes on with
  the next statement. Its labels may be in blocks, as a `GOTO`'s may, but
  are not checked for skipped declarations, as in fbc; a missing one is
  `?UNDEFINED LABEL ERROR`, without a line.
- A `FOR` loop's variable must be declared, like any other, before or in
  the loop: `FOR i AS INTEGER = 1 TO 10`. `NEXT` may name it; `NEXT j, i`
  also ends the loop around (`?FOR/NEXT VARIABLE NAME MISMATCH ERROR` for
  another name). A record variable runs the loop by its `TYPE`'s
  operators (see Objects).
- `END` ends the program. `END code` gives FreeBASIC's exit code, a
  number: it is worked out (`END f()` calls `f`), but SIXTYFOUR OS has no
  use for it. `STOP` and `SYSTEM` do the same, with or without a code
  (`STOP 1`, `SYSTEM(1)`), as in FreeBASIC, where they are run-time
  procedures: their names cannot be variables (`DIM stop` is
  `?DUPLICATED DEFINITION ERROR`), a string code is `?TYPE MISMATCH
  ERROR` and two codes `?ARGUMENT COUNT MISMATCH ERROR`.

## SUBs and FUNCTIONs

```basic
SUB box (x AS DOUBLE, y AS DOUBLE, w AS DOUBLE, h AS DOUBLE)
    LINE (x, y)-(x + w, y + h), , B
END SUB

FUNCTION max (a AS DOUBLE, b AS DOUBLE) AS DOUBLE
    IF a > b THEN RETURN a
    RETURN b
END FUNCTION

box 10, 10, 100, 50
PRINT max(3, 7)
```

- Parameters and results have types. A `SUB` is called by its name and
  arguments, with or without parentheses; a `FUNCTION` is used in an
  expression. Arguments are worked out the last first, as in FreeBASIC:
  `box f(1), f(2)` calls `f(2)` before `f(1)`.
- They may be written anywhere in the file, before or after their use.
  A `DECLARE SUB name(parameters)` or `DECLARE FUNCTION name(parameters)
  AS type` in the program itself (outside every block) may announce one;
  the definition must then match, as in FreeBASIC. A `DECLARE`'s
  parameters may omit their names (`DECLARE SUB f(BYVAL AS LONG, () AS
  INTEGER)`); the definition's may not (`?ILLEGAL SPECIFICATION ERROR`).
  One declared but never written cannot be called (`?UNDEFINED REFERENCE
  ERROR`). A `TYPE`'s member procedures are declared in it (see
  "Records").
- A `FUNCTION` gives its result with `RETURN value`, which also leaves it.
  `FUNCTION = value`, or its name, `max = value`, sets the result and
  stays.
- **Numbers are passed by value**: a `SUB` cannot change the caller's
  variable unless the parameter is `BYREF`: `SUB trade (BYREF a AS
  DOUBLE, BYREF b AS DOUBLE)`. A variable given to a `BYREF` number
  parameter is of its type, or a whole number or `BOOLEAN` of its size (a
  `LONGINT` or `UINTEGER` for an `INTEGER`, a `BYTE` for a `BOOLEAN`);
  any other is `?TYPE MISMATCH ERROR`, as in fbc, even in parentheses.
  **Strings and records are passed by reference** unless the parameter
  is `BYVAL`. Arrays are always passed by reference and take neither
  word: `SUB total (list() AS DOUBLE)`.
- **Variables declared inside a `SUB` or `FUNCTION` are its own**, new
  each call. It sees the main program's variables only if declared `DIM
  SHARED`. `STATIC count AS DOUBLE` keeps a variable's value between
  calls. In a procedure written `STATIC` after its parameters (and result
  type), `SUB tally () STATIC`, every variable does: its `DIM`s, `VAR`s
  and the arrays its `REDIM`s declare start the first time only, as in
  FreeBASIC. A `STATIC` variable starts before the program runs, so its
  starting value must be a constant (`?EXPECTED CONSTANT ERROR`), and a
  `STRING` has none (`?VAR-LEN STRINGS CANNOT BE INITIALIZED ERROR`; a
  `STRING * n` may).
- Between a procedure's name and its parameters may come, in this order,
  a calling convention (`CDECL`, `STDCALL` or `PASCAL`), `OVERLOAD`, in a
  `DECLARE` `LIB "name"` (the library to link with: a program links with
  nothing; an empty name is `?LIB NAME STRING IS EMPTY ERROR`, anything
  but a string literal `?SYNTAX ERROR`), and `ALIAS "name"`; after them,
  `EXPORT`. They change nothing here, but are checked as fbc does: a
  definition's `ALIAS` and convention, if given, must be its
  `DECLARE`'s (`?ALIAS NAME HERE DOES NOT MATCH ALIAS GIVEN IN DECLARE
  PROTOTYPE ERROR`, `?CALLING CONVENTION DOES NOT MATCH DECLARE PROTOTYPE
  ERROR`; a `DECLARE` without one is `STDCALL`, fbc's 64-bit Windows
  default).
- `SUB`s and `FUNCTION`s can call themselves (recursion).
- **A `SUB` written `CONSTRUCTOR` after its parameters runs before the
  program, one written `DESTRUCTOR` after it**, as in FreeBASIC:

  ```basic
  DIM SHARED note AS ZSTRING * 20
  SUB opening () CONSTRUCTOR
      note = "OPEN"
  END SUB
  SUB closing () DESTRUCTOR
      PRINT note; " CLOSED"
  END SUB
  PRINT note                            ' OPEN
  ```

  The constructors run once the `SHARED` and namespace variables are
  made. A priority after the word, a whole number from 101 to 65535,
  orders them: the lowest first, then those without; within one priority,
  or none, the last written runs first. The destructors run in reverse
  (those without a priority as written, then from the highest priority
  down) once the program ends: after its last statement, at `END`, or at
  an error, before it is shown; `STOP` (`CTRL+ESC`) skips them. A
  constructor that stops the program, by `END` or an error, stops the
  rest, and no destructor runs; a destructor that does stops those after
  it. Such a `SUB` may also be called as any other. It takes no
  parameters (`?ARGUMENT COUNT MISMATCH ERROR`); a `FUNCTION` or a
  non-`STATIC` member procedure cannot be one (`?SYNTAX ERROR`); a
  priority that is no such number is `?INVALID PRIORITY ATTRIBUTE
  ERROR`, `EXPORT` after it `?SYNTAX ERROR`; `STATIC` may follow it.
- **A parameter may have a value**, passed when a call leaves the
  argument out, as in FreeBASIC:

  ```basic
  SUB greet (who AS STRING = "WORLD", times AS INTEGER = 1)
      FOR i AS INTEGER = 1 TO times
          PRINT "HELLO, "; who
      NEXT
  END SUB
  greet: greet "YOU": greet , 3: greet "YOU",
  ```

  Any argument may be left out by its comma, or at the end; one without a
  value must be given (`?ARGUMENT COUNT MISMATCH ERROR`), even after one
  with a value. The value is worked out at every call, as a starting
  value of the parameter's type (`2.7` for an `INTEGER` passes 3, `"x"` is
  `?INVALID DATA TYPES ERROR`; a record's may be `(1, 2)`). It sees what
  the procedure's own line sees: `CONST`s, `DIM SHARED` variables
  declared before it, `SUB`s and `FUNCTION`s, and for a member procedure
  its `TYPE`'s `STATIC` fields and `CONST`s. Not the other parameters
  (`?VARIABLE NOT DECLARED ERROR`), the main program's own variables
  (`?LOCAL SYMBOLS CAN'T BE REFERENCED ERROR`) or a `TYPE`'s fields
  (`?ONLY STATIC MEMBERS CAN BE ACCESSED FROM STATIC FUNCTIONS AND
  PARAMETER INITIALIZERS ERROR`). A `BYREF` parameter whose value is a
  variable passes that variable. When a `DECLARE` announces the
  procedure, its values count, whatever the definition says. An array
  parameter takes none: `= ANY` says nothing, anything else is `?ILLEGAL
  SPECIFICATION ERROR`. Nor do a `PROPERTY`'s parameters or an
  `OPERATOR`'s operands (`?PARAMETER CANNOT BE OPTIONAL ERROR`; `LET`'s
  may, as in fbc). A constructor whose parameters all have values makes
  the records nothing else makes (`DIM r AS T`). Among overloads, an
  argument left out fits a parameter with a value as well as an argument
  of its type, and parameters past the last argument count for nothing:
  with `p (a AS INTEGER)` and `p (a AS INTEGER, b AS INTEGER = 1)`, `p 1`
  is `?AMBIGUOUS CALL TO OVERLOADED FUNCTION ERROR`. Only a call leaves
  arguments out: `a(, 1)` of an array is `?EXPECTED EXPRESSION ERROR`, as
  are most built-in functions' (`MID(, 1)`); FreeBASIC's run-time
  procedures say `?ARGUMENT COUNT MISMATCH ERROR` (`SPACE(, 1)`), or `?NO
  MATCHING OVERLOADED FUNCTION ERROR` for overloaded ones (`LEFT(, 2)`).
- **Several `SUB`s and `FUNCTION`s may share a name** if the first is
  written `OVERLOAD` after its name, as in FreeBASIC; the others need not
  repeat it, and `SUB`s and `FUNCTION`s mix:

  ```basic
  SUB show OVERLOAD (n AS INTEGER)
      PRINT "number"; n
  END SUB
  SUB show (s AS STRING)
      PRINT "text "; s
  END SUB
  show 5: show "five"
  ```

  Each must take other parameters: another count, or another type for
  one of them (an array for one that is not); how they are passed and
  what they give do not count. Without `OVERLOAD` on the first, or with
  the same parameters, a second one is `?DUPLICATED DEFINITION ERROR`. A
  call runs the best fit, chosen as among a `TYPE`'s member procedures
  (see "Records"): `?NO MATCHING OVERLOADED FUNCTION ERROR` if none fits,
  `?AMBIGUOUS CALL TO OVERLOADED FUNCTION ERROR` if two fit equally; two
  or more arguments beyond the most any takes are `?ARGUMENT COUNT
  MISMATCH ERROR`, as fbc stops reading there. A record parameter also
  takes a value one of its `TYPE`'s constructors takes alone (made into a
  record by it), or a record whose `TYPE` has a `CAST` to the parameter's
  (converted by it), less well than a value of its own type, as fbc ranks
  them; this holds without overloads too. The value is not converted by
  a second constructor to fit the first's parameter (`?TYPE MISMATCH
  ERROR`). A pointer parameter takes a pointer to the same type best; one
  to a `TYPE` extending its own, or to a whole number of the same size
  (`LONGINT PTR` for `INTEGER PTR`), less well; an `ANY PTR` on either
  side half; a constant 0 least. It takes no other number, and no other
  number parameter takes a pointer, as fbc ranks them. A `SUB` where a
  value is wanted is `?SYNTAX ERROR`, as in fbc. `DECLARE SUB name
  OVERLOAD (...)` may announce the first; `OVERLOAD` may also be written
  on member procedures, constructors and operators, which are overloaded
  without it.
- `PRIVATE` or `PUBLIC` may come before a `SUB`, `FUNCTION` or other
  procedure, and before `TYPE`, `DIM`, `REDIM`, `STATIC`, `VAR` and
  `CONST` in the program itself: in FreeBASIC it says whether other
  modules see the name, which a single program never shows. Inside a
  procedure or block it is `?ILLEGAL INSIDE FUNCTIONS ERROR` or `?ILLEGAL
  INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK ERROR`.

## Namespaces

`NAMESPACE name ... END NAMESPACE` gathers declarations under a name, as
in FreeBASIC:

```
NAMESPACE Shapes
    CONST sides = 4
    DIM count AS INTEGER
    TYPE Box
        w AS INTEGER
    END TYPE
    SUB add(b AS Box)
        count += 1                      ' its own members, named alone
    END SUB
END NAMESPACE

DIM b AS Shapes.Box
Shapes.add b
PRINT Shapes.count; Shapes.sides       '  1  4
```

- Outside it a member is `Space.name`: a variable, array, `CONST`,
  `TYPE` (`DIM b AS Space.Box`, `Space.Box(1)` for its constructor),
  `ENUM` (`Space.Enum.name`, and `Space.name` for an element of one not
  `EXPLICIT`), `SUB` or `FUNCTION` (`Space.add b`, `Space.f(2)`). Inside
  it and its procedures members are named alone, hiding anything of the
  name outside. A name the namespace lacks is `?UNDEFINED SYMBOL ERROR`;
  a namespace's name without a `.` after it `?EXPECTED PERIOD ('.')
  ERROR`.
- A namespace holds only declarations: `DIM`, `STATIC`, `VAR`, `CONST`,
  `TYPE`, `ENUM`, procedures, `DECLARE`, `USING` and other namespaces.
  Anything that runs, a label or `DATA` is `?ILLEGAL INSIDE A NAMESPACE
  BLOCK ERROR`. Its variables are made before the program starts, like
  `STATIC` ones, and seen in every procedure, like `SHARED` ones: a
  starting value must be known by then (`?EXPECTED CONSTANT ERROR`; a
  `STRING` may have none, `?VAR-LEN STRINGS CANNOT BE INITIALIZED
  ERROR`), and an array sized at run time is `?ILLEGAL INSIDE A
  NAMESPACE BLOCK ERROR`. `REDIM Space.list(n)` sizes a namespace's
  dynamic array from outside.
- A namespace stands in the program itself or in another namespace, not
  in a procedure (`?ILLEGAL INSIDE FUNCTIONS ERROR`), a block (`?ILLEGAL
  INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK ERROR`) or at READY. A
  second `NAMESPACE` of the same name adds to the first. `NAMESPACE A.B`
  is a namespace `B` inside `A`, named `A.B.name`. A nameless one keeps
  its members to itself. `ALIAS "name"` after the name changes nothing
  here. One not ended is `?EXPECTED 'END NAMESPACE' ERROR` where it
  starts; `END NAMESPACE` alone `?END NAMESPACE WITHOUT NAMESPACE ERROR`.
- A namespace's name is its own: anything so named above it is
  `?DUPLICATED DEFINITION ERROR` at the `NAMESPACE`, and a `DIM`,
  `CONST`, `TYPE` or procedure below it `?EXPECTED PERIOD ('.') ERROR`,
  as is a member named as its own namespace. A parameter of the name is
  `?DUPLICATED DEFINITION ERROR`, except in the namespace's own
  procedures. Only inside another namespace may the name be a keyword
  FreeBASIC does not reserve (`print`).
- A procedure the namespace declares (`DECLARE SUB p`) may be written
  outside it, `SUB Space.p`, and sees the namespace's members; one it
  does not declare is `?DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR
  CLASS ERROR`. A `TYPE`'s member procedures, constructors and `STATIC`
  fields may be written outside the namespace too: `SUB Space.Box.show`,
  `CONSTRUCTOR Space.Box`, `DIM Space.Box.total AS INTEGER`. A
  namespace's `OPERATOR` is found from anywhere, by its operands.
- `USING Space [, Other]` lets the namespaces' members be named alone
  where it stands and in what that holds: in the program itself from
  there on, in a `SUB` or block only there, in a namespace only in it. A
  name declared in the scope or around it, a local variable too, comes
  first; a member name two `USING`ed namespaces share is left to
  `Space.name` (`?AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE RESOLUTION
  REQUIRED ERROR` where used). The members include its `TYPE`s and their
  aliases, wherever a type is written (`USING FB` then `DIM p AS
  PUT_HEADER PTR`), and the elements of its `ENUM`s not `EXPLICIT`
  (`SC_ESCAPE`). A name that is no namespace, or one opened only below,
  is `?UNDEFINED SYMBOL ERROR`; one opened in an `#include`d file is
  opened where the file is included.
- `..name` is the program's own `name`, past a namespace's member or a
  `WITH` field of the name; so is `.name` outside a `WITH`. It reaches
  `CONST`s, procedures, `TYPE`s and `SHARED` variables: a program
  variable not `SHARED` is `?UNDEFINED SYMBOL ERROR`, as in FreeBASIC,
  which keeps those in the program's own code.
- A program's own `NAMESPACE SixtyFour` takes the name over from the
  system's (see "The SixtyFour namespace"): from there on
  `SixtyFour.name` is the program's.

### EXTERN variables

`EXTERN name AS type` declares a variable of the program, as in
FreeBASIC, where another module would define it: a `DIM`, `STATIC`,
`VAR` or `REDIM` of the name in the main program or a namespace, outside
any block, defines it, `SHARED` (seen in every procedure) and made by the
rules of `DIM SHARED`, its starting value known before the program runs.
Several names may follow (`EXTERN a AS INTEGER, b AS STRING`, or
`EXTERN AS INTEGER a, b`), with dimensions (`EXTERN t(1 TO 3) AS DOUBLE`,
`EXTERN d() AS INTEGER` for one `REDIM` sizes) and `ALIAS "name"` after
the name, which names it for the linker only. It stands where `DIM
SHARED` may.

```basic
EXTERN total AS INTEGER
SUB add (n AS INTEGER)
    total += n                 ' the program's, as if DIM SHARED
END SUB
DIM total AS INTEGER = 10
add 5
PRINT total                    ' 15
```

The definition must match: another kind of type, `CONST` or not, or a
`STRING * n` for a `STRING` is `?DUPLICATED DEFINITION ERROR`; another
`TYPE`, length or `BYREF` `?TYPE MISMATCH ERROR`; an array and not one,
or another number of dimensions, `?WRONG NUMBER OF DIMENSIONS ERROR`;
other bounds `?ARRAY BOUNDARIES DO NOT MATCH THE ORIGINAL EXTERN
DECLARATION ERROR`; fixed bounds for one a `REDIM` sizes, or the other
way round, `?EXPECTED VAR-LEN ARRAY ERROR`. The same `EXTERN` twice is
allowed; one after the variable's `DIM` is `?DUPLICATED DEFINITION
ERROR`. A starting value in it is `?EXTERN OR COMMON VARIABLES CANNOT BE
INITIALIZED ERROR`, no `AS type` `?DEFAULT TYPES ...`. A variable used
but never defined is `?UNDEFINED REFERENCE ERROR`, as fbc's linker
reports it; only `LBOUND` and `UBOUND` of one with fixed bounds work
without it.

### EXTERN blocks

`EXTERN "C" ... END EXTERN` holds declarations as FreeBASIC names them
for code written in C (`"C"`), C++ (`"C++"`), for Windows (`"Windows"`,
`"Windows-MS"`) or for its run-time library (`"rtlib"`), the kind in any
letters; `LIB "name"` after it names a library to link with. A single
program links with nothing, so the declarations stand as if written
without the block. It holds what a namespace may hold, and other
`EXTERN` blocks (a statement that runs, a label or `DATA` is `?ILLEGAL
INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK ERROR`), and stands where a
namespace may: in the program itself or in a namespace, not in a
procedure, a block or at READY. Another kind is `?SYNTAX ERROR`; not
ended, the block is `?EXPECTED 'END EXTERN' ERROR`, where it starts;
`END EXTERN` alone `?END EXTERN WITHOUT EXTERN ERROR`.

## The screen

Text and graphics work on the screen memory described in
[memory-map.md](memory-map.md): every statement below is a convenient way
to write it, and `PEEK` and `POKE` reach the same memory directly.

There is **one text mode** and **any number of graphics modes**, as in
FreeBASIC:

- **Text mode** (`SCREEN 0`) is what `READY.` shows: about 45 rows,
  depending on the screen, each character with its own colours.
- **A graphics mode** has the size and depth the program asks for: up to
  4096 by 4096 pixels, at 8 bits (256 colours from a palette), 16 or 32
  bits. The kernel scales it to fill the screen, by a whole factor where
  it fits (`SCREEN 13`, 320×200, shows three times as large on a
  1280×800 screen), with the border around it.

`PRINT`, `INPUT`, `LOCATE`, `COLOR` and `CLS` work in graphics modes too:
characters are drawn into the picture with the 8×8 font, so the text grid is
the size in pixels divided by 8 (40×25 in `SCREEN 13`). Text mode and the
graphics screen each keep their contents and their cursor while the other
is shown.

**Colours** are, in text mode and in 16- and 32-bit graphics, `&HRRGGBB`
numbers, any of 16 million: `RGB(r, g, b)` builds one from 0-255 parts. As
in FreeBASIC, `RGB` and `RGBA(r, g, b, a)` are macros: each part is cut to
0-255 (`CUBYTE`), and the result is a `ULONG` `&HAARRGGBB`, `RGB`'s alpha
byte `&HFF` (`RGB(1, 2, 3)` is `4278256131`). The names are FreeBASIC's
macros (see [The preprocessor](#the-preprocessor)), so a variable, `SUB`
or `FUNCTION` named `RGB` is `?DUPLICATED DEFINITION ERROR` (with
parentheses and the wrong number of values, `?ARGUMENT COUNT MISMATCH
ERROR`), unless `#undef RGB` took the macro away. A 32-bit graphics screen keeps the
alpha byte as fbc's does: it starts as `&HFF000000`, `COLOR` and `PSET`
store the colour as given, and `POINT` gives all 32 bits; the screen
shows only the `RRGGBB`. At 16 bits `POINT` has no alpha byte. In 8-bit
graphics colours are palette numbers, 0-255 (a larger number is cut to
its low byte); the palette starts as FreeBASIC's (the VGA's) and
`PALETTE` changes it. No colour is an error. In text mode the numbers
0-15 are the palette's first 16 colours, so FreeBASIC's `COLOR 14, 1`
(yellow on blue) works; anything above 15 is an RGB colour.

| Statement | Does |
|---|---|
| `SCREEN 0` | shows text mode |
| `SCREEN mode [, depth [, pages [, flags [, rate]]]]` | opens a FreeBASIC graphics mode, from the table below, at 8 bits unless `depth` (8, 16 or 32) says otherwise. `pages` is how many pages it has (see "Pages" below): left out, or 0 and less, as many as FreeBASIC's mode has (8 for `SCREEN 1` and `7`, 4 for `8`, 2 for `9`, 1 for the others). `flags` and `rate` are worked out and change nothing: the screen is no window (FreeBASIC's `GFX_NULL` and other flags), and it shows 60 times a second |
| `SCREENRES width, height [, depth [, pages [, flags [, rate]]]]` | opens a graphics mode of any size, at 8 bits unless `depth` says otherwise, with one page unless `pages` says otherwise (up to 256, as long as they fit in the bitmap's 256 MB); the rest as for `SCREEN` |
| `PALETTE index, colour` / `PALETTE index, r, g, b` | changes one colour of the 8-bit palette: `colour` as in FreeBASIC, `&HBBGGRR` with each part 0-63; `r`, `g`, `b` 0-255. `PALETTE` alone puts the default back |
| `PRINT a; b, c` | prints: `;` joins, `,` jumps to the next 14-column zone, a final `;` or `,` keeps the line open. Numbers get a space in front when they are not negative (where the sign would go), as in FreeBASIC. `?` is short for `PRINT`; `SPC`, `TAB` and `USING` are below |
| `WIDTH` | see below: the screen keeps its size |
| `CLS [mode]` | clears the screen shown to the background colour; typed at READY., it leaves the screen clear (no READY. after it). As in FreeBASIC, after `VIEW PRINT` (see "Views and windows") `CLS` and `CLS 2` clear only its rows, and the cursor goes to the start of its top row. In text mode `CLS 1` does nothing and any other mode clears the whole screen. In a graphics mode `mode` 0 clears all of it, the cursor going to `VIEW PRINT`'s top row; 2 clears the text's rows (all of them without `VIEW PRINT`); any other only the view's pixels, which `CLS` without a mode does too after `VIEW` set a view (the text and the cursor then stay). Unless `mode` is 2, the last point (for `STEP` and `LINE -(x, y)`) moves to the middle of the view |
| `LOCATE row, col, cursor` | moves the cursor (from 1); either may be left out (or 0: stays). As in FreeBASIC, a place off the screen, or a row outside `VIEW PRINT`'s, does nothing, and is no error. `cursor` 0 hides the cursor in text mode, 1 shows it again (a program's end shows it too); FreeBASIC's fourth and fifth numbers, the cursor's shape, change nothing. As a function, `LOCATE(...)` gives where the cursor is then: column + row * 256, plus `&H10000` if the cursor showed before; in a graphics mode column + row * 256 + `&H101` |
| `COLOR fg, bg` | text colours; `COLOR fg` keeps the background. In graphics modes `fg` is also the drawing colour |
| `PSET [image,] (x, y), colour` | sets a pixel; the colour may be left out (the `COLOR` colour). Only in a graphics mode |
| `PRESET [image,] (x, y), colour` | the same, but a colour left out is the background colour |
| `LINE [image,] (x1, y1)-(x2, y2), colour, B, style` | a line; `B` makes it a box, `BF` a filled box. Without `(x1, y1)` it starts where the last drawing ended. `style`, a 16-bit pattern, draws a line or box's outline dotted or dashed: its top bit is for the first pixel, each pixel takes the next, and after 16 it starts over (`&HF0F0`: 4 drawn, 4 left alone); a box's pattern runs on along its bottom edge, its top edge, then its right and left edges, as in FreeBASIC. Any part may be left out, with its comma: `LINE -(9, 9), , , &HAAAA` |
| `CIRCLE [image,] (x, y), radius, colour, start, end, aspect, F` | an ellipse around `(x, y)`; `F` fills it. `aspect` is its height over its width: above 1 the width is `radius / aspect`, otherwise the height is `radius * aspect`. Left out (or 0) it is 1 after `SCREENRES`, and after `SCREEN` what makes a circle round on a 4:3 screen (`SCREEN 13`: 0.83), as in FreeBASIC. `start` and `end`, angles in radians (0 to the right, counter-clockwise), draw an arc between them instead, which is never filled; a negative angle also draws a line from the centre to that end of the arc, for a pie slice. Any part after the radius may be left out, with its comma: `CIRCLE (40, 30), 10, , , , 0.5`. A radius of 0 or less draws nothing; one above 131070, or an angle beyond ±65535, is `?ILLEGAL FUNCTION CALL ERROR`. The pixels are FreeBASIC's |
| `PAINT [image,] (x, y), colour, border` | fills the area around `(x, y)`: every pixel reached going left, right, up and down without crossing the `border` colour (left out: the fill colour) or the screen's edge. Nothing happens if `(x, y)` is off the screen or of the border colour. With a string in place of the colour, the area gets its pattern: 8 by 8 pixels, each as many bytes as a pixel has (1, 2 or 4), row by row, the pixel at column `x AND 7` of row `y AND 7`; a short string ends in 0 bytes. As in FreeBASIC, a pattern's border left out is `&HFFFF0000`, which at 8 bits is 0 |
| `DRAW [image,] commands` | moves a pen by the commands of a string, drawing as it goes: see below |
| `DRAW STRING (x, y), text, colour` | draws text with its top left corner at `(x, y)`: see "Drawing text" below |
| `GET (x1, y1)-(x2, y2), image` | copies a rectangle of the screen into an image: see "Images" below |
| `PUT (x, y), image, mode` | puts an image on the screen: see "Images" below |
| `IMAGEDESTROY image` | gives an image's memory back |
| `SixtyFour.Border(colour)` | the border around the screen (an RGB colour; SIXTYFOUR OS's own; `BORDER colour` at READY.) |
| `SCREENINFO w, h, depth, bpp, pitch, rate, driver` | puts the graphics mode's width, height, bits and bytes per pixel, bytes per row of `SCREENPTR`'s bitmap, the screen's refresh (60) and the driver's name (`"SIXTYFOUR"`) into the variables named, `driver` a `STRING`; any may be left out. 0 and `""` in text mode, but the rate |
| `SCREENLOCK`, `SCREENUNLOCK` | do nothing: the screen shows the bitmap's memory as it is, so drawing through `SCREENPTR` needs no lock (FreeBASIC programs call them around it) |

| Function | Gives |
|---|---|
| `POINT(x, y [, image])` | a pixel's colour (a palette number at 8 bits); -1 off the view or the image |
| `POINT(n)` | the last point: 0 and 1 its x and y as the view's pixels (`PMAP`'s 0 and 1), 2 and 3 as the program gave them; any other `n` 0. As in FreeBASIC the value is a `ULONG`: the whole part of the coordinate |
| `PMAP(coordinate, n)` | maps a coordinate between the window's and the view's pixels: see "Views and windows" |
| `IMAGECREATE(width, height, colour, depth)` | a new image, as an `ANY PTR`: see "Images" below |
| `IMAGEINFO(image, width, height, bpp, pitch, pixels, size)` | an image's facts: see "Images" below |
| `SCREENLIST(depth)`, `SCREENLIST()` | the real modes of the display (`SHOW DISPLAYS`) in a depth, one a call, as `width SHL 16 OR height`, smallest first: `SCREENLIST(32)` gives the first, `SCREENLIST()` the next, 0 after the last. A `SCREENRES` of another size works too: its bitmap is drawn scaled into the screen |
| `SCREENPTR` | an `ANY PTR` to the bitmap shown, its top row's first byte: a pixel is at `y * pitch + x * bpp` (`SCREENINFO`). A pointer may reach the bitmap's bytes, no further (`?ILLEGAL ADDRESS ERROR`); 0 in text mode |
| `SCREEN(row, column [, flag])` | the character at a place of the text printed (of the work page in a graphics mode), from 1; with a `flag` not 0, its colours, as fbc gives them: in text mode the text colour's number plus 16 times the background's; at 8 bits the text colour plus 256 times the background; at 16 and 32 bits the text colour, or with `flag` 2 the background, a 16-bit one widened to 32 bits with alpha `&HFF`, a 32-bit one as `COLOR` gave it. A `ULONG`; 0 off the screen. `SCREEN(1)` is `?EXPECTED ',' ERROR` |
| `SCREEN`, `SCREEN()` | the pages, as `SCREENSET()` gives them |
| `CSRLIN`, `POS` | the cursor's row and column |
| `RGB(r, g, b)` | a colour from red, green and blue parts, 0-255, alpha `&HFF` |
| `RGBA(r, g, b, a)` | the same with its alpha part |

Coordinates are `SINGLE`s, as in FreeBASIC: a pixel is the one nearest to
them, a half rounded away from 0 (`PSET (2.5, -0.5)` sets the pixel at
3, -1). They may be off the screen, up to ±65535; further is `?ILLEGAL
FUNCTION CALL ERROR`. `STEP (x, y)` is relative: to where the last drawing
ended, or, as `LINE`'s second point, to its first (`LINE (5, 5)-STEP(10,
0)`). Each drawing statement ends at its last point, which `STEP` and
`LINE -(x, y)` take from: `PSET`'s point, `LINE`'s second, `CIRCLE`'s
centre, `PAINT`'s point, where `DRAW`'s pen ends, `GET`'s second point,
`PUT`'s point, `DRAW STRING`'s point; `LINE STEP -(x, y)` starts there
too.

With an image in front of the point (`PSET img, (x, y)`, `LINE img,
(0, 0)-(9, 9)`, `DRAW img, "R5"`, `POINT(x, y, img)`), as in
FreeBASIC, a statement draws on or reads the image instead of the
screen: an `ANY PTR` from `IMAGECREATE`, or an array that holds one
(`GET` and `PUT` take images so too). An image of address 0 is the
screen. The image is a view of its own: what falls off it is not
drawn, and a window's corners are its own corners. A number or a string
in front is `?EXPECTED POINTER ERROR`, as in fbc: `PSET 10, 20` reads
10 as the image.

`DRAW` moves a pen by the commands of a string, as in FreeBASIC. The pen
starts at the last point and leaves it where it ends. Letters may be
capitals or not; blanks and anything that is no command are passed over.

| Command | Does |
|---|---|
| `U n`, `D n`, `L n`, `R n` | draws up, down, left or right, `n` steps (1 if left out) |
| `E n`, `F n`, `G n`, `H n` | draws on a slant: up and right, down and right, down and left, up and left |
| `M x,y` | draws to the point `(x, y)`; with a sign before `x` (`M+5,-3`), by that much from the pen |
| `B` | before a move: moves without drawing |
| `N` | before a move: draws, then goes back |
| `C n` | the colour to draw in; as `COLOR n`, it stays the foreground colour after `DRAW` |
| `S n` | the scale: a step is `n / 4` pixels (`S4`, 1, at first) |
| `A n` | turns every move by `n` quarter turns counter-clockwise (0 to 3) |
| `TA n` | turns every move by `n` degrees counter-clockwise |
| `P n, b` | paints at the pen as `PAINT` does: colour `n`, as far as colour `b` (`n` if left out) |
| `X n` | runs the commands of the `STRING` at address `n`, from the pen's place: `DRAW "X" & VARPTR(s)`. The address is checked as a pointer's is (`?ILLEGAL ADDRESS ERROR`); strings run within each other more than 64 deep are `?OUT OF MEMORY ERROR` |

The scale and the angle stay for the next `DRAW` until the program ends.
`A` and `TA` turn `M`'s offsets too, and the scale sizes them, but not
`M` to a point. As in FreeBASIC, a command without its number (`C`
alone) ends the string there, and the pen's place is then not kept as
the last point; it is no error. A move to beyond ±65535 is `?ILLEGAL
FUNCTION CALL ERROR`. As in FreeBASIC, a view cuts what `DRAW` draws,
but its coordinates are always the screen's pixels: a window does not
change them, and after `VIEW` they still count from the screen's corner.

### Views and windows

A *view* is a rectangle of the screen that drawing is cut to; a
*window* gives it coordinates of the program's choosing. Both work as
in FreeBASIC, and `SCREEN` and `SCREENRES` set both back.

```
SCREENRES 320, 200
VIEW (20, 20)-(149, 179), 1, 15     ' blue, with a white border
WINDOW (-1, -1)-(1, 1)              ' the view's corners: x and y -1 to 1
CIRCLE (0, 0), 0.8, 10              ' in the middle of the view
LINE (-1, 0)-(1, 0), 12             ' across it
```

| Statement or function | Does |
|---|---|
| `VIEW (x1, y1)-(x2, y2) [, [fill] [, border]]` | cuts drawing to the rectangle, whose corner (x1, y1) is then point (0, 0). `fill` fills it, `border` draws a box one pixel around it. The corners may come in any order; of a rectangle partly off the screen the part on it is the view, and one wholly off it changes nothing |
| `VIEW SCREEN (x1, y1)-(x2, y2) [, [fill] [, border]]` | the same, but points stay the screen's: (x1, y1) is (x1, y1) |
| `VIEW` | the whole screen again |
| `VIEW PRINT top TO bottom` | keeps text to those rows (from 1), in text mode and graphics modes: `PRINT` on the bottom one scrolls only them, `LOCATE` takes only them, `CLS` clears only them. The cursor goes to the start of the top row. As in FreeBASIC, 0 is the screen's first or last row, a number below 0 keeps the row as it is, and rows that are not the screen's (or a top below the bottom) change nothing and are no error |
| `VIEW PRINT` | every row again, the cursor in the top left corner. A new mode, `WIDTH` with a size and the end of the program do this too |
| `VIEW PRINT()` | as a function, the rows: the top plus the bottom times 65536 |
| `WINDOW (x1, y1)-(x2, y2)` | gives the view's corners these coordinates, `SINGLE`s: the smaller x is its left edge, the smaller y its bottom edge, so y counts up |
| `WINDOW SCREEN (x1, y1)-(x2, y2)` | the same, but y counts down: the smaller y is the top edge |
| `WINDOW` | no window: points are pixels again (as are all four corners 0) |
| `PMAP(c, n)` | maps a coordinate: `n` 0 a window's x onto the view's pixels, 1 its y, 2 a pixel's x onto the window, 3 its y; without a window `c` itself, and for any other `n` 0. In text mode 0 |

Every statement that draws or reads the screen takes the view: `PSET`,
`LINE`, `CIRCLE`, `PAINT`, `DRAW`, `DRAW STRING`, `POINT` (-1 outside
it), `GET` (whose rectangle must lie in it), `PUT`, `CLS` and
`SCREENCOPY`, which copies only the view's pixels and all the text. A
window maps points as FreeBASIC does, in `SINGLE`s: its corners are the
view's corner pixels, so a point lands on the pixel nearest to
`(x - x1) * (width - 1) / (x2 - x1)`; `CIRCLE`'s radius is in the
window's x units. `PMAP` maps onto `width` rather than `width - 1`, as
FreeBASIC's does, so it can differ from the pixel drawn by a fraction.
A pattern `PAINT` lays stays lined up with the screen's pixels, as in
FreeBASIC, whatever the view. In text mode `VIEW` and `WINDOW` do
nothing, as in FreeBASIC.

### Pages

A graphics mode has as many pages as `SCREEN` or `SCREENRES` asks for:
bitmaps of the same size, numbered from 0. Drawing, `PRINT`, `POINT`,
`GET` and `SCREENPTR` use the *work page*; the screen shows the *visible
page*. Both start as page 0. A program draws the next picture on a page
that is not shown and then shows it, so no picture ever shows half
drawn:

```
SCREENRES 320, 200, 8, 2
DIM x AS INTEGER
DO
    SCREENSET 1, 0          ' draw on page 1, show page 0
    CLS
    CIRCLE (x, 100), 20, 14
    SCREENCOPY              ' page 1 onto page 0, at once
    SCREENSYNC              ' wait for the next frame
    x = (x + 2) MOD 320
LOOP UNTIL LEN(INKEY)
```

The screen takes a new visible page at the start of the next frame (60
times a second), never in the middle of one. Pages are kept in RAM, and
the rows that differ from what is on the screen are copied to it: a page
may be drawn on as soon as another one shows.

| Statement or function | Does |
|---|---|
| `SCREENSET [work] [, visible]` | the page drawn on and the page shown; one left out stays as it is, both left out are page 0, and a page there is not changes nothing. As a function it gives the pages before, `work OR visible SHL 8`; in text mode it does nothing and gives -1 |
| `SCREENCOPY [from] [, to]` | copies a page onto another, the text printed on it too; left out, the work page onto the visible one. After `VIEW`, as in FreeBASIC, only the view's pixels are copied |
| `FLIP [from] [, to]`, `PCOPY [from] [, to]` | the same as `SCREENCOPY`. In text mode `PCOPY` copies text's one page (0) onto itself |
| `SCREENSYNC` | waits for the next frame: a visible page set before it shows |

As in FreeBASIC, these do not stop the program when they fail (a page
there is not, `FLIP` or `SCREENSYNC` in text mode): as functions they
give the error's number (`?ILLEGAL FUNCTION CALL ERROR`'s 1), and all of
them set `ERR`, to 0 when they work.

### Ports

A program reaches no hardware, but while a graphics mode is shown the VGA
ports FreeBASIC's graphics library emulates work as they do there, for old
programs:

| Port | Does |
|---|---|
| `INP(&H3DA)` | bit 3, the VGA's "in vertical retrace": clear (0) and set (8) in turn, the first read after `SCREEN` or `SCREENRES` clear; a read that finds it set waits for the next frame first. `WAIT &H3DA, 8` waits for the next frame, and so does QB's `WAIT &H3DA, 8, 8: WAIT &H3DA, 8` |
| `OUT &H3C8, n` / `OUT &H3C7, n` | picks palette entry `n` to write / read (8-bit modes) |
| `OUT &H3C9, level` / `INP(&H3C9)` | writes / reads the entry's red, green and blue in turn, each 0-63 (the DAC's 6 bits); after blue the next entry |

| Statement or function | Does |
|---|---|
| `INP(port)` | reads a port: its value |
| `OUT port, value` | writes a byte to a port |
| `WAIT port, and [, xor]` | reads the port until a bit of `and` is set in its value `XOR xor`. STOP (CTRL+ESC) breaks the wait |

Any other port, a palette port at 16 or 32 bits, and every port in text
mode is hardware no program reaches: `?NO PRIVILEGES ERROR`, as with
FreeBASIC on a system that keeps programs from the ports. `OUT` and
`WAIT` stop for it; `INP` gives -8 and sets `ERR` to 8.

### Images

An image is a rectangle of pixels in the program's memory, laid out as
FreeBASIC lays it out, so that a program may read and write it through
pointers: a header of 32 bytes, eight `ULONG`s (7, the bytes per pixel,
the width, the height, the bytes per row, then 0s), then the rows of
pixels, top first, each padded to a multiple of 16 bytes. Its pixels
have the form the screen's have at that depth. An image with QB's older
header is read too: one `ULONG` whose low 3 bits are the bytes per pixel
(0: the screen's), the next 13 the width and the top 16 the height,
followed by rows that are not padded.

| Statement or function | Does |
|---|---|
| `IMAGECREATE(width, height [, [colour] [, depth]])` | makes an image, filled with `colour`, of the screen's depth unless `depth` gives another (8, 16 or 32 bits); an `ANY PTR` to it. A colour left out is the one `TRANS` leaves out: 0 at 8 bits, `&HF81F` (`RGB(255, 0, 255)`) at 16, `&HFFFF00FF` at 32. As in FreeBASIC, a width or height of 0 or less, another depth, no graphics mode or too little memory gives 0, and no error |
| `IMAGEDESTROY image` | gives the image's memory back; 0 does nothing. Memory `IMAGECREATE` did not give is `?ILLEGAL ADDRESS ERROR` |
| `IMAGEINFO(image [, width [, height [, bpp [, pitch [, pixels [, size]]]]]])` | puts the image's width, height, bytes per pixel and per row, the address of its pixels and its bytes, header and all, into the variables given, and gives 0. For an image of 0, or a header of 0, they are -1 (`pixels` 0) and it gives 1, with no error, as in FreeBASIC. Also a statement |
| `GET [image,] (x1, y1)-(x2, y2), dest` | copies the rectangle between the two corners, both on it, into an image at `dest`: its header, then its rows. A corner off the screen is `?ILLEGAL FUNCTION CALL ERROR`. `dest` must have room for it |
| `PUT [image,] (x, y), source [, [(x1, y1)-(x2, y2)] [, mode]]` | puts the image at `source` with its top left corner at `(x, y)`; with corners, only that part of it (kept on the image). What falls off the screen is not put. The image must have the screen's depth (`?ILLEGAL FUNCTION CALL ERROR`), but for `ALPHA`'s alpha mask; a `source` of 0 is `?ILLEGAL FUNCTION CALL ERROR` too |

An image is an `ANY PTR` (or any pointer), or an array: as its name alone,
the image is in the array's memory from its first element on, as an
element (`a(10)`), from that element on, so `DIM a(99) AS LONG: GET (0,
0)-(9, 9), a` works as in QB. `GET` into an array the image does not fit
is `?ILLEGAL FUNCTION CALL ERROR`, the header written already. Anything
else is `?EXPECTED POINTER ERROR`. Every byte of an image is checked as
a pointer's are: outside the program's memory it is `?ILLEGAL ADDRESS
ERROR` (where FreeBASIC's result is undefined), and so are bytes per
pixel other than 1, 2 or 4 (`?ILLEGAL FUNCTION CALL ERROR`).

`GET`, `PUT` and `DRAW STRING` may take an image before their point to
read or draw on instead of the screen: `PUT img, (0, 0), sprite, PSET`.
An image of 0 is the screen, as in FreeBASIC. Either needs a graphics
mode. `STEP` and the last point work as for the other statements:
`GET`'s second corner is relative to its first; so is `PUT`'s part's.

`PUT`'s mode says how each pixel of the image (`src`) is put on the one
under it (`dst`); `XOR` if left out:

| Mode | Puts |
|---|---|
| `PSET` | `src` |
| `PRESET` | `NOT src`: every bit turned over |
| `AND`, `OR`, `XOR` | `src AND dst`, `src OR dst`, `src XOR dst` |
| `TRANS` | `src`, but nothing where `src` is the colour `IMAGECREATE` fills with: 0 at 8 bits, `&HF81F` at 16, `&HFF00FF` at 32 (with any alpha byte); at 32 bits `src`'s alpha byte becomes 0 |
| `ALPHA` | at 32 bits, each part of `dst` (alpha included) moved towards `src`'s by `src`'s alpha / 256; at 8 and 16 bits `PSET`. An 8-bit image put so on a 32-bit screen is an alpha mask: each of its pixels becomes the alpha byte of the one under it |
| `ALPHA, a` | each part of `dst` moved towards `src`'s by (a + 1) / 256, at 16 bits by ((a + 7) \ 8) / 32; `TRANS`'s colour left out. `a` is taken modulo 256, but 0 puts nothing. At 8 bits `TRANS` |
| `ADD [, a]` | each part of `src` times `a` / 256 (`a` 255 if left out; at 16 bits as for `ALPHA, a`) added to `dst`'s, at most its largest; `TRANS`'s colour left out. At 8 bits `OR` |
| `CUSTOM, f [, p]` | what `f(src, dst, p)` gives: `f` a pointer to a `FUNCTION` of `BYVAL ULONG`, `BYVAL ULONG` and `BYVAL ANY PTR` (or another pointer) that gives a `ULONG`, any other `?TYPE MISMATCH ERROR`; `p` is passed as given (0 if left out). At 16 bits the pixels go in and out as `&HRRGGBB`, as `POINT` gives them |

The parts move by rounding down, as FreeBASIC's do, so the pixels are
FreeBASIC's, but for its errors (see "Where fbc has a bug").

### Drawing text

`DRAW STRING [image,] [STEP] (x, y), text [, [colour] [, [font] [,
mode]]]` draws text with the top left corner of its first character at
`(x, y)`, on the screen or on an image, as FreeBASIC's does: the
characters one after another, without wrapping, control characters drawn
as any other, and the pixels between their strokes left as they are.
`(x, y)` becomes the last point. In text mode it does nothing, and is no
error, as in FreeBASIC.

Without `font` (or with one of 0) the text is drawn in the 8x8 font of
the text screen, in `colour`, or the `COLOR` colour if it is left out;
`mode` changes nothing. It is FreeBASIC's 8x8 font for letters, digits
and most signs, but SIXTYFOUR OS's own: `!`, `"`, `E`, `F`, `L`, `T`
and `Z` are drawn a little differently. Codes 1 to 31 and 127 are code
page 437's pictures, as in FreeBASIC and on the text screen (`☺`, `♥`,
`♪`, the arrows, `▲`, `⌂` and the others), and so are codes 128 to 255:
the accented letters, box drawing, shades, blocks, Greek and maths signs.
The pictures, box drawing, shades and blocks and most letters are
FreeBASIC's pixel for pixel; `☺`, `☻`, `♣`, `♠`, `♂`, `♪` and `♫` (codes
1, 2, 5, 6, 11, 13 and 14), `ª`, `º`, `¼`, `±`, `≥`, `≤`, `÷`, `·`, `ⁿ`, `²`, `∞`,
`∩` and the Greek letters `Γ`, `π`, `Σ`, `µ`, `τ`, `Φ`, `Ω`, `φ` and `ε`
(codes 166, 167, 172, 226-228, 230-232, 234, 236-239, 241-243, 246, 250,
252 and 253) are drawn a little differently.
FreeBASIC uses an 8x14 or 8x16 font in `SCREEN` 9 to 12 and 16 to 21;
`DRAW STRING` here always uses the 8x8 one.

`font` is an image (see above) that holds a font, laid out as
FreeBASIC's: its first row holds, a byte each, 0 (the version), the
first and the last character's code, then each character's width in
pixels; the characters lie side by side in the rows below, in order,
the first at the left. A character is as tall as the image less its
first row. Each is put as `PUT` puts an image, in `mode`: `TRANS` if left
out, so that the pixels of the colour `TRANS` leaves out are not drawn.
`ALPHA, a`, `ADD, a` and `CUSTOM, f, p` take their values as for `PUT`;
`colour` changes nothing. A character the font has not moves on by the
characters' height and draws nothing. A font of another depth than the
image or screen drawn on, of another version, without a row of
characters, or whose widths add up to more than a row holds is
`?ILLEGAL FUNCTION CALL ERROR`, unless the text would be drawn wholly
above or below it, as in FreeBASIC.

FreeBASIC's mode numbers:

| Mode | Size | Mode | Size |
|---|---|---|---|
| 1, 7, 13 | 320×200 | 16 | 512×384 |
| 2, 8 | 640×200 | 17 | 640×400 |
| 9 | 640×350 | 11, 12, 18 | 640×480 |
| 14 | 320×240 | 19 | 800×600 |
| 15 | 400×300 | 20 | 1024×768 |
| | | 21 | 1280×1024 |

When a program ends, `READY.` comes back in text mode.

### PRINT's SPC, TAB and USING

Between `PRINT`'s values, as in FreeBASIC:

- `SPC(n)` moves the cursor `n` columns on, wrapping onto the next rows;
  it prints nothing, so what is on the screen there stays. `SPC(0)` does
  nothing; a negative `n` moves back.
- `TAB(n)` moves the cursor to column `n` (from 1) of its row, or of the
  next row when already past it. A column past the row's end counts
  round (`TAB(85)` on 80 columns is column 5); 0 or less stays put.
- `,` moves to the next 14-column zone; after column 71 of 80 it starts a
  new row, as no zone is left.
- Only `;` may follow `SPC(n)` and `TAB(n)`, also at the end (`PRINT
  "A"; TAB(9)` is `?EXPECTED ';' ERROR`). They are not functions: `n =
  TAB(5)` is `?EXPECTED EXPRESSION ERROR`.

`PRINT USING format; values` formats each value by the next field of the
format string, printing the text between the fields as it is, and starts
the format over when its fields run out. Values are separated by `;`
only. The last value ends the line, unless a `;` follows it.

| Field | Formats |
|---|---|
| `#` | a digit place; a number too wide for the field gets `%` in front |
| `.` | the decimal point: `##.##` rounds to two places |
| `,` | before the `.`: commas between groups of three digits |
| `+` | at the start or end: the sign, `+` or `-`, there |
| `-` | at the end: `-` there for a negative number, a space otherwise |
| `**` | at the start: leading spaces as `*`; two more digit places |
| `$$` | at the start: a `$` just before the digits; one more digit place |
| `**$` | both |
| `^^^^` | at the end: an exponent, `E+nn` (`^^^^^`: `E+nnn`) |
| `!` | the first character of a string |
| `&` | all of a string |
| `\  \` | as many characters of a string as the field is wide, counting both backslashes |
| `_` | the next character as it is (`_#` prints `#`) |

`INF` and `NAN` print as FreeBASIC prints them (`1.#INF`, `-1.#IND`), cut
to the field. `TRUE` is a number -1 in a number field and `true` in `&`.
A record goes through its `CAST` to `STRING`, or else to `DOUBLE`. A
string with no string field left, or a number with no number field left,
prints only the format's text up to there.

### WIDTH

`WIDTH cols, rows` asks for a screen size. The screen keeps the size its
hardware gives, as a FreeBASIC console window does when it cannot take
the size asked for; as in FreeBASIC, the statement does undo `VIEW
PRINT`, and moves the cursor to the top left corner. As a function,
`WIDTH` (or `WIDTH()`) gives the screen's size: its columns plus its
rows times 65536 (`WIDTH AND &HFFFF` is the columns, `WIDTH SHR 16` the
rows).

| Form | Does |
|---|---|
| `WIDTH #n, w` | a file's width: `PRINT #n`'s commas and `TAB` count columns round within it (0: no width); `#0` is the screen |
| `WIDTH "name", w` | a device's width, kept by its name in capitals: `"SCRN:"` is the screen. SIXTYFOUR OS has no printer or serial port, so the widths are only kept |
| `WIDTH LPRINT w` | the width of `"LPT1:"` |

As functions they give 0 when they set a width, and the width when they
leave it out: `WIDTH(#n)`, `WIDTH("name")` (`"LPT1:"` and `"PRN:"` start
at 80, `"COMn:"` at 0, others at -1). `WIDTH #n` for a file not open is
`?ILLEGAL FUNCTION CALL ERROR`; `WIDTH(#n)` gives that error's number, 1,
instead.

## Memory

| Statement / function | Does |
|---|---|
| `POKE addr, byte` / `PEEK(addr)` | writes / reads a byte (the value becomes a `UBYTE`, as in FreeBASIC: 300 is 44) |
| `POKE type, addr, value` / `PEEK(type, addr)` | writes / reads a value of any type, a record's too: `*CAST(type PTR, addr)`, as in FreeBASIC (`POKE ULONG, &H10000, &H41`) |
| `POKE32 addr, value` / `PEEK32(addr)` | writes / reads 32 bits |

Only the BASIC area and screen memory can be reached (as at today's
`READY.`); anything else is `?ILLEGAL FUNCTION CALL ERROR`, and with a
type, as for any pointer, `?ILLEGAL ADDRESS ERROR` (`?NULL POINTER
ACCESS ERROR` at 0). BASIC keeps its
own variables in memory it manages itself; `PEEK` and `POKE` are mainly
for the screen. A native program started with `RUN` cannot reach the BASIC
area: it is shut off while the program runs.

## The keyboard

| Statement / function | Does |
|---|---|
| `INPUT "PROMPT"; a, b` | asks for values, typed with the screen editor and separated by commas; `;` after the prompt adds `? `, `,` adds nothing; `INPUT a` prints `? `. A number is read as `VAL` reads it; values not typed are `0` or `""`. The prompt is a string literal |
| `LINE INPUT "PROMPT"; s` | a whole line, commas included; the prompt may be any string (`LINE INPUT name + ": ", s`); `;` after it adds `? `, `,` adds nothing, and without a prompt nothing is printed |
| `INPUT; ...`, `LINE INPUT; ...` | the same, but the cursor stays just after what was typed instead of going to the next line |
| `INKEY` | the key pressed, or `""` if none; does not wait |
| `MULTIKEY(scancode)` | whether a key is held down now: -1 if it is, else 0 (below) |
| `BEEP` | a short tone (1000 Hz, a quarter of a second), and waits for its end |
| `SLEEP` / `SLEEP ms` | waits for a key / for ms milliseconds or a key |
| `SLEEP ms, 1` | waits ms milliseconds, whatever keys are pressed (they stay for `INKEY`) |

`INKEY` gives a character for ordinary keys, `CHR(13)` for RETURN, and for
the others two characters: `CHR(255)` followed by the key's code: 72 up,
80 down, 75 left, 77 right, 71 HOME, 79 END, 83 DELETE, 73 PAGE UP, 81 PAGE
DOWN, 82 INSERT, 59 to 68 F1 to F10, 69 F11, 70 F12, 15 SHIFT+TAB; ALT
with a letter gives the letter's PC scancode (16 to 50: 30 ALT+A, 45 ALT+X),
ALT+1 to ALT+9 120 to 128, ALT+0 129. SHIFT with a cursor key gives the
cursor key's code, as in FreeBASIC. ESC is `CHR(27)`; CTRL+A to CTRL+Z are
`CHR(1)` to `CHR(26)`.
STOP (CTRL+ESC) never reaches `INKEY`: it stops the program (`?BREAK`), also while `INPUT` or `LINE INPUT` waits for a line.

`INPUT`, `LINE INPUT` and `READ` fill variables, array elements and
fields. As in FreeBASIC they also take a `FUNCTION`'s value (`INPUT f()`):
the function is called and what is read let go, and `LINE INPUT s` without
a prompt any string (`LINE INPUT a + b`: the line is read and let go).
`READ` into a record reads nothing. A number, a `CONST` or an operation is
`?INVALID DATA TYPES ERROR`; a string literal or a string `CONST`, and a
member procedure or property, `?EXPECTED IDENTIFIER ERROR` (`READ` of a
string `CONST`: `?CANNOT MODIFY A CONSTANT ERROR`, where FreeBASIC's
program crashes writing into the constant).
`SLEEP` leaves the key that ends it for `INKEY`.

`MULTIKEY` is for games: any number of keys can be held at once, and it
does not wait for a key to repeat. It takes a key's scancode, which
FreeBASIC's `fbgfx.bi` has names for:

```basic
#INCLUDE "fbgfx.bi"
DIM x AS INTEGER = 160
DO
    IF MULTIKEY(FB.SC_LEFT) THEN x -= 1
    IF MULTIKEY(FB.SC_RIGHT) THEN x += 1
    LOCATE 1, 1: PRINT x;
    SLEEP 10
LOOP UNTIL MULTIKEY(FB.SC_ESCAPE)
```

Keys that mean the same share a scancode: left and right Ctrl, or the cursor
keys and those on the keypad. Left and right Shift have one each. While
another screen is shown no key is held. The keys pressed still reach `INKEY`
as well: empty it at the end of a game (`WHILE INKEY <> "": WEND`).

## The mouse

```basic
SCREENRES 640, 480, 32
DIM AS LONG x, y, wheel, buttons
DO
    GETMOUSE x, y, wheel, buttons
    IF buttons AND 1 THEN PSET (x, y), RGB(255, 255, 0)
    SLEEP 10
LOOP UNTIL LEN(INKEY)
```

| Statement or function | Does |
|---|---|
| `GETMOUSE x, y [, wheel [, buttons [, clip]]]` | where the mouse is, into the variables given: the pixel it points at, or in text mode the column and row, from 0; how far the wheel was turned, up being more; the buttons that are down (1 left, 2 right, 4 middle, 8 and 16 at the side, added up); and whether it is clipped. One may be left out (`GETMOUSE x, y, , buttons`) |
| `SETMOUSE [x] [, y] [, visible] [, clip]` | moves the mouse; `visible` 0 hides its pointer, 1 shows it; `clip` is what `GETMOUSE` then tells. In text mode it fails, as in FreeBASIC |

The pointer shows from a program's first `GETMOUSE` or `SETMOUSE` until the
program ends. It is drawn over the screen: `POINT`, `GET` and `PAINT` do
not see it. As in FreeBASIC these do not stop the program when they fail:
as functions they give the error's number, 1, and they set `ERR`.
`GETMOUSE` fails, with all its variables -1, without a mouse and while
another screen is shown. The mouse stays on the screen's contents, off the
border, clipped or not.

## Drives and files

Each drive (a FAT32 or FAT16 partition) has a device number, 8, 9, ... up to 30, in
the order found, as the C64's disk drives had, and its own current
directory. Paths use `/` and never carry a device: the statements work on
the selected drive. At READY. the wedge reaches the disk the Commodore way
(see [The wedge](#the-wedge)); these are the statements, for programs and
the prompt alike.

| Statement | Does |
|---|---|
| `SixtyFour.Dir()` / `SixtyFour.Dir("*.BAS")` / `SixtyFour.Dir("GAMES/")` | lists the current directory, or matching entries, or another directory, as `@$` does at READY.; STOP (CTRL+ESC) stops it. `DIR` is FreeBASIC's function (below) |
| `CHDIR "GAMES"` / `CHDIR ".."` / `CHDIR "/"` | changes directory (FreeBASIC's name; `@CD:GAMES` at READY.) |
| `SixtyFour.Device(9)` | selects a drive by its device number; `SixtyFour.Device()` on its own prints it (`@#9` and `@#` at READY.) |
| `MKDIR "SAVES"` | makes a directory; the directory it goes in must exist |
| `RMDIR "SAVES"` | removes an empty directory |
| `KILL "OLD.TXT"` | deletes a file (not a directory: that is `RMDIR`) |
| `NAME "A.TXT", "B.TXT"` | renames a file or directory; a path in another directory moves it there (`NAME "A.TXT", "GAMES/A.TXT"`) |
| `FILECOPY "A.TXT", "B.TXT"` | copies a file; an existing `B.TXT` is replaced. In a program after `#include "file.bi"`, as in FreeBASIC |
| `LOAD "GUESS.BAS"` / `LOAD "GUESS.BAS",9` | loads a program, by its whole file name, from the drive selected or device 9 (see above); at READY. only |
| `RUN` | runs the loaded program; at READY. only |
| `NEW` | removes the loaded program and forgets the prompt's variables; at READY. only |
| `CLR` | forgets the prompt's variables, keeping the loaded program (as on the C64); at READY. only |

At READY., `CHDIR`, `MKDIR`, `RMDIR`, `KILL`, `NAME` and `FILECOPY` also
take bare paths: `CHDIR GAMES`, `CHDIR ..`, `KILL OLD.TXT`,
`NAME A.TXT, B.TXT`. A single word with no quotes, spaces or parentheses
is always the path, never a variable; write `KILL (file)` or
`KILL file + ""` to use a variable, and quotes for a name with spaces. A
program takes paths as FreeBASIC does: strings (`KILL "OLD.TXT"`).

`KILL`, `NAME`, `MKDIR` and `RMDIR` are FreeBASIC's functions, and can be
used either way, as in FreeBASIC:

- as a **statement**, a failure stops the program with its error
  (`?FILE NOT FOUND ERROR IN CLEAN.BAS LINE 4`), as FreeBASIC does with
  error checking on;
- as a **function**, it never stops the program: it returns 0 or the
  error's number (see "Errors"), which `ERR` then gives too.

```basic
IF KILL("OLD.TXT") <> 0 THEN PRINT "NOT DELETED, ERROR"; ERR
```

`FILECOPY` is a statement at READY.; in a program it is file.bi's function,
also when written as a statement: it never stops the program, and gives 0
or, for any failure, 1 (`ILLEGAL FUNCTION CALL`), as FreeBASIC's does.

New files and directories get short names: up to 8 characters, a dot and
up to 3 more (`NOTES.TXT`, not `My notes.txt`); others are
`?BAD FILE NAME ERROR`. Files with longer names can still be read,
renamed and deleted.

| Function | Gives |
|---|---|
| `DIR("*.BAS")` then `DIR()` | in programs only (`?SYNTAX ERROR` at READY.): the first matching file, then the next ones, in the order on the disk; `""` at the end. Directories, hidden and system files are left out |
| `DIR("*", fbDirectory, a)` then `DIR(a)` | with an attribute mask (`fbDirectory` and the others of `dir.bi`; left out it is `fbNormal`, `&h21`): an entry is found if it has no attribute outside it, as in FreeBASIC. Every file has the archive bit (`&h20`), as fbc gives it on Linux, so `fbDirectory` alone finds directories only; one below the top starts with `.` and `..`, as on FAT. `a`, a `LONG` or `LONGINT` variable or a pointer to one, gets the entry's attributes (0 at the end). `DIR("")` goes on with the search, as `DIR()` |
| `CURDIR` | the current directory, such as `/GAMES` |
| `SixtyFour.Device()` | the selected drive's device number, such as 8 |
| `FILEEXISTS("NAME.TXT")` | true if the file exists (in a program after `#include "file.bi"`, as in FreeBASIC) |

`#include "file.bi"` reads FreeBASIC's own header from device 8's
`BASIC` folder (see [The preprocessor](#the-preprocessor)): its
`DECLARE`s make the functions known to the program from there on, with
its constants (`fbFileModeBinary` and the others); without it they are
ordinary names. A program may declare one itself as file.bi does, with
FreeBASIC's name for it (`DECLARE FUNCTION FileExists ALIAS
"fb_FileExists" (BYVAL f AS ZSTRING PTR) AS LONG`), and then has it
without file.bi, as with fbc; declared a second time it is `?DUPLICATED
DEFINITION ERROR`, as in fbc. With another `ALIAS` the name is the
program's own `FUNCTION`. Besides `FILECOPY` and `FILEEXISTS` these are:

| Function | Gives |
|---|---|
| `FILELEN("NAME.TXT")` | the file's size in bytes; 0 for a file that is not there, `ERR` then 1 |
| `FILEDATETIME("NAME.TXT")` | when the file last changed, as FreeBASIC's date serial number (days since 30 December 1899, the time of day as the fraction); 0 for a file that is not there |
| `FILEATTR(n, what)` | for the file open as `#n`: `what` 1 (`fbFileAttrMode`, left out too) its mode (1 input, 2 output, 8 append; 32, binary, for a number not open), 2 (`fbFileAttrHandle`) the KERNAL's handle, 3 (`fbFileAttrEncoding`) its encoding, always 0 (ASCII). Another question, or a number above 255, is 0 with `ERR` 1 |
| `FILEFLUSH(n)` | writes out what the file open for writing as `#n` has waiting; without `n` (or -1), every such file. 0, or 1 (`ERR` too) for a number not open for writing |
| `FILESETEOF(n)` | ends the file open for writing as `#n` where it is written, which it always does: so as `FILEFLUSH(n)` |

Each may be called as a statement, its value let go: `FILEFLUSH 1`.

`FILECOPY`, `FILEEXISTS`, `FILELEN` and `FILEDATETIME` take each name as
FreeBASIC's `ZSTRING PTR` parameters do: a string, or a pointer or whole
number that is the address of a `ZSTRING` (`FILELEN(p)`, `FILELEN(@z)`),
read as through a pointer, so that its memory must hold its 0 character
(`?ILLEGAL ADDRESS ERROR`); 0 is no name, a file that is not there. A
floating-point number is `?INVALID DATA TYPES ERROR`.

Reading and writing files:

```basic
DIM text AS STRING
OPEN "SCORES.TXT" FOR INPUT AS #1
DO UNTIL EOF(1)
    LINE INPUT #1, text
    PRINT text
LOOP
CLOSE #1

OPEN "LOG.TXT" FOR APPEND AS #2
PRINT #2, "STARTED AT "; TIME
CLOSE #2
```

| Mode | |
|---|---|
| `FOR INPUT` | reads; the file must exist |
| `FOR OUTPUT` | writes; a missing file is made, an existing one emptied first |
| `FOR APPEND` | writes at the end; a missing file is made |
| `FOR BINARY` | reads and writes bytes anywhere; a missing file is made |
| `FOR RANDOM` | the same, in records of `LEN` bytes |

`INPUT #n` reads values separated by commas or line ends (a string may be
between quotes, commas and all), `LINE INPUT #n` a whole line (ending in
LF or CR LF), `EOF(n)` tells whether the end is reached, `LOF(n)` gives the
size, `FREEFILE` a free file number. Reading past the end is
`?END OF FILE ERROR`. For a number with no file open, `EOF` is -1 and
`LOF` 0, as in FreeBASIC.

`PRINT #n` writes what `PRINT` would put on the screen: `;`, `,` zones and
the space before positive numbers alike, and `USING`. There `SPC(n)`
writes `n` spaces and `TAB(n)` spaces up to column `n`, or a line end
and spaces when the line is past it already. `WIDTH #n, w` makes the
columns count round within `w`. `WRITE #n, a, b` writes values for
`INPUT #` to read back: strings in quotes, commas between, no spaces
(`"ALICE",120`); a value left out before a comma writes a tab, and a
comma at the end leaves the line open. `WRITE` without `#n` writes the
same to the screen. Lines end in LF.

As in FreeBASIC, `PRINT #` and `WRITE #` do not stop the program when
they cannot write: to a number with no file open they write nothing and
set `ERR` to 1, to a file opened `FOR INPUT` they set `ERR` to 3
(FreeBASIC's `FILE I/O ERROR`), and when they can write `ERR` becomes 0.
`PRINT #0` is the screen. Reading a file opened for writing is
`?BAD FILE MODE ERROR`.

File numbers go from 1 to 255, and up to 15 files can be open at once. A
file open for writing can be open only once (`?FILE ALREADY OPEN ERROR`).
What is written is kept in BASIC for a moment and goes to the drive in
pieces; `CLOSE`, the end of the program, and an error that stops it all
write it out. `CLOSE` closes the files named, or all of them; a number
that is not open is `?ILLEGAL FUNCTION CALL ERROR`, as in FreeBASIC.

### Binary and random files

A file opened `FOR BINARY` or `FOR RANDOM` holds bytes, read and written
as they lie in memory:

```basic
TYPE Score
    points AS LONG
    who AS STRING * 8
END TYPE
DIM s AS Score, best AS Score
s.points = 120: s.who = "ALICE"

OPEN "SCORES.DAT" FOR RANDOM AS #1 LEN = SIZEOF(Score)
PUT #1, 3, s              ' the third record
GET #1, 3, best
PRINT best.points; LOF(1) ' 120 48
CLOSE #1
```

`PUT #n, place, value` writes the value's bytes, and `GET #n, place,
variable` reads as many into the variable. The place counts from 1: in
bytes for a `BINARY` file, in records for a `RANDOM` one. Left out (`PUT
#1, , x`) or 0, it is where the last `GET` or `PUT` ended. Writing past
the end fills the gap with zeros. Reading at the end reads what there is
and clears the rest of the variable.

| Data | Bytes |
|---|---|
| a number | its type's size (`LONG` 4, `DOUBLE` 8); for `PUT` also an expression, of its type (`b + 1` with `b` a `LONG` is an 8-byte `INTEGER`), but not a constant number |
| `STRING` | its characters, `LEN` of them; `GET` keeps the length |
| `STRING * n`, `ZSTRING * n` | `n` characters, `n - 1` for a `ZSTRING` |
| `*p` of a `ZSTRING PTR` | the characters up to the NUL |
| a record | all its bytes; a `STRING` field is its descriptor |
| `a()` | all the array's elements (not of `STRING`s); `a` alone is `?ARRAY ACCESS, INDEX EXPECTED ERROR` |

After the value, a count reads or writes that many values in a row from
where it is (`GET #1, , *p, 10`). It cannot follow a `STRING` or an array
(`?ELEMENTS MUST BE EMPTY FOR STRINGS AND ARRAYS ERROR`). `GET` may end
with a variable for the number of bytes read: an 8-byte whole number,
such as a `UINTEGER` (`GET #1, , buf(), , got` leaves the count out).

`SEEK #n, place` moves to a place, and `SEEK(n)` gives the place of the
next read or write. `LOC(n)` gives that of the last one: a byte, a
record, or, for a text file, the bytes so far divided by 128. All three
work on text files too, and `PRINT #`, `INPUT #` and `LINE INPUT #`
work on binary files at the place. For a number with no file open,
`SEEK(n)` and `LOC(n)` are 0.

A `RANDOM` file's records are 128 bytes unless `LEN = n` says otherwise
(a `LEN` below 1 means 128 too). Data of another size is written or read
anyway, and then stops the program with `?FILE I/O ERROR`.

`ACCESS READ`, `ACCESS WRITE` or `ACCESS READ WRITE` after the mode says
what the file is for. A file opened `ACCESS READ` must exist. One opened
`ACCESS WRITE` is emptied first, as FreeBASIC does, and `GET` reads
nothing from it.

As in FreeBASIC, a number with no file open is `?ILLEGAL FUNCTION CALL
ERROR` for `GET #`, `PUT #` and `SEEK #`. `PUT #` to a file it cannot
write (`FOR INPUT`, `ACCESS READ`) is `?FILE I/O ERROR`, as is `SEEK #`
to a place below 1. `GET #` also reads a file opened `FOR INPUT`, and
`PUT #` writes one opened `FOR OUTPUT`. Written as functions, `GET(#n,
...)` and `PUT(#n, ...)` give the error's number (0 when they work)
instead of stopping the program:

```basic
IF PUT(#1, , x) <> 0 THEN PRINT "CANNOT WRITE"
```

## Dates and times

`#include "datetime.bi"` reads FreeBASIC's own header from device 8's
`BASIC` folder, as `file.bi` is read (see [Drives and files](#drives-and-files)):
its `DECLARE`s make its functions known from there on, with its
constants (`fbSunday` to `fbSaturday`, `fbFirstJan1`, `fbFirstFourDays`,
`fbFirstFullWeek`, `fbUseSystem`). Without it, and at `READY.`, `DAY`,
`MONTH`, `YEAR`, `NOW` and the others are ordinary names. Once declared,
one may not name a variable, `CONST` or parameter (`?DUPLICATED
DEFINITION ERROR`, as in fbc), but may name a field, a `TYPE` or a
`DECLARE`'s parameter, as `datetime.bi` itself names `MonthName`'s
`month`.

They work on FreeBASIC's **date serial numbers**: the days since 30
December 1899, with the time of day as the fraction (`0.5` is noon), as
`FILEDATETIME` gives them. They work as fbc's run-time library does
without a locale: a date is written month first, names are English, a
week starts on Sunday and the year's first week is the one with 1
January, where fbc would ask the system.

| Function | Gives |
|---|---|
| `DATESERIAL(y, m, d)` | the serial number of a date, a `LONG`; a month or day out of range carries over (`DATESERIAL(2000, 13, 1)` is 1 January 2001, day 0 the last day of the month before) |
| `TIMESERIAL(h, m, s)` | the fraction of a day a time is, a `DOUBLE`; parts out of range carry over too |
| `NOW` | the clock's date and time as a serial number |
| `YEAR(x)`, `MONTH(x)`, `DAY(x)` | the date's parts of a serial number, `LONG`s |
| `HOUR(x)`, `MINUTE(x)`, `SECOND(x)` | the time's parts; between 0 and -1 (before 30 December 1899) the fraction counts forward, as in QB, before that back from midnight |
| `WEEKDAY(x [, first])` | the day of the week, 1 to 7: 1 for the first day of the week, `first` (1 `fbSunday`, the default, to 7 `fbSaturday`) |
| `DATEVALUE(text)`, `TIMEVALUE(text)` | the date's serial number, the time's fraction, read from text; 0 with `ERR` 1 if there is none, else `ERR` 0 |
| `ISDATE(text)` | -1 if `DATEVALUE` would read a date from the text, else 0 |
| `DATEADD(interval, n, x)` | the serial number `n` intervals on (`n` cut to a whole number toward 0); a month or year on keeps the day within the month (31 January plus a month is 29 February 2000) |
| `DATEPART(interval, x [, first [, week1]])` | one part of a serial number, a `LONG` |
| `DATEDIFF(interval, x1, x2 [, first [, week1]])` | how many intervals from `x1` to `x2`, a `LONGINT` |
| `MONTHNAME(m [, short])`, `WEEKDAYNAME(d [, short [, first]])` | the month's or day's name (`"January"`, `"Sunday"`), its first three letters if `short` is not 0; out of range `""` with `ERR` 1 |

An interval is written as in FreeBASIC, in small letters: `"yyyy"`
years, `"q"` quarters, `"m"` months, `"y"` or `"d"` days, `"w"` weekdays
(`DATEDIFF`: weeks, one less where the later day's weekday comes before
the earlier's), `"ww"` weeks of the year, `"h"` hours, `"n"` minutes, `"s"`
seconds. Another is 0 with `ERR` 1 (`DATEADD` then gives the serial
number, to the whole second). `week1` says which week is the year's first:
1 (`fbFirstJan1`, the default) the one with 1 January, 2
(`fbFirstFourDays`) the first with four days of the year, 3
(`fbFirstFullWeek`) the first whole one.

`DATEVALUE` and `ISDATE` read a date as `"m/d/y"`, `"m-d-y"` or
`"m.d.y"`, `"d Month[,] y"`, `"d. Month y"` or `"Month d, y"`, the month
named in full or by its first three letters (and a dot), written as
`January` is; a year of two digits is in the 1900s. `TIMEVALUE` reads
`"h:m[:s]"`, with `AM` or `PM` if the hour is 1 to 12, or `"h AM"`. A date
and a time may both be there, either first, a comma between them;
nothing but spaces may follow.

Each may be called as a statement, its value let go: `MONTHNAME 3`.

## Formatted text

`#include "string.bi"` reads FreeBASIC's own header from device 8's
`BASIC` folder, as `datetime.bi` is read (see [Dates and
times](#dates-and-times)): its `DECLARE` makes `FORMAT` known from there
on. Without it, and at `READY.`, `FORMAT` is an ordinary name; once
declared it is as datetime.bi's functions are (`DIM format` is
`?DUPLICATED DEFINITION ERROR`).

`FORMAT(number [, mask])`, or `FORMAT$`, gives a number as text, as a
mask says, or a date serial number (see [Dates and
times](#dates-and-times)) as a date or time. It works as fbc's does
without a locale: the point is `.`, the thousands are divided by `,`, a
date by `/`, a time by `:`, and names are English. Without a mask, or
with `""`, the number is written with up to 11 decimals, without the
zeros at their end, and without a 0 before the point below 1:
`FORMAT(1 / 3)` is `.33333333333`. A number that is infinite or not a
number is written as `STR` writes it. Each may be called as a statement,
its value let go.

A mask is a number's or a date's by the first of its characters that
says which: `0 # . , % E e + -` a number's, `d m n M y h H s t : /` a
date's. A character of the other kind is written as it is, as is any
other; `\` writes the character after it, and text in quotes is
written as it is. A number's mask:

| In the mask | Means |
|---|---|
| `0` | a digit; 0 where the number has none (`FORMAT(5, "000")` is `005`) |
| `#` | a digit; nothing where the number has none (`FORMAT(0.5, "#.##")` is `.5`) |
| `.` | the point; the digits after it are rounded to the places there are |
| `,` | between digits before the point, thousands divided by commas; two in a row, or one just before the point or at the mask's end without one, the number divided by 1000 (`FORMAT(1234567, "#,##0,")` is `1,235`) |
| `%` | the number times 100, and a `%` |
| `E+`, `E-`, `e+`, `e-` | the number with a power of ten, the digits after it its places (`FORMAT(1234.5, "0.00E+00")` is `1.23E+03`); `+` writes a plus sign before a positive power, `-` only a minus sign |
| `+`, `-` | where the sign goes; `+` writes a plus sign too. Without one, a minus sign goes before the first digit |

More digits than places before the point are all written. A half of the
last place is dropped, as VBDOS drops it: `FORMAT(2.5, "0")` is `2`,
`FORMAT(2.55, "0.0")` is `2.5` (2.55 is a hair below, as a `DOUBLE`).
A number of 1e19 or more is written with 16 significant digits, as
`PRINT` shows it, then zeros. A date's mask:

| In the mask | Means |
|---|---|
| `d`, `dd` | the day, `dd` with a 0 in front below 10 |
| `ddd`, `dddd` | the day of the week's name, short (`Sat`) or long |
| `ddddd` | the date as `MM/dd/yyyy` |
| `m`, `mm` | the month; the minute just after `h` or `hh` |
| `M`, `MM` | the month |
| `mmm`, `mmmm` | the month's name, short (`Feb`) or long |
| `y`, `yy`, `yyyy` | the year's last two digits, or the year |
| `h`, `hh`, `H`, `HH` | the hour; with `AM/PM`, `A/P`, `t` or `tt` in the mask, `h` and `hh` from 1 to 12 |
| `n`, `nn` | the minute |
| `s`, `ss` | the second |
| `ttttt` | the time as `HH:mm:ss` |
| `t`, `tt` | `A` or `P`, `AM` or `PM` |
| `AM/PM`, `A/P` | in any case: the one before the slash before noon, the other after |

A run of a letter that means none of these (`yyy`) writes its first
letter as it is, and the rest as the shorter run they are. A second `%`
or `E` in a number's mask, or an `E` without a `+` or `-` after it, is
wrong: `FORMAT` gives `""` and sets `ERR` to 1 (ILLEGAL FUNCTION CALL);
else it sets `ERR` to 0.

## Data in the program

```basic
DIM level AS STRING, speed AS DOUBLE, i AS DOUBLE
RESTORE levels
FOR i = 1 TO 3
    READ level, speed
    PRINT level, speed
NEXT

levels:
DATA "EASY", 1, "NORMAL", 2, "HARD", 4
```

As in FreeBASIC:

- A `DATA` value is a constant: a number, a string, a `CONST`, or
  operators and the functions FreeBASIC works out before the program runs
  on them (`2 + 3`, `k * 2`, `CHR(65) + "b"`, `LEN("abc")`). The
  functions are those on numbers, `ASC`, `CHR`, `LEN`, `STR`, `RGB` and
  `RGBA`; anything else, such as a variable or `UCASE("a")`, is
  `?EXPECTED CONSTANT ERROR` before the program runs. So too for a
  `CONST`'s value.
- `DATA` stands in the main program itself, not in a `SUB` or
  `FUNCTION` (`?ILLEGAL INSIDE FUNCTIONS ERROR`) or a block (`?ILLEGAL
  INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK ERROR`).
- Every value is kept as text: a string as it is, a number as `STR`
  writes it (`1e3` is `"1000"`, `&HFF` is `"255"`, `2.5!` is `"2.5"`).
  `READ` gives a string variable that text and reads it into a number as
  FreeBASIC's run-time library does: into a `BYTE`, `SHORT` or `LONG` as
  `VALINT`, their unsigned types as `VALUINT`, the 64-bit ones as
  `VALLNG` and `VALULNG`, `SINGLE` and `DOUBLE` as `VAL`. So `1.7` read
  into an `INTEGER` is `1`, `"12abc"` is `12` and `"abc"` is `0`.
- `READ` past the last value gives a number `0` and a string `""`, not
  an error.
- `RESTORE label` goes to the first `DATA` after the label.

## The preprocessor

Before a program is checked, FreeBASIC's preprocessor reads it: lines
starting with `#` are its directives, and the macros they define are
replaced in the rest of the text. It works on programs only; at `READY.`
a line starting with `#` is a `?SYNTAX ERROR`. A directive is a line of
its own (after `:` it is `?EXPECTED END-OF-LINE ERROR`), and a `'` comment
may end it.

```basic
#define LIMIT 10
#define SQUARE(x) ((x) * (x))
#macro SHOW(label, value)
    PRINT label; ": ";
    PRINT value
#endmacro

#ifdef DEBUG
SHOW("limit", LIMIT)
#endif
PRINT SQUARE(LIMIT + 1)       ' 121
```

| Directive | Does |
|---|---|
| `#define NAME text` | `NAME` stands for the text from here on |
| `#define NAME(a, b) text` | a macro with parameters: `(` right after the name; at the call a blank may come before it |
| `#macro NAME(a, b)` ... `#endmacro` | a macro of several lines, each a statement of its own |
| `#undef NAME` | forgets a macro |
| `#ifdef NAME`, `#ifndef NAME` | the lines up to `#else`, `#elseif` or `#endif` count only if `NAME` is (not) defined |
| `#if expr`, `#elseif expr`, `#else`, `#endif` | the lines count only if the expression is true |
| `#include "FILE.BAS"` | reads the file in at that point, from device 8's `BASIC` folder if it is not where its name says (FreeBASIC's headers, such as `file.bi`); `#include once` skips a file already read |
| `#pragma once` | in an included file: it is read only once |
| `#print text` | shows the text when the program is read, before it runs |
| `#error text` | stops with `?TEXT ERROR` |
| `#assert expr` | stops with `?#ASSERT CONDITION FAILED ERROR` if the expression is false |
| `#line n` | the next line is line `n + 1`, for errors and `__LINE__` |
| `#lang "fb"` | accepted; another dialect (`"qb"`, `"fblite"`, `"deprecated"`) is a `?SYNTAX ERROR`: SIXTYFOUR BASIC is FreeBASIC's own dialect only |
| `#inclib`, `#libpath`, `#cmdline` | accepted and ignored: there is nothing to link |

In a macro's text, `#a` turns the argument `a` into a string and `a##b`
joins two pieces into one word. A last parameter written `rest...` takes
all the arguments left, commas included. A macro that uses itself is
`?RECURSIVE DEFINE NOT ALLOWED ERROR`; calling one with the wrong number
of arguments `?ARGUMENT COUNT MISMATCH ERROR`; defining one again with
other text, or naming one after a keyword, `?DUPLICATED DEFINITION ERROR`.

As in FreeBASIC:

- A macro's arguments have their macros replaced first, and only then
  are split at the commas: after `#define ARGS 1, 2`, `F(ARGS)` gives `F`
  two arguments. `#` and `##` take them so too: after `#define A 5`, `#a`
  of `A` is `"5"`.
- The `(` of a macro's arguments follows its name on the same line, not
  after a `_` line continuation. A macro with parameters written without
  it stays as it is, and its name is taken: declaring it (`DIM f`, `SUB
  f`, `CONST f`, a parameter, a label, `FOR f AS INTEGER`) is
  `?DUPLICATED DEFINITION ERROR`, naming it after `GOTO` or `DECLARE`
  `?EXPECTED IDENTIFIER ERROR`; a field or an `ENUM`'s member may have
  it. After `#undef` it is an ordinary name again.
- A macro whose text ends in the name of a macro with parameters calls it
  with the `(` that follows: after `#define X F`, `X(3)` is `F(3)`.
- A call a macro's text leaves open (its `(` not closed there) takes its
  other arguments from what follows the macro on its line: after
  `#define X F(`, `X 3)` is `F(3)`, and `W(X 4))` gives `W` `F(4)`. A
  `#macro` may end in one too. Without its `)` it is `?EXPECTED ')'
  ERROR`.

`#if` works out its expression as FreeBASIC does: whole numbers and
floating point, strings, `TRUE` and `FALSE`, the operators down to
`ANDALSO` and `ORELSE` (`+` and `&` join strings; `&` joins a number as
`STR` writes it), and `defined(NAME)`. A comparison gives -1 or 0. A name
that is no macro stands for itself as a string in capitals, so `#if MODE
= "FAST"` works after `#define MODE fast`. A string result counts as
false; comparing a string with a number is `?TYPE MISMATCH ERROR`. An
`#if` without its `#endif` is `?EXPECTED '#ENDIF' ERROR`, an `#else` or
`#endif` without its `#if` `?ILLEGAL OUTSIDE A COMPOUND STATEMENT ERROR`.

The preprocessor reads the program's text before the program is
checked, as C's does, and knows only its macros: `#ifdef`, `defined()`,
`#if` and `__FB_EVAL__` do not see the program's variables, `CONST`s,
`TYPE`s and procedures (FreeBASIC, which preprocesses while it compiles,
counts those as defined). A name that is no macro in `__FB_EVAL__` is
`?EXPECTED CONSTANT ERROR`, a `CONST` too.

`#if`, `#assert` and `__FB_EVAL__` call no functions, conversions
included: `SIN(0)`, `LEN("abc")` and `CINT(2.5)`, which FreeBASIC works
out there, are `?EXPECTED CONSTANT ERROR`; so are `SIZEOF(x)` of a
variable or `TYPE` and `TYPEOF(x) = INTEGER`, which need the program's
names, while the preprocessor sees only its text. `SIZEOF` of a built-in
type is known there, with FreeBASIC's sizes, as its `fblimits.bi` asks
`#if sizeof(integer) = sizeof(longint)`: a number type, `BOOLEAN`,
`STRING` (24), `ZSTRING` (1), `INTEGER<bits>`, `CONST` before one, and
any pointer (8, `ANY PTR` too). A
preprocessor expression is made of numbers, strings, macros and
operators only; `__FB_64BIT__` and the other macros say what a program
needs to know. So `LOBYTE` and the other macros that stand for
conversions (below) do not work there either.

`__FB_ARGC__`, the count of the main program's arguments with its own
name, is a `LONG` variable of the main program's, as in FreeBASIC: 1,
as a program here is given none. It may be changed (`__FB_ARGC__ = 5`),
is no constant (`CONST c = __FB_ARGC__` is `?EXPECTED CONSTANT ERROR`,
so is `#if __FB_ARGC__ = 1`), is not seen in a `SUB` (`?VARIABLE NOT
DECLARED ERROR`), and cannot be declared again or `#define`d
(`?DUPLICATED DEFINITION ERROR`); `#ifdef __FB_ARGC__` holds.
`__FB_ARGV__`, a `ZSTRING PTR PTR` alike, points to the arguments, here
only the program's name, `*__FB_ARGV__[0]` (its file's, `"GAME.BAS"`),
and a 0 after it, in memory the program took. `COMMAND(n)` gives the
same as text, as FreeBASIC's does: `COMMAND(0)` the program's name,
`COMMAND(1)` and up an argument, `COMMAND` or `COMMAND(-1)` all of them,
all `""` here. `defined` is a
keyword in a program too, as in FreeBASIC: `DIM defined` is
`?DUPLICATED DEFINITION ERROR`, `PRINT defined(a)` `?EXPECTED
END-OF-LINE ERROR`.

A file is included again each time it is named, as in FreeBASIC, unless
`ONCE` or `#pragma once` says otherwise. A name not found where it says
(the current directory of the drive the program was loaded from, unless
it starts with `/`) is looked for in the `BASIC` folder of device 8,
whichever drive is selected, as fbc looks in
its `inc` folder. FreeBASIC 1.10.1's own headers are there, as fbc has
them: `file.bi` (see [Drives and files](#drives-and-files)),
`datetime.bi` (see [Dates and times](#dates-and-times)), `string.bi` (see
[Formatted text](#formatted-text)), `vbcompat.bi` (Visual Basic's
names: `vbTab`, `vbCrLf`, `vbSunday`, `vbDirectory` and the like, with
the four headers it includes; `vbNewLine` is `vbLf`, as the Windows
macros are not defined), `dir.bi`
(`fbDirectory` and the other attributes) and `fblimits.bi`
(`FB.MAX_VALUE_INTEGER` and the other limits) and `fbgfx.bi` (the
graphics constants, the `EVENT` and `IMAGE` records, the key scan codes,
in the namespace `FB`). SIXTYFOUR OS's own `tvision.bi` is there too: Turbo
Vision's windows for BASIC programs, with the files of its `TVISION`
folder (see [Turbo Vision in BASIC](tvision-basic.md)).

FreeBASIC's own macros are defined, with fbc 1.10.1's values:

| Macro | Value |
|---|---|
| `__FB_VERSION__`, `__FB_VER_MAJOR__`, `__FB_VER_MINOR__`, `__FB_VER_PATCH__` | `"1.10.1"`, 1, 10, 1 |
| `__FB_SIGNATURE__`, `__FB_BUILD_DATE__`, `__FB_BUILD_DATE_ISO__`, `__FB_BUILD_SHA1__` | fbc's |
| `__FB_LANG__`, `__FB_BACKEND__`, `__FB_FPU__`, `__FB_FPMODE__` | `"fb"`, `"gcc"`, `"x87"`, `"precise"` |
| `__FB_64BIT__`, `__FB_X86__`, `__FB_MAIN__` | defined, without a value |
| `__FB_ERR__` | 799: every run-time check is on, as with fbc's `-exx` |
| `__FB_OPTION_...__`, `__FB_OUT_EXE__`, `__FB_DEBUG__`, `__FB_MT__`, `__FB_GCC__` and the others | as fbc sets them for a program |
| `__FILE__`, `__FILE_NQ__`, `__PATH__`, `__LINE__` | the file, its directory and the line, where they are written |
| `__DATE__`, `__DATE_ISO__`, `__TIME__` | when the program is read: `"12-06-2026"`, `"2026-12-06"`, `"14:05:09"` |
| `__FUNCTION__`, `__FUNCTION_NQ__` | the name of the procedure they are in, as FreeBASIC writes it (`"T.M"`, `"T.P.property.get"`, `"__FB_MAINPROC__"` outside any), as a string or as a name |

The Windows macros (`__FB_WIN32__`, `__FB_PCOS__`) are not defined: a
program sees that it is not running on Windows.

FreeBASIC's macros with parameters are defined too. Some are ordinary
macros, with fbc's text: they may be taken away with `#undef`, but not
defined again (`?DUPLICATED DEFINITION ERROR`, even with the same text).

| Macro | Stands for |
|---|---|
| `RGB(r, g, b)` | `culng((culng(cubyte(r)) shl 16) or (culng(cubyte(g)) shl 8) or culng(cubyte(b)) or (&hFF000000ul))` |
| `RGBA(r, g, b, a)` | the same with `(culng(cubyte(a)) shl 24)` for the alpha |
| `LOBYTE(x)`, `HIBYTE(x)` | `(cuint(x) and &h000000FF)`, `((cuint(x) and &h0000FF00) shr 8)` |
| `LOWORD(x)`, `HIWORD(x)` | `(cuint(x) and &h0000FFFF)`, `((cuint(x) and &hFFFF0000u) shr 16)` |
| `__FB_MIN_VERSION__(major, minor, patch)` | whether fbc's version is at least that: -1 or 0, of `__FB_VER_MAJOR__` and the others only, so it works in `#if` |
| `BIT(x, n)` | `(((x) and (cast(typeof(x), 1) shl (n))) <> 0)`: whether bit n of x is set |
| `BITSET(x, n)`, `BITRESET(x, n)` | `((x) or (cast(typeof(x), 1) shl (n)))`, `((x) and not (cast(typeof(x), 1) shl (n)))` |

`OFFSETOF(type, field)` is defined with fbc's text too: the field's
offset in bytes. `ASSERT(e)` and `ASSERTWARN(e)` stand for nothing,
as in fbc without `-g` or `-eassert`. `VA_ARG` and `VA_NEXT` are defined,
but using one is `?UNSUPPORTED STATEMENT IN -GEN GCC MODE ERROR`, as in a
64-bit fbc. At `READY.`, where there is no preprocessor, only `RGB` and
`RGBA` are there, built in.

The others are worked out by the preprocessor itself. Their arguments
are read as any macro's, so `#define LIST a, b` makes
`__FB_ARG_COUNT__(LIST)` 2. An empty argument counts as left out:
`__FB_JOIN__(, x)` is `?ARGUMENT COUNT MISMATCH ERROR`, as is a wrong
number of arguments.

| Macro | Stands for |
|---|---|
| `__FB_QUOTE__(arg)` | the argument as a string, `$"arg"`, a quote in it written twice; `""` for none |
| `__FB_UNQUOTE__(arg)` | the text of a string, `"text"` or `$"text"`, `""` in it turned into `"`; anything else as it is |
| `__FB_EVAL__(expr)` | the expression's value, worked out as `#if` does: `3`, `2.5`, `true`, `$"ab"`; nothing for none; `?SYNTAX ERROR` for what follows it |
| `__FB_IIF__(cond, a, b)` | `a` if the condition, worked out so, is a number other than 0 or `TRUE`, else `b` |
| `__FB_JOIN__(a, b)` | the two, one right after the other: `__FB_JOIN__(x, 1)` is `x1` |
| `__FB_ARG_COUNT__(args...)` | how many arguments it is given: `()` is 0, `(,)` 2 |
| `__FB_ARG_EXTRACT__(n, args...)` | the argument at place `n` among the rest, counted from 0; nothing past the last. `n` is worked out as `__FB_EVAL__` does and must give a whole number of 0 or more (`?SYNTAX ERROR` otherwise) |
| `__FB_ARG_LEFTOF__(arg, sep [, ret])` | the words of `arg` (split at its blanks) before the first that is `sep`, in either case, one blank between them; `ret` if there are none |
| `__FB_ARG_RIGHTOF__(arg, sep [, ret])` | the same with the words after it |
| `__FB_UNIQUEID_PUSH__(id)` | nothing: makes a new name no other has, the newest under `id` (`id` is told apart in its case) |
| `__FB_UNIQUEID__(id)` | the newest name under `id`, `Lt_0000`, `Lt_0001` and on (FreeBASIC's numbers differ, as it counts its own names too); nothing if there is none |
| `__FB_UNIQUEID_POP__(id)` | nothing: forgets the newest name under `id`; `?SYNTAX ERROR` if there is none |

`__FB_QUERY_SYMBOL__`, which asks about the program's variables and
types, is not defined, as the preprocessor does not know them.

## Built-in functions

| Kind | Functions |
|---|---|
| Numbers | `ABS`, `SGN`, `INT` (down), `FIX` (towards zero), `FRAC` (what `FIX` drops), `SQR`, `SIN`, `COS`, `TAN`, `ASIN`, `ACOS`, `ATN`, `EXP`, `LOG`, `RND` (0 up to 1, see below) |
| Strings | `LEN` (of a number, its size in bytes, as fbc's `SIZEOF`: `LEN(TRUE)` is 1, `LEN(5)` 8), `LEFT`, `RIGHT`, `MID(s, start, length)`, `INSTR([start,] s, [ANY] find)` (with `ANY`, any of find's characters), `INSTRREV(s, [ANY] find [, start])` (the last one at start or before; -1, as left out, is the end), `UCASE`, `LCASE`, `LTRIM`, `RTRIM`, `TRIM`, `SPACE(n)`, `STRING(n, c)` |
| Converting | `STR(n)` (no space in front: `STR(5)` is `"5"`; a string stays itself), `VAL(s)`, `VALINT(s)`, `VALLNG(s)`, `VALUINT(s)`, `VALULNG(s)` (see below), `CHR(code)`, `ASC(s)`, `HEX(n)`, `OCT(n)`, `BIN(n)`; to a type: `CBYTE`, `CUBYTE`, `CSHORT`, `CUSHORT`, `CINT`, `CUINT`, `CLNG`, `CULNG`, `CLNGINT`, `CULNGINT`, `CSNG`, `CDBL`, `CSIGN`, `CUNSG`, `CAST(type, x)` (see below) |
| Choosing | `IIF(condition, yes, no)` (see below) |
| Time | `TIMER` (seconds since start-up, to 1/60 s), `TIME` (the clock's time, `"hh:mm:ss"`), `DATE` (its date, `"mm-dd-yyyy"`, as in FreeBASIC) |
| Sizes | `SIZEOF(type)` or `SIZEOF(x)`, and `LEN(type)` (see below) |
| System | `FRE` (free bytes in the BASIC area), `ERR` (the number of the last error, 0 if none), `ERL` (its line), `ERFN` and `ERMN` (the procedure's and file's names; see "Handling errors") |

`SIZEOF` gives the bytes a type, or a value's type, takes in FreeBASIC
on a 64-bit machine, an `INTEGER` known before the program runs (it may
be a `CONST`'s value or an array field's bound). Nothing in SIXTYFOUR OS
lays memory out so, but a program written for fbc gets the numbers it
expects:

- a number its size (`BYTE` 1 ... `LONGINT`, `INTEGER` and `DOUBLE` 8),
  a `BOOLEAN` 1;
- a `STRING` 24, fbc's descriptor; a `STRING * n` n + 1, for the zero
  byte fbc keeps after it; a `ZSTRING * n` n, a `ZSTRING` alone 1; `ANY`
  0;
- a record its fields, each at the next place its alignment allows (its
  size for a number, 8 for a `STRING`, 1 for a `STRING * n`, its
  fields' largest for a record; `FIELD = n` caps it at n), the whole
  padded to the largest alignment: `TYPE T` with `a AS BYTE` and `b AS
  DOUBLE` is 16, with `FIELD = 1` 9. Bit fields share their bytes (see
  [Bit fields](#bit-fields)). A base comes first, `OBJECT` takes 8
  bytes, an array field its elements, one a `REDIM` sizes 48 bytes plus
  24 per dimension (fbc's descriptor);
- of a value, its type's size, worked out as fbc does: `SIZEOF(n + 1)`
  for a `BYTE` `n` is 8 (an `INTEGER`), `SIZEOF(a)` of a whole array one
  element's. A string known before the program runs counts its
  characters and fbc's zero byte (`SIZEOF("ab")` is 3, also `"a" + "b"`
  and `CHR(65, 66)`); any other `STRING` value is 24.

As in fbc, a type is read first: a type's keyword, or a name that is a
`TYPE`'s (even if a variable has it too), or `Type.field` for the
field's size (`Type.field + 1` is `?EXPECTED ')' ERROR`). `LEN` of a
type is the same as `SIZEOF`; `LEN` of a value that is no string gives
its `SIZEOF` too (a record's, unless an `OPERATOR LEN` takes it),
`LEN` of a `STRING * n` n. `SIZEOF()` is `?EXPECTED EXPRESSION ERROR`,
`SIZEOF(INTEGER, 2)` `?EXPECTED ')' ERROR`, a name of nothing `?VARIABLE
NOT DECLARED ERROR`.

`RND` gives the numbers FreeBASIC's own generators give, so a program
seeded the same way gets the same numbers. `RANDOMIZE seed` restarts the
Mersenne Twister from `seed`, and `RANDOMIZE` alone (or `RANDOMIZE -1`)
from the timer; before any `RANDOMIZE`, `RND` starts as `RANDOMIZE 0`
does. `RANDOMIZE seed, algorithm` picks another of FreeBASIC's generators:
1 the C library's (as on Windows), 2 a fast one, 3 the Mersenne Twister,
4 QBASIC's (where `RND` of a negative number restarts it from that number);
5, which in FreeBASIC asks the operating system for random numbers, is the
Mersenne Twister started from the timer. `RND(0)` gives the last number
again.

Numbers print as FreeBASIC prints them: up to 16 significant digits, as
`0.3333333333333333`, `1234567890123456`, `1e+020` and `1e-005`.

`VAL` reads a number from the start of a text as FreeBASIC on Windows
does, and ignores what follows: spaces first, then `&H`, `&O`, `&B` or `&`
(octal) and digits, or a decimal number with a sign, a point and an
exponent written `E` or `D` (`VAL("1d2")` is `100`); `INF` and `NAN` are
an infinity and a NaN, `"0x10"` is `0`. Without a number it is `0`.
`VALLNG` and `VALULNG` read a whole number into a `LONGINT` or
`ULONGINT` (a point ends it: `VALLNG("1.9")` is `1`); `VALINT` and
`VALUINT` read one into a `LONG` or `ULONG`, a decimal number past
4294967295 counting as 4294967295 (`VALINT("9999999999")` is `-1`).

`CHR(code, ...)` gives a character for each of up to 32 codes, each cut
to its lowest byte (`CHR(300)` is `CHR(44)`), as is the code of
`STRING(n, code)`. (fbc counts a constant code past 255 as 255, a bug;
see "Where fbc has a bug".) `ASC` gives a `ULONG`, which prints without a space in
front.

`CINT(x)` and its kin convert a value to a type: `CBYTE` to `BYTE`,
`CUBYTE` to `UBYTE`, and so on through `CSHORT`, `CUSHORT`, `CINT`
(`INTEGER`), `CUINT` (`UINTEGER`), `CLNG` (`LONG`), `CULNG`, `CLNGINT`,
`CULNGINT`, `CSNG`, `CDBL` and `CBOOL` (`BOOLEAN`). `CINT<bits>(x)` and `CUINT<bits>(x)` take
the size, a constant 8, 16, 32 or 64 (`CINT<8>(200)` is -56), and
`CAST(type, x)` any type: a number's, `STRING`, or a `TYPE`'s
(`CPTR(type, x)` is `CAST` that is meant for pointers: see
"Pointers"). As in
FreeBASIC, a number converts as a variable of the type takes it: rounded,
halves to even, and kept to the bits the type holds (`CBYTE(200)` is -56,
`CINT(2.5)` is 2); a string is read as `READ` reads one (`CINT("12abc")`
is 12). A number does not become a string (`CAST(STRING, 5)` is `?TYPE
MISMATCH ERROR`). A record converts only by a `CAST` of its
`TYPE` to exactly that type, or to its own `TYPE`. `CSIGN` and `CUNSG`
give the signed or unsigned type of a value's size (`CUNSG(-1)` is
18446744073709551615); a floating-point number or a string stays as it
is. A conversion to
the type a value has already changes nothing: `CINT(n)` of an `INTEGER`
`n` given to a `BYREF` parameter passes `n` itself. Such a conversion,
or one that changes only the sign of a whole number of its size, may be
assigned to, swapped or read into as its variable: `CINT(n) = 5` and
`CUNSG(n) = -1` set `n`; any other conversion there, or alone as a
statement, is `?INVALID DATA TYPES ERROR`. Of constants, the conversions are constants.

`IIF(condition, yes, no)` gives `yes` if the condition is not 0, else
`no`, working out only the one it gives. Both must be numbers, strings,
or records of one `TYPE` (else `?INVALID DATA TYPES ERROR`, as is a
string as the condition and `IIF` as a statement); two numbers give the
higher of their types, as an operator does (`IIF(c, 1, 2.5)` is a
`DOUBLE`). A record's fields may follow: `IIF(c, a, b).x`. As in
FreeBASIC, with a constant condition `IIF` is the value it picks, which
need not be of the other's type (`IIF(0, 1, "a")` is `"a"`): so
`IIF(1, n, d) = 5` sets `n`.

## At READY.

Besides any BASIC statement, the prompt keeps today's commands as
statements:

| Statement | Does |
|---|---|
| `HELP` | lists the statements and functions |
| `SHOW DRIVES` / `SHOW PCI` / `SHOW USB` | lists the hardware (fixed words, not strings) |
| `SHOW DISPLAYS` | lists the displays: device ID and its alias, extension, memory, the mode each shows now and its model |
| `SHOW DISPLAY "PCI 00:02.0"` | one display by its device ID or the ID's alias (`SHOW DISPLAY "RUHS"`), in any case: what `SHOW DISPLAYS` lists of it, the largest bitmap that is a real mode on it (for each depth, where they differ: `4096X4096 (8 16)  4096X3840 (32)`), its depths and its modes, with the depths a mode is real in after it where it is not all of them: `2560X1600 (8 16)` |

`SHOW DRIVES` lists each disk with its number, controller, size and
partition table, the device numbers of its FAT32 and FAT16 partitions, and its
model.

### Sound

Apart from FreeBASIC's `BEEP` these are SIXTYFOUR OS's own. A program
writes them as `SixtyFour.Play` and so on; at READY. `PLAY` will do.

```basic
SixtyFour.Instrument(1, "PIANO")
SixtyFour.Instrument(2, "BASS")
SixtyFour.Play(1, "T120 O4 C E G >C")
SixtyFour.Play(2, "T120 O2 C2 G2")
```

| Statement | Does |
|---|---|
| `SixtyFour.Play([channel,] notes)` | plays a string of notes on a channel, 1 to 16 (1 if none is given), and goes on at once: the music plays in the background. Notes for a channel that is still playing come after those; strings for several channels given one after the other start together. Channel 10 has the drums. A mistake in the string is `?ILLEGAL FUNCTION CALL ERROR`, and none of it plays |
| `SixtyFour.PlayFile(file)` | plays a file in the background: a tune (`.MID`) or recorded sound (`.WAV`: 8, 16 or 24 bits, mono or stereo, at any rate). A tune comes in place of the one that plays, and makes every channel a piano first; up to eight sounds play at once, with music, and one more is not heard. The whole file is kept in memory while it plays. Any other file is `?FILE TYPE MISMATCH ERROR`. Used for its value, as in `IF SixtyFour.PlayFile("TUNE.MID") <> 0 THEN`, it gives 0, or the error's number (also in `ERR`) instead of stopping the program. At READY. the name needs no quotes: `PLAYFILE TUNE.MID` |
| `SixtyFour.Instrument(channel, which)` | what plays that channel's next notes: one of General MIDI's instruments by number (1 to 128) or name. Part of the name will do, the first that has it is taken: `"ORGAN"` is 17, `DRAWBAR ORGAN`. There is one sound for each family of eight, so some sound alike |
| `SixtyFour.Sound(hz, ms)` | a plain tone, 20 to 20000 Hz, in place of the one that plays. Goes on at once; `SixtyFour.Sound(0, 0)` ends it |
| `SixtyFour.Silence()` | ends all sound, and makes every channel a piano again |
| `SixtyFour.Playing([channel])` | how much music is still to play, on one channel, or on all and from files: not 0 until it has ended |

The notes, as in QBasic's `PLAY`; capitals or not, blanks between them or
not:

| Letters | Mean |
|---|---|
| `C` `D` `E` `F` `G` `A` `B` | a note; `#` or `+` after it is sharp, `-` flat; then its length: `C8` is an eighth, `C` one of `L`'s. A dot makes it half as long again |
| `N n` | a note by number, 1 to 84 (1 is the C of octave 0); 0 is a pause |
| `P n`, `R n` | a pause, as long as a note of that length |
| `O n`, `<`, `>` | the octave, 0 to 8: 4, at first, starts with middle C; one lower; one higher |
| `L n` | how long notes are: 1 a whole note, 4 a quarter (at first), up to 64 |
| `T n` | the tempo: 32 to 255 quarter notes a minute; 120 at first |
| `V n` | how loud, 0 to 127; 100 at first |
| `ML`, `MN`, `MS` | notes sound for all of their length, for seven eighths (at first), for three quarters. `MB` and `MF` do nothing |

On channel 10 each note is a drum, General MIDI's: `O2 C` is the bass drum,
`O2 D` the snare, `O2 F#` the closed hi-hat, `O2 A#` the open one.

A channel keeps its octave, length, tempo and the rest for its next string.
Music plays on after its program has ended; STOP (CTRL+ESC) ends it, at
READY. too, and so do an error in a program, `RUN` and `NEW`. Each screen has
its own, and is heard while another is shown. Without sound hardware nothing
is heard, and music takes no time.

### The wedge

A line typed at READY. that starts with `@`, `/` or `^` is a disk command,
as the wedge of JiffyDOS and CMD's drives had them on the C64. None of
those characters can start a statement, so the wedge never takes a line
BASIC would run.

| Command | Does |
|---|---|
| `@` | shows the drive status, `00, OK,00,00`; reading it makes it 00 again |
| `@$` / `@$:*.BAS` / `@$:GAMES/` | lists the current directory, the entries that match, or another directory (as `SixtyFour.Dir()`) |
| `@#9` / `@#` | selects device 9 / shows the device selected, `08` |
| `@CD:GAMES` / `@CD:..` / `@CD//` / `@CD` | changes directory, goes up, goes to the top (CMD's `//`, also in paths: `@CD//GAMES`) / shows the current directory |
| `@S:OLD.TXT` / `@S:A.TXT,B*.BAS` | scratches (deletes) files, several separated by commas, `*` and `?` as in `@$`; says how many: `01, FILES SCRATCHED,03,00`. A file that is not there is no error, as on a 1541: none is scratched |
| `@R:NEW.TXT=OLD.TXT` | renames, the new name first, as on a Commodore drive |
| `@C:COPY.TXT=OLD.TXT` | copies; an existing `COPY.TXT` is replaced |
| `@MD:SAVES` / `@RD:SAVES` | makes / removes a directory |
| `@T:README.TXT` | shows a text file; control characters show as dots, STOP stops it |
| `/GUESS.BAS` | loads a program, as `LOAD "GUESS.BAS"` |
| `^GUESS.BAS` | loads it and runs it if it loaded |

As on the C64, the command may be in quotes (`@"S:OLD.TXT"`), spaces may
follow the `@`, a drive's `0` may come before the colon (`@S0:OLD.TXT`),
and only the first letter of the word counts (`@SCRATCH:OLD.TXT`; `CD`,
`MD` and `RD` are whole words). The names are paths, from the current
directory, and may hold spaces.

A command that worked prints nothing. One that did not prints its status,
which `@` shows again until it is read. The numbers are those of
Commodore's drives:

| Status | When |
|---|---|
| `01, FILES SCRATCHED,nn,00` | after `@S`, with the number scratched |
| `20, DISK ERROR` | the drive could not be read or written |
| `26, WRITE PROTECT ON` | the file is read-only |
| `30, SYNTAX ERROR` | `@R` or `@C` without `NEW=OLD`, `@#` without a number |
| `31, SYNTAX ERROR` | no such command |
| `32, SYNTAX ERROR` | the command or a path is too long |
| `33, SYNTAX ERROR` | a name a new file or directory cannot have |
| `34, SYNTAX ERROR` | no name given |
| `39, PATH NOT FOUND` | `@CD` to a directory that is not there |
| `60, WRITE FILE OPEN` | the file is open |
| `62, FILE NOT FOUND` | no such file |
| `63, FILE EXISTS` | the new name is taken |
| `64, FILE TYPE MISMATCH` | a directory where a file belongs, or the other way round |
| `70, NO CHANNEL` | too many files open |
| `71, DIRECTORY NOT EMPTY` / `71, DIRECTORY IN USE` | `@RD` of a directory that holds something / of the current one |
| `72, DISK FULL` | no room left |
| `74, DRIVE NOT READY` | no drive with that device number |

STOP during `@$` or `@T` prints `?BREAK`, and `/` and `^` report as `LOAD`
does (`?FILE NOT FOUND ERROR`): those are BASIC's, not the drive's.

### Completing names

TAB at the end of a line typed at READY. completes the name of a file or
directory being typed in it:

- after a wedge command that takes names: `@CD:`, `@MD:` and `@RD:` take
  directories only; `@$:`, `@S:`, `@T:`, `@R:` and `@C:` take both, also
  after the `,` of `@S` and the `=` of `@R` and `@C`;
- after `/` and `^`;
- in a string left open, whatever the statement: `LOAD "GU`, `OPEN "RE`,
  `CHDIR "GA`.

TAB types in what all the names that fit go on with, and a `/` after a
directory when it is the only one that fits, so that the next TAB goes on
inside it. A name may start with a directory (`@CD:GAMES/SA`, `LOAD
"/GAMES/BR`). When several names fit and none would add a letter, TAB
lists them under the line, in columns, and types the line again after
them. Nothing fits: nothing happens.

Names fit whether typed in capitals or not; the letters TAB adds are in
the case of the last letter typed (`@cd:ga` becomes `@cd:games/`), in
capitals when none was. Hidden and system files are left out, as `@$`
leaves them out. TAB anywhere but at the end of the line does nothing,
and `INPUT` in a program does not complete.

### The SixtyFour namespace

A program reads names as FreeBASIC does: SIXTYFOUR OS's own commands
(`BORDER`, `CLR`, `HELP`, `INSTRUMENT`, `LOAD`, `PLAY`,
`PLAYFILE`, `SHOW`, `SILENCE`, `SOUND`) are no keywords
there, and may be variables or procedures
(`DIM border AS INTEGER`). What a program can use of them is in the
`SixtyFour` namespace, with the values the command takes at READY., in
parentheses; a statement may leave those out, as FreeBASIC's may:

| Member | Does |
|---|---|
| `SixtyFour.Dir(["*.BAS"])` | lists the directory, as `@$` at READY. |
| `SixtyFour.Device(9)` / `SixtyFour.Device()` | selects a drive by its device number / gives it, or as a statement prints it; `DEVICE` is a name everywhere else, at READY. too |
| `SixtyFour.Border(colour)` | the border's colour |
| `SixtyFour.Play()`, `SixtyFour.PlayFile()`, `SixtyFour.Instrument()`, `SixtyFour.Sound()`, `SixtyFour.Silence()`, `SixtyFour.Playing()` | music and tones: see "Sound" |
| `SixtyFour.Show("DRIVES")` | lists the hardware: `"DRIVES"`, `"PCI"`, `"USB"` or `"DISPLAYS"`, in either case, worked out as the program runs; any other is `?ILLEGAL FUNCTION CALL ERROR` |
| `SixtyFour.Show("DISPLAY", "PCI 00:02.0")` | one display, as `SHOW DISPLAY` at READY.; an unknown ID, a missing one, or an ID after another word is `?ILLEGAL FUNCTION CALL ERROR` |

A name the namespace does not have is `?UNDEFINED SYMBOL ERROR`, and a
statement used for a value (`x = SixtyFour.Border`) `?TYPE MISMATCH
ERROR`. The namespace works at READY. too.

Today's `PEEK ADDR` command becomes the function: `? PEEK($10000)`, and
today's `RUN NAME` becomes `LOAD "NAME.PRG"` and `RUN`.

## Errors

Errors use FreeBASIC's wording in the C64's shape: a question mark,
capitals, the word `ERROR`, and where it happened. Errors found before a
program runs use the messages of FreeBASIC's compiler, errors while it runs
FreeBASIC's run-time errors. At the prompt there is no place:

```text
?DIVISION BY ZERO ERROR
?SYNTAX ERROR IN GUESS.BAS LINE 12
?OUT OF BOUNDS ARRAY ACCESS ERROR IN MAZE.BAS LINE 40
```

Errors marked *before* are found by `RUN` before the program starts; the
others while it runs. Those have a number, which `ERR` gives: FreeBASIC's
for its errors, from 1000 up for SIXTYFOUR OS's own (FreeBASIC's manual
keeps high numbers free for them). The numbers never change.

### Handling errors

As in FreeBASIC, a program can take its errors itself:

```basic
ON ERROR GOTO trouble
OPEN "SCORES.TXT" FOR INPUT AS #1
PRINT "OPENED"
END
trouble:
DIM e AS INTEGER = ERR
PRINT "ERROR"; e; "IN LINE"; ERL
```

- `ON ERROR GOTO label` makes `label` the handler: an error at run time
  then jumps there from wherever it happens, also from deep inside
  `SUB`s and `FUNCTION`s, which are abandoned on the way (variables
  freed, no destructor run, as FreeBASIC's jump does). Every error the
  program can cause but STOP goes to the handler, as with FreeBASIC's
  error checking on (`-e`, `-exx`), which this interpreter always has.
  `ON ERROR GOTO 0` removes the handler; without one an error ends the
  program.
- The handler stays the handler while it runs: an error in it jumps to
  it again. There is no `RESUME` (as in FreeBASIC's own dialect: `?ONLY
  VALID IN -LANG DEPRECATED OR FBLITE OR QB ERROR`); a handler ends the
  program or goes on with a `GOTO`.
- Inside a `SUB` or `FUNCTION`, `ON LOCAL ERROR GOTO label` sets a
  handler until it returns, then the one before comes back. `ON ERROR
  GOTO` there sets the program's handler, with a label in the procedure:
  once it returns the program has none (FreeBASIC's would jump into the
  ended procedure). `ON LOCAL ERROR` in the main program is `?SYNTAX
  ERROR`.
- `ERR` is the error's number, `ERL` its line. As in FreeBASIC, the
  statements that write or read (`PRINT`, `WRITE`, `INPUT`, `LINE INPUT`,
  `OPEN`, `CLOSE`, `LOCATE`, `REDIM`) set `ERR` to 0 when they work, so
  `PRINT "ERROR"; ERR` shows 0: keep `ERR` in a variable first, as above.
  `ERR = n` sets it.
- `ERFN` and `ERMN` are `ZSTRING PTR`s to the names of the running
  procedure, in capitals (`*ERFN` is `"SHOW"`; `""` in the main program),
  and of its file (`"GAME.BAS"`, or the `#INCLUDE`d file), as a FreeBASIC
  program compiled with `-exx` gives them; both `""` at READY. In a
  handler they name the handler's procedure, also when the error came
  from a procedure it called (where FreeBASIC's program crashes).
- `ERROR n` raises error `n` (rounded): `ERROR 2` is `?FILE NOT FOUND
  ERROR`, a number no error has `?ERROR n`. It goes to the handler like
  any other.

FreeBASIC reads a program once, from the top, and reports the first error
it meets; so does `RUN`. A line that cannot be read is checked up to where
it goes wrong, and something wrong before that comes first: `PRINT x(` is
`?ARRAY NOT DIMENSIONED ERROR` for a variable `x` without indexes,
`?VARIABLE NOT DECLARED ERROR` for one never declared, and `?EXPECTED
EXPRESSION ERROR` for an array.

| Error | When |
|---|---|
| `SYNTAX` | the line cannot be read as BASIC (`x = CLS`); more after a `TYPE`'s first line (`TYPE t FIELD = 1 AS INTEGER`); also, *before*: `RETURN value` where there is no result (a `SUB`, a property's setter) or `PROPERTY = value` in a setter, a value put into a `FUNCTION`, a call of something that is no `SUB`, a `SUB` used as a value; a member procedure that is not `STATIC` written `CONSTRUCTOR` or `DESTRUCTOR` after its parameters, and `EXPORT` after that; an `EXTERN` block of a kind fbc does not know; `[` after a `FUNCTION`'s value, a run-time function's, an operation or a property (`f()[0]`, `LEFT(s, 2)[0]`, `(s + "c")[0]`), or a value put into a character of an `IIF`; *before*: what follows the expression in `__FB_EVAL__`, `defined()` in it, a place in `__FB_ARG_EXTRACT__` that is no whole number of 0 or more, `__FB_UNIQUEID_POP__` with no name under its id |
| `EXPECTED EXPRESSION` | a value missing where one belongs (`x =`, `PRINT 1 +`, `ABS()`); an index left out (`a(, 1)`), or an argument of most built-in functions (`MID(, 1)`); a bare `RETURN` in a `FUNCTION` or a property's getter; `+=` and the like on a property; empty parentheses after a property that is set (*before*) |
| `EXPECTED IDENTIFIER` | `AS name` where no `TYPE` seen there has that name; anything but a name where `DIM`, `REDIM`, `GOTO` or a `TYPE`'s field wants one (`DIM ~ AS INTEGER`, `GOTO )`, `SUB T.(k AS INTEGER)`); no name after a `.` (`r. = 1`); `ERASE` without an array, or a `,` with none after it; `UBOUND(, 1)`; no name after `FOR` (`FOR (n) = ...`, `FOR 5 = ...`); `INPUT` or `READ` into a property or member `FUNCTION`; a keyword, number or nothing where a `TYPE`'s name goes (`TYPE TO`, `TYPE 5`, `DIM x AS TO`); a sign or nothing where a reference's variable goes (`DIM BYREF r AS INTEGER = -i`) (*before*); `DIM`, `VAR`, `STATIC`, `REDIM` or `EXTERN` without a name (*before*); `SUB`, `FUNCTION` or `DECLARE` without a name; the name of a macro with parameters, written without them, after `GOTO` or `DECLARE` (*before*) |
| `EXPECTED '('` | a built-in function such as `ABS` or `LEN` without its parentheses; `SPC` or `TAB` without them (*before*) |
| `EXPECTED ';'` | anything but `;` after `SPC(n)`, `TAB(n)` or `USING`'s format, or between `USING`'s values (*before*) |
| `EXPECTED FILE NUMBER EXPRESSION` | `#` without a number after it (`WIDTH #`) (*before*) |
| `ILLEGAL SPECIFICATION` | a value for an array parameter to pass when left out, other than `= ANY`; a `BYVAL` parameter of `STRING * n` or `ZSTRING * n`, an array parameter of `STRING * n`, or a parameter of a `TYPE` alias of one; a parameter whose type is no type (`SUB f(a AS TO)`, `SUB f(a AS Nope)`) (*before*) |
| `FIXED-LENGTH STRING COMBINED WITH BYREF (NOT SUPPORTED)` | a parameter of `STRING * n` or `ZSTRING * n`, but `BYVAL` or an array; a reference of one (*before*) |
| `FIXED-LEN STRINGS CANNOT BE RETURNED FROM FUNCTIONS` | a `FUNCTION`, `PROPERTY` or `OPERATOR` that gives a `STRING * n` or `ZSTRING * n` (*before*) |
| `PARAMETER CANNOT BE OPTIONAL` | a value to pass when left out for a `PROPERTY`'s parameter or an `OPERATOR`'s operand (*before*) |
| `LOCAL SYMBOLS CAN'T BE REFERENCED` | a variable of the main program's own, not `SHARED`, in a parameter's value or a field's starting value; a `STATIC` variable of the main program for a `DIM SHARED BYREF` (*before*) |
| `REFERENCE NOT INITIALIZED` | a `DIM BYREF` or `STATIC BYREF` without `= variable` (*before*) |
| `ARRAY OF REFERENCES - NOT SUPPORTED YET` | dimensions after a reference's name, `DIM BYREF r(2) ...`, `REDIM BYREF r(2)` (*before*) |
| `EXPECTED POINTER` | `*` before something that is no pointer; an image that is no pointer or array (`PUT (0, 0), n`); `ZSTRING` without a length anywhere but before `PTR`; `[` after a number variable, a record or another `s[i]` (`n[0]`, `s[0][0]`) (*before*) |
| `INVALID CHARACTER` | a `SUB` named with `$` (*before*) |
| `ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB` | a line number, `RESUME` or `LPRINT`, which only FreeBASIC's older dialects have (*before*) |
| `ONLY VALID IN -LANG FBLITE OR QB` | `GOSUB`, also in `ON n GOSUB` (*before*) |
| `EXPECTED ')'` | a `)` missing; arguments to a procedure without parameters (`f(1)`); more than one index for a property that is set; a list in parentheses where one value goes (`DIM n AS INTEGER = (1, 2)`, `f((1, 2))`, `n = TYPE(1, 2)`) (*before*); `SIZEOF(INTEGER, 2)`, `SIZEOF(Type.field + 1)`, `LEN(a())` (*before*) |
| `EXPECTED END-OF-LINE` | more after a whole statement (`PRINT 1 2`, `x = 1 y = 2`, `f() = 5`, `f() + 1`), after a block's first line, after a `TYPE`'s field or member `DECLARE`; what starts no statement (`)`, `~`); a character BASIC does not use (`~`, `|`, `` ` ``, a lone `!` or `$`) where no other error is expected (`PRINT 1 ~ 2`), and `LINE`'s colour or box that cannot start there (`LINE (0, 0)-(9, 9), ~`); arguments without parentheses to a `SUB` without parameters; more after arguments in parentheses that leave one out (`p (, 5) + 1`); `ERASE a()`; `ANY`, `BYVAL` or `BYREF` as a statement; `[` after a literal, a `CONST`, a `SUB`, `MID`, an `IIF` of numbers, or a field of a `FUNCTION`'s value (`"abc"[1]`, `f().s[0]`) (*before*); `END` followed by what starts no value (`END = 3`); a field of a literal in parentheses, `(3).x` (*before*) |
| `FUNCTION RESULT ASSIGNMENT OUTSIDE OF THE FUNCTION` | a run-time procedure's name assigned to, as a statement: `LEFT = 1`, `CLS = 3`, `STOP = 3` (*before*) |
| `EXPECTED ',' OR ';'` | no `,` or `;` after `INPUT`'s prompt (`INPUT "N" n`), or nothing, or nothing that starts a value, after `LINE INPUT` (`LINE INPUT )`) (*before*) |
| `EXPECTED 'THEN'`, `EXPECTED 'TO'`, `EXPECTED ','`, `EXPECTED '-'` | the token named missing; a `(` after a `CONST`, a field or a variable without indexes, or the `()` of a whole array, ends it there, as in fbc, so the error is the one for what should have followed (`IF c(1) THEN`: `EXPECTED 'THEN'`; `PRINT c(1)`: `EXPECTED END-OF-LINE`) (*before*) |
| `ARRAY NOT DIMENSIONED` | indexes after a variable that is no array: `x(1)` (*before*) |
| `EXPECTED SCALAR COUNTER` | a `FOR` loop's variable written with indexes or a field: `FOR a(1) = ...`, `FOR r.n = ...`, `FOR .n = ...`, a member procedure's own field; a function called there (`FOR CINT(n) = ...`, `FOR LEN(s) = ...`); a string variable (`FOR s = ...`); a variable declared `AS CONST type`; a reference or a `BYREF` parameter; a character of a string (`FOR s[0] = ...`) (*before*) |
| `EXPECTED RELATIONAL OPERATOR ( =, >, <, <>, <=, >= )` | anything else after `CASE IS`, `=>` too (*before*) |
| `BRANCHING TO OTHER FUNCTIONS OR TO MODULE-LEVEL` | a `GOTO` to a label outside its procedure, or in the main program to a label it does not have (see "Control flow") (*before*) |
| `VARIABLE NOT DECLARED` | a name used without `DIM`, `VAR` or `CONST`, also as a statement of its own (`prnt 5`), or `.field` outside a `WITH`; a keyword as a `FOR` loop's variable (`FOR PRINT = ...`, `FOR TIMER = ...`) (*before*) |
| `BRANCH CROSSING LOCAL ARRAY, VAR-LEN STRING OR OBJECT DEFINITION` | a `GOTO` past the declaration of a local `STRING`, array or record with a constructor whose scope its label is in (see "Control flow"); reported at the procedure's `END`, or after everything else (*before*) |
| `INCOMPLETE TYPE` | `TYPE(...)` or `TYPE` where nothing says which `TYPE` it is: `PRINT TYPE(1, 2)`, `IF n = TYPE(5)`, `WITH TYPE(1, 2)`, a `CONST`'s value; anything of an alias of a name that nothing defines but a pointer to it, or what such a pointer points to (`DIM f AS FILE`, `*f`) (*before*) |
| `TYPE MISMATCH` | a string where a number belongs, or the other way round (but see `INVALID ASSIGNMENT/CONVERSION` and `INVALID DATA TYPES`); a conversion it cannot make (see "Built-in functions"); a record no `CAST` converts where a number or string belongs, or a record of another `TYPE`, or too many values for its fields; a parameter of a definition that differs from its `DECLARE`; an array element after `ERASE`; a number as `USING`'s format, or a record that `CAST`s neither to `STRING` nor to `DOUBLE` as one of its values (*before*); an `EXTERN` variable defined with another `TYPE`, length or `BYREF`; a bit field as a `BYREF` argument, in `INPUT` or `READ` (*before*) |
| `DUPLICATED DEFINITION` | a name declared twice in the same place, or below a `TYPE` of its name that has member procedures, `STATIC` members or a base; a `TYPE` named as one seen where it stands (*before*); at `READY.` only with a different type (another keyword, even of the same kind: `BYTE` for `INTEGER`; another pointer, fixed length or `CONST`), or as a reference where it was none or the other way round; `BYREF` written twice for one name (`DIM BYREF BYREF r`, or after `DIM BYREF AS type`); in a member procedure, a parameter or local named as one of its `TYPE`'s member procedures or `CONST`s (a field's name is allowed); `DIM stop` or another name of a run-time procedure (`STOP`, `SYSTEM`); an `EXTERN` variable defined with another kind of type, `CONST` or `STRING * n`, or declared after its `DIM` (*before*); the name of a macro with parameters, written without them, declared (`DIM f` after `#define F(x) x`), or one of FreeBASIC's ordinary macros (`RGB`, `LOBYTE`) defined again (*before*); a keyword as a `SUB`'s, `FUNCTION`'s or `DECLARE`'s name (`SUB print`, `SUB defined`); a `DECLARE` of one of file.bi's, datetime.bi's or string.bi's functions once it is declared (`DECLARE FUNCTION FileCopy ...` after `#include "file.bi"`, whatever its `ALIAS`); a variable, `CONST` or parameter named as one of them once declared (`DIM month` after `#include "datetime.bi"`) |
| `ARGUMENT COUNT MISMATCH` | a `SUB`, `FUNCTION`, built-in function or statement given the wrong number of arguments (`NO MATCHING OVERLOADED FUNCTION` for an overloaded run-time procedure such as `LEFT`, `EXPECTED ')'` for one without parameters such as `TIMER(1)`, as fbc says); a definition with another number of parameters than its `DECLARE`; an argument left out for a parameter with no value to pass, or for a run-time procedure; a `SUB` with parameters written `CONSTRUCTOR` or `DESTRUCTOR` after them (*before*); one of FreeBASIC's macros with parameters given the wrong number of arguments, or an empty one (`__FB_JOIN__(, x)`) (*before*) |
| `UNDEFINED LABEL` | a `GOTO` in a procedure, a `RESTORE`, or `ON ERROR GOTO` or `ON n GOTO` anywhere, to a missing label; reported without a line, as fbc does (*before*) |
| `CANNOT MODIFY A CONSTANT` | a value put into a `CONST`, or into anything declared `AS CONST type` (also `SWAP`, `INPUT`, `ERASE`, `FOR i AS CONST INTEGER`, a field of a `CONST` record, `THIS` in a `CONST` member procedure); `MID`, `LSET` or `RSET` on a `CONST` or a string in quotes (*before*) |
| `EXPECTED INITIALIZER` | a `DIM`, `STATIC` or `REDIM` of something `AS CONST type` without a starting value; nothing that starts a value after a `VAR`'s `=` (`VAR v = ~`) (*before*) |
| `CONST UDT CANNOT INVOKE NON-CONST METHOD` | a member procedure, getter, setter or `CAST` that is not `CONST` called for a `CONST` record (*before*) |
| `CONST USED HERE, BUT NOT THE IN THE DECLARE STATEMENT` | a definition that says `CONST` where its `DECLARE` does not (*before*) |
| `CONST USED ON NON-MEMBER PROCEDURE` | `CONST SUB`, `CONST FUNCTION` or `CONST OPERATOR` outside a `TYPE` (*before*) |
| `CONST USED ON CONSTRUCTOR (NOT NEEDED)`, `CONST USED ON DESTRUCTOR (NOT NEEDED)` | a constructor or destructor declared or written `CONST` (*before*) |
| `OVERRIDE IS NOT A CONST MEMBER LIKE THE OVERRIDDEN METHOD`, `OVERRIDE IS A CONST MEMBER, BUT THE OVERRIDDEN METHOD IS NOT` | an override that is `CONST` where the procedure it overrides is not, or the other way round (*before*) |
| `ARRAY ACCESS, INDEX EXPECTED` | an array without indexes, other than as an argument (*before*) |
| `ELEMENT NOT DEFINED` | a field its record's `TYPE` does not have (*before*) |
| `EXPECTED CONSTANT` | a bound of a `TYPE`'s array field that is not a number or `CONST`; nothing that starts a value after a `CONST`'s `=` (`CONST c = ~`); the length of a `STRING * n` or `ZSTRING * n` that is not a constant; a `CONST`'s or `DATA`'s value that is not a constant (see "Data in the program"); the starting value of a `SHARED` or `STATIC` variable that is not a constant; what a `SHARED` or `STATIC` reference refers to, if not a `SHARED` or `STATIC` variable or an element of such an array of fixed bounds at constant indexes (*before*); the bits of `INTEGER<bits>` if not a constant; `TYPE<type> value` in a `CONST` (*before*); a name that is no macro, or a function, in `__FB_EVAL__`, `__FB_IIF__` or `__FB_ARG_EXTRACT__` (*before*) |
| `AN ENUM, TYPE OR UNION CANNOT BE EMPTY` | a `TYPE` or `UNION` without fields, a group of fields without any, an `ENUM` without elements (*before*) |
| `VAR-LEN STRINGS CANNOT BE PART OF UNION'S OR NESTED TYPE'S`, `DYNAMIC ARRAYS CANNOT BE PART OF UNION'S OR NESTED TYPE'S`, `FIELDS WITH CONSTRUCTORS CANNOT BE PART OF UNION'S OR NESTED TYPE'S` | a `STRING`, an array sized later, or a starting value or field with a constructor in a `UNION` or a group of fields; a `UNION` with `EXTENDS` (*before*) |
| `TOO MANY EXPRESSIONS` | more values than a record has fields (*before*) |
| `EXPECTED '{'`, `EXPECTED '}'` | an array's starting values not in braces, a list per dimension; or more values than a dimension has elements (*before*) |
| `VAR-LEN ARRAYS CANNOT BE INITIALIZED` | starting values for an array sized later, or whose bounds are not known before running (*before*) |
| `EXPECTED '>'`, `INVALID SIZE` | `CINT<bits>`, `INTEGER<bits>` or `UINTEGER<bits>` without the `>`, or with bits other than 8, 16, 32 or 64 (*before*) |
| `LIB NAME STRING IS EMPTY` | `LIB ""` in a `DECLARE` or after `EXTERN "C"` (*before*) |
| `UNSUPPORTED STATEMENT IN -GEN GCC MODE` | `VA_ARG` or `VA_NEXT` used (*before*) |
| `EXPECTED ARRAY` | braces for something that is not an array; `UBOUND`, `LBOUND` or `ERASE` of something that is not an array; a name without dimensions in a `REDIM`, or a field in a `REDIM SHARED` (*before*) |
| `EXPECTED VAR-LEN ARRAY` | a field without dimensions in a `REDIM` (`REDIM r.list`); a `REDIM` of an array whose bounds are numbers or `CONST`s, without a type, or of a field that is no array sized later (*before*); an `EXTERN` array a `REDIM` sizes defined with fixed bounds, or the other way round (*before*) |
| `SYMBOL NOT A CLASS, ENUM, TYPE OR UNION TYPE` | a `.` after a variable or array element that holds no record (`s.x` for a `STRING s`); after a field or a `FUNCTION`'s value it is `EXPECTED END-OF-LINE`, as in fbc (*before*) |
| `INVALID DATA TYPES` | a string as the starting value of a number, or the other way round (`DIM n AS INTEGER = "a"`; a string `CONST` given a number is `TYPE MISMATCH`); a target in parentheses, a conversion or an `IIF` that stands for no variable, `(n + 1) = 5`; a number or string as the starting value of a record, or `(value)` for a record of a `TYPE` with a constructor; a property with only a getter set, where the `TYPE` has setters; values after a property's name without parentheses; a string as a condition; a record no `CAST` converts as the starting value of a number or string, an array bound, in `PRINT`, `WRITE` or `STR` (a `STRING` `CAST` needed), or to `ABS` and the other functions an `OPERATOR` may be named after; a record in `INPUT`, `SELECT CASE` or `POKE`; a number or string after `WITH`; a string in parentheses as a field's starting value, `(1, ("A"))`; a start, end or step a record `FOR` loop's `TYPE` cannot take; a `;` with no value before it after `USING` (`PRINT USING "#";; 3`); a number or `CONST` after `ERASE`; what a reference refers to, if no variable, element or field of its type, or a `CONST` one for a reference that is not `CONST`; `ANY` as a reference's type (*before*); `TYPE<type> value` of a string for a number or the other way round, of `ANY`, or assigned to; the address of a bit field (`@r.bits`, `VARPTR`, `OFFSETOF`), or a reference to one (*before*) |
| `NO MATCHING OVERLOADED FUNCTION` | `TYPE<name>(values)` for a `TYPE` with a constructor made by BASIC; a call that none of a member procedure's, constructor's or `OVERLOAD` procedure's overloads fits, or none of a property's getters (or setters); a record no numeric `CAST` converts as a condition; a record without a `STRING` `CAST` given to `LEFT`, `RIGHT` or `VAL`, or as `LEFT`'s or `RIGHT`'s length (*before*) |
| `PROPERTY HAS NO GET METHOD/ACCESSOR`, `PROPERTY HAS NO SET METHOD/ACCESSOR`, `PROPERTY HAS NO INDEXED GET METHOD/ACCESSOR`, `PROPERTY HAS NO INDEXED SET METHOD/ACCESSOR` | a property read or set, with an index or without, in a `TYPE` that has no getter (setter) of that kind at all (*before*) |
| `PROPERTY GET SHOULD HAVE NO PARAMETER, OR JUST ONE IF INDEXED`, `PROPERTY SET SHOULD HAVE ONE PARAMETER, OR JUST TWO IF INDEXED` | a getter or setter with the wrong number of parameters (*before*) |
| `UNDEFINED SYMBOL` | a field set through a property that has a setter, `r.name.x = 1`; `Enum.name` for a name the `ENUM` does not have, `Type.name` for one a `TYPE` with `ENUM`s does not have; `Space.name` for one a namespace does not have, `..name` for one the program does not have (or a variable it does not share); `USING` a name that is no namespace (*before*) |
| `ILLEGAL INSIDE A NAMESPACE BLOCK` | a statement that runs, a label, `DATA`, or an array sized as the program runs, inside a `NAMESPACE` (*before*) |
| `END NAMESPACE WITHOUT NAMESPACE` | `END NAMESPACE` outside a `NAMESPACE` (*before*) |
| `END EXTERN WITHOUT EXTERN` | `END EXTERN` outside an `EXTERN` block (*before*) |
| `INVALID PRIORITY ATTRIBUTE` | a priority after `SUB name() CONSTRUCTOR` or `DESTRUCTOR` that is not a whole number from 101 to 65535 (*before*) |
| `AMBIGUOUS SYMBOL ACCESS, EXPLICIT SCOPE RESOLUTION REQUIRED` | a name alone that two `ENUM`s lend, or two namespaces `USING` names (*before*) |
| `AMBIGUOUS CALL TO OVERLOADED FUNCTION` | a call that two of a member procedure's or `OVERLOAD` procedure's overloads fit equally well; a record given to `HEX`, `OCT` or `BIN` (*before*) |
| `DECLARATION OUTSIDE THE ORIGINAL NAMESPACE OR CLASS` | `SUB Type.name`, `PROPERTY Type.name` or `CONSTRUCTOR Type` that the `TYPE` does not declare, with those parameters (*before*) |
| `RETURN TYPE HERE DOES NOT MATCH DECLARE PROTOTYPE` | a `FUNCTION`, member `FUNCTION` or getter written with another result type than declared (`CONST` or not included), or a `FUNCTION` for a declared `SUB` or the other way round (*before*) |
| `ILLEGAL INSIDE FUNCTIONS`, `ILLEGAL INSIDE A COMPOUND STATEMENT OR SCOPED BLOCK` | `DECLARE`, a `SUB` or `FUNCTION`, or `PRIVATE` or `PUBLIC` before one, `DATA`, `DIM SHARED` or `REDIM SHARED`, a `NAMESPACE` or an `EXTERN` block, inside a `SUB` or `FUNCTION`, or inside a block; a statement that runs, a label or `DATA` inside an `EXTERN` block (*before*) |
| `ILLEGAL MEMBER ACCESS` | a `PRIVATE` or `PROTECTED` member used outside its `TYPE`'s member procedures (*before*) |
| `CONSTRUCTOR HAS NO PUBLIC ACCESS`, `THE DEFAULT CONSTRUCTOR HAS NO PUBLIC ACCESS`, `DESTRUCTOR HAS NO PUBLIC ACCESS` | a record made or destroyed outside its `TYPE`'s member procedures by a `PRIVATE` constructor or destructor (*before*) |
| `EXPECTED ':'` | `PRIVATE`, `PUBLIC` or `PROTECTED` in a `TYPE` without `:` after it (*before*) |
| `EXPECTED END-OF-LINE` | `SUB name.other` where `name` is no `TYPE`, or one that declares no member procedure, constructor or destructor; a member `FUNCTION` that is set, `r.f = 1` (*before*) |
| `INVALID BITFIELD` | a bit field of more bits than its type has (`x : 9 AS BYTE`), or of a type that is no whole number or `BOOLEAN` (a `SINGLE`, a `STRING`, a pointer, an `ENUM`) |
| `DEFAULT TYPES OR SUFFIXES ARE ONLY VALID IN -LANG DEPRECATED OR FBLITE OR QB` | a `DIM` of a name with a suffix and no `AS` (`DIM a% = 1`); a parameter without `AS`; a `REDIM` without a type of a name that is no array or not declared; a `FUNCTION` or `DECLARE FUNCTION` without `AS` after its parameters (`FUNCTION f`, `FUNCTION f() CONSTRUCTOR`, `FUNCTION f ~`); `FUNCTION name.other` where `name` is no `TYPE`, or one that declares no member procedure, constructor or destructor; a `STATIC` field of a `TYPE` with a bit size (`STATIC x : 3 AS LONG`) (*before*) |
| `EXPECTED CLASS OR UDT IDENTIFIER` | `CONSTRUCTOR name` or `DESTRUCTOR name` where `name` is no `TYPE`, or one that declares none; `PROPERTY name.other` where `name` is no `TYPE`, or one that declares no member procedure, constructor or destructor (*before*) |
| `TYPE OR CLASS HAS NO DEFAULT CONSTRUCTOR` | a record made without arguments (`DIM`, an array, `REDIM`, a field) of a `TYPE` whose constructors all take some (*before*) |
| `A DESTRUCTOR SHOULD NOT HAVE ANY PARAMETERS` | `DECLARE DESTRUCTOR (a AS INTEGER)` (*before*) |
| `INVALID ASSIGNMENT/CONVERSION` | a string put into a number with `=`, or a number into a string (`n = "a"`, `RETURN "a"` in a numeric `FUNCTION`); a number or string put into a record, `r = 5`, unless a `LET` of its `TYPE` takes it; `RETURN 5` in a `FUNCTION` that gives a record; a record no `CAST` converts put into a number or string, or returned by a `FUNCTION` that gives one; something `AS CONST type` passed `BYREF` to a parameter that is not `CONST`, or filled by `READ` (*before*) |
| `INVALID ARRAY INDEX` | a record no numeric `CAST` converts as an index; a string as the index of `s[i]` (*before*) |
| `MISSING OVERLOADED OPERATOR: LET` | a string, or a record no numeric `CAST` converts, as a `FOR` loop's start, end or step (*before*) |
| `MISSING OVERLOADED OPERATOR: FOR`, `... STEP`, `... NEXT`, and each `(WITH STEP)` or `(WITHOUT STEP)` | a record `FOR` loop whose `TYPE` lacks the operator, or its version with or without the step (*before*) |
| `FOR/NEXT VARIABLE NAME MISMATCH` | `NEXT` naming another variable than its loop's (*before*) |
| `EXPECTED 'END OPERATOR'` | an `OPERATOR` without its `END OPERATOR` (*before*) |
| `EXPECTED OPERATOR` | `OPERATOR` followed by something that cannot be overloaded, such as `ANDALSO`; `FUNCTION = value` in an `OPERATOR` (*before*) |
| `EXPECTED EXPLICIT RESULT TYPE` | an `OPERATOR` that must give a result written without `AS type` (*before*) |
| `ILLEGAL OUTSIDE AN OPERATOR BLOCK` | `OPERATOR = value` or `EXIT OPERATOR` outside an `OPERATOR` (*before*) |
| `OPERATOR MUST BE A MEMBER FUNCTION`, `OPERATOR CANNOT BE A MEMBER FUNCTION` | `LET`, `CAST`, `FOR`, `STEP`, `NEXT` or a compound assignment written on its own; any other operator declared in a `TYPE` (*before*) |
| `AT LEAST ONE PARAMETER MUST BE A USER-DEFINED TYPE` | an `OPERATOR` none of whose operands is a record (*before*) |
| `PARAMETER AND RESULT CAN'T BE OF THE SAME TYPE` | `CAST` to its own `TYPE` (*before*) |
| `INVALID RESULT TYPE FOR THIS OPERATOR` | `NEXT` that gives anything but an `INTEGER` (*before*) |
| `INVALID PARAMETER TYPE, IT MUST BE THE SAME AS THE PARENT TYPE/CLASS` | `FOR`, `STEP` or `NEXT` whose parameter is no record of its `TYPE` (*before*) |
| `CLONING OPERATORS (LET, COPY CONSTRUCTORS) CAN'T TAKE A BYVAL ARG OF THE PARENT'S TYPE` | `LET (BYVAL b AS Type)` in that `TYPE` (*before*) |
| `EXPECTED '='` | a variable or field alone as a statement, `v` or `r.x` (or a conversion that stands for one, `CINT(n)`), or with values after it as if it were a `SUB`, `v 1`; `=` missing, or a `(` after the field or variable assigned to (`r.x(1) = 2`, `a(1)(2) = 3`); a character of a string alone, or with more after it than `=` and a value (`s[0]`, `s[0].x = 1`); an `AS` after a name of `CONST AS type` (`CONST AS LONG a AS BYTE = 1`) (*before*) |
| `UNDEFINED REFERENCE` | a call of a `SUB`, `FUNCTION` or member procedure, or a constructor or destructor that would run, that is declared but never written (*before*); an `EXTERN` variable used but never defined (*before*) |
| `EXTERN OR COMMON VARIABLES CANNOT BE INITIALIZED` | a starting value in `EXTERN name AS type = ...`, or for a `STATIC` field in its `TYPE` (*before*) |
| `ARRAY BOUNDARIES DO NOT MATCH THE ORIGINAL EXTERN DECLARATION` | an `EXTERN` array, or a `STATIC` array field, defined with other bounds (*before*) |
| `FIELDS CANNOT BE NAMED AS KEYWORDS IN TYPE'S THAT CONTAIN MEMBER FUNCTIONS OR IN CLASS'ES` | a field named `END`, `DIM` and the like in a `TYPE` with member procedures (*before*) |
| `RECURSIVE TYPE NOT ALLOWED` | a `TYPE` that holds itself, through its fields or theirs, or an alias that stands for itself (*before*) |
| `WRONG NUMBER OF DIMENSIONS` | an array used with the wrong number of indexes (*before*), or given another number of dimensions by `REDIM`; an `EXTERN` variable defined with another number of dimensions, or as an array or not (*before*) |
| `ILLEGAL OUTSIDE A FOR COMPOUND STATEMENT` | `EXIT FOR` or `CONTINUE FOR` outside a `FOR`; likewise `DO` and `WHILE` (*before*) |
| `ILLEGAL OUTSIDE A SUB BLOCK`, `ILLEGAL OUTSIDE A FUNCTION BLOCK` | `EXIT SUB` or `RETURN` outside a `SUB` (`RETURN` may leave a constructor, destructor or property's setter too, but `EXIT SUB` not a setter); `EXIT FUNCTION`, `RETURN value` or `FUNCTION = value` outside a `FUNCTION` (a getter takes `RETURN value`, not `EXIT FUNCTION`) (*before*) |
| `ILLEGAL OUTSIDE A CONSTRUCTOR, DESTRUCTOR, FUNCTION, OPERATOR, PROPERTY OR SUB BLOCK` | `RETURN` in the main program (*before*) |
| `ILLEGAL OUTSIDE A CONSTRUCTOR BLOCK`, `ILLEGAL OUTSIDE A DESTRUCTOR BLOCK`, `ILLEGAL OUTSIDE A PROPERTY BLOCK` | `EXIT CONSTRUCTOR` outside a constructor; `EXIT DESTRUCTOR` outside a destructor; `EXIT PROPERTY` or `PROPERTY = value` outside a property (*before*) |
| `EXPECTED 'PROPERTY'` | `FUNCTION = value` in a property's getter (*before*) |
| `NOT EXTENDING A TYPE/UNION (A TYPE/UNION CAN ONLY EXTEND OTHER TYPES/UNIONS)` | `EXTENDS` followed by a keyword's type, or an alias of one (*before*) |
| `ILLEGAL OUTSIDE A CLASS, TYPE OR UNION METHOD` | `BASE` outside a member procedure that has `this` (*before*) |
| `CLASS, TYPE OR UNION NOT DERIVED` | `BASE` in a `TYPE` without a base, or more `BASE`s than it has (*before*) |
| `EXPECTED PERIOD ('.')` | `BASE` not followed by `.`; a namespace's name without `.` after it, or anything but a parameter or label named as a namespace written above; a `SUB` or `FUNCTION` named as a `TYPE` with member procedures written above it, or a `DIM` of the name of one with `STATIC` fields; any name but a parameter's or a label's that an `ENUM` written above has (*before*) |
| `OBJECTS WITH DEFAULT [CON\|DE]STRUCTORS OR METHODS ARE ONLY ALLOWED IN THE MODULE LEVEL` | a `TYPE` in a block or procedure with member procedures, or one that needs a constructor or destructor (*before*) |
| `STATIC MEMBER VARIABLE IN NESTED UDT (ONLY ALLOWED IN TOPLEVEL UDTS)` | a `STATIC` field in a `TYPE` in a block or procedure (*before*) |
| `ARRAY OUT-OF-BOUNDS` | a constant index outside the constant bounds of an array that is not dynamic (`DIM a(2)`: `a(5)`), as fbc finds it when it checks bounds (*before*) |
| `BASE() INITIALIZER NOT AT TOP OF CONSTRUCTOR` | `BASE(...)` after anything that runs, or twice (*before*) |
| `CONSTRUCTOR() CHAIN CALL NOT AT TOP OF CONSTRUCTOR` | `CONSTRUCTOR(...)` in a constructor after anything that runs (*before*) |
| `EXPECTED A CLASS, TYPE OR UNION SYMBOL TYPE`, `SYMBOL TYPE HAS NO RUN-TIME TYPE INFO (RTTI)`, `TYPES HAVE NO HIERARCHICAL RELATION` | `IS` on something that is no record, or of a `TYPE` that does not extend `OBJECT`; `IS` with a `TYPE` that does not extend the record's (*before*) |
| `METHOD DECLARED VIRTUAL, BUT UDT DOES NOT EXTEND OBJECT`, `METHOD DECLARED ABSTRACT, BUT UDT DOES NOT EXTEND OBJECT` | `VIRTUAL` or `ABSTRACT` in a `TYPE` whose records do not know their `TYPE` (*before*) |
| `VIRTUAL USED ON NON-MEMBER PROCEDURE`, `ABSTRACT USED ON NON-MEMBER PROCEDURE` | `VIRTUAL SUB` or `ABSTRACT SUB` outside a `TYPE` (*before*) |
| `VIRTUAL USED HERE, BUT NOT THE IN THE DECLARE STATEMENT`, `ABSTRACT USED HERE, BUT NOT THE IN THE DECLARE STATEMENT` | a definition that says `VIRTUAL` or `ABSTRACT` where its `DECLARE` does not (*before*) |
| `IMPLEMENTED BODY FOR AN ABSTRACT METHOD` | a definition of an `ABSTRACT` member procedure (*before*) |
| `CONSTRUCTOR DECLARED VIRTUAL`, `CONSTRUCTOR DECLARED ABSTRACT`, `DESTRUCTOR DECLARED ABSTRACT` | those declarations (*before*) |
| `NOT OVERRIDING ANY VIRTUAL METHOD` | `OVERRIDE` on one that overrides no `VIRTUAL` member procedure of a base (*before*) |
| `OVERRIDE HAS DIFFERENT RETURN TYPE THAN OVERRIDDEN METHOD` | an override of a `VIRTUAL` member procedure that gives another type, or is a `SUB` for a `FUNCTION` (*before*) |
| `UDT HAS UNIMPLEMENTED ABSTRACT METHODS` | a record (`DIM`, a field, a `BYVAL` parameter, a result, `TYPE<name>(...)`) of a `TYPE` with `ABSTRACT` member procedures nothing overrides (*before*) |
| `NON-VIRTUAL CALL TO ABSTRACT METHOD` | an `ABSTRACT` member procedure called on `BASE` (*before*) |
| `ILLEGAL NON-STATIC MEMBER ACCESS` | `Type.field` for a field of the `TYPE`'s base (*before*) |
| `ACCESSING BASE UDT'S PRIVATE DEFAULT CONSTRUCTOR`, `ACCESSING BASE UDT'S PRIVATE DESTRUCTOR` | a `TYPE` whose base's constructor without arguments or destructor is `PRIVATE`, at its `END TYPE` (the destructor's: at its own destructor's `END DESTRUCTOR`, if it has one) (*before*) |
| `MISSING DEFAULT CONSTRUCTOR IMPLEMENTATION (BASE UDT WITHOUT DEFAULT CONSTRUCTOR REQUIRES MANUAL INITIALIZATION)`, `MISSING UDT.CONSTRUCTOR(BYREF AS CONST UDT) IMPLEMENTATION (...)` | a `TYPE` whose base has constructors but none without arguments, without constructors of its own or with them (*before*) |
| `NEXT WITHOUT FOR`, `LOOP WITHOUT DO`, `WEND WITHOUT WHILE`, `END IF WITHOUT IF`, `ELSE WITHOUT IF`, `CASE WITHOUT SELECT`, `END SELECT WITHOUT SELECT`, `END WITH WITHOUT WITH`, `END SCOPE WITHOUT SCOPE`, `END SUB OR FUNCTION WITHOUT SUB OR FUNCTION` | a block closed that was not opened, in the program itself (*before*) |
| `EXPECTED 'NEXT'`, `EXPECTED 'LOOP'`, `EXPECTED 'WEND'`, `EXPECTED 'END IF'`, `EXPECTED 'END SELECT'`, `EXPECTED 'END SUB'`, `EXPECTED 'END FUNCTION'`, `EXPECTED 'END CONSTRUCTOR'`, `EXPECTED 'END DESTRUCTOR'`, `EXPECTED 'END PROPERTY'`, `EXPECTED 'END TYPE' OR 'END UNION'`, `EXPECTED 'END ENUM'`, `EXPECTED 'END WITH'`, `EXPECTED 'END SCOPE'`, `EXPECTED 'END NAMESPACE'`, `EXPECTED 'END EXTERN'` | a block left open, or another block's end inside it (`END IF` in a `FOR` is `EXPECTED 'NEXT'`, as in fbc) (*before*) |
| `STATEMENT IN BETWEEN SELECT AND FIRST CASE` | a statement after `SELECT CASE` before its first `CASE` (*before*) |
| `ILLEGAL 'END'` | `END TYPE` outside a `TYPE`, `END ENUM` outside an `ENUM` (*before*) |

Errors while the program runs, with FreeBASIC's numbers:

| Number | Error | When |
|---|---|---|
| 1 | `ILLEGAL FUNCTION CALL` | a value a statement or function cannot take, such as `POKE` outside its memory or an array's upper bound below its lower one |
| 2 | `FILE NOT FOUND` | no such file |
| 4 | `OUT OF MEMORY` | the BASIC area is full |
| 6 | `OUT OF BOUNDS ARRAY ACCESS` | an array index outside its bounds, or an array not sized yet; the index of `s[i]` outside the string |
| 7 | `NULL POINTER ACCESS` | reading or writing through a pointer of 0 |
| 17 | `END OF FILE` | reading past the end of a file |

FreeBASIC has no message for the following; they are SIXTYFOUR OS's own.
`BLOCK NOT ALLOWED AT READY` is found before a line runs; the others have
numbers:

| Number | Error | When |
|---|---|---|
| | `BLOCK NOT ALLOWED AT READY` | a block that would go on past the prompt's line |
| 1000 | `DIVISION BY ZERO` | `\` or `MOD` by 0 (FreeBASIC's program stops without a message); by a constant 0 found *before* |
| 1001 | `OVERFLOW` | a number written with more than 64 bits (`&H` and the others), or a floating-point number too big for a whole-number statement argument such as an array index |
| 1003 | `NO PROGRAM` | `RUN` without a loaded program |
| 1004 | `BREAK` | STOP (CTRL+ESC) was pressed |
| 1005 | `PATH NOT FOUND` | a directory on the way does not exist |
| 1006 | `DISK` | the drive could not be read or written, or is damaged |
| 1007 | `DRIVE NOT READY` | no drive with that device number, or no drives |
| 1008 | `FILE TYPE MISMATCH` | a directory where a file belongs, or a file where a directory belongs |
| 1009 | `TOO MANY FILES` | 15 files are open already |
| 1010 | `BAD FILE NUMBER` | a file number outside 1-255, or not open |
| 1011 | `FILE ALREADY OPEN` | the file number is in use, or the file is open for writing (or is to be written, deleted or renamed while open) |
| 1012 | `BAD FILE MODE` | reading a file opened for writing (writing to one opened `FOR INPUT` sets `ERR` to 3, as in FreeBASIC) |
| 1013 | `FILE ALREADY EXISTS` | `MKDIR` or `NAME` to a name that is taken |
| 1014 | `DISK FULL` | no room left on the drive, or in the directory |
| 1015 | `BAD FILE NAME` | a new file or directory without a short (8.3) name |
| 1016 | `DIRECTORY NOT EMPTY` | `RMDIR` of a directory that still holds something |
| 1017 | `DIRECTORY IN USE` | `RMDIR` or `NAME` of the current directory (or one above it) |
| 1018 | `FILE IS READ-ONLY` | writing to, or `KILL` of, a read-only file |
| 1019 | `WRONG NUMBER OF DIMENSIONS` | while running: `REDIM` with another number of dimensions (FreeBASIC finds the others before) |
| 1020 | `ILLEGAL ADDRESS` | reading or writing through a pointer, reference or `BYREF` parameter outside memory the program owns (FreeBASIC does not check: whatever is there) |

FreeBASIC reports every file and drive problem from 1005 on as error 3,
`FILE I/O ERROR`; SIXTYFOUR OS says which it is.

## How it works

- **BASIC is a "ROM"**: a program loaded with the KERNAL at start-up
  (`\BASIC` on the boot volume) at its own address, `0x08000000` (see
  [memory-map.md](memory-map.md)), using only the KERNAL jump table, like
  any `.PRG`. The kernel knows nothing of the language. As BASIC is
  outside the program area, `RUN` can start a `.PRG` there and come back.
  An empty line at `READY.` does nothing.
- **Checked before it runs**: `RUN` (or a prompt line) reads the whole
  program once into a syntax tree and checks it: declarations, types,
  arguments, labels and blocks; hence typing errors show before the
  program starts. The interpreter then runs the checked tree directly,
  every name already bound to its variable, instead of reading the text
  line by line as the C64 did.
- **The BASIC area** (`0x01000000`, 64 MiB) holds the loaded text, the
  translated program, variables, arrays and strings, managed by BASIC
  itself (see memory-map.md for its layout).
- **Drives, files, graphics and native programs** go through the KERNAL's
  calls (programs.md); `SHOW` asks the kernel to describe the hardware
  (`k_device`) and lays out the table itself.
- **Each screen** (Alt+F1 to F12) runs its own BASIC, with its own
  variables, program and files.

## Design rules

- SIXTYFOUR OS BASIC is FreeBASIC's own dialect (`-lang fb`), so
  FreeBASIC code loads and runs unchanged; what is missing is listed
  under "Not in the first version". Where FreeBASIC and QuickBASIC both
  have a form, FreeBASIC's wins. From FreeBASIC come: declared, typed
  variables without type marks (`DIM ... AS`, `VAR`), string functions
  without `$`, `RETURN value`, no `GOSUB`, passing by value with `BYREF`,
  `DIM SHARED` instead of `SHARED` inside procedures, compound
  assignments, `CONTINUE`, block comments, `#INCLUDE`, `SLEEP` in
  milliseconds, and `CHR(255)` before special keys in `INKEY`.
- QuickBASIC leftovers FreeBASIC keeps only in its QuickBASIC mode
  (`-lang qb`) are left out: no `LET`, no `CALL`, no `GOSUB`, no
  assigning a `FUNCTION`'s result to its name.
- SIXTYFOUR OS's own additions are few and never take away a FreeBASIC
  form: `$` and `0x` hex next to `&H`, `POKE32` and `PEEK32`, the
  prompt's commands (`BORDER`, `SHOW`, `HELP`, `CLR`, `LOAD`, `RUN`,
  `NEW`) and the wedge (`@`, `/`, `^` lines), which a program does not
  see, and the `SixtyFour` namespace, through which a program uses them.
- `TIMER` counts from start-up, not from midnight.

## Known differences from FreeBASIC

- A program cannot start another: `RUN "OTHER.BAS"` is `?ARGUMENT COUNT
  MISMATCH ERROR`. Programs are started with `LOAD` and `RUN` at READY.
- `\` or `MOD` by 0, and `-9223372036854775808 \ -1`, stop the program
  with `?DIVISION BY ZERO ERROR` and `?OVERFLOW ERROR`, where FreeBASIC's
  program crashes.
- Graphics modes are scaled into the screen instead of switching the
  monitor's resolution, and always have a border.
- The old 2-, 4- and 16-colour modes (`SCREEN 1` to `12`) have the full
  256-colour palette; its first 16 colours are the EGA's, so 16-colour
  programs look right, but `SCREEN 1`'s four CGA colours are not set up.
- A new visible page (`SCREENSET`) shows from the next frame, where
  FreeBASIC shows it at once: a page never shows half drawn.
- `SCREENINFO` in text mode gives 0 for the size, where FreeBASIC gives
  the desktop's.
- In text mode, `COLOR` numbers above 15 are RGB colours (FreeBASIC's
  text mode has only 16 colours). `SCREEN(row, column, 1)` gives such a
  colour itself, or with flag 2 the background, as at 32 bits.
- `LSET` of a record into one of another `TYPE` copies the text of a
  `STRING` landing on a `STRING`, where FreeBASIC's copy shares it with
  the source record, so changing one changes or breaks the other.
- `v.Constructor()` frees the strings and arrays the record held before
  starting from zeros; FreeBASIC's leaves them taken.
- `GET #` into a record with `STRING` fields reads the descriptors, as
  FreeBASIC does, then copies the text they point to if it is the
  program's, else takes them as `""`. FreeBASIC's record shares the
  text, or points at memory that is gone, so a file written by an
  earlier run crashes it.
- Text written through the address of a string in quotes (`DIM z AS
  ZSTRING PTR = @"hi": *z = "yo"`) changes a copy, which the next
  `@"hi"` there restores. FreeBASIC's program crashes, as the text is in
  read-only memory.
- STOP is CTRL+ESC; plain ESC is an ordinary key (`CHR(27)`), as in
  FreeBASIC.
- What FreeBASIC has that is not built yet is listed under "Not in the
  first version"; a program using it stops with an error at `RUN`.

### Where fbc has a bug

Where fbc 1.10.1 has a bug, BASIC does not copy it but does what
FreeBASIC means to do. These bugs have been reported to FreeBASIC
(<https://github.com/freebasic/fbc/issues>):

- `PROCPTR(name, type)` gives only the procedure whose parameters are
  passed as the type's and whose result is the type's: no `SUB` for a
  `FUNCTION` type, no `BYVAL` parameter for a `BYREF` one (`?NO MATCHING
  OVERLOADED FUNCTION ERROR`), as the FreeBASIC manual says. fbc
  compares only the parameters' types, gives the address of a procedure
  of another type, and only warns where it is assigned.
- `PRINT USING` with a value the format has no field for (`PRINT USING
  "#"; 5; "x"`) prints nothing for it, then the line end. fbc prints
  bytes from freed memory after the line end.
- `PRINT USING` prints any length of text before the first field; fbc's
  output goes wrong past 2048 characters.
- Text put into a `ZSTRING` reference is cut to the `ZSTRING * n` or
  `STRING * n` it refers to, and `LEN` of a reference is its variable's.
  fbc writes past the variable's end, and gives -1 for `LEN` of a `VAR
  BYREF` to a `STRING * n`.
- `GET` into an array checks that the image fits from the given element
  on. fbc counts from element 0, so it refuses images that fit, or
  writes past the array's end.
- `DRAW STRING` checks a font's widths by the font's own bytes per
  pixel; fbc uses the screen's.
- `@Type.name` of an overloaded member procedure picks the overload that
  fits the pointer's type; fbc always takes the first one declared.
- `PUT #` after a `GET #` that read up to the end of the file writes;
  fbc's is FILE I/O ERROR and writes nothing.
- The `WIDTH` statement forms that ask for a width (`WIDTH #1`, `WIDTH
  "LPT1:"`) do nothing; fbc's program stops with a run-time error under
  `-e`.
- `CHR(300)` is `CHR(44)`, constant code or not; fbc gives `CHR(255)`
  for a constant.
- `CSIGN` of a string in quotes leaves the string as it is; fbc reads it
  into a `BYTE`.
- Port `&H3DA`'s bit 3 alternates, as on a VGA, so QB's `WAIT &H3DA, 8,
  8` ends; fbc's is always set, and that `WAIT` never ends.
- A record's starting value with a string for a numeric field, such as
  `DIM v AS Vec = ("A", 2)` or `= ("A")`, is `?INVALID DATA TYPES
  ERROR`. fbc gives other errors, or drops the string.
- `PRINT USING`'s `&` field prints all of a string and `!` its first
  character, `CHR(0)` included; fbc stops at the first `CHR(0)`.
- An escaped string with a 0 character, `!"a\0b"`, is `"a"` everywhere:
  `LEN` gives 1. fbc's is `"a"` where it is assigned, passed or joined,
  but `LEN` gives 3.
- `SIZEOF` of an `ENUM` declared inside a `TYPE` is 8, as for any
  `ENUM`; fbc gives 0.
- A pointer to a `STRING * n` keeps the length: with `VAR q = @f`,
  `SIZEOF(*q)`, `LEN(*q)` and `q - @f` work as for `f`. fbc gives 0, -1
  and TYPE MISMATCH.
- `DIM i AS INTEGER = i` is `?VARIABLE NOT DECLARED ERROR`, as `VAR i =
  i` is in fbc; fbc's `DIM` starts `i` from whatever its memory held.
- `PAINT` with a pattern paints every run; fbc skips a run that starts
  on a multiple of 8 and ends before the next.
- `DRAW`'s `P` in a 16-bit mode takes its colours whole; fbc loses their
  red part.
- `DRAW STRING` without a font draws in its colour whatever the method;
  fbc draws in the `ALPHA` or `ADD` value, or black for `ALPHA` at 16
  bits.
- `DRAW STRING` with a font blends by the `ALPHA` or `ADD` value as
  `PUT` does; fbc ignores the value when the colour is left out.
- `CIRCLE STEP`'s pie-slice lines start at the arc's centre; fbc's start
  at the point before `STEP` is added.
- `DRAW`'s `M` rounds the pen's place, as the other moves do; fbc's
  truncates it, so its line does not join the next.
- `PUT`'s `ADD` in a 16-bit mode adds green at its 6 bits; fbc drops its
  lowest bit.
- A `LINE` starting off the screen has the same pixels as on a larger
  screen; fbc's can drop one where the line passes halfway between two
  pixels.
- `DRAW STRING` moves on by the font's whole height for a character the
  font lacks, also when the text is cut off at the top or bottom; fbc
  moves on by the part on the screen.
- An operation on a `CONST` value is not `CONST`: `VAR b = a + n` makes
  an ordinary variable. fbc's result keeps the left operand's `CONST`.
- `CAST(STRING, ...)` of a string in quotes, a string `CONST` or a
  `STRING * n` works; fbc's is TYPE MISMATCH.
- A field after a math function an `OPERATOR` overloads, `ABS(r).x`,
  reads the field; fbc's is INVALID DATA TYPES.
- `LIB` in a member procedure's `DECLARE` is accepted; fbc's breaks the
  `TYPE`.
- A doubled quote in an argument of `__FB_EVAL__` or `__FB_UNQUOTE__` is
  read as one quote; fbc's is EXPECTED ')'.
- `TYPE Z AS ZSTRING` is `?EXPECTED POINTER ERROR`, as `DIM z AS
  ZSTRING` is; fbc accepts the alias and a `DIM` of it.
- A conversion of a call as a statement, `CINT(f())`, is `?INVALID DATA
  TYPES ERROR`; fbc accepts it.
- A string in quotes fits no numeric parameter among overloads: `?NO
  MATCHING OVERLOADED FUNCTION ERROR`. fbc chooses a `SINGLE` or
  `DOUBLE` one and then reports TYPE MISMATCH.
- A field as a `FOR` loop's counter, also `.x` in a `WITH` block or a
  `TYPE`'s own field in a member procedure, is `?EXPECTED SCALAR COUNTER
  ERROR`; fbc reports UNDEFINED SYMBOL or VARIABLE NOT DECLARED for
  those two.
- `#define`, `#ifdef` or `#ifndef` without a name is `?EXPECTED
  IDENTIFIER ERROR` on its own line; fbc reports it on the next line.
- `REDIM` alone is `?EXPECTED IDENTIFIER ERROR` on its own line; fbc
  reports EXPECTED VAR-LEN ARRAY on the next line.
- `WINDOW` without `SCREEN` counts y up, also after a `WINDOW SCREEN`;
  fbc's counts it down until `WINDOW` alone.
- `CLS`, and `VIEW` with a fill, put the last point on the view's middle
  pixel; fbc's counts the middle from the screen's corner, and in pixels
  under a window, which misplaces it after `VIEW` or `WINDOW`.
- `DRAW`'s `P` paints at the pen's pixel under a window too; fbc's maps
  the pen through the window, which its direction commands' lines do
  not.
- `DRAW`'s `M` draws in pixels under a window too, as the other commands
  do; fbc's maps its line through the window, but not the pen, so the
  line does not join the next.
- `VIEW (-32768, 0)-(0, 0)` sets a view, as any corners do; fbc's takes
  corners whose bits together make -32768 as none given and resets the
  view.
- `DATEVALUE("Dec 31, 99")` is 31 December 1999, as `"12/31/99"` and
  `"31 Dec 99"` are; fbc counts the space after the comma as a digit of
  the year and reads the year 99.
- `TYPEOF` of a bit field is its declared type: of `b : 3 AS LONG` after
  `a : 3 AS UBYTE`, a `LONG`. fbc's is the type of the bytes it shares
  with the fields before it, a `UBYTE`, so `DIM y AS TYPEOF(t.b) =
  100000` gives 160; of one placed in padding, a type of the padding's
  size (a `SHORT` for 2 bytes).
- `FORMAT` rounds a number just below a mask's last place:
  `FORMAT(0.009, "0.00")` is `0.01`. fbc drops any number below
  10^-places to 0 and gives `0.00`.
- `FORMAT` of 0 is as of a number between 0 and 1: `FORMAT(0, "#")` is
  `""`, `FORMAT(0, "#.##")` is `"."`, `FORMAT(0, "+0")` is `+0`. fbc's
  are `0`, `0.` and a NUL followed by `0`.
- `FORMAT` with commas places thousands right with more digits than the
  mask has places, and after leading zeros: `FORMAT(1234567, "0,000")`
  is `1,234,567`, `FORMAT(1, "0,000")` is `0,001`. fbc's are
  `1,2340,567` and `0001`.
- A `,` ending a `FORMAT` mask without a point divides by 1000, as
  FreeBASIC's manual says: `FORMAT(1234567, "#,##0,")` is `1,235`. fbc
  takes it for a thousands comma, `1,234,567`.
- `FORMAT` without a mask writes every number: `FORMAT(1e20)` is
  `100000000000000000000`, `FORMAT(2.9999999999999)` is `3`,
  `FORMAT(1e-12)` is `0`. fbc's are `""`, `2` and `""`.
- `FORMAT` with a mask of a number of 1e19 or more writes its 16
  significant digits, then zeros: `FORMAT(7e300, "0")` is a 7 and 300
  zeros. fbc scales the number down and writes wrong digits
  (`70000000000002109440` and zeros). `FORMAT` of an infinite number or
  a non-number is as `STR`; fbc's never returns with a mask with `E` or
  a date's, and writes `9223372036854775808.#IND` for a non-number
  without a mask.

## Not in the first version

- `OPEN` as a function, and `FILESETEOF` cutting a file short (it only
  writes out what is waiting).
- An image given as a record whose `CAST` gives an `ANY PTR`.
- Compressed sound files (`.MP3`).
