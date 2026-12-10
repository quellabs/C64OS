/*
 * Playing music and sound files (KERNAL_PLAY_FILE): reads them into memory,
 * where the sound driver (drivers/sound/sound.h) plays them from, and takes
 * the memory back when they have ended.
 */
#ifndef SIXTYFOUR_MUSIC_H
#define SIXTYFOUR_MUSIC_H

#include <stdint.h>

int64_t music_play(const char *path);
void    music_collect(void);

#endif
