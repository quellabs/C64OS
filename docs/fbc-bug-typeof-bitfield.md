# fbc bug: `TYPEOF` of a bit field is not the type it is declared with

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Bit fields" and "Where fbc has a bug").*

## Summary

A bit field declared `AS LONG` should be a `LONG` to the language, whatever bytes it shares with other fields. fbc gives it the type of the bytes it lives in instead:

- one merged into the bytes of a bit field before it takes that field's type: `b : 3 AS LONG` after `a : 3 AS UBYTE` is a `UBYTE`;
- one placed in padding (the gcc layout rule) is given a new type by the padding's size: `c : 3 AS LONG` after two `UBYTE` fields is a `SHORT`.

The layout itself is right. But the type shows through `TYPEOF`, so a variable declared `AS TYPEOF(t.b)` is too small for the values the program means it to hold, and they are cut short without an error.

## How to reproduce

```freebasic
TYPE T
    a : 3 AS UBYTE
    b : 3 AS LONG
END TYPE

TYPE U
    x AS UBYTE
    y AS UBYTE
    c : 3 AS LONG
END TYPE

DIM t AS T, u AS U
DIM y AS TYPEOF(t.b) = 1000
DIM z AS TYPEOF(u.c) = 100000
PRINT SIZEOF(TYPEOF(t.b)); SIZEOF(TYPEOF(u.c)); y; z
```

Compile with `fbc typeofbits.bas` and run it.

**Expected:** ` 4  4  1000  100000`: both fields are declared `LONG`.

**Actual:** fbc warns "Overflow in constant conversion" for both `DIM`s, and the program prints ` 1 2232-31072`. That is `SIZEOF` 1 and 2, `y` = 232 (a `UBYTE`) and `z` = -31072 (a `SHORT`).

If both fields stand alone (`a : 3 AS LONG`, `b : 9 AS LONG`), `TYPEOF` gives `LONG`, as it should.

## Where

`src/compiler/symb-struct.bas`, `symbAddField`. Both paths overwrite `dtype`, the field's own type, when all they need to change is the size of the bytes it is stored in:

```freebasic
'' if it fits but len is different, make it the same
'' TODO: is this "right"? shouldn't the different
'' type trigger a new container field to be used?
...
if( lgt <> tail->lgt ) then
    dtype = symbGetType( tail )
    lgt = tail->lgt
end if
```

and, for a bit field placed in padding:

```freebasic
if( bits <= pad * 8 ) then
    lgt = pad
    pad = 0

    '' remap type
    select case lgt
    case 1
        ... dtype = FB_DATATYPE_BYTE / FB_DATATYPE_UBYTE
    case 2
        ... dtype = FB_DATATYPE_SHORT / FB_DATATYPE_USHORT
    end select
```

The field's symbol keeps the changed `dtype`, and `TYPEOF` (like anything else that asks for the field's type) reads it from there. The TODO comment already doubts the first case.

## Suggested fix

Keep the declared type as the field's type, and keep the container's size and type only for the code that reads and writes the bits. For example, give the bit field symbol the container's type in a field of its own (next to `bitpos` and `bits`), set by the two paths above, and use that where the bit field is loaded and stored (the `BITFIELD` access in `ast-node-field.bas` and the emitters). `TYPEOF` and the other places that ask for the field's type then get the declared type.

The layout does not change: the offsets, the `bitpos` values and `SIZEOF` of the `TYPE` stay as they are now, so records stay compatible with C's (gcc's) bit fields.

| Code | Before | After |
|---|---|---|
| `TYPEOF(t.b)`, `b : 3 AS LONG` after `a : 3 AS UBYTE` | `UBYTE` | `LONG` |
| `TYPEOF(u.c)`, `c : 3 AS LONG` in padding of 2 bytes | `SHORT` | `LONG` |
| `TYPEOF` of a bit field in a container of its own | declared type | declared type |
| `SIZEOF(T)`, `SIZEOF(U)`, field offsets | as gcc | as gcc |
