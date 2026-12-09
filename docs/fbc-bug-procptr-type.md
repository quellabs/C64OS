# fbc bug: `ProcPtr(name, type)` ignores the result and `ByRef`/`ByVal` of the type

*A report for the FreeBASIC project (<https://github.com/freebasic/fbc/issues>), against fbc 1.10.1. Not filed yet. SIXTYFOUR OS's BASIC does what the report suggests (see docs/basic.md, "Procedure pointers" and "Where fbc has a bug").*

## Summary

`ProcPtr(name, type)` is meant to give the procedure of `name` whose signature is `type`. The manual says the type must match exactly: `Sub` or `Function`, the parameters, how they are passed, and the result. fbc compares only the types of the parameters. So a `Sub` is found for a `Function` type, and a `ByVal` parameter for a `ByRef` one. The pointer then has the wrong type for the procedure, and the only sign of it is a "Suspicious pointer assignment" warning where it is assigned.

## How to reproduce

```freebasic
sub g( byval n as long )
	print "g"; n
end sub

dim f as function( byval as long ) as long = procptr( g, function( byval as long ) as long )
print f = procptr( g )

sub h( byval n as long )
	print "h"; n
end sub
dim r as sub( byref as long ) = procptr( h, sub( byref as long ) )
print r = procptr( h )
```

Compile with `fbc procptrtype.bas` and run it.

**Expected:** `error 99: No matching overloaded function` for line 5 and for line 11, since neither `g` nor `h` has the signature written.

**Actual:** both compile, with `warning 4(2): Suspicious pointer assignment`, and the program prints `-1` twice. A call through `f` uses the result of a `Sub`, and a call through `r` passes an address where `h` takes a number.

## Where

`src/compiler/parser-expr-unary.bas`, `hProcPtrResolveOverload`, looks the procedure up with `symbFindOverloadProc` (`src/compiler/symb-proc.bas`). That function is made to find a procedure a new overload would clash with, so it compares only the number of parameters, their types and subtypes (and `hCanOverloadBydesc`). It does not compare whether a parameter is `ByRef` or `ByVal`, nor whether the procedure is a `Sub` or a `Function`, nor the result.

## Suggested fix

After `symbFindOverloadProc` finds a procedure, check that it matches the type in full: that each parameter is passed the same way (`ByRef`/`ByVal`), and that the procedure's result type and subtype are the type's (none for a `Sub`). If they differ, go on to the next overload, and report `FB_ERRMSG_NOMATCHINGPROC` if none matches, as is done when no procedure has the parameters.
