/*
 * Command interpreter: runs the line the user entered at the READY. prompt.
 * A first, minimal version: one command word, looked up in a table. BASIC
 * comes later and will take over from here.
 */
#ifndef C64OS_COMMANDS_H
#define C64OS_COMMANDS_H

/* Runs one line. Prints ?SYNTAX ERROR for an unknown command; an empty line
 * does nothing. Prints READY. afterwards unless the line was empty. */
void command_execute(const char *line);

#endif
