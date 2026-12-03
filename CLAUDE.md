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

3. **Every function has a docblock** *(checked)*, directly above its
   definition: a brief description of what the function does, then an
   `@param` line for every parameter and, if the function returns a value,
   an `@return` line. This holds for every function, `static` ones and
   `static inline` ones in headers included. The docblock lives at the
   definition only; a header's declarations carry no per-function comments
   (the header keeps a short overview of the module at the top).

   ```c
   /**
    * Copies bytes between memory areas that may overlap.
    *
    * @param dst  where to copy to
    * @param src  where to copy from
    * @param n    number of bytes
    * @return     dst
    */
   void *memmove(void *dst, const void *src, size_t n) {
   ```

   A function without parameters or return value still gets a description:

   ```c
   /**
    * Enables interrupts.
    */
   static inline void cpu_sti(void) {
   ```
