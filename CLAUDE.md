# CLAUDE.md

## Code style

Rules for all C code in `src/`. `build.ps1` checks the ones marked *(checked)*
with `tools/check-style.py` before compiling; a violation stops the build.

1. **Always use curly braces** *(checked)*. Every `if`, `else`, `for`, `while`
   and `do` body is a `{ }` block, even when it is a single statement.

   ```c
   if (key == KEY_NONE) {
       return;
   }
   ```

   Not:

   ```c
   if (key == KEY_NONE)
       return;
   ```

2. **Opening braces go at the end of the line, never on a line of their own**
   *(checked)*. This includes function definitions: the `{` follows the
   parameter list. The same holds for `if`, `for`, `switch`, `struct` and every
   other block.

   ```c
   int keyboard_trygetkey(void) {
       ...
   }
   ```

   Not:

   ```c
   int keyboard_trygetkey(void)
   {
       ...
   }
   ```
