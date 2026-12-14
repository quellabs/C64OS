/*
 * The commands that are enabled (TView::commandEnabled and the like): a
 * set of commands 0 to 255; commands above 255 are always enabled. At the
 * start all are enabled but the window commands, as in Turbo Vision,
 * which a window enables while it is selected.
 */
#include "tvision/tvision.h"
#include "lib/lib.h"

#define COMMANDS TV_COMMANDS

static uint8_t set[COMMANDS / 8];
static bool    started, changed;

/**
 * Fills the set as it is at the start, the first time it is used.
 */
static void start(void) {
    static const uint16_t window_commands[] = { TV_CM_ZOOM, TV_CM_CLOSE, TV_CM_RESIZE, TV_CM_NEXT,
                                                TV_CM_PREV };
    if (started) {
        return;
    }
    started = true;
    for (size_t i = 0; i < sizeof set; i++) {
        set[i] = 0xFF;
    }
    for (size_t i = 0; i < sizeof window_commands / sizeof window_commands[0]; i++) {
        uint16_t c = window_commands[i];
        set[c / 8] &= (uint8_t)~(1u << (c % 8));
    }
}

/**
 * Whether a command is enabled.
 *
 * @param command  the command
 * @return         true if it is
 */
bool tv_command_enabled(uint16_t command) {
    start();
    return command >= COMMANDS || (set[command / 8] & (1u << (command % 8)));
}

/**
 * Enables or disables one command, noting a change.
 *
 * @param command  the command
 * @param enable   enable it, or disable it
 */
static void set_command(uint16_t command, bool enable) {
    start();
    if (command >= COMMANDS || tv_command_enabled(command) == enable) {
        return;
    }
    set[command / 8] ^= (uint8_t)(1u << (command % 8));
    changed = true;
}

/**
 * Enables a command.
 *
 * @param command  the command
 */
void tv_enable_command(uint16_t command) {
    set_command(command, true);
}

/**
 * Disables a command.
 *
 * @param command  the command
 */
void tv_disable_command(uint16_t command) {
    set_command(command, false);
}

/**
 * Enables commands.
 *
 * @param commands  the commands
 * @param count     how many
 */
void tv_enable_commands(const uint16_t *commands, size_t count) {
    for (size_t i = 0; i < count; i++) {
        set_command(commands[i], true);
    }
}

/**
 * Disables commands.
 *
 * @param commands  the commands
 * @param count     how many
 */
void tv_disable_commands(const uint16_t *commands, size_t count) {
    for (size_t i = 0; i < count; i++) {
        set_command(commands[i], false);
    }
}

/**
 * Whether the set changed since the last call, which the program
 * broadcasts as TV_CM_COMMAND_SET_CHANGED.
 *
 * @return  true if it did
 */
bool tv_commands_changed(void) {
    bool was = changed;
    changed  = false;
    return was;
}

/**
 * The commands enabled now, to put back later (TView::getCommands).
 *
 * @return  the set
 */
tv_command_set_t tv_get_commands(void) {
    tv_command_set_t s;
    start();
    memcpy(s.bits, set, sizeof set);
    return s;
}

/**
 * Enables exactly the commands of a set (TView::setCommands).
 *
 * @param s  the set
 */
void tv_set_commands(const tv_command_set_t *s) {
    start();
    if (memcmp(set, s->bits, sizeof set) != 0) {
        memcpy(set, s->bits, sizeof set);
        changed = true;
    }
}
