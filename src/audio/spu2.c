#include "audio/spu2.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "audio/vag.h"

#define NW_SPU2_ENV_MAX 0x7fff
#define NW_SPU2_TICK 768         /* IOP cycles a sample */
#define NW_SPU2_WORD_MASK 0xfffffu /* sound RAM in 16-bit words */
#define NW_SPU2_BLOCK_MASK 0xffff8u
#define NW_SPU2_ALL_VOICES 0xffffffu
#define NW_SPU2_FIFO 32
#define NW_SPU2_BATCH 256
#define NW_SPU2_FIR_TAPS 39
#define NW_SPU2_FIR_RING 64

static const int16_t nw_spu2_gauss[256][4] = {
#include "audio/spu2_gauss.inc"
};

/* PCSX2's half-band filter for the reverb's 24 kHz (ReverbResample.cpp reference), from its middle out: the taps between
 * these are 0, and both sides are the same. The way up takes it doubled. */
#define NW_SPU2_FIR_MIDDLE 16384
static const int16_t nw_spu2_fir[NW_SPU2_FIR_TAPS / 4 + 1] = { 10246, -2960, 1332, -616, 266, -103, 35, -10, 2, -1 };

/* The reverb's address registers (in words) and volumes, each in register order. */
enum {
    NW_REVB_APF1_SIZE, NW_REVB_APF2_SIZE, NW_REVB_SAME_L_DST, NW_REVB_SAME_R_DST, NW_REVB_COMB1_L_SRC,
    NW_REVB_COMB1_R_SRC, NW_REVB_COMB2_L_SRC, NW_REVB_COMB2_R_SRC, NW_REVB_SAME_L_SRC, NW_REVB_SAME_R_SRC,
    NW_REVB_DIFF_L_DST, NW_REVB_DIFF_R_DST, NW_REVB_COMB3_L_SRC, NW_REVB_COMB3_R_SRC, NW_REVB_COMB4_L_SRC,
    NW_REVB_COMB4_R_SRC, NW_REVB_DIFF_L_SRC, NW_REVB_DIFF_R_SRC, NW_REVB_APF1_L_DST, NW_REVB_APF1_R_DST,
    NW_REVB_APF2_L_DST, NW_REVB_APF2_R_DST, NW_REVB_ADDRS
};
enum {
    NW_REVB_IIR_VOL, NW_REVB_COMB1_VOL, NW_REVB_COMB2_VOL, NW_REVB_COMB3_VOL, NW_REVB_COMB4_VOL, NW_REVB_WALL_VOL,
    NW_REVB_APF1_VOL, NW_REVB_APF2_VOL, NW_REVB_IN_COEF_L, NW_REVB_IN_COEF_R, NW_REVB_VOLS
};

/* PCSX2 V_ADSR::PHASE_* */
enum { NW_ADSR_STOPPED, NW_ADSR_ATTACK, NW_ADSR_DECAY, NW_ADSR_SUSTAIN, NW_ADSR_RELEASE };

typedef struct NwSpu2Voice {
    uint16_t param[16]; /* by register (entry >> 8) */
    uint32_t start;     /* SSA, LSAX and NAX, in words; NAX is the word the decoder reads next */
    uint32_t loop;
    uint32_t next;
    bool loop_set;      /* LSAX written since the key-on: START flags leave it */
    uint8_t flags;      /* the loop flags of the block at NAX */
    uint32_t sp;        /* the pitch counter, 12 fraction bits */
    uint32_t decoded;   /* samples decoded and played since the key-on */
    uint32_t played;
    uint8_t phase;
    uint32_t counter;
    int32_t level; /* ENVX */
    int32_t vol[2]; /* VOLL and VOLR as they apply, and their sweeps' counters */
    uint32_t vol_counter[2];
    NwAdpcm adpcm;
    bool block_ready;
    int16_t pcm[NW_ADPCM_SAMPLES];
    int16_t fifo[NW_SPU2_FIFO + 4]; /* its start once more, so four in a row are in one piece */
} NwSpu2Voice;

typedef struct NwSpu2Core {
    NwSpu2Voice voice[NW_SPU2_VOICES];
    uint16_t param[16];
    uint32_t sw[32];
    uint32_t key_on;    /* KON and KOFF for the next sample */
    uint32_t key_off;
    uint32_t addr[4]; /* ESA, EEA, TSA, IRQA */
    uint16_t attr[8]; /* core attributes by (entry >> 1) */
    NwSpu2Effect effect;
    uint32_t revb_addr[NW_REVB_ADDRS];
    int16_t revb_vol[NW_REVB_VOLS];
    int16_t revb_down[2][2 * NW_SPU2_FIR_RING]; /* each ring twice over, so the filter reads it in one piece */
    int16_t revb_up[2][2 * NW_SPU2_FIR_RING];
    unsigned revb_pos;
} NwSpu2Core;

static struct {
    NwSpu2Core core[2];
} spu;

static NwSpu2Presets nw_spu2_presets;
static SDL_AtomicInt nw_spu2_cut[2 * NW_SPU2_VOICES]; /* NW_SPU2_UNITY less the port's gain */

typedef struct NwSpu2Fade {
    bool armed, on;
    uint32_t quiet, rise, at;
} NwSpu2Fade;
static NwSpu2Fade nw_spu2_fade[2 * NW_SPU2_VOICES];

/* How far the SPU ran, the cycle of its last sample and the samples so far (PCSX2's Cycles). */
static struct {
    uint64_t cycle;
    uint64_t sample;
    uint32_t ticks;
} nw_spu2_clock;

static uint8_t nw_spu2_mem[NW_SPU2_RAM];

static struct {
    NwSpu2Output out;
    void *out_user;
    NwSpu2Tap tap;
    void *tap_user;
    int16_t frames[NW_SPU2_BATCH * 2];
    unsigned count;
} nw_spu2_io;

static unsigned nw_spu2_reg(uint16_t entry)
{
    return (entry >> 8) & 0x1f;
}

/* libsd's InitVoices and InitCoreVolume: every voice dry and wet, core 0 into core 1 at full volume. */
void nw_spu2_init(void)
{
    memset(&spu, 0, sizeof(spu));
    memset(nw_spu2_fade, 0, sizeof(nw_spu2_fade));
    for (int c = 0; c < 2; c++) {
        uint32_t *sw = spu.core[c].sw;
        sw[nw_spu2_reg(NW_SD_S_VMIXL)] = sw[nw_spu2_reg(NW_SD_S_VMIXR)] = NW_SPU2_ALL_VOICES;
        sw[nw_spu2_reg(NW_SD_S_VMIXEL)] = sw[nw_spu2_reg(NW_SD_S_VMIXER)] = NW_SPU2_ALL_VOICES;
    }
    spu.core[0].param[nw_spu2_reg(NW_SD_P_MMIX)] = 0xff0;
    spu.core[1].param[nw_spu2_reg(NW_SD_P_MMIX)] = 0xffc;
    spu.core[1].param[nw_spu2_reg(NW_SD_P_AVOLL)] = spu.core[1].param[nw_spu2_reg(NW_SD_P_AVOLR)] = 0x7fff;
}

void nw_spu2_set_presets(const NwSpu2Presets *presets)
{
    if (presets) {
        nw_spu2_presets = *presets;
    } else {
        memset(&nw_spu2_presets, 0, sizeof(nw_spu2_presets));
    }
}

void nw_spu2_set_output(NwSpu2Output out, void *user)
{
    nw_spu2_io.out = out;
    nw_spu2_io.out_user = user;
    nw_spu2_io.count = 0;
}

void nw_spu2_set_gain(unsigned voice, int gain)
{
    if (voice < 2 * NW_SPU2_VOICES) {
        SDL_SetAtomicInt(&nw_spu2_cut[voice], NW_SPU2_UNITY - SDL_clamp(gain, 0, NW_SPU2_UNITY));
    }
}

void nw_spu2_fade_in(unsigned voice, uint32_t quiet, uint32_t rise)
{
    if (voice < 2 * NW_SPU2_VOICES) {
        nw_spu2_fade[voice] = (NwSpu2Fade){ .armed = true, .quiet = quiet, .rise = rise };
    }
}

bool nw_spu2_voice_lead_in(unsigned voice)
{
    if (voice >= 2 * NW_SPU2_VOICES) {
        return false;
    }
    const NwSpu2Fade *fade = &nw_spu2_fade[voice];
    return fade->on && fade->at < fade->quiet;
}

static int32_t nw_spu2_faded(NwSpu2Fade *f, int32_t value)
{
    uint32_t at = f->at++;
    if (at < f->quiet) {
        return 0;
    }
    at -= f->quiet;
    if (at >= f->rise) {
        f->on = false;
        return value;
    }
    return (int32_t)((int64_t)value * at * at / ((int64_t)f->rise * f->rise));
}

void nw_spu2_set_tap(NwSpu2Tap tap, void *user)
{
    nw_spu2_io.tap = tap;
    nw_spu2_io.tap_user = user;
}

static NwSpu2Voice *nw_spu2_voice(uint16_t entry)
{
    unsigned voice = (entry >> 1) & 0x1f;
    return voice < NW_SPU2_VOICES ? &spu.core[entry & 1].voice[voice] : NULL;
}

uint32_t nw_spu2_voice_samples(unsigned voice)
{
    return voice < 2 * NW_SPU2_VOICES ? spu.core[voice / NW_SPU2_VOICES].voice[voice % NW_SPU2_VOICES].played : 0;
}

static uint16_t *nw_spu2_param(uint16_t entry)
{
    if (entry & 0x80) {
        return &spu.core[entry & 1].param[nw_spu2_reg(entry) & 0xf];
    }
    NwSpu2Voice *v = nw_spu2_voice(entry);
    return v ? &v->param[nw_spu2_reg(entry) & 0xf] : NULL;
}

/* A voice's VOLL or VOLR applies at once when fixed (V_VolumeSlide::RegSet); a sweep starts from where it is. */
void nw_spu2_set_param(uint16_t entry, uint16_t value)
{
    uint16_t *p = nw_spu2_param(entry);
    if (p) {
        *p = value;
    }
    unsigned reg = nw_spu2_reg(entry);
    NwSpu2Voice *v = entry & 0x80 ? NULL : nw_spu2_voice(entry);
    if (v && reg <= nw_spu2_reg(NW_SD_VP_VOLR) && !(value & 0x8000)) {
        v->vol[reg] = (int16_t)(uint16_t)(value << 1);
    }
}

uint16_t nw_spu2_get_param(uint16_t entry)
{
    if (!(entry & 0x80) && nw_spu2_reg(entry) == nw_spu2_reg(NW_SD_VP_ENVX)) {
        const NwSpu2Voice *v = nw_spu2_voice(entry);
        return v ? (uint16_t)v->level : 0;
    }
    const uint16_t *p = nw_spu2_param(entry);
    return p ? *p : 0;
}

/* KON and KOFF wait for the next sample; writes before then add up (PCSX2 keeps the last). Writing ENDX clears it. */
void nw_spu2_set_switch(uint16_t entry, uint32_t value)
{
    NwSpu2Core *c = &spu.core[entry & 1];
    unsigned reg = nw_spu2_reg(entry);
    value &= (1u << NW_SPU2_VOICES) - 1;
    if (reg == nw_spu2_reg(NW_SD_S_KON)) {
        c->key_on |= value;
    } else if (reg == nw_spu2_reg(NW_SD_S_KOFF)) {
        c->key_off |= value;
    } else {
        c->sw[reg] = reg == nw_spu2_reg(NW_SD_S_ENDX) ? 0 : value;
    }
}

/* Keyed on, its first sample still to come. */
bool nw_spu2_keyed(unsigned core, unsigned voice)
{
    return spu.core[core].key_on >> voice & 1;
}

uint32_t nw_spu2_get_switch(uint16_t entry)
{
    return spu.core[entry & 1].sw[nw_spu2_reg(entry)];
}

void nw_spu2_set_addr(uint16_t entry, uint32_t addr)
{
    unsigned reg = (entry >> 8) & 0x3f;
    if (!(entry & 0x40)) {
        if (reg >= 0x1c && reg < 0x20) {
            spu.core[entry & 1].addr[reg - 0x1c] = addr;
        }
        return;
    }
    NwSpu2Voice *v = nw_spu2_voice(entry);
    uint32_t words = (addr >> 1) & NW_SPU2_BLOCK_MASK;
    if (!v) {
        return;
    }
    if (reg == NW_SD_VA_SSA >> 8) {
        v->start = words;
    } else if (reg == NW_SD_VA_LSAX >> 8) {
        v->loop = words;
        v->loop_set = true;
    } else if (reg == NW_SD_VA_NAX >> 8) {
        v->next = words | 1;
    }
}

uint32_t nw_spu2_get_addr(uint16_t entry)
{
    unsigned reg = (entry >> 8) & 0x3f;
    if (!(entry & 0x40)) {
        return reg >= 0x1c && reg < 0x20 ? spu.core[entry & 1].addr[reg - 0x1c] : 0;
    }
    const NwSpu2Voice *v = nw_spu2_voice(entry);
    if (!v) {
        return 0;
    }
    if (reg == NW_SD_VA_SSA >> 8) {
        return v->start << 1;
    }
    if (reg == NW_SD_VA_LSAX >> 8) {
        return v->loop << 1;
    }
    return reg == NW_SD_VA_NAX >> 8 ? v->next << 1 : 0;
}

void nw_spu2_set_core_attr(uint16_t entry, uint16_t value)
{
    spu.core[entry & 1].attr[(entry >> 1) & 7] = value;
}

uint16_t nw_spu2_get_core_attr(uint16_t entry)
{
    return spu.core[entry & 1].attr[(entry >> 1) & 7];
}

/* The work area in words: from ESA to the end of EEA's 64K words. */
static uint32_t nw_spu2_esa(const NwSpu2Core *c)
{
    return (c->addr[0] >> 1) & NW_SPU2_WORD_MASK;
}

static uint32_t nw_spu2_eea(const NwSpu2Core *c)
{
    return ((c->addr[1] >> 17) << 16 | 0xffff) & NW_SPU2_WORD_MASK;
}

/* libsd clears a mode's area below EEA by DMA; here at once. */
static void nw_spu2_clear_work(const NwSpu2Core *c, int mode)
{
    uint32_t end = nw_spu2_eea(c) + 1, words = nw_spu2_presets.size[mode] * 4;
    if (mode != 0 && words <= end) {
        memset(nw_spu2_mem + (end - words) * 2, 0, words * 2);
    }
}

/* The old mode's area is cleared before the register writes if effects were on, the new one's after. */
void nw_spu2_set_effect_attr(int core, const NwSpu2Effect *attr)
{
    NwSpu2Core *c = &spu.core[core & 1];
    unsigned mode = (unsigned)attr->mode & ~0x100u, old = (unsigned)c->effect.mode;
    bool clear = attr->mode & 0x100;

    if (mode >= NW_SPU2_REVERB_MODES) {
        return;
    }
    NwSpu2Preset p = nw_spu2_presets.mode[mode];
    bool echo = mode == 7 || mode == 8;
    c->effect = (NwSpu2Effect){ (int)mode, attr->depth_L, attr->depth_R, echo ? attr->delay : 0,
                                echo ? attr->feedback : 0 };
    if (echo) {
        uint16_t d = (uint16_t)((attr->delay + 1) << 5);
        p.reg[10] = (uint16_t)(2 * d - p.reg[0]);
        p.reg[11] = (uint16_t)(d - p.reg[1]);
        p.reg[16] = (uint16_t)(p.reg[17] + d);
        p.reg[12] = (uint16_t)(p.reg[13] + d);
        p.reg[27] = (uint16_t)(p.reg[29] + d);
        p.reg[26] = (uint16_t)(p.reg[28] + d);
        p.reg[7] = (uint16_t)(attr->feedback * 258);
    }
    if (clear && nw_spu2_get_core_attr((uint16_t)(core | NW_SD_C_EFFECT_ENABLE))) {
        nw_spu2_clear_work(c, (int)old);
    }
    c->param[nw_spu2_reg(NW_SD_P_EVOLL)] = (uint16_t)attr->depth_L;
    c->param[nw_spu2_reg(NW_SD_P_EVOLR)] = (uint16_t)attr->depth_R;
    for (int i = 0; i < NW_SPU2_REVERB_REGS; i++) {
        if (p.mask && !(p.mask >> i & 1)) {
            continue;
        }
        if (i < 2 || (i >= 10 && i < 30)) {
            c->revb_addr[i < 2 ? i : i - 8] = (uint32_t)p.reg[i] << 2;
        } else {
            c->revb_vol[i < 10 ? i - 2 : i - 22] = (int16_t)p.reg[i];
        }
    }
    uint32_t esa = nw_spu2_eea(c) + 1 - nw_spu2_presets.size[mode] * 4;
    c->addr[0] = (esa & NW_SPU2_WORD_MASK) << 1;
    if (clear) {
        nw_spu2_clear_work(c, (int)mode);
    }
}

NwSpu2Effect nw_spu2_get_effect_attr(int core)
{
    return spu.core[core & 1].effect;
}

void nw_spu2_voice_trans(uint32_t spu_addr, const void *src, uint32_t size)
{
    if (spu_addr < NW_SPU2_RAM) {
        memcpy(nw_spu2_mem + spu_addr, src, size < NW_SPU2_RAM - spu_addr ? size : NW_SPU2_RAM - spu_addr);
    }
}

const uint8_t *nw_spu2_ram(void)
{
    return nw_spu2_mem;
}

static void nw_spu2_stop(NwSpu2Voice *v)
{
    v->level = 0;
    v->phase = NW_ADSR_STOPPED;
}

/* At the start of a sample, KOFF releases, then KON starts from SSA with the envelope at 0. */
static void nw_spu2_keys(NwSpu2Core *c)
{
    if (!(c->key_on | c->key_off)) {
        return;
    }
    for (unsigned i = 0; i < NW_SPU2_VOICES; i++) {
        NwSpu2Voice *v = &c->voice[i];
        if ((c->key_off >> i & 1) && v->phase != NW_ADSR_STOPPED) {
            v->phase = NW_ADSR_RELEASE;
            v->counter = 0;
        }
        if (c->key_on >> i & 1) {
            NwSpu2Fade *f = &nw_spu2_fade[(c - spu.core) * NW_SPU2_VOICES + i];
            f->on = f->armed;
            f->armed = false;
            f->at = 0;
            v->phase = NW_ADSR_ATTACK;
            v->counter = 0;
            v->level = 0;
            v->loop_set = false;
            v->sp = 0;
            v->flags = 0;
            v->next = v->start | 1;
            v->decoded = v->played = 0;
            v->adpcm = (NwAdpcm){ 0, 0 };
            v->block_ready = false;
        }
    }
    c->sw[nw_spu2_reg(NW_SD_S_ENDX)] &= ~c->key_on;
    c->key_on = c->key_off = 0;
}

/* PCSX2 DecodeSamples, up to 16 samples ahead; without REPEAT the voice ends, its address still moving. */
static void nw_spu2_decode(NwSpu2Core *c, unsigned i)
{
    NwSpu2Voice *v = &c->voice[i];
    uint32_t block = v->next & NW_SPU2_BLOCK_MASK;
    v->flags = nw_spu2_mem[block * 2 + 1];
    if ((v->flags & NW_ADPCM_START) && !v->loop_set) {
        v->loop = block;
    }
    if ((int32_t)(v->decoded - v->played) > 12) {
        return;
    }
    if (v->phase != NW_ADSR_STOPPED) {
        if (!v->block_ready) {
            nw_adpcm_block(&v->adpcm, nw_spu2_mem + block * 2, v->pcm);
            v->block_ready = true;
        }
        const int16_t *s = v->pcm + ((v->next & 7) - 1) * 4;
        for (unsigned k = 0; k < 4; k++) {
            v->fifo[(v->decoded + k) % NW_SPU2_FIFO] = s[k];
        }
        if (v->decoded % NW_SPU2_FIFO == 0) {
            memcpy(v->fifo + NW_SPU2_FIFO, v->fifo, 4 * sizeof(*v->fifo));
        }
        if (nw_spu2_io.tap) {
            nw_spu2_io.tap(nw_spu2_io.tap_user, (unsigned)(c - spu.core) * NW_SPU2_VOICES + i, s);
        }
    }
    v->decoded += 4;
    v->next = (v->next + 1) & NW_SPU2_WORD_MASK;
    if ((v->next & 7) == 0) {
        if (v->flags & NW_ADPCM_END) {
            c->sw[nw_spu2_reg(NW_SD_S_ENDX)] |= 1u << i;
            v->next = v->loop;
            if (!(v->flags & NW_ADPCM_REPEAT)) {
                nw_spu2_stop(v);
            }
        }
        v->next = (v->next + 1) & NW_SPU2_WORD_MASK; /* past the header */
        v->block_ready = false;
    }
}

/* One envelope step (PCSX2 V_ADSR::Calculate); false once the release is done or the sustain reached 0. *inc: what it
 * adds to the counter. */
static bool nw_spu2_envelope(NwSpu2Voice *v, uint32_t *inc)
{
    unsigned a1 = v->param[nw_spu2_reg(NW_SD_VP_ADSR1)], a2 = v->param[nw_spu2_reg(NW_SD_VP_ADSR2)];
    bool decr = true, exp = true;
    int shift, step = -8;
    int32_t target = 0;

    switch (v->phase) {
    case NW_ADSR_ATTACK:
        decr = false;
        exp = a1 >> 15;
        shift = a1 >> 10 & 0x1f;
        step = 7 - (int)(a1 >> 8 & 3);
        target = NW_SPU2_ENV_MAX;
        break;
    case NW_ADSR_DECAY:
        shift = a1 >> 4 & 0xf;
        target = (int32_t)((a1 & 0xf) + 1) << 11;
        break;
    case NW_ADSR_SUSTAIN:
        decr = a2 >> 14 & 1;
        exp = a2 >> 15;
        shift = a2 >> 8 & 0x1f;
        step = 7 - (int)(a2 >> 6 & 3);
        if (decr) {
            step = ~step;
        }
        break;
    default:
        exp = a2 >> 5 & 1;
        shift = a2 & 0x1f;
        break;
    }
    uint32_t counter_inc = 0x8000u >> (shift > 11 ? shift - 11 : 0);
    int32_t level_inc = step * (1 << (shift < 11 ? 11 - shift : 0));
    if (exp && !decr && v->level > 0x6000) {
        counter_inc >>= 2;
    }
    if (exp && decr) {
        level_inc = (int16_t)((level_inc * v->level) >> 15);
    }
    *inc = counter_inc ? counter_inc : 1;
    v->counter += *inc;
    if (v->counter >= 0x8000) {
        v->counter = 0;
        v->level += level_inc;
        v->level = v->level < 0 ? 0 : v->level > NW_SPU2_ENV_MAX ? NW_SPU2_ENV_MAX : v->level;
    }
    if (v->phase == NW_ADSR_SUSTAIN) {
        return v->level != 0;
    }
    if (decr ? v->level <= target : v->level >= target) {
        v->phase++;
    }
    return v->phase <= NW_ADSR_RELEASE;
}

/* The 4 samples from the read position, weighted by the pitch counter's phase (GetVoiceValues). */
static inline int32_t nw_spu2_interpolate(const int16_t *fifo, uint32_t played, uint32_t sp)
{
    const int16_t *g = nw_spu2_gauss[(sp & 0xff0) >> 4], *x = fifo + played % NW_SPU2_FIFO;
    return ((g[0] * x[0]) >> 15) + ((g[1] * x[1]) >> 15) + ((g[2] * x[2]) >> 15) + ((g[3] * x[3]) >> 15);
}

/* A fixed volume register (bit 15 clear; the IRX's master volumes never sweep) as V_VolumeSlide::RegSet scales it. */
static int32_t nw_spu2_volume(uint16_t reg)
{
    return (int16_t)(uint16_t)(reg << 1);
}

static int32_t nw_spu2_clamp(int32_t x)
{
    return x < -0x8000 ? -0x8000 : x > 0x7fff ? 0x7fff : x;
}

/* PCSX2 V_VolumeSlide::Update; the EE sweeps when surround negates a looping sound's right volume. */
static void nw_spu2_sweep(uint16_t reg, int32_t *value, uint32_t *counter)
{
    if (!(reg & 0x8000)) {
        return;
    }
    int rate = reg & 3, shift = reg >> 2 & 0x1f, step = 7 - rate;
    bool phase = reg >> 12 & 1, down = reg >> 13 & 1, exp = reg >> 14 & 1;
    if (down) {
        step = ~step;
    }
    uint32_t counter_inc = 0x8000u >> (shift > 11 ? shift - 11 : 0);
    int32_t level_inc = step * (1 << (shift < 11 ? 11 - shift : 0));
    if (exp && !down && *value > 0x6000) {
        counter_inc >>= 2;
    }
    if (exp && down) {
        level_inc = (int16_t)((level_inc * *value) >> 15);
    }
    if (rate != 3 && shift != 0x1f && counter_inc == 0) {
        counter_inc = 1;
    }
    *counter += counter_inc;
    if (!(exp && down) && phase) {
        level_inc = -level_inc;
    }
    if (*counter >= 0x8000) {
        bool negative = down && phase && !exp;
        int32_t lo = !down || negative ? -0x8000 : 0, hi = negative ? 0 : 0x7fff;
        *counter = 0;
        *value = SDL_clamp(*value + level_inc, lo, hi);
    }
}

/* What a voice adds to, by sample: dry left and right, wet left and right. */
typedef int32_t NwSpu2Mix[4];

static inline void nw_spu2_add(int32_t *to, const int32_t send[4], int32_t l, int32_t r)
{
    to[0] += l & send[0];
    to[1] += r & send[1];
    to[2] += l & send[2];
    to[3] += r & send[3];
}

/* A voice's next sample, whatever it is doing. */
static void nw_spu2_voice_step(NwSpu2Core *core, unsigned i, int32_t *to, const int32_t send[4], int cut, bool mix)
{
    NwSpu2Voice *v = &core->voice[i];
    for (int s = 0; s < 2; s++) {
        nw_spu2_sweep(v->param[s], &v->vol[s], &v->vol_counter[s]);
    }
    nw_spu2_decode(core, i);
    if (v->phase != NW_ADSR_STOPPED) {
        int32_t value = mix ? nw_spu2_interpolate(v->fifo, v->played, v->sp) : 0;
        uint32_t inc;
        if (!nw_spu2_envelope(v, &inc)) {
            nw_spu2_stop(v);
        }
        value = (value * v->level) >> 15;
        if (cut) {
            value = (value * (NW_SPU2_UNITY - cut)) >> 15;
        }
        NwSpu2Fade *f = &nw_spu2_fade[(core - spu.core) * NW_SPU2_VOICES + i];
        if (f->on) {
            value = nw_spu2_faded(f, value);
        }
        nw_spu2_add(to, send, (value * v->vol[0]) >> 15, (value * v->vol[1]) >> 15);
    }
    uint32_t pitch = v->param[nw_spu2_reg(NW_SD_VP_PITCH)];
    v->sp += pitch < 0x3fff ? pitch : 0x3fff;
    v->played += v->sp >> 12;
    v->sp &= 0xfff;
}

/* A voice's next n samples (PCSX2 MixVoice); no register changes meanwhile. */
static void nw_spu2_voice_run(NwSpu2Core *core, unsigned i, NwSpu2Mix *to, unsigned n, bool mix)
{
    NwSpu2Voice *v = &core->voice[i];
    const uint32_t bit = 1u << i, *sw = core->sw;
    const int32_t send[4] = { sw[nw_spu2_reg(NW_SD_S_VMIXL)] & bit ? -1 : 0, sw[nw_spu2_reg(NW_SD_S_VMIXR)] & bit ? -1 : 0,
                              sw[nw_spu2_reg(NW_SD_S_VMIXEL)] & bit ? -1 : 0, sw[nw_spu2_reg(NW_SD_S_VMIXER)] & bit ? -1 : 0 };
    const unsigned voice = (unsigned)(core - spu.core) * NW_SPU2_VOICES + i;
    const int cut = SDL_GetAtomicInt(&nw_spu2_cut[voice]);
    unsigned k = 0;
    while (k < n) {
#ifdef NW_NATIVE_FLOAT
        /* A stopped voice only moves its address and ENDX, which the IRX does not look at. */
        if (v->phase == NW_ADSR_STOPPED) {
            return;
        }
#endif
        if (v->phase == NW_ADSR_STOPPED || ((v->param[0] | v->param[1]) & 0x8000) || nw_spu2_fade[voice].on || !mix) {
            nw_spu2_voice_step(core, i, to[k++], send, cut, mix);
            continue;
        }
        /* This one's envelope: when it stays as it is, so does it until its counter is full. */
        const uint8_t phase = v->phase;
        const int32_t level = v->level;
        uint32_t inc = 1;
        nw_spu2_decode(core, i);
        if (v->phase != NW_ADSR_STOPPED) {
            int32_t value = nw_spu2_interpolate(v->fifo, v->played, v->sp);
            if (!nw_spu2_envelope(v, &inc)) {
                nw_spu2_stop(v);
            }
            value = (value * v->level) >> 15;
            value = cut ? (value * (NW_SPU2_UNITY - cut)) >> 15 : value;
            nw_spu2_add(to[k], send, (value * v->vol[0]) >> 15, (value * v->vol[1]) >> 15);
        }
        k++;
        const uint32_t own = v->param[nw_spu2_reg(NW_SD_VP_PITCH)], pitch = own < 0x3fff ? own : 0x3fff;
        uint32_t sp = v->sp + pitch, played = v->played + (sp >> 12);
        sp &= 0xfff;
        if (v->phase == phase && v->level == level) {
            uint32_t run = (0x7fff - v->counter) / inc;
            run = run < n - k ? run : n - k;
            const int32_t left = v->vol[0], right = v->vol[1];
            const int16_t *fifo = v->fifo;
            uint32_t decoded = v->decoded, did = 0;
            for (; did < run; did++) {
                if ((int32_t)(decoded - played) <= 12) {
                    v->played = played;
                    nw_spu2_decode(core, i);
                    decoded = v->decoded;
                    if (v->phase == NW_ADSR_STOPPED) { /* the sound's end: this sample only moves on */
                        sp += pitch;
                        played += sp >> 12;
                        sp &= 0xfff;
                        k++;
                        break;
                    }
                }
                int32_t value = (nw_spu2_interpolate(fifo, played, sp) * level) >> 15;
                value = cut ? (value * (NW_SPU2_UNITY - cut)) >> 15 : value;
                nw_spu2_add(to[k++], send, (value * left) >> 15, (value * right) >> 15);
                sp += pitch;
                played += sp >> 12;
                sp &= 0xfff;
            }
            v->counter += did * inc;
        }
        v->sp = sp;
        v->played = played;
    }
}

static int16_t nw_spu2_word(uint32_t w)
{
    uint16_t x;
    memcpy(&x, nw_spu2_mem + w * 2, sizeof(x));
    return (int16_t)SDL_Swap16LE(x);
}

static void nw_spu2_put_word(uint32_t w, int32_t x)
{
    const uint16_t y = SDL_Swap16LE((uint16_t)nw_spu2_clamp(x));
    memcpy(nw_spu2_mem + w * 2, &y, sizeof(y));
}

/* PCSX2's MUL, its 32-bit product wrapping as there. */
static int32_t nw_spu2_mul(int32_t x, int32_t y)
{
    return (int32_t)((uint32_t)x * (uint32_t)y) >> 15;
}

/* A reverb address: offset words past the area's start, which moves a word every other sample (RevbGetIndexer). */
typedef struct NwSpu2Area {
    uint32_t start, len, at; /* at: the tick's part */
    bool plain;              /* no offset is past the area's length */
} NwSpu2Area;

static uint32_t nw_spu2_revb_at(const NwSpu2Area *w, uint32_t offset)
{
    uint32_t at = w->plain || offset < w->len ? w->at + offset : ((nw_spu2_clock.ticks >> 1) + offset) % w->len;
    return (w->start + (at >= w->len ? at - w->len : at)) & NW_SPU2_WORD_MASK;
}

static NwSpu2Area nw_spu2_area(const NwSpu2Core *c)
{
    const uint32_t start = nw_spu2_esa(c), end = nw_spu2_eea(c);
    return (NwSpu2Area){ .start = start, .len = start < end ? end - start + 1 : 0 };
}

/* The 39 taps up to the ring's newest sample; their sum wraps as 32 bits do. */
static int32_t nw_spu2_filter(const int16_t *ring, unsigned pos, int scale)
{
    const int16_t *x = ring + ((pos - NW_SPU2_FIR_TAPS) & (NW_SPU2_FIR_RING - 1)) + NW_SPU2_FIR_TAPS / 2;
    const int16_t *f = nw_spu2_fir;
    uint32_t out = (uint32_t)(f[0] * (x[-1] + x[1])) + (uint32_t)(f[1] * (x[-3] + x[3])) + (uint32_t)(f[2] * (x[-5] + x[5])) +
                   (uint32_t)(f[3] * (x[-7] + x[7])) + (uint32_t)(f[4] * (x[-9] + x[9])) + (uint32_t)(f[5] * (x[-11] + x[11])) +
                   (uint32_t)(f[6] * (x[-13] + x[13])) + (uint32_t)(f[7] * (x[-15] + x[15])) + (uint32_t)(f[8] * (x[-17] + x[17])) +
                   (uint32_t)(f[9] * (x[-19] + x[19]));
    /* The middle's double would be 0x8000, one more than there is. */
    out = scale == 2 ? out * 2 + (uint32_t)x[0] * 0x7fffu : out + (uint32_t)x[0] * NW_SPU2_FIR_MIDDLE;
    return nw_spu2_clamp((int32_t)out >> 15);
}

/* PCSX2 DoReverb at 24 kHz, left and right on alternate samples; the work area is written only with effects on. */
static void nw_spu2_reverb(NwSpu2Core *c, const NwSpu2Area *w, const int32_t in[2], int32_t out[2])
{
    out[0] = out[1] = 0;
    if (!w->len) {
        return;
    }
    unsigned pos = c->revb_pos;
    for (int s = 0; s < 2; s++) {
        c->revb_down[s][pos] = c->revb_down[s][pos | NW_SPU2_FIR_RING] = (int16_t)nw_spu2_clamp(in[s]);
    }

    const uint32_t *a = c->revb_addr;
    const int16_t *vol = c->revb_vol;
    int r = nw_spu2_clock.ticks & 1;
    uint32_t same_src = nw_spu2_revb_at(w, a[NW_REVB_SAME_L_SRC + r]);
    uint32_t same_dst = nw_spu2_revb_at(w, a[NW_REVB_SAME_L_DST + r]);
    uint32_t same_prv = nw_spu2_revb_at(w, a[NW_REVB_SAME_L_DST + r] - 1);
    uint32_t diff_src = nw_spu2_revb_at(w, a[NW_REVB_DIFF_R_SRC - r]); /* the other side's */
    uint32_t diff_dst = nw_spu2_revb_at(w, a[NW_REVB_DIFF_L_DST + r]);
    uint32_t diff_prv = nw_spu2_revb_at(w, a[NW_REVB_DIFF_L_DST + r] - 1);
    uint32_t apf1_dst = nw_spu2_revb_at(w, a[NW_REVB_APF1_L_DST + r]);
    uint32_t apf1_src = nw_spu2_revb_at(w, a[NW_REVB_APF1_L_DST + r] - a[NW_REVB_APF1_SIZE]);
    uint32_t apf2_dst = nw_spu2_revb_at(w, a[NW_REVB_APF2_L_DST + r]);
    uint32_t apf2_src = nw_spu2_revb_at(w, a[NW_REVB_APF2_L_DST + r] - a[NW_REVB_APF2_SIZE]);

    int32_t x = nw_spu2_mul(vol[NW_REVB_IN_COEF_L + r], nw_spu2_filter(c->revb_down[r], pos, 1));
    int32_t same = nw_spu2_mul(vol[NW_REVB_IIR_VOL], x + nw_spu2_mul(vol[NW_REVB_WALL_VOL], nw_spu2_word(same_src)) -
                                                         nw_spu2_word(same_prv)) +
                   nw_spu2_word(same_prv);
    int32_t diff = nw_spu2_mul(vol[NW_REVB_IIR_VOL], x + nw_spu2_mul(vol[NW_REVB_WALL_VOL], nw_spu2_word(diff_src)) -
                                                         nw_spu2_word(diff_prv)) +
                   nw_spu2_word(diff_prv);
    int32_t y = nw_spu2_mul(vol[NW_REVB_COMB1_VOL], nw_spu2_word(nw_spu2_revb_at(w, a[NW_REVB_COMB1_L_SRC + r]))) +
                nw_spu2_mul(vol[NW_REVB_COMB2_VOL], nw_spu2_word(nw_spu2_revb_at(w, a[NW_REVB_COMB2_L_SRC + r]))) +
                nw_spu2_mul(vol[NW_REVB_COMB3_VOL], nw_spu2_word(nw_spu2_revb_at(w, a[NW_REVB_COMB3_L_SRC + r]))) +
                nw_spu2_mul(vol[NW_REVB_COMB4_VOL], nw_spu2_word(nw_spu2_revb_at(w, a[NW_REVB_COMB4_L_SRC + r])));
    int32_t apf1 = y - nw_spu2_mul(vol[NW_REVB_APF1_VOL], nw_spu2_word(apf1_src));
    y = nw_spu2_word(apf1_src) + nw_spu2_mul(vol[NW_REVB_APF1_VOL], apf1);
    int32_t apf2 = y - nw_spu2_mul(vol[NW_REVB_APF2_VOL], nw_spu2_word(apf2_src));
    y = nw_spu2_word(apf2_src) + nw_spu2_mul(vol[NW_REVB_APF2_VOL], apf2);
    if (c->attr[NW_SD_C_EFFECT_ENABLE >> 1]) {
        nw_spu2_put_word(same_dst, same);
        nw_spu2_put_word(diff_dst, diff);
        nw_spu2_put_word(apf1_dst, apf1);
        nw_spu2_put_word(apf2_dst, apf2);
    }

    c->revb_up[r][pos] = c->revb_up[r][pos | NW_SPU2_FIR_RING] = (int16_t)nw_spu2_clamp(y);
    c->revb_up[!r][pos] = c->revb_up[!r][pos | NW_SPU2_FIR_RING] = 0;
    c->revb_pos = pos = (pos + 1) & (NW_SPU2_FIR_RING - 1);
    out[0] = nw_spu2_filter(c->revb_up[0], pos, 2);
    out[1] = nw_spu2_filter(c->revb_up[1], pos, 2);
}

/* PCSX2 spu2Mix without input and noise: core 0 goes through its MVOL and core 1's AVOL into core 1. */
typedef struct NwSpu2Levels {
    int32_t dry[2], dry_ext[2], wet[2], wet_ext[2]; /* masks */
    int32_t effect[2], master[2], next[2];
    NwSpu2Area area;
} NwSpu2Levels;

static void nw_spu2_levels(NwSpu2Levels out[2])
{
    for (int c = 0; c < 2; c++) {
        const uint16_t *p = spu.core[c].param;
        const unsigned mmix = p[nw_spu2_reg(NW_SD_P_MMIX)] & (c ? 0xfff : 0xff0);
        NwSpu2Levels *l = &out[c];
        for (int s = 0; s < 2; s++) {
            l->dry[s] = mmix >> (11 - s) & 1 ? -1 : 0;
            l->wet[s] = mmix >> (9 - s) & 1 ? -1 : 0;
            l->dry_ext[s] = mmix >> (3 - s) & 1 ? -1 : 0;
            l->wet_ext[s] = mmix >> (1 - s) & 1 ? -1 : 0;
            l->effect[s] = (int16_t)p[nw_spu2_reg(s ? NW_SD_P_EVOLR : NW_SD_P_EVOLL)];
            l->master[s] = nw_spu2_volume(p[nw_spu2_reg(s ? NW_SD_P_MVOLR : NW_SD_P_MVOLL)]);
            l->next[s] = (int16_t)spu.core[1].param[nw_spu2_reg(s ? NW_SD_P_AVOLR : NW_SD_P_AVOLL)];
        }
        NwSpu2Area *w = &l->area;
        *w = nw_spu2_area(&spu.core[c]);
        if (w->len) {
            const uint32_t tick = nw_spu2_clock.ticks >> 1, *a = spu.core[c].revb_addr;
            w->at = tick % w->len;
            w->plain = tick < 0x7fff0000u;
            for (int i = 0; i < NW_REVB_ADDRS; i++) {
                w->plain = w->plain && a[i] < w->len;
            }
            for (int i = NW_REVB_SAME_L_DST; w->plain && i <= NW_REVB_SAME_R_DST; i++) {
                w->plain = a[i] && a[i + NW_REVB_DIFF_L_DST - NW_REVB_SAME_L_DST];
            }
            for (int i = 0; w->plain && i < 2; i++) {
                w->plain = a[NW_REVB_APF1_L_DST + i] >= a[NW_REVB_APF1_SIZE] && a[NW_REVB_APF2_L_DST + i] >= a[NW_REVB_APF2_SIZE];
            }
        }
    }
}

static inline void nw_spu2_mix(NwSpu2Levels levels[2], const int32_t voices[2][4], int16_t out[2])
{
    int32_t ext[2] = { 0, 0 };
    for (int c = 0; c < 2; c++) {
        NwSpu2Levels *l = &levels[c];
        int32_t td[2], tw[2], rv[2];
        for (int s = 0; s < 2; s++) {
            td[s] = (nw_spu2_clamp(voices[c][s]) & l->dry[s]) + (ext[s] & l->dry_ext[s]);
            tw[s] = (nw_spu2_clamp(voices[c][2 + s]) & l->wet[s]) + (ext[s] & l->wet_ext[s]);
        }
        nw_spu2_reverb(&spu.core[c], &l->area, tw, rv);
        for (int s = 0; s < 2; s++) {
            int32_t v = (nw_spu2_clamp(td[s] + ((rv[s] * l->effect[s]) >> 15)) * l->master[s]) >> 15;
            if (c == 0) {
                ext[s] = (v * l->next[s]) >> 15;
            } else {
                out[s] = (int16_t)nw_spu2_clamp(v);
            }
        }
    }
}

static void nw_spu2_flush(void)
{
    if (nw_spu2_io.count) {
        nw_spu2_io.out(nw_spu2_io.out_user, nw_spu2_io.frames, nw_spu2_io.count);
        nw_spu2_io.count = 0;
    }
}

/* n samples, as many as the output's batch has room for at the most. Each voice makes all of its own first. */
static void nw_spu2_samples(unsigned n)
{
    static NwSpu2Mix voices[2][NW_SPU2_BATCH];
    const bool mix = nw_spu2_io.out != NULL;
    for (int c = 0; c < 2; c++) {
        memset(voices[c], 0, n * sizeof(NwSpu2Mix));
        nw_spu2_keys(&spu.core[c]);
        for (unsigned i = 0; i < NW_SPU2_VOICES; i++) {
            nw_spu2_voice_run(&spu.core[c], i, voices[c], n, mix);
        }
    }
    if (!mix) {
        nw_spu2_clock.ticks += n;
        return;
    }
    NwSpu2Levels levels[2];
    nw_spu2_levels(levels);
    int16_t *out = nw_spu2_io.frames + nw_spu2_io.count * 2;
    for (unsigned k = 0; k < n; k++) {
        int32_t v[2][4];
        memcpy(v[0], voices[0][k], sizeof(v[0]));
        memcpy(v[1], voices[1][k], sizeof(v[1]));
        nw_spu2_mix(levels, (const int32_t(*)[4])v, out + k * 2);
        if (++nw_spu2_clock.ticks % 2 == 0) {
            for (int c = 0; c < 2; c++) {
                NwSpu2Area *w = &levels[c].area;
                w->at = w->at + 1 >= w->len ? 0 : w->at + 1;
            }
        }
    }
    nw_spu2_io.count += n;
    if (nw_spu2_io.count == NW_SPU2_BATCH) {
        nw_spu2_flush();
    }
}

void nw_spu2_run_to(uint64_t cycle)
{
    while (cycle >= nw_spu2_clock.sample + NW_SPU2_TICK) {
        const uint64_t due = (cycle - nw_spu2_clock.sample) / NW_SPU2_TICK;
        const unsigned room = NW_SPU2_BATCH - nw_spu2_io.count, n = due < room ? (unsigned)due : room;
        nw_spu2_clock.sample += (uint64_t)n * NW_SPU2_TICK;
        nw_spu2_samples(n);
    }
    if (nw_spu2_io.out) {
        nw_spu2_flush();
    }
    if (cycle > nw_spu2_clock.cycle) {
        nw_spu2_clock.cycle = cycle;
    }
}

uint64_t nw_spu2_cycle(void)
{
    return nw_spu2_clock.cycle;
}
