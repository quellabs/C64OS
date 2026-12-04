/*
 * Command interpreter: runs the line the user entered at the READY. prompt.
 * A first, minimal version: one command word, looked up in a table. BASIC
 * comes later and will take over from here.
 */
#ifndef SIXTYFOUR_COMMANDS_H
#define SIXTYFOUR_COMMANDS_H

void command_execute(const char *line);
int  command_show(int what);

#endif
