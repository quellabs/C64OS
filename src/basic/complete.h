/*
 * Completing names with TAB at READY. (docs/basic.md, "Completing names").
 * The KERNAL's screen editor hands the line back when TAB is pressed at its
 * end (KERNAL_READLINE_TAB); this finds the name being typed and the files
 * and directories on the drive that fit it:
 *
 *   @CD:GA  @MD:  @RD:       directories only
 *   @$:  @S:  @T:  @R:  @C:  files and directories (after = and , too)
 *   /NA  ^NA                 the same
 *   LOAD "GU   OPEN "RE      the same, in any string left open
 *
 * A name may start with a directory ("GAMES/MA", "/GAMES/MA"). Names are
 * matched in capitals or not; the letters TAB adds are in the case of the
 * last letter typed, capitals if none was. Listed names are in capitals, as
 * @$ shows them; hidden and system files are left out, as @$ leaves them.
 */
#ifndef SIXTYFOUR_BASIC_COMPLETE_H
#define SIXTYFOUR_BASIC_COMPLETE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "basic/interpreter/io.h"

/* What TAB finds for a line. */
typedef struct {
    uint32_t matches;                  /* how many names fit what was typed */
    char     add[KERNAL_NAME_MAX + 2]; /* the text all of them go on with, and a '/'
                                          after the one directory that fits */
} completion_t;

bool complete_line(basic_io_t *io, const char *line, completion_t *out);
void complete_list(basic_io_t *io, const char *line);

#endif
