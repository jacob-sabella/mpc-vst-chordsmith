/* Chordsmith: pads or keys in, chords out. One note on the plugin's track plays a chord slot, built
 * from the key and scale (or a chord set), voiced, optionally strummed, and sent to the ALSA port
 * (seq_out.c) for another track to play; with INPUT = BUTTONS the chord is built from a root and the chord
 * buttons held instead. With the preview synth on, a small synth (synth.c) also plays every note on the
 * plugin's own track, to try things without routing the port.
 *
 * Threads: set_param/get_param run on MPC's UI thread, midi/render on the audio thread. Parameters
 * are plain ints read once per event; screen taps are handed over in an atomic bit mask; the
 * "last chord" text is double-buffered. */
#include "theory.h"
#include "seq_out.h"
#include "synth.h"
#include "engine.h"   /* copied from mpc-vst-plugins wrapper/ into vst/build/ by vst/build.sh */
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define TAP_MS 600            /* a screen tap holds its chord this long */
#define QUIET_MS 500          /* ignore slot "taps" this long after create/state load (host restoring values) */
#define NUM_IDS (128 + NUM_SLOTS)   /* input notes, then one id per screen slot */
#define ECHO_MS 250           /* our own note coming back this soon on the keys' own channel is an echo, not a key (see midi()) */
#define LATE_MS 2000          /* on any other channel, this late still: MPC under load returned echoes after 400 ms and more */
#define LIM_CEIL 0.89f        /* the preview synth's limiter: peaks held at -1 dBFS */
#define LIM_RELEASE (1.0f / (0.12f * SR))
#define OUTQ_N 256            /* note-offs (and zero CCs) ALSA refused, to send again at the next block */
/* controls passed through to the port (and their echoes counted, as notes are): the mod wheel, the sustain pedal, channel
 * pressure, pitch bend (counted by its top 7 bits), and the all sound / all notes off ALL OFF sends */
enum { CK_MOD, CK_PEDAL, CK_PRESS, CK_BEND, CK_SOUND_OFF, CK_NOTES_OFF, CK_N };
#define MAX_OUT 32            /* notes one held chord can send (a harp runs a chord up four octaves) */
/* PERFORM: how a held chord plays. CHORD = all together (spread by STRUM), SLOP = each note late by a random
 * part of STRUM, ARP = one note at a time at RATE, HARP = up four octaves at a quarter of RATE, PATTERN = the
 * whole chord on the hits of a 16-step pattern at RATE. */
enum { PF_CHORD, PF_SLOP, PF_ARP_UP, PF_ARP_DOWN, PF_ARP_UPDOWN, PF_HARP, PF_PAT1, PF_PAT2, PF_PAT3, NUM_PERFORM };
static const char *const PATTERNS[3] = {"x..x..x...x.x...", "x.x.x.x.x.x.x.x.", "x..x..x.x..x..x."};
enum { NUM_RATES = 6 };
static const double RATE_BEATS[NUM_RATES] = {1.0, 0.5, 1.0 / 3, 0.25, 1.0 / 6, 0.125};   /* 1/4 1/8 1/8T 1/16 1/16T 1/32 */
/* the panic, input-reset, re-chord and transport-stop taps share the slot tap mask above the slots */
enum { TAP_STOP = 28, TAP_RECHORD = 29, TAP_RESET = 30, TAP_PANIC = 31 };
/* ARP, HARP and PATTERN run on one step clock per instance (seq_clock()): on the host's song position while MPC
 * plays, free-running otherwise. A new chord's first step waits for the grid line if it is this close (beats, a
 * 1/32 note; at most half a step), else it plays at once as the step under way and the rest follow the grid. */
#define SNAP_BEATS 0.125
#define IS_SEQ(pf) ((pf) >= PF_ARP_UP)   /* ARP, HARP, PATTERN: stepped by the clock, one chord at a time */
#define RECHORD_MS 40         /* a chord button let go re-chords the roots still held this much later (a roll-off changes nothing) */
/* how an input note's note-on was handled, so its note-off goes the same way whatever the settings are by then */
enum { RT_NONE, RT_CHORD, RT_THRU, RT_BUTTON = 16 };   /* RT_BUTTON + b: chord button pad b (0-7) */

enum {
    P_KEY, P_SCALE, P_SOURCE, P_SET, P_EXT, P_VOICING, P_INVERSION, P_OCTAVE, P_VOICE_LEAD, P_BASS,
    P_STRUM, P_STRUM_DIR, P_VEL_MODE, P_VELOCITY, P_INPUT, P_PAD_BASE, P_CHANNEL,
    P_KEY_MAP, P_SPLIT, P_SPLIT_NOTE, P_SOUND, P_LEVEL,
    P_CTYPE, P_X6, P_XM7, P_XMAJ7, P_X9, P_PAD_BTNS, P_LATCH, P_VDIAL, P_PERFORM, P_RATE, P_BASS_CH,
    P_EDIT, P_CROOT, P_CQUAL = P_CROOT + NUM_SLOTS,   /* CUSTOM: root and quality per slot */
    P_LAST_SRC = P_CQUAL + NUM_SLOTS,   /* hidden: SCALE or SET, whichever showed last (what COPY takes into CUSTOM) */
    P_ONE_CHORD, P_SOUND_AUTO,
    P_PADN,   /* hidden: the note each of the 16 pads sends, set by LEARN (PAD_UNSET: chromatic from PAD 1 NOTE) */
    NUM_P = P_PADN + 2 * NUM_SLOTS
};
static const struct { const char *key; int min, max, def; } PDEF[NUM_P] = {
    {"key", 0, 11, 0}, {"scale", 0, NUM_SCALES - 1, SCALE_MAJOR}, {"source", 0, 2, 0},
    {"set", 0, 255, 0}, {"extension", 0, NUM_EXTS - 1, EXT_7TH}, {"voicing", 0, NUM_VOICINGS - 1, VOICE_CLOSE},
    {"inversion", 0, 3, 0}, {"octave", 0, 4, 2}, {"voice_lead", 0, 1, 1}, {"bass", 0, 1, 0},
    {"strum", 0, 100, 0}, {"strum_dir", 0, 1, 0}, {"vel_mode", 0, 1, 0}, {"velocity", 1, 127, 100},
    {"input", 0, 3, 3}, {"pad_base", 0, 120, 36}, {"channel", 1, 16, 2},
    {"key_map", 0, 2, 0}, {"split", 0, 1, 0}, {"split_note", 0, 127, 60},
    {"sound", 0, 1, 1}, {"synth_level", 0, 100, 70},
    {"chord_type", 0, NUM_BTYPES - 1, BT_AUTO}, {"ext_6", 0, 1, 0}, {"ext_m7", 0, 1, 0}, {"ext_maj7", 0, 1, 0},
    {"ext_9", 0, 1, 0}, {"pad_buttons", 0, 1, 1}, {"latch", 0, 1, 0}, {"voice_dial", -12, 12, 0},
    {"perform", 0, NUM_PERFORM - 1, PF_CHORD}, {"rate", 0, NUM_RATES - 1, 3}, {"bass_ch", 0, 16, 0},
    {"edit", 0, NUM_SLOTS - 1, 0},   /* the slot the ROOT / CHORD steppers edit (a tile tap picks it) */
    {"cust_root_1", 0, 11, 0}, {"cust_root_2", 0, 11, 0}, {"cust_root_3", 0, 11, 0}, {"cust_root_4", 0, 11, 0},
    {"cust_root_5", 0, 11, 0}, {"cust_root_6", 0, 11, 0}, {"cust_root_7", 0, 11, 0}, {"cust_root_8", 0, 11, 0},
    {"cust_qual_1", 0, 127, 0}, {"cust_qual_2", 0, 127, 0}, {"cust_qual_3", 0, 127, 0}, {"cust_qual_4", 0, 127, 0},
    {"cust_qual_5", 0, 127, 0}, {"cust_qual_6", 0, 127, 0}, {"cust_qual_7", 0, 127, 0}, {"cust_qual_8", 0, 127, 0},
    {"last_src", 0, 1, 0},   /* not in params.json: saved in the state only, so COPY after a reload takes the same chords */
    /* ONE CHORD: a new chord ends the others held, and letting it go brings back the newest still held. PREVIEW AUTO:
     * the preview synth goes quiet once Chordsmith's notes come back into its track (the port is routed in MPC).
     * ONE CHORD defaults on, PREVIEW AUTO off (opt in: a track listening to all inputs hears the port and would
     * mute the synth at once). A project saved before they existed loads with them off (load_state), as it played. */
    {"one_chord", 0, 1, 1}, {"sound_auto", 0, 1, 0},
    {"pad_note_1", 0, 128, 128}, {"pad_note_2", 0, 128, 128}, {"pad_note_3", 0, 128, 128}, {"pad_note_4", 0, 128, 128},
    {"pad_note_5", 0, 128, 128}, {"pad_note_6", 0, 128, 128}, {"pad_note_7", 0, 128, 128}, {"pad_note_8", 0, 128, 128},
    {"pad_note_9", 0, 128, 128}, {"pad_note_10", 0, 128, 128}, {"pad_note_11", 0, 128, 128}, {"pad_note_12", 0, 128, 128},
    {"pad_note_13", 0, 128, 128}, {"pad_note_14", 0, 128, 128}, {"pad_note_15", 0, 128, 128}, {"pad_note_16", 0, 128, 128},
};
enum { PAD_UNSET = 128, LEARN_MS = 3000 };
/* params added after a release: the value a saved state without them gets, so an old project plays as it did */
static const struct { int p; int legacy; } ADDED[] = {{P_ONE_CHORD, 0}, {P_SOUND_AUTO, 0}};
enum { SRC_SCALE, SRC_SET, SRC_CUSTOM };
enum { TRAIL_N = 8, TRAIL_LEN = 12 };
enum { IN_PADS, IN_KEYS, IN_BUTTONS, IN_PADS_KEYS };   /* PADS+KEYS: the pad range plays pads, other notes keys */
enum { MAP_WHITE, MAP_SCALE, MAP_WHITE8 };   /* WHITE 1-8: as WHITE KEYS, but C4 (72) plays chord 8 */

typedef struct {
    int active, slot, vel, n;
    int note[MAX_OUT];
    unsigned char ch[MAX_OUT];   /* channel each note goes out on (the bass may have its own) */
    long due[MAX_OUT];        /* frame each note-on goes out (strum, slop, harp) */
    unsigned sent;            /* bit i: note i is sounding */
    long release_at;          /* screen taps only; 0 = held until note-off */
    int latched;              /* key let go with LATCH on: sounds until the next chord */
    int perform, step;        /* PF_*; ARP/HARP: steps played so far (the arp note sounding is step - 1) */
    int kick;                 /* ARP/HARP/PATTERN: play step kick_k at the next render (a press off the grid) */
    long kick_k;
    double min_beat;          /* ARP/HARP/PATTERN: grid steps before this beat are not played (the kick took it) */
    long clk_frame;           /* ARP/HARP/PATTERN: the pos_frame of the song position kick_k and min_beat were read from */
    int root_kind, root;      /* button chords: 1 = key (root = the note), 2 = pad (root = slot), for re-chording */
    unsigned gen;             /* button chords: the inst_t btn_gen it was built with */
    chord_t bchord;           /* button chords: the chord it plays and its octave shift (a latched one's re-press */
    int bshift;               /* stops it only if it would play the same chord) */
} held_t;

typedef struct {
    int p[NUM_P];
    atomic_uint taps;         /* bit i: slot i tapped on screen */
    long now, quiet_until;
    held_t held[NUM_IDS];
    unsigned char ref[16][128];
    voicing_t prev;
    char text[2][96];
    atomic_int text_idx;
    int port_ok;
    signed char thru_ch[128];    /* keys above the split: channel a passed-through note went out on, -1 = not held */
    /* echo filter, per channel and note: how many note-ons / note-offs we sent that may still come back,
     * and when the last of each went out (see midi()) */
    unsigned char pend_on[16][128], pend_off[16][128];
    long on_at[16][128], off_at[16][128];
    synth_t synth;
    float mix[256];
    float lim;                   /* the preview synth's limiter gain (render()) */
    /* button chords: pad buttons held (audio thread) */
    unsigned btn_types;          /* bit t: type button t (BT_DIM..BT_SUS) held */
    int btn_last;                /* the type button pressed last that is still held, 0 = none */
    int btn_ext;                 /* BX_* bits of the extension pads held */
    unsigned btn_gen;            /* bumped on every change of the buttons held: a held chord with an older gen is stale */
    long rechord_at;             /* frame a button let go re-chords the stale held roots, 0 = none pending */
    unsigned char route[128];    /* RT_*: how each input note still down was routed */
    char qbuf[32];               /* name of a button chord the quality table lacks */
    float bpm;                   /* host tempo, for arp/pattern/harp rates */
    /* the song position (song_pos(), once per host block): ppq at frame pos_frame, the tempo, transport playing */
    double pos_ppq, pos_bpm;
    long pos_frame;
    int pos_play;
    /* the step clock: seq_hw = the beat every ARP/HARP/PATTERN step before which has been played (a high-water
     * mark on the song position while playing; the free-running clock itself otherwise) */
    double seq_hw;
    int clk_host;                /* the last render ran on the song position */
    int seq_id;                  /* the id whose chord the clock steps, -1 = none */
    long seq_until;              /* frame the last stepped chord ended (a new one then takes over its phase) */
    long last_step_at;           /* frame the last step was played */
    long last_k;                 /* the clock's step number of that step (a pattern's place: k mod 16) */
    long tempo_at;               /* frame the host tempo last changed (its song position may step back for a while) */
    int seq_wrap;                /* the song position just jumped back (a loop): don't play the loop start twice */
    unsigned rng;
    int in_ch;                   /* channel the last key/pad came in on */
    int echo_seen;               /* our port's notes come back (it is enabled as a track input) */
    char trail[TRAIL_N][TRAIL_LEN];   /* the last chords played, oldest first (the PLAYED line shows them newest first) */
    int trail_n;
    int echo_clash;              /* our port echoed back on the keys' own channel (that channel, 1-16; 0 = none): MPC merges those notes */
    int routed;                  /* our notes have come back once (the port is on in MPC): PREVIEW AUTO mutes the synth.
                                  * Unlike echo_seen, ALL NOTES OFF keeps it, so the synth doesn't come back after a panic */
    /* ONE CHORD: the order input notes were pressed in and their velocity, to fall back to the newest still held */
    unsigned press_n, press_at[128];
    unsigned char in_vel[128];
    atomic_int learn;            /* PAD 1 NOTE LEARN pressed: the next note-on sets PAD 1 NOTE */
    /* controls sent: echoes to swallow per channel, kind and value, and when the last went out */
    unsigned char ctl_pend[16][CK_N][128];
    long ctl_at[16][CK_N];
    /* note-offs (kind 0) and zero-value CCs (kind 1, n = controller) the port refused (its reader's queue full):
     * sent again, in order, at the start of the next block */
    struct { unsigned char kind, ch, n; } outq[OUTQ_N];
    int outq_n;
    unsigned out_drops;          /* notes lost on the port since the last ALL OFF (status line) */
    unsigned used_ch;            /* bit ch: a note or control went out on it since the last all-off burst */
    int out_dirty;               /* something went out since the last all-off burst */
    float fade;                  /* the preview synth's output gain: ramps to 0 over one block when it is switched off */
    int learned;                 /* PAD 1 NOTE was set by a learn: tell the host (mpc_engine_changed) */
    atomic_int learning;         /* LEARN in progress (set on the audio thread, read by set_param) */
    int learn_k;                 /* pads learned so far */
    long burst_at, loop_until;   /* the loop breaker (midi()): note-ons counted per BURST_MS, ignored until loop_until */
    int burst_n, burst_run;
    long learn_at;               /* when the last pad was learned: LEARN_MS later it ends with what it has */
    unsigned char learn_n[2 * NUM_SLOTS];
} inst_t;

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* slot 8 in scale mode is the tonic an octave up (a full I..vii + I on the pads): the chord here is the tonic, and
 * play() raises it an octave after voicing, so voice leading can't pull it back down onto pad 1 */
static void source_chord(const inst_t *s, int src, int slot, chord_t *c) {
    if (src == SRC_CUSTOM) {
        chord_from_quality(s->p[P_CROOT + slot], s->p[P_CQUAL + slot], c);
        c->spell = root_spelling(s->p[P_KEY], SCALE_MAJOR, c->root);   /* Bb, Eb in C; F# as #iv */
    } else if (src == SRC_SET) set_chord(s->p[P_KEY], clampi(s->p[P_SET], 0, NUM_CHORD_SETS - 1), slot, c);
    else diatonic_chord(s->p[P_KEY], s->p[P_SCALE], slot < 7 ? slot : 0, s->p[P_EXT], c);
}

static void slot_chord(const inst_t *s, int slot, chord_t *c) { source_chord(s, s->p[P_SOURCE], slot, c); }

/* the scale CHORDS FROM is in: SCALE's, a set's own mode (Minor Pop is minor), CUSTOM none (-1) */
static int source_mode(const inst_t *s) {
    if (s->p[P_SOURCE] == SRC_SCALE) return s->p[P_SCALE];
    if (s->p[P_SOURCE] == SRC_SET) return CHORD_SETS[clampi(s->p[P_SET], 0, NUM_CHORD_SETS - 1)].mode;
    return -1;
}

static int flats(const inst_t *s) { int m = source_mode(s); return key_uses_flats(s->p[P_KEY], m < 0 ? SCALE_MAJOR : m); }

/* a note's octave as MPC numbers it: 36 = C1 (pad 1), 60 = C3, 0 = C-2 */
static int mpc_octave(int note) { return note / 12 - 2; }

/* "C1", "Eb3": a MIDI note named in MPC's octave numbering, spelled for the key */
static int note_name(const inst_t *s, int note, char *buf, int len) {
    return snprintf(buf, len, "%s%d", pc_name(note % 12, flats(s)), mpc_octave(note));
}

#define ECHO_FRAMES ((long)ECHO_MS * SR / 1000)

#ifdef CS_MIDILOG   /* diagnostic build only: every MIDI event in and out, routes and settings, to /tmp/chordsmith-midi.log */
#include <pthread.h>
#include <unistd.h>
typedef struct { long t; unsigned inst; char k; unsigned char a, b, c; } lg_t;
static lg_t lg_ring[8192];
static atomic_uint lg_w;
static unsigned lg_r;
static pthread_mutex_t lg_mx = PTHREAD_MUTEX_INITIALIZER;
static FILE *lg_f;
static void lg(const void *inst, long t, char k, int a, int b, int c) {
    unsigned w = atomic_fetch_add(&lg_w, 1);
    lg_t *e = &lg_ring[w & 8191];
    e->t = t; e->inst = (unsigned)((uintptr_t)inst >> 4) & 0xffff; e->k = k; e->a = (unsigned char)a; e->b = (unsigned char)b; e->c = (unsigned char)c;
}
static void *lg_thread(void *u) {
    (void)u;
    for (;;) {
        usleep(100000);
        unsigned w = atomic_load(&lg_w);
        pthread_mutex_lock(&lg_mx);
        if (w - lg_r > 8192) { fprintf(lg_f, "!! lost %u\n", w - lg_r - 8192); lg_r = w - 8192; }
        for (; lg_r != w; lg_r++) { lg_t *e = &lg_ring[lg_r & 8191];
            fprintf(lg_f, "%9.3f %04x %c %3d %3d %3d\n", e->t / 44100.0, e->inst, e->k, e->a, e->b, e->c); }
        fflush(lg_f);
        pthread_mutex_unlock(&lg_mx);
    }
    return NULL;
}
static void lg_start(void) {
    lg_f = fopen("/tmp/chordsmith-midi.log", "a");
    if (!lg_f) return;
    fprintf(lg_f, "=== start (t inst kind: I in status/note/vel, O out ch/note/vel, E echo swallowed, R route note/route)\n");
    pthread_t th; pthread_create(&th, NULL, lg_thread, NULL); pthread_detach(th);
}
static pthread_once_t lg_once = PTHREAD_ONCE_INIT;
static void lg_param(const void *inst, const char *key, const char *val) {
    if (!lg_f || !strcmp(key, "state")) return;
    pthread_mutex_lock(&lg_mx); fprintf(lg_f, "          %04x P %s=%s\n", (unsigned)((uintptr_t)inst >> 4) & 0xffff, key, val); pthread_mutex_unlock(&lg_mx);
}
#define LG(...) lg(__VA_ARGS__)
#else
#define LG(...) ((void)0)
#endif
#define BURST_FRAMES ((long)100 * SR / 1000)   /* the loop breaker's window: 100 ms */
#define BURST_MAX 16                           /* note-ons in it, BURST_RUN windows in a row: no one plays that */
#define BURST_RUN 3
#define LATE_FRAMES ((long)LATE_MS * SR / 1000)

static int retryable(int r) { return r == -EAGAIN || r == -ENOMEM; }

/* a note went out: the echo filter counts it */
static void sent_note(inst_t *s, int ch, int n, int vel) {
    unsigned char *pend = vel ? s->pend_on[ch] : s->pend_off[ch];
    long *at = vel ? s->on_at[ch] : s->off_at[ch];
    if (s->now - at[n] > LATE_FRAMES) pend[n] = 0;   /* the earlier ones never came back (port not enabled) */
    if (pend[n] < 255) pend[n]++;
    at[n] = s->now;
}

static void sent_ctl(inst_t *s, int ch, int kind, int bin) {
    if (s->now - s->ctl_at[ch][kind] > LATE_FRAMES) memset(s->ctl_pend[ch][kind], 0, 128);
    if (s->ctl_pend[ch][kind][bin] < 255) s->ctl_pend[ch][kind][bin]++;
    s->ctl_at[ch][kind] = s->now;
}

static int kind_of_cc(int cc) { return cc == 1 ? CK_MOD : cc == 64 ? CK_PEDAL : cc == 120 ? CK_SOUND_OFF : CK_NOTES_OFF; }

static void queue_out(inst_t *s, int kind, int ch, int n) {
    if (s->outq_n == OUTQ_N) { if (!kind) s->out_drops++; return; }
    s->outq[s->outq_n].kind = (unsigned char)kind;
    s->outq[s->outq_n].ch = (unsigned char)ch;
    s->outq[s->outq_n].n = (unsigned char)n;
    s->outq_n++;
}

/* send again what the port refused, oldest first, up to the first refusal (one try per block while it stays full) */
static void retry_out(inst_t *s) {
    int k = 0, w = 0;
    for (; k < s->outq_n; k++) {
        int ch = s->outq[k].ch, n = s->outq[k].n;
        int r = s->outq[k].kind ? seq_out_ctl(ch, SEQ_CTL_CC, n, 0) : seq_out_note(ch, n, 0);
        if (r < 0 && retryable(r)) break;
        if (r < 0) { if (!s->outq[k].kind) s->out_drops++; continue; }
        if (s->outq[k].kind) sent_ctl(s, ch, kind_of_cc(n), 0);
        else sent_note(s, ch, n, 0);
    }
    for (; k < s->outq_n; k++) s->outq[w++] = s->outq[k];
    s->outq_n = w;
}

/* every note out goes through here, so the echo filter knows what may come back. A note-off the port refuses
 * is queued and sent at the next block (a lost off hangs the note on the instrument); a refused note-on is lost.
 * A refused note is still counted for the echo filter: with more than one reader on the port the kernel returns the
 * first reader's error but still delivers to the others, so MPC may get it and echo it back (let through, that echo
 * plays as a key and starts the feedback pile-up). A count with no echo expires after LATE_MS. */
static void send(inst_t *s, int ch, int n, int vel) {
    s->used_ch |= 1u << ch;
    s->out_dirty = 1;
    if (vel && s->outq_n) {   /* an off still queued for this note must not come after the new on and end it */
        retry_out(s);
        int w = 0;
        for (int k = 0; k < s->outq_n; k++)
            if (s->outq[k].kind || s->outq[k].ch != ch || s->outq[k].n != n) s->outq[w++] = s->outq[k];
        s->outq_n = w;
    }
    int r = seq_out_note(ch, n, vel);
    LG(s, s->now, 'O', ch + 1, n, vel);
    sent_note(s, ch, n, vel);
    if (r >= 0) return;
    if (!vel && retryable(r)) queue_out(s, 0, ch, n);
    else s->out_drops++;
}

/* a control out (CC: param = controller; BEND: value -8192..8191; PRESSURE). A refused zero CC (pedal up, all off)
 * is queued as a note-off is: a lost pedal up hangs every note under it. */
static void send_ctl(inst_t *s, int ch, int type, int param, int value) {
    int kind = type == SEQ_CTL_BEND ? CK_BEND : type == SEQ_CTL_PRESSURE ? CK_PRESS : kind_of_cc(param);
    s->used_ch |= 1u << ch;
    s->out_dirty = 1;
    int r = seq_out_ctl(ch, type, param, value);
    if (r >= 0) sent_ctl(s, ch, kind, type == SEQ_CTL_BEND ? (value + 8192) >> 7 : value);
    else if (type == SEQ_CTL_CC && !value && retryable(r)) queue_out(s, 1, ch, param);
}

/* a control coming in that is our own coming back (the port is a track input): swallow it, once per one sent, as
 * notes are (see echoed()). Otherwise a pedal or wheel would be sent again on every round trip. */
static int ctl_echoed(inst_t *s, int ch, int kind, int bin) {
    unsigned char *pend = &s->ctl_pend[ch][kind][bin];
    if (!*pend || s->now - s->ctl_at[ch][kind] > (ch == s->in_ch ? ECHO_FRAMES : LATE_FRAMES)) return 0;
    (*pend)--;
    return 1;
}

/* an incoming note that is our own coming back (same channel and note, moments later): swallow it, once per
 * note we sent. The channel keeps a key played on another one from being taken for an echo. How late an echo
 * can be: on a channel the keys don't use, up to LATE_MS, since nothing else arrives there (a late echo let
 * through played as a key: a quick tap's echoes came back after its release, each started a chord, and those
 * echoed again, a pile of chords that clipped and stalled MPC); on the keys' own channel only ECHO_MS, so a key
 * repeating a note we just sent is not held back long. */
static int echoed(inst_t *s, int ch, int n, int on) {
    unsigned char *pend = on ? s->pend_on[ch] : s->pend_off[ch];
    long *at = on ? s->on_at[ch] : s->off_at[ch];
    if (!pend[n] || s->now - at[n] > (ch == s->in_ch ? ECHO_FRAMES : LATE_FRAMES)) return 0;
    /* on the keys' own channel (MIDI OUT set to it) a key and an echo look alike: there an echoed on must
     * still be sounding, and a held key let go is a key whatever we sent */
    if (ch == s->in_ch && (on ? !s->ref[ch][n] : s->held[n].active)) return 0;
    pend[n]--;
    s->echo_seen = s->routed = 1;
    return 1;
}

/* MIDI OUT on the keys' channel, with a chord that holds the key's own note: on the device the echo of that
 * note never arrives (MPC merges it with the held key) and neither does the key's note-off, so the chord
 * hangs. Once the chord's other echoes are back and that one is still missing, say so on screen. */
static void check_clash(inst_t *s) {
    if (s->echo_clash || !s->echo_seen) return;
    int ch = s->in_ch;
    for (int n = 0; n < 128; n++)
        if (s->pend_on[ch][n] && s->ref[ch][n] && s->held[n].active && !s->held[n].release_at &&
            s->now - s->on_at[ch][n] > ECHO_FRAMES) { s->echo_clash = ch + 1; return; }
}

/* the preview synth plays: PREVIEW SYNTH on, and not muted by PREVIEW AUTO once the port is routed */
static int synth_on(const inst_t *s) { return s->p[P_SOUND] && !(s->p[P_SOUND_AUTO] && s->routed); }

static void note_on(inst_t *s, int ch, int n, int vel) {
    if (s->ref[ch][n]) send(s, ch, n, 0);   /* retrigger a note two chords share */
    if (s->ref[ch][n] < 255) s->ref[ch][n]++;
    send(s, ch, n, vel);
    if (synth_on(s)) synth_note(&s->synth, ch, n, vel);
}

static void note_off(inst_t *s, int ch, int n) {
    if (s->ref[ch][n] && --s->ref[ch][n] == 0) {
        send(s, ch, n, 0);
        synth_note(&s->synth, ch, n, 0);
    }
}

static void release(inst_t *s, int id) {
    held_t *h = &s->held[id];
    if (!h->active) return;
    for (int i = 0; i < h->n; i++)
        if (h->sent & (1u << i)) note_off(s, h->ch[i], h->note[i]);
    h->active = 0;
    h->latched = 0;
    if (id == s->seq_id) { s->seq_id = -1; s->seq_until = s->now; }
}

/* fl: spelling, -1 = the key's */
static void set_text(inst_t *s, const chord_t *c, const voicing_t *v, int fl) {
    int w = 1 - atomic_load(&s->text_idx), len;
    if (fl < 0) fl = flats(s);
    char *t = s->text[w];
    chord_name(c, fl, t, sizeof s->text[0]);
    len = (int)strlen(t);
    for (int i = 0; i < v->n && len < (int)sizeof s->text[0] - 8; i++)
        len += snprintf(t + len, sizeof s->text[0] - len, "%s%s%d", i ? " " : "  ",
                        chord_note_name(c, fl, v->note[i] % 12), mpc_octave(v->note[i]));
    atomic_store(&s->text_idx, w);
    /* the PLAYED line: the chord joins the trail unless it is the one there already (a re-chord, a repeat) */
    char nm[TRAIL_LEN];
    chord_name(c, fl, nm, sizeof nm);
    if (s->trail_n && !strcmp(s->trail[s->trail_n - 1], nm)) return;
    if (s->trail_n == TRAIL_N) { memmove(s->trail[0], s->trail[1], (TRAIL_N - 1) * TRAIL_LEN); s->trail_n--; }
    memcpy(s->trail[s->trail_n++], nm, TRAIL_LEN);
}

/* CUSTOM: take the chords SCALE or SET last showed, as a starting point to edit */
static void copy_chords(inst_t *s) {
    for (int i = 0; i < NUM_SLOTS; i++) {
        chord_t c;
        source_chord(s, s->p[P_LAST_SRC], i, &c);
        if (c.n <= 0) continue;   /* a set shorter than eight */
        int q = quality_of(&c);
        if (q < 0) q = quality_index(c.n >= 3 && c.iv[1] == 3 ? "m" : "");   /* no name: its triad, never a stale slot */
        s->p[P_CROOT + i] = c.root;
        s->p[P_CQUAL + i] = q;
    }
    int w = 1 - atomic_load(&s->text_idx);
    if (s->p[P_LAST_SRC] == SRC_SET) snprintf(s->text[w], sizeof s->text[0], "COPIED: %s", CHORD_SETS[clampi(s->p[P_SET], 0, NUM_CHORD_SETS - 1)].name);
    else snprintf(s->text[w], sizeof s->text[0], "COPIED: %s %s", pc_name(s->p[P_KEY], key_uses_flats(s->p[P_KEY], s->p[P_SCALE])),
                  SCALE_NAMES[s->p[P_SCALE]]);
    atomic_store(&s->text_idx, w);
}

static unsigned rnd(inst_t *s) { s->rng ^= s->rng << 13; s->rng ^= s->rng >> 17; s->rng ^= s->rng << 5; return s->rng; }

static void sort_notes(int *n, int count) {
    for (int i = 1; i < count; i++)
        for (int j = i; j > 0 && n[j] < n[j - 1]; j--) { int t = n[j]; n[j] = n[j - 1]; n[j - 1] = t; }
}

/* a note the dial moved onto one already there (a power chord's root onto its octave) is played once */
static void dedup_notes(voicing_t *v) {
    int n = 0;
    for (int i = 0; i < v->n; i++)
        if (!n || v->note[n - 1] != v->note[i]) v->note[n++] = v->note[i];
    v->n = n;
}

/* VOICING dial: each step up moves the lowest chord note up an octave, each step down the highest down one,
 * so turning it walks the chord through its inversions (the bass note stays put) */
static void dial(voicing_t *v, int steps, int bass) {
    int lo = bass && v->n > 1 ? 1 : 0;
    for (; steps > 0; steps--) {
        if (v->note[lo] + 12 > 127) break;
        v->note[lo] += 12;
        sort_notes(v->note + lo, v->n - lo);
        dedup_notes(v);
    }
    for (; steps < 0; steps++) {
        int top = v->n - 1;
        if (v->note[top] - 12 < 0 || (lo && v->note[top] - 12 <= v->note[0])) break;
        v->note[top] -= 12;
        sort_notes(v->note + lo, v->n - lo);
        dedup_notes(v);
    }
}

/* ---- the step clock ----
 * One per instance, in beats, kept as a double so it never drifts. While MPC plays and song_pos() gives a valid
 * position, a render's span is the song position extrapolated from the last song_pos() (called once per host block,
 * before that block's renders); otherwise it is a free-running count at the tempo. RATE and the tempo are read on
 * every render, so turning RATE or changing the tempo moves the next step at once. */
static double free_bpm(const inst_t *s) { return s->bpm >= 20 && s->bpm <= 400 ? s->bpm : 120; }

static int clock_host(const inst_t *s) {
    return s->pos_play && s->pos_ppq > -0.5 && s->pos_bpm > 0 && s->now - s->pos_frame < SR;
}

/* the song position at frame s->now (valid when clock_host()) */
static double host_beat(const inst_t *s) { return s->pos_ppq + (double)(s->now - s->pos_frame) * s->pos_bpm / (60.0 * SR); }

/* the song position at b has jumped away from the clock (a loop wrap, a locate), rather than stepped back a little
 * after a tempo change: more than a beat either way, or back by more than JUMP_BEATS (far past MPC's jitter) when the
 * tempo has not changed for two beats. A loop of a beat or less wraps back by less than a beat: that is the case the
 * tempo rule tells apart (docs/MIDI_TIMING.md: a tempo change moves ppq back ~0.07 beat, more on fast changes). */
#define JUMP_BEATS 0.05
static int clock_jumped(const inst_t *s, double b) {
    double d = b - s->seq_hw;
    if (fabs(d) > 1.0) return 1;
    return d < -JUMP_BEATS && (double)(s->now - s->tempo_at) > 2 * 60.0 * SR / s->pos_bpm;
}

/* the clock's beat now: what a chord pressed now lines up against */
static double clock_now(const inst_t *s) {
    if (!clock_host(s)) return s->seq_hw;
    double b = host_beat(s);
    return s->clk_host && b < s->seq_hw && !clock_jumped(s, b) ? s->seq_hw : b;   /* a tempo change steps ppq back */
}

/* beats per step of a stepped perform mode at the RATE set now (HARP: four notes a step) */
static double step_beats(const inst_t *s, int perform) {
    double b = RATE_BEATS[clampi(s->p[P_RATE], 0, NUM_RATES - 1)];
    return perform == PF_HARP ? b / 4 : b;
}

/* LATCH: a new chord ends the latched one */
static void release_latched(inst_t *s, int except) {
    for (int id = 0; id < NUM_IDS; id++)
        if (id != except && s->held[id].active && s->held[id].latched) release(s, id);
}

/* the notes a held chord sends, in order, and the channel each goes out on */
typedef struct { int n; int note[MAX_OUT]; unsigned char ch[MAX_OUT]; } notes_t;

/* voice c (VOICING, INVERSION, OCTAVE, VOICE LEAD, BASS, the dial) and lay it out as the notes to send:
 * shift: octaves added after voicing (upper pad rows, keys); perform: HARP runs it up four octaves.
 * v gets the voicing, for the text. */
static void build_voicing(inst_t *s, const chord_t *c, int shift, int perform, voicing_t *v, notes_t *out) {
    voice_opts_t o = {s->p[P_VOICING], s->p[P_INVERSION], s->p[P_OCTAVE] - 2, s->p[P_BASS], s->p[P_VOICE_LEAD]};
    voice_chord(c, &o, &s->prev, v);
    s->prev = *v;
    dial(v, s->p[P_VDIAL], s->p[P_BASS]);
    int ch = clampi(s->p[P_CHANNEL], 1, 16) - 1, bass_ch = s->p[P_BASS_CH] ? s->p[P_BASS_CH] - 1 : ch;
    int octaves = perform == PF_HARP ? 4 : 1;
    out->n = 0;
    for (int o8 = 0; o8 < octaves; o8++)
        for (int i = 0; i < v->n && out->n < MAX_OUT; i++) {
            if (o8 && s->p[P_BASS] && i == 0 && v->n > 1) continue;   /* the harp runs the chord, not the bass */
            int n = v->note[i] + 12 * (shift + o8);
            if (n < 0 || n > 127) continue;
            out->ch[out->n] = (unsigned char)(s->p[P_BASS] && i == 0 && v->n > 1 ? bass_ch : ch);
            out->note[out->n++] = n;
        }
}

/* ARP/HARP/PATTERN: a new chord takes over the step clock. One stepped chord per instance: the one running is let
 * go (its key's note-off then finds nothing to end). Its first step: on the next grid line if that is within
 * SNAP_BEATS, else at once as the step under way (a press on a grid line is that step). With nothing to take over and no song position, the free clock
 * restarts at the press, so the figure starts there (a pattern on its first step). */
static void seq_start(inst_t *s, int id, held_t *h) {
    if (s->seq_id >= 0 && s->seq_id != id) release(s, s->seq_id);
    int takeover = s->seq_until == s->now;   /* a stepped chord sounded up to this very press (legato) */
    s->seq_id = id;
    h->min_beat = -1e18;
    h->clk_frame = s->pos_frame;
    if (!clock_host(s) && !takeover) { s->seq_hw = 0; return; }
    double L = step_beats(s, h->perform), b = clock_now(s), k0 = floor(b / L), next = (k0 + 1) * L;
    if (k0 * L < b - 1e-9 && next - b <= (SNAP_BEATS < L / 2 ? SNAP_BEATS : L / 2)) return;   /* just before a grid line: wait */
    h->kick = 1;   /* on a grid line, or well past one: that step now */
    h->kick_k = (long)k0;
    h->min_beat = (k0 + 0.5) * L;
}

/* a new chord on id (released already): its notes due from now (strum, slop), ARP/HARP/PATTERN from step 0 on the
 * step clock */
static void start_chord(inst_t *s, int id, int slot, const notes_t *nt, int vel, long release_at, int perform) {
    held_t *h = &s->held[id];
    int kind = h->root_kind, root = h->root;   /* kept across a re-chord */
    memset(h, 0, sizeof *h);
    h->active = 1;
    h->slot = slot;
    h->root_kind = kind;
    h->root = root;
    h->vel = s->p[P_VEL_MODE] == 1 ? s->p[P_VELOCITY] : clampi(vel, 1, 127);
    h->release_at = release_at;
    h->perform = perform;
    h->n = nt->n;
    memcpy(h->note, nt->note, sizeof h->note);
    memcpy(h->ch, nt->ch, sizeof h->ch);
    long gap = (long)s->p[P_STRUM] * SR / 1000;
    for (int i = 0; i < h->n; i++) {
        if (IS_SEQ(h->perform)) h->due[i] = s->now;   /* unused: the clock plays them */
        else if (h->perform == PF_SLOP) h->due[i] = s->now + (long)(rnd(s) % (unsigned)((gap ? gap : (long)40 * SR / 1000) + 1));
        else h->due[i] = s->now + gap * (s->p[P_STRUM_DIR] ? h->n - 1 - i : i);   /* strum: up = lowest note first */
    }
    if (IS_SEQ(h->perform)) seq_start(s, id, h);
}

/* id: the input note (or 128 + slot for a tap); slot: the screen tile to light (-1: none);
 * shift: octaves added after voicing (upper pad rows, keys); fl: spelling, -1 = the key's */
static void play_chord(inst_t *s, int id, int slot, const chord_t *c, int shift, int vel, long release_at, int fl) {
    release(s, id);
    if (c->n <= 0) return;
    int perform = clampi(s->p[P_PERFORM], 0, NUM_PERFORM - 1);
    voicing_t v;
    notes_t nt;
    build_voicing(s, c, shift, perform, &v, &nt);
    set_text(s, c, &v, fl);
    start_chord(s, id, slot, &nt, vel, release_at, perform);
}

/* ARP: the note index step k plays */
static int arp_index(const held_t *h, int step) {
    int len = h->perform == PF_ARP_UPDOWN && h->n > 2 ? 2 * h->n - 2 : h->n, k = step % len;
    return h->perform == PF_ARP_DOWN ? h->n - 1 - k : k < h->n ? k : 2 * h->n - 2 - k;
}

/* a sounding chord changes notes (a re-chord): only what changed is sent. A note in both stays as it is
 * (sounding or still due); a note gone is let go if it sounds; a new note is due now (or when the strum/harp
 * would have played that place), and with ARP/PATTERN it sounds at once only if the figure is sounding there.
 * The arp/pattern step, its timing and the velocity are kept, so the figure goes on in time. */
static void retune(inst_t *s, held_t *h, const notes_t *nt) {
    int on = h->n, onote[MAX_OUT];
    unsigned char och[MAX_OUT];
    long odue[MAX_OUT];
    unsigned osent = h->sent, used = 0, sent = 0, added = 0;
    memcpy(onote, h->note, sizeof onote);
    memcpy(och, h->ch, sizeof och);
    memcpy(odue, h->due, sizeof odue);
    for (int j = 0; j < nt->n; j++) {
        int i = 0;
        while (i < on && ((used & (1u << i)) || onote[i] != nt->note[j] || och[i] != nt->ch[j])) i++;
        if (i < on) {
            used |= 1u << i;
            h->due[j] = odue[i];
            if (osent & (1u << i)) sent |= 1u << j;
        } else {
            added |= 1u << j;
            h->due[j] = j < on && odue[j] > s->now ? odue[j] : s->now;
        }
    }
    for (int i = 0; i < on; i++)
        if (!(used & (1u << i)) && (osent & (1u << i))) note_off(s, och[i], onote[i]);
    h->n = nt->n;
    memcpy(h->note, nt->note, sizeof h->note);
    memcpy(h->ch, nt->ch, sizeof h->ch);
    h->sent = sent;
    if (h->n <= 0) return;
    if (h->perform >= PF_PAT1) {   /* the pattern is on a hit: the new notes join it */
        if (osent)
            for (int j = 0; j < h->n; j++)
                if (added & (1u << j)) { note_on(s, h->ch[j], h->note[j], h->vel); h->sent |= 1u << j; }
    } else if (h->perform >= PF_ARP_UP && h->perform <= PF_ARP_UPDOWN) {   /* the arp note sounding went: its place's new note */
        if (osent && !sent && h->step > 0) {
            int i = arp_index(h, h->step - 1);
            note_on(s, h->ch[i], h->note[i], h->vel);
            h->sent = 1u << i;
        }
    } else if (h->perform == PF_HARP) {   /* a new note the harp has run past already sounds now; the rest in their turn */
        for (int j = 0; j < h->n && j < h->step; j++)
            if (added & (1u << j)) { note_on(s, h->ch[j], h->note[j], h->vel); h->sent |= 1u << j; }
    }
}

/* re-chord a sounding chord in place: nothing is sent if the notes come out the same */
static void rechord_diff(inst_t *s, int id, int slot, const chord_t *c, int shift, int fl) {
    held_t *h = &s->held[id];
    if (c->n <= 0) { release(s, id); return; }
    voicing_t v;
    notes_t nt;
    build_voicing(s, c, shift, h->perform, &v, &nt);
    h->slot = slot;
    if (nt.n == h->n && !memcmp(nt.note, h->note, nt.n * sizeof nt.note[0]) && !memcmp(nt.ch, h->ch, nt.n)) return;
    set_text(s, c, &v, fl);
    retune(s, h, &nt);
}

/* PATTERN: step k (the clock's step number) is a hit */
static int pat_hit(const held_t *h, long k) { return PATTERNS[h->perform - PF_PAT1][((k % 16) + 16) % 16] == 'x'; }

/* one step of the stepped chord; k: the clock's step number (song position / step length).
 * ARP: one note at a time, the last one sounding until the next, in order from the chord's first step.
 * HARP: the next note of the run joins (all sound until the chord ends).
 * PATTERN: the whole chord on each hit, off on the step after it unless that is a hit too; the pattern place is
 * k mod 16, so on the song position the pattern sits on the bar whenever the chord comes in. */
static void seq_step(inst_t *s, held_t *h, long k) {
    if (h->n <= 0) return;
    if (h->perform == PF_HARP) {
        if (h->step < h->n && !(h->sent & (1u << h->step))) { note_on(s, h->ch[h->step], h->note[h->step], h->vel); h->sent |= 1u << h->step; }
        if (h->step < h->n) h->step++;
        return;
    }
    if (h->perform >= PF_PAT1) {
        int hit = pat_hit(h, k);
        if (hit || h->sent)
            for (int j = 0; j < h->n; j++)
                if (h->sent & (1u << j)) note_off(s, h->ch[j], h->note[j]);
        h->sent = 0;
        if (hit)
            for (int j = 0; j < h->n; j++) { note_on(s, h->ch[j], h->note[j], h->vel); h->sent |= 1u << j; }
        h->step++;
        return;
    }
    int i = arp_index(h, h->step);
    for (int j = 0; j < h->n; j++)
        if (h->sent & (1u << j)) { note_off(s, h->ch[j], h->note[j]); h->sent &= ~(1u << j); }
    note_on(s, h->ch[i], h->note[i], h->vel);
    h->sent |= 1u << i;
    h->step++;
}

/* the stepped chord's steps whose grid line falls in [from, to) (beats) */
static void seq_run(inst_t *s, double from, double to) {
    if (s->seq_id < 0) return;
    held_t *h = &s->held[s->seq_id];
    if (!h->active || !IS_SEQ(h->perform)) return;
    if (h->kick) { h->kick = 0; seq_step(s, h, h->kick_k); s->last_step_at = s->now; s->last_k = h->kick_k; }
    double L = step_beats(s, h->perform), lo = from > h->min_beat ? from : h->min_beat;
    long k = (long)ceil(lo / L);
    while ((double)(k - 1) * L >= lo) k--;
    while ((double)k * L < lo) k++;
    double half = L * 30.0 * SR / (s->clk_host ? s->pos_bpm : free_bpm(s));   /* half a step, in frames */
    for (int guard = 0; (double)k * L < to && guard < 64 && h->active; k++, guard++) {
        /* the loop start, played before the wrap by this chord (the last block's look-ahead reached past the loop
         * end), but under the step number after the loop end. Not played twice; a pattern whose loop start is a hit
         * where that step was not plays the hit now (a block late), so every pass starts on the pattern's own place. */
        if (s->seq_wrap && h->step > 0 && s->now - s->last_step_at < half) {
            if (h->perform < PF_PAT1 || !pat_hit(h, k) || pat_hit(h, s->last_k)) continue;
        }
        seq_step(s, h, k);
        s->last_step_at = s->now;
        s->last_k = k;
    }
}

/* the clock re-anchored on a new song position: a press's first step and the steps it covered were placed on the
 * old one, so they no longer hold (a held or latched chord would wait for the old beat on every loop pass). A press
 * read from this very song position (pos_frame) keeps them. */
static void seq_reanchor(inst_t *s) {
    if (s->seq_id < 0) return;
    held_t *h = &s->held[s->seq_id];
    if (h->clk_frame == s->pos_frame) return;
    h->kick = 0;
    h->min_beat = -1e18;
}

/* a render's span on the clock: plays the steps in it and moves the clock on. While playing, steps are placed from the
 * song position a block ahead: a small step back (a tempo change) plays nothing twice, a jump (a loop, a locate;
 * clock_jumped()) or the transport starting re-anchors on the new position (docs/MIDI_TIMING.md). */
static void seq_clock(inst_t *s, int frames) {
    int host = clock_host(s);
    double b0, bpm = host ? s->pos_bpm : free_bpm(s);
    if (host) {
        b0 = host_beat(s);
        /* a jump: from a little before the new position, so a step right on it still plays through MPC's jitter
         * (to -0.0009 beat). Back (a loop) the last block's look-ahead may have played the loop start already, under
         * the step number after the loop end: the span then starts back at that step's instant on the new position,
         * and seq_run() skips the step there (a pattern plays it if it is a hit the old one was not). */
        if (!s->clk_host) { s->seq_hw = b0; seq_reanchor(s); }
        else if (clock_jumped(s, b0)) {
            s->seq_wrap = b0 < s->seq_hw;
            s->seq_hw = b0 - 0.002;
            if (s->seq_wrap && s->seq_id >= 0) {
                double ago = (double)(s->now - s->last_step_at) * bpm / (60.0 * SR);
                if (ago < step_beats(s, s->held[s->seq_id].perform) / 2) s->seq_hw -= ago;
            }
            seq_reanchor(s);
        }
    } else b0 = s->seq_hw;
    s->clk_host = host;
    double b1 = b0 + (double)frames * bpm / (60.0 * SR);
    if (b1 > s->seq_hw) { seq_run(s, s->seq_hw, b1); s->seq_hw = b1; }
    s->seq_wrap = 0;
}

static void play(inst_t *s, int id, int slot, int shift, int vel, long release_at) {
    chord_t c;
    s->held[id].root_kind = 0;
    slot_chord(s, slot, &c);
    if (s->p[P_SOURCE] == SRC_SCALE && slot == 7) shift++;   /* the tonic an octave up */
    play_chord(s, id, slot, &c, shift, vel, release_at, -1);
}

/* A keyboard key (INPUT = KEYS). White Keys: C..B play slots 1..7 of whatever is loaded, a black key the
 * white key to its left with more colour. Scale Notes: every key plays the chord built on it in KEY/SCALE
 * (borrowed chords off the scale). Either way the octave follows the key played, C3 (60) = as set. */
static void play_key(inst_t *s, int note, int vel) {
    static const int WHITE[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
    static const int BLACK[12] = {0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0};
    /* the octave follows the key, but only one either way of OCTAVE, so low keys don't turn to mud */
    int pc = note % 12, shift = clampi(note / 12 - 5, -1, 1), slot;
    chord_t c, v;
    s->held[note].root_kind = 0;
    if (s->p[P_KEY_MAP] == MAP_SCALE) {
        int fl, diatonic = key_chord(s->p[P_KEY], s->p[P_SCALE], pc, s->p[P_EXT], &c, &fl);
        slot = diatonic && s->p[P_SOURCE] == SRC_SCALE ? scale_degree(s->p[P_KEY], s->p[P_SCALE], pc) : -1;
        play_chord(s, note, slot, &c, shift, vel, 0, fl);
        return;
    }
    slot = WHITE[pc];
    if (s->p[P_KEY_MAP] == MAP_WHITE8 && note == 72) {   /* WHITE 1-8: C4, the C above the C3 octave, is chord 8 */
        slot = 7;
        shift = s->p[P_SOURCE] == SRC_SCALE;   /* the tonic an octave up, as pad 8 plays it */
    }
    slot_chord(s, slot, &c);
    if (BLACK[pc]) {
        vary_chord(&c, s->p[P_KEY], source_mode(s), &v);   /* coloured in the set's mode; CUSTOM by quality */
        c = v;
    }
    play_chord(s, note, slot, &c, shift, vel, 0, -1);
}

/* ---- button chords (INPUT = BUTTONS) ----
 * Pads 1-4 are extension buttons (6, m7, maj7, 9), pads 5-8 chord type buttons (dim, m, maj, sus4), held
 * together like chord buttons on a keyboard instrument. Pads 9-16 play roots I..vii and I up an octave of
 * KEY/SCALE; every key (any note outside the pad range) plays its own root. With no type button held the
 * screen's CHORD TYPE applies (AUTO: the chord the key/scale gives that root, at the PLAY tab's EXTENSION
 * unless an extension is added), and the screen's extension switches add to the held ones. No tile lights. Pressing a button while a root is held re-chords it at once; letting one go
 * re-chords it RECHORD_MS later if the root is still down; turning CHORD TYPE or an ADD switch on screen
 * re-chords it in the next block. A re-chord sends only the notes that change and keeps the arp/pattern in
 * time (rechord_diff). A latched chord is never re-chorded. */
static void button_build(inst_t *s, int root_kind, int root, chord_t *c, int *shift, int *fl) {
    int pc;
    if (root_kind == 2) {   /* a root pad: scale degree, the eighth an octave up */
        chord_t d;
        diatonic_chord(s->p[P_KEY], s->p[P_SCALE], root % 7, EXT_TRIAD, &d);
        pc = d.root;
        *shift = root == 7;
    } else {
        pc = root % 12;
        *shift = clampi(root / 12 - 5, -1, 1);
    }
    int type = s->btn_last ? s->btn_last : s->p[P_CTYPE];
    int ext = s->btn_ext | (s->p[P_X6] ? BX_6 : 0) | (s->p[P_XM7] ? BX_M7 : 0) | (s->p[P_XMAJ7] ? BX_MAJ7 : 0) |
              (s->p[P_X9] ? BX_9 : 0);
    if (type == BT_AUTO && !(ext & (BX_6 | BX_M7 | BX_MAJ7 | BX_9)))   /* AUTO, nothing added: the key's chord at EXTENSION */
        key_chord(s->p[P_KEY], s->p[P_SCALE], pc, s->p[P_EXT], c, fl);
    else button_chord(s->p[P_KEY], s->p[P_SCALE], pc, type, ext, c, s->qbuf, sizeof s->qbuf, fl);
}

/* which pad (0..15) an input note is, or -1: the 16 learned notes if LEARN found a non-chromatic layout, else PAD 1 NOTE .. +15 */
static int pad_idx(const inst_t *s, int note) {
    if (s->p[P_PADN] != PAD_UNSET) {
        for (int i = 0; i < 2 * NUM_SLOTS; i++) if (s->p[P_PADN + i] == note) return i;
        return -1;
    }
    int d = note - s->p[P_PAD_BASE];
    return d >= 0 && d < 2 * NUM_SLOTS ? d : -1;
}
static int in_pads(const inst_t *s, int note) { return pad_idx(s, note) >= 0; }

/* how a BUTTONS note plays: 2 = a root pad (root = its place, 0..7), 1 = a key (root = the note) */
static void button_root(const inst_t *s, int note, int *kind, int *root) {
    int d = pad_idx(s, note);
    *kind = s->p[P_PAD_BTNS] && d >= NUM_SLOTS ? 2 : 1;
    *root = *kind == 2 ? d - NUM_SLOTS : note;
}

/* the same chord: root, tones and octave (the name may differ, e.g. a quality spelled into qbuf) */
static int same_chord(const chord_t *a, int ash, const chord_t *b, int bsh) {
    return ash == bsh && a->n == b->n && a->root == b->root && !memcmp(a->iv, b->iv, sizeof a->iv[0] * (size_t)a->n);
}

static void button_play(inst_t *s, int id, int vel, int re) {
    held_t *h = &s->held[id];
    int shift, fl;   /* no tile lights: the tiles show CHORDS FROM, which may not be what a root pad plays */
    chord_t c;
    button_build(s, h->root_kind, h->root, &c, &shift, &fl);
    if (re && h->active) rechord_diff(s, id, -1, &c, shift, fl);   /* only the notes that change */
    else play_chord(s, id, -1, &c, shift, vel, 0, fl);
    h->gen = s->btn_gen;
    h->bchord = c;
    h->bshift = shift;
}

/* re-chord the roots still held whose chord was built with other buttons. A latched chord is frozen: it keeps
 * the chord it was latched with until the next chord (buttons pressed to set up that next chord leave it alone). */
static void rechord(inst_t *s) {
    for (int id = 0; id < 128; id++) {
        held_t *h = &s->held[id];
        if (h->active && h->root_kind && !h->latched && h->gen != s->btn_gen) button_play(s, id, h->vel, 1);
    }
}

static void button(inst_t *s, int b, int on) {
    if (b < 4) {
        if (on) s->btn_ext |= 1 << b; else s->btn_ext &= ~(1 << b);
    } else {
        int t = BT_DIM + b - 4;
        if (on) { s->btn_types |= 1u << t; s->btn_last = t; }
        else {
            s->btn_types &= ~(1u << t);
            if (s->btn_last == t) {   /* back to another type still held, else none */
                s->btn_last = 0;
                for (int k = BT_DIM; k < NUM_BTYPES; k++) if (s->btn_types & (1u << k)) s->btn_last = k;
            }
        }
    }
    s->btn_gen++;
    /* a press re-chords the held roots now; a release only after RECHORD_MS, and only roots still held then:
     * lifting the hand lets the buttons go a few ms before the root, which must not play a no-button chord */
    if (on) { s->rechord_at = 0; rechord(s); }
    else s->rechord_at = s->now + (long)RECHORD_MS * SR / 1000;
}

static void flush(inst_t *s, long until) {
    for (int id = 0; id < NUM_IDS; id++) {
        held_t *h = &s->held[id];
        if (!h->active) continue;
        if (IS_SEQ(h->perform)) continue;   /* the step clock plays these (seq_clock) */
        for (int i = 0; i < h->n; i++)
            if (!(h->sent & (1u << i)) && h->due[i] < until) {
                note_on(s, h->ch[i], h->note[i], h->vel);
                h->sent |= 1u << i;
            }
    }
}

/* keys above the split point pass straight through, a melody over the chords */
static void thru_note(inst_t *s, int note, int vel) {
    if (vel > 0) {
        if (s->thru_ch[note] >= 0) note_off(s, s->thru_ch[note], note);
        s->thru_ch[note] = (signed char)(clampi(s->p[P_CHANNEL], 1, 16) - 1);
        note_on(s, s->thru_ch[note], note, s->p[P_VEL_MODE] == 1 ? s->p[P_VELOCITY] : vel);
    } else if (s->thru_ch[note] >= 0) {
        note_off(s, s->thru_ch[note], note);
        s->thru_ch[note] = -1;
    }
}

static void *create(const char *dir) {
    (void)dir;
    inst_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
#ifdef CS_MIDILOG
    pthread_once(&lg_once, lg_start);
#endif
    for (int i = 0; i < NUM_P; i++) s->p[i] = PDEF[i].def;
    s->port_ok = seq_out_acquire();
    s->quiet_until = (long)QUIET_MS * SR / 1000;
    memset(s->thru_ch, -1, sizeof s->thru_ch);
    s->bpm = 120;
    s->pos_ppq = -1;
    s->seq_id = -1;
    s->seq_until = -1;
    s->last_step_at = -SR;
    s->tempo_at = -100L * SR;
    s->rng = 0x9e3779b9u;
    s->in_ch = -1;
    copy_chords(s);   /* CUSTOM starts as the C major 7ths, not eight C majors */
    snprintf(s->text[0], sizeof s->text[0], "PLAY A PAD, OR TAP A CHORD");
    atomic_store(&s->text_idx, 0);
    synth_reset(&s->synth);
    s->lim = 1.0f;
    s->fade = 1.0f;
    return s;
}

/* ALL OFF (all = 1, the button) or an all notes / sound off coming in or the instance going (all = 0). Ends every
 * chord and note, then sends sustain off, all notes off and all sound off: on all 16 channels for the button, so it
 * also clears notes this instance lost track of (a dropped note-off, a channel changed, another instance); otherwise
 * only on the channels this instance used, and only if anything went out since the last time (MPC may send all
 * notes off on every channel at once, and the port is shared with other instances). */
static void panic(inst_t *s, int all) {
    s->out_drops = 0;
    for (int id = 0; id < NUM_IDS; id++) s->held[id].active = 0;
    s->seq_id = -1;
    memset(s->thru_ch, -1, sizeof s->thru_ch);
    s->btn_types = 0;
    s->btn_last = s->btn_ext = 0;
    s->btn_gen++;
    s->rechord_at = 0;
    memset(s->route, RT_NONE, sizeof s->route);
    s->echo_clash = 0;
    s->echo_seen = 0;
    synth_all_off(&s->synth);
    for (int ch = 0; ch < 16; ch++)
        for (int n = 0; n < 128; n++)
            if (s->ref[ch][n]) { s->ref[ch][n] = 0; send(s, ch, n, 0); }
    if (!all && !s->out_dirty) return;
    unsigned chs = all ? 0xffffu : s->used_ch;
    for (int ch = 0; ch < 16; ch++)
        if (chs & (1u << ch)) {
            send_ctl(s, ch, SEQ_CTL_CC, 64, 0);
            send_ctl(s, ch, SEQ_CTL_CC, 123, 0);
            send_ctl(s, ch, SEQ_CTL_CC, 120, 0);
        }
    s->used_ch = 0;
    s->out_dirty = 0;
}

/* PLAY FROM, PAD BUTTONS, PAD 1 NOTE or the split changed: what a note still down does on its note-off may
 * no longer make sense, so end everything the keys hold now (latched chords and screen taps stay) and forget
 * the buttons held */
static void reset_input(inst_t *s) {
    for (int id = 0; id < 128; id++)
        if (s->held[id].active && !s->held[id].latched) release(s, id);
    for (int n = 0; n < 128; n++)
        if (s->thru_ch[n] >= 0) { note_off(s, s->thru_ch[n], n); s->thru_ch[n] = -1; }
    memset(s->route, RT_NONE, sizeof s->route);
    s->btn_types = 0;
    s->btn_last = s->btn_ext = 0;
    s->btn_gen++;
    s->rechord_at = 0;
}

static void poll_reset(inst_t *s) {
    if (atomic_fetch_and(&s->taps, ~(1u << TAP_RESET)) & (1u << TAP_RESET)) reset_input(s);
}


/* the chord an input note plays (its route is RT_CHORD), from the settings now */
static void chord_on(inst_t *s, int note, int vel) {
    int d = pad_idx(s, note), in = s->p[P_INPUT];
    if (in == IN_BUTTONS) {
        held_t *h = &s->held[note];
        button_root(s, note, &h->root_kind, &h->root);
        button_play(s, note, vel, 0);
    } else if (in == IN_KEYS || (in == IN_PADS_KEYS && !in_pads(s, note))) play_key(s, note, vel);
    else play(s, note, d % NUM_SLOTS, d / NUM_SLOTS, vel, 0);   /* pads 9-16: the same chords an octave up */
}

/* BUTTONS: the latched chord on note would come out otherwise if pressed now (other buttons held, CHORD TYPE or an
 * ADD switch changed): the press plays that chord instead of stopping the latched one */
static int latch_other(inst_t *s, int note) {
    held_t *h = &s->held[note];
    if (s->p[P_INPUT] != IN_BUTTONS) return 0;
    if (!h->root_kind) return 1;   /* latched in another PLAY FROM */
    int kind, root, shift, fl;
    chord_t c;
    button_root(s, note, &kind, &root);
    button_build(s, kind, root, &c, &shift, &fl);
    return !same_chord(&c, shift, &h->bchord, h->bshift);
}

/* ONE CHORD: the sounding chord's key was let go; the newest key still held whose chord a later one ended plays again
 * (last-note priority, as on a mono synth) */
static void fall_back(inst_t *s) {
    int best = -1;
    for (int n = 0; n < 128; n++)
        if (s->route[n] == RT_CHORD && !s->held[n].active && (best < 0 || s->press_at[n] > s->press_at[best])) best = n;
    if (best >= 0) chord_on(s, best, s->in_vel[best]);
}

/* an input note let go: undo what its note-on did */
static void route_off(inst_t *s, int note) {
    int r = s->route[note];
    s->route[note] = RT_NONE;
    if (r == RT_THRU) thru_note(s, note, 0);
    else if (r >= RT_BUTTON) button(s, r - RT_BUTTON, 0);
    else if (r == RT_CHORD) {
        if (s->p[P_LATCH] && s->held[note].active) s->held[note].latched = 1;
        else {
            int was = s->held[note].active;
            release(s, note);   /* a no-op if a newer chord already ended it (LATCH, ONE CHORD) */
            if (was && s->p[P_ONE_CHORD] && !s->p[P_LATCH]) fall_back(s);
        }
    }
}

static void say(inst_t *s, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(inst_t *s, const char *fmt, ...) {
    int w = 1 - atomic_load(&s->text_idx);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s->text[w], sizeof s->text[0], fmt, ap);
    va_end(ap);
    atomic_store(&s->text_idx, w);
}

/* LEARN ends: pad 1's note becomes PAD 1 NOTE. Pads that went up one note at a time (or pad 1 alone) are chromatic and
 * need no table; any other layout (a scale pad mode) keeps the learned notes, and pads not hit play nothing. */
static void learn_end(inst_t *s) {
    int k = s->learn_k, chroma = 1;
    s->learn_k = 0;
    atomic_store(&s->learning, 0);
    if (!k) { say(s, "LEARN STOPPED"); return; }
    for (int i = 1; i < k; i++) if (s->learn_n[i] != s->learn_n[0] + i) chroma = 0;
    int base = clampi(s->learn_n[0], PDEF[P_PAD_BASE].min, PDEF[P_PAD_BASE].max), changed = base != s->p[P_PAD_BASE];
    s->p[P_PAD_BASE] = base;
    for (int i = 0; i < 2 * NUM_SLOTS; i++) {
        int v = chroma ? PAD_UNSET : i < k ? s->learn_n[i] : PAD_UNSET;
        if (s->p[P_PADN + i] != v) changed = 1;
        s->p[P_PADN + i] = v;
    }
    if (changed) { reset_input(s); s->learned = 1; }   /* as a PAD 1 NOTE change from the screen does */
    char nm[16];
    note_name(s, base, nm, sizeof nm);
    if (chroma) say(s, "PAD 1 NOTE = %d %s: PADS ARE %d-%d", base, nm, base, base + 2 * NUM_SLOTS - 1);
    else say(s, "LEARNED %d PADS, PAD 1 = %d %s", k, base, nm);
}

/* LEARN pressed (start, or stop while learning), and the timeout: from midi() and render() */
static void poll_learn(inst_t *s) {
    int lr = atomic_exchange(&s->learn, 0);
    if (lr == 1) { s->learn_k = 0; s->learn_at = s->now; atomic_store(&s->learning, 1); }
    else if (lr == 2 && atomic_load(&s->learning)) learn_end(s);
    if (atomic_load(&s->learning) && s->learn_k && s->now - s->learn_at > (long)LEARN_MS * SR / 1000) learn_end(s);
}

/* LEARN: this note-on is the next pad. It plays nothing itself. Pad 2 one note above pad 1 means chromatic pads: done.
 * Otherwise every pad up to 16; LEARN_MS with no new pad (or LEARN again) ends it with what it has. */
static void learn_pad(inst_t *s, int note) {
    for (int i = 0; i < s->learn_k; i++) if (s->learn_n[i] == note) return;   /* a pad hit again */
    s->learn_n[s->learn_k++] = (unsigned char)note;
    s->learn_at = s->now;
    if (s->learn_k == 2 * NUM_SLOTS || (s->learn_k == 2 && note == s->learn_n[0] + 1)) { learn_end(s); return; }
    if (s->learn_k == 1) say(s, "PAD 1 = %d: NOW PAD 2 (OR WAIT)", note);
    else say(s, "PAD %d = %d: NOW PAD %d", s->learn_k, note, s->learn_k + 1);
}

static void destroy(void *inst) {
    inst_t *s = inst;
    panic(s, 0);
    seq_out_release();
    free(s);
}

static void midi(void *inst, const uint8_t *msg, int len) {
    inst_t *s = inst;
    if (len < 3) return;
    int st = msg[0] & 0xf0, note = msg[1] & 127, vel = msg[2] & 127;
    int ich = msg[0] & 15;
    LG(s, s->now, 'I', msg[0], note, vel);
    if (st == 0xb0 && (note == 123 || note == 120)) {   /* all notes / sound off, unless it is our own ALL OFF back */
        if (!ctl_echoed(s, ich, note == 120 ? CK_SOUND_OFF : CK_NOTES_OFF, 0)) panic(s, 0);
        return;
    }
    /* the mod wheel, sustain pedal, channel pressure and pitch bend go on to the port, on MIDI CH (and BASS CH), so
     * the instrument there feels them. The preview synth ignores them. Their echoes are swallowed as notes' are. */
    if ((st == 0xb0 && (note == 1 || note == 64)) || st == 0xd0 || st == 0xe0) {
        int type = st == 0xb0 ? SEQ_CTL_CC : st == 0xd0 ? SEQ_CTL_PRESSURE : SEQ_CTL_BEND;
        int kind = st == 0xb0 ? kind_of_cc(note) : st == 0xd0 ? CK_PRESS : CK_BEND;
        int value = st == 0xd0 ? note : st == 0xe0 ? (vel << 7 | note) - 8192 : vel;
        if (ctl_echoed(s, ich, kind, st == 0xe0 ? (value + 8192) >> 7 : value)) return;
        int ch = clampi(s->p[P_CHANNEL], 1, 16) - 1, bass = s->p[P_BASS_CH] ? clampi(s->p[P_BASS_CH], 1, 16) - 1 : ch;
        send_ctl(s, ch, type, note, value);
        if (bass != ch) send_ctl(s, bass, type, note, value);
        return;
    }
    if (st != 0x90 && st != 0x80) return;
    poll_reset(s);   /* a settings change just before this note: apply it first */
    int on = st == 0x90 && vel > 0;
    /* MPC enables new MIDI ports for track input by default (MidiDevices.AutoEnableForTracks), so our own
     * port can feed straight back into this track: every chord note would come back as a key and play more
     * chords. Each note-on and note-off we sent comes back once, moments later: swallow exactly those. Note-ons
     * and note-offs are counted apart, because a re-chord sends a note's off and its next on together and
     * the off must not get through as a key let go. */
    if (echoed(s, msg[0] & 15, note, on)) {
        /* if it comes back on the channel the keys use, MPC merges it with a key held on the same note and
         * that key's note-off never arrives: the chord would hang. Say so on screen. */
        if (on && (msg[0] & 15) == s->in_ch && s->held[note].active && !s->held[note].release_at) s->echo_clash = s->in_ch + 1;
        LG(s, s->now, 'E', msg[0], note, vel);
        return;
    }
    /* anything else on our output channel (or the bass's) is still our own, changed on the way back: a track that
     * forces notes to a scale sent C# back as C (Key 37 log, 2026-12-22). Keys never use that channel unless MIDI
     * CH is set to theirs, so drop it; played as a key it starts the feedback pile-up. */
    if (ich != s->in_ch && (s->in_ch >= 0 || (s->used_ch & (1u << ich))) &&   /* no key yet: only once we've sent there */
        (ich == s->p[P_CHANNEL] - 1 || (s->p[P_BASS_CH] && ich == s->p[P_BASS_CH] - 1))) {
        if (on) s->echo_seen = s->routed = 1;
        LG(s, s->now, 'E', msg[0], note, vel);
        return;
    }
    if (!on) { route_off(s, note); return; }
    poll_learn(s);
    if (atomic_load(&s->learning)) { learn_pad(s, note); return; }
    /* a feedback loop the echo filters missed: note-ons of notes we just sent, more than hands play, window after
     * window. Stop everything for a moment. Only notes we sent count, so fast playing or a busy sequence can't trip it. */
    int ours = 0;
    for (int c = 0; c < 16 && !ours; c++) ours = s->pend_on[c][note] && s->now - s->on_at[c][note] <= LATE_FRAMES;
    if (ours && s->now - s->burst_at > BURST_FRAMES) {
        long gap = s->now - s->burst_at;
        s->burst_run = s->burst_n > BURST_MAX && gap <= 2 * BURST_FRAMES ? s->burst_run + 1 : 0;
        s->burst_at = s->now; s->burst_n = 0;
    }
    if (ours && ++s->burst_n > BURST_MAX && s->burst_run >= BURST_RUN - 1 && s->now >= s->loop_until) {
        s->loop_until = s->now + 2 * BURST_FRAMES * 5;
        panic(s, 0);
        say(s, "MIDI LOOP STOPPED: CHECK THE TRACK'S MIDI INPUT");
    }
    if (s->now < s->loop_until) return;
    /* what this note will do, from the settings now; its note-off follows the same route */
    int d = pad_idx(s, note), r, in = s->p[P_INPUT];
    int keys = in == IN_KEYS || (in == IN_PADS_KEYS && !in_pads(s, note));   /* played as a key */
    if (keys && s->p[P_SPLIT] && note >= s->p[P_SPLIT_NOTE]) r = RT_THRU;   /* a melody over the chords */
    else if (in == IN_BUTTONS && s->p[P_PAD_BTNS] && d >= 0 && d < NUM_SLOTS) r = RT_BUTTON + d;
    else if (in == IN_PADS && !in_pads(s, note)) {   /* not a pad: changes nothing, but says so */
        int w = 1 - atomic_load(&s->text_idx), b = s->p[P_PAD_BASE];
        snprintf(s->text[w], sizeof s->text[0], "NOTE %d IS NOT A PAD %d-%d: SET PAD 1 NOTE", note, b, b + 2 * NUM_SLOTS - 1);
        atomic_store(&s->text_idx, w);
        return;
    }
    else r = RT_CHORD;
    if (s->route[note] && s->route[note] != r) {   /* a second note-on with no note-off between, routed otherwise now */
        if (s->route[note] == RT_CHORD) { s->route[note] = RT_NONE; release(s, note); }
        else route_off(s, note);
    }
    s->route[note] = (unsigned char)r;
    LG(s, s->now, 'R', note, r, 0);
    if (r == RT_THRU) { thru_note(s, note, vel); return; }
    if (r >= RT_BUTTON) { button(s, r - RT_BUTTON, 1); return; }
    s->in_ch = msg[0] & 15;
    s->press_at[note] = ++s->press_n;
    s->in_vel[note] = (unsigned char)vel;
    if (s->held[note].active && s->held[note].latched && !latch_other(s, note)) {   /* the key or pad holding the latched chord: it stops */
        release(s, note);
        int w = 1 - atomic_load(&s->text_idx);
        snprintf(s->text[w], sizeof s->text[0], "STOPPED");
        atomic_store(&s->text_idx, w);
        return;
    }
    /* LATCH: a new chord ends every other one, latched or still held (legato chord changes); ONE CHORD the same,
     * though a key still held comes back when this one is let go (fall_back) */
    if (s->p[P_LATCH] || s->p[P_ONE_CHORD]) { for (int id = 0; id < NUM_IDS; id++) if (id != note) release(s, id); }
    else release_latched(s, -1);
    chord_on(s, note, vel);
}

static void render(void *inst, int16_t *out, int frames) {
    inst_t *s = inst;
    poll_learn(s);
    unsigned taps = atomic_exchange(&s->taps, 0);
    if (s->outq_n) retry_out(s);   /* note-offs the port refused last time go first */
    if (taps & (1u << TAP_PANIC)) panic(s, 1);
    if (taps & (1u << TAP_RESET)) reset_input(s);
    if (taps & (1u << TAP_STOP))   /* the transport stopped: a latched arp, harp or pattern stops with it */
        for (int id = 0; id < NUM_IDS; id++)
            if (s->held[id].active && s->held[id].latched && IS_SEQ(s->held[id].perform)) release(s, id);
    if (taps & (1u << TAP_RECHORD)) {   /* CHORD TYPE or an ADD switch changed: re-chord the roots held now */
        s->btn_gen++;
        if (!s->rechord_at) rechord(s);   /* a button release pending: that re-chord picks it up, when it is due */
    }
    if (s->rechord_at && s->now >= s->rechord_at) { s->rechord_at = 0; rechord(s); }
    if (!s->p[P_LATCH]) release_latched(s, -1);
    for (int i = 0; i < NUM_SLOTS; i++)
        if ((taps & (1u << i)) && s->now >= s->quiet_until) {
            release_latched(s, -1);
            play(s, 128 + i, i, 0, 100, s->now + (long)TAP_MS * SR / 1000);
        }
    flush(s, s->now + frames);
    seq_clock(s, frames);
    for (int i = 0; i < NUM_SLOTS; i++) {
        held_t *h = &s->held[128 + i];
        if (h->active && h->release_at && s->now >= h->release_at) release(s, 128 + i);
    }
    check_clash(s);
    s->now += frames;
    memset(out, 0, frames * 2 * sizeof *out);
    /* switched off (or muted by PREVIEW AUTO): fade out over this block, then stop the voices, so it doesn't click */
    int on = synth_on(s);
    if (!on && s->fade <= 0.0f) return;
    if (!on) synth_all_off(&s->synth);
    float g0 = s->fade, g1 = on ? 1.0f : 0.0f;
    s->fade = g1;
    for (int done = 0; done < frames;) {
        int n = frames - done > 128 ? 128 : frames - done;
        memset(s->mix, 0, sizeof s->mix);
        synth_render(&s->synth, s->mix, n, s->p[P_LEVEL] / 100.0f);
        /* a limiter, not a clipper: many chords at once turn down together instead of distorting. The gain drops
         * at once to keep a frame under LIM_CEIL and comes back over about 120 ms. */
        for (int f = 0; f < n; f++) {
            float l = s->mix[2 * f], r = s->mix[2 * f + 1], a = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
            s->lim += (1.0f - s->lim) * LIM_RELEASE;
            if (a * s->lim > LIM_CEIL) s->lim = LIM_CEIL / a;
            float g = g0 + (g1 - g0) * (float)(done + f + 1) / (float)frames;
            l *= s->lim * g; r *= s->lim * g;
            out[2 * (done + f)] = (int16_t)lrintf((l > 1.0f ? 1.0f : l < -1.0f ? -1.0f : l) * 32767.0f);
            out[2 * (done + f) + 1] = (int16_t)lrintf((r > 1.0f ? 1.0f : r < -1.0f ? -1.0f : r) * 32767.0f);
        }
        done += n;
    }
    if (!on) synth_stop(&s->synth);
}

static int find_param(const char *key) {
    for (int i = 0; i < NUM_P; i++)
        if (!strcmp(PDEF[i].key, key)) return i;
    return -1;
}

static int slot_index(const char *key, const char *suffix) {
    int n = 0, used = 0;
    if (sscanf(key, "slot_%d%n", &n, &used) != 1 || strcmp(key + used, suffix)) return -1;
    return n >= 1 && n <= NUM_SLOTS ? n - 1 : -1;
}

static void set_param(void *inst, const char *key, const char *val);

static void load_state(inst_t *s, const char *st) {
    char buf[2048], *save = NULL, k[32];
    /* saved before the param existed: as it played. An empty state (the Default preset's chunk) keeps the defaults. */
    for (unsigned a = 0; strchr(st, '=') && a < sizeof ADDED / sizeof ADDED[0]; a++) {
        snprintf(k, sizeof k, "%s=", PDEF[ADDED[a].p].key);
        if (!strstr(st, k)) s->p[ADDED[a].p] = ADDED[a].legacy;
    }
    if (strchr(st, '=')) for (int i = 0; i < 2 * NUM_SLOTS; i++) s->p[P_PADN + i] = PAD_UNSET;   /* saved only when learned */
    snprintf(buf, sizeof buf, "%s", st);
    for (char *kv = strtok_r(buf, ";", &save); kv; kv = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(kv, '=');
        if (!eq) continue;
        *eq = 0;
        if (find_param(kv) >= 0) set_param(s, kv, eq + 1);
    }
    s->quiet_until = s->now + (long)QUIET_MS * SR / 1000;
}

static void set_param(void *inst, const char *key, const char *val) {
    inst_t *s = inst;
#ifdef CS_MIDILOG
    lg_param(inst, key, val);
#endif
    int i = find_param(key), sl;
    if (i >= 0) {
        int was = s->p[i];
        s->p[i] = clampi((int)lround(atof(val)), PDEF[i].min, PDEF[i].max);
        /* SPLIT POINT only matters with the split on in KEYS (it is on a Q-Link: a brush elsewhere must end nothing) */
        if (s->p[i] != was && (i == P_INPUT || i == P_PAD_BTNS || i == P_PAD_BASE || i == P_SPLIT ||
                               (i == P_SPLIT_NOTE && s->p[P_SPLIT] && (s->p[P_INPUT] == IN_KEYS || s->p[P_INPUT] == IN_PADS_KEYS))))
            atomic_fetch_or(&s->taps, 1u << TAP_RESET);   /* the audio thread ends what the keys hold (reset_input) */
        if (s->p[i] != was && i == P_PAD_BASE)   /* PAD 1 NOTE set by hand: chromatic pads from it */
            for (int k = 0; k < 2 * NUM_SLOTS; k++) s->p[P_PADN + k] = PAD_UNSET;
        if (s->p[i] != was && (i == P_CTYPE || i == P_X6 || i == P_XM7 || i == P_XMAJ7 || i == P_X9 || i == P_EXT))
            atomic_fetch_or(&s->taps, 1u << TAP_RECHORD);   /* the audio thread re-chords the held button roots */
    }
    else if ((sl = slot_index(key, "")) >= 0) {
        /* any value: a tile is a toggle on the host, so a tap on a lit tile sends 0 (the wrapper drops its own _on echoes) */
        atomic_fetch_or(&s->taps, 1u << sl);
        if (s->p[P_SOURCE] == SRC_CUSTOM && s->now >= s->quiet_until) s->p[P_EDIT] = sl;   /* a tap picks the slot to edit */
    }
    else if (!strcmp(key, "edit_root")) s->p[P_CROOT + s->p[P_EDIT]] = clampi((int)lround(atof(val)), 0, 11);
    else if (!strcmp(key, "edit_qual")) s->p[P_CQUAL + s->p[P_EDIT]] = clampi((int)lround(atof(val)), 0, quality_count() - 1);
    else if (!strcmp(key, "copy")) { if (atof(val) > 0.5) copy_chords(s); }
    else if (!strcmp(key, "panic")) { if (atof(val) > 0.5) atomic_fetch_or(&s->taps, 1u << TAP_PANIC); }
    else if (!strcmp(key, "pad_learn")) {   /* the next note-on sets PAD 1 NOTE (midi(), learn_pad()) */
        if (atof(val) > 0.5) {
            if (atomic_load(&s->learning)) atomic_store(&s->learn, 2);   /* again while learning: stop */
            else {
                atomic_store(&s->learn, 1);
                int w = 1 - atomic_load(&s->text_idx);
                snprintf(s->text[w], sizeof s->text[0], "LEARN: HIT PADS 1, 2, 3... IN ORDER");
                atomic_store(&s->text_idx, w);
            }
        }
    }
    else if (!strcmp(key, "state")) load_state(s, val);
    else if (!strcmp(key, "lfo_bpm")) s->bpm = (float)atof(val);   /* the host tempo (vst.json HAS_LFO_BPM) */
    else if (!strcmp(key, "transport")) { if (atof(val) < 0.5) atomic_fetch_or(&s->taps, 1u << TAP_STOP); }   /* HAS_TRANSPORT */
    if (i == P_CHANNEL || i == P_BASS_CH) s->echo_clash = 0;   /* either may have been the one on the keys' channel */
    if (i == P_SET) s->p[P_SET] = clampi(s->p[P_SET], 0, NUM_CHORD_SETS - 1);
    if (i == P_SOURCE && s->p[P_SOURCE] != SRC_CUSTOM) s->p[P_LAST_SRC] = s->p[P_SOURCE];
    if (i >= P_CQUAL && i < P_CQUAL + NUM_SLOTS) s->p[i] = clampi(s->p[i], 0, quality_count() - 1);
}

/* the echo clash is on the bass's channel, not MIDI CH's (BASS NOTE sends the bass there) */
static int clash_is_bass(const inst_t *s) { return s->p[P_CHANNEL] != s->echo_clash && s->p[P_BASS_CH] == s->echo_clash; }

static int get_param(void *inst, const char *key, char *buf, int len) {
    inst_t *s = inst;
    int i = find_param(key), sl;
    if (i >= 0) return snprintf(buf, len, "%d", s->p[i]) + 1;
    if ((sl = slot_index(key, "")) >= 0) {   /* a tile: "3  Em7", the key letter instead on the white keys */
        static const char *const WHITE[NUM_SLOTS] = {"C", "D", "E", "F", "G", "A", "B", "C4"};
        chord_t c;
        char nm[32], num[4];
        slot_chord(s, sl, &c);
        chord_name(&c, flats(s), nm, sizeof nm);
        snprintf(num, sizeof num, "%d", sl + 1);
        return snprintf(buf, len, "%s  %s%s", s->p[P_INPUT] == IN_KEYS && s->p[P_KEY_MAP] != MAP_SCALE && (sl < 7 || s->p[P_KEY_MAP] == MAP_WHITE8) ? WHITE[sl] : num,
                        nm, s->p[P_SOURCE] == SRC_CUSTOM && s->p[P_EDIT] == sl ? "   < EDIT" : "") + 1;
    }
    if (!strcmp(key, "edit_root")) return snprintf(buf, len, "%d", s->p[P_CROOT + s->p[P_EDIT]]) + 1;
    if (!strcmp(key, "edit_qual")) return snprintf(buf, len, "%d", s->p[P_CQUAL + s->p[P_EDIT]]) + 1;
    if (!strcmp(key, "edit_name")) return snprintf(buf, len, "PAD %d", s->p[P_EDIT] + 1) + 1;
    if (!strcmp(key, "edit_root_name")) return snprintf(buf, len, "%s", pc_name(s->p[P_CROOT + s->p[P_EDIT]],
                                                                           root_spelling(s->p[P_KEY], SCALE_MAJOR, s->p[P_CROOT + s->p[P_EDIT]]) == SPELL_FLAT)) + 1;
    if (!strcmp(key, "edit_qual_name")) {
        const char *q = quality_name(s->p[P_CQUAL + s->p[P_EDIT]]);
        return snprintf(buf, len, "%s", q && *q ? q : "maj") + 1;
    }
    if (!strcmp(key, "copy")) return snprintf(buf, len, "0") + 1;
    if (!strcmp(key, "trail")) {   /* "PLAYED: Am7 < G7 < ...": newest first, as many as fit in the readout's 47 characters */
        int n = snprintf(buf, len, "PLAYED: ");
        if (!s->trail_n) return snprintf(buf + n, len - n, "-") + n + 1;
        for (int i = s->trail_n - 1, used = 8; i >= 0 && n < len; i--) {
            int w = (int)strlen(s->trail[i]) + (i < s->trail_n - 1 ? 3 : 0);
            if (used + w > 47) break;
            used += w;
            n += snprintf(buf + n, len - n, "%s%s", i < s->trail_n - 1 ? " < " : "", s->trail[i]);
        }
        return (n < len ? n : len - 1) + 1;
    }
    if ((sl = slot_index(key, "_on")) >= 0) {
        int on = 0;
        for (int id = 0; id < NUM_IDS && !on; id++) on = s->held[id].active && s->held[id].slot == sl;
        return snprintf(buf, len, "%d", on) + 1;
    }
    if (!strcmp(key, "set_name")) {
        if (s->p[P_SOURCE] == SRC_SET) return snprintf(buf, len, "%s", CHORD_SETS[clampi(s->p[P_SET], 0, NUM_CHORD_SETS - 1)].name) + 1;
        return snprintf(buf, len, "%s %s", pc_name(s->p[P_KEY], flats(s)), SCALE_NAMES[s->p[P_SCALE]]) + 1;
    }
    if (!strcmp(key, "chord")) return snprintf(buf, len, "%s", s->text[atomic_load(&s->text_idx)]) + 1;
    if (!strcmp(key, "split_name")) {
        return note_name(s, s->p[P_SPLIT_NOTE], buf, len) + 1;
    }
    if (!strcmp(key, "pad_base_note")) {   /* PAD 1 NOTE's stepper: "36 C1" */
        int n = snprintf(buf, len, "%d ", s->p[P_PAD_BASE]);
        return (n < len ? note_name(s, s->p[P_PAD_BASE], buf + n, len - n) + n : n) + 1;
    }
    if (!strcmp(key, "status")) {
        if (s->echo_clash) return snprintf(buf, len, "%s CH = KEYS: CHANGE", clash_is_bass(s) ? "BASS" : "MIDI") + 1;
        if (s->out_drops) return snprintf(buf, len, "MIDI OUT: %u LOST, PRESS ALL OFF", s->out_drops > 999 ? 999 : s->out_drops) + 1;
        return snprintf(buf, len, "%s", s->echo_seen && s->port_ok ? "MIDI OUT: PORT ON IN MPC" : seq_out_status()) + 1;
    }
    if (!strcmp(key, "bass_ch_name")) {   /* the bass on the channel the keys come in on: MPC would merge its echo */
        if (!s->p[P_BASS_CH]) return snprintf(buf, len, "SAME") + 1;
        if (s->p[P_BASS_CH] == s->in_ch + 1) return snprintf(buf, len, "%d = KEYS' CH", s->p[P_BASS_CH]) + 1;
        return snprintf(buf, len, "%d", s->p[P_BASS_CH]) + 1;
    }
    if (!strcmp(key, "panic") || !strcmp(key, "pad_learn")) return snprintf(buf, len, "0") + 1;
    if (!strcmp(key, "output")) {   /* where the chords go (PLAY tab); the wrapper shows up to 47 characters */
        int ch = clampi(s->p[P_CHANNEL], 1, 16);
        if (s->echo_clash)
            return snprintf(buf, len, "%s CH %d IS THE KEYS' CHANNEL: CHANGE IT", clash_is_bass(s) ? "BASS" : "MIDI", s->echo_clash) + 1;
        if (!s->port_ok) return snprintf(buf, len, "%s", s->p[P_SOUND] ? "PREVIEW SYNTH ONLY (NO MIDI PORT)"
                                                                       : "SILENT: NO MIDI PORT, PREVIEW SYNTH OFF") + 1;
        /* our notes came back as input: MPC has the port enabled (Preferences > MIDI). No echo says nothing (the
         * track's input may just not include the port), so only the good news shows. */
        if (s->p[P_SOUND] && !synth_on(s)) return snprintf(buf, len, "MIDI OUT CH %d, PORT ON (PREVIEW AUTO OFF)", ch) + 1;
        if (s->p[P_SOUND]) return snprintf(buf, len, "PREVIEW SYNTH + MIDI OUT CH %d%s", ch, s->echo_seen ? " (PORT ON)" : "") + 1;
        return snprintf(buf, len, "MIDI OUT CH %d%s (PREVIEW SYNTH OFF)", ch, s->echo_seen ? ", PORT ON" : " ONLY") + 1;
    }
    if (!strcmp(key, "buttons_hint")) {
        if (s->p[P_INPUT] != IN_BUTTONS) return snprintf(buf, len, "SET PLAY FROM TO BUTTONS TO USE THESE") + 1;
        return snprintf(buf, len, "%s", s->p[P_PAD_BTNS] ? "1-4 ADD 6 m7 M7 9, 5-8 DIM m MAJ SUS4, 9+ ROOTS"
                                                        : "PICK A TYPE, PLAY ROOTS ON PADS OR KEYS") + 1;
    }
    if (!strcmp(key, "state")) {
        int n = 0;
        for (int k = 0; k < NUM_P && n < len; k++)
            if (k < P_PADN || s->p[k] != PAD_UNSET) n += snprintf(buf + n, len - n, "%s=%d;", PDEF[k].key, s->p[k]);
        return n < len ? n + 1 : 0;
    }
    return 0;
}

/* vst.json HAS_SONG_POS: once per host block, before its renders (the audio thread, under the engine lock). ppq < 0:
 * the host gave no position, and the step clock free-runs. */
static void song_pos(void *inst, double ppq, double bpm, int playing, int frames) {
    inst_t *s = inst;
    (void)frames;
    if (s->pos_bpm > 0 && fabs(bpm - s->pos_bpm) > 0.01) s->tempo_at = s->now;
    s->pos_ppq = ppq;
    s->pos_bpm = bpm;
    s->pos_play = playing;
    s->pos_frame = s->now;
    if (bpm >= 20 && bpm <= 400) s->bpm = (float)bpm;   /* the free clock keeps the last tempo after a stop */
}

/* engine.h: parameters the engine set itself, reported to the host so the screen follows (a PAD 1 NOTE learn).
 * Called by the wrapper once per host block under the engine lock. */
int mpc_engine_changed(void *inst, char *key, int len) {
    inst_t *s = inst;
    if (!s->learned) return 0;
    s->learned = 0;
    snprintf(key, len, "pad_base");
    return 1;
}

static const mpc_engine_t ENGINE = {create, destroy, midi, set_param, get_param, render, NULL, song_pos};
const mpc_engine_t *mpc_engine(void) { return &ENGINE; }
