/* midilooper.c
   Minimal Pure Data external (C) : MIDI looper with overdub
   Drop into a Pd build system; I assume you handle compilation.
   Object name in Pd: midilooper
*/

#include "m_pd.h"
#include <stdlib.h>
#include <string.h>

static t_class *midilooper_class;

typedef struct _midi_event {
    int tick;   /* position inside loop (ms) */
    int status; /* MIDI status byte (e.g. 0x90) */
    int d1;     /* note / CC */
    int d2;     /* velocity / value */
} midi_event;

typedef struct _midilooper {
    t_object  x_obj;
    t_clock *x_clock;
    t_outlet *x_out;        /* outlet for MIDI lists */
    t_outlet *x_info_out;   /* outlet for info/debug messages */

    midi_event *events;     /* dynamic array */
    int n_events;
    int cap_events;

    int current_tick;       /* ms */
    int loop_length;        /* ms, set when closing recording */
    int has_loop;

    enum { STOPPED=0, RECORDING=1, PLAYING=2, OVERDUBBING=3, PLAYING_ONCE=4 } state;
} t_midilooper;

/* utility: ensure capacity */
static void ensure_capacity(t_midilooper *x, int need) {
    if (need <= x->cap_events) return;
    int newcap = x->cap_events ? x->cap_events*2 : 64;
    while (newcap < need) newcap *= 2;
    midi_event *tmp = (midi_event*)getbytes(newcap * sizeof(midi_event));
    if (x->events) {
        memcpy(tmp, x->events, x->n_events * sizeof(midi_event));
        freebytes(x->events, x->cap_events * sizeof(midi_event));
    }
    x->events = tmp;
    x->cap_events = newcap;
}

/* insert event keeping events sorted by tick (stable insert) */
static void insert_event_sorted(t_midilooper *x, midi_event ev) {
    ensure_capacity(x, x->n_events + 1);
    int i = x->n_events;
    /* find insertion index from the end for likely append */
    while (i > 0 && x->events[i-1].tick > ev.tick) {
        x->events[i] = x->events[i-1];
        --i;
    }
    x->events[i] = ev;
    x->n_events++;
}

/* utility function to send info messages to the info outlet */
static void send_info(t_midilooper *x, const char *msg_type, int value) {
    t_atom list[2];
    SETSYMBOL(&list[0], gensym(msg_type));
    SETFLOAT(&list[1], (t_float)value);
    outlet_anything(x->x_info_out, gensym("info"), 2, list);
}

/* utility function to send debug message strings to the info outlet */
static void send_debug(t_midilooper *x, const char *msg) {
    t_atom list[1];
    SETSYMBOL(&list[0], gensym(msg));
    outlet_anything(x->x_info_out, gensym("debug"), 1, list);
}

/* tick handler called by clock every 1 ms (or chosen resolution) */
static void midilooper_tick(t_midilooper *x) {
    if (x->state == STOPPED) return;

    /* send events whose tick == current_tick */
    for (int i = 0; i < x->n_events; ++i) {
        if (x->events[i].tick == x->current_tick) {
            t_atom list[3];
            SETFLOAT(&list[0], (t_float)x->events[i].status);
            SETFLOAT(&list[1], (t_float)x->events[i].d1);
            SETFLOAT(&list[2], (t_float)x->events[i].d2);
            outlet_list(x->x_out, &s_list, 3, list);
        }
    }

    /* Send tick info on regular intervals (every 100ms) to avoid flooding the info outlet */
    if (x->current_tick % 100 == 0) {
        send_info(x, "tick", x->current_tick);
        if (x->has_loop) {
            /* Calculate and send progress percentage */
            int progress = (int)((float)x->current_tick / x->loop_length * 100);
            send_info(x, "progress", progress);
        }
    }

    x->current_tick++;

    if (x->has_loop && x->current_tick >= x->loop_length) {
        if (x->state == PLAYING_ONCE) {
            /* stop after one play-through */
            x->state = STOPPED;
            /* Reset current_tick to beginning so it can be played again */
            x->current_tick = 0;
            post("midilooper: play once completed");
            send_debug(x, "play_once_completed");
            send_info(x, "state", STOPPED);
            return;
        } else {
            /* loop back to beginning for continuous play */
            x->current_tick = 0;
            send_debug(x, "loop_wrapped");
        }
    }

    /* keep clock running if playing/overdubbing/recording */
    if (x->state != STOPPED) clock_delay(x->x_clock, 1);
}

/* MIDI input as a list: status data1 data2 */
static void midilooper_list(t_midilooper *x, t_symbol *s, int argc, t_atom *argv) {
    (void)s;
    if (argc < 3) {
        send_debug(x, "midi_input_invalid_format");
        return;
    }
    int status = atom_getint(argv);
    int d1 = atom_getint(argv+1);
    int d2 = atom_getint(argv+2);

    /* Always forward MIDI to outlet if in PLAYING (so external can be used as passthrough) ?
       Here we only output on scheduled playback; incoming messages are only recorded when armed. */
    if (x->state == RECORDING || x->state == OVERDUBBING) {
        int tick = x->current_tick;
        /* When recorded after closing loop (overdub) ticks should wrap into [0..loop_length-1] */
        if (x->has_loop && x->loop_length > 0) tick = tick % x->loop_length;
        midi_event ev;
        ev.tick = tick;
        ev.status = status;
        ev.d1 = d1;
        ev.d2 = d2;
        insert_event_sorted(x, ev);
        
        /* Send info about recorded event */
        if (x->state == RECORDING) {
            send_debug(x, "event_recorded");
        } else {
            send_debug(x, "event_overdubbed");
        }
        
        /* Update event count info */
        send_info(x, "events", x->n_events);
        
        /* Debug info for MIDI event */
        if ((status & 0xF0) == 0x90 && d2 > 0) {
            /* Note On */
            send_debug(x, "note_on");
            send_info(x, "note", d1);
            send_info(x, "velocity", d2);
        } else if ((status & 0xF0) == 0x80 || ((status & 0xF0) == 0x90 && d2 == 0)) {
            /* Note Off */
            send_debug(x, "note_off");
            send_info(x, "note", d1);
        }
    }
}

/* Commands */
static void midilooper_record(t_midilooper *x) {
    /* clear events and start recording from 0 */
    if (x->events) {
        freebytes(x->events, x->cap_events * sizeof(midi_event));
        x->events = NULL;
    }
    x->n_events = 0;
    x->cap_events = 0;
    x->current_tick = 0;
    x->has_loop = 0;
    x->loop_length = 0;
    x->state = RECORDING;
    /* start clock if needed */
    clock_unset(x->x_clock);
    clock_delay(x->x_clock, 1);
    post("midilooper: RECORDING");
    send_debug(x, "recording");
    send_info(x, "state", RECORDING);
}

static void midilooper_play(t_midilooper *x) {
    if (x->state == RECORDING) {
        /* close loop using current tick */
        x->loop_length = x->current_tick;
        if (x->loop_length <= 0) x->loop_length = 1;
        x->has_loop = 1;
    }
    
    /* Always reset the tick position to start from the beginning */
    x->current_tick = 0;
    
    x->state = PLAYING;
    clock_unset(x->x_clock);
    clock_delay(x->x_clock, 1);
    post("midilooper: PLAYING (loop_length %d ms)", x->loop_length);
    send_debug(x, "playing");
    send_info(x, "state", PLAYING);
    send_info(x, "loop_length", x->loop_length);
}

static void midilooper_play_once(t_midilooper *x) {
    if (x->state == RECORDING) {
        /* close loop using current tick */
        x->loop_length = x->current_tick;
        if (x->loop_length <= 0) x->loop_length = 1;
        x->has_loop = 1;
    }
    
    /* Always reset the tick position to start from the beginning */
    x->current_tick = 0;
    
    /* Set state to PLAYING_ONCE for single playback */
    x->state = PLAYING_ONCE;
    clock_unset(x->x_clock);
    clock_delay(x->x_clock, 1);
    post("midilooper: PLAYING ONCE (loop_length %d ms)", x->loop_length);
    send_debug(x, "playing_once");
    send_info(x, "state", PLAYING_ONCE);
    send_info(x, "loop_length", x->loop_length);
}

static void midilooper_overdub(t_midilooper *x) {
    if (x->state == RECORDING) {
        x->loop_length = x->current_tick;
        if (x->loop_length <= 0) x->loop_length = 1;
        x->has_loop = 1;
        x->current_tick = 0;
    }
    x->state = OVERDUBBING;
    clock_unset(x->x_clock);
    clock_delay(x->x_clock, 1);
    post("midilooper: OVERDUBBING (loop_length %d ms)", x->loop_length);
    send_debug(x, "overdubbing");
    send_info(x, "state", OVERDUBBING);
    send_info(x, "loop_length", x->loop_length);
}

static void midilooper_stop(t_midilooper *x) {
    x->state = STOPPED;
    clock_unset(x->x_clock);
    x->current_tick = 0;
    post("midilooper: STOPPED");
    send_debug(x, "stopped");
    send_info(x, "state", STOPPED);
}

static void midilooper_clear(t_midilooper *x) {
    if (x->events) {
        freebytes(x->events, x->cap_events * sizeof(midi_event));
        x->events = NULL;
    }
    x->n_events = 0;
    x->cap_events = 0;
    x->has_loop = 0;
    x->loop_length = 0;
    x->current_tick = 0;
    post("midilooper: CLEARED");
    send_debug(x, "cleared");
    send_info(x, "events", 0);
}

/* constructor and destructor */
static void *midilooper_new(void) {
    t_midilooper *x = (t_midilooper *)pd_new(midilooper_class);
    /* Initialize outlets - right to left order for PD */
    x->x_info_out = outlet_new(&x->x_obj, &s_anything);  /* Info outlet (rightmost) */
    x->x_out = outlet_new(&x->x_obj, &s_list);           /* MIDI outlet (leftmost) */
    
    x->events = NULL;
    x->n_events = 0;
    x->cap_events = 0;
    x->current_tick = 0;
    x->loop_length = 0;
    x->has_loop = 0;
    x->state = STOPPED;
    x->x_clock = clock_new(x, (t_method)midilooper_tick);
    return (void *)x;
}

static void midilooper_free(t_midilooper *x) {
    if (x->events) freebytes(x->events, x->cap_events * sizeof(midi_event));
    if (x->x_clock) clock_free(x->x_clock);
    outlet_free(x->x_out);
    outlet_free(x->x_info_out);
}

/* Get and output current state of the looper */
static void midilooper_get_info(t_midilooper *x) {
    /* Send all current state information */
    send_info(x, "state", x->state);
    send_info(x, "events", x->n_events);
    send_info(x, "loop_length", x->loop_length);
    send_info(x, "has_loop", x->has_loop);
    send_info(x, "tick", x->current_tick);
    
    /* Send human-readable state as debug message */
    switch (x->state) {
        case STOPPED: send_debug(x, "state: stopped"); break;
        case RECORDING: send_debug(x, "state: recording"); break;
        case PLAYING: send_debug(x, "state: playing"); break;
        case OVERDUBBING: send_debug(x, "state: overdubbing"); break;
        case PLAYING_ONCE: send_debug(x, "state: playing_once"); break;
        default: send_debug(x, "state: unknown"); break;
    }
    
    char buf[100];
    sprintf(buf, "events: %d, loop_length: %d ms", x->n_events, x->loop_length);
    send_debug(x, buf);
}

/* setup */
void midilooper_setup(void) {
    midilooper_class = class_new(gensym("midilooper"),
                                 (t_newmethod)midilooper_new,
                                 (t_method)midilooper_free,
                                 sizeof(t_midilooper),
                                 CLASS_DEFAULT, 0);

    class_addlist(midilooper_class, midilooper_list);
    class_addmethod(midilooper_class, (t_method)midilooper_record, gensym("record"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_play, gensym("play"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_play_once, gensym("play_once"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_overdub, gensym("overdub"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_stop, gensym("stop"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_clear, gensym("clear"), 0);
    class_addmethod(midilooper_class, (t_method)midilooper_get_info, gensym("info"), 0);

    post("midilooper: loaded");
}
