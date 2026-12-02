/* test_robust.c — the synth under abuse: nothing a host, a controller or the network can send may crash it, make it
 * read outside its memory (the sanitizer build runs this suite too), or put a NaN or a sample above full scale on
 * the output. Every engine with random parameters, modulation routes, effects and MIDI at several sample rates and
 * buffer sizes; the public API with values it must ignore; the board link, the MIDI parsers and the kit reader fed
 * random and damaged bytes. Reproducible: the random streams are seeded. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "core/dsp.h"
#include "core/kit.h"
#include "engines/engine.h"
#include "global_params.h"
#include "link.h"
#include "midi.h"
#include "synth_debug.h"
#include "test.h"

#define MAXN 512

static uint32_t rnd;
static uint32_t r32(void) { return dsp_rand_u32(&rnd); }
static int rint_(int n) { return (int)(r32() % (uint32_t)n); }
static float r01(void) { return dsp_rand_unipolar(&rnd); }
/* a normalized value that likes the ends of the range (where the bugs are) */
static float rnorm(void)
{
    const int k = rint_(8);
    return k == 0 ? 0.0f : k == 1 ? 1.0f : r01();
}

/* a random, legal 3-byte MIDI message (notes most of the time, so something sounds) */
static void midi_random(synth_t *s)
{
    static const uint8_t status[] = {0x90, 0x90, 0x90, 0x80, 0x80, 0xB0, 0xE0, 0xD0, 0xA0, 0xC0};
    uint8_t m[3] = {(uint8_t)(status[rint_((int)sizeof status)] | (rint_(4) == 0 ? rint_(16) : 0)), (uint8_t)rint_(128),
                    (uint8_t)rint_(128)};
    if (m[0] >> 4 == 0xB && rint_(3) == 0)
        m[1] = (uint8_t[]){1, 64, 66, 74, 120, 121, 123, 7, 10, 11}[rint_(10)];
    synth_midi(s, m, (m[0] >> 4 == 0xC || m[0] >> 4 == 0xD) ? 2 : 3, rint_(MAXN));
}

/* any parameter of the part's engine, its modulation layer, the part or the globals */
static void param_random(synth_t *s, int engine)
{
    const engine_ops_t *ops = engine_registry[engine];
    int id;
    switch (rint_(6)) {
    case 0: id = SYNTH_PARAM_GLOBAL + rint_(SYNTH_GLOBAL_COUNT); break;
    case 1: id = SYNTH_MOD_PARAM + rint_(SYNTH_MOD_COUNT); break;
    case 2: id = SYNTH_PART_PARAM + rint_(SYNTH_PART_COUNT); break;
    default: id = rint_(ops->param_count); break;
    }
    synth_part_param(s, 0, id, rnorm());
}

/* one engine tortured for `seconds` at a sample rate; returns the largest sample */
static float torture(int engine, float sr, uint32_t seed, float seconds)
{
    static float L[MAXN], R[MAXN];
    synth_t *s = synth_default();
    rnd = dsp_seed(seed);
    synth_init(s, sr);
    synth_set_engine(s, (synth_engine_t)engine);
    for (int k = 0; k < 40; k++) /* a random patch to begin with */
        param_random(s, engine);
    float peak = 0.0f;
    int bad = 0;
    for (long left = (long)(seconds * sr); left > 0;) {
        for (int k = rint_(4); k > 0; k--)
            midi_random(s);
        if (rint_(3) == 0)
            param_random(s, engine);
        if (rint_(400) == 0) /* the engine restarted under the fingers */
            synth_set_engine(s, (synth_engine_t)engine);
        const int n = 1 + rint_(MAXN); /* any buffer size, odd ones too */
        synth_render(s, L, R, n);
        for (int i = 0; i < n; i++) {
            if (!dsp_isfinite(L[i]) || !dsp_isfinite(R[i]))
                bad++;
            peak = fmaxf(peak, fmaxf(fabsf(L[i]), fabsf(R[i])));
        }
        left -= n;
    }
    CHECK(bad == 0, "%s at %.0f Hz, seed %u: %d samples not finite", engine_registry[engine]->name, (double)sr, seed, bad);
    CHECK(peak <= 1.0f, "%s at %.0f Hz, seed %u: peak %.3f above full scale", engine_registry[engine]->name, (double)sr,
          seed, (double)peak);
    CHECK(synth_debug_nan_count(s) == 0, "%s at %.0f Hz, seed %u: %u NaN caught inside (a part or the effects reset)",
          engine_registry[engine]->name, (double)sr, seed, synth_debug_nan_count(s));
    return peak;
}

static void engines(void)
{
    static const float rates[] = {48000.0f, 44100.0f, 96000.0f, 22050.0f, 192000.0f};
    for (int e = 0; e < SYNTH_ENGINE_COUNT; e++) {
        if (!engine_registry[e])
            continue;
        float peak = 0.0f;
        for (int k = 0; k < 6; k++)
            peak = fmaxf(peak, torture(e, rates[k % 5], 1000u * (uint32_t)e + (uint32_t)k, k < 2 ? 2.0f : 0.7f));
        printf("  %-8s 6 runs of random parameters, routes, effects and MIDI: peak %.3f\n", engine_registry[e]->name, (double)peak);
    }
    /* every part with another engine, all channels, the engines swapped while they play */
    synth_t *s = synth_default();
    static float L[MAXN], R[MAXN];
    rnd = dsp_seed(77u);
    synth_init(s, 48000.0f);
    int bad = 0;
    for (int b = 0; b < 600; b++) {
        if (b % 50 == 0)
            for (int p = 0; p < SYNTH_PARTS; p++)
                synth_part_engine(s, p, (synth_engine_t)(rint_(SYNTH_ENGINE_COUNT + 1) - 1));
        for (int k = 0; k < 6; k++)
            midi_random(s);
        synth_part_param(s, rint_(SYNTH_PARTS), rint_(2) ? rint_(64) : SYNTH_PARAM_GLOBAL + rint_(SYNTH_GLOBAL_COUNT), rnorm());
        const int n = 1 + rint_(MAXN);
        synth_render(s, L, R, n);
        bad += !all_finite_bounded(L, n, 1.0f) || !all_finite_bounded(R, n, 1.0f);
    }
    CHECK(bad == 0 && synth_debug_nan_count(s) == 0, "parts swapped while playing: %d bad buffers, %u NaN inside", bad,
          synth_debug_nan_count(s));
}

/* what the API must ignore: ids, parts, values, lengths and rates out of range */
static void api(void)
{
    static float L[MAXN], R[MAXN];
    synth_t *s = synth_default();
    synth_init(s, 48000.0f);
    static const float values[] = {NAN, INFINITY, -INFINITY, 1e30f, -1e30f, -1.0f, 2.0f, 1e-40f};
    static const int ids[] = {-1, -1000000, 255, 300000, SYNTH_PARAM_GLOBAL - 1, SYNTH_PARAM_GLOBAL_END, SYNTH_PART_PARAM_END,
                              SYNTH_MOD_PARAM - 1, 0x7FFFFFFF, (int)0x80000000u};
    rnd = dsp_seed(5u);
    for (int k = 0; k < 4000; k++) {
        const float v = values[rint_((int)(sizeof values / sizeof values[0]))];
        const int id = rint_(2) ? ids[rint_((int)(sizeof ids / sizeof ids[0]))]
                                : (int[]){0, SYNTH_PARAM_GLOBAL, SYNTH_PART_PARAM, SYNTH_MOD_PARAM}[rint_(4)] + rint_(400);
        synth_set_param(s, id, v);
        synth_part_param(s, rint_(40) - 16, id, rint_(2) ? v : r01());
    }
    synth_part_engine(s, -1, SYNTH_ENGINE_VA), synth_part_engine(s, SYNTH_PARTS, SYNTH_ENGINE_VA);
    synth_part_engine(s, 0, (synth_engine_t)99), synth_part_engine(s, 0, (synth_engine_t)-7);
    synth_set_engine(s, (synth_engine_t)1000);
    synth_part_kit(s, -3, L, 100), synth_part_kit(s, SYNTH_PARTS, L, 100);
    /* MIDI: empty, too long, status bytes as data, data bytes as status, offsets out of the block */
    static const uint8_t junk[] = {0x90, 0xFF, 0xFF, 0x00, 0x40, 0x7F, 0xF0, 0x90, 0x90, 0xF7, 0xFE, 0xB0, 0x80, 0x80};
    for (int k = 0; k < 3000; k++)
        synth_midi(s, junk + rint_(11), rint_(5) - 1 < 0 ? 0 : rint_(4), rint_(3) == 0 ? -rint_(100000) : rint_(100000));
    synth_midi(s, NULL, 0, 0);
    const uint8_t on[3] = {0x90, 60, 100};
    synth_midi(s, on, 3, 0);
    synth_render(s, L, R, 0);
    synth_render(s, L, R, -5);
    int bad = 0;
    for (int b = 0; b < 100; b++) {
        synth_render(s, L, R, MAXN);
        bad += !all_finite_bounded(L, MAXN, 1.0f) || !all_finite_bounded(R, MAXN, 1.0f);
    }
    CHECK(bad == 0, "after values, ids, parts and MIDI out of range: %d bad buffers", bad);
    CHECK(synth_debug_nan_count(s) == 0, "a value out of range reached the DSP: %u NaN inside", synth_debug_nan_count(s));

    /* sample rates no card has: the synth must stay finite (it may be silent) */
    static const float rates[] = {8000.0f, 1000.0f, 384000.0f, 0.0f, -48000.0f, NAN, INFINITY, 1e-3f};
    for (size_t k = 0; k < sizeof rates / sizeof rates[0]; k++) {
        synth_init(s, rates[k]);
        synth_midi(s, on, 3, 0);
        synth_set_param(s, SYNTH_PARAM_REVERB_MIX, 0.5f);
        synth_set_param(s, SYNTH_PARAM_DELAY_MIX, 0.5f);
        bad = 0;
        for (int b = 0; b < 30; b++) {
            synth_render(s, L, R, MAXN);
            bad += !all_finite_bounded(L, MAXN, 1.0f) || !all_finite_bounded(R, MAXN, 1.0f);
        }
        CHECK(bad == 0, "sample rate %g: %d bad buffers", (double)rates[k], bad);
    }
    synth_init(s, 48000.0f);

    /* an instance in memory that is too small, or absent */
    static _Alignas(16) uint8_t small[64];
    CHECK(synth_create(small, sizeof small, 48000.0f) == NULL && synth_create(NULL, 1u << 30, 48000.0f) == NULL,
          "synth_create accepted memory it cannot use");
}

/* the sample kit reader: random bytes, and a valid kit damaged byte by byte, played by the sampler */
static void kits(void)
{
    enum { BYTES = 4096 };
    static _Alignas(4) uint8_t kit[BYTES];
    static float L[MAXN], R[MAXN];
    synth_t *s = synth_default();
    if (!synth_engine_available(SYNTH_ENGINE_SAMPLER))
        return;
    rnd = dsp_seed(9u);
    int bad = 0, accepted = 0;
    for (int round = 0; round < 300; round++) {
        /* a small valid kit (two entries over the bytes after the directory), then some of its bytes changed */
        memset(kit, 0, sizeof kit);
        kit_entry_t e[2] = {{0}};
        for (int k = 0; k < 2; k++) {
            e[k].note = (uint8_t)(36 + k);
            e[k].offset = (uint32_t)(KIT_HEADER + 2 * KIT_ENTRY + k * 1000);
            e[k].frames = 500;
        }
        kit_write_directory(kit, e, 2);
        for (int i = KIT_HEADER + 2 * KIT_ENTRY; i < BYTES; i++)
            kit[i] = (uint8_t)r32();
        const int damage = round < 20 ? 0 : 1 + rint_(12);
        for (int k = 0; k < damage; k++)
            kit[rint_(round % 2 ? KIT_HEADER + 2 * KIT_ENTRY : BYTES)] = (uint8_t)r32();
        const size_t size = round % 5 == 4 ? (size_t)rint_(BYTES) : BYTES; /* truncated now and then */
        accepted += kit_count(kit, size) > 0;
        synth_init(s, 48000.0f);
        synth_set_engine(s, SYNTH_ENGINE_SAMPLER);
        synth_part_kit(s, 0, kit, size);
        for (int k = 0; k < 8; k++) {
            const uint8_t on[3] = {0x90, (uint8_t)(34 + rint_(6)), 100};
            synth_midi(s, on, 3, 0);
            synth_render(s, L, R, MAXN);
            bad += !all_finite_bounded(L, MAXN, 1.0f) || !all_finite_bounded(R, MAXN, 1.0f);
        }
        synth_part_kit(s, 0, NULL, 0);
    }
    CHECK(bad == 0, "damaged kits: %d bad buffers", bad);
    CHECK(accepted >= 20, "the valid kits were refused (%d accepted)", accepted);
    printf("  kits: 300 valid, damaged or truncated kits played (%d accepted)\n", accepted);
}

/* the network side of the board and the MIDI parsers: random datagrams, and valid ones cut short or damaged */
static void wire(void)
{
    enum { CAP = 2048 };
    static uint8_t pkt[LINK_MAX_DATAGRAM + 64], mem[CAP];
    rnd = dsp_seed(31u);
    static link_preset_t preset;
    static link_param_t params[LINK_PARAMS_MAX];
    link_rx_t rx;
    link_rx_init(&rx, mem, CAP);
    const link_header_t h = {0};
    long accepted = 0;
    for (int round = 0; round < 60000; round++) {
        int len;
        const int kind = rint_(8);
        if (kind < 3) { /* pure noise */
            len = rint_(LINK_MAX_DATAGRAM);
            for (int i = 0; i < len; i++)
                pkt[i] = (uint8_t)r32();
        } else { /* a valid datagram, then damaged or cut */
            memset(&preset, 0, sizeof preset);
            preset.count = (uint8_t)rint_(LINK_PARAMS_MAX + 1);
            link_xfer_t x = {.xfer = r32(), .kind = (uint8_t)rint_(4), .size = (uint32_t)rint_(2 * CAP), .crc = r32()};
            switch (kind) {
            case 3: len = link_encode_preset(pkt, &h, &preset); break;
            case 4: len = link_encode_param(pkt, &h, r32(), params, rint_(LINK_PARAMS_MAX + 1)); break;
            case 5: len = link_encode_xfer_begin(pkt, &h, &x); break;
            case 6: len = link_encode_xfer_data(pkt, &h, x.xfer, (uint32_t)rint_(CAP), mem, rint_(900)); break;
            default: len = link_encode_midi(pkt, &h, mem, rint_(200)); break;
            }
            if (len < 0)
                len = 0;
            for (int k = rint_(6); k > 0 && len > 0; k--)
                pkt[rint_(len)] = (uint8_t)r32();
            if (rint_(3) == 0)
                len = rint_(len + 1);
        }
        /* a receiver does what the board does: header, then every decoder on the payload */
        link_header_t got;
        const int hl = link_get_header(pkt, len, &got);
        const uint8_t *p = hl > 0 ? pkt + hl : pkt;
        const int pl = hl > 0 ? len - hl : len;
        link_hello_t hello;
        uint32_t a, b;
        uint8_t st;
        char name[LINK_NAME];
        int count = 0, pos = 0, n = 0;
        const uint8_t *data = NULL;
        link_xfer_t x;
        accepted += link_decode_hello(p, pl, &hello) >= 0;
        accepted += link_decode_ack(p, pl, &a, &st) >= 0;
        if (link_decode_param(p, pl, &a, params, LINK_PARAMS_MAX, &count) >= 0) {
            accepted++;
            CHECK(count >= 0 && count <= LINK_PARAMS_MAX, "link_decode_param: %d parameters", count);
        }
        accepted += link_decode_select(p, pl, name) >= 0;
        if (link_decode_preset(p, pl, &preset) >= 0) {
            accepted++;
            CHECK(preset.count <= LINK_PARAMS_MAX, "link_decode_preset: %d parameters", preset.count);
        }
        if (link_decode_xfer_begin(p, pl, &x) >= 0) {
            accepted++;
            link_rx_begin(&rx, &x);
        }
        if (link_decode_xfer_data(p, pl, &a, &b, &data, &n) >= 0) {
            accepted++;
            CHECK(n >= 0 && data >= p && data + n <= p + pl, "link_decode_xfer_data: chunk outside the datagram");
            link_rx_data(&rx, a, b, data, n);
            CHECK(rx.next <= rx.capacity, "link_rx: %u bytes received into %u", rx.next, rx.capacity);
        }
        accepted += link_decode_xfer_ack(p, pl, &a, &b, &st) >= 0;
        int steps = 0; /* the MIDI messages of a datagram: 1 to 3 bytes each, inside it, and the walk ends */
        for (int ml; (ml = link_midi_next(p, pl, &pos)) > 0 && steps <= pl; steps++)
            CHECK(ml <= 3 && pos <= pl, "link_midi_next: a message of %d bytes ending at %d of %d", ml, pos, pl);
        CHECK(steps <= pl, "link_midi_next does not end");
    }
    printf("  link: 60000 random, damaged or cut datagrams through every decoder (%ld decodings accepted)\n", accepted);

    /* the USB and DIN parsers: any bytes give messages of 1 to 3 bytes or nothing */
    midi_din_t din;
    midi_din_init(&din);
    midi_msg_t m;
    for (int k = 0; k < 200000; k++) {
        const uint8_t byte = (uint8_t)(rint_(3) ? r32() : 0x80 | r32());
        if (midi_din_feed(&din, byte, &m))
            CHECK(m.len >= 1 && m.len <= 3 && (m.data[0] & 0x80), "midi_din_feed: a message of %d bytes, status %02X", m.len, m.data[0]);
        const uint8_t usb[4] = {(uint8_t)r32(), (uint8_t)r32(), (uint8_t)r32(), (uint8_t)r32()};
        if (midi_usb_decode(usb, &m))
            CHECK(m.len >= 1 && m.len <= 3, "midi_usb_decode: a message of %d bytes", m.len);
    }
}

void suite_robust(void)
{
    api();
    wire();
    kits();
    engines();
}
