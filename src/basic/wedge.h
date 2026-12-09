/*
 * The wedge: Commodore's disk commands, typed at READY. (docs/basic.md,
 * "The wedge"), as JiffyDOS and CMD's drives had them. A line that starts
 * with @, / or ^ is one; none of those can start a statement, so they
 * never mean anything else.
 *
 *   @              the drive status, as "62, FILE NOT FOUND,00,00"
 *   @$  @$:*.BAS   the directory, or what matches, or @$:GAMES/
 *   @#9  @#        selects device 9, or shows the one selected
 *   @CD:GAMES      changes directory (@CD:.., @CD// the top), @CD shows it
 *   @S:A,B*.TXT    deletes files ("scratches"), wildcards allowed
 *   @R:NEW=OLD     renames
 *   @C:NEW=OLD     copies
 *   @MD:NAME       makes a directory; @RD:NAME removes one
 *   @T:FILE        shows a text file
 *   /NAME  ^NAME   loads a program; ^ runs it as well
 *
 * The command may be in quotes (@"S:OLD.TXT"), spaces may follow the @,
 * and a drive's 0 before the colon is allowed (@S0:OLD.TXT). A command
 * that worked leaves status 00 and prints nothing; anything else prints
 * its status, which @ shows again until it is read.
 */
#ifndef SIXTYFOUR_BASIC_WEDGE_H
#define SIXTYFOUR_BASIC_WEDGE_H

#include "basic/session.h"

/* What the session does after a wedge command. */
typedef enum {
    WEDGE_DONE,
    WEDGE_LOAD,     /* load the program in interp.request_name */
    WEDGE_LOAD_RUN, /* load it, and run it if it loaded */
} wedge_result_t;

bool           wedge_is(const char *line, uint32_t length);
wedge_result_t wedge_run(session_t *s, const char *line, uint32_t length);
bool           wedge_failed(session_t *s, basic_error_code_t error);
void           wedge_reset(session_t *s);

#endif
