/* Chord theory: scales, diatonic chords, chord sets, names and voicings. Pure functions, no I/O,
 * so tests/theory_test.c can check them on x86 without a host. */
#pragma once

#define MAX_TONES 7      /* intervals in one chord quality (13th = 6) */
#define MAX_VOICE 8      /* notes in one voiced chord, bass included */
#define NUM_SLOTS 8      /* chords on the pads / screen */

enum { SCALE_MAJOR, SCALE_MINOR, SCALE_HARM_MINOR, SCALE_MEL_MINOR, SCALE_DORIAN, SCALE_PHRYGIAN,
       SCALE_LYDIAN, SCALE_MIXOLYDIAN, SCALE_LOCRIAN, NUM_SCALES };
/* append only (EXTENSION's options are saved by index); POWER = root, 5th, octave ("C5") */
enum { EXT_TRIAD, EXT_7TH, EXT_9TH, EXT_SUS2, EXT_SUS4, EXT_POWER, NUM_EXTS };
enum { VOICE_CLOSE, VOICE_DROP2, VOICE_DROP3, VOICE_SPREAD, NUM_VOICINGS };

typedef struct {
    int root;                  /* pitch class 0..11 */
    int n;                     /* tones; 0 = empty slot */
    int iv[MAX_TONES];         /* semitones above the root, ascending, iv[0] == 0 */
    const char *quality;       /* "m7", "maj9", ... ("" for a major triad) */
    int spell;                 /* how its root is spelled: SPELL_KEY (the caller's flats), SPELL_SHARP, SPELL_FLAT */
} chord_t;
enum { SPELL_KEY, SPELL_SHARP, SPELL_FLAT };

typedef struct {
    int n;                     /* notes, ascending */
    int note[MAX_VOICE];       /* MIDI 0..127 */
} voicing_t;

/* mode: the scale the set is in on its key (Minor Pop is in minor), for its spelling and black-key colour */
typedef struct { const char *name, *chords; int mode; } chord_set_t;

extern const char *const SCALE_NAMES[NUM_SCALES];
extern const chord_set_t CHORD_SETS[];
extern const int NUM_CHORD_SETS;

/* Degree d (0..6) of a scale on key, stacked in thirds per ext; sus2/sus4 are built on the degree's root
 * (0 2 7 / 0 5 7) whatever the scale's 2nd, 4th and 5th are, and so is a power chord (0 7 12: B5 in C, not a b5). */
void diatonic_chord(int key, int scale, int degree, int ext, chord_t *out);
/* Degree (0..6) of pitch class pc in key/scale, or -1 if it isn't in the scale. */
int scale_degree(int key, int scale, int pc);
/* The chord a keyboard key plays in key/scale: the diatonic chord on pc, or for a note outside the scale a
 * borrowed one (a minor-3rd scale tries natural minor, then the parallel major; a major-3rd scale the other way
 * round; a non-diminished chord wins), else the Neapolitan bII, else a dim7. Returns 1 if diatonic.
 * *flats (may be NULL): how to spell its root (a borrowed bVII is Bb in C, a #iv dim7 F#). */
int key_chord(int key, int scale, int pc, int ext, chord_t *out, int *flats);
/* c with more colour, for black keys: a triad gets its 7th, a 7th or 6th chord its 9th, an add9 its 7th
 * (maj9, 9, m9). With a scale (>= 0) and c's root in it, the tone is picked from the scale where it fits (a maj7
 * still takes the natural 9th first); with scale -1 (CUSTOM) or a root off the scale, from c's quality: b7 for
 * minor, dominant, dim and sus chords, maj7 for major ones, the natural 9th first. A 9th chord or bigger goes
 * back to its triad, unless it has an altered tone (7b9, 7#9, maj7#11), which it keeps. */
void vary_chord(const chord_t *c, int key, int scale, chord_t *out);
/* Slot i of chord set s transposed to key; returns 0 (n = 0) past the set's last chord. */
int set_chord(int key, int set, int slot, chord_t *out);
/* Parse one set token ("vi", "bVII", "ii:m9", "V:7sus4") against key; 0 on error. */
int parse_chord(int key, const char *tok, int len, chord_t *out);

/* The quality table, for detection and for saving captured chords by index. */
int quality_count(void);
int quality_index(const char *name);              /* -1 if unknown */
int chord_from_quality(int root, int qi, chord_t *out);   /* 0 if qi is out of range */
const char *quality_name(int qi);                 /* "" for a major triad; NULL if out of range */
int quality_of(const chord_t *c);                 /* index of c's tones in the table, else of the longest match from the root; -1 if none */

/* Note name of a pitch class, spelled for the key (flats in flat keys). */
const char *pc_name(int pc, int flats);
/* How to spell a chord root pc in key/scale (SPELL_SHARP/SPELL_FLAT): a scale note by its degree's letter,
 * another by the usual chromatic degree (b2 b3 #4 b6 b7; raised 3rd, 6th and 7th). */
int root_spelling(int key, int scale, int pc);
/* The name of pitch class pc as a tone of c (root spelled flats unless c->spell says): Cdim's are C Eb Gb,
 * D7's in F D F# A C. */
const char *chord_note_name(const chord_t *c, int flats, int pc);
/* Whether a key/scale is spelled with flats. */
int key_uses_flats(int key, int scale);
/* "Cmaj7", "F#m7b5", "-" for an empty chord. flats spells the root unless c->spell does. */
void chord_name(const chord_t *c, int flats, char *buf, int len);

/* Button chords: a triad type (AUTO = the chord the key/scale gives that root) plus extension buttons.
 * A 9 with no 6 or 7 also adds the 7th (the key's for AUTO, maj7 for MAJ, else b7). qbuf (24+ bytes) holds the
 * name when the quality table has no such chord; *flats (may be NULL) how to spell it. Returns 1 when an AUTO
 * chord is diatonic. */
/* append only (CHORD TYPE's options are saved by index); POWER has no pad button, it is set on screen */
enum { BT_AUTO, BT_DIM, BT_MIN, BT_MAJ, BT_SUS, BT_POWER, NUM_BTYPES };
enum { BX_6 = 1, BX_M7 = 2, BX_MAJ7 = 4, BX_9 = 8 };
int button_chord(int key, int scale, int pc, int type, int ext, chord_t *out, char *qbuf, int qlen, int *flats);

typedef struct {
    int voicing;     /* VOICE_* */
    int inversion;   /* 0..3, wraps by chord size */
    int octave;      /* -2..+2 around C2..C3 (MPC numbering: 36 = C1, 60 = C3) */
    int bass;        /* add the root an octave below the chord */
    int voice_lead;  /* pick the inversion/octave nearest prev (ignores inversion); without bass the root stays lowest */
} voice_opts_t;

/* A power chord (root, 5th, octave): voiced as it is, whatever VOICING and INVERSION say. */
int is_power(const chord_t *c);
/* Voice c; prev (may be NULL or empty) is the last chord played, for voice leading. A power chord keeps its
 * shape (root at the bottom); voice leading only picks its octave. */
void voice_chord(const chord_t *c, const voice_opts_t *o, const voicing_t *prev, voicing_t *out);
