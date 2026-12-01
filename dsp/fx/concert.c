/* concert.c — the concert hall (see concert.h): image sources of a shoebox hall for the early reflections, an
 * 8-line Hadamard feedback delay network for the tail, each line's one-pole absorption fitted to the decay times at
 * DC and at the damping frequency (Jot & Chaigne 1991). */
#include "concert.h"
#include "../core/fastmath.h"

#define C_SOUND 343.0f
/* the hall at scale 1: 32 m long, 22 m wide, 14 m high (about 10 000 m^3, a mid-size concert hall) */
#define HALL_L 32.0f
#define HALL_W 22.0f
#define HALL_H 14.0f
#define EAR_Z 1.2f       /* the piano's soundboard and the listener's ears, above the floor (not scaled) */
#define MIC_HALF 0.085f  /* a near-coincident pair: 17 cm apart, */
#define MIC_ANGLE 0.153f /* each cardioid turned 55 degrees out (in turns) */
/* the walls' reflection factors (amplitude): front and back, sides, the seated audience on the floor, the ceiling */
#define BETA_X 0.85f
#define BETA_Y 0.88f
#define BETA_FLOOR 0.55f
#define BETA_CEIL 0.8f
#define BASS_RATIO 1.25f  /* the decay at low frequencies against the middle's (a warm hall: 1.1 .. 1.3) */
#define TAIL_IN 0.35f     /* the reflections into the tail */
#define TAIL_DIRECT 0.5f  /* and the sound itself (the lines' own delays keep it after the reflections) */
#define TAIL_OUT 2.0f
#define MOD_S 0.00025f    /* the lines' slow modulation, peak (s): no fixed ringing, under 2 cents */

/* the lines at scale 1 (s): mutually prime in samples, about the hall's mean free path (4 V / S: 39 ms) and above */
static const float line_s[CONCERT_LINES] = {0.0297f, 0.0371f, 0.0437f, 0.0491f, 0.0553f, 0.0619f, 0.0683f, 0.0757f};
static const float lfo_hz[CONCERT_LINES] = {0.31f, 0.47f, 0.37f, 0.53f, 0.41f, 0.59f, 0.43f, 0.67f};
/* the two outputs: two rows of a Hadamard matrix (uncorrelated for a diffuse field) */
static const float out_l[CONCERT_LINES] = {1, 1, 1, 1, 1, 1, 1, 1};
static const float out_r[CONCERT_LINES] = {1, -1, 1, -1, 1, -1, 1, -1};
static const float in_sign[CONCERT_LINES] = {1, 1, -1, -1, 1, -1, 1, -1};

static int er_samples(float sr) { return (int)(CONCERT_ER_S * sr) + 2; }
static int line_cap(float sr, float scale, int i) { return (int)(line_s[i] * scale * sr) + (int)(MOD_S * sr) * 2 + 4; }

size_t concert_mem_floats(float sr, float scale)
{
    size_t n = (size_t)er_samples(sr);
    for (int i = 0; i < CONCERT_LINES; i++)
        n += (size_t)line_cap(sr, scale, i);
    return n;
}

static float norm3(float x, float y, float z) { return fm_exp2(0.5f * fm_log2(x * x + y * y + z * z + 1e-12f)); }

/* the image sources of orders 1 and 2: their delays after the direct sound and their gains at each cardioid */
static void geometry(concert_t *c)
{
    const float s = c->scale, L = HALL_L * s, W = HALL_W * s, H = HALL_H;
    const float src[3] = {0.125f * L, 0.5f * W + 0.3f, EAR_Z};
    const float lis[3] = {0.6f * L, 0.5f * W - 1.5f, EAR_Z};
    /* facing the stage (-x); the left is -y: the left cardioid turned toward -y */
    const float ca = fm_cos(MIC_ANGLE), sa = fm_sin(MIC_ANGLE);
    const float mic_y[2] = {lis[1] - MIC_HALF, lis[1] + MIC_HALF};
    const float axis[2][2] = {{-ca, -sa}, {-ca, sa}};
    const float d0 = norm3(src[0] - lis[0], src[1] - lis[1], 0.0f);
    const float dim[3] = {L, W, H};
    int n = 0;
    for (int kx = -1; kx <= 1; kx++)
        for (int px = 0; px < 2; px++)
            for (int ky = -1; ky <= 1; ky++)
                for (int py = 0; py < 2; py++)
                    for (int kz = -1; kz <= 1; kz++)
                        for (int pz = 0; pz < 2; pz++) {
                            const int k[3] = {kx, ky, kz}, p[3] = {px, py, pz};
                            int refl[3], order = 0;
                            float img[3];
                            for (int a = 0; a < 3; a++) {
                                refl[a] = 2 * k[a] - p[a] < 0 ? p[a] - 2 * k[a] : 2 * k[a] - p[a];
                                img[a] = 2.0f * (float)k[a] * dim[a] + (p[a] ? -src[a] : src[a]);
                                order += refl[a];
                            }
                            if (order < 1 || order > 2 || n >= CONCERT_ER)
                                continue;
                            if (order == 1 && refl[2] == 1 && pz && kz == 0)
                                continue; /* grazing over the seats: absorbed (the seat dip), not a mirror */
                            /* the floor's and the ceiling's share of the vertical reflections */
                            const int floor_n = pz ? (kz <= 0 ? 1 : 0) : refl[2] / 2;
                            const int ceil_n = refl[2] - floor_n;
                            float beta = 1.0f;
                            for (int r = 0; r < refl[0]; r++)
                                beta *= BETA_X;
                            for (int r = 0; r < refl[1]; r++)
                                beta *= BETA_Y;
                            for (int r = 0; r < floor_n; r++)
                                beta *= BETA_FLOOR;
                            for (int r = 0; r < ceil_n; r++)
                                beta *= BETA_CEIL;
                            int late = 0;
                            for (int m = 0; m < 2; m++) {
                                const float vx = img[0] - lis[0], vy = img[1] - mic_y[m], vz = img[2] - lis[2];
                                const float d = norm3(vx, vy, vz);
                                const int del = (int)((d - d0) / C_SOUND * c->sr + 0.5f);
                                if (del < 1 || del >= c->er_len - 1)
                                    late = 1;
                                c->er_d[m][n] = (int16_t)del;
                                const float cosang = (vx * axis[m][0] + vy * axis[m][1]) / d;
                                c->er_g[m][n] = (d0 / d) * beta * 0.5f * (1.0f + cosang);
                            }
                            if (!late)
                                c->er_order[n++] = (uint8_t)order;
                        }
    c->ner = n;
}

/* each line's loss: its gain at DC for the bass's decay, and a pole that leaves it the gain of the decay at the
 * damping frequency (half the middle's time): |k (1 - a) / (1 - a e^-jw)| = g there */
static void absorption(concert_t *c)
{
    const float rt = dsp_maxf(0.1f, c->rt), wc = fm_cos(dsp_clampf(c->damp_hz, 200.0f, 0.45f * c->sr) / c->sr);
    for (int i = 0; i < CONCERT_LINES; i++) {
        if (c->freeze) {
            c->k[i] = 1.0f, c->a[i] = 0.0f;
            continue;
        }
        const float d = (float)c->len[i] / c->sr;
        const float k = fm_exp2(-3.0f * 3.3219281f * d / (BASS_RATIO * rt));
        const float g = fm_exp2(-3.0f * 3.3219281f * d / (0.5f * rt));
        const float r2 = (g / k) * (g / k);
        float a = 0.0f;
        if (r2 < 0.9999f) {
            const float b = 1.0f - r2 * wc, q = 1.0f - r2;
            const float disc = dsp_maxf(0.0f, b * b - q * q);
            a = (b - fm_exp2(0.5f * fm_log2(disc + 1e-30f))) / q;
        }
        c->k[i] = k, c->a[i] = dsp_clampf(a, 0.0f, 0.99f);
    }
}

static void carve(concert_t *c)
{
    /* the scale that fits in the memory given */
    while (c->scale > 0.25f && concert_mem_floats(c->sr, c->scale) > c->floats)
        c->scale *= 0.95f;
    float *m = c->mem;
    c->er_buf = m;
    c->er_len = er_samples(c->sr);
    m += c->er_len;
    for (int i = 0; i < CONCERT_LINES; i++) {
        c->line[i] = m;
        c->cap[i] = line_cap(c->sr, c->scale, i);
        c->len[i] = (int)(line_s[i] * c->scale * c->sr);
        m += c->cap[i];
    }
    geometry(c);
    concert_reset(c);
}

void concert_init(concert_t *c, float sr, float *mem, size_t floats)
{
    c->sr = sr;
    c->mem = mem;
    c->floats = floats;
    c->depth = MOD_S * sr;
    for (int i = 0; i < CONCERT_LINES; i++) {
        c->lfo_inc[i] = lfo_hz[i] * (float)SYNTH_BLOCK / sr;
        c->lfo[i] = 0.125f * (float)i;
    }
    c->er_a[0] = fm_onepole(FM_TWO_PI * dsp_minf(9000.0f, 0.45f * sr) / sr);
    c->er_a[1] = fm_onepole(FM_TWO_PI * dsp_minf(5000.0f, 0.45f * sr) / sr);
    c->want = c->scale = 1.0f, c->rt = 2.0f, c->damp_hz = 4000.0f, c->freeze = 0;
    carve(c);
    absorption(c);
}

void concert_reset(concert_t *c)
{
    for (int j = 0; j < c->er_len; j++)
        c->er_buf[j] = 0.0f;
    c->er_pos = 0;
    for (int i = 0; i < CONCERT_LINES; i++) {
        for (int j = 0; j < c->cap[i]; j++)
            c->line[i][j] = 0.0f;
        c->pos[i] = 0;
        c->z[i] = 0.0f;
        c->mod_prev[i] = c->depth * (1.0f + fm_sin(c->lfo[i]));
    }
    c->er_lp[0][0] = c->er_lp[0][1] = c->er_lp[1][0] = c->er_lp[1][1] = 0.0f;
}

void concert_set(concert_t *c, float scale, float rt60_s, float damping_hz, int freeze)
{
    scale = dsp_clampf(scale, 0.5f, 2.0f);
    if (scale != c->want) { /* another hall: its reflections and lines (within the memory: carve shrinks it to fit) */
        c->want = c->scale = scale;
        carve(c);
        absorption(c);
    }
    freeze = freeze ? 1 : 0;
    if (rt60_s != c->rt || damping_hz != c->damp_hz || freeze != c->freeze) {
        c->rt = rt60_s, c->damp_hz = damping_hz, c->freeze = freeze;
        absorption(c);
    }
}

/* the value written d samples before the one at pos */
static inline float tap(const float *buf, int cap, int pos, int d)
{
    int i = pos - d;
    if (i < 0)
        i += cap;
    return buf[i];
}

DSP_FAST_CODE void concert_process(concert_t *c, const float *in, float *outL, float *outR, int n)
{
    /* this block's modulation: each line's extra delay, a line from the last block's to this one's */
    float m0[CONCERT_LINES], dm[CONCERT_LINES];
    for (int i = 0; i < CONCERT_LINES; i++) {
        c->lfo[i] += c->lfo_inc[i] * (float)n / (float)SYNTH_BLOCK;
        if (c->lfo[i] >= 1.0f)
            c->lfo[i] -= 1.0f;
        const float m1 = c->depth * (1.0f + fm_sin(c->lfo[i]));
        m0[i] = c->mod_prev[i];
        dm[i] = (m1 - m0[i]) / (float)n;
        c->mod_prev[i] = m1;
    }
    const float tin = TAIL_IN, tout = TAIL_OUT * 0.35355339f; /* 1 / sqrt(8): the matrix and the outputs */
    for (int s = 0; s < n; s++) {
        /* the reflections */
        c->er_buf[c->er_pos] = in[s];
        float e[2][2] = {{0.0f, 0.0f}, {0.0f, 0.0f}};
        for (int r = 0; r < c->ner; r++) {
            const int o = c->er_order[r] - 1;
            e[0][o] += c->er_g[0][r] * tap(c->er_buf, c->er_len, c->er_pos, c->er_d[0][r]);
            e[1][o] += c->er_g[1][r] * tap(c->er_buf, c->er_len, c->er_pos, c->er_d[1][r]);
        }
        if (++c->er_pos >= c->er_len)
            c->er_pos = 0;
        float el[2];
        for (int m = 0; m < 2; m++) {
            c->er_lp[m][0] += (e[m][0] - c->er_lp[m][0]) * c->er_a[0];
            c->er_lp[m][1] += (e[m][1] - c->er_lp[m][1]) * c->er_a[1];
            el[m] = c->er_lp[m][0] + c->er_lp[m][1];
        }
        /* the tail: each line read (modulated), its loss, the Hadamard mix, the reflections fed in */
        float y[CONCERT_LINES];
        for (int i = 0; i < CONCERT_LINES; i++) {
            const float d = (float)c->len[i] + m0[i] + dm[i] * (float)s;
            const int di = (int)d;
            const float fr = d - (float)di;
            const float a = tap(c->line[i], c->cap[i], c->pos[i], di), b = tap(c->line[i], c->cap[i], c->pos[i], di + 1);
            const float x = a + (b - a) * fr;
            c->z[i] = c->k[i] * (1.0f - c->a[i]) * x + c->a[i] * c->z[i];
            y[i] = c->z[i];
        }
        float h[CONCERT_LINES];
        for (int i = 0; i < CONCERT_LINES; i += 2)
            h[i] = y[i] + y[i + 1], h[i + 1] = y[i] - y[i + 1];
        for (int i = 0; i < CONCERT_LINES; i += 4)
            for (int j = 0; j < 2; j++) {
                const float p = h[i + j], q = h[i + j + 2];
                h[i + j] = p + q, h[i + j + 2] = p - q;
            }
        for (int j = 0; j < 4; j++) {
            const float p = h[j], q = h[j + 4];
            h[j] = p + q, h[j + 4] = p - q;
        }
        const float u = tin * (el[0] + el[1]) + TAIL_DIRECT * in[s];
        float tl = 0.0f, tr = 0.0f;
        for (int i = 0; i < CONCERT_LINES; i++) {
            c->line[i][c->pos[i]] = 0.35355339f * h[i] + in_sign[i] * u;
            if (++c->pos[i] >= c->cap[i])
                c->pos[i] = 0;
            tl += out_l[i] * y[i], tr += out_r[i] * y[i];
        }
        outL[s] = el[0] + tout * tl;
        outR[s] = el[1] + tout * tr;
    }
}
