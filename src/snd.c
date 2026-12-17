/*
 * Copyright (C) 2026 Neil Rackett
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/*
 * The mixer (see snd.h).
 *
 * DMA sound plays RING samples in ST-RAM over and over, at RATE. snd_update()
 * finds where it plays and mixes from where the last mixing stopped up to a
 * lead ahead of it: enough to cover the frames to come, and no more, as an
 * effect started now is heard only after what is mixed already. The lead
 * grows when frames take long. The stream is read from its file into a
 * ring of its own in any RAM, STREAM_READ bytes at a time, well ahead.
 *
 * The TT's mixer plays at 12517 Hz, and each sample of a 6258 Hz effect
 * twice. The ST's sounds are all converted at 6258 Hz, the rate its mixer
 * plays at, and a sound playing alone is copied into the ring as it is.
 *
 * A plain ST has no DMA sound: it plays a short effect on its YM chip in
 * each sound's place, the kind the converter chose for it, through STDL,
 * which steps the effects on the VBL. It has no narration.
 */
#include "snd.h"
#include <string.h>
#include <stdio.h>
#include <mint/osbind.h>
#if TARGET_ST
#include <stdl/stdl.h>
#endif
#include "data.h"
#include "sprites.h"
#include "sys.h"

#define RATE TT_ST(12517, 6258)    /* the DMA's rate; on an ST every sound's */
#define RING TT_ST(8192L, 4096L)   /* the DMA ring: 0.65 seconds */
#define LEAD_MIN TT_ST(1600, 800)  /* samples mixed ahead of the DMA at least: 0.13 seconds */
#define SBUF TT_ST(65536L, 32768L) /* the stream's ring: 5 seconds of narration */
#define CHUNK 512         /* samples mixed at a time */
#define NCHAN 4
#define STREAM_READ 8192L /* bytes read from its file at a time */

int snd_enabled = 1;
int snd_music_on = 1;

typedef struct {
    const int8_t* p;
    int32_t left;   /* samples still to play, at its own rate */
#if TARGET_TT
    uint8_t half;   /* a 6258 Hz sound: each sample twice */
    uint8_t odd;    /* which of the two */
#endif
    int16_t prio, id;
    uint32_t start; /* HZ200 when it started */
} Chan;

static int8_t* ring;
static int32_t fill;       /* the ring's next sample to mix */
static int32_t last_play;  /* where the DMA was at the last update */
static int32_t last_ahead; /* how far mixing was ahead of it then */
static uint32_t last_hz;
static Chan ch[NCHAN];
static int8_t clamp_tab[2048]; /* a sum -1024..1023 as a sample */

static int8_t* sbuf;
static long sfh = -1;
static int32_t s_read, s_written; /* the stream's samples taken and read in, from its start */
static int s_eof;

/* the music: which track plays, whether the loud ones are wanted, and
 * whether its files are missing; it plays at half volume */
static int music_track = -1, music_battle, music_missing, s_half_volume;
static uint32_t calm_since;

/* The channel of n to play a sound on (busy while left > 0): a free one,
 * else the one playing what matters least (prio), the oldest of those; -1
 * when all matter more, or when the same sound started within 60 ms, so
 * that a volley sounds once */
static int pick_chan(const Chan* c, int n, int id, int prio) {
    int i, pick = -1;
    for (i = 0; i < n; i++)
        if (c[i].left > 0 && c[i].id == id && HZ200 - c[i].start < 12)
            return -1;
    for (i = 0; i < n; i++)
        if (c[i].left <= 0)
            return i;
    for (i = 0; i < n; i++)
        if (c[i].prio <= prio && (pick < 0 || c[i].prio < c[pick].prio ||
                                  (c[i].prio == c[pick].prio && c[i].start < c[pick].start)))
            pick = i;
    return pick;
}

#if TARGET_ST
/* ------------------------------------------------------------ the YM chip */

/* Each kind's steps: a tone's period (0 none), a noise's (1 bright to 31
 * dull, 0 none) and a volume (0 to 15), each step_ms long */
#define P(hz) STDL_YM_PERIOD(hz)
#define TONE(name, ms) {name##_p, name##_v, sizeof name##_v, 0, ms, 0, 0}
#define NOISY(name, ms) {name##_p, name##_v, sizeof name##_v, 0, ms, 0, name##_n}

static const uint16_t click_p[] = {P(1500), P(1000)};
static const uint8_t click_v[] = {11, 7};
static const uint16_t select_p[] = {P(700), P(940), P(1250)};
static const uint8_t select_v[] = {10, 11, 9};
static const uint16_t move_p[] = {P(1250), P(940), P(700)};
static const uint8_t move_v[] = {10, 10, 8};
static const uint16_t device_p[] = {P(260), P(330), P(260)};
static const uint8_t device_v[] = {9, 9, 6};
static const uint16_t cantdo_p[] = {P(160), P(160), 0, P(120), P(120), P(120)};
static const uint8_t cantdo_v[] = {12, 12, 0, 12, 12, 9};
static const uint16_t warning_p[] = {P(880), P(660), P(880), P(660)};
static const uint8_t warning_v[] = {13, 13, 13, 11};
static const uint16_t done_p[] = {P(523), P(659), P(784), P(1047), P(1047)};
static const uint8_t done_v[] = {11, 11, 11, 12, 8};
static const uint16_t nano_p[] = {P(1800), P(2100), P(1800), P(2100)};
static const uint8_t nano_v[] = {7, 6, 5, 4};
static const uint16_t laser_p[] = {P(2500), P(1900), P(1450), P(1100), P(850), P(650)};
static const uint8_t laser_v[] = {13, 12, 10, 8, 6, 4};
static const uint16_t hit_p[] = {0, 0, 0};
static const uint8_t hit_n[] = {2, 4, 7};
static const uint8_t hit_v[] = {11, 8, 5};
static const uint16_t gun_p[] = {P(110), P(90), P(75), P(60), 0};
static const uint8_t gun_n[] = {3, 6, 10, 14, 18};
static const uint8_t gun_v[] = {15, 13, 10, 7, 4};
static const uint16_t rocket_p[] = {0, 0, 0, 0, 0, 0};
static const uint8_t rocket_n[] = {16, 12, 9, 7, 6, 8};
static const uint8_t rocket_v[] = {6, 9, 11, 10, 8, 5};
static const uint16_t small_p[] = {P(80), P(65), 0, 0, 0, 0};
static const uint8_t small_n[] = {6, 9, 12, 15, 18, 22};
static const uint8_t small_v[] = {14, 12, 10, 8, 5, 3};
static const uint16_t medium_p[] = {P(70), P(60), P(50), 0, 0, 0, 0, 0};
static const uint8_t medium_n[] = {5, 8, 11, 14, 17, 20, 24, 28};
static const uint8_t medium_v[] = {15, 14, 12, 10, 8, 6, 4, 2};
static const uint16_t large_p[] = {P(60), P(50), P(45), P(40), 0, 0, 0, 0, 0, 0};
static const uint8_t large_n[] = {4, 6, 9, 12, 15, 18, 21, 24, 27, 31};
static const uint8_t large_v[] = {15, 15, 14, 12, 11, 9, 7, 5, 3, 2};
static const uint16_t nuke_p[] = {P(50), P(50), P(50), P(50), P(45), P(40), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t nuke_n[] = {3, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 26, 28, 30, 31};
static const uint8_t nuke_v[] = {15, 15, 15, 14, 14, 13, 12, 11, 10, 9, 8, 7, 6, 4, 3, 2};

static const STDL_Sfx ym_fx[YM_KINDS] = {
    [YM_CLICK] = TONE(click, 20),     [YM_SELECT] = TONE(select, 30),  [YM_MOVE] = TONE(move, 30),
    [YM_DEVICE] = TONE(device, 30),   [YM_CANTDO] = TONE(cantdo, 40),  [YM_WARNING] = TONE(warning, 80),
    [YM_DONE] = TONE(done, 50),       [YM_NANO] = TONE(nano, 20),      [YM_LASER] = TONE(laser, 20),
    [YM_HIT] = NOISY(hit, 20),        [YM_GUN] = NOISY(gun, 20),       [YM_ROCKET] = NOISY(rocket, 30),
    [YM_SMALL] = NOISY(small, 30),    [YM_MEDIUM] = NOISY(medium, 40), [YM_LARGE] = NOISY(large, 50),
    [YM_NUKE] = NOISY(nuke, 60),
};

#define YM_VOICES 3

static int ym;               /* nonzero on a plain ST, which plays these */
static Chan ym_ch[YM_VOICES]; /* each voice's effect: its kind in id, left nonzero while it plays */

/* As snd_play(), a kind of effect on the YM's three voices */
static void ym_play(int kind, int prio) {
    int v;
    if (kind <= YM_NONE || kind >= YM_KINDS)
        return;
    for (v = 0; v < YM_VOICES; v++)
        ym_ch[v].left = STDL_SfxActive(v);
    v = pick_chan(ym_ch, YM_VOICES, kind, prio);
    if (v < 0 || STDL_PlaySfx(&ym_fx[kind], v) < 0)
        return;
    ym_ch[v].prio = (int16_t)prio;
    ym_ch[v].id = (int16_t)kind;
    ym_ch[v].start = HZ200;
}

#endif

/* ------------------------------------------------------------ the mixer */

int snd_init(void) {
    int i, dma = TT_ST(1, STDL_GetMachineInfo()->has_dma_sound);
    if (!load_sounds(dma))
        return 0;
#if TARGET_ST
    if (!dma) {
        ym = 1; /* a plain ST: YM effects, and the mixer stays idle */
        return 1;
    }
#endif
    for (i = 0; i < 2048; i++) {
        int v = i - 1024;
        clamp_tab[i] = (int8_t)(v < -128 ? -128 : v > 127 ? 127 : v);
    }
    ring = sys_alloc_st(RING);
    sbuf = sys_alloc_any(SBUF);
    if (!ring || !sbuf) {
        ring = 0; /* silent */
        return 1;
    }
    memset(ring, 0, RING);
    fill = 0;
    last_play = 0;
    last_ahead = 0;
    last_hz = HZ200;
    sys_sound_loop(ring, RING, RATE);
    return 1;
}

static void stream_close(void) {
    if (sfh >= 0)
        (void)Fclose((short)sfh);
    sfh = -1;
    s_read = s_written = 0;
    s_eof = 1;
}

void snd_play(int id, int prio) {
    int pick;
    Chan* c;
    if (!snd_enabled || id < 0 || id >= sounds.n)
        return;
#if TARGET_ST
    if (ym) {
        ym_play(sounds.ym[id], prio);
        return;
    }
#endif
#if TARGET_TT
    if (!ring || !sounds.data || (pick = pick_chan(ch, NCHAN, id, prio)) < 0)
        return;
    c = &ch[pick];
    c->p = sounds.data + sounds.ofs[id];
#else
    {
        /* the engine's own held, the rest read as they are wanted */
        const int8_t* p;
        if (!ring || (pick = pick_chan(ch, NCHAN, id, prio)) < 0 ||
            !(p = id < SND_OWN ? sounds.held[id] : spr_sound(id)))
            return;
        c = &ch[pick];
        c->p = p;
    }
#endif
    c->left = (int32_t)sounds.len[id];
#if TARGET_TT
    c->half = !sounds.rate[id];
    c->odd = 0;
#endif
    c->prio = (int16_t)prio;
    c->id = (int16_t)id;
    c->start = HZ200;
}

#if TARGET_ST
int snd_playing(int id) {
    int i;
    for (i = 0; i < NCHAN; i++)
        if (ch[i].left > 0 && ch[i].id == id)
            return 1;
    return 0;
}

void snd_drop(int id) {
    int i;
    for (i = 0; i < NCHAN; i++)
        if (ch[i].id == id)
            ch[i].left = 0;
}
#endif

/* Reads more of the stream's file when its ring has room */
static void stream_read(void) {
    while (sfh >= 0 && !s_eof && s_written - s_read <= SBUF - STREAM_READ) {
        long got = data_read(sfh, STREAM_READ, sbuf + (s_written & (SBUF - 1)));
        if (got > 0)
            s_written += got;
        if (got < STREAM_READ)
            s_eof = 1;
    }
}

int snd_stream_file(const char* name) {
    stream_close();
    if (!snd_enabled || !ring)
        return 0;
    sfh = data_open(name);
    if (sfh < 0)
        return 0;
    s_eof = 0;
    s_half_volume = 0;
    stream_read();
    return 1;
}

int snd_stream_busy(void) {
    return sfh >= 0 && !(s_eof && s_read >= s_written);
}

/* d[i] = t[a[i]]: t is clamp_tab's middle */
static inline void clamp_samples(int8_t* d, const int16_t* a, const int8_t* t, int n) {
    __asm__ volatile("subq.w #1,%2\n"
                     "1:\tmove.w (%1)+,%%d0\n\t"
                     "move.b (%3,%%d0.w),(%0)+\n\t"
                     "dbra %2,1b"
                     : "+a"(d), "+a"(a), "+d"(n)
                     : "a"(t)
                     : "d0", "memory");
}

/* The mixer's inner loops, each for n > 0 samples: GCC's take half as many
 * instructions again, and three times as many for a 6258 Hz sound */

/* a[i] = s[i], or s[i] >> 1 when halved */
static inline void put_samples(int16_t* a, const int8_t* s, int n, int halved) {
    if (halved)
        __asm__ volatile("subq.w #1,%2\n"
                         "1:\tmove.b (%1)+,%%d0\n\t"
                         "asr.b #1,%%d0\n\t"
                         "ext.w %%d0\n\t"
                         "move.w %%d0,(%0)+\n\t"
                         "dbra %2,1b"
                         : "+a"(a), "+a"(s), "+d"(n)
                         :
                         : "d0", "memory");
    else
        __asm__ volatile("subq.w #1,%2\n"
                         "1:\tmove.b (%1)+,%%d0\n\t"
                         "ext.w %%d0\n\t"
                         "move.w %%d0,(%0)+\n\t"
                         "dbra %2,1b"
                         : "+a"(a), "+a"(s), "+d"(n)
                         :
                         : "d0", "memory");
}

/* a[i] += s[i] */
static inline void add_samples(int16_t* a, const int8_t* s, int n) {
    __asm__ volatile("subq.w #1,%2\n"
                     "1:\tmove.b (%1)+,%%d0\n\t"
                     "ext.w %%d0\n\t"
                     "add.w %%d0,(%0)+\n\t"
                     "dbra %2,1b"
                     : "+a"(a), "+a"(s), "+d"(n)
                     :
                     : "d0", "memory");
}

/* The n samples mixed in acc (or silence, when nothing was) into the ring
 * from fill on, in two runs at most, and fill moved past them */
static inline void to_ring(const int16_t* acc, int n, int mixed) {
    int8_t* d = ring + fill;
    int first = RING - fill < n ? (int)(RING - fill) : n;
    if (!mixed) {
        memset(d, 0, (size_t)first);
        memset(ring, 0, (size_t)(n - first));
    } else {
        const int8_t* ct = clamp_tab + 1024;
        if (first > 0)
            clamp_samples(d, acc, ct, first);
        if (n > first)
            clamp_samples(ring, acc + first, ct, n - first);
    }
    fill = (fill + n) & (RING - 1);
}

#if TARGET_TT
/* a[2i] += s[i] and a[2i + 1] += s[i], for n pairs */
static inline void add_doubled(int16_t* a, const int8_t* s, int n) {
    __asm__ volatile("subq.w #1,%2\n"
                     "1:\tmove.b (%1)+,%%d0\n\t"
                     "ext.w %%d0\n\t"
                     "add.w %%d0,(%0)+\n\t"
                     "add.w %%d0,(%0)+\n\t"
                     "dbra %2,1b"
                     : "+a"(a), "+a"(s), "+d"(n)
                     :
                     : "d0", "memory");
}

/* Mixes n samples (n <= CHUNK) into the ring from fill on, wrapping. The
 * stream and four effects sum to within -640..639, inside clamp_tab. */
static void mix(int n) {
    int16_t acc[CHUNK];
    int i, k, any = 0;
    /* the stream, in runs up to its ring's end */
    if (snd_stream_busy()) {
        int32_t have = s_written - s_read;
        int m = have < n ? (int)have : n, done = 0;
        while (done < m) {
            int32_t r = s_read & (SBUF - 1);
            int run = m - done < SBUF - r ? m - done : (int)(SBUF - r);
            put_samples(acc + done, sbuf + r, run, s_half_volume);
            s_read += run;
            done += run;
        }
        for (i = m; i < n; i++)
            acc[i] = 0;
        if (s_eof && s_read >= s_written)
            stream_close();
        any = 1;
    } else {
        memset(acc, 0, n * sizeof acc[0]);
    }
    /* the effects */
    for (k = 0; k < NCHAN; k++) {
        Chan* c = &ch[k];
        const int8_t* p;
        if (c->left <= 0)
            continue;
        any = 1;
        p = c->p;
        if (!c->half) {
            int m = c->left < n ? (int)c->left : n;
            add_samples(acc, p, m);
            c->p += m;
            c->left -= m;
        } else {
            /* each sample twice: once more if it has been once already,
             * then in pairs, then the first of the next pair */
            int pairs;
            i = 0;
            if (c->odd) {
                acc[i++] += *p++;
                c->left--;
                c->odd = 0;
            }
            pairs = (n - i) >> 1;
            if (pairs > c->left)
                pairs = (int)c->left;
            if (pairs > 0) {
                add_doubled(acc + i, p, pairs);
                i += pairs * 2;
                p += pairs;
                c->left -= pairs;
            }
            if (i < n && c->left > 0) {
                acc[i] += *p;
                c->odd = 1;
            }
            c->p = p;
        }
    }
    to_ring(acc, n, any);
}

#else
/* Copies n samples of one sound into the ring from fill on, wrapping, and
 * silence after its m */
static void copy_one(const int8_t* p, int m, int n) {
    int first = RING - fill < n ? (int)(RING - fill) : n, k = m < first ? m : first;
    memcpy(ring + fill, p, (size_t)k);
    memset(ring + fill + k, 0, (size_t)(first - k));
    if (n > first) {
        k = m - first > 0 ? m - first : 0;
        memcpy(ring, p + first, (size_t)k);
        memset(ring + k, 0, (size_t)(n - first - k));
    }
}

/* Mixes n samples (n <= CHUNK) into the ring from fill on, wrapping. The
 * stream and four effects sum to within -640..639, inside clamp_tab; a
 * sound alone is copied as it is. */
static void mix(int n) {
    int16_t acc[CHUNK];
    int i, k, filled = 0, sources = 0, alone = -1;
    for (k = 0; k < NCHAN; k++)
        if (ch[k].left > 0) {
            sources++;
            alone = k;
        }
    if (snd_stream_busy()) {
        int32_t have = s_written - s_read;
        int m = have < n ? (int)have : n, done = 0;
        if (!sources && SBUF - (s_read & (SBUF - 1)) >= m) {
            /* the narration alone, in one run of its ring */
            copy_one(sbuf + (s_read & (SBUF - 1)), m, n);
            s_read += m;
            if (s_eof && s_read >= s_written)
                stream_close();
            fill = (fill + n) & (RING - 1);
            return;
        }
        while (done < m) {
            int32_t r = s_read & (SBUF - 1);
            int run = m - done < SBUF - r ? m - done : (int)(SBUF - r);
            put_samples(acc + done, sbuf + r, run, 0);
            s_read += run;
            done += run;
        }
        for (i = m; i < n; i++)
            acc[i] = 0;
        if (s_eof && s_read >= s_written)
            stream_close();
        filled = 1;
    } else if (sources == 1) {
        /* one effect alone */
        Chan* c = &ch[alone];
        int m = c->left < n ? (int)c->left : n;
        copy_one(c->p, m, n);
        c->p += m;
        c->left -= m;
        fill = (fill + n) & (RING - 1);
        return;
    }
    /* the effects */
    for (k = 0; k < NCHAN; k++) {
        Chan* c = &ch[k];
        int m;
        if (c->left <= 0)
            continue;
        m = c->left < n ? (int)c->left : n;
        if (filled) {
            add_samples(acc, c->p, m);
        } else {
            put_samples(acc, c->p, m, 0);
            for (i = m; i < n; i++)
                acc[i] = 0;
            filled = 1;
        }
        c->p += m;
        c->left -= m;
    }
    to_ring(acc, n, filled);
}

#endif

void snd_update(void) {
    int32_t play, ahead, elapsed, lead;
    uint32_t now = HZ200, dt = now - last_hz;
    if (!snd_enabled)
        snd_stop();
    if (!ring)
        return;
    last_hz = now;
    stream_read();
    play = sys_sound_pos();
    elapsed = (play - last_play) & (RING - 1);
    ahead = (fill - play) & (RING - 1);
    /* what the DMA played since is silenced, so that a wait without an
     * update (a disk read) plays silence, not the ring over again */
    if (elapsed) {
        int32_t first = RING - last_play < elapsed ? RING - last_play : elapsed;
        memset(ring + last_play, 0, (size_t)first);
        memset(ring, 0, (size_t)(elapsed - first));
    }
    if (elapsed > last_ahead) {
        /* the DMA passed what was mixed: start again just ahead of it */
        fill = (play + 64) & (RING - 1);
        ahead = 64;
    }
    /* enough for the next frames: twice the last one's time, at least LEAD_MIN */
    lead = (int32_t)(dt > 40 ? 40 : dt) * RATE / 100;
    if (lead < LEAD_MIN)
        lead = LEAD_MIN;
    if (lead > RING - 1024)
        lead = RING - 1024;
    while (ahead < lead) {
        int n = lead - ahead > CHUNK ? CHUNK : (int)(lead - ahead);
        mix(n);
        ahead += n;
    }
    last_play = play;
    last_ahead = ahead;
}

void snd_silence(void) {
    snd_stop();
    if (ring)
        memset(ring, 0, RING);
}

void snd_stop(void) {
    int i;
#if TARGET_ST
    if (ym && STDL_SfxActive(-1))
        STDL_StopSfx(-1);
#endif
    for (i = 0; i < NCHAN; i++)
        ch[i].left = 0;
    stream_close();
    music_track = -1;
}

/* A track of a kind, other than the one that played, chosen at random */
static int pick_track(int kind) {
    static uint32_t seed = 7;
    int i, n = 0, pick;
    for (i = 0; i < ntracks; i++)
        if (tracks[i].kind == kind && i != music_track)
            n++;
    if (!n)
        return music_track;
    seed = seed * 1103515245UL + 12345UL + HZ200;
    pick = (int)((seed >> 16) % (uint32_t)n);
    for (i = 0; i < ntracks; i++)
        if (tracks[i].kind == kind && i != music_track && !pick--)
            return i;
    return -1;
}

void snd_music(int battle) {
    char name[16];
    int want, t;
    if (!ntracks || !snd_enabled || !snd_music_on || !ring || music_missing)
        return;
    if (battle) {
        music_battle = 1;
        calm_since = HZ200;
    } else if (music_battle && HZ200 - calm_since > 200 * 30) {
        music_battle = 0; /* half a minute without fighting */
    }
    want = music_battle;
    /* a battle cuts a calm track short; calm waits for a loud one to end */
    if (snd_stream_busy() && music_track >= 0 && !(want && !tracks[music_track].kind))
        return;
    t = pick_track(want);
    if (t < 0)
        return;
    sprintf(name, "MUSIC%02d.SND", tracks[t].num);
    if (snd_stream_file(name)) {
        s_half_volume = 1;
        music_track = t;
    } else {
        music_missing = 1;
    }
}
