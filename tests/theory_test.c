/* Offline checks of the chord theory and of the engine end to end (MIDI in -> notes out through a
 * capture sink). Built and run by vst/test.sh under ASan/UBSan. Exit 1 on failure. */
#include "theory.h"
#include "seq_out.h"
#include "synth.h"
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#ifdef HAVE_ALSA
#include <alsa/asoundlib.h>
#include <stddef.h>
#endif

static int fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

static void name_of(int key, int scale, int deg, int ext, char *buf) {
    chord_t c;
    diatonic_chord(key, scale, deg, ext, &c);
    chord_name(&c, key_uses_flats(key, scale), buf, 32);
}

static void expect_row(int key, int scale, int ext, const char *want) {
    char got[256] = "", b[32];
    for (int d = 0; d < 7; d++) { name_of(key, scale, d, ext, b); strcat(got, d ? " " : ""); strcat(got, b); }
    CHECK(!strcmp(got, want), "%s %s ext %d: got '%s', want '%s'", pc_name(key, 0), SCALE_NAMES[scale], ext, got, want);
}

static void expect_keys(int key, int scale, int ext, const char *want) {
    char got[256] = "", name[32];
    chord_t c;
    for (int pc = 0; pc < 12; pc++) {
        int fl;
        key_chord(key, scale, (key + pc) % 12, ext, &c, &fl);
        chord_name(&c, fl, name, sizeof name);
        strcat(got, pc ? " " : ""); strcat(got, name);
    }
    CHECK(!strcmp(got, want), "keys %d/%d/%d: got '%s' want '%s'", key, scale, ext, got, want);
}

static void expect_vary(int key, int scale, int ext, const char *want) {
    char got[256] = "", name[32];
    chord_t c, v;
    for (int d = 0; d < 7; d++) {
        diatonic_chord(key, scale, d, ext, &c);
        vary_chord(&c, key, scale, &v);
        chord_name(&v, 0, name, sizeof name);
        strcat(got, d ? " " : ""); strcat(got, name);
    }
    CHECK(!strcmp(got, want), "vary %d/%d/%d: got '%s' want '%s'", key, scale, ext, got, want);
}

static void expect_set(int key, int set, const char *want) {
    char got[256] = "", name[32];
    chord_t c;
    for (int i = 0; i < NUM_SLOTS && set_chord(key, set, i, &c); i++) {
        chord_name(&c, key_uses_flats(key, CHORD_SETS[set].mode), name, sizeof name);
        strcat(got, i ? " " : ""); strcat(got, name);
    }
    CHECK(!strcmp(got, want), "set %s in %d: got '%s' want '%s'", CHORD_SETS[set].name, key, got, want);
}

/* the black key of every chord in a set, coloured in the set's mode */
static void expect_set_vary(int key, int set, int mode, const char *want) {
    char got[256] = "", name[32];
    chord_t c, v;
    for (int i = 0; i < NUM_SLOTS && set_chord(key, set, i, &c); i++) {
        vary_chord(&c, key, mode, &v);
        chord_name(&v, 0, name, sizeof name);
        strcat(got, i ? " " : ""); strcat(got, name);
    }
    CHECK(!strcmp(got, want), "set vary %s in %d mode %d: got '%s' want '%s'", CHORD_SETS[set].name, key, mode, got, want);
}

static void expect_notes(const chord_t *c, int flats, const char *want) {
    char got[64] = "";
    for (int i = 0; i < c->n; i++) { strcat(got, i ? " " : ""); strcat(got, chord_note_name(c, flats, c->root + c->iv[i])); }
    CHECK(!strcmp(got, want), "notes: got '%s' want '%s'", got, want);
}

static int set_index(const char *name) {
    for (int i = 0; i < NUM_CHORD_SETS; i++) if (!strcmp(CHORD_SETS[i].name, name)) return i;
    CHECK(0, "no set %s", name);
    return 0;
}

static void test_spelling_theory(void) {
    int minor_pop = set_index("Minor Pop"), trap = set_index("Trap Minor"), phryg = set_index("Phrygian Dark");
    int jazz = set_index("Jazz ii-V-I"), lofi = set_index("Lo-Fi");
    CHECK(CHORD_SETS[minor_pop].mode == SCALE_MINOR && CHORD_SETS[set_index("Dorian Groove")].mode == SCALE_DORIAN &&
          CHORD_SETS[phryg].mode == SCALE_PHRYGIAN && CHORD_SETS[jazz].mode == SCALE_MAJOR, "set modes");
    /* sets spelled for their mode: C minor reads Ab Eb Bb, not G# D# A#. Where the mode's parent major is F#/Gb or
     * B/Cb either way works, and the KEY option's own name decides: KEY Eb (minor: Gb major) reads Ebm, not D#m */
    expect_set(0, minor_pop, "Cm Ab Eb Bb Fm Gm Cm7 Bbadd9");
    expect_set(7, minor_pop, "Gm Eb Bb F Cm Dm Gm7 Fadd9");
    expect_set(3, minor_pop, "Ebm B Gb Db Abm Bbm Ebm7 Dbadd9");
    expect_set(8, minor_pop, "Abm E B Gb Dbm Ebm Abm7 Gbadd9");
    expect_set(6, minor_pop, "F#m D A E Bm C#m F#m7 Eadd9");
    expect_set(3, phryg, "Ebm E Db Ebm7 Emaj7 Abm7 Dbm Gb");
    expect_set(10, phryg, "Bbm B Ab Bbm7 Bmaj7 Ebm7 Abm Db");
    expect_row(3, SCALE_MINOR, 0, "Ebm Fdim Gb Abm Bbm B Db");
    expect_row(8, SCALE_MINOR, 0, "Abm Bbdim B Dbm Ebm E Gb");
    expect_row(11, SCALE_MAJOR, 0, "B C#m D#m E F# G#m A#dim");
    expect_row(6, SCALE_MAJOR, 0, "F# G#m A#m B C# D#m Fdim");
    expect_set(2, jazz, "Em9 A13 Dmaj9 Bm9 F#m7 B7b9 E9 Eb7");
    /* black keys in the set's mode: Cm7 not CmMaj7, Abmaj9 not Abmaj7#9, add9 -> 9, 7b9 kept */
    expect_set_vary(0, minor_pop, SCALE_MINOR, "Cm7 Abmaj7 Ebmaj7 Bb7 Fm7 Gm7 Cm9 Bb9");
    expect_set_vary(0, trap, SCALE_MINOR, "Cm7 Abmaj9 Gm7 Cm9 Fm9 Dbmaj9 Bb7 G7b9");
    expect_set_vary(0, phryg, SCALE_PHRYGIAN, "Cm7 Dbmaj7 Bb7 Cm7b9 Dbmaj9 Fm9 Bbm7 Eb7");
    /* off the mode (Lo-Fi's bVI in major): from the quality, so a maj7 takes the natural 9th */
    expect_set_vary(0, lofi, SCALE_MAJOR, "Dm Gsus4 Cmaj9 Am9 Fmaj9 Em7b9 Abmaj9 G7b9");
    /* CUSTOM (no scale): b7 for minor, dominant, dim and sus, maj7 for major, natural 9ths */
    chord_t c, v;
    char b[32];
    static const struct { const char *q, *want; } CUST[] = {
        {"", "Cmaj7"}, {"m", "Cm7"}, {"dim", "Cm7b5"}, {"sus4", "C7sus4"}, {"aug", "Cmaj7#5"}, {"7", "C9"}, {"m7", "Cm9"},
        {"maj7", "Cmaj9"}, {"add9", "Cmaj9"}, {"madd9", "Cm9"}, {"7b9", "C7b9"}, {"m9", "Cm"}, {"6", "C6/9"},
    };
    for (unsigned i = 0; i < sizeof CUST / sizeof CUST[0]; i++) {
        chord_from_quality(0, quality_index(CUST[i].q), &c);
        vary_chord(&c, 0, -1, &v);
        chord_name(&v, 0, b, sizeof b);
        CHECK(!strcmp(b, CUST[i].want), "custom vary C%s: got %s want %s", CUST[i].q, b, CUST[i].want);
    }
    /* borrowed chords: natural minor first in minor-3rd scales (Bb, not A#dim, in C harmonic minor; Ab, not
     * G#dim, in melodic minor), a non-diminished one over a dim (Phrygian's D is Dm) */
    expect_keys(0, SCALE_HARM_MINOR, EXT_TRIAD, "Cm Db Ddim Ebaug Em Fm F#dim G Ab Am Bb Bdim");
    expect_keys(0, SCALE_MEL_MINOR, EXT_TRIAD, "Cm Db Dm Ebaug Em F F#dim G Ab Adim Bb Bdim");
    expect_keys(0, SCALE_DORIAN, EXT_TRIAD, "Cm Db Dm Eb Em F F#dim Gm Ab Adim Bb Bdim");
    expect_keys(0, SCALE_PHRYGIAN, EXT_TRIAD, "Cm Db Dm Eb Em Fm F#dim Gdim Ab Am Bbm Bdim");
    expect_keys(2, SCALE_HARM_MINOR, EXT_TRIAD, "Dm Eb Edim Faug F#m Gm G#dim A Bb Bm C C#dim");
    /* Now Playing notes, spelled from the chord */
    chord_from_quality(0, quality_index("dim"), &c); expect_notes(&c, 0, "C Eb Gb");
    chord_from_quality(2, quality_index("7"), &c); expect_notes(&c, 1, "D F# A C");
    chord_from_quality(4, quality_index("7#9"), &c); expect_notes(&c, 0, "E G# B D G");
    chord_from_quality(6, quality_index("m7b5"), &c); c.spell = root_spelling(0, SCALE_MAJOR, 6); expect_notes(&c, 1, "F# A C E");
    set_chord(0, jazz, 7, &c); expect_notes(&c, 0, "Db F Ab B");
    CHECK(root_spelling(0, SCALE_MAJOR, 3) == SPELL_FLAT && root_spelling(0, SCALE_MAJOR, 6) == SPELL_SHARP &&
          root_spelling(7, SCALE_MAJOR, 1) == SPELL_SHARP && root_spelling(4, SCALE_MINOR, 3) == SPELL_SHARP, "root_spelling");
}

static void test_theory(void) {
    expect_row(0, SCALE_MAJOR, EXT_TRIAD, "C Dm Em F G Am Bdim");
    expect_row(0, SCALE_MAJOR, EXT_7TH, "Cmaj7 Dm7 Em7 Fmaj7 G7 Am7 Bm7b5");
    expect_row(0, SCALE_MAJOR, EXT_9TH, "Cmaj9 Dm9 Em7b9 Fmaj9 G9 Am9 Bm7b5b9");
    expect_row(9, SCALE_MINOR, EXT_7TH, "Am7 Bm7b5 Cmaj7 Dm7 Em7 Fmaj7 G7");
    expect_row(9, SCALE_HARM_MINOR, EXT_7TH, "AmMaj7 Bm7b5 Cmaj7#5 Dm7 E7 Fmaj7 G#dim7");
    expect_row(9, SCALE_HARM_MINOR, EXT_9TH, "AmMaj9 Bm7b5b9 Cmaj9#5 Dm9 E7b9 Fmaj7#9 G#dim7b9");
    expect_row(5, SCALE_MAJOR, EXT_TRIAD, "F Gm Am Bb C Dm Edim");
    expect_row(2, SCALE_MINOR, EXT_TRIAD, "Dm Edim F Gm Am Bb C");
    /* keys: every pitch class in C major and A minor; off the scale, borrowed chords */
    expect_keys(0, SCALE_MAJOR, EXT_TRIAD, "C Db Dm Eb Em F F#dim G Ab Am Bb Bdim");
    expect_keys(0, SCALE_MAJOR, EXT_7TH, "Cmaj7 Dbmaj7 Dm7 Ebmaj7 Em7 Fmaj7 F#dim7 G7 Abmaj7 Am7 Bb7 Bm7b5");
    expect_keys(9, SCALE_MINOR, EXT_TRIAD, "Am Bb Bdim C C#m Dm D#dim Em F F#m G G#dim");
    /* black-key colour: triad -> 7th from the scale, 7th -> 9th, 9th -> triad (an altered 9th stays) */
    expect_vary(0, SCALE_MAJOR, EXT_TRIAD, "Cmaj7 Dm7 Em7 Fmaj7 G7 Am7 Bm7b5");
    expect_vary(0, SCALE_MAJOR, EXT_7TH, "Cmaj9 Dm9 Em7b9 Fmaj9 G9 Am9 Bm7b5b9");
    expect_vary(0, SCALE_MAJOR, EXT_9TH, "C Dm Em7b9 F G Am Bm7b5b9");
    /* sus chords are built on each degree's root, and take their b7 even off the scale */
    expect_vary(0, SCALE_MAJOR, EXT_SUS4, "C7sus4 D7sus4 E7sus4 F7sus4 G7sus4 A7sus4 B7sus4");
    expect_row(0, SCALE_MAJOR, EXT_SUS2, "Csus2 Dsus2 Esus2 Fsus2 Gsus2 Asus2 Bsus2");
    expect_row(0, SCALE_PHRYGIAN, EXT_SUS2, "Csus2 Dbsus2 Ebsus2 Fsus2 Gsus2 Absus2 Bbsus2");
    expect_row(0, SCALE_LYDIAN, EXT_SUS4, "Csus4 Dsus4 Esus4 F#sus4 Gsus4 Asus4 Bsus4");
    /* spelled by the degree's letter: D harmonic minor's 7th is C#, not Db */
    expect_row(2, SCALE_HARM_MINOR, EXT_7TH, "DmMaj7 Em7b5 Fmaj7#5 Gm7 A7 Bbmaj7 C#dim7");
    expect_row(0, SCALE_LOCRIAN, EXT_TRIAD, "Cdim Db Ebm Fm Gb Ab Bbm");

    /* every scale, degree, key and extension must produce a chord the quality table names, and so must its
     * black-key variation and every keyboard key in SCALE NOTES */
    for (int k = 0; k < 12; k++)
        for (int s = 0; s < NUM_SCALES; s++)
            for (int e = 0; e < NUM_EXTS; e++) {
                for (int d = 0; d < 7; d++) {
                    chord_t c, v;
                    diatonic_chord(k, s, d, e, &c);
                    CHECK(strcmp(c.quality, "?") && quality_of(&c) >= 0, "unnamed chord: key %d %s degree %d ext %d", k, SCALE_NAMES[s], d, e);
                    CHECK(c.n >= 3 && c.iv[0] == 0, "bad chord shape");
                    if (e == EXT_SUS2 || e == EXT_SUS4)
                        CHECK(c.n == 3 && c.iv[1] == (e == EXT_SUS2 ? 2 : 5) && c.iv[2] == 7, "sus on the root: key %d %s degree %d", k, SCALE_NAMES[s], d);
                    vary_chord(&c, k, s, &v);
                    CHECK(quality_of(&v) >= 0 && v.n >= c.n - 2, "unnamed variation: key %d %s degree %d ext %d", k, SCALE_NAMES[s], d, e);
                }
                for (int pc = 0; pc < 12; pc++) {
                    chord_t c;
                    key_chord(k, s, pc, e, &c, NULL);
                    CHECK(quality_of(&c) >= 0, "unnamed key chord: key %d %s pc %d ext %d", k, SCALE_NAMES[s], pc, e);
                }
            }

    /* every set: 1..8 chords, every token parses */
    for (int s = 0; s < NUM_CHORD_SETS; s++) {
        int n = 0;
        const char *p = CHORD_SETS[s].chords;
        for (const char *q = p; *q; q++) if (*q != ' ' && (q == p || q[-1] == ' ')) n++;
        CHECK(n >= 1 && n <= NUM_SLOTS, "set %s has %d chords", CHORD_SETS[s].name, n);
        for (int i = 0; i < n; i++) {
            chord_t c;
            CHECK(set_chord(0, s, i, &c) && c.n >= 3, "set %s chord %d does not parse", CHORD_SETS[s].name, i + 1);
        }
        chord_t c;
        CHECK(!set_chord(0, s, n, &c) && c.n == 0, "set %s: slot past the end is not empty", CHORD_SETS[s].name);
    }
    chord_t c;
    char b[32];
    set_chord(9, 10, 0, &c); chord_name(&c, 0, b, sizeof b); CHECK(!strcmp(b, "Am"), "Minor Pop in A slot 1: %s", b);
    set_chord(9, 10, 1, &c); chord_name(&c, 0, b, sizeof b); CHECK(!strcmp(b, "F"), "Minor Pop in A slot 2: %s", b);
    /* spelled from the numeral, whatever flats the caller passes: the tritone sub is Db7 in C, not C#7 */
    set_chord(0, 5, 7, &c); chord_name(&c, 0, b, sizeof b); CHECK(!strcmp(b, "Db7"), "ii-V-I tritone sub: %s", b);
    CHECK(!parse_chord(0, "x", 1, &c) && !parse_chord(0, "I:nope", 6, &c) && !parse_chord(0, "ivv", 3, &c), "bad tokens parse");
    CHECK(parse_chord(0, "#iv:m7b5", 8, &c) && c.root == 6, "#iv root");
    CHECK(parse_chord(0, "bvii", 4, &c) && c.root == 10 && !strcmp(c.quality, "m"), "bvii minor");
    test_spelling_theory();

    /* voicings */
    voice_opts_t o = {VOICE_CLOSE, 0, 0, 0, 0};
    voicing_t v, prev = {0};
    diatonic_chord(0, SCALE_MAJOR, 0, EXT_7TH, &c);
    voice_chord(&c, &o, NULL, &v);
    CHECK(v.n == 4 && v.note[0] == 48 && v.note[3] == 59, "Cmaj7 close at C3");
    o.inversion = 1; voice_chord(&c, &o, NULL, &v);
    CHECK(v.note[0] == 52 && v.note[3] == 60, "Cmaj7 1st inversion");
    o.inversion = 0; o.voicing = VOICE_DROP2; voice_chord(&c, &o, NULL, &v);
    CHECK(v.note[0] == 43 && v.n == 4, "Cmaj7 drop 2 (G below)");
    o.voicing = VOICE_CLOSE; o.bass = 1; voice_chord(&c, &o, NULL, &v);
    CHECK(v.n == 5 && v.note[0] == 36, "bass note C2 under the chord");

    /* voice leading: walking around the circle of fifths stays in register and moves little */
    o = (voice_opts_t){VOICE_CLOSE, 0, 0, 0, 1};
    int maxmove = 0;
    for (int i = 0; i < 48; i++) {
        diatonic_chord((i * 7) % 12, SCALE_MAJOR, 0, EXT_7TH, &c);
        voice_chord(&c, &o, &prev, &v);
        for (int k = 0; k < v.n; k++) CHECK(v.note[k] >= 40 && v.note[k] <= 84, "voice leading drifted: %d", v.note[k]);
        if (prev.n) { int m = abs(v.note[0] - prev.note[0]); if (m > maxmove) maxmove = m; }
        prev = v;
    }
    CHECK(maxmove <= 7, "voice leading moved the bottom voice %d semitones", maxmove);
}


static void expect_button(int pc, int type, int ext, const char *want) {
    chord_t c;
    char q[32], got[48];
    int fl;
    button_chord(0, SCALE_MAJOR, pc, type, ext, &c, q, sizeof q, &fl);
    chord_name(&c, fl, got, sizeof got);
    CHECK(!strcmp(got, want), "button %d/%d/%d: got '%s' want '%s'", pc, type, ext, got, want);
}

/* chord-type buttons + extensions, in C major */
static void test_buttons(void) {
    expect_button(2, BT_AUTO, 0, "Dm");                       /* no buttons: the key's triad */
    expect_button(2, BT_AUTO, BX_M7, "Dm7");
    expect_button(2, BT_AUTO, BX_9, "Dm9");                   /* a 9 alone brings the key's 7th */
    expect_button(0, BT_AUTO, BX_9, "Cmaj9");
    expect_button(7, BT_AUTO, BX_9, "G9");
    expect_button(11, BT_AUTO, BX_M7, "Bm7b5");
    expect_button(10, BT_AUTO, BX_M7, "Bb7");                 /* off the scale: the borrowed chord */
    expect_button(0, BT_MAJ, BX_9, "Cmaj9");
    expect_button(9, BT_MIN, BX_6, "Am6");
    expect_button(7, BT_SUS, BX_M7, "G7sus4");
    expect_button(0, BT_SUS, BX_9, "C9sus4");
    expect_button(11, BT_DIM, BX_M7, "Bm7b5");
    expect_button(0, BT_DIM, BX_MAJ7, "CdimMaj7");
    expect_button(0, BT_MIN, BX_MAJ7, "CmMaj7");
    expect_button(0, BT_MAJ, BX_6 | BX_9, "C6/9");
    expect_button(0, BT_MAJ, BX_6 | BX_M7, "C7/6");
    expect_button(2, BT_AUTO, BX_6 | BX_MAJ7, "Dm(6,maj7)");  /* nothing in the table: spelled out */
    /* every combination gives a chord with the triad underneath and no repeated tone */
    for (int pc = 0; pc < 12; pc++)
        for (int t = 0; t < NUM_BTYPES; t++)
            for (int x = 0; x < 16; x++) {
                chord_t c;
                char q[32];
                button_chord(0, SCALE_MAJOR, pc, t, x, &c, q, sizeof q, NULL);
                int ok = c.n >= 3 && c.quality && c.iv[0] == 0;
                for (int i = 1; i < c.n; i++) ok &= c.iv[i] > c.iv[i - 1];
                CHECK(ok, "button %d/%d/%d is a chord", pc, t, x);
            }
}

/* ---- engine, through the capture sink ---- */
static int ev_n, ev[256][3];
static void sink(int ch, int note, int vel) { if (ev_n < 256) { ev[ev_n][0] = ch; ev[ev_n][1] = note; ev[ev_n][2] = vel; ev_n++; } }
static int16_t blk[256];
static void run(const mpc_engine_t *e, void *s, int blocks) { while (blocks--) e->render(s, blk, 128); }
static void send(const mpc_engine_t *e, void *s, int st, int n, int v) { uint8_t m[3] = {(uint8_t)st, (uint8_t)n, (uint8_t)v}; e->midi(s, m, 3); }
static int find_on(int note) { for (int i = 0; i < ev_n; i++) if (ev[i][1] == note && ev[i][2]) return i; return -1; }
static int ons(void) { int n = 0; for (int i = 0; i < ev_n; i++) n += ev[i][2] > 0; return n; }
static int offs(void) { int n = 0; for (int i = 0; i < ev_n; i++) n += ev[i][2] == 0; return n; }

static void test_engine(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    seq_out_set_sink(sink);
    void *s = e->create(NULL), *s2 = e->create(NULL);
    CHECK(s && s2, "create");
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strcmp(buf, "MIDI OUT: TEST"), "status %s", buf);
    e->get_param(s, "slot_1", buf, sizeof buf); CHECK(!strcmp(buf, "1  Cmaj7"), "slot_1 (pad number, name) %s", buf);
    e->get_param(s, "slot_8", buf, sizeof buf); CHECK(!strcmp(buf, "8  Cmaj7"), "slot_8 (tonic up) %s", buf);

    /* pad 1 (note 36): Cmaj7 on MIDI channel 2 (the default: off the keys' channel 1, so MPC never merges its echo with a held key), held until note off */
    e->set_param(s, "voice_lead", "0");
    send(e, s, 0x90, 36, 90); run(e, s, 1);
    CHECK(ons() == 4 && ev[0][1] == 48 && ev[0][2] == 90 && ev[0][0] == 1, "pad 1 -> Cmaj7 (%d on)", ons());
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Cmaj7  C2 E2 G2 B2", 18), "chord text (MPC octaves: 48 = C2) '%s'", buf);
    e->get_param(s, "slot_1_on", buf, sizeof buf); CHECK(!strcmp(buf, "1"), "slot_1_on while held");
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(offs() == 4, "note off releases all 4 (%d)", offs());
    e->get_param(s, "slot_1_on", buf, sizeof buf); CHECK(!strcmp(buf, "0"), "slot_1_on after release");

    /* pad 13 = slot 5 an octave up, on channel 3 at fixed velocity */
    ev_n = 0;
    e->set_param(s, "channel", "3"); e->set_param(s, "vel_mode", "1"); e->set_param(s, "velocity", "64");
    send(e, s, 0x90, 36 + 12, 127); run(e, s, 1);
    CHECK(ons() == 4 && ev[0][0] == 2 && ev[0][1] == 55 + 12 && ev[0][2] == 64, "pad 13 -> G7 +1 oct ch3 vel64 (%d %d %d)", ev[0][0], ev[0][1], ev[0][2]);
    send(e, s, 0x90, 36 + 12, 0); run(e, s, 1);   /* note on with velocity 0 = off */
    CHECK(offs() == 4, "vel-0 note on releases");

    /* strum: 10 ms between notes -> the 4th note lands ~30 ms (10+ blocks) later */
    ev_n = 0;
    e->set_param(s, "strum", "10"); e->set_param(s, "channel", "1");
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    CHECK(ons() == 1, "strum: first note only in block 1 (%d)", ons());
    run(e, s, 11);
    CHECK(ons() == 4, "strum: all notes after 30 ms (%d)", ons());
    send(e, s, 0x80, 37, 0); run(e, s, 1);
    CHECK(offs() == 4, "strum release");
    /* releasing mid-strum cancels the notes not yet sent */
    ev_n = 0;
    e->set_param(s, "strum", "50");
    send(e, s, 0x90, 37, 100); run(e, s, 1); send(e, s, 0x80, 37, 0); run(e, s, 40);
    CHECK(ons() == 1 && offs() == 1, "mid-strum release (%d on %d off)", ons(), offs());
    e->set_param(s, "strum", "0");

    /* two held chords sharing notes: C (C3 E3 G3) and Em at -1 oct... use triads C and Am, both at C3:
     * Am = A2 C3 E3 via the octave setting, so C3 and E3 are shared. Releasing C must not cut them. */
    ev_n = 0;
    e->set_param(s, "extension", "0"); e->set_param(s, "one_chord", "0");   /* both chords held at once */
    send(e, s, 0x90, 36, 100); run(e, s, 1);                 /* C: 48 52 55 */
    e->set_param(s, "octave", "1");
    send(e, s, 0x90, 41, 100); run(e, s, 1);                 /* Am one octave down: 45 48 52 */
    int before = ev_n;
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    int cut = 0, others = 0;
    for (int i = before; i < ev_n; i++) if (ev[i][2] == 0) { if (ev[i][1] == 48 || ev[i][1] == 52) cut++; else others++; }
    CHECK(cut == 0 && others == 1, "releasing C kept the shared notes (cut %d, released %d)", cut, others);
    send(e, s, 0x80, 41, 0); run(e, s, 1);
    e->set_param(s, "extension", "1"); e->set_param(s, "octave", "2"); e->set_param(s, "one_chord", "1");

    /* keys input, White Keys: D4 -> Dm7 at D3; the black key above it (D#4) -> Dm9, the same chord with more colour */
    ev_n = 0;
    e->set_param(s, "input", "1");
    send(e, s, 0x90, 62, 100); run(e, s, 1);
    CHECK(ons() == 4 && ev[0][1] == 50, "keys: D4 -> Dm7 at D3 (%d notes, first %d)", ons(), ev[0][1]);
    e->get_param(s, "slot_2_on", buf, sizeof buf); CHECK(!strcmp(buf, "1"), "keys: D lights slot 2");
    send(e, s, 0x80, 62, 0); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 63, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf);
    CHECK(ons() == 5 && !strncmp(buf, "Dm9 ", 4), "keys: D#4 -> Dm9 (%d notes, '%s')", ons(), buf);
    send(e, s, 0x80, 63, 0); run(e, s, 1);
    CHECK(offs() == 5, "keys: black key releases");

    /* Scale Notes: every key plays its own chord; Eb (off C major) -> borrowed Ebmaj7 */
    e->set_param(s, "key_map", "1");
    ev_n = 0;
    send(e, s, 0x90, 64, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf);
    CHECK(ons() == 4 && ev[0][1] == 52 && !strncmp(buf, "Em7 ", 4), "scale notes: E4 -> Em7 at E3 ('%s')", buf);
    e->get_param(s, "slot_3_on", buf, sizeof buf); CHECK(!strcmp(buf, "1"), "scale notes: E lights slot 3");
    send(e, s, 0x80, 64, 0);
    send(e, s, 0x90, 51, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Ebmaj7 ", 7), "scale notes: Eb3 -> Ebmaj7 ('%s')", buf);
    send(e, s, 0x80, 51, 0); run(e, s, 1);

    /* split at C4: below plays chords, from C4 up passes single notes through */
    e->set_param(s, "split", "1");
    e->get_param(s, "split_name", buf, sizeof buf); CHECK(!strcmp(buf, "C3"), "split_name 60 = C3 (MPC) %s", buf);
    ev_n = 0;
    send(e, s, 0x90, 72, 90); run(e, s, 1);
    CHECK(ons() == 1 && ev[0][1] == 72 && ev[0][2] == 64, "split: C5 passes through at the fixed velocity (%d on)", ons());
    send(e, s, 0x90, 55, 90); run(e, s, 1);
    CHECK(ons() == 5, "split: G3 plays a chord (%d on)", ons());
    send(e, s, 0x80, 72, 0); send(e, s, 0x80, 55, 0); run(e, s, 1);
    CHECK(offs() == 5, "split: both release (%d)", offs());
    e->set_param(s, "split", "0"); e->set_param(s, "key_map", "0");
    e->set_param(s, "input", "0");

    /* preview synth: SOUND on (default) makes audio while a chord is held, silence after release; off = silent */
    {
        int16_t out[256];
        long peak = 0;
        send(e, s, 0x90, 36, 100); run(e, s, 1);
        for (int b = 0; b < 20; b++) { e->render(s, out, 128); for (int i = 0; i < 256; i++) if (labs(out[i]) > peak) peak = labs(out[i]); }
        CHECK(peak > 1000 && peak < 32767, "synth: held chord is audible and unclipped (peak %ld)", peak);
        send(e, s, 0x80, 36, 0);
        for (int b = 0; b < 200; b++) e->render(s, out, 128);
        peak = 0;
        e->render(s, out, 128); for (int i = 0; i < 256; i++) if (labs(out[i]) > peak) peak = labs(out[i]);
        CHECK(peak == 0, "synth: silent after the release (peak %ld)", peak);
        e->set_param(s, "sound", "0");
        send(e, s, 0x90, 36, 100); run(e, s, 1);
        peak = 0;
        e->render(s, out, 128); for (int i = 0; i < 256; i++) if (labs(out[i]) > peak) peak = labs(out[i]);
        CHECK(peak == 0, "synth: SOUND off is silent (peak %ld)", peak);
        send(e, s, 0x80, 36, 0); run(e, s, 1);
        e->set_param(s, "sound", "1");
    }

    /* feedback: MPC routes our own port back into this track, so each chord note returns as a key. Echoes
     * are swallowed (no new chords), their note-offs too, and the real key still releases everything. */
    e->set_param(s, "input", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    int sent = ev_n, echoed[8], ne = 0;
    for (int i = 0; i < sent; i++) echoed[ne++] = ev[i][1];
    for (int i = 0; i < ne; i++) send(e, s, 0x90, echoed[i], 100);
    run(e, s, 1);
    CHECK(ev_n == sent, "feedback: echoed notes play nothing (%d events, want %d)", ev_n, sent);
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(offs() == sent, "feedback: the key releases the chord (%d off, want %d)", offs(), sent);
    for (int i = 0; i < ne; i++) send(e, s, 0x80, echoed[i], 0);
    run(e, s, 1);
    int before_key = ev_n;
    send(e, s, 0x90, echoed[0], 100); run(e, s, 1);   /* that note as a real key again: plays */
    CHECK(ev_n > before_key, "feedback: echo note-offs consumed, the note works as a key again");
    send(e, s, 0x80, echoed[0], 0); run(e, s, 1);
    e->set_param(s, "input", "0");

    /* screen tap: ignored while the host restores values, then plays and auto-releases */
    void *s3 = e->create(NULL);
    ev_n = 0;
    e->set_param(s3, "slot_5", "1"); run(e, s3, 2);
    CHECK(ev_n == 0, "tap during load ignored");
    run(e, s3, 200);
    e->set_param(s3, "slot_5", "1"); run(e, s3, 1);
    CHECK(ons() == 4, "tap plays G7");
    run(e, s3, 220);
    CHECK(offs() == 4, "tap auto-releases (%d)", offs());

    /* sets */
    e->set_param(s, "source", "1"); e->set_param(s, "set", "10"); e->set_param(s, "key", "9");
    e->get_param(s, "set_name", buf, sizeof buf); CHECK(!strcmp(buf, "Minor Pop"), "set_name %s", buf);
    e->get_param(s, "slot_2", buf, sizeof buf); CHECK(!strcmp(buf, "2  F"), "Minor Pop slot 2 %s", buf);
    e->set_param(s, "set", "99"); e->get_param(s, "set", buf, sizeof buf); CHECK(atoi(buf) == NUM_CHORD_SETS - 1, "set clamps");

    /* state round trip */
    e->set_param(s, "set", "3");
    char st[1024];
    e->set_param(s, "edit", "4"); e->set_param(s, "edit_root", "7"); e->set_param(s, "edit_qual", "12");   /* pad 5 = Gm7 */
    CHECK(e->get_param(s, "state", st, sizeof st) > 0 && strlen(st) < 900, "state (%zu chars)", strlen(st));
    e->set_param(s2, "state", st);
    e->get_param(s2, "set_name", buf, sizeof buf); CHECK(!strcmp(buf, "Canon"), "state restores set (%s)", buf);
    e->get_param(s2, "key", buf, sizeof buf); CHECK(!strcmp(buf, "9"), "state restores key");
    e->get_param(s2, "cust_root_5", buf, sizeof buf); CHECK(!strcmp(buf, "7"), "state restores a custom root (%s)", buf);
    e->get_param(s2, "cust_qual_5", buf, sizeof buf); CHECK(!strcmp(buf, "12"), "state restores a custom quality (%s)", buf);

    /* CUSTOM chords: a chord builder per pad. Fresh, they are the C major 7ths; a tile tap picks the pad to
     * edit; ROOT and CHORD step it; COPY takes the chords SCALE or SET last showed. */
    CHECK(quality_count() == 44, "44 chord qualities (params.json edit_qual max 43): %d", quality_count());
    void *s4 = e->create(NULL);
    e->set_param(s4, "source", "2");
    e->get_param(s4, "slot_1", buf, sizeof buf); CHECK(!strcmp(buf, "1  Cmaj7   < EDIT"), "custom starts as C major 7ths, pad 1 editing (%s)", buf);
    e->get_param(s4, "slot_7", buf, sizeof buf); CHECK(!strcmp(buf, "7  Bm7b5"), "custom slot 7 (%s)", buf);
    e->get_param(s4, "slot_8", buf, sizeof buf); CHECK(!strcmp(buf, "8  Cmaj7"), "custom slot 8 (the tonic up an octave matched) (%s)", buf);
    e->get_param(s4, "edit_name", buf, sizeof buf); CHECK(!strcmp(buf, "PAD 1"), "edit_name (%s)", buf);
    run(e, s4, 200);                                      /* past the quiet time after create */
    e->set_param(s4, "slot_3", "1"); run(e, s4, 1);       /* a tile tap plays it and picks it to edit */
    e->get_param(s4, "edit", buf, sizeof buf); CHECK(!strcmp(buf, "2"), "tile tap picks the edit slot (%s)", buf);
    e->get_param(s4, "edit_root_name", buf, sizeof buf); CHECK(!strcmp(buf, "E"), "edit root (%s)", buf);
    e->get_param(s4, "edit_qual_name", buf, sizeof buf); CHECK(!strcmp(buf, "m7"), "edit quality (%s)", buf);
    e->set_param(s4, "edit_root", "3"); e->set_param(s4, "edit_qual", "0");
    e->get_param(s4, "slot_3", buf, sizeof buf); CHECK(!strcmp(buf, "3  Eb   < EDIT"), "edited to Eb major, spelt as a bIII (%s)", buf);
    e->get_param(s4, "edit_root_name", buf, sizeof buf); CHECK(!strcmp(buf, "Eb"), "edit root Eb (%s)", buf);
    e->get_param(s4, "edit_qual_name", buf, sizeof buf); CHECK(!strcmp(buf, "maj"), "a major triad reads maj (%s)", buf);
    e->set_param(s4, "edit_qual", "99");
    e->get_param(s4, "edit_qual", buf, sizeof buf); CHECK(atoi(buf) == quality_count() - 1, "quality clamps (%s)", buf);
    e->set_param(s4, "edit_qual", "0");
    run(e, s4, 250);                                      /* the tap's chord has ended */
    ev_n = 0;
    send(e, s4, 0x90, 38, 100); run(e, s4, 1);            /* pad 3 */
    int pcs = 0;
    for (int i = 0; i < ev_n; i++) if (ev[i][2]) pcs |= 1 << (ev[i][1] % 12);
    CHECK(ons() == 3 && pcs == ((1 << 3) | (1 << 7) | (1 << 10)), "pad 3 plays the custom D# major (%d on, pcs %x)", ons(), pcs);
    send(e, s4, 0x80, 38, 0); run(e, s4, 1);
    e->set_param(s4, "input", "1");                       /* on the white keys: E plays pad 3's chord */
    e->get_param(s4, "slot_3", buf, sizeof buf); CHECK(!strncmp(buf, "E  ", 3), "keys: tiles show the key letter (%s)", buf);
    ev_n = 0;
    send(e, s4, 0x90, 64, 100); run(e, s4, 1);
    pcs = 0;
    for (int i = 0; i < ev_n; i++) if (ev[i][2]) pcs |= 1 << (ev[i][1] % 12);
    CHECK(ons() == 3 && pcs == ((1 << 3) | (1 << 7) | (1 << 10)) && ev[0][1] % 12 == 3, "white key E plays custom chord 3, D# in the bass (%d on)", ons());
    send(e, s4, 0x80, 64, 0); run(e, s4, 1);
    e->set_param(s4, "input", "0");
    /* COPY: from the set that showed last */
    e->set_param(s4, "source", "1"); e->set_param(s4, "set", "0");   /* Pop Axis: I V vi IV ... */
    e->set_param(s4, "source", "2"); e->set_param(s4, "copy", "1");
    e->get_param(s4, "slot_1", buf, sizeof buf); CHECK(!strcmp(buf, "1  C"), "copied Pop Axis pad 1 (%s)", buf);
    e->get_param(s4, "slot_3", buf, sizeof buf); CHECK(!strcmp(buf, "3  Am   < EDIT"), "copied Pop Axis pad 3 (%s)", buf);
    e->get_param(s4, "chord", buf, sizeof buf); CHECK(!strcmp(buf, "COPIED: Pop Axis"), "copy says what it took (%s)", buf);
    e->set_param(s4, "source", "0"); e->set_param(s4, "scale", "1"); e->set_param(s4, "key", "9");   /* A minor */
    e->set_param(s4, "source", "2"); e->set_param(s4, "copy", "1");
    e->get_param(s4, "slot_1", buf, sizeof buf); CHECK(!strcmp(buf, "1  Am7"), "copied A minor pad 1 (%s)", buf);
    e->get_param(s4, "chord", buf, sizeof buf); CHECK(!strcmp(buf, "COPIED: A Minor"), "copy names the scale (%s)", buf);
    /* the PLAYED trail: newest first, repeats folded, as many as fit in 47 characters */
    e->get_param(s4, "trail", buf, sizeof buf); CHECK(strstr(buf, "PLAYED: ") == buf, "trail starts with PLAYED: (%s)", buf);
    e->set_param(s4, "source", "0"); e->set_param(s4, "scale", "0"); e->set_param(s4, "key", "0");
    void *s5 = e->create(NULL);
    e->get_param(s5, "trail", buf, sizeof buf); CHECK(!strcmp(buf, "PLAYED: -"), "empty trail (%s)", buf);
    for (int i = 0; i < 3; i++) { send(e, s5, 0x90, 36 + i, 100); run(e, s5, 1); send(e, s5, 0x80, 36 + i, 0); run(e, s5, 1); }
    send(e, s5, 0x90, 38, 100); run(e, s5, 1); send(e, s5, 0x80, 38, 0); run(e, s5, 1);   /* Em7 again: folded */
    e->get_param(s5, "trail", buf, sizeof buf); CHECK(!strcmp(buf, "PLAYED: Em7 < Dm7 < Cmaj7"), "trail, newest first (%s)", buf);
    for (int k = 0; k < 4; k++)
        for (int i = 0; i < 8; i++) { send(e, s5, 0x90, 36 + i, 100); run(e, s5, 1); send(e, s5, 0x80, 36 + i, 0); run(e, s5, 1); }
    e->get_param(s5, "trail", buf, sizeof buf);
    CHECK(strlen(buf) <= 47 && !strncmp(buf, "PLAYED: Cmaj7 < Bm7b5 < ", 24) && buf[strlen(buf) - 1] == '7', "trail stays within the readout, newest first (%zu: %s)", strlen(buf), buf);
    e->destroy(s5);
    e->destroy(s4);

    /* panic */
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->set_param(s, "panic", "1"); run(e, s, 1);
    CHECK(offs() == ons(), "panic releases everything (%d/%d)", offs(), ons());


    e->destroy(s); e->destroy(s2); e->destroy(s3);
}


/* INPUT = BUTTONS, LATCH, the VOICING dial, perform modes against the host tempo, the bass channel, echo clash */
static void test_perform(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    void *s = e->create(NULL);
    e->set_param(s, "voice_lead", "0");
    e->get_param(s, "buttons_hint", buf, sizeof buf); CHECK(!strcmp(buf, "SET PLAY FROM TO BUTTONS TO USE THESE"), "hint off '%s'", buf);
    e->set_param(s, "input", "2"); e->set_param(s, "extension", "0");   /* AUTO plays the EXTENSION: triads here */
    e->get_param(s, "input", buf, sizeof buf); CHECK(!strcmp(buf, "2"), "input 2 = buttons (%s)", buf);
    e->get_param(s, "buttons_hint", buf, sizeof buf); CHECK(!strcmp(buf, "1-4 ADD 6 m7 M7 9, 5-8 DIM m MAJ SUS4, 9+ ROOTS") && strlen(buf) < 48, "hint on '%s'", buf);
    e->get_param(s, "output", buf, sizeof buf); CHECK(!strcmp(buf, "PREVIEW SYNTH + MIDI OUT CH 2"), "output '%s'", buf);
    e->set_param(s, "sound", "0");
    e->get_param(s, "output", buf, sizeof buf); CHECK(!strcmp(buf, "MIDI OUT CH 2 ONLY (PREVIEW SYNTH OFF)"), "output, synth off '%s'", buf);
    e->set_param(s, "sound", "1");
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strcmp(buf, "PLAY A PAD, OR TAP A CHORD"), "idle text '%s'", buf);

    /* pad 10 (note 45): root ii = Dm, out on channel 2 */
    ev_n = 0;
    send(e, s, 0x90, 45, 100); run(e, s, 1);
    CHECK(ons() == 3 && ev[0][0] == 1 && ev[0][1] == 50, "root pad ii -> Dm (%d on, %d)", ons(), ev[0][1]);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm  ", 4), "chord '%s'", buf);
    /* hold m7 (pad 2): re-chords the held root, sending only what changes: Dm -> Dm7 is one note-on (C) */
    ev_n = 0;
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    CHECK(offs() == 0 && ons() == 1 && ev[0][1] == 60, "m7 button adds C only (%d off, %d on)", offs(), ons());
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm7 ", 4), "chord '%s'", buf);
    /* and dim (pad 5) on top: Dm7b5; let go of dim and, RECHORD_MS (40 ms) later, it is back to the key's chord */
    send(e, s, 0x90, 40, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm7b5 ", 6), "dim + m7 '%s'", buf);
    send(e, s, 0x90, 42, 100); run(e, s, 1);   /* maj while dim held: the last type pressed wins */
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "D7 ", 3), "maj + m7 '%s'", buf);
    send(e, s, 0x80, 42, 0); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "D7 ", 3), "a release waits before re-chording '%s'", buf);
    run(e, s, 15);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm7b5 ", 6), "back to dim '%s'", buf);
    send(e, s, 0x80, 40, 0); send(e, s, 0x80, 37, 0); run(e, s, 15);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm  ", 4), "buttons up -> Dm '%s'", buf);
    ev_n = 0;
    send(e, s, 0x80, 45, 0); run(e, s, 1);
    CHECK(offs() == 3 && ons() == 0, "root up releases (%d)", offs());
    /* feedback during a re-chord: MPC echoes every note-on and note-off we send. The echoed re-chord must not
     * get through as keys (it did, and in BUTTONS mode every leaked note played another chord: a runaway
     * cascade on the device). The re-chord itself now sends only C on (D F A stay). */
    {
        int echo_ev[64][3], m = 0, from = 0;
        ev_n = 0;
        send(e, s, 0x90, 62, 100); run(e, s, 1);
        send(e, s, 0x90, 37, 100); run(e, s, 1);   /* m7 while D is held */
        for (int round = 0; round < 3; round++) {   /* echo back what came out, and any echo of that */
            int to = ev_n;
            for (int i = from; i < to && m < 64; i++, m++) {
                memcpy(echo_ev[m], ev[i], sizeof ev[i]);
                send(e, s, (ev[i][2] ? 0x90 : 0x80) | ev[i][0], ev[i][1], ev[i][2]);
            }
            run(e, s, 1);
            from = to;
        }
        CHECK(ev_n == 3 + 1, "re-chord echoes play nothing (%d events, want 4)", ev_n);
        e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dm7 ", 4), "still Dm7 after the echoes '%s'", buf);
        send(e, s, 0x80, 37, 0); run(e, s, 1);
        send(e, s, 0x80, 62, 0); run(e, s, 1);
        int bal[128] = {0}, bad = 0;
        for (int i = 0; i < ev_n; i++) bal[ev[i][1]] += ev[i][2] ? 1 : -1;
        for (int n = 0; n < 128; n++) bad += bal[n] != 0;
        CHECK(!bad, "every note released after the echoed re-chord (%d hanging)", bad);
        for (int i = from; i < ev_n; i++) send(e, s, (ev[i][2] ? 0x90 : 0x80) | ev[i][0], ev[i][1], ev[i][2]);
        run(e, s, 1);
        (void)echo_ev;
    }
    /* a fast arp: a note is off again before its echo is back; the late echoes still play nothing */
    e->set_param(s, "perform", "2"); e->set_param(s, "rate", "5");
    ev_n = 0;
    send(e, s, 0x90, 60, 100);
    for (int k = 0, from = 0; k < 120; k++) {   /* echo everything 4 blocks (12 ms) late */
        run(e, s, 1);
        int to = k >= 4 ? ev_n : 0;
        for (int i = from; i < to; i++) send(e, s, (ev[i][2] ? 0x90 : 0x80) | ev[i][0], ev[i][1], ev[i][2]);
        if (to) from = to;
    }
    {
        int distinct = 0, seen[128] = {0};
        for (int i = 0; i < ev_n; i++) if (ev[i][2] && !seen[ev[i][1]]++) distinct++;
        CHECK(distinct == 3, "arp echoes don't start chords (%d distinct notes)", distinct);
    }
    send(e, s, 0x80, 60, 0); run(e, s, 4);
    e->set_param(s, "perform", "0"); e->set_param(s, "rate", "3");
    /* a key outside the pads plays its own root; screen type + extension apply */
    e->set_param(s, "chord_type", "3"); e->set_param(s, "ext_9", "1");
    ev_n = 0;
    send(e, s, 0x90, 62, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Dmaj9 ", 6) && ons() == 5, "key D, MAJ + 9 '%s'", buf);
    send(e, s, 0x80, 62, 0); run(e, s, 1);
    e->set_param(s, "chord_type", "0"); e->set_param(s, "ext_9", "0");
    /* PAD BUTTONS off: pads are roots like keys */
    e->set_param(s, "pad_buttons", "0");
    ev_n = 0;
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    e->get_param(s, "chord", buf, sizeof buf); CHECK(!strncmp(buf, "Db ", 3) && ons() == 3, "pad 2 as a root '%s'", buf);
    send(e, s, 0x80, 37, 0); run(e, s, 1);
    e->set_param(s, "pad_buttons", "1");

    /* LATCH: a chord sounds after the key is let go, until the next chord or LATCH off */
    e->set_param(s, "latch", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1); send(e, s, 0x80, 60, 0); run(e, s, 10);
    CHECK(ons() == 3 && offs() == 0, "latched C holds (%d off)", offs());
    /* a latched chord is frozen: a button pressed (to set up the next chord) and let go leaves it alone */
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    CHECK(offs() == 0 && ons() == 3, "a button leaves the latched chord alone (%d off, %d on)", offs(), ons());
    send(e, s, 0x80, 37, 0); run(e, s, 20);
    CHECK(offs() == 0 && ons() == 3, "nor does its release (%d off, %d on)", offs(), ons());
    ev_n = 0;
    send(e, s, 0x90, 67, 100); run(e, s, 1);
    CHECK(offs() == 3 && ons() == 3 && ev[3][1] == 55, "the next chord ends it (%d off, %d on)", offs(), ons());
    send(e, s, 0x80, 67, 0); run(e, s, 1);
    ev_n = 0;
    e->set_param(s, "latch", "0"); run(e, s, 1);
    CHECK(offs() == 3, "LATCH off releases (%d)", offs());

    /* VOICING dial: +1 moves the bottom note up an octave (C E G -> E G C), -1 the top one down */
    e->set_param(s, "voice_dial", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(ons() == 3 && ev[0][1] == 52 && find_on(60) >= 0, "dial +1: E G C (%d)", ev[0][1]);
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "voice_dial", "-1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(ons() == 3 && ev[0][1] == 43 && find_on(55) < 0, "dial -1: G C E (%d)", ev[0][1]);
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "voice_dial", "0");

    /* BASS on its own channel */
    e->set_param(s, "bass", "1"); e->set_param(s, "bass_ch", "5");
    e->get_param(s, "bass_ch_name", buf, sizeof buf); CHECK(!strcmp(buf, "5"), "bass_ch_name '%s'", buf);
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(ons() == 4 && ev[0][0] == 4 && ev[0][1] == 36 && ev[1][0] == 1, "bass C2 on ch5, chord on ch2 (%d %d)", ev[0][0], ev[1][0]);
    ev_n = 0;
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(offs() == 4 && ev[0][0] == 4, "bass note off on ch5");
    e->set_param(s, "bass", "0"); e->set_param(s, "bass_ch", "0");
    e->get_param(s, "bass_ch_name", buf, sizeof buf); CHECK(!strcmp(buf, "SAME"), "bass_ch_name '%s'", buf);

    /* ARP UP at 1/16, 120 BPM: a note every 5512 frames, one at a time, round the chord */
    e->set_param(s, "perform", "2");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 200);   /* 25600 frames: steps at 0, 5512, ... 22050 */
    int seq[8], k = 0;
    for (int i = 0; i < ev_n && k < 8; i++) if (ev[i][2]) seq[k++] = ev[i][1];
    CHECK(k == 5 && seq[0] == 48 && seq[1] == 52 && seq[2] == 55 && seq[3] == 48, "arp up C E G C (%d notes)", k);
    CHECK(offs() == 4, "arp: one note at a time (%d off)", offs());
    ev_n = 0;
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(offs() == 1 && ons() == 0, "arp stops on release (%d off)", offs());
    /* the host tempo: 60 BPM doubles the step */
    e->set_param(s, "lfo_bpm", "60.00");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 200);
    CHECK(ons() == 3, "arp at 60 BPM: 3 steps in 25600 frames (%d)", ons());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "lfo_bpm", "120.00");
    /* ARP DOWN */
    e->set_param(s, "perform", "3");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 100);
    CHECK(ons() >= 2 && ev[0][1] == 55 && find_on(52) > 0, "arp down starts at G");
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    /* PATTERN 2 (every other 1/16): the whole chord on steps 0, 2, 4 */
    e->set_param(s, "perform", "7");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 200);
    CHECK(ons() == 9, "pattern 2: three hits of three notes (%d)", ons());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    int bal = 0;
    for (int i = 0; i < ev_n; i++) bal += ev[i][2] ? 1 : -1;
    CHECK(bal == 0, "pattern: every note-on has its note-off (%d)", bal);
    /* HARP: the chord over four octaves, a 1/64 apart */
    e->set_param(s, "perform", "5");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(ons() == 1, "harp starts with one note (%d)", ons());
    run(e, s, 130);
    CHECK(ons() == 12 && find_on(55 + 36) > 0, "harp: 12 notes up four octaves (%d)", ons());
    ev_n = 0;
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(offs() == 12, "harp releases all (%d)", offs());
    /* SLOP: all notes inside 40 ms */
    e->set_param(s, "perform", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 14);
    CHECK(ons() == 3, "slop: all three within 40 ms (%d)", ons());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "perform", "0");

    /* echo clash: output on the keys' channel and a chord holding the key's own note */
    e->set_param(s, "input", "1"); e->set_param(s, "channel", "1"); e->set_param(s, "octave", "3"); e->set_param(s, "extension", "1");
    send(e, s, 0x90, 60, 100); run(e, s, 1);   /* Cmaj7 C4 E4 G4 B4: C4 is the key */
    send(e, s, 0x90, 60, 100); run(e, s, 1);   /* MPC sends it straight back */
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strcmp(buf, "MIDI CH = KEYS: CHANGE"), "echo clash warned '%s'", buf);
    e->get_param(s, "output", buf, sizeof buf); CHECK(strstr(buf, "KEYS' CHANNEL") != NULL && strlen(buf) < 48, "output warns too '%s'", buf);
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "channel", "2");
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strcmp(buf, "MIDI OUT: PORT ON IN MPC"), "another channel clears it, and the echoes say the port is on '%s'", buf);
    /* what the device really does: the merged note's echo never comes back at all, only the other notes' do
     * (and the key's note-off is lost). The missing echo is the tell, once the others are in. */
    e->set_param(s, "channel", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(ons() == 4 && find_on(60) >= 0, "clash chord holds the key's note (%d on)", ons());
    for (int i = 0; i < ev_n; i++) if (ev[i][1] != 60) send(e, s, 0x90 | ev[i][0], ev[i][1], ev[i][2]);
    run(e, s, 2);
    e->get_param(s, "output", buf, sizeof buf); CHECK(strstr(buf, "KEYS' CHANNEL") == NULL, "no warning before the echo window is up '%s'", buf);
    run(e, s, 100);   /* 290 ms: past ECHO_MS */
    e->get_param(s, "output", buf, sizeof buf); CHECK(strstr(buf, "KEYS' CHANNEL") != NULL, "a missing echo warns '%s'", buf);
    e->set_param(s, "channel", "2"); e->set_param(s, "octave", "2"); e->set_param(s, "input", "0");
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    /* no echoes at all (port not enabled as an input): nothing to warn about */
    void *s2 = e->create(NULL);
    e->set_param(s2, "input", "1"); e->set_param(s2, "channel", "1"); e->set_param(s2, "octave", "3");
    send(e, s2, 0x90, 60, 100); run(e, s2, 120);
    e->get_param(s2, "output", buf, sizeof buf); CHECK(strstr(buf, "KEYS' CHANNEL") == NULL, "no echoes, no warning '%s'", buf);
    send(e, s2, 0x80, 60, 0); run(e, s2, 1);
    e->destroy(s2);
    e->destroy(s);
}

/* notes held now: note-ons minus note-offs per channel and note since ev_n was last cleared */
static int sounding(void) {
    int bal[16][128], n = 0;
    memset(bal, 0, sizeof bal);
    for (int i = 0; i < ev_n; i++) bal[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1;
    for (int c = 0; c < 16; c++) for (int k = 0; k < 128; k++) n += bal[c][k] > 0;
    return n;
}
static int sounding_pcs(void) {
    int bal[16][128], pcs = 0;
    memset(bal, 0, sizeof bal);
    for (int i = 0; i < ev_n; i++) bal[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1;
    for (int c = 0; c < 16; c++) for (int k = 0; k < 128; k++) if (bal[c][k] > 0) pcs |= 1 << (k % 12);
    return pcs;
}
#define PCS3(a, b, c) ((1 << (a)) | (1 << (b)) | (1 << (c)))

/* Each note-off goes the way its note-on went, whatever the settings are by then; a note that plays nothing
 * changes nothing; buttons and LATCH: a latched chord is frozen, a button let go re-chords only a root still
 * held, after RECHORD_MS; with LATCH a new chord ends the others; a change of input settings ends held notes. */
static void test_routing(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    void *s = e->create(NULL);
    e->set_param(s, "voice_lead", "0"); e->set_param(s, "extension", "0");   /* triads */
    e->set_param(s, "one_chord", "0");   /* several roots held at once */
    run(e, s, 200);

    /* BUTTONS + LATCH: MIN (pad 6) + root I (pad 9), let go of the root, then MIN: still Cm, nothing new sent */
    e->set_param(s, "input", "2"); e->set_param(s, "latch", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 41, 100); send(e, s, 0x90, 44, 100); run(e, s, 1);
    CHECK(ons() == 3 && sounding_pcs() == PCS3(0, 3, 7), "MIN + I = Cm (%d on, pcs %x)", ons(), sounding_pcs());
    send(e, s, 0x80, 44, 0); run(e, s, 1);
    send(e, s, 0x80, 41, 0); run(e, s, 30);
    CHECK(ons() == 3 && offs() == 0 && sounding_pcs() == PCS3(0, 3, 7), "latched Cm survives MIN's release (%d on, %d off)", ons(), offs());
    /* the type button pressed for the next chord leaves it alone too; the next root ends it */
    send(e, s, 0x90, 42, 100); run(e, s, 1);   /* MAJ */
    CHECK(ons() == 3 && offs() == 0, "MAJ pressed: latched Cm untouched (%d on, %d off)", ons(), offs());
    send(e, s, 0x90, 46, 100); run(e, s, 1);   /* root iii, MAJ held: E */
    CHECK(sounding() == 3 && sounding_pcs() == PCS3(4, 8, 11), "next chord E replaces Cm (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 42, 0); send(e, s, 0x80, 46, 0); run(e, s, 30);
    CHECK(sounding_pcs() == PCS3(4, 8, 11), "E stays latched (pcs %x)", sounding_pcs());
    e->set_param(s, "latch", "0"); run(e, s, 1);
    CHECK(sounding() == 0, "LATCH off ends it (%d)", sounding());

    /* no LATCH: MIN let go one block before the root: exactly the chord's 3 offs, no no-button chord in between */
    ev_n = 0;
    send(e, s, 0x90, 41, 100); send(e, s, 0x90, 44, 100); run(e, s, 1);
    send(e, s, 0x80, 41, 0); run(e, s, 1);
    send(e, s, 0x80, 44, 0); run(e, s, 30);
    CHECK(ons() == 3 && offs() == 3, "roll-off release: no extra chord (%d on, %d off)", ons(), offs());
    e->get_param(s, "trail", buf, sizeof buf); CHECK(!strcmp(buf, "PLAYED: Cm < E < Cm"), "no plain C in the trail (%s)", buf);
    /* but a button let go while the root stays down re-chords it after the wait */
    ev_n = 0;
    send(e, s, 0x90, 41, 100); send(e, s, 0x90, 44, 100); run(e, s, 1);
    send(e, s, 0x80, 41, 0); run(e, s, 1);
    CHECK(ons() == 3 && offs() == 0, "release re-chord waits (%d on)", ons());
    run(e, s, 15);
    CHECK(ons() == 4 && offs() == 1 && sounding_pcs() == PCS3(0, 4, 7), "then the held root goes back to C, Eb -> E only (%d on, %d off, pcs %x)", ons(), offs(), sounding_pcs());
    /* a root pressed inside the wait is already built with the buttons now held: not played twice */
    send(e, s, 0x90, 45, 100); run(e, s, 1);
    send(e, s, 0x90, 41, 100); run(e, s, 1); send(e, s, 0x80, 41, 0); run(e, s, 1);
    int before = ons();
    send(e, s, 0x90, 47, 100); run(e, s, 20);   /* root IV pressed 1 block after MIN let go */
    /* IV: 3; I: Cm -> C sends E; ii: Dm either way, nothing */
    CHECK(ons() == before + 3 + 1, "IV plays once, only the two older roots re-chord, by diff (%d new on, want 4)", ons() - before);
    send(e, s, 0x80, 44, 0); send(e, s, 0x80, 45, 0); send(e, s, 0x80, 47, 0); run(e, s, 1);
    CHECK(sounding() == 0, "all up (%d)", sounding());

    /* a button held across a change of PLAY FROM, then let go: it doesn't stick */
    ev_n = 0;
    send(e, s, 0x90, 41, 100); run(e, s, 1);   /* MIN held */
    e->set_param(s, "input", "0"); run(e, s, 1);
    send(e, s, 0x80, 41, 0); run(e, s, 1);
    e->set_param(s, "input", "2"); run(e, s, 1);
    send(e, s, 0x90, 44, 100); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "no stuck MIN: root I plays C (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 44, 0); run(e, s, 1);
    /* the reverse: a button held while PLAY FROM changes, its release in PADS mode plays and ends nothing */
    send(e, s, 0x90, 40, 100); run(e, s, 1);   /* DIM held */
    e->set_param(s, "input", "0");
    send(e, s, 0x80, 40, 0); run(e, s, 1);
    e->set_param(s, "input", "2");
    send(e, s, 0x90, 44, 100); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "no stuck DIM (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 44, 0); run(e, s, 1);
    CHECK(sounding() == 0, "buttons: all off (%d)", sounding());

    /* a pad chord held while PLAY FROM goes to BUTTONS: it ends (not a stuck chord, not a stuck button) */
    e->set_param(s, "input", "0"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(sounding() == 3, "pad 1 sounding (%d)", sounding());
    e->set_param(s, "input", "2");
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 0, "pad 1 held across the switch to BUTTONS: ended (%d)", sounding());
    send(e, s, 0x90, 44, 100); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "and pad 1's release pressed no button (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 44, 0); run(e, s, 1);
    /* routed by the note-on even without a reset in between: PAD 1 NOTE moved in the same block */
    e->set_param(s, "input", "0"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->set_param(s, "pad_base", "48");
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 0, "PAD 1 NOTE moved while held: released (%d)", sounding());
    e->set_param(s, "pad_base", "36"); run(e, s, 1);

    /* KEYS: a chord key held while SPLIT goes on with the key above the split point */
    e->set_param(s, "input", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    CHECK(sounding() == 3, "key C5 chord (%d)", sounding());
    e->set_param(s, "split", "1");
    send(e, s, 0x80, 72, 0); run(e, s, 1);
    CHECK(sounding() == 0, "split turned on while held: chord ended (%d)", sounding());
    /* a thru note held while SPLIT goes off */
    ev_n = 0;
    send(e, s, 0x90, 74, 100); run(e, s, 1);
    CHECK(ons() == 1, "thru note (%d)", ons());
    e->set_param(s, "split", "0"); run(e, s, 1);
    send(e, s, 0x80, 74, 0); run(e, s, 1);
    CHECK(sounding() == 0 && ons() == 1, "split off while a thru note is held: it ends, no chord (%d, %d on)", sounding(), ons());
    /* the same with no render between the change and the note-off */
    e->set_param(s, "split", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 74, 100);
    e->set_param(s, "split", "0");
    send(e, s, 0x80, 74, 0); run(e, s, 1);
    CHECK(sounding() == 0 && ons() == 1, "split off in the same block (%d, %d on)", sounding(), ons());
    /* an unchanged value (a host re-sending it) ends nothing */
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);
    e->set_param(s, "split", "0"); e->set_param(s, "input", "1"); run(e, s, 1);
    CHECK(sounding() == 3, "same values again: still held (%d)", sounding());
    send(e, s, 0x80, 60, 0); run(e, s, 1);

    /* PADS + LATCH: a key outside the pads changes nothing (the latched chord stays, the keys' channel too) */
    e->set_param(s, "input", "0"); e->set_param(s, "latch", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 1);
    send(e, s, 0x95, 72, 100); run(e, s, 1); send(e, s, 0x85, 72, 0); run(e, s, 1);
    CHECK(sounding() == 3 && ons() == 3 && offs() == 0, "not a pad: latched C still sounding (%d)", sounding());
    /* legato: pad 2 pressed before pad 1 is let go: only Dm left, then and after both are up */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    CHECK(sounding() == 3 && sounding_pcs() == PCS3(2, 5, 9), "legato: Dm replaces C (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    send(e, s, 0x80, 37, 0); run(e, s, 10);
    CHECK(sounding() == 3 && sounding_pcs() == PCS3(2, 5, 9), "legato: only Dm latched (pcs %x)", sounding_pcs());
    e->set_param(s, "latch", "0"); run(e, s, 1);
    CHECK(sounding() == 0, "LATCH off (%d)", sounding());
    e->destroy(s);
}

/* run blocks one at a time from block `from`, noting the block and note-on count of each block with note-ons
 * (sent in the block or by MIDI just before it). ev_n restarts after every block, so long runs fit; bal_run
 * keeps every note's on - off */
static int hit_blk[64], hit_ons[64], hit_n, bal_run[16][128];
static void run_hits(const mpc_engine_t *e, void *s, int from, int blocks) {
    for (int b = 0; b < blocks; b++) {
        run(e, s, 1);
        for (int i = 0; i < ev_n; i++) bal_run[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1;
        if (ons() && hit_n < 64) { hit_blk[hit_n] = from + b; hit_ons[hit_n++] = ons(); }
        ev_n = 0;
    }
}
static int bal_bad(void) {
    int bad = 0;
    for (int c = 0; c < 16; c++) for (int k = 0; k < 128; k++) bad += bal_run[c][k] != 0;
    return bad;
}

/* A re-chord (button, CHORD TYPE, ADD switch) sends only the notes that change, and an arp or pattern keeps
 * its step and timing through it */
static void test_rechord(void) {
    const mpc_engine_t *e = mpc_engine();
    void *s = e->create(NULL);
    e->set_param(s, "voice_lead", "0"); e->set_param(s, "input", "2"); e->set_param(s, "extension", "0");   /* AUTO: triads */
    run(e, s, 200);

    /* a button that changes nothing sends nothing: C held, MAJ pressed (C is major already), let go */
    ev_n = 0;
    send(e, s, 0x90, 44, 100); run(e, s, 1);
    CHECK(ons() == 3, "root I: C (%d)", ons());
    ev_n = 0;
    send(e, s, 0x90, 42, 100); run(e, s, 1); send(e, s, 0x80, 42, 0); run(e, s, 20);
    CHECK(ev_n == 0, "MAJ on C: nothing sent (%d events)", ev_n);
    /* MIN: Eb for E, nothing else */
    send(e, s, 0x90, 41, 100); run(e, s, 1);
    CHECK(ev_n == 2 && ev[0][2] == 0 && ev[0][1] % 12 == 4 && ev[1][2] && ev[1][1] % 12 == 3,
          "MIN on C: E off then Eb on (%d events)", ev_n);
    send(e, s, 0x80, 41, 0); send(e, s, 0x80, 44, 0); run(e, s, 20);
    CHECK(sounding() == 0, "all up (%d)", sounding());

    /* CHORD TYPE and the ADD switches on screen re-chord a root held now, by the same diff */
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);   /* key C: AUTO = C */
    e->set_param(s, "chord_type", "2"); run(e, s, 1);   /* MIN */
    CHECK(ons() == 4 && offs() == 1 && sounding_pcs() == PCS3(0, 3, 7), "CHORD TYPE MIN while held: Cm by diff (%d on, %d off, pcs %x)", ons(), offs(), sounding_pcs());
    e->set_param(s, "ext_m7", "1"); run(e, s, 1);
    CHECK(ons() == 5 && offs() == 1 && sounding() == 4 && (sounding_pcs() & (1 << 10)), "ADD m7 while held: Bb joins (%d on)", ons());
    int n0 = ev_n;
    e->set_param(s, "chord_type", "2"); e->set_param(s, "ext_m7", "1"); run(e, s, 2);   /* the same values again */
    CHECK(ev_n == n0, "unchanged CHORD TYPE / ADD: nothing (%d events)", ev_n - n0);
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(sounding() == 0, "Cm7 released (%d)", sounding());
    /* a CHORD TYPE change with no root held, and with a latched chord, sends nothing */
    e->set_param(s, "chord_type", "0"); e->set_param(s, "ext_m7", "0"); run(e, s, 1);
    e->set_param(s, "latch", "1");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1); send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "chord_type", "2"); e->set_param(s, "ext_9", "1"); run(e, s, 2);
    CHECK(ons() == 3 && offs() == 0, "latched C: CHORD TYPE leaves it alone (%d on, %d off)", ons(), offs());
    e->set_param(s, "latch", "0"); e->set_param(s, "chord_type", "0"); e->set_param(s, "ext_9", "0"); run(e, s, 1);
    CHECK(sounding() == 0, "LATCH off (%d)", sounding());

    /* PATTERN 1 (x..x..x...x.x...) at 1/16: an extension pressed mid-step 2 (frame ~13000, the chord off)
     * plays nothing then, and the hits land on the same blocks as with no press, Dm7 from then on */
    e->set_param(s, "perform", "6");
    int ref_blk[64], ref_n;
    memset(bal_run, 0, sizeof bal_run);
    hit_n = 0; ev_n = 0;
    send(e, s, 0x90, 45, 100); run_hits(e, s, 0, 500);
    send(e, s, 0x80, 45, 0); run_hits(e, s, 500, 2);
    ref_n = hit_n; memcpy(ref_blk, hit_blk, sizeof ref_blk);
    CHECK(ref_n == 4 && hit_ons[0] == 3, "pattern 1: 4 hits in 500 blocks (%d)", ref_n);
    hit_n = 0;
    send(e, s, 0x90, 45, 100); run_hits(e, s, 0, 101);
    send(e, s, 0x90, 37, 100); run_hits(e, s, 101, 399);   /* m7 */
    send(e, s, 0x80, 37, 0); send(e, s, 0x80, 45, 0); run_hits(e, s, 500, 20);
    int same = hit_n == ref_n;
    for (int i = 0; same && i < ref_n; i++) same = hit_blk[i] == ref_blk[i];
    CHECK(same, "pattern grid unchanged by a press mid-step (%d hits, want %d; 2nd at %d, want %d)", hit_n, ref_n, hit_blk[1], ref_blk[1]);
    CHECK(hit_n >= 2 && hit_ons[1] == 4, "the next hit is Dm7 (%d notes)", hit_n >= 2 ? hit_ons[1] : 0);
    CHECK(!bal_bad(), "pattern: every note-on has its off (%d hanging)", bal_bad());
    /* pressed while the hit sounds: only the new note joins it, at once; the grid stays */
    hit_n = 0;
    send(e, s, 0x90, 45, 100); run_hits(e, s, 0, 10);
    send(e, s, 0x90, 37, 100); run_hits(e, s, 10, 490);
    send(e, s, 0x80, 37, 0); send(e, s, 0x80, 45, 0); run_hits(e, s, 500, 20);
    same = hit_n == ref_n + 1 && hit_blk[1] == 10 && hit_ons[1] == 1;
    for (int i = 1; same && i < ref_n; i++) same = hit_blk[i + 1] == ref_blk[i];
    CHECK(same, "press on a hit: C joins at once, grid kept (%d hits, at %d, %d notes)", hit_n, hit_n > 1 ? hit_blk[1] : -1, hit_n > 1 ? hit_ons[1] : 0);
    CHECK(!bal_bad(), "pattern press on a hit: nothing hangs (%d)", bal_bad());

    /* ARP UP: the arp goes on in time through a re-chord. C E G, MIN pressed while E sounds: E off, Eb on at
     * once in its place, and the later steps on the same blocks */
    e->set_param(s, "perform", "2");
    hit_n = 0;
    send(e, s, 0x90, 44, 100); run_hits(e, s, 0, 300);
    send(e, s, 0x80, 44, 0); run_hits(e, s, 300, 2);
    ref_n = hit_n; memcpy(ref_blk, hit_blk, sizeof ref_blk);
    CHECK(ref_n >= 6, "arp reference (%d steps)", ref_n);
    hit_n = 0;
    send(e, s, 0x90, 44, 100); run_hits(e, s, 0, 60);   /* step 1 (E) sounds from block 43 */
    send(e, s, 0x90, 41, 100);
    {
        int seen_off = 0, seen_on = 0;
        run(e, s, 1);
        for (int i = 0; i < ev_n; i++) {
            bal_run[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1;
            if (ev[i][2]) seen_on = ev[i][1]; else seen_off = ev[i][1];
        }
        CHECK(ev_n == 2 && seen_off % 12 == 4 && seen_on % 12 == 3, "arp: E -> Eb in place (%d events, off %d, on %d)", ev_n, seen_off, seen_on);
    }
    ev_n = 0;
    run_hits(e, s, 61, 239);
    send(e, s, 0x80, 41, 0); send(e, s, 0x80, 44, 0); run_hits(e, s, 300, 2);
    same = hit_n == ref_n;
    for (int i = 0; same && i < ref_n; i++) same = hit_blk[i] == ref_blk[i];
    CHECK(same, "arp steps on the same blocks through a re-chord (%d steps, want %d)", hit_n, ref_n);
    CHECK(!bal_bad(), "arp re-chord: nothing hangs (%d)", bal_bad());
    e->set_param(s, "perform", "0");

    /* a chord's notes kept through a re-chord are not sent again: echoes of the diff play nothing */
    ev_n = 0;
    send(e, s, 0x90, 45, 100); run(e, s, 1);
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    for (int i = 0, to = ev_n; i < to; i++) send(e, s, (ev[i][2] ? 0x90 : 0x80) | ev[i][0], ev[i][1], ev[i][2]);
    run(e, s, 1);
    CHECK(ev_n == 4, "Dm, + m7, echoes: 4 events (%d)", ev_n);
    send(e, s, 0x80, 37, 0); send(e, s, 0x80, 45, 0); run(e, s, 20);
    CHECK(sounding() == 0, "all off at the end (%d)", sounding());
    e->destroy(s);
}

/* ---- the step clock (HAS_SONG_POS): ARP/HARP/PATTERN on the song position while MPC plays, free-running
 * otherwise; one stepped chord per instance; RATE and tempo read live; transport stop ends a latched one ---- */
#define FPB 22050.0   /* frames per beat at 120 BPM */
enum { CLK_MAX = 64 };
static int clk_on[CLK_MAX], clk_n, clk_total, clk_max_sounding, clk_bal[16][128];
static long clk_blk;   /* the host block about to run */
static double clk_loop = 4.0;
static long clk_jit = 7919;
static void clk_reset(void) { clk_n = clk_total = clk_max_sounding = 0; clk_blk = 0; memset(clk_bal, 0, sizeof clk_bal); ev_n = 0; }
/* run blocks; mode 0: no song_pos (free), 1: playing at 120 BPM from ppq 0 at block 0, 2: song_pos with no position,
 * 3: playing a 4-beat loop with MPC's ppq jitter, 4: stopped (ppq kept) */
static void clk_run(const mpc_engine_t *e, void *s, int blocks, int mode) {
    for (int b = 0; b < blocks; b++, clk_blk++) {
        double ppq = clk_blk * 128 / FPB;
        if (mode == 3) ppq = fmod(ppq, clk_loop) + ((clk_blk * clk_jit) % 12 - 9) * 0.0001;
        if (mode == 1 || mode == 3 || mode == 4) e->song_pos(s, ppq, 120.0, mode != 4, 128);
        if (mode == 2) e->song_pos(s, -1.0, 0.0, 1, 128);
        e->render(s, blk, 128);
        int on = 0, snd = 0;
        for (int i = 0; i < ev_n; i++) { clk_bal[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1; on += ev[i][2] > 0; }
        for (int c = 0; c < 16; c++) for (int k = 0; k < 128; k++) snd += clk_bal[c][k] > 0;
        if (snd > clk_max_sounding) clk_max_sounding = snd;
        if (on && clk_n < CLK_MAX) clk_on[clk_n++] = (int)clk_blk;
        clk_total += on;
        ev_n = 0;
    }
}
static int clk_sounding(void) { int n = 0; for (int c = 0; c < 16; c++) for (int k = 0; k < 128; k++) n += clk_bal[c][k] > 0; return n; }
static void *clk_new(const mpc_engine_t *e, const char *perform) {
    void *s = e->create(NULL);
    e->set_param(s, "sound", "0"); e->set_param(s, "voice_lead", "0");
    e->set_param(s, "perform", perform); e->set_param(s, "rate", "3");   /* 1/16 */
    return s;
}
static int grid_blk(double beat) { return (int)floor(beat * FPB / 128); }

static void test_clock(void) {
    const mpc_engine_t *e = mpc_engine();
    CHECK(e->song_pos != NULL, "song_pos provided");
    void *s;
    int ok;

    /* ARP 1/16 at 120 BPM, playing: a pad pressed 3000 frames after beat 2 (0.136 beat, the next 16th 0.114 away,
     * under 1/32): nothing at the press, then every step on the block holding 44100 + k * 5512.5 */
    s = clk_new(e, "2"); clk_reset();
    clk_run(e, s, 368, 1);   /* block 368 starts at frame 47104 */
    send(e, s, 0x90, 36, 100); clk_run(e, s, 500, 1);
    ok = clk_n >= 8;
    for (int k = 1; ok && k <= 8; k++) ok = clk_on[k - 1] == grid_blk(2.0 + k * 0.25);
    CHECK(ok, "arp on the grid after a late press (first at %d, want %d)", clk_n ? clk_on[0] : -1, grid_blk(2.25));
    CHECK(clk_max_sounding == 1, "arp: one note at a time (%d)", clk_max_sounding);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 2, 1);
    CHECK(clk_sounding() == 0, "arp released (%d)", clk_sounding());
    e->destroy(s);
    /* pressed 0.2 beat before the next 16th (more than 1/32): the first note at once, the rest on the grid */
    s = clk_new(e, "2"); clk_reset();
    clk_run(e, s, 352, 1);   /* frame 45056, beat 2.043 */
    send(e, s, 0x90, 36, 100); clk_run(e, s, 300, 1);
    ok = clk_n >= 5 && clk_on[0] == 352;
    for (int k = 1; ok && k < 5; k++) ok = clk_on[k] == grid_blk(2.0 + k * 0.25);
    CHECK(ok, "a press far off the grid plays at once, then the grid (%d, %d; want 352, %d)", clk_on[0], clk_on[1], grid_blk(2.25));
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 1);
    e->destroy(s);

    /* pressed on a grid line (beat 64, block 11025 starts on it): that step at once, the next a 16th later */
    s = clk_new(e, "2"); clk_reset();
    clk_run(e, s, 11025, 1);
    send(e, s, 0x90, 36, 100); clk_run(e, s, 100, 1);
    CHECK(clk_n >= 3 && clk_on[0] == 11025 && clk_on[1] == grid_blk(64.25) && clk_on[2] == grid_blk(64.5),
          "a press on the grid plays that step (%d, %d)", clk_n ? clk_on[0] : -1, clk_n > 1 ? clk_on[1] : -1);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 1);
    e->destroy(s);

    /* PATTERN 1 (x..x..x...x.x...) sits on the bar: pressed 0.3 beat into bar 2 (16th 17, not a hit), the
     * first hit is 16th 19, then 22, 26, 28, 32 */
    s = clk_new(e, "6"); clk_reset();
    clk_run(e, s, (int)(4.3 * FPB / 128), 1);
    send(e, s, 0x90, 36, 100); clk_run(e, s, 1200, 1);
    {
        static const int want[] = {19, 22, 26, 28, 32};
        ok = clk_n >= 5;
        for (int i = 0; ok && i < 5; i++) ok = clk_on[i] == grid_blk(want[i] * 0.25);
        CHECK(ok, "pattern on the bar (first hit at %d, want %d)", clk_n ? clk_on[0] : -1, grid_blk(19 * 0.25));
    }
    send(e, s, 0x80, 36, 0); clk_run(e, s, 2, 1);
    CHECK(clk_sounding() == 0, "pattern released (%d)", clk_sounding());
    e->destroy(s);

    /* 600 s of a latched arp at 120 BPM, 1/16: exactly 4800 steps, free-running and on the song position
     * (a whole-frame step drifted to 4801) */
    for (int mode = 0; mode <= 1; mode += 1) {
        s = clk_new(e, "2"); clk_reset();
        e->set_param(s, "latch", "1");
        send(e, s, 0x90, 36, 100); send(e, s, 0x80, 36, 0);
        clk_run(e, s, 206718, mode);   /* 26459904 frames: steps 0..4799 */
        CHECK(clk_total == 4800, "600 s latched arp, %s: %d steps (want 4800)", mode ? "song position" : "free", clk_total);
        e->destroy(s);
    }

    /* RATE and the tempo act on a held arp within a step */
    s = clk_new(e, "2"); clk_reset();
    send(e, s, 0x90, 36, 100); clk_run(e, s, 100, 0);
    clk_n = 0;
    e->set_param(s, "rate", "0"); clk_run(e, s, 800, 0);   /* 1/4: a step every 172.3 blocks */
    ok = clk_n >= 4 && clk_on[0] - 100 <= 173;
    for (int i = 1; ok && i < 4; i++) ok = clk_on[i] - clk_on[i - 1] >= 172 && clk_on[i] - clk_on[i - 1] <= 173;
    CHECK(ok, "RATE 1/4 on a held arp: steps 172 blocks apart (%d, %d)", clk_n > 1 ? clk_on[0] : -1, clk_n > 1 ? clk_on[1] - clk_on[0] : -1);
    clk_n = 0;
    e->set_param(s, "lfo_bpm", "60.00"); clk_run(e, s, 1500, 0);   /* 60 BPM: 344.5 blocks */
    ok = clk_n >= 3 && clk_on[0] - 900 <= 345;
    for (int i = 1; ok && i < 3; i++) ok = clk_on[i] - clk_on[i - 1] >= 344 && clk_on[i] - clk_on[i - 1] <= 345;
    CHECK(ok, "60 BPM on a held arp: steps 344 blocks apart (%d)", clk_n > 1 ? clk_on[1] - clk_on[0] : -1);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 0);
    e->destroy(s);

    /* overlapping pads 36 -> 37 (C -> Dm, ARP): one arp, the new chord's, in the old one's phase; letting go of
     * 36 later does not stop it */
    s = clk_new(e, "2"); clk_reset();
    send(e, s, 0x90, 36, 100); clk_run(e, s, 50, 0);   /* steps at blocks 0, 43 */
    clk_n = 0;
    send(e, s, 0x90, 37, 100);
    {
        int c_after = 0;
        for (int b = 0; b < 200; b++) {
            e->render(s, blk, 128);
            for (int i = 0; i < ev_n; i++) {
                clk_bal[ev[i][0]][ev[i][1]] += ev[i][2] ? 1 : -1;
                if (ev[i][2] && (ev[i][1] % 12 == 4 || ev[i][1] % 12 == 7 || ev[i][1] % 12 == 11)) c_after++;   /* E G B: C's */
                if (ev[i][2] && clk_n < CLK_MAX) clk_on[clk_n++] = 50 + b;
            }
            if (clk_sounding() > clk_max_sounding) clk_max_sounding = clk_sounding();
            ev_n = 0;
        }
        CHECK(c_after == 0 && clk_max_sounding == 1, "overlap: one arp stream (%d of C's notes after, %d at once)", c_after, clk_max_sounding);
        CHECK(clk_n >= 2 && clk_on[0] == 50 && clk_on[1] == grid_blk(0.5), "overlap: the new chord keeps the phase (%d, %d)", clk_on[0], clk_n > 1 ? clk_on[1] : -1);
    }
    send(e, s, 0x80, 36, 0); clk_n = 0; clk_run(e, s, 200, 0);
    CHECK(clk_n >= 3, "letting go of the old pad leaves the new arp running (%d steps)", clk_n);
    send(e, s, 0x80, 37, 0); clk_run(e, s, 1, 0);
    CHECK(clk_sounding() == 0, "overlap: all off (%d)", clk_sounding());
    e->destroy(s);

    /* transport stop ends a latched arp; a latched CHORD stays */
    s = clk_new(e, "2"); clk_reset();
    e->set_param(s, "latch", "1"); e->set_param(s, "transport", "1");
    send(e, s, 0x90, 36, 100); send(e, s, 0x80, 36, 0); clk_run(e, s, 100, 1);
    CHECK(clk_total >= 2 && clk_sounding() == 1, "latched arp runs (%d steps)", clk_total);
    e->set_param(s, "transport", "0");
    clk_total = 0; clk_run(e, s, 200, 4);
    CHECK(clk_sounding() == 0 && clk_total == 0, "transport stop ends the latched arp (%d sounding, %d on)", clk_sounding(), clk_total);
    e->set_param(s, "perform", "0");
    send(e, s, 0x90, 36, 100); send(e, s, 0x80, 36, 0); clk_run(e, s, 2, 4);
    e->set_param(s, "transport", "1"); clk_run(e, s, 2, 1);
    e->set_param(s, "transport", "0"); clk_run(e, s, 2, 4);
    CHECK(clk_sounding() == 4, "transport stop leaves a latched chord (%d)", clk_sounding());
    e->set_param(s, "latch", "0"); clk_run(e, s, 1, 4);
    CHECK(clk_sounding() == 0, "latch off ends it (%d)", clk_sounding());
    e->destroy(s);

    /* no song position (ppq -1): free-running from the press */
    s = clk_new(e, "2"); clk_reset();
    clk_run(e, s, 37, 2);
    clk_blk = 0;
    send(e, s, 0x90, 36, 100); clk_run(e, s, 200, 2);
    ok = clk_n >= 5;
    for (int k = 0; ok && k < 5; k++) ok = clk_on[k] == grid_blk(k * 0.25);
    CHECK(ok, "ppq -1: free-running arp from the press (%d, %d)", clk_n ? clk_on[0] : -1, clk_n > 1 ? clk_on[1] : -1);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 2);
    e->destroy(s);

    /* a loop with MPC's ppq jitter (-0.0009..+0.0002 beat), 20 times round: 4 steps a beat, none doubled or lost
     * at the wrap (the wrap block's look-ahead may or may not have reached the loop start) */
    for (int v = 0; v < 6; v++) {
        static const double loops[3] = {4.0, 3.0, 8.0};
        static const long jit[2] = {7919, 104729};
        clk_loop = loops[v % 3]; clk_jit = jit[v / 3];
        s = clk_new(e, "2"); clk_reset();
        send(e, s, 0x90, 36, 100); clk_run(e, s, (int)(20 * clk_loop * FPB / 128), 3);
        CHECK(clk_total == (int)(20 * 4 * clk_loop), "20 loops of %.0f beats: %d steps (want %d)", clk_loop, clk_total, (int)(20 * 4 * clk_loop));
        send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 3);
        CHECK(clk_sounding() == 0, "loop: all off (%d)", clk_sounding());
        e->destroy(s);
    }

    /* loops of a beat or less (a 1/4 or 3/16 bar loop) wrap back by less than a beat: still a wrap when the tempo
     * has not changed, so the clock never stalls at the loop end: 4 steps a beat, every pass */
    for (int v = 0; v < 2; v++) {
        clk_loop = v ? 0.75 : 1.0; clk_jit = 7919;
        s = clk_new(e, "2"); clk_reset();
        send(e, s, 0x90, 36, 100); clk_run(e, s, (int)(20 * clk_loop * FPB / 128), 3);
        CHECK(abs(clk_total - (int)(20 * 4 * clk_loop)) <= 1, "20 loops of %.2f beats: %d steps (want %d)", clk_loop, clk_total, (int)(20 * 4 * clk_loop));
        send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 3);
        e->destroy(s);
    }
    clk_loop = 4.0;

    /* a latched arp pressed at beat 2.1 of a 4-beat loop: from the second pass on it plays the whole loop, not only
     * from beat 2.1 on (the press's first-step rule is placed on the song position the press was read from) */
    s = clk_new(e, "2"); clk_reset();
    e->set_param(s, "latch", "1");
    clk_run(e, s, grid_blk(2.1), 3);
    send(e, s, 0x90, 36, 100); send(e, s, 0x80, 36, 0);
    clk_run(e, s, (int)(4 * FPB / 128) - grid_blk(2.1), 3);
    clk_total = 0;
    clk_run(e, s, (int)(3 * 4 * FPB / 128), 3);
    CHECK(abs(clk_total - 48) <= 1, "latched arp on a loop: 16 steps a pass after the first (%d in 3 passes)", clk_total);
    e->destroy(s);

    /* an arp held from beat 10.1, the transport stopped, then played again from beat 0 with the key still down:
     * every step from 0 */
    s = clk_new(e, "2"); clk_reset();
    clk_blk = grid_blk(10.1); clk_run(e, s, 1, 1);
    send(e, s, 0x90, 36, 100); clk_run(e, s, 300, 1);
    clk_run(e, s, 200, 4);
    clk_blk = 0; clk_total = 0;
    clk_run(e, s, (int)(8 * FPB / 128), 1);
    CHECK(clk_total == 32, "arp held over a stop, played from 0: %d steps in 8 beats (want 32)", clk_total);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 1);
    e->destroy(s);

    /* PATTERN 1 (x..x..x...x.x...) on a 4-beat loop: every pass starts on the pattern's first place. At 1/4 the step
     * the wrap block's look-ahead plays is place 4 (no hit); the loop start's hit then plays a block later */
    for (int v = 0; v < 2; v++) {
        static const char *rates[2] = {"0", "1"};
        static const int want[2] = {2, 3};   /* hits a pass: 1/4 places 0 3; 1/8 places 0 3 6 */
        s = clk_new(e, "6"); clk_reset();
        e->set_param(s, "rate", rates[v]); e->set_param(s, "latch", "1");
        send(e, s, 0x90, 36, 100); send(e, s, 0x80, 36, 0);
        int ok2 = 1, hits[4] = {0}, first[4] = {0};
        for (int b = 0; b < (int)(4 * 4 * FPB / 128); b++) {
            int was = clk_n, pass = (int)(clk_blk * 128 / FPB / 4.0);
            clk_run(e, s, 1, 3);
            if (clk_n > was && pass < 4) {
                hits[pass]++;
                if (clk_blk - 1 - (long)(pass * 4 * FPB / 128) <= 2) first[pass] = 1;
            }
            if (clk_n >= CLK_MAX) clk_n = 0;
        }
        for (int p = 1; p < 4; p++) ok2 &= hits[p] == want[v] && first[p];
        CHECK(ok2, "pattern on a loop at rate %s: a hit at every pass's start (%d %d %d hits, start %d %d %d)", rates[v],
              hits[1], hits[2], hits[3], first[1], first[2], first[3]);
        e->destroy(s);
    }

    /* a tempo change steps ppq back a little (0.12 beat here, every 50 blocks, with the tempo moving): no step plays
     * twice, none is lost past the furthest position reached */
    s = clk_new(e, "2"); clk_reset();
    send(e, s, 0x90, 36, 100);
    {
        double back = 0, reach = 0;
        for (int b = 0; b < 4000; b++) {
            if (b && b % 50 == 0) back += 0.12;
            double ppq = b * 128 / FPB - back;
            e->song_pos(s, ppq, (b / 50) % 2 ? 120.02 : 120.0, 1, 128);
            e->render(s, blk, 128);
            clk_total += ons();
            ev_n = 0;
            if (ppq + 128 / FPB > reach) reach = ppq + 128 / FPB;
        }
        int want = (int)ceil(reach / 0.25);
        CHECK(clk_total == want, "ppq stepping back: %d steps (want %d)", clk_total, want);
    }
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->destroy(s);

    /* HARP on the song position: one note per 1/64 from the grid, all sounding until let go */
    s = clk_new(e, "5"); clk_reset();
    send(e, s, 0x90, 36, 100); clk_run(e, s, 200, 1);
    CHECK(clk_total == 16 && clk_sounding() == 16 && clk_on[1] == grid_blk(0.0625), "harp: 16 notes a 1/64 apart (%d, 2nd at %d)", clk_total, clk_n > 1 ? clk_on[1] : -1);
    send(e, s, 0x80, 36, 0); clk_run(e, s, 1, 1);
    CHECK(clk_sounding() == 0, "harp released (%d)", clk_sounding());
    e->destroy(s);
}

/* A refused note-on may have reached a reader all the same (the port refuses if any one subscriber's queue is full,
 * and still delivers to the others): its echo is still ours, not a key, and plays nothing */
static void test_refused_echo(void) {
    const mpc_engine_t *e = mpc_engine();
    void *s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "sound", "0"); run(e, s, 1);
    ev_n = 0;
    seq_out_test_fail(1, -EAGAIN);   /* the chord's first note: C3 (48) on ch 2 */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(find_on(48) < 0 && ons() >= 3, "C3's note-on refused, the rest sent (%d on)", ons());
    ev_n = 0;
    send(e, s, 0x91, 48, 100); run(e, s, 2);
    CHECK(ons() == 0, "the echo of the refused note-on plays nothing (%d on)", ons());
    send(e, s, 0x81, 48, 0); send(e, s, 0x80, 36, 0); run(e, s, 2);
    e->destroy(s);
}

/* BUTTONS + LATCH: re-pressing the latched chord's root stops it only if it would play the same chord; with other
 * type buttons held it plays the new chord (C latched, then MIN + root I latches Cm) */
static void test_buttons_latch(void) {
    const mpc_engine_t *e = mpc_engine();
    char b2[128];
    void *s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "sound", "0"); e->set_param(s, "extension", "0");
    e->set_param(s, "input", "2"); e->set_param(s, "latch", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 44, 100); run(e, s, 2); send(e, s, 0x80, 44, 0); run(e, s, 20);   /* root pad I */
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "BUTTONS latch: root I latches C (pcs %x)", sounding_pcs());
    send(e, s, 0x90, 41, 100); run(e, s, 2);                                               /* MIN held */
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "a type button leaves the latched C (pcs %x)", sounding_pcs());
    send(e, s, 0x90, 44, 100); run(e, s, 2); send(e, s, 0x80, 44, 0); run(e, s, 2); send(e, s, 0x80, 41, 0); run(e, s, 20);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(sounding_pcs() == PCS3(0, 3, 7) && sounding() == 3, "MIN + root I again: Cm latched, not stopped (pcs %x, '%s')", sounding_pcs(), b2);
    send(e, s, 0x90, 41, 100); run(e, s, 2);
    send(e, s, 0x90, 44, 100); run(e, s, 2);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(sounding() == 0 && !strcmp(b2, "STOPPED"), "MIN + root I once more: the same Cm, so it stops (%d, '%s')", sounding(), b2);
    send(e, s, 0x80, 44, 0); run(e, s, 2); send(e, s, 0x80, 41, 0); run(e, s, 20);
    CHECK(sounding() == 0, "and stays stopped (%d)", sounding());
    e->destroy(s);
}

/* What the device did (2026-10-06, Key 37): with MPC busy, our port's echoes came back later than the echo
 * window. A late echo of a quick key tap then played as a key: more chords, more echoes, and the keys' channel
 * taken for the echoes' own (status "MIDI CH = KEYS: CHANGE"). Late echoes must play nothing, however late. */
static void test_late_echo(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    void *s = e->create(NULL);
    run(e, s, 200);                                  /* past the quiet time */
    e->set_param(s, "input", "1");                   /* KEYS, white keys; out on ch 2, keys on ch 1 */
    int sent_on = 0;
    for (int round = 0; round < 4; round++) {
        ev_n = 0;
        send(e, s, 0x90, 60 + 2 * round, 100); run(e, s, 1);   /* a quick tap: on, off a block later */
        send(e, s, 0x80, 60 + 2 * round, 0); run(e, s, 1);
        int n = ev_n, echo[64][3];
        memcpy(echo, ev, sizeof echo[0] * (n < 64 ? n : 64));
        sent_on = ons();
        run(e, s, 140);                              /* 400 ms later, the echoes */
        for (int i = 0; i < n && i < 64; i++) {   /* spread out, as they arrive on the device */
            send(e, s, (echo[i][2] ? 0x90 : 0x80) | echo[i][0], echo[i][1], echo[i][2]);
            run(e, s, 1);
        }
        CHECK(ev_n == n, "late echo round %d plays nothing (%d events, want %d)", round, ev_n, n);
    }
    CHECK(sent_on >= 3, "a tap plays a chord (%d)", sent_on);
    e->get_param(s, "status", buf, sizeof buf); CHECK(strstr(buf, "KEYS: CHANGE") == NULL, "no clash from late echoes '%s'", buf);
    /* the keys still work afterwards, on their own channel */
    ev_n = 0;
    send(e, s, 0x90, 65, 100); run(e, s, 1);
    CHECK(ons() >= 3, "a key after the late echoes plays its chord (%d on)", ons());
    send(e, s, 0x80, 65, 0); run(e, s, 1);
    CHECK(offs() == ons(), "and releases it (%d off, %d on)", offs(), ons());
    e->destroy(s);
}

/* The preview synth with a lot going on (four 9th chords held at full velocity, then a fast run of more):
 * loud, but never clipped and never wrapped; and no click when a voice is stolen. */
static void test_synth_load(void) {
    const mpc_engine_t *e = mpc_engine();
    void *s = e->create(NULL);
    int16_t out[256];
    run(e, s, 200);
    e->set_param(s, "input", "1"); e->set_param(s, "extension", "2"); e->set_param(s, "synth_level", "100");
    long peak = 0, jump = 0;
    int prev = 0;
    for (int k = 0; k < 4; k++) send(e, s, 0x90, 60 + 2 * k, 127);
    for (int b = 0; b < 400; b++) {
        if (b % 8 == 0 && b < 200) send(e, s, 0x90, 48 + b / 8 % 24, 127);   /* a run of chords on top, never released */
        e->render(s, out, 128);
        for (int i = 0; i < 256; i += 2) {
            if (labs(out[i]) > peak) peak = labs(out[i]);
            if (labs(out[i] - prev) > jump) jump = labs(out[i] - prev);
            prev = out[i];
        }
    }
    CHECK(peak > 8000, "synth under load is still loud (peak %ld)", peak);
    CHECK(peak <= 29200, "synth under load is held at -1 dBFS by the limiter (peak %ld)", peak);
    CHECK(jump < 12000, "no clicks: largest step between samples %ld", jump);
    send(e, s, 0xb0, 123, 0); run(e, s, 300);
    e->render(s, out, 128); peak = 0; for (int i = 0; i < 256; i++) if (labs(out[i]) > peak) peak = labs(out[i]);
    CHECK(peak == 0, "silent after all notes off (peak %ld)", peak);
    e->destroy(s);
}

/* every readout the skin shows fits the wrapper's PARAM_TEXT_MAX 48 (47 characters and the NUL) */
static void check_readouts(const mpc_engine_t *e, void *s, const char *when) {
    static const char *const KEYS[] = {"chord", "output", "status", "trail", "buttons_hint", "set_name", "split_name",
                                       "bass_ch_name", "edit_name", "edit_root_name", "edit_qual_name", "slot_1", "slot_2",
                                       "slot_3", "slot_4", "slot_5", "slot_6", "slot_7", "slot_8"};
    char buf[256];
    for (unsigned k = 0; k < sizeof KEYS / sizeof KEYS[0]; k++) {
        int n = e->get_param(s, KEYS[k], buf, sizeof buf);
        CHECK(n > 0 && strlen(buf) <= 47, "%s: %s is %zu characters '%s'", when, KEYS[k], strlen(buf), buf);
    }
}

static int slots_lit(const mpc_engine_t *e, void *s) {
    char key[32], buf[16];
    int lit = 0;
    for (int i = 1; i <= 8; i++) { snprintf(key, sizeof key, "slot_%d_on", i); e->get_param(s, key, buf, sizeof buf); lit += atoi(buf); }
    return lit;
}

/* the screen: readout lengths, the PLAYED trail, tile taps, BUTTONS tiles and AUTO, clash and port lines, ignored
 * notes, last_src in the state */
static void test_screen(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[2048], b2[256];
    void *s = e->create(NULL);
    run(e, s, 200);   /* past the quiet time */
    check_readouts(e, s, "idle");
    /* every chord of every scale and extension, every set, with the bass note: the chord line fits */
    e->set_param(s, "bass", "1");
    for (int sc = 0; sc < NUM_SCALES; sc++)
        for (int x = 0; x < NUM_EXTS; x++) {
            snprintf(b2, sizeof b2, "%d", sc); e->set_param(s, "scale", b2);
            snprintf(b2, sizeof b2, "%d", x); e->set_param(s, "extension", b2);
            e->set_param(s, "key", sc % 2 ? "6" : "8");
            for (int p = 0; p < 16; p++) {
                send(e, s, 0x90, 36 + p, 100); run(e, s, 1); send(e, s, 0x80, 36 + p, 0); run(e, s, 1);
                check_readouts(e, s, "scales");
            }
        }
    e->set_param(s, "source", "1");
    for (int set = 0; set < NUM_CHORD_SETS; set++) {
        snprintf(b2, sizeof b2, "%d", set); e->set_param(s, "set", b2);
        for (int p = 0; p < 8; p++) { send(e, s, 0x90, 36 + p, 100); run(e, s, 1); send(e, s, 0x80, 36 + p, 0); run(e, s, 1); }
        check_readouts(e, s, "sets");
        e->set_param(s, "source", "2"); e->set_param(s, "copy", "1");
        check_readouts(e, s, "copied");
        e->set_param(s, "source", "1");
    }
    e->set_param(s, "input", "2"); check_readouts(e, s, "buttons");
    e->set_param(s, "pad_buttons", "0"); check_readouts(e, s, "buttons, no pad buttons");
    e->set_param(s, "sound", "0"); check_readouts(e, s, "synth off");
    e->set_param(s, "channel", "16"); e->set_param(s, "bass_ch", "16"); check_readouts(e, s, "ch 16");
    e->destroy(s);

    /* a tile tap plays whatever value the toggle sends: a lit tile's toggle is at 1 and a tap sends 0 */
    s = e->create(NULL);
    run(e, s, 200);
    ev_n = 0;
    e->set_param(s, "slot_1", "1"); run(e, s, 1);
    CHECK(ons() == 4 && slots_lit(e, s) == 1, "tile tap (1) plays (%d on)", ons());
    run(e, s, 50);   /* 150 ms: still lit */
    e->set_param(s, "slot_1", "0"); run(e, s, 1);
    CHECK(ons() == 8, "a tap on the lit tile (0) plays again (%d on)", ons());
    run(e, s, 300);
    CHECK(offs() == ons(), "tile taps end (%d off, %d on)", offs(), ons());
    /* a host writing tile values right after a state load (quiet time) plays nothing */
    e->get_param(s, "state", buf, sizeof buf);
    ev_n = 0;
    e->set_param(s, "state", buf);
    e->set_param(s, "slot_2", "0"); e->set_param(s, "slot_3", "1"); run(e, s, 1);
    CHECK(ons() == 0, "tile values during the quiet time play nothing (%d)", ons());

    /* an ignored note says why (PLAY FROM = PADS); a pad note plays and the line goes back to the chord */
    e->set_param(s, "input", "0");
    run(e, s, 200);
    ev_n = 0;
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(ev_n == 0 && !strcmp(b2, "NOTE 72 IS NOT A PAD 36-51: SET PAD 1 NOTE"), "ignored note said (%d events) '%s'", ev_n, b2);
    send(e, s, 0x80, 72, 0); run(e, s, 1);
    CHECK(ev_n == 0, "its note-off sends nothing (%d)", ev_n);
    e->set_param(s, "pad_base", "120");
    send(e, s, 0x90, 127 - 7, 100); send(e, s, 0x90, 20, 100); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(!strcmp(b2, "NOTE 20 IS NOT A PAD 120-135: SET PAD 1 NOTE"), "ignored note, high base '%s'", b2);
    send(e, s, 0x80, 120, 0); send(e, s, 0x80, 20, 0); run(e, s, 1);
    e->set_param(s, "pad_base", "36"); run(e, s, 1);
    /* SPLIT POINT (a SETUP Q-Link) ends nothing unless the split is in use */
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->set_param(s, "split_note", "61"); run(e, s, 1);
    CHECK(offs() == 0 && sounding() == 4, "split point turned with no split: the pad still sounds (%d off)", offs());
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 0, "and its release ends it (%d)", sounding());
    e->destroy(s);

    /* BUTTONS: no tile lights (the tiles show CHORDS FROM); AUTO plays the EXTENSION unless an extension is added */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "voice_lead", "0"); e->set_param(s, "input", "2"); e->set_param(s, "source", "1"); e->set_param(s, "set", "3");
    run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 45, 100); run(e, s, 1);   /* root pad ii */
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(!strncmp(b2, "Dm7  ", 5) && ons() == 4, "AUTO at EXTENSION 7TH: Dm7 '%s' (%d on)", b2, ons());
    CHECK(slots_lit(e, s) == 0, "a root pad lights no tile (%d)", slots_lit(e, s));
    send(e, s, 0x80, 45, 0); run(e, s, 1);
    e->set_param(s, "extension", "0"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);   /* a key: its own root */
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(!strncmp(b2, "C  ", 3) && ons() == 3 && slots_lit(e, s) == 0, "AUTO at TRIAD: C '%s' (%d on)", b2, ons());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->set_param(s, "extension", "2"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 37, 100); send(e, s, 0x90, 44, 100); run(e, s, 1);   /* ADD m7 held, root pad I */
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(!strncmp(b2, "C7  ", 4), "an added extension wins over EXTENSION: C7 '%s'", b2);
    send(e, s, 0x80, 44, 0); send(e, s, 0x80, 37, 0); run(e, s, 20);
    /* EXTENSION turned while a root is held re-chords it */
    e->set_param(s, "extension", "0"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 44, 100); run(e, s, 1);
    e->set_param(s, "extension", "1"); run(e, s, 1);
    CHECK(ons() == 4 && offs() == 0 && sounding() == 4, "EXTENSION 7TH while held adds the 7th only (%d on, %d off)", ons(), offs());
    send(e, s, 0x80, 44, 0); run(e, s, 1);
    e->destroy(s);

    /* the clash names the channel that clashed: BASS CH on the keys' channel */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "sound_auto", "1");
    e->set_param(s, "bass", "1"); e->set_param(s, "bass_ch", "1");
    send(e, s, 0x90, 36, 100); run(e, s, 1);   /* pad 1 on ch 1: the bass C2 = 36 goes out on ch 1 */
    e->get_param(s, "bass_ch_name", b2, sizeof b2); CHECK(!strcmp(b2, "1 = KEYS' CH"), "bass channel warns '%s'", b2);
    send(e, s, 0x90, 36, 100); run(e, s, 1);   /* its echo */
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "BASS CH 1 IS THE KEYS' CHANNEL: CHANGE IT"), "bass clash '%s'", b2);
    e->get_param(s, "status", b2, sizeof b2); CHECK(!strcmp(b2, "BASS CH = KEYS: CHANGE"), "bass clash status '%s'", b2);
    check_readouts(e, s, "bass clash");
    e->set_param(s, "bass_ch", "3");
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "MIDI OUT CH 2, PORT ON (PREVIEW AUTO OFF)"), "BASS CH change clears it, port on, AUTO muted the synth '%s'", b2);
    e->set_param(s, "sound_auto", "0");
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "PREVIEW SYNTH + MIDI OUT CH 2 (PORT ON)"), "AUTO OFF off: synth and port '%s'", b2);
    e->get_param(s, "bass_ch_name", b2, sizeof b2); CHECK(!strcmp(b2, "3"), "bass channel '%s'", b2);
    e->set_param(s, "sound", "0");
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "MIDI OUT CH 2, PORT ON (PREVIEW SYNTH OFF)"), "port on, synth off '%s'", b2);
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->set_param(s, "panic", "1"); run(e, s, 1);
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "MIDI OUT CH 2 ONLY (PREVIEW SYNTH OFF)"), "all notes off forgets the echoes '%s'", b2);
    e->destroy(s);

    /* COPY after a reload takes the chords last shown (last_src is in the state) */
    s = e->create(NULL);
    e->set_param(s, "source", "1"); e->set_param(s, "set", "5"); e->get_param(s, "slot_1", b2, sizeof b2);
    e->set_param(s, "source", "2");
    e->get_param(s, "state", buf, sizeof buf);
    CHECK(strstr(buf, "last_src=1;") != NULL && strlen(buf) < 1500, "state has last_src (%zu bytes)", strlen(buf));
    void *s2 = e->create(NULL);
    e->set_param(s2, "state", buf);
    e->set_param(s2, "copy", "1");
    char got[64];
    e->get_param(s2, "slot_1", got, sizeof got);
    CHECK(!strncmp(got, b2, strlen(b2)), "COPY after a reload takes set 5 ('%s', want '%s')", got, b2);
    e->get_param(s2, "chord", got, sizeof got); CHECK(!strncmp(got, "COPIED: ", 8) && strstr(got, "Minor") == NULL && strstr(got, "Major") == NULL, "copied the set '%s'", got);
    void *s3 = e->create(NULL);
    e->set_param(s3, "state", "key=0;source=2;");   /* an old project: no last_src, COPY takes the scale */
    e->set_param(s3, "copy", "1");
    e->get_param(s3, "chord", got, sizeof got); CHECK(!strcmp(got, "COPIED: C Major"), "old state copies the scale '%s'", got);
    e->destroy(s); e->destroy(s2); e->destroy(s3);
}

/* Batch E in the engine: sets spelled and coloured in their mode, CUSTOM roots and notes spelled from the chord,
 * COPY of sus chords, slot 8 an octave above slot 1 with voice leading on */
static void chord_text(const mpc_engine_t *e, void *s, char *buf) { e->get_param(s, "chord", buf, 256); }

static void test_theory_engine(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    seq_out_set_sink(sink);
    void *s = e->create(NULL);
    run(e, s, 200);   /* past the quiet time after create */
    e->set_param(s, "source", "1");
    char v[16];
    snprintf(v, sizeof v, "%d", set_index("Minor Pop")); e->set_param(s, "set", v);
    static const char *const MP[NUM_SLOTS] = {"1  Cm", "2  Ab", "3  Eb", "4  Bb", "5  Fm", "6  Gm", "7  Cm7", "8  Bbadd9"};
    for (int i = 0; i < NUM_SLOTS; i++) {
        char k[24];
        snprintf(k, sizeof k, "slot_%d", i + 1);
        e->get_param(s, k, buf, sizeof buf);
        CHECK(!strcmp(buf, MP[i]), "Minor Pop in C tile %d: %s (want %s)", i + 1, buf, MP[i]);
    }
    /* white keys: C#4 is Cm with colour in C minor: Cm7, not CmMaj7 */
    e->set_param(s, "input", "1"); e->set_param(s, "key_map", "0");
    ev_n = 0;
    send(e, s, 0x90, 61, 100); run(e, s, 1); chord_text(e, s, buf);
    CHECK(!strncmp(buf, "Cm7  ", 5) && strstr(buf, "Eb") && strstr(buf, "Bb"), "Minor Pop C#: %s", buf);
    send(e, s, 0x80, 61, 0); run(e, s, 1);
    /* Trap Minor's D#: Abmaj7 coloured to Abmaj9, not Abmaj7#9 */
    snprintf(v, sizeof v, "%d", set_index("Trap Minor")); e->set_param(s, "set", v);
    send(e, s, 0x90, 63, 100); run(e, s, 1); chord_text(e, s, buf);
    CHECK(!strncmp(buf, "Abmaj9  ", 8), "Trap Minor D#: %s", buf);
    send(e, s, 0x80, 63, 0); run(e, s, 1);
    /* Jazz ii-V-I's tritone sub, on the tile and in Now Playing, with the engine's own spelling */
    snprintf(v, sizeof v, "%d", set_index("Jazz ii-V-I")); e->set_param(s, "set", v);
    e->get_param(s, "slot_8", buf, sizeof buf); CHECK(!strcmp(buf, "8  Db7"), "Jazz slot 8: %s", buf);
    e->set_param(s, "slot_8", "1"); run(e, s, 1); chord_text(e, s, buf);
    CHECK(!strncmp(buf, "Db7  Db", 7) && !strstr(buf, "C#") && !strstr(buf, "G#"), "Jazz slot 8 playing: %s", buf);
    run(e, s, 100);
    /* CUSTOM: a Cdim reads C Eb Gb */
    e->set_param(s, "source", "2"); e->set_param(s, "edit", "0");
    e->set_param(s, "edit_root", "0");
    snprintf(v, sizeof v, "%d", quality_index("dim")); e->set_param(s, "edit_qual", v);
    e->set_param(s, "voice_lead", "0");
    e->set_param(s, "slot_1", "1"); run(e, s, 1); chord_text(e, s, buf);
    CHECK(!strcmp(buf, "Cdim  C2 Eb2 Gb2"), "Cdim notes: %s", buf);
    run(e, s, 100);
    /* COPY of SCALE at SUS2: every slot a sus2 on its degree, none skipped (E and B were "?" and left stale) */
    e->set_param(s, "input", "0"); e->set_param(s, "source", "0"); e->set_param(s, "extension", "3");
    e->get_param(s, "slot_3", buf, sizeof buf); CHECK(!strcmp(buf, "3  Esus2"), "scale sus2 tile 3: %s", buf);
    e->set_param(s, "source", "2"); e->set_param(s, "copy", "1");
    for (int i = 0; i < NUM_SLOTS; i++) {
        char k[24];
        snprintf(k, sizeof k, "slot_%d", i + 1);
        e->get_param(s, k, buf, sizeof buf);
        CHECK(strstr(buf, "sus2") != NULL, "copied sus2 tile %d: %s", i + 1, buf);
    }
    e->destroy(s);

    /* slot 8 with VOICE LEAD on: the same voicing as slot 1, an octave up */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "voice_lead", "1"); e->set_param(s, "extension", "0");
    int n1[8], c1 = 0, n8[8], c8 = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    for (int i = 0; i < ev_n && c1 < 8; i++) if (ev[i][2]) n1[c1++] = ev[i][1];
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 43, 100); run(e, s, 1);
    for (int i = 0; i < ev_n && c8 < 8; i++) if (ev[i][2]) n8[c8++] = ev[i][1];
    send(e, s, 0x80, 43, 0); run(e, s, 1);
    int same = c1 == 3 && c8 == 3;
    for (int i = 0; i < c1 && same; i++) same = n8[i] == n1[i] + 12;
    CHECK(same, "voice-led slot 8 = slot 1 + 12 (%d notes: %d %d %d / %d notes: %d %d %d)", c1, n1[0], n1[1], n1[2], c8, n8[0], n8[1], n8[2]);
    e->destroy(s);
}

/* Batch F: the defaults and modes that remove setup traps */
static int lowest_on(int from) { int lo = 999; for (int i = from; i < ev_n; i++) if (ev[i][2] && ev[i][1] < lo) lo = ev[i][1]; return lo; }
static long peak_of(const mpc_engine_t *e, void *s, int blocks) {
    long peak = 0;
    while (blocks--) { e->render(s, blk, 128); for (int i = 0; i < 256; i++) if (labs(blk[i]) > peak) peak = labs(blk[i]); }
    return peak;
}
static void test_setup_traps(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[2048], b2[256];
    seq_out_set_sink(sink);

    /* the theory: VOICE LEAD without BASS keeps the root lowest, the first chord too; with BASS as before */
    voice_opts_t o = {VOICE_CLOSE, 2, 0, 0, 1};   /* INVERSION 2ND is ignored by voice leading */
    voicing_t v, prev = {0};
    chord_t c;
    for (int i = 0; i < 64; i++) {
        diatonic_chord(0, SCALE_MAJOR, (i * 5) % 7, i % 2 ? EXT_7TH : EXT_9TH, &c);
        voice_chord(&c, &o, &prev, &v);
        CHECK(v.n == c.n && v.note[0] % 12 == c.root, "voice-led %d: root %d lowest (%d), all %d notes", i, c.root, v.note[0], v.n);
        for (int k = 0; k < v.n; k++) CHECK(v.note[k] >= 30 && v.note[k] <= 90, "voice leading drifted: %d", v.note[k]);
        CHECK(v.note[0] >= 40 && v.note[0] <= 59, "the root stays in E1..B2 (%d)", v.note[0]);
        if (prev.n) CHECK(abs(v.note[0] - prev.note[0]) <= 9, "the root moves little (%d -> %d)", prev.note[0], v.note[0]);
        prev = v;
    }
    o.bass = 1;
    diatonic_chord(0, SCALE_MAJOR, 5, EXT_7TH, &c);
    voice_chord(&c, &o, &prev, &v);
    CHECK(v.note[0] % 12 == 9 && v.n == 5, "with BASS NOTE: the added bass is the root (%d, %d notes)", v.note[0], v.n);

    /* fresh defaults: PLAY FROM = PADS+KEYS, ONE CHORD on, PREVIEW AUTO OFF off */
    void *s = e->create(NULL);
    e->get_param(s, "input", b2, sizeof b2); CHECK(!strcmp(b2, "3"), "default PLAY FROM = PADS+KEYS (%s)", b2);
    e->get_param(s, "one_chord", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "default ONE CHORD on (%s)", b2);
    e->get_param(s, "sound_auto", b2, sizeof b2); CHECK(!strcmp(b2, "0"), "default PREVIEW AUTO OFF off (%s)", b2);
    run(e, s, 200);

    /* default voicing (7TH, VOICE LEAD on): Am7 after C has A at the bottom, not C (C6) */
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 1);
    int at = ev_n;
    send(e, s, 0x90, 41, 100); run(e, s, 1);
    CHECK(lowest_on(at) % 12 == 9, "default Am7 has its root in the bass (lowest %d)", lowest_on(at));
    send(e, s, 0x80, 41, 0); run(e, s, 1);
    at = ev_n;
    send(e, s, 0x90, 39, 100); run(e, s, 1);
    CHECK(lowest_on(at) % 12 == 5, "then Fmaj7 has F in the bass (lowest %d)", lowest_on(at));
    send(e, s, 0x80, 39, 0); run(e, s, 1);

    /* PADS+KEYS: note 36 plays pad 1, note 64 (E4) the white key E: chord 3; note 72 is a key, not ignored */
    e->set_param(s, "extension", "0");
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->get_param(s, "slot_1_on", b2, sizeof b2);
    CHECK(sounding_pcs() == PCS3(0, 4, 7) && !strcmp(b2, "1"), "PADS+KEYS: 36 plays pad 1, C (pcs %x, lit %s)", sounding_pcs(), b2);
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 64, 100); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(sounding_pcs() == PCS3(4, 7, 11) && !strncmp(b2, "Em  ", 4), "PADS+KEYS: 64 plays key E, Em '%s'", b2);
    send(e, s, 0x80, 64, 0); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "PADS+KEYS: 72 is the key C, not an ignored pad (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 72, 0); run(e, s, 1);
    CHECK(sounding() == 0, "all up (%d)", sounding());
    /* the split applies to the keys: 72 passes through, a pad still plays its chord */
    e->set_param(s, "split", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 72, 100); send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(find_on(72) >= 0 && sounding() == 4, "PADS+KEYS + SPLIT: 72 thru, 36 still pad 1 (%d sounding)", sounding());
    send(e, s, 0x80, 72, 0); send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 0, "split notes let go (%d)", sounding());
    e->set_param(s, "split", "0"); run(e, s, 1);

    /* ONE CHORD: overlapping keys leave only the newest chord; letting it go brings back the one still held */
    ev_n = 0;
    send(e, s, 0x90, 60, 100); run(e, s, 1);                   /* C */
    send(e, s, 0x90, 62, 90); run(e, s, 1);                    /* Dm over it */
    CHECK(sounding_pcs() == PCS3(2, 5, 9) && sounding() == 3, "ONE CHORD: only Dm sounds (pcs %x, %d)", sounding_pcs(), sounding());
    send(e, s, 0x90, 65, 80); run(e, s, 1);                    /* F over both */
    CHECK(sounding_pcs() == PCS3(5, 9, 0) && sounding() == 3, "ONE CHORD: only F (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 65, 0); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(2, 5, 9), "F let go: back to Dm, the newest still held (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(2, 5, 9), "C let go while Dm sounds: nothing changes (pcs %x)", sounding_pcs());
    send(e, s, 0x80, 62, 0); run(e, s, 1);
    CHECK(sounding() == 0, "all let go: silence (%d)", sounding());
    /* ONE CHORD off: both sound (as before) */
    e->set_param(s, "one_chord", "0");
    ev_n = 0;
    send(e, s, 0x90, 60, 100); send(e, s, 0x90, 62, 100); run(e, s, 1);
    CHECK(sounding() == 6, "ONE CHORD off: C and Dm together (%d)", sounding());
    send(e, s, 0x80, 60, 0); send(e, s, 0x80, 62, 0); run(e, s, 1);
    CHECK(sounding() == 0, "and both end (%d)", sounding());
    e->set_param(s, "one_chord", "1");

    /* LATCH: pressing the latched chord's pad again stops it; the next press plays it again */
    e->set_param(s, "latch", "1"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 5);
    CHECK(sounding() == 3, "latched C (%d)", sounding());
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(sounding() == 0 && !strcmp(b2, "STOPPED"), "re-pressing the latched pad stops it (%d, '%s')", sounding(), b2);
    send(e, s, 0x80, 36, 0); run(e, s, 5);
    CHECK(sounding() == 0, "and its release plays nothing (%d)", sounding());
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 3, "the next press latches it again (%d)", sounding());
    /* a latched key, another key, back to the first: that one plays (it wasn't the latched one any more) */
    send(e, s, 0x90, 62, 100); run(e, s, 1); send(e, s, 0x80, 62, 0); run(e, s, 1);
    send(e, s, 0x90, 36, 100); run(e, s, 1); send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7), "C after a latched Dm plays (pcs %x)", sounding_pcs());
    e->set_param(s, "latch", "0"); run(e, s, 1);
    CHECK(sounding() == 0, "LATCH off ends it (%d)", sounding());

    /* LEARN: hit pads in order. Pad 2 a note above pad 1 = chromatic: done, PAD 1 NOTE set, reported to the host once */
    e->set_param(s, "pad_learn", "1");
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "LEARN: HIT PADS 1, 2, 3... IN ORDER"), "learn armed '%s'", b2);
    ev_n = 0;
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "PAD 1 = 72: NOW PAD 2 (OR WAIT)"), "learn pad 1 '%s'", b2);
    send(e, s, 0x80, 72, 0); send(e, s, 0x90, 73, 100); run(e, s, 1); send(e, s, 0x80, 73, 0); run(e, s, 1);
    e->get_param(s, "pad_base", b2, sizeof b2);
    CHECK(ev_n == 0 && !strcmp(b2, "72"), "learn: 72, 73 set PAD 1 NOTE (%s), play nothing (%d)", b2, ev_n);
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "PAD 1 NOTE = 72 C4: PADS ARE 72-87"), "learn says '%s'", b2);
    char key[64] = "";
    CHECK(mpc_engine_changed(s, key, sizeof key) == 1 && !strcmp(key, "pad_base"), "learn reported to the host (%s)", key);
    CHECK(mpc_engine_changed(s, key, sizeof key) == 0, "once");
    e->get_param(s, "state", buf, sizeof buf); CHECK(!strstr(buf, "pad_note_"), "chromatic: no pad table in the state");
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    e->get_param(s, "slot_1_on", b2, sizeof b2);
    CHECK(sounding_pcs() == PCS3(0, 4, 7) && !strcmp(b2, "1"), "72 is pad 1 now (pcs %x)", sounding_pcs());
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(sounding_pcs() == PCS3(0, 4, 7) && sounding() == 3, "36 is a key now: C, which ONE CHORD swaps in (%d)", sounding());
    send(e, s, 0x80, 72, 0); send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(sounding() == 0, "all up (%d)", sounding());
    /* pad 1 alone, then the timeout: chromatic from it; the same note again reports nothing */
    e->set_param(s, "pad_learn", "1");
    send(e, s, 0x90, 72, 100); run(e, s, 1); send(e, s, 0x80, 72, 0);
    run(e, s, 1100);   /* > 3 s */
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "PAD 1 NOTE = 72 C4: PADS ARE 72-87"), "timeout ends it '%s'", b2);
    CHECK(mpc_engine_changed(s, key, sizeof key) == 0, "learning the same note reports nothing");
    /* a scale pad layout (C major from 72): every pad learned, 16 notes, the keys between them stay keys */
    static const int SC[16] = {72, 74, 76, 77, 79, 81, 83, 84, 86, 88, 89, 91, 93, 95, 96, 98};
    e->set_param(s, "pad_learn", "1");
    for (int i = 0; i < 16; i++) { send(e, s, 0x90, SC[i], 100); run(e, s, 1); send(e, s, 0x80, SC[i], 0); run(e, s, 1); }
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "LEARNED 16 PADS, PAD 1 = 72 C4"), "scale layout learned '%s'", b2);
    CHECK(mpc_engine_changed(s, key, sizeof key) == 1, "the new pad table is reported (%s)", key);
    send(e, s, 0x90, 74, 100); run(e, s, 1);
    e->get_param(s, "slot_2_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "74 is pad 2 (%s)", b2);
    send(e, s, 0x80, 74, 0); send(e, s, 0x90, 84, 100); run(e, s, 1);
    e->get_param(s, "slot_8_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "84 is pad 8 (%s)", b2);
    send(e, s, 0x80, 84, 0); send(e, s, 0x90, 73, 100); run(e, s, 1);
    e->get_param(s, "slot_2_on", b2, sizeof b2);
    CHECK(sounding() > 0 && strcmp(b2, "1"), "73 (between pads) plays as a key, C# (%d)", sounding());
    send(e, s, 0x80, 73, 0); run(e, s, 1);
    e->get_param(s, "state", buf, sizeof buf);
    CHECK(strstr(buf, "pad_note_2=74;") && strstr(buf, "pad_note_16=98;"), "the pad table is in the state");
    { void *s4 = e->create(NULL); e->set_param(s4, "state", buf);
      e->get_param(s4, "pad_note_8", b2, sizeof b2); CHECK(!strcmp(b2, "84"), "reloads (%s)", b2);
      e->set_param(s4, "state", "key=0;"); e->get_param(s4, "pad_note_8", b2, sizeof b2);
      CHECK(!strcmp(b2, "128"), "a state without it clears it (%s)", b2); e->destroy(s4); }
    /* stopped early with LEARN: the pads hit so far */
    e->set_param(s, "pad_learn", "1");
    send(e, s, 0x90, 60, 100); run(e, s, 1); send(e, s, 0x90, 64, 100); run(e, s, 1);
    e->set_param(s, "pad_learn", "1"); run(e, s, 1);
    e->get_param(s, "chord", b2, sizeof b2); CHECK(!strcmp(b2, "LEARNED 2 PADS, PAD 1 = 60 C3"), "stopped early '%s'", b2);
    send(e, s, 0x80, 60, 0); send(e, s, 0x80, 64, 0); run(e, s, 1);
    /* PAD 1 NOTE set by hand: chromatic again */
    e->set_param(s, "pad_base", "36");
    e->get_param(s, "pad_note_1", b2, sizeof b2); CHECK(!strcmp(b2, "128"), "PAD 1 NOTE by hand clears the table (%s)", b2);
    run(e, s, 1);
    e->destroy(s);

    /* the loop breaker: our own notes coming back as keys (echoes the filter can't match, e.g. moved to another
     * channel), many per window, window after window: everything stops for a second and the screen says so */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "input", "1"); e->set_param(s, "extension", "3"); run(e, s, 1);
    for (int w = 0; w < 3; w++) {
        ev_n = 0;
        send(e, s, 0x90, 60 + w, 100); run(e, s, 1);   /* a chord goes out; its notes come back late, many times */
        int nb = ev_n < 8 ? ev_n : 8, nn[8];
        for (int i = 0; i < nb; i++) nn[i] = ev[i][1];
        for (int i = 0; i < 20; i++) { send(e, s, 0x90, nn[i % nb], 100); send(e, s, 0x80, nn[i % nb], 0); }
        if (w < 2) { e->get_param(s, "chord", b2, sizeof b2); CHECK(strncmp(b2, "MIDI LOOP", 9), "window %d: not yet '%s'", w, b2); }
        run(e, s, 36);   /* just past 100 ms */
    }
    e->get_param(s, "chord", b2, sizeof b2);
    CHECK(!strcmp(b2, "MIDI LOOP STOPPED: CHECK THE TRACK'S MIDI INPUT") && sounding() == 0, "loop breaker '%s' (%d)", b2, sounding());
    for (int i = 0; i < 128; i++) send(e, s, 0x80, i, 0);
    run(e, s, 400);   /* > 1 s */
    ev_n = 0; send(e, s, 0x90, 60, 100); run(e, s, 1);
    CHECK(sounding() >= 3, "keys play again a second later (%d)", sounding());
    send(e, s, 0x80, 60, 0); run(e, s, 1);
    e->destroy(s);

    /* echoes changed on the way back (a track forcing notes to C major: B sus2's C# and F# come back as C and F, on
     * ch 2): nothing plays, and the pads on ch 1 still do */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "input", "0"); e->set_param(s, "extension", "3"); run(e, s, 1);
    ev_n = 0;
    send(e, s, 0x90, 42, 100); run(e, s, 1);   /* pad 7: Bsus2 */
    { int n0 = ev_n;
      for (int i = 0; i < n0; i++) { int n = ev[i][1], pc = n % 12; if (pc == 1 || pc == 6) n--; send(e, s, ev[i][2] ? 0x91 : 0x81, n, ev[i][2]); }
      run(e, s, 5);
      CHECK(n0 == 3 && ev_n == n0, "changed echoes on ch 2 play nothing (%d sent, %d after)", n0, ev_n); }
    send(e, s, 0x80, 42, 0); run(e, s, 1);
    CHECK(sounding() == 0, "the pad's release ends it (%d)", sounding());
    ev_n = 0; send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(sounding() >= 3, "pads on ch 1 still play (%d)", sounding());
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->destroy(s);

    /* KEY MAP = WHITE 1-8: C4 (72) plays chord 8, other Cs chord 1 */
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "input", "1"); e->set_param(s, "key_map", "2"); e->set_param(s, "source", "1"); run(e, s, 1);
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    e->get_param(s, "slot_8_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "WHITE 1-8: C4 is chord 8 (%s)", b2);
    send(e, s, 0x80, 72, 0); send(e, s, 0x90, 60, 100); run(e, s, 1);
    e->get_param(s, "slot_1_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "C3 is chord 1 (%s)", b2);
    send(e, s, 0x80, 60, 0); send(e, s, 0x90, 84, 100); run(e, s, 1);
    e->get_param(s, "slot_1_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "C5 is chord 1 (%s)", b2);
    send(e, s, 0x80, 84, 0); run(e, s, 1);
    e->get_param(s, "slot_8", b2, sizeof b2); CHECK(!strncmp(b2, "C4  ", 4), "tile 8 says C4 '%s'", b2);
    e->set_param(s, "key_map", "0");
    e->get_param(s, "slot_8", b2, sizeof b2); CHECK(!strncmp(b2, "8  ", 3), "WHITE KEYS: tile 8 is a number '%s'", b2);
    send(e, s, 0x90, 72, 100); run(e, s, 1);
    e->get_param(s, "slot_1_on", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "WHITE KEYS: C4 is still chord 1 (%s)", b2);
    send(e, s, 0x80, 72, 0); run(e, s, 1);
    e->destroy(s);

    /* PREVIEW AUTO OFF (opt in): the synth plays until our notes come back, then goes quiet; ALL NOTES OFF doesn't bring it back */
    s = e->create(NULL);
    run(e, s, 200);
    send(e, s, 0x90, 36, 100);
    send(e, s, 0x91, 48, 100);   /* with AUTO OFF off (the default) an echo leaves the synth playing */
    CHECK(peak_of(e, s, 20) > 1000, "default: an echo doesn't mute the preview synth");
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->destroy(s);
    s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "sound_auto", "1");
    send(e, s, 0x90, 36, 100);
    CHECK(peak_of(e, s, 20) > 1000, "preview synth plays before any echo");
    send(e, s, 0x91, 48, 100);   /* the echo of C3 on channel 2 */
    e->render(s, blk, 128);   /* the muting block fades out (no click), and it is silent from the next block on */
    { long pk = 0; for (int i = 0; i < 256; i++) if (labs(blk[i]) > pk) pk = labs(blk[i]);
      CHECK(pk > 300 && labs(blk[254]) < 100 && labs(blk[255]) < 100, "an echo fades it out over one block (peak %ld, end %d)", pk, blk[254]); }
    CHECK(peak_of(e, s, 4) == 0, "an echo mutes it from the next block");
    e->get_param(s, "output", b2, sizeof b2); CHECK(!strcmp(b2, "MIDI OUT CH 2, PORT ON (PREVIEW AUTO OFF)"), "output says so '%s'", b2);
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->set_param(s, "panic", "1"); run(e, s, 1);
    send(e, s, 0x90, 37, 100);
    CHECK(peak_of(e, s, 20) == 0, "still muted after ALL NOTES OFF");
    e->set_param(s, "sound_auto", "0");
    send(e, s, 0x90, 38, 100);
    CHECK(peak_of(e, s, 20) > 1000, "AUTO OFF off: the synth plays again");
    send(e, s, 0x80, 37, 0); send(e, s, 0x80, 38, 0); run(e, s, 1);

    /* old projects: a state without one_chord/sound_auto loads them off (as it played); a new state keeps them */
    void *s2 = e->create(NULL);
    e->set_param(s2, "state", "key=0;input=0;sound=1;latch=0;");
    e->get_param(s2, "one_chord", b2, sizeof b2); CHECK(!strcmp(b2, "0"), "old state: ONE CHORD off (%s)", b2);
    e->get_param(s2, "sound_auto", b2, sizeof b2); CHECK(!strcmp(b2, "0"), "old state: AUTO OFF off (%s)", b2);
    e->get_param(s2, "input", b2, sizeof b2); CHECK(!strcmp(b2, "0"), "old state keeps PADS (%s)", b2);
    void *s3 = e->create(NULL);
    e->set_param(s3, "state", "");   /* the Default preset: an empty chunk */
    e->get_param(s3, "one_chord", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "empty state (Default preset) keeps ONE CHORD on (%s)", b2);
    e->get_param(s3, "sound_auto", b2, sizeof b2); CHECK(!strcmp(b2, "0"), "empty state: AUTO OFF off (%s)", b2);
    e->destroy(s3);
    e->set_param(s, "sound_auto", "1");
    e->get_param(s, "state", buf, sizeof buf);
    CHECK(strstr(buf, "one_chord=1;") && strstr(buf, "sound_auto=1;") && strstr(buf, "input=3;"), "state saves the new params");
    e->set_param(s2, "state", buf);
    e->get_param(s2, "one_chord", b2, sizeof b2); CHECK(!strcmp(b2, "1"), "new state: ONE CHORD on (%s)", b2);
    e->get_param(s2, "input", b2, sizeof b2); CHECK(!strcmp(b2, "3"), "new state: PADS+KEYS (%s)", b2);
    check_readouts(e, s, "batch F");
    e->destroy(s2);
    e->destroy(s);
}

/* ---- output robustness: controls out, ALL OFF on the port, refused sends, the preview synth's voices ---- */
static int cv_n, cv[512][4];
static void ctl_sink(int ch, int type, int param, int value) {
    if (cv_n < 512) { cv[cv_n][0] = ch; cv[cv_n][1] = type; cv[cv_n][2] = param; cv[cv_n][3] = value; cv_n++; }
}
static int ctl_count(int ch, int type, int param, int value) {   /* ch/param/value -1 = any */
    int n = 0;
    for (int i = 0; i < cv_n; i++)
        n += (ch < 0 || cv[i][0] == ch) && cv[i][1] == type && (param < 0 || cv[i][2] == param) && (value < 0 || cv[i][3] == value);
    return n;
}
static double synth_rms(synth_t *sy, int blocks) {
    float o[256];
    double acc = 0;
    for (int b = 0; b < blocks; b++) {
        memset(o, 0, sizeof o);
        synth_render(sy, o, 128, 1.0f);
        for (int i = 0; i < 256; i++) acc += (double)o[i] * o[i];
    }
    return sqrt(acc / (256.0 * blocks));
}
static int voices_on(const synth_t *sy, int ch, int note) {
    int n = 0;
    for (int i = 0; i < SYNTH_VOICES; i++) n += sy->v[i].stage && sy->v[i].note == note && (ch < 0 || sy->v[i].ch == ch);
    return n;
}

static void test_output(void) {
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    seq_out_set_sink(sink);
    seq_out_set_ctl_sink(ctl_sink);
    void *s = e->create(NULL);
    run(e, s, 200);

    /* ALL OFF: sustain off, all notes off and all sound off on every channel, after the offs of what sounds */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    ev_n = cv_n = 0;
    e->set_param(s, "panic", "1"); run(e, s, 1);
    CHECK(offs() == 4 && ons() == 0, "ALL OFF ends the chord (%d off)", offs());
    CHECK(ctl_count(-1, SEQ_CTL_CC, 123, 0) == 16 && ctl_count(-1, SEQ_CTL_CC, 120, 0) == 16 && ctl_count(-1, SEQ_CTL_CC, 64, 0) == 16 &&
          cv_n == 48, "ALL OFF sends CC64=0, CC123 and CC120 on 16 channels (%d events)", cv_n);
    { int chs = 0; for (int i = 0; i < cv_n; i++) if (cv[i][2] == 123) chs |= 1 << cv[i][0]; CHECK(chs == 0xffff, "CC123 on every channel (%x)", chs); }
    CHECK(cv[0][2] == 64 && cv[1][2] == 123 && cv[2][2] == 120, "pedal up first, then all notes off, all sound off");
    /* those come back through the port: no second ALL OFF, and a chord played meanwhile keeps sounding */
    send(e, s, 0x90, 37, 100); run(e, s, 1);
    ev_n = cv_n = 0;
    for (int ch = 0; ch < 16; ch++) { send(e, s, 0xb0 | ch, 64, 0); send(e, s, 0xb0 | ch, 123, 0); send(e, s, 0xb0 | ch, 120, 0); }
    run(e, s, 1);
    CHECK(ev_n == 0 && cv_n == 0, "our own ALL OFF echoed back does nothing (%d notes, %d controls)", ev_n, cv_n);
    send(e, s, 0x80, 37, 0); run(e, s, 1);
    /* an all notes off from MPC: only the channels this instance used, and only once if it comes on every channel */
    run(e, s, 1000);   /* past the echo window */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    ev_n = cv_n = 0;
    for (int ch = 0; ch < 16; ch++) send(e, s, 0xb0 | ch, 123, 0);
    run(e, s, 1);
    CHECK(offs() == 4, "an incoming all notes off ends the chord (%d)", offs());
    CHECK(cv_n == 3 && ctl_count(1, SEQ_CTL_CC, 123, 0) == 1, "and clears only MIDI CH 2, once (%d controls)", cv_n);
    run(e, s, 1000);
    cv_n = 0;
    send(e, s, 0xb0, 123, 0); run(e, s, 1);
    CHECK(cv_n == 0, "nothing sent since: no burst (%d)", cv_n);

    /* the mod wheel, pedal, bend and pressure go on to MIDI CH; the preview synth and the chords ignore them */
    ev_n = cv_n = 0;
    send(e, s, 0xb0, 1, 90); send(e, s, 0xb0, 64, 127); send(e, s, 0xe0, 0x00, 0x60); send(e, s, 0xd0, 77, 0);
    run(e, s, 1);
    CHECK(cv_n == 4 && ctl_count(1, SEQ_CTL_CC, 1, 90) == 1 && ctl_count(1, SEQ_CTL_CC, 64, 127) == 1 &&
          ctl_count(1, SEQ_CTL_BEND, -1, 0x60 * 128 - 8192) == 1 && ctl_count(1, SEQ_CTL_PRESSURE, -1, 77) == 1,
          "CC1, CC64, bend and pressure forwarded on ch 2 (%d)", cv_n);
    CHECK(ev_n == 0, "and play no notes (%d)", ev_n);
    /* their echoes come back on ch 2: swallowed, not sent again (a loop otherwise) */
    cv_n = 0;
    send(e, s, 0xb1, 1, 90); send(e, s, 0xb1, 64, 127); send(e, s, 0xe1, 0x00, 0x60); send(e, s, 0xd1, 77, 0);
    run(e, s, 1);
    CHECK(cv_n == 0, "forwarded controls' echoes are swallowed (%d)", cv_n);
    send(e, s, 0xb0, 1, 90); run(e, s, 1);
    CHECK(cv_n == 1, "the same wheel value from the keys again goes out (%d)", cv_n);
    /* with a BASS CH the bass gets them too */
    e->set_param(s, "bass_ch", "3");
    cv_n = 0;
    send(e, s, 0xb0, 64, 0); run(e, s, 1);
    CHECK(cv_n == 2 && ctl_count(1, SEQ_CTL_CC, 64, 0) == 1 && ctl_count(2, SEQ_CTL_CC, 64, 0) == 1, "pedal up on MIDI CH and BASS CH (%d)", cv_n);
    e->set_param(s, "bass_ch", "0");

    /* a note-off the port refuses (its reader's queue full) is sent at the next block */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    ev_n = 0;
    seq_out_test_fail(1, -EAGAIN);
    send(e, s, 0x80, 36, 0);
    CHECK(offs() == 3, "one off refused (%d sent)", offs());
    run(e, s, 1);
    CHECK(offs() == 4, "and sent at the next block (%d)", offs());
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strstr(buf, "LOST"), "a retried off is not lost '%s'", buf);
    /* refused for a while: one try per block until it goes, nothing lost */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    ev_n = 0;
    seq_out_test_fail(6, -EAGAIN);
    send(e, s, 0x80, 36, 0);
    CHECK(offs() == 0, "four offs refused (%d)", offs());
    run(e, s, 1); CHECK(offs() == 0, "still refused (%d)", offs());   /* fails 5 and 6: one try per block */
    run(e, s, 1); CHECK(offs() == 0, "still refused (%d)", offs());
    run(e, s, 1); CHECK(offs() == 4, "then all four go (%d)", offs());
    /* a queued off of a note played again goes before the new on, never after it */
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    ev_n = 0;
    seq_out_test_fail(1, -EAGAIN);
    send(e, s, 0x80, 36, 0);
    CHECK(offs() == 3 && find_on(48) < 0, "C3's off refused (%d offs)", offs());
    send(e, s, 0x90, 36, 100);
    run(e, s, 1);
    int off_at = -1, on_at = -1;
    for (int i = 0; i < ev_n; i++) { if (ev[i][1] == 48 && !ev[i][2] && off_at < 0) off_at = i; if (ev[i][1] == 48 && ev[i][2] && on_at < 0) on_at = i; }
    CHECK(off_at >= 0 && on_at > off_at, "the queued off of C3 goes before its new on (off %d, on %d)", off_at, on_at);
    run(e, s, 2);
    int c3 = 0, last = -1; for (int i = 0; i < ev_n; i++) if (ev[i][1] == 48) { c3 += ev[i][2] ? 1 : -1; last = ev[i][2]; }
    CHECK(c3 == 0 && last > 0, "C3: one off, then one on, and it sounds (%d, last %d)", c3, last);
    /* still refused when the note plays again: the queued off is dropped, so it can't end the new note later */
    ev_n = 0;
    seq_out_test_fail(1, -EAGAIN);
    send(e, s, 0x80, 36, 0);
    send(e, s, 0x90, 36, 100);
    seq_out_test_fail(2, -EAGAIN);   /* the block's retry and the retry before C3's on */
    run(e, s, 3);
    c3 = 0; last = -1; for (int i = 0; i < ev_n; i++) if (ev[i][1] == 48) { c3++; last = ev[i][2]; }
    CHECK(c3 == 1 && last > 0, "C3's stale off never follows its new on (%d events, last %d)", c3, last);
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    /* a refused note-on is lost: the status line says so until ALL OFF */
    seq_out_test_fail(1, -EAGAIN);
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strcmp(buf, "MIDI OUT: 1 LOST, PRESS ALL OFF"), "drops on the status line '%s'", buf);
    CHECK(strlen(buf) <= 47, "fits");
    e->set_param(s, "panic", "1"); run(e, s, 1);
    e->get_param(s, "status", buf, sizeof buf); CHECK(!strstr(buf, "LOST"), "ALL OFF clears it '%s'", buf);
    /* a refused zero CC (pedal up) is retried too */
    run(e, s, 200);   /* past the window in which ALL OFF's own pedal up could come back */
    cv_n = 0;
    seq_out_test_fail(1, -EAGAIN);
    send(e, s, 0xb0, 64, 0);
    CHECK(cv_n == 0, "pedal up refused");
    run(e, s, 1);
    CHECK(ctl_count(1, SEQ_CTL_CC, 64, 0) == 1, "and sent at the next block (%d)", cv_n);

    /* PREVIEW SYNTH switched off while a chord sounds: it fades over one block, no click, then stays silent */
    e->set_param(s, "sound", "1");
    send(e, s, 0x90, 36, 127); run(e, s, 20);
    e->set_param(s, "sound", "0");
    e->render(s, blk, 128);
    long jump = 0, pk = 0;
    for (int i = 2; i < 256; i += 2) { if (labs(blk[i] - blk[i - 2]) > jump) jump = labs(blk[i] - blk[i - 2]); if (labs(blk[i]) > pk) pk = labs(blk[i]); }
    CHECK(pk > 1000 && labs(blk[254]) < 100, "switching the preview off fades it (peak %ld, end %d)", pk, blk[254]);
    CHECK(peak_of(e, s, 5) == 0, "silent after the fade");
    e->set_param(s, "sound", "1");
    CHECK(peak_of(e, s, 5) == 0, "switched back on, the old voices don't come back");
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    e->destroy(s);
    seq_out_set_ctl_sink(NULL);

    /* the synth: a bass held on ch 3 survives the same pitch let go on ch 2 */
    synth_t sy;
    synth_reset(&sy);
    synth_note(&sy, 2, 36, 100);
    double alone = synth_rms(&sy, 40);
    synth_reset(&sy);
    synth_note(&sy, 2, 36, 100);
    synth_note(&sy, 1, 36, 100);
    CHECK(voices_on(&sy, -1, 36) == 2, "one voice per channel (%d)", voices_on(&sy, -1, 36));
    synth_rms(&sy, 10);
    synth_note(&sy, 1, 36, 0);
    synth_rms(&sy, 400);   /* ch 2's voice gone */
    double after = synth_rms(&sy, 40);
    synth_reset(&sy);
    synth_note(&sy, 2, 36, 100);
    synth_rms(&sy, 410);
    alone = synth_rms(&sy, 40);
    CHECK(fabs(after - alone) < 0.02 * alone && after > 0.01, "ch 3's bass keeps sounding (rms %.4f, alone %.4f)", after, alone);
    /* a note played again during its own release takes its own voice, not another note's quieter tail */
    synth_reset(&sy);
    synth_note(&sy, 1, 64, 100); synth_rms(&sy, 5); synth_note(&sy, 1, 64, 0); synth_rms(&sy, 30);
    synth_note(&sy, 1, 60, 100); synth_rms(&sy, 5); synth_note(&sy, 1, 60, 0); synth_rms(&sy, 2);   /* 64's tail is the quieter one */
    CHECK(voices_on(&sy, 1, 60) == 1 && voices_on(&sy, 1, 64) == 1, "both tails still sounding");
    synth_note(&sy, 1, 60, 100);
    CHECK(voices_on(&sy, 1, 60) == 1 && voices_on(&sy, 1, 64) == 1, "retrigger reuses its voice (60: %d, 64: %d)",
          voices_on(&sy, 1, 60), voices_on(&sy, 1, 64));
    /* free voices are used before a releasing one is stolen */
    synth_reset(&sy);
    synth_note(&sy, 1, 64, 100); synth_rms(&sy, 5); synth_note(&sy, 1, 64, 0); synth_rms(&sy, 2);
    synth_note(&sy, 1, 67, 100);
    CHECK(voices_on(&sy, 1, 64) == 1 && voices_on(&sy, 1, 67) == 1, "a free voice before a release tail");
}

/* Batch H: the POWER chord (root, 5th, octave) and MPC octave numbering (36 = C1) in every note name */
static int power_shape(const voicing_t *v, int root) {
    return v->n == 3 && (v->note[0] % 12) == root && v->note[1] == v->note[0] + 7 && v->note[2] == v->note[0] + 12;
}

static void test_power_names(void) {
    /* theory: a power chord on every degree, always a perfect 5th (B5 in C, not a b5) */
    expect_row(0, SCALE_MAJOR, EXT_POWER, "C5 D5 E5 F5 G5 A5 B5");
    expect_row(4, SCALE_MINOR, EXT_POWER, "E5 F#5 G5 A5 B5 C5 D5");
    expect_row(4, SCALE_PHRYGIAN, EXT_POWER, "E5 F5 G5 A5 B5 C5 D5");
    expect_keys(0, SCALE_MAJOR, EXT_POWER, "C5 Db5 D5 Eb5 E5 F5 F#5 G5 Ab5 A5 Bb5 B5");
    chord_t c, v;
    diatonic_chord(0, SCALE_MAJOR, 6, EXT_POWER, &c);
    CHECK(c.n == 3 && c.iv[1] == 7 && c.iv[2] == 12 && is_power(&c), "B5 is B F# B");
    expect_notes(&c, 0, "B F# B");
    int qi = quality_index("5");
    CHECK(qi == quality_count() - 1 && quality_of(&c) == qi, "'5' appended to the quality table (%d of %d)", qi, quality_count());
    CHECK(quality_index("m7/6") == 42, "the older qualities keep their indices (captured chords are saved by index)");
    vary_chord(&c, 0, SCALE_MAJOR, &v);
    CHECK(is_power(&v) && v.root == c.root, "a power chord's black key stays a power chord");
    vary_chord(&c, 0, -1, &v);
    CHECK(is_power(&v), "a CUSTOM power chord's black key stays a power chord");
    expect_button(0, BT_POWER, 0, "C5");
    expect_button(4, BT_POWER, 0, "E5");
    expect_button(0, BT_POWER, BX_M7, "C5(7)");
    expect_button(0, BT_POWER, BX_9, "C5(9)");   /* a 9 alone brings no 7th to a power chord */
    button_chord(0, SCALE_MAJOR, 0, BT_POWER, BX_9, &c, (char[32]){0}, 32, NULL);
    CHECK(c.n == 4 && c.iv[1] == 7 && c.iv[2] == 12 && c.iv[3] == 14, "C5 + 9 = C G C D");

    /* voicing: root, 5th, octave whatever VOICING and INVERSION say; BASS adds the root below; voice leading
     * only picks the octave, the root stays at the bottom and in register */
    chord_from_quality(0, qi, &c);
    for (int vc = 0; vc < NUM_VOICINGS; vc++)
        for (int inv = 0; inv < 4; inv++) {
            voice_opts_t o = {vc, inv, 0, 0, 0};
            voicing_t w;
            voice_chord(&c, &o, NULL, &w);
            CHECK(power_shape(&w, 0) && w.note[0] == 48, "C5 voicing %d inversion %d: %d notes from %d", vc, inv, w.n, w.note[0]);
        }
    {
        voice_opts_t o = {VOICE_SPREAD, 2, 0, 1, 0};
        voicing_t w;
        voice_chord(&c, &o, NULL, &w);
        CHECK(w.n == 4 && w.note[0] == 36 && w.note[1] == 48 && w.note[2] == 55 && w.note[3] == 60, "C5 with BASS: C1 C2 G2 C3");
    }
    {
        voice_opts_t o = {VOICE_CLOSE, 0, 0, 0, 1};
        voicing_t prev = {0}, w;
        int ok = 1;
        for (int i = 0; i < 48; i++) {
            int r = (i * 5 + (i / 7) * 3) % 12;
            chord_from_quality(r, qi, &c);
            voice_chord(&c, &o, &prev, &w);
            ok &= power_shape(&w, r) && w.note[0] >= 40 && w.note[0] <= 59;
            prev = w;
        }
        CHECK(ok, "voice-led power chords keep root-5th-octave with the root in E1..B2");
    }

    /* the engine: EXTENSION = POWER on the pads, CHORD TYPE = POWER on BUTTONS, the dial, CUSTOM '5' */
    const mpc_engine_t *e = mpc_engine();
    char buf[256];
    seq_out_set_sink(sink);
    void *s = e->create(NULL);
    run(e, s, 200);
    e->set_param(s, "extension", "5");
    e->get_param(s, "slot_1", buf, sizeof buf); CHECK(!strcmp(buf, "1  C5"), "POWER tile 1: %s", buf);
    e->get_param(s, "slot_7", buf, sizeof buf); CHECK(!strcmp(buf, "7  B5"), "POWER tile 7: %s", buf);
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1); chord_text(e, s, buf);
    CHECK(ons() == 3 && find_on(48) >= 0 && find_on(55) >= 0 && find_on(60) >= 0, "pad 1 -> C5 = 48 55 60 (%d on)", ons());
    CHECK(!strcmp(buf, "C5  C2 G2 C3"), "C5 text in MPC octaves: '%s'", buf);
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    /* the dial moving the root onto its octave plays that note once */
    e->set_param(s, "voice_dial", "1");
    ev_n = 0;
    send(e, s, 0x90, 36, 100); run(e, s, 1);
    CHECK(ons() == 2 && find_on(55) >= 0 && find_on(60) >= 0, "C5 dialled up one: G2 C3, no doubled note-on (%d on)", ons());
    send(e, s, 0x80, 36, 0); run(e, s, 1);
    CHECK(offs() == 2, "and both end (%d off)", offs());
    e->set_param(s, "voice_dial", "0");
    run(e, s, 20);
    /* BUTTONS: CHORD TYPE = POWER, a key plays the power chord on its own root */
    e->set_param(s, "input", "2"); e->set_param(s, "chord_type", "5");
    run(e, s, 2);
    ev_n = 0;
    send(e, s, 0x90, 64, 100); run(e, s, 1); chord_text(e, s, buf);
    CHECK(ons() == 3 && !strncmp(buf, "E5  E", 5), "CHORD TYPE POWER: key E -> E5 ('%s', %d on)", buf, ons());
    /* a type pad held over it still wins (pad 6 = MIN), and letting it go goes back to POWER */
    send(e, s, 0x90, 41, 100); run(e, s, 1); chord_text(e, s, buf);
    CHECK(!strncmp(buf, "Em ", 3), "MIN pad over POWER: '%s'", buf);
    send(e, s, 0x80, 41, 0); run(e, s, 20); chord_text(e, s, buf);
    CHECK(!strncmp(buf, "E5 ", 3), "back to POWER after the pad: '%s'", buf);
    send(e, s, 0x80, 64, 0); run(e, s, 20);
    e->set_param(s, "chord_type", "0"); e->set_param(s, "input", "3");
    run(e, s, 2);
    /* CUSTOM: the '5' quality is on the CHORD stepper */
    char q[16];
    snprintf(q, sizeof q, "%d", qi);
    e->set_param(s, "source", "2"); e->set_param(s, "edit", "0"); e->set_param(s, "edit_root", "4"); e->set_param(s, "edit_qual", q);
    e->get_param(s, "edit_qual_name", buf, sizeof buf); CHECK(!strcmp(buf, "5"), "CUSTOM quality name: %s", buf);
    e->get_param(s, "slot_1", buf, sizeof buf); CHECK(!strncmp(buf, "1  E5", 5), "CUSTOM E5 tile: %s", buf);

    /* MPC octave numbering: pad 1 = 36 = C1, 60 = C3, 0 = C-2, spelled for the key */
    e->set_param(s, "split_note", "36");
    e->get_param(s, "split_name", buf, sizeof buf); CHECK(!strcmp(buf, "C1"), "split 36 = C1: %s", buf);
    e->set_param(s, "split_note", "0");
    e->get_param(s, "split_name", buf, sizeof buf); CHECK(!strcmp(buf, "C-2"), "split 0 = C-2: %s", buf);
    e->set_param(s, "split_note", "127");
    e->get_param(s, "split_name", buf, sizeof buf); CHECK(!strcmp(buf, "G8"), "split 127 = G8: %s", buf);
    e->get_param(s, "pad_base_note", buf, sizeof buf); CHECK(!strcmp(buf, "36 C1"), "PAD 1 NOTE reads %s", buf);
    e->set_param(s, "source", "0"); e->set_param(s, "key", "5");   /* F major: flats */
    e->set_param(s, "split_note", "70");
    e->get_param(s, "split_name", buf, sizeof buf); CHECK(!strcmp(buf, "Bb3"), "split 70 in F = Bb3: %s", buf);
    e->set_param(s, "pad_base", "37");
    e->get_param(s, "pad_base_note", buf, sizeof buf); CHECK(!strcmp(buf, "37 Db1"), "PAD 1 NOTE 37 in F: %s", buf);
    char small[4];
    CHECK(e->get_param(s, "pad_base_note", small, sizeof small) > 0 && strlen(small) < sizeof small, "a short buffer is cut, not overrun");
    e->destroy(s);
}

int main(void) {
#ifdef HAVE_ALSA
    CHECK(sizeof(snd_seq_event_t) == 28, "snd_seq_event_t is %zu bytes", sizeof(snd_seq_event_t));
    CHECK(offsetof(snd_seq_event_t, data.note.note) == 17, "note offset");
    CHECK(offsetof(snd_seq_event_t, data.control.channel) == 16 && offsetof(snd_seq_event_t, data.control.param) == 20 &&
          offsetof(snd_seq_event_t, data.control.value) == 24, "control offsets");
    CHECK(SND_SEQ_EVENT_CONTROLLER == 10 && SND_SEQ_EVENT_CHANPRESS == 12 && SND_SEQ_EVENT_PITCHBEND == 13, "control event types");
    CHECK(SND_SEQ_EVENT_NOTEON == 6 && SND_SEQ_ADDRESS_SUBSCRIBERS == 254 && SND_SEQ_QUEUE_DIRECT == 253 &&
          SND_SEQ_PORT_CAP_SUBS_READ == 32 && SND_SEQ_PORT_TYPE_APPLICATION == (1 << 20), "ALSA constants");
#endif
    test_theory();
    test_buttons();
    test_engine();
    test_perform();
    test_routing();
    test_rechord();
    test_clock();
    test_buttons_latch();
    test_refused_echo();
    test_late_echo();
    test_screen();
    test_theory_engine();
    test_synth_load();
    test_setup_traps();
    test_output();
    test_power_names();
    printf("%s\n", fails ? "FAILED" : "PASSED");
    return fails ? 1 : 0;
}
