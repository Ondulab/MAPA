/* Tests hôte de la lecture des partitions et des lecteurs (JSON). */
#include "score_json.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static pb_clip_t clips[4];
static pb_score_t score = {.clips = clips, .cap = 4};
static char err[160];

static int parse(const char *json) { return pb_score_parse(json, strlen(json), &score, 4, err, sizeof err); }

static void test_score(void)
{
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"role\":\"Rouge-gorge\",\"voices_reserved\":2,"
                 "\"clips\":[{\"id\":12,\"file\":\"nappe_aube.wav\",\"at_us\":20000000,\"in\":0,\"len\":3600000,"
                 "\"speed\":1.0,\"gain_db\":-6.0206,\"fade_in_ms\":4000,\"fade_out_ms\":6000,"
                 "\"curve_in\":\"s\",\"curve_out\":\"log\"},"
                 "{\"id\":13,\"file\":\"pluie.wav\",\"at_us\":0,\"loop\":true}],"
                 "\"holds\":[{\"at_us\":90000000,\"name\":\"b\"},{\"at_us\":80000000,\"name\":\"a\"}],"
                 "\"end_us\":180000000}") == 0);
    assert(score.voices_reserved == 2 && score.n_clips == 2 && score.end_us == 180000000);
    const pb_clip_t *c = &score.clips[0];
    assert(c->id == 12 && !strcmp(c->file, "nappe_aube.wav") && c->at_us == 20000000 && c->len == 3600000);
    assert(fabsf(c->gain - 0.5f) < 1e-3f && c->fade_in_ms == 4000 && c->fade_out_ms == 6000);
    assert(c->curve_in == VOICE_CURVE_S && c->curve_out == VOICE_CURVE_POWER);
    assert(score.clips[1].loop && score.clips[1].speed == 1.0f && score.clips[1].gain == 1.0f);
    assert(score.n_holds == 2 && score.holds_us[0] == 80000000 && score.holds_us[1] == 90000000); /* triés */

    /* refus : tout ou rien */
    assert(parse("{\"format\":\"mapa-score\",\"version\":2}") == -1 && strstr(err, "version 1"));
    assert(parse("pas du json") == -1 && score.n_clips == 0);
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"voices_reserved\":5}") == -1);
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"clips\":[{\"id\":1,\"file\":\"../x.wav\",\"at_us\":0}]}") == -1);
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"clips\":[{\"id\":1,\"file\":\"x.wav\",\"at_us\":0,\"speed\":3}]}") == -1);
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"clips\":[{\"id\":1,\"file\":\"x.wav\"}]}") == -1); /* at_us requis */
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"clips\":[{\"id\":1,\"file\":\"x.wav\",\"at_us\":0},"
                 "{\"id\":1,\"file\":\"y.wav\",\"at_us\":0}]}") == -1 && strstr(err, "double"));
    assert(parse("{\"format\":\"mapa-score\",\"version\":1,\"clips\":[{\"id\":1,\"file\":\"x.wav\",\"at_us\":0,"
                 "\"curve_in\":\"exp\"}]}") == -1);
    char big[1024] = "{\"format\":\"mapa-score\",\"version\":1,\"clips\":[";
    for (int k = 0; k < 5; ++k)
        snprintf(big + strlen(big), sizeof big - strlen(big), "%s{\"id\":%d,\"file\":\"x.wav\",\"at_us\":0}",
                 k ? "," : "", k);
    strcat(big, "]}");
    assert(parse(big) == -1 && strstr(err, "trop de clips"));
}

static void test_players(void)
{
    pb_player_def_t defs[PB_PLAYERS];
    const char *ok = "{\"format\":\"mapa-players\",\"version\":1,\"players\":["
                     "{\"slot\":0,\"file\":\"appel_court.wav\",\"in\":19200,\"out\":237600,\"loop\":false,"
                     "\"xfade_ms\":40,\"gain_db\":-6,\"speed\":1,\"fade_out_ms\":200,\"mode\":\"retrigger\","
                     "\"start\":\"immediate\",\"group\":0},"
                     "{\"slot\":3,\"file\":\"bourdon.wav\",\"loop\":true,\"mode\":\"gate\",\"start\":\"synced\",\"group\":2}]}";
    assert(pb_players_parse(ok, strlen(ok), defs, err, sizeof err) == 0);
    assert(defs[0].defined && defs[0].mode == PB_MODE_RETRIGGER && defs[0].in == 19200 && defs[0].out == 237600);
    assert(!defs[0].synced && defs[0].fade_out_ms == 200 && fabsf(defs[0].gain - 0.501f) < 1e-3f);
    assert(defs[3].defined && defs[3].loop && defs[3].mode == PB_MODE_GATE && defs[3].synced && defs[3].group == 2);
    assert(!defs[1].defined && !defs[7].defined);
    const char *bad[] = {
        "{\"format\":\"mapa-players\",\"version\":1,\"players\":[{\"slot\":8,\"file\":\"a.wav\"}]}",
        "{\"format\":\"mapa-players\",\"version\":1,\"players\":[{\"slot\":0,\"file\":\"a.wav\",\"mode\":\"loop\"}]}",
        "{\"format\":\"mapa-players\",\"version\":1,\"players\":[{\"slot\":0,\"file\":\"a.wav\",\"in\":10,\"out\":5}]}",
        "{\"format\":\"mapa-players\",\"version\":1,\"players\":[{\"slot\":0,\"file\":\"a.wav\"},{\"slot\":0,\"file\":\"b.wav\"}]}",
        "{\"format\":\"mapa-players\",\"version\":1,\"players\":[{\"slot\":0,\"file\":\"dir/a.wav\"}]}",
        "{\"format\":\"mapa-players\",\"version\":1}",
    };
    defs[0].defined = true;
    for (size_t k = 0; k < sizeof bad / sizeof bad[0]; ++k)
        assert(pb_players_parse(bad[k], strlen(bad[k]), defs, err, sizeof err) == -1);
    assert(defs[0].defined && defs[3].defined); /* refus : définitions précédentes intactes */
    assert(pb_valid_file_name("a b é.wav") && !pb_valid_file_name(".hidden") && !pb_valid_file_name(""));
}

int main(void)
{
    test_score();
    test_players();
    printf("JSON : partition (clips, courbes, points d'arrêt triés) et lecteurs ; refus tout ou rien OK\n");
    return 0;
}
