/* test_patch.c — the patch reader (host/patch.c). A clip (a sound's demo, clips/<name>.json) is read with its tempo
 * and notes and plays instead of the phrase (its notes at their beats, its length the clip's); a malformed clip is
 * refused with a message; without a clip the default phrase plays; a patch carrying notes is refused. The settings grouped by module (version 2): a role
 * read at any depth gives its parameter, an unknown one names its module's settings, a flat "params" or a version 1
 * patch is refused; written back by patch_write_settings, the tree reads the same. Route ranges: in units, an older amount
 * converted, one end refused, a song track's settings resolved. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "demos.h"
#include "json.h"
#include "patch.h"
#include "test.h"

static int note_ons(const seq_t *s)
{
    int n = 0;
    for (int i = 0; i < s->n; i++)
        n += s->ev[i].kind == SEQ_MIDI && (s->ev[i].msg[0] & 0xF0) == 0x90 && s->ev[i].msg[2] > 0;
    return n;
}

static float value_of(const patch_t *p, const char *name)
{
    for (int i = 0; i < p->n; i++)
        if (!strcmp(p->desc[i]->name, name))
            return p->values[i];
    return -1e9f;
}

static void put_buf(void *ctx, const char *text) { strncat(ctx, text, 4095 - strlen(ctx)); }

static void module_tree(void)
{
    static patch_t p, q;
    char err[1024], warn[256];
    const char *ok = "{\"version\":2,\"engine\":\"va\",\"filter\":{\"cutoff\":800,\"type\":\"growl\"},"
                     "\"fx\":{\"delay\":{\"mix\":0.25}},\"route1\":{\"source\":\"mlfo1\",\"destination\":\"filter.morph\"}}";
    CHECK(patch_parse(ok, &p, err, sizeof err, warn, sizeof warn) == 0, "v2 patch refused: %s", err);
    CHECK(value_of(&p, "cutoff") == 800.0f && value_of(&p, "delay_mix") == 0.25f, "v2 settings not read by role");
    CHECK(value_of(&p, "filter_mode") == 8.0f, "v2 label not read (filter.type growl)");
    CHECK(patch_parse("{\"version\":2,\"engine\":\"va\",\"filter\":{\"cutof\":800}}", &q, err, sizeof err, warn,
                      sizeof warn) != 0 && strstr(err, "cutoff"),
          "an unknown setting should name its module's: %s", err);
    CHECK(patch_parse("{\"version\":2,\"engine\":\"va\",\"params\":{\"cutoff\":800}}", &q, err, sizeof err, warn,
                      sizeof warn) != 0, "a flat \"params\" accepted");
    CHECK(patch_parse("{\"version\":1,\"engine\":\"va\"}", &q, err, sizeof err, warn, sizeof warn) != 0,
          "a version 1 patch accepted");
    /* written back as a tree, read again: the same values */
    patch_setting_t set[PATCH_MAX_PARAMS];
    for (int i = 0; i < p.n; i++) {
        set[i].role = p.desc[i]->role;
        snprintf(set[i].value, sizeof set[i].value, "%.9g", (double)p.values[i]);
    }
    static char text[4096];
    snprintf(text, sizeof text, "{\"version\":2,\"engine\":\"va\",\n");
    patch_write_settings(put_buf, text, set, p.n, 2);
    strncat(text, "\n}\n", sizeof text - strlen(text) - 1);
    CHECK(patch_parse(text, &q, err, sizeof err, warn, sizeof warn) == 0, "written tree refused: %s\n%s", err, text);
    int same = q.n == p.n;
    for (int i = 0; same && i < p.n; i++)
        same = value_of(&q, p.desc[i]->name) == p.values[i];
    CHECK(same, "written tree reads differently:\n%s", text);
}

/* a route's range in a patch: "from"/"to" in the destination's units, an older "amount" read as the range that plays
 * the same (around the value for a bipolar source, from it for the others; a note's routes in fractions), one end
 * alone refused, and a song track's settings resolved too (patch_resolve_routes) */
static void route_ranges(void)
{
    static patch_t p;
    char err[512], warn[512];
    const char *legacy = "{\"version\":2,\"engine\":\"va\",\"filter\":{\"cutoff\":1000},"
                         "\"route1\":{\"source\":\"mlfo1\",\"destination\":\"filter.cutoff\",\"amount\":0.25},"
                         "\"route2\":{\"source\":\"macro1\",\"destination\":\"filter.cutoff\",\"amount\":-0.3},"
                         "\"vroute1\":{\"source\":\"vlfo\",\"destination\":\"pitch\",\"amount\":0.01},"
                         "\"vroute2\":{\"source\":\"vmseg\",\"destination\":\"level\",\"amount\":0.5}}";
    CHECK(patch_parse(legacy, &p, err, sizeof err, warn, sizeof warn) == 0, "older routes refused: %s", err);
    const int ci = param_find(p.engine->params, p.engine->param_count, "cutoff");
    const float b = param_to_norm(&p.engine->params[ci], 1000.0f);
    CHECK(fabsf(value_of(&p, "route1_from") - (b - 0.25f)) < 1e-6f && fabsf(value_of(&p, "route1_to") - (b + 0.25f)) < 1e-6f,
          "an LFO's amount: %g .. %g, %g .. %g expected", (double)value_of(&p, "route1_from"),
          (double)value_of(&p, "route1_to"), (double)(b - 0.25f), (double)(b + 0.25f));
    CHECK(fabsf(value_of(&p, "route2_from") - b) < 1e-6f && fabsf(value_of(&p, "route2_to") - (b - 0.3f)) < 1e-6f,
          "a macro's amount: %g .. %g", (double)value_of(&p, "route2_from"), (double)value_of(&p, "route2_to"));
    CHECK(value_of(&p, "vroute1_from") == -0.01f && value_of(&p, "vroute1_to") == 0.01f &&
              value_of(&p, "vroute2_from") == 0.0f && value_of(&p, "vroute2_to") == 0.5f,
          "a note's amounts: %g .. %g, %g .. %g", (double)value_of(&p, "vroute1_from"), (double)value_of(&p, "vroute1_to"),
          (double)value_of(&p, "vroute2_from"), (double)value_of(&p, "vroute2_to"));

    const char *units = "{\"version\":2,\"engine\":\"va\",\"route1\":{\"source\":\"mlfo1\","
                        "\"destination\":\"filter.cutoff\",\"from\":400,\"to\":2400}}";
    CHECK(patch_parse(units, &p, err, sizeof err, warn, sizeof warn) == 0, "a range in Hz refused: %s", err);
    const float f400 = param_to_norm(&p.engine->params[ci], 400.0f), f2400 = param_to_norm(&p.engine->params[ci], 2400.0f);
    CHECK(fabsf(value_of(&p, "route1_from") - f400) < 1e-5f && fabsf(value_of(&p, "route1_to") - f2400) < 1e-5f,
          "400 .. 2400 Hz read as %g .. %g (%g .. %g)", (double)value_of(&p, "route1_from"),
          (double)value_of(&p, "route1_to"), (double)f400, (double)f2400);
    CHECK(fabsf(patch_route_units(&p.engine->params[ci], value_of(&p, "route1_from")) - 400.0f) < 0.01f,
          "the range does not come back in Hz");

    const char *half = "{\"version\":2,\"engine\":\"va\",\"route1\":{\"source\":\"mlfo1\","
                       "\"destination\":\"filter.cutoff\",\"to\":2400}}";
    CHECK(patch_parse(half, &p, err, sizeof err, warn, sizeof warn) != 0 && strstr(err, "from"),
          "a range with one end accepted (%s)", err);

    /* a song track's own settings on a patch already read */
    CHECK(patch_parse(units, &p, err, sizeof err, warn, sizeof warn) == 0, "%s", err);
    json_t *t = json_parse("{\"route1\":{\"from\":100,\"to\":200}}", err, sizeof err);
    CHECK(t && patch_set_params(&p, t, err, sizeof err, warn, sizeof warn) == 0 && patch_resolve_routes(&p, err, sizeof err) == 0,
          "track settings: %s", err);
    CHECK(fabsf(patch_route_units(&p.engine->params[ci], value_of(&p, "route1_to")) - 200.0f) < 0.01f,
          "a track's range not applied: to = %g Hz", (double)patch_route_units(&p.engine->params[ci], value_of(&p, "route1_to")));
    json_free(t);
}

void suite_patch(void)
{
    static patch_t p; /* large */
    module_tree();
    route_ranges();
    char err[512], warn[512];
    CHECK(patch_parse("{\"version\":2,\"engine\":\"micro\"}", &p, err, sizeof err, warn, sizeof warn) == 0 &&
              p.clip_n == 0, "bare patch refused: %s", err);
    const char *clip = "{\"bpm\":60,\"length\":8,\"loop\":true,\"notes\":[{\"pitch\":60,\"start\":0,\"length\":2,"
                       "\"velocity\":90},{\"pitch\":67,\"start\":4,\"length\":1},{\"pitch\":72,\"start\":9,\"length\":1}]}";
    CHECK(patch_parse_clip(clip, &p, err, sizeof err) == 0, "clip refused: %s", err);
    CHECK(p.clip_n == 3 && p.clip_beats == 8.0f && p.bpm == 60.0f && p.clip[1][3] == 100.0f,
          "clip read: %d notes, %g beats, %g bpm, default velocity %g", p.clip_n, (double)p.clip_beats, (double)p.bpm,
          (double)p.clip[1][3]);
    seq_t s;
    seq_init(&s);
    const float len = patch_audition(&p, NULL, &s, err, sizeof err);
    CHECK(len == 8.0f && note_ons(&s) == 2, "clip played: %g s, %d notes (8 s, 2 expected: one past the end)",
          (double)len, note_ons(&s));
    seq_free(&s);
    seq_init(&s); /* notes given explicitly (a song's track): the phrase, not the clip */
    patch_audition(&p, "C4 E4", &s, err, sizeof err);
    CHECK(note_ons(&s) == 2, "explicit phrase over a clip: %d notes", note_ons(&s));
    seq_free(&s);

    const char *bad[] = {
        "{\"notes\":[]}",
        "{\"length\":4,\"notes\":[{\"pitch\":200,\"start\":0,\"length\":1}]}",
        "{\"length\":4,\"notes\":[{\"pitch\":60,\"start\":0,\"length\":0}]}",
        "{\"length\":4,\"bpm\":5,\"notes\":[]}",
    };
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++)
        CHECK(patch_parse_clip(bad[i], &p, err, sizeof err) != 0 && err[0], "bad clip %u accepted", i);

    /* a patch is the instrument alone: notes in it are refused, with where they go */
    CHECK(patch_parse("{\"version\":2,\"engine\":\"micro\",\"clip\":{\"length\":4,\"notes\":[]}}", &p, err, sizeof err,
                      warn, sizeof warn) != 0 && strstr(err, "clips/"), "a patch with a clip accepted: %s", err);
    CHECK(patch_parse("{\"version\":2,\"engine\":\"micro\",\"audition\":{\"notes\":\"C4\"}}", &p, err, sizeof err,
                      warn, sizeof warn) != 0, "a patch with an audition accepted");

    /* without a clip: the default phrase, a bar of sixteenths on C3 at 120 bpm (2 s) */
    CHECK(patch_parse("{\"version\":2,\"engine\":\"micro\"}", &p, err, sizeof err, warn, sizeof warn) == 0, "bare patch");
    seq_init(&s);
    const float l2 = patch_audition(&p, NULL, &s, err, sizeof err);
    CHECK(note_ons(&s) == 4 && l2 > 1.99f && l2 < 2.01f, "default phrase: %d notes over %g s", note_ons(&s), (double)l2);
    seq_free(&s);
}
