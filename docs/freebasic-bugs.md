# Bugs in FreeBASIC's compiler

SIXTYFOUR OS BASIC follows FreeBASIC, checked against fbc 1.10.1. Where
fbc does something that is a bug, BASIC does not copy it: it does what
FreeBASIC means to do. This file lists those bugs.

Some odd behaviour of fbc is documented and so is no bug: BASIC follows
it. Such cases are at the end, so they are not taken for bugs again.

Each entry says what fbc does, what it should do, what BASIC does, and
the fbc issue or pull request, if there is one. The open issues are at
<https://github.com/freebasic/fbc/issues>, the pull requests (fixes made
after 1.10.1 among them) at <https://github.com/freebasic/fbc/pulls>;
all entries were last checked against both on 2026-12-06.

## Not copied

BASIC copied the first four at first, and undid them once they were known
as bugs.

### @Type.name of member procedures that others of the name overload

- **fbc:** `@Type.name` of an overloaded member procedure that is not
  `STATIC` is always the first one declared, whatever the pointer it is
  given to: with `DECLARE SUB show(x AS INTEGER)` declared before
  `DECLARE SUB show()`, `DIM g AS SUB(BYREF AS T) = @T.show` only warns
  (argument count mismatch) and `g(v)` calls `show(x)` with a stray value
  for `x`. For procedures that are not members, fbc picks the overload
  alike to the pointer.
- **Expected:** the overload alike to the pointer's type, `this` being
  its first parameter: `show()`.
- **BASIC:** picks `show()`.
- **Issue:** none filed.

### A doubled quote in an argument of FreeBASIC's macros with parameters

- **fbc:** `__FB_QUOTE__(__FB_EVAL__("a""b"))` and
  `__FB_QUOTE__(__FB_UNQUOTE__("a""b"))` are "Expected ')'": the string
  with a quote in it cannot be read as an argument there.
- **Expected:** the string read as any other, `""` standing for one quote.
- **BASIC:** reads it: the first is `$"a""b"`, as a string.
- **Issue:** none filed.

### CHR of a constant code above 255

- **fbc:** `CHR(300)` with a constant code gives `CHR(255)`: the
  compiler clamps the code (cStrCHR). With the code in a variable,
  `CHR(n)` gives `CHR(44)`: the run-time library keeps the low byte. So
  `ASC(CHR(300))` is 255, and `ASC(CHR(n))` with n = 300 is 44.
- **Expected:** one answer, whether or not the code is constant.
- **BASIC:** cuts each code to its low byte, constant or not: `CHR(300)`
  is `CHR(44)`.
- **Issue:** none filed.

### CSIGN of a string in quotes

- **fbc:** `CSIGN("12")` reads the string into a `BYTE` (12), because a
  string in quotes or a string `CONST` is a `ZSTRING` and fbc takes its
  characters as unsigned bytes. `CSIGN(s)` of a `STRING` variable stays
  the string. So `CSIGN("12") + 1` is 13, but `CSIGN(s) + "a"` is `"12a"`.
- **Expected:** a string in quotes converts as a string variable does.
- **BASIC:** leaves the string as it is: `CSIGN("12") + "a"` is `"12a"`.
- **Issue:** none filed. It is related to #111: fbc mixes up a
  `ZSTRING`'s text with its first character's code.

### CAST(STRING, ...) of a string in quotes or a STRING * n

- **fbc:** `CAST(STRING, "a")`, and `CAST(STRING, k)` of a string
  `CONST`, are TYPE MISMATCH, again because such a string is a `ZSTRING`.
  So is `CAST(STRING, f)` of a `STRING * n` variable. `CAST(STRING, s)`
  of a `STRING` variable works.
- **Expected:** a `ZSTRING` or `STRING * n` casts to `STRING`, as it is
  assigned to one.
- **BASIC:** `CAST(STRING, "a")` is `"a"`; `CAST(STRING, f)` is `f`'s text
  up to its first 0 character, as `v = f` gives it.
- **Issue:** none filed.

### A conversion of a call as a statement

- **fbc:** `CINT(f())`, `CAST(DOUBLE, f())` and `CINT(s)` (a string read
  into a number) are accepted as statements: the value is thrown away.
  fbc looks through the conversions for a call whose result it may
  ignore (cMaybeIgnoreCallResult), though a conversion is no call.
  `CINT(d)` of a variable is INVALID DATA TYPES, and `CINT(f()) = 5` is
  EXPECTED END-OF-LINE.
- **Expected:** a conversion as a statement is an error, whatever it
  converts.
- **BASIC:** a conversion alone as a statement is INVALID DATA TYPES, as is
  `CINT(f()) = 5`. An `IIF` with a constant condition that picks a call,
  `IIF(1, f(), 2)`, still calls it, as the wiki documents (see the end).
- **Issue:** none filed.

### ON ERROR GOTO a module-level handler from inside a SUB

- **fbc:** when an error happens in a SUB or FUNCTION and the handler is
  at module level, the handler runs with the SUB's stack frame, so it
  reads the wrong values of the module's variables (garbage, or a crash
  with -O 2).
- **Expected:** the handler sees the module's own variables.
- **BASIC:** right: the handler runs in the module's frame, and the
  issue's program prints `marker= 4711 counter= 13`.
- **Issue:** [#483](https://github.com/freebasic/fbc/issues/483).

### REDIM of an array field of an array element

- **fbc:** `REDIM test(0, 0).array(3)` is EXPECTED END-OF-LINE: fbc takes
  `test(0, 0)` for a declaration. It needs `REDIM (test(0, 0).array)(3)`.
- **Expected:** the field is sized.
- **BASIC:** right: the field is sized.
- **Issue:** [#355](https://github.com/freebasic/fbc/issues/355).

### A record's starting value that starts with a string

- **fbc:** `DIM v AS Vec = ("A", 2)`, for a `TYPE Vec` of two numbers, is
  EXPECTED ')', as is `TYPE("A", 2)`; `(1, "A")` is INVALID DATA TYPES.
  A string alone, `DIM v AS Vec = ("A")` or `= (s)`, compiles, and the
  string is dropped: both fields stay 0. The same `("A")` is INVALID
  DATA TYPES for a `TYPE` whose one field is a `STRING`, and `TYPE("A")`
  or `TYPE<Vec>("A")` is EXPECTED EXPRESSION.
- **Expected:** INVALID DATA TYPES for a string in any field.
- **BASIC:** INVALID DATA TYPES for all of them.
- **Issue:** none filed.

### A field as a FOR loop's counter

- **fbc:** `FOR v.x = ...`, `FOR a(1) = ...` and `FOR this.x = ...` are
  EXPECTED SCALAR COUNTER, but inside a `WITH v` block `FOR .x = ...` is
  UNDEFINED SYMBOL, although `.x` is defined there, and inside a member
  procedure `FOR x = ...`, for the `TYPE`'s own field `x`, is VARIABLE NOT
  DECLARED, although `x = 3` there sets the field.
- **Expected:** EXPECTED SCALAR COUNTER, as for the field written out.
- **BASIC:** EXPECTED SCALAR COUNTER for all of them.
- **Issue:** none filed.

### The WIDTH statement without a width

- **fbc:** the statement forms that ask for a width rather than set one,
  `WIDTH #1` for a file with a width set, `WIDTH "LPT1:"`, `WIDTH "XYZ"`
  and `WIDTH -1, -1`, stop the program with a run-time error: fbc checks
  the run-time function's result as an error number, but these forms
  give back the width (80, -1, the screen's size). The program aborts
  with "runtime error 80", or "runtime error 0" when the number is out of
  range.
- **Expected:** a statement that asks for a width does nothing, as
  `WIDTH(#1)` and the others as functions show.
- **BASIC:** does nothing; only a file not open stops the program with
  ILLEGAL FUNCTION CALL, as fbc's real error.
- **Issue:** none filed.

### PRINT USING's last value when the format has no field for it

- **fbc:** `PRINT USING "#"; 5; "x"` prints `5`, a line end, and then one
  or more garbage characters. The same happens whenever the last value
  finds no field of its kind (a string after `#`, a number after `&`):
  fb_PrintUsingEnd prints the rest of the format after the format string
  has been freed.
- **Expected:** nothing for the value with no field, then the line end.
- **BASIC:** prints nothing for it, then the line end.
- **Issue:** none filed.

### PRINT USING's & and ! fields stop at a 0 character

- **fbc:** `&` prints a string only up to its first `CHR(0)`, and `!`
  prints nothing for a string starting with one, because those fields
  print the string as a C string. The `\  \` field prints the 0
  characters as spaces.
- **Expected:** all of the string, as `PRINT` prints it.
- **BASIC:** `&` prints all of it, `!` its first character; `\  \` shows
  0 characters as spaces, as fbc does.
- **Issue:** none filed.

### PRINT USING with more than 2048 characters of text between fields

- **fbc:** the text between two fields is gathered in a buffer of 2048
  characters; a longer run breaks it.
- **Expected:** the text printed whatever its length.
- **BASIC:** prints all of it.
- **Issue:** none filed.

### A string joined into a STRING * n loses its 0 characters

- **fbc:** `f = "ab" & c & "cd"`, for a `STRING * 6` `f` and `c = CHR(0)`
  in a variable, gives `f` the text `"abcd"`: fbc turns the assignment of
  a joined string into appending each part in turn, and each part goes
  where the text before it ends, at its first 0 character. `v = "ab" & c
  & "cd"` followed by `f = v` gives `f` the 0 character in the middle, as
  assigning a string to a `STRING * n` copies all of it.
- **Expected:** the same text either way: the joined string's.
- **BASIC:** `f` gets the joined string, 0 character and all, both ways.
- **Issue:** none filed.

### An array parameter of ZSTRING * n

- **fbc:** `SUB p (a() AS ZSTRING * 3)` takes an array of `ZSTRING * n`
  of any n, though its elements are then not where the parameter looks
  for them. Even for an array of `ZSTRING * 3`, inside the `SUB` an
  element set to `"hi"` reads as `""`, and what the `SUB` stores in one
  is lost.
- **Expected:** the elements read and stored as the array's own; an
  array of another n is TYPE MISMATCH, as for an array of another type.
- **BASIC:** works as expected.
- **Issue:** none filed on GitHub. Pull request
  [#158](https://github.com/freebasic/fbc/pull/158) set out to fix it
  (sourceforge bug 650), but was closed without being merged.

### DIM of an alias of ZSTRING

- **fbc:** `TYPE Z AS ZSTRING` then `DIM z AS Z` compiles, though `DIM z
  AS ZSTRING` is EXPECTED POINTER: the variable has no room for even the
  0 character that ends it.
- **Expected:** EXPECTED POINTER either way.
- **BASIC:** EXPECTED POINTER, already at `TYPE Z AS ZSTRING`, as a
  `ZSTRING` without a length is only of use with pointers, which BASIC
  does not have yet.
- **Issue:** none filed.

### LSET of a record with a STRING field

- **fbc:** `LSET x = y` for records of a `TYPE` with a `STRING` field
  copies the record's bytes, so the field's string itself is not copied:
  both records then point at the same text. After `y.s = "changed"`,
  `x.s` reads `"chang"` (the old length over the new text), and once
  either is changed again the other holds garbage.
- **Expected:** each record has its own text, as a field-by-field copy
  gives.
- **BASIC:** copies the field's value: `x.s` stays `"hello"`.
- **Issue:** none filed.

### A string in quotes among overloads with a floating-point parameter

- **fbc:** a string in quotes is a `ZSTRING` to fbc, which it counts as
  a whole number when it chooses among overloads (symb-proc.bas,
  hCalcTypesDiff). A whole-number parameter turns it away, but a
  `SINGLE` or `DOUBLE` one takes it. So with `SUB p OVERLOAD (v AS
  DOUBLE)` and `SUB p (v AS LONG)`, `p "x"` chooses the first, and then
  fails: `?TYPE MISMATCH ERROR` at its parameter. With `v AS INTEGER` in
  place of `DOUBLE` it is `?NO MATCHING OVERLOADED FUNCTION ERROR`.
- **Expected:** a string fits no numeric parameter, whatever its type:
  NO MATCHING OVERLOADED FUNCTION.
- **BASIC:** NO MATCHING OVERLOADED FUNCTION in both cases.
- **Issue:** none filed.

### An operation on a CONST value is CONST

- **fbc:** the result of an operator keeps the `CONST` of its left
  operand's type, and an `IIF` the `CONST` of either value
  (ast-node-bop.bas, hConvOperand; ast-node-iif.bas merges the `CONST`
  bits). That is meant for what a pointer points to (`CONST BYTE PTR`),
  but a `CONST` of the value itself is kept too. With `DIM a AS CONST
  INTEGER = 1` and `DIM n AS INTEGER`, `VAR b = a + n` makes `b`
  `CONST`, so `b = 2` is `?CANNOT MODIFY A CONSTANT ERROR`, and `p a +
  n` for `SUB p(BYREF x AS INTEGER)` is `?INVALID ASSIGNMENT/CONVERSION
  ERROR`; so with `-a`, `a / 2` and `IIF(n, a, n)`. But `n + a` and `a *
  2.5` (where `a` is converted first) are ordinary values.
- **Expected:** an operation gives a new value, which is not `CONST`
  whatever its operands are; only `a` itself (or a `FUNCTION`'s `CONST`
  result, or `CAST(CONST INTEGER, x)`) has a `CONST` type to pass on.
- **BASIC:** `VAR b = a + n` makes an ordinary variable, and `p a + n`
  passes a copy; `VAR b = a` makes a `CONST` one, and `p a` is INVALID
  ASSIGNMENT/CONVERSION, as in fbc.
- **Issue:** none filed.

### A starting value that names the variable it starts

- **fbc:** `DIM i AS INTEGER = i` compiles: fbc declares `i` before it
  reads the starting value (parser-decl-var.bas: hAddVar, then hVarInit),
  so `i` starts as whatever its memory held (`PRINT i` showed 16; gcc
  only warns that `i` is used uninitialized). `DIM BYREF r AS INTEGER =
  r` compiles too, and makes `r` refer to wherever its uninitialized
  pointer points. fbc's own `VAR` reads the value first, "so that the var
  itself can't be used in the initializer", and `VAR i = i` is `?VARIABLE
  NOT DECLARED ERROR`.
- **Expected:** a declaration's starting value cannot name what it
  declares, as `VAR` makes sure.
- **BASIC:** `?VARIABLE NOT DECLARED ERROR` for `DIM` and `STATIC` too,
  as for `VAR`, with or without `BYREF`.
- **Issue:** none filed.

### Text put into a ZSTRING reference does not fit what it refers to

- **fbc:** a `ZSTRING` reference (`DIM BYREF z AS ZSTRING = zs`, `zs` a
  `ZSTRING * 4`, or `VAR BYREF z = zs`) has no length of its own, so
  `z = "abcdefghijkl"` writes all twelve characters and the NUL from
  `zs` on, past its four bytes, over whatever follows; `PRINT zs` then
  shows them all. And `LEN(z)` of a `VAR BYREF z` of a `STRING * 4` is
  -1, as fbc loses the reference's length.
- **Expected:** a reference stands for its variable, and what is put in
  fits that variable, as `zs = "abcdefghijkl"` fits it (to `"abc"`);
  `LEN(z)` is `LEN(zs)`.
- **BASIC:** the reference takes the length of the `ZSTRING * n` or
  `STRING * n` it refers to: `z = "abcdefghijkl"` makes `zs` `"abc"`, and
  `LEN(z)` of a `STRING * 4` is 4.
- **Issue:** none filed.

### A reference into an array that REDIM or ERASE frees

- **fbc:** a reference or `BYREF` parameter to an element of a dynamic
  array keeps pointing to it when `REDIM`, `REDIM PRESERVE` or `ERASE`
  frees or moves the array's memory. A write through it then goes into
  memory given back, which may hold something else by then, such as a
  string made afterwards. fbc gives no error, and the result is undefined.
- **Expected:** a write through a reference never changes memory that
  no longer belongs to what it referred to.
- **BASIC:** a read or write through the reference is `?ILLEGAL
  ADDRESS ERROR`, as every access to memory the program no longer owns
  is.
- **Issue:** none filed.

### A directive without its name

- **fbc:** `#define`, `#ifdef` or `#ifndef` with nothing after it reports
  its error on the next line, and names what is there: `#define` then
  `PRINT 1` is "(2) error 14: Expected identifier, found 'PRINT'", and
  `#ifdef` then `#endif` is "(2) error 3: Expected End-of-Line, found
  '#'". The preprocessor reads the next token before it sees that the
  line has ended.
- **Expected:** the error on the directive's own line.
- **BASIC:** `?EXPECTED IDENTIFIER ERROR` on the directive's line.
- **Issue:** none filed (no issue or pull request found).

### A field after ABS, SGN or another math function an OPERATOR overloads

- **fbc:** `ABS(r).x`, where an `OPERATOR ABS` makes a record, does not
  read the field: the parser ends the function at its `)`
  (parser-quirk-math.bas, hMathOp), so `PRINT ABS(r).x` tries to print
  the record (`Invalid data types`, at the `.`). The same record takes a
  field after an operator, `(-r).x` or `(a + b).x`, and after `IIF` and
  `TYPE`, whose results fbc passes to cStrIdxOrMemberDeref (parser-quirk.bas);
  the math functions' results are not.
- **Expected:** a field of the record the `OPERATOR` makes, as after
  `(-r)`.
- **BASIC:** reads the field: `ABS(r).x` is the `x` of `ABS(r)`. After
  one on a number, `ABS(n).x` is `?EXPECTED END-OF-LINE ERROR`, as in fbc.
- **Issue:** none filed.

### SIZEOF of an ENUM inside a TYPE

- **fbc:** `SIZEOF(T.K)`, where `K` is an `ENUM` declared inside `TYPE
  T`, is 0; `SIZEOF(K)` of the same `ENUM` outside a `TYPE`, and a
  variable of type `T.K`, are 8.
- **Expected:** 8, an `ENUM`'s size, as anywhere else.
- **BASIC:** 8.
- **Issue:** none filed.

### LIB in a member procedure's DECLARE

- **fbc:** `DECLARE SUB m LIB "foo" ()` inside a `TYPE` breaks the `TYPE`:
  with no field besides it, `END TYPE` is "An ENUM, TYPE or UNION cannot
  be empty"; with a field, a `DIM t AS T` after it is "Duplicated
  definition". The same `DECLARE` outside a `TYPE` is accepted.
- **Expected:** `LIB` accepted, as in any `DECLARE`.
- **BASIC:** accepted; the program links with nothing.
- **Issue:** none filed.

### REDIM alone reads the next line

- **fbc:** `REDIM` with nothing after it, followed by another line,
  reports "Expected var-len array" in that next line (`REDIM` then
  `PRINT 1` is "(1) error 54: Expected var-len array in 'PRINT 1'");
  at the end of the program it is "Expected identifier", as for `DIM`.
- **Expected:** "Expected identifier", on `REDIM`'s line.
- **BASIC:** `?EXPECTED IDENTIFIER ERROR` on `REDIM`'s line.
- **Issue:** none filed.

### A 0 character in an escaped string

- **fbc:** `!"a\0b"` is the string `"a"` where it is assigned
  (`s = !"a\0b"`), passed or joined (`!"a\0b" + "c"` is `"a"`), as a
  `ZSTRING` ends at its first 0. But `LEN(!"a\0b")` is 3, worked out from
  the literal's escapes while compiling; and `PRINT !"a\0b"` and
  `INSTR(!"a\0b", "b")` see all 3 characters.
- **Expected:** one string, whatever is done with it.
- **BASIC:** the string is `"a"` everywhere: `LEN` gives 1, `INSTR` 0.
  `SIZEOF` stays 4, the literal's bytes, as in fbc.
- **Issue:** none filed.

### \u with fewer than 4 hexadecimal digits, and \U

- **fbc:** `\u` takes the next 4 characters whatever they are
  (hReEscape), so `!"\u41xyz"` is a `?` and `z`, not `Axyz`. `\U`, of 8
  digits, is split into two 16-bit halves that a `ZSTRING` does not get
  back: `!"\U00000041"` is `U000`, not `A`.
- **Expected:** as `\x` and `\&h`, the digits that are there; `\U` the
  character it names.
- **BASIC:** `!"\u41xyz"` is `Axyz`, `!"\U00000041"` is `A`.
- **Issue:** none filed.

### PUT # after a GET # that read up to the end

- **fbc:** in a file `FOR BINARY`, `PUT #1, , a` after a `GET #` that
  read up to the end of the file is FILE I/O ERROR (3) and writes
  nothing: `PUT #1, , a: GET #1, 1, b: PUT #1, , a` gives 3 and leaves
  `LOF(1)` at 4. The run-time library goes from reading to writing
  without moving the C stream's position in between, which C does not
  allow (fwrite after fread needs an fseek). After a `GET` that stopped
  short of the end, the `PUT` works.
- **Expected:** the `PUT` writes at the position, as after any other
  `GET`.
- **BASIC:** writes it: `LOF(1)` is 8.
- **Issue:** none filed.

### What a pointer to a STRING * n points to

- **fbc:** `@f` of a `DIM f AS STRING * 3` is a pointer to a fixed-length
  string whose length is lost: with `VAR q = @f`, `SIZEOF(*q)` is 0,
  `LEN(*q)` is -1, and `q - @f` is a TYPE MISMATCH, though `*q` reads and
  writes `f` (`*q = "xyzw"` puts in `xyz`).
- **Expected:** the length of what it points to, as for `f`: `SIZEOF(*q)`
  4 (3 characters and a NUL), `LEN(*q)` 3, and `q - @f` 0, as for any two
  pointers of one type.
- **BASIC:** gives 4, 3 and 0.
- **Issue:** none filed.

### A LINE starting off the screen loses pixels where it is halfway

- **fbc:** a slanted `LINE` whose start is off the screen can draw
  different pixels from the same line drawn on a larger screen, where
  all of it fits. Where the true line passes exactly halfway between two
  pixels, the run-time library brings the start onto the screen and then
  works out how far to skip along the line, and that sum rounds the
  other way: on an 80 x 60 screen `LINE (98, 52)-(61, 14)` leaves
  (79, 33) out, and `LINE (83, 62)-(-25, 8)` (78, 59), though on a
  160 x 100 screen both are drawn.
- **Expected:** a line has the same pixels whatever the screen's size;
  only those off the screen are missing.
- **BASIC:** draws (79, 33) and (78, 59) on both.
- **Issue:** none filed.

### CIRCLE's pie-slice lines

- **fbc:** the lines a negative start or end angle draws from the centre
  to the arc start at the point as written, before `STEP` is added:
  after `PSET (10, 10)`, `CIRCLE STEP (30, 20), 15, 4, -0.5, -2` draws
  the arc around (40, 30) but its two lines from (30, 20). Their far
  ends are the written point plus the arc point's offset, cut rather
  than rounded, so with a centre such as (30.6, 20) they miss the arc by
  a pixel. And because the run-time library draws them with its own
  `LINE`, the last point afterwards is the end of the last line drawn,
  not the centre, which `CIRCLE` otherwise leaves as the last point.
- **Expected:** the lines join the centre the arc is drawn around to the
  arc's ends, and the centre is the last point, as for any `CIRCLE`.
- **BASIC:** draws them from (40, 30), ending on the arc; `LINE -(x, y)`
  after it starts at the centre.
- **Issue:** none filed.

### PAINT with a pattern leaves short runs out

- **fbc:** `PAINT` with a pattern string paints nothing in a run of a
  row that starts at a column divisible by 8 and ends before the next
  such column: inside `LINE (7, 8)-(11, 20), 15, B`,
  `PAINT (9, 10), STRING(64, 5), 15` leaves columns 8 to 10 as they were,
  and the same inside `LINE (23, 8)-(31, 20), 15, B` (columns 24 to 30).
  The run-time library copies the pattern in pieces of 8 pixels and
  skips such a run's only piece.
- **Expected:** every pixel of the area gets its pattern pixel, as with
  any other run.
- **BASIC:** paints them.
- **Issue:** none filed.

### DRAW's M cuts the pen's place

- **fbc:** `DRAW`'s `M` draws its line between the pen's places cut to
  whole pixels, where every other move rounds them, though the pen keeps
  its fraction. Where a scale or an angle gives fractions, the line `M`
  draws stops short of where the next move's line starts:
  `DRAW "BM40,30 TA20 M+10,5"` draws to (48, 34) but leaves the pen at
  about (49.1, 33.3), and an `R` after it starts at (49, 33).
- **Expected:** `M` rounds as the other moves do, so lines join.
- **BASIC:** rounds.
- **Issue:** none filed.

### DRAW's P at 16 bits

- **fbc:** in a 16-bit mode `DRAW`'s `P` cuts its colours to their low 16
  bits before taking them as `&HRRGGBB` colours, so their red part is
  lost: `P &HFF0000` paints black, and as a border `&HFF0000` stops at
  black. `C` and `PAINT` take the same colours whole.
- **Expected:** `P` takes colours as `C` and `PAINT` do.
- **BASIC:** does.
- **Issue:** none filed.

### PUT's ALPHA blends and the alpha byte

- **fbc:** at 32 bits `PUT`'s `ALPHA` and `ALPHA, a` blend the alpha
  byte with the colour's other parts, but where the image's alpha is
  below the screen's (or equal, with less green) the result is the blend
  plus the blend's factor, cut to 8 bits: `ALPHA` with an image pixel of
  alpha `&H80` on `&HFF204060` leaves alpha `&H3F`, not `&HBF`, and
  `ALPHA, 64` leaves `&H1F`, not `&HDE`. Its blend works on two parts
  at a time, and the borrow of the lower pair runs into the alpha byte.
- **Expected:** the alpha byte blended as the colour's parts are.
- **BASIC:** does: `&HBF` and `&HDE`.
- **Issue:** none filed.

### PUT's ADD at 16 bits drops green's lowest bit

- **fbc:** at 16 bits `PUT`'s `ADD` adds the parts of the pixels with
  green cut to 5 bits, so the result's green always has its lowest bit
  0: green at its largest comes out as `&HFB`, not `&HFF`, as `POINT`
  gives it.
- **Expected:** green added at its 6 bits, as red and blue are at
  theirs.
- **BASIC:** does.
- **Issue:** none filed.

### GET into an array checks its size from element 0

- **fbc:** `GET` into an array checks that the image fits by where the
  array's element 0 would be, not where its first element is: into
  `a(1 TO 52) AS LONG`, 208 bytes, an image of 208 bytes is `Illegal
  function call`, and into `a(-1 TO 49)`, 204 bytes, it is written past
  the array's end.
- **Expected:** the image fits if the array's elements from the one
  given on have room for it.
- **BASIC:** checks so: the first fits, the second is `?ILLEGAL FUNCTION
  CALL ERROR`.
- **Issue:** none filed.

### DRAW STRING's mode changes the 8x8 font's colour

- **fbc:** without a font, `DRAW STRING` draws in the value of `ALPHA, a`
  or `ADD, a` instead of its colour (`DRAW STRING (0, 0), "A", 5, ,
  ADD, 9` draws in colour 9), and with plain `ALPHA` it writes the
  colour as given, not as the mode's pixels take it: at 16 bits
  `RGB(255, 0, 0)` draws black.
- **Expected:** the wiki's DRAW STRING page: without a font the method,
  alpha and blender "are ignored", and the text is drawn in the colour.
- **BASIC:** draws in the colour.
- **Issue:** none filed.

### DRAW STRING's alpha value with a font

- **fbc:** with a font, `ALPHA, a` and `ADD, a` blend by the colour's
  low byte where the colour is left out (the foreground colour's, so
  `ALPHA, 64` puts the characters whole), and at 16 bits a given value
  is first made a 16-bit colour, so `ALPHA, 64` blends by 1/32 where
  `PUT`'s `ALPHA, 64` blends by 8/32. Where `ADD` has no value, at 16
  bits the colour given is taken as its value.
- **Expected:** the wiki: with a font the colour is ignored, and the
  alpha value is as `PUT`'s.
- **BASIC:** blends by the value given, as `PUT` does, and by 255 for
  `ADD` without one.
- **Issue:** none filed.

### DRAW STRING's missing characters near the top or bottom edge

- **fbc:** a character the font has not moves the text on by the font's
  height, but by the part of it that is on the screen when the text is
  cut off at the top or bottom edge, so the characters after it move
  left.
- **Expected:** text drawn in the same places wherever it is.
- **BASIC:** moves on by the font's whole height.
- **Issue:** none filed.

### DRAW STRING's font width check

- **fbc:** checks that a font's widths fit in its row by the screen's
  bytes per pixel, not the font's, so on an image of another depth than
  the screen a font that fits is `Illegal function call`, or one that
  does not is read past its rows.
- **Expected:** the font's own bytes per pixel.
- **BASIC:** uses them.
- **Issue:** none filed.

## Open fbc issues for features BASIC does not have yet

To check when the feature comes:

- [#111](https://github.com/freebasic/fbc/issues/111): `*zstringptr`
  assigned to a number gives the first character's code. For the
  pointers group.
- [#292](https://github.com/freebasic/fbc/issues/292): a `BOOLEAN`
  bitfield is written as 32 or 64 bits. For the `BOOLEAN` group.
- [#445](https://github.com/freebasic/fbc/issues/445),
  [#450](https://github.com/freebasic/fbc/issues/450),
  [#451](https://github.com/freebasic/fbc/issues/451): `LEFT`, `RIGHT`,
  `UCASE`, `LCASE` and `CHR` with `WSTRING`. For a `WSTRING` group.

## Documented, so no bugs

- **IIF with a constant condition** picks its value while compiling,
  with looser rules: the wiki's IIF page says it "can for example return
  a reference or even return a function call". So `IIF(1, n, d) = 5`
  sets `n`, and `IIF(0, 1, "a")` is `"a"`.
- **`lhs => rhs`** is an assignment, the same as `lhs = rhs` (the wiki's
  page on the assignment operator), and `=>` gives a starting value too.
- **A conversion that changes nothing may be assigned to**:
  `CINT(n) = 5` sets an `INTEGER` `n`, and `CUNSG(n) = -1` sets `n`. The
  wiki does not mention this, but fbc's source allows it on purpose: a
  comment in cAssignmentOrPtrCall says such casts are allowed on the
  left of an assignment.
