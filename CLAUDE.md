# CLAUDE.md

## Code style

Rules for all C code in `src/`. `build.ps1` checks the ones marked *(checked)*
with `tools/check-style.py` and clang-format before compiling; a violation
stops the build.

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

4. **Functions fit on a screen**: about 35 lines at most, counting the
   docblock, the signature and the body. This is a rough guide, not a hard
   limit: a long `switch` or table that reads straight down may run over,
   but a function that does several things in a row should be split into
   helpers that each do one.

5. **Layout follows `.clang-format`** *(checked, when clang-format is
   installed)*: 4-space indent, lines up to 100 characters, one blank line
   between functions, consecutive assignments and declarations aligned.
   `tools/format.ps1` reformats `src/` in place. clang-format does not add
   blank lines or comments inside functions: rules 6 and 7 are by hand.

6. **Code is written in paragraphs.** Inside a function, a blank line
   separates the steps: getting and checking the input, doing the work,
   handing back the result. Local variables go at the top of the paragraph
   that uses them. A function body is never one unbroken block of more
   than about 8 lines.

7. **Every paragraph that is not obvious gets a comment** saying *what* it
   does or *why*, not repeating *how* line by line. The comment sits on its
   own line(s) above the paragraph. Short trailing comments explain a single
   value or line (`/* mov eax, n */`). Comments are full sentences in plain
   English; hardware and on-disk facts name their source (the spec, the
   register, the field).

   ```c
   int64_t files_read(int64_t handle, uint8_t *buf, uint64_t size) {
       handle_t *h = get_handle(handle, HANDLE_FILE);
       if (!h) {
           return KERNAL_ERR_BAD_HANDLE;
       }

       /* At or past the end there is nothing to read: not an error. */
       if (h->position >= h->file.size) {
           return 0;
       }

       /* Read from the position on, and move it past what was read. */
       uint64_t got;
       if (fat32_read_at(&h->volume->fs, &h->file, h->position, buf, size, &got) != FAT32_OK) {
           return KERNAL_ERR_DISK;
       }
       h->position += got;
       return (int64_t)got;
   }
   ```
