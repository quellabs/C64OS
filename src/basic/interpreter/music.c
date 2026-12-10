/*
 * Music (docs/basic.md, "Sound"): PLAY, PLAYFILE, INSTRUMENT, SOUND and
 * SILENCE, and SixtyFour.Playing. SIXTYFOUR OS's own: FreeBASIC only has BEEP.
 *
 * PLAY's strings are QBasic's. They become MIDI messages, which the KERNAL
 * plays in the background (KERNAL_PLAY), each channel on the track of its
 * number. A string is read twice: once for mistakes, so a wrong one plays
 * nothing, and once to play it.
 */
#include "basic/interpreter/runtime.h"

#define BATCH 64 /* messages handed to the KERNAL at a time */

/* MIDI's messages, for channel 0. */
#define NOTE_OFF   0x80
#define NOTE_ON    0x90
#define INSTRUMENT 0xC0

/* A PLAY string being read. */
typedef struct {
    interp_t     *in;
    const char   *at, *end; /* what is still to read */
    tune_t        tune;     /* the settings so far */
    bool          send;     /* play it, not just check it */
    uint32_t      channel;  /* from 0 */
    uint32_t      wait;     /* time since the last message, in MIDI's clock */
    kernal_midi_t batch[BATCH];
    uint32_t      count;
    uint32_t      line;
} player_t;

/* General MIDI's instruments, 1 to 128, each ended by "|". */
static const char instruments[] =
    "ACOUSTIC GRAND PIANO|BRIGHT ACOUSTIC PIANO|ELECTRIC GRAND PIANO|HONKY-TONK PIANO|"
    "ELECTRIC PIANO 1|ELECTRIC PIANO 2|HARPSICHORD|CLAVINET|CELESTA|GLOCKENSPIEL|"
    "MUSIC BOX|VIBRAPHONE|MARIMBA|XYLOPHONE|TUBULAR BELLS|DULCIMER|DRAWBAR ORGAN|"
    "PERCUSSIVE ORGAN|ROCK ORGAN|CHURCH ORGAN|REED ORGAN|ACCORDION|HARMONICA|"
    "TANGO ACCORDION|ACOUSTIC GUITAR (NYLON)|ACOUSTIC GUITAR (STEEL)|"
    "ELECTRIC GUITAR (JAZZ)|ELECTRIC GUITAR (CLEAN)|ELECTRIC GUITAR (MUTED)|"
    "OVERDRIVEN GUITAR|DISTORTION GUITAR|GUITAR HARMONICS|ACOUSTIC BASS|"
    "ELECTRIC BASS (FINGER)|ELECTRIC BASS (PICK)|FRETLESS BASS|SLAP BASS 1|SLAP BASS 2|"
    "SYNTH BASS 1|SYNTH BASS 2|VIOLIN|VIOLA|CELLO|CONTRABASS|TREMOLO STRINGS|"
    "PIZZICATO STRINGS|ORCHESTRAL HARP|TIMPANI|STRING ENSEMBLE 1|STRING ENSEMBLE 2|"
    "SYNTH STRINGS 1|SYNTH STRINGS 2|CHOIR AAHS|VOICE OOHS|SYNTH VOICE|ORCHESTRA HIT|"
    "TRUMPET|TROMBONE|TUBA|MUTED TRUMPET|FRENCH HORN|BRASS SECTION|SYNTH BRASS 1|"
    "SYNTH BRASS 2|SOPRANO SAX|ALTO SAX|TENOR SAX|BARITONE SAX|OBOE|ENGLISH HORN|BASSOON|"
    "CLARINET|PICCOLO|FLUTE|RECORDER|PAN FLUTE|BLOWN BOTTLE|SHAKUHACHI|WHISTLE|OCARINA|"
    "LEAD 1 (SQUARE)|LEAD 2 (SAWTOOTH)|LEAD 3 (CALLIOPE)|LEAD 4 (CHIFF)|LEAD 5 (CHARANG)|"
    "LEAD 6 (VOICE)|LEAD 7 (FIFTHS)|LEAD 8 (BASS + LEAD)|PAD 1 (NEW AGE)|PAD 2 (WARM)|"
    "PAD 3 (POLYSYNTH)|PAD 4 (CHOIR)|PAD 5 (BOWED)|PAD 6 (METALLIC)|PAD 7 (HALO)|"
    "PAD 8 (SWEEP)|FX 1 (RAIN)|FX 2 (SOUNDTRACK)|FX 3 (CRYSTAL)|FX 4 (ATMOSPHERE)|"
    "FX 5 (BRIGHTNESS)|FX 6 (GOBLINS)|FX 7 (ECHOES)|FX 8 (SCI-FI)|SITAR|BANJO|SHAMISEN|"
    "KOTO|KALIMBA|BAGPIPE|FIDDLE|SHANAI|TINKLE BELL|AGOGO|STEEL DRUMS|WOODBLOCK|"
    "TAIKO DRUM|MELODIC TOM|SYNTH DRUM|REVERSE CYMBAL|GUITAR FRET NOISE|BREATH NOISE|"
    "SEASHORE|BIRD TWEET|TELEPHONE RING|HELICOPTER|APPLAUSE|GUNSHOT|";

/**
 * Ends all sound, and has PLAY and the channels start afresh: as a program
 * starts, or is stopped.
 *
 * @param in  the interpreter
 */
void interp_silence(interp_t *in) {
    in->io->silence(in->io);
    for (uint32_t i = 0; i < MUSIC_CHANNELS; i++) {
        in->tunes[i] =
            (tune_t){ .octave = 4, .length = 4, .volume = 100, .sounds = 7, .tempo = 120 };
    }
}

/**
 * A letter in capitals.
 *
 * @param c  the letter, or any other character
 * @return   it
 */
static char capital(char c) {
    return (char)(c >= 'a' && c <= 'z' ? c - 32 : c);
}

/* ---- PLAY ---------------------------------------------------------------- */

/**
 * Stops at a mistake in the string.
 *
 * @param p  the player
 */
__attribute__((noreturn)) static void mistake(const player_t *p) {
    interp_raise(p->in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, p->line);
}

/**
 * Hands the messages so far to the KERNAL, waiting for room on the track.
 *
 * @param p  the player
 */
static void flush(player_t *p) {
    uint32_t done = 0;
    while (done < p->count) {
        basic_io_t *io = p->in->io;
        int64_t     r  = io->play(io, p->channel, p->batch + done, p->count - done);
        if (r < 0) {
            kernal_error(p->in, r, p->line);
        }
        done += (uint32_t)r;
        if (done < p->count) {
            interp_wait(p->in, 1, p->line);
        }
    }
    p->count = 0;
}

/**
 * Plays a message, at the time reached.
 *
 * @param p       the player
 * @param status  NOTE_ON and the like; 0 for a pause
 * @param data1   the message's first value
 * @param data2   and its second
 */
static void message(player_t *p, uint8_t status, uint8_t data1, uint8_t data2) {
    if (!p->send) {
        return;
    }
    if (status) {
        status = (uint8_t)(status + p->channel);
    }
    p->batch[p->count++] =
        (kernal_midi_t){ .wait = p->wait, .status = status, .data1 = data1, .data2 = data2 };
    p->wait = 0;
    if (p->count == BATCH) {
        flush(p);
    }
}

/**
 * The next character, past blanks, if there is one; it stays.
 *
 * @param p  the player
 * @return   it, in capitals; 0 at the end
 */
static char peek(player_t *p) {
    while (p->at < p->end && (*p->at == ' ' || *p->at == '\t')) {
        p->at++;
    }
    return p->at < p->end ? capital(*p->at) : 0;
}

/**
 * Takes the next character if it is the one given.
 *
 * @param p  the player
 * @param c  the character
 * @return   whether it was
 */
static bool take(player_t *p, char c) {
    if (peek(p) != c) {
        return false;
    }
    p->at++;
    return true;
}

/**
 * Reads a number within bounds.
 *
 * @param p     the player
 * @param low   the lowest there may be
 * @param high  the highest
 * @param none  what it is if there is none; below 0: there must be one
 * @return      the number
 */
static uint32_t number(player_t *p, uint32_t low, uint32_t high, int32_t none) {
    char     c = peek(p);
    uint32_t n = 0;
    if (c < '0' || c > '9') {
        if (none < 0) {
            mistake(p);
        }
        return (uint32_t)none;
    }

    for (; c >= '0' && c <= '9' && n <= high; c = peek(p)) {
        n = n * 10 + (uint32_t)(c - '0');
        p->at++;
    }
    if (n < low || n > high) {
        mistake(p);
    }
    return n;
}

/**
 * The time a note or a pause takes: that of its length, half as much
 * again for a dot after it, and half of that for another.
 *
 * @param p       the player, at the dots
 * @param length  4 for a quarter note
 * @return        the time, in MIDI's clock
 */
static uint32_t duration(player_t *p, uint32_t length) {
    uint32_t whole = KERNAL_MIDI_HZ * 60 * 4 / p->tune.tempo;
    uint32_t part  = whole / length;
    uint32_t time  = part;
    while (take(p, '.')) {
        part /= 2;
        time += part;
    }
    return time;
}

/**
 * Plays a note.
 *
 * @param p     the player
 * @param note  MIDI's number for it
 * @param time  how long it takes
 */
static void play_note(player_t *p, int32_t note, uint32_t time) {
    if (note < 0 || note > 127) {
        mistake(p);
    }
    uint32_t sounds = time * p->tune.sounds / 8;

    message(p, NOTE_ON, (uint8_t)note, p->tune.volume);
    p->wait += sounds;
    message(p, NOTE_OFF, (uint8_t)note, 0);
    p->wait += time - sounds;
}

/**
 * Plays a note by its letter: sharp or flat, and its length, may follow.
 *
 * @param p       the player, after the letter
 * @param letter  A to G
 */
static void letter_note(player_t *p, char letter) {
    static const int8_t keys[] = { 9, 11, 0, 2, 4, 5, 7 }; /* A to G, from C */

    int32_t note = (p->tune.octave + 1) * 12 + keys[letter - 'A'];
    if (take(p, '#') || take(p, '+')) {
        note++;
    } else if (take(p, '-')) {
        note--;
    }
    uint32_t length = number(p, 1, 64, p->tune.length);
    play_note(p, note, duration(p, length));
}

/**
 * Sets how much of a note sounds: ML all, MN seven eighths, MS three
 * quarters. MB and MF, QBasic's background and foreground, do nothing.
 *
 * @param p  the player, after the M
 */
static void articulation(player_t *p) {
    if (take(p, 'L')) {
        p->tune.sounds = 8;
    } else if (take(p, 'N')) {
        p->tune.sounds = 7;
    } else if (take(p, 'S')) {
        p->tune.sounds = 6;
    } else if (!take(p, 'B') && !take(p, 'F')) {
        mistake(p);
    }
}

/**
 * Plays a note by its number, N: 1 to 84, 1 being the C of octave 0; 0 is
 * a pause.
 *
 * @param p  the player, after the N
 */
static void numbered_note(player_t *p) {
    uint32_t n    = number(p, 0, 84, -1);
    uint32_t time = duration(p, p->tune.length);
    if (n > 0) {
        play_note(p, (int32_t)n + 11, time);
    } else {
        p->wait += time;
    }
}

/**
 * Runs one command that is no letter's note.
 *
 * @param p  the player, after the command's letter
 * @param c  the letter, in capitals
 */
static void command(player_t *p, char c) {
    switch (c) {
    case 'N':
        numbered_note(p);
        break;
    case 'P':
    case 'R':
        p->wait += duration(p, number(p, 1, 64, p->tune.length));
        break;
    case 'O':
        p->tune.octave = (uint8_t)number(p, 0, 8, -1);
        break;
    case 'L':
        p->tune.length = (uint8_t)number(p, 1, 64, -1);
        break;
    case 'T':
        p->tune.tempo = number(p, 32, 255, -1);
        break;
    case 'V':
        p->tune.volume = (uint8_t)number(p, 0, 127, -1);
        break;
    case 'M':
        articulation(p);
        break;
    case '<':
        p->tune.octave -= p->tune.octave > 0;
        break;
    case '>':
        p->tune.octave += p->tune.octave < 8;
        break;
    default:
        mistake(p);
    }
}

/**
 * Reads a whole string, playing it or not.
 *
 * @param p       the player
 * @param text    the string
 * @param length  its length
 * @param send    whether to play it
 */
static void read_string(player_t *p, const char *text, uint32_t length, bool send) {
    p->at   = text;
    p->end  = text + length;
    p->tune = p->in->tunes[p->channel];
    p->send = send;
    p->wait = 0;

    for (char c = peek(p); c; c = peek(p)) {
        p->at++;
        if (c >= 'A' && c <= 'G') {
            letter_note(p, c);
        } else {
            command(p, c);
        }
    }

    /* What is left of the last note, or a pause at the end. */
    if (p->wait > 0) {
        message(p, 0, 0, 0);
    }
    flush(p);
}

/**
 * A channel a statement names.
 *
 * @param in    the interpreter
 * @param node  its expression
 * @return      the channel, from 0; another than 1 to 16 is ILLEGAL
 *              FUNCTION CALL
 */
static uint32_t channel_number(interp_t *in, const ast_node_t *node) {
    int64_t channel = node->type == TYPE_STRING ? 0 : eval_integer(in, node);
    if (channel < 1 || channel > MUSIC_CHANNELS) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
    return (uint32_t)channel - 1;
}

/**
 * PLAY [channel,] string: plays notes, on channel 1 if none is given.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void play(interp_t *in, const ast_node_t *node) {
    const ast_node_t *first = required(in, node, 0), *second = argument(node, 1);
    const ast_node_t *text = second ? second : first;
    if (text->type != TYPE_STRING) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }

    static player_t p;
    p         = (player_t){ .in = in, .line = node->line };
    p.channel = second ? channel_number(in, first) : 0;

    /* Only a string without mistakes is played, and its settings kept. */
    basic_string_t *s = eval_string(in, text);
    read_string(&p, string_text(s), string_length(s), false);
    read_string(&p, string_text(s), string_length(s), true);
    in->tunes[p.channel] = p.tune;
    string_release(in->heap, s);
}

/* ---- The others ---------------------------------------------------------- */

/**
 * Whether a text starts with a word, in either case.
 *
 * @param at      the text, ended by a NUL
 * @param word    the word
 * @param length  its length
 * @return        true if it does
 */
static bool starts(const char *at, const char *word, uint32_t length) {
    for (uint32_t i = 0; i < length; i++) {
        if (at[i] != capital(word[i])) {
            return false;
        }
    }
    return true;
}

/**
 * Finds an instrument by its name, or part of it.
 *
 * @param word    the name
 * @param length  its length
 * @return        the number of the first that has it in its name, 1 to
 *                128, or 0 if none has
 */
static int64_t find_instrument(const char *word, uint32_t length) {
    int64_t n = 1;
    for (const char *at = instruments; *at; at++) {
        if (length > 0 && starts(at, word, length)) {
            return n;
        }
        n += *at == '|';
    }
    return 0;
}

/**
 * INSTRUMENT channel, instrument: by General MIDI's number, 1 to 128, or
 * its name. What PLAY plays on the channel from here on is played by it.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void instrument(interp_t *in, const ast_node_t *node) {
    uint32_t          channel = channel_number(in, required(in, node, 0));
    const ast_node_t *which   = required(in, node, 1);

    int64_t n;
    if (which->type == TYPE_STRING) {
        basic_string_t *s = eval_string(in, which);
        n                 = find_instrument(string_text(s), string_length(s));
        string_release(in->heap, s);
    } else {
        n = eval_integer(in, which);
    }
    if (n < 1 || n > 128) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }

    /* Behind the notes that wait on the channel's track. */
    static player_t p;
    p = (player_t){ .in = in, .send = true, .channel = channel, .line = node->line };
    message(&p, INSTRUMENT, (uint8_t)(n - 1), 0);
    flush(&p);
}

/**
 * SOUND hz, ms: a plain tone.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void sound(interp_t *in, const ast_node_t *node) {
    int64_t hz = eval_integer(in, required(in, node, 0));
    int64_t ms = eval_integer(in, required(in, node, 1));
    if (hz < 0 || hz > UINT32_MAX || ms < 0 || ms > UINT32_MAX
        || in->io->sound(in->io, (uint32_t)hz, (uint32_t)ms) < 0) {
        interp_raise(in, BASIC_ERR_ILLEGAL_FUNCTION_CALL, node->line);
    }
}

/**
 * Plays the file PLAYFILE names: a tune (.MID) or recorded sound (.WAV).
 *
 * @param in    the interpreter
 * @param node  the COMMAND or BUILTIN, with the path as its argument
 * @return      BASIC_OK, or the error
 */
static basic_error_code_t start_file(interp_t *in, const ast_node_t *node) {
    char path[KERNAL_NAME_MAX + 1];
    eval_path(in, required(in, node, 0), path);

    int64_t r = in->io->play_file(in->io, path);
    return r < 0 ? basic_kernal_error(r) : BASIC_OK;
}

/**
 * PLAYFILE as a statement: an error stops the program.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
static void play_file(interp_t *in, const ast_node_t *node) {
    basic_error_code_t code = start_file(in, node);
    if (code != BASIC_OK) {
        interp_raise(in, code, node->line);
    }
}

/**
 * SixtyFour.PlayFile(path) as a function: like KILL() and the others, it
 * does not stop the program for a file that does not play, but gives the
 * error's number, and sets ERR.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      0 if it worked, else the error's number
 */
double music_play_file(interp_t *in, const ast_node_t *node) {
    in->err = basic_error_number(start_file(in, node));
    return in->err;
}

/**
 * Runs PLAY, PLAYFILE, INSTRUMENT, SOUND or SILENCE.
 *
 * @param in    the interpreter
 * @param node  the COMMAND
 */
void exec_music(interp_t *in, const ast_node_t *node) {
    switch (node->op) {
    case TOK_PLAY:
        play(in, node);
        break;
    case TOK_INSTRUMENT:
        instrument(in, node);
        break;
    case TOK_PLAYFILE:
        play_file(in, node);
        break;
    case TOK_SOUND:
        sound(in, node);
        break;
    default: /* SILENCE */
        interp_silence(in);
        break;
    }
}

/**
 * SixtyFour.Playing([channel]): how much music is still to play, on one
 * channel, or on all and from files.
 *
 * @param in    the interpreter
 * @param node  the BUILTIN
 * @return      how many MIDI messages and files; 0 once all has ended
 */
double music_playing(interp_t *in, const ast_node_t *node) {
    const ast_node_t *which = argument(node, 0);
    uint32_t          first = which ? channel_number(in, which) : 0;
    uint32_t          last  = which ? first : KERNAL_TRACKS; /* the files */

    int64_t count = 0;
    for (uint32_t i = first; i <= last; i++) {
        count += in->io->playing(in->io, i);
    }
    return (double)count;
}
