/* MIDI out through an ALSA sequencer port. MPC OS ignores VST MIDI output, so the chords leave the
 * plugin here and another track picks the port as its MIDI input (mpc-vst-plugins docs/NOTES.md,
 * "MIDI-output plugins"). libasound is dlopen'd, so the plugin builds without ALSA headers and still
 * loads (with no MIDI out) where the library is missing. One port is shared by every instance. */
#pragma once

enum { SEQ_CTL_CC, SEQ_CTL_BEND, SEQ_CTL_PRESSURE };

int seq_out_acquire(void);          /* 1 if the port is up; call once per instance */
void seq_out_release(void);
/* Audio thread, never block. Both return 0 when sent (or when there is no port: nothing to retry), < 0 when
 * ALSA refused the event (-EAGAIN: the reader's queue is full, try again later). */
int seq_out_note(int ch, int note, int vel);    /* vel 0 = note off */
/* SEQ_CTL_CC: param = controller, value 0..127; SEQ_CTL_BEND: value -8192..8191 (0 = centre);
 * SEQ_CTL_PRESSURE: channel pressure, value 0..127 */
int seq_out_ctl(int ch, int type, int param, int value);
const char *seq_out_status(void);   /* short text for the skin */

/* Tests: capture events instead of sending them (call before the first acquire). */
typedef void (*seq_out_sink_t)(int ch, int note, int vel);
void seq_out_set_sink(seq_out_sink_t sink);
typedef void (*seq_out_ctl_sink_t)(int ch, int type, int param, int value);
void seq_out_set_ctl_sink(seq_out_ctl_sink_t sink);
/* Tests, with a sink: the next n events are refused with err (0 = -EAGAIN) and not captured */
void seq_out_test_fail(int n, int err);
