#include "audio_fx.h"
#include "mapa_protocol.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double tone_gain(mapa_fx_config_t c, float rate, float hz)
{
    mapa_audio_fx_t fx;
    mapa_audio_fx_init(&fx, rate, &c);
    double input=0, output=0;
    for (int i=0; i<(int)rate; ++i) {
        float l=.1f*sinf(6.28318530718f*hz*(float)i/rate), r=0, original=l;
        mapa_audio_fx_filter(&fx, &l, &r);
        assert(r == 0); /* channel isolation */
        if (i>(int)rate/2) { input += original*original; output += l*l; }
    }
    return 10*log10(output/input);
}
static void response_tests(float rate)
{
    mapa_fx_config_t c=mapa_fx_defaults();
    assert(fabs(tone_gain(c, rate, 1000))<1e-6);
    c.hpf_hz=200;
    assert(fabs(tone_gain(c, rate, 200)+3.0103)<.05);
    assert(tone_gain(c, rate, 20)<-39);
    assert(fabs(tone_gain(c, rate, 3000))<.01);
    c=mapa_fx_defaults(); c.lpf_hz=2000;
    assert(fabs(tone_gain(c, rate, 2000)+3.0103)<.05);
    assert(tone_gain(c, rate, 10000)<-25);
    c=mapa_fx_defaults(); c.eq[1]=(mapa_eq_band_t){1000, 9, 2};
    assert(fabs(tone_gain(c, rate, 1000)-9)<.05);
    c.eq[1].db=-12;
    assert(fabs(tone_gain(c, rate, 1000)+12)<.05);
    c.enabled=0;
    assert(fabs(tone_gain(c, rate, 1000))<1e-6);
}
static void limiter_tests(void)
{
    mapa_audio_fx_t fx;
    mapa_fx_config_t c=mapa_fx_defaults(); c.limiter=1; c.ceiling_db=-6; c.release_ms=100;
    mapa_audio_fx_init(&fx, 48000, &c);
    float ceiling=powf(10, -.3f), l=4, r=-2;
    mapa_audio_fx_limit(&fx, &l, &r);
    assert(fabsf(l-ceiling)<1e-6f && fabsf(r/l+.5f)<1e-6f);
    float initial=fx.limiter_gain;
    for (int i=0; i<4800; ++i) { l=r=0; mapa_audio_fx_limit(&fx, &l, &r); }
    assert(fabsf(fx.limiter_gain-(1-(1-initial)*expf(-1)))<.001f);
    for (int i=0; i<20000; ++i) {
        l=30*sinf((float)i); r=20*cosf((float)i);
        mapa_audio_fx_limit(&fx, &l, &r);
        assert(fabsf(l)<=ceiling+1e-6f && fabsf(r)<=ceiling+1e-6f);
    }
    l=NAN; r=INFINITY; mapa_audio_fx_limit(&fx, &l, &r);
    assert(l==0 && r==0);
}
static void delay_tests(float rate)
{
    const int capacity=48002;
    float *memory=malloc((size_t)capacity*2*sizeof(float)); assert(memory);
    /* Deliberately dirty storage: no stale sample may leak before it has been written. */
    for (int i=0; i<capacity*2; ++i) memory[i]=99;
    mapa_audio_fx_t fx;
    mapa_fx_config_t c=mapa_fx_defaults();
    c.delay=1; c.delay_ms=100; c.feedback=.5f; c.mix=.4f; c.tone_hz=12000;
    mapa_audio_fx_init(&fx, rate, &c); mapa_audio_fx_delay_buffer(&fx, memory, capacity);
    for (int i=0; i<(int)rate; ++i) { float l=0,r=0; mapa_audio_fx_filter(&fx,&l,&r); assert(l==0 && r==0); }
    int delay=(int)lroundf(rate*.1f);
    float first=0, second=0;
    for (int i=0; i<delay*3; ++i) {
        float l=i==0?1:0, r=0; mapa_audio_fx_filter(&fx,&l,&r);
        assert(r==0 && isfinite(l));
        if (i==delay) first=l;
        if (i==delay*2) second=l;
        if (i>0 && i<delay) assert(l==0);
    }
    float alpha=1-expf(-6.28318530718f*12000/rate);
    assert(fabsf(first-.4f*alpha)<1e-4f);
    assert(fabsf(second-.4f*.5f*alpha*alpha)<1e-4f);
    mapa_audio_fx_clear(&fx);
    for (int i=0; i<delay*3; ++i) { float l=0,r=0; mapa_audio_fx_filter(&fx,&l,&r); assert(l==0 && r==0); }
    /* Exercise longest tap and repeated retiming under the address sanitizer. */
    c.delay_ms=1000; c.feedback=.85f; c.mix=.6f;
    for (int i=0; i<(int)rate*2; ++i) {
        if (i%240==0) assert(mapa_audio_fx_set(&fx,&c));
        float l=.1f*sinf(i*.1f), r=-l; mapa_audio_fx_filter(&fx,&l,&r);
        assert(isfinite(l) && isfinite(r) && fabsf(l)<4);
    }
    free(memory);
}
static void transitions(void)
{
    mapa_audio_fx_t fx;
    mapa_fx_config_t c=mapa_fx_defaults();
    mapa_audio_fx_init(&fx,48000,&c);
    float previous=0;
    for (int i=0;i<48000;++i) {
        if (i%240==0) {
            c.hpf_hz=(i/240)%2 ? 20 : 20000;
            c.eq[0]=(mapa_eq_band_t){20, 12, 8};
            c.eq[1]=(mapa_eq_band_t){19900, -12, .25f};
            assert(mapa_audio_fx_set(&fx,&c));
        }
        float l=.1f*sinf(i*.02f),r=l;
        mapa_audio_fx_filter(&fx,&l,&r);
        assert(isfinite(l) && l==r && fabsf(l-previous)<.05f);
        previous=l;
    }
    c.hpf_hz=1234;
    for(int i=0;i<2400;++i) {
        if(i%240==0) assert(mapa_audio_fx_set(&fx,&c));
        float l=0,r=0; mapa_audio_fx_filter(&fx,&l,&r);
    }
    assert(mapa_fx_equal(&fx.current,&c) && fx.transition==0);
}
static void reverb_tests(float rate)
{
    float *memory=malloc(MAPA_REVERB_SAMPLES*sizeof(float)); assert(memory);
    for(int i=0;i<MAPA_REVERB_SAMPLES;++i) memory[i]=NAN;
    mapa_audio_fx_t fx;
    mapa_fx_config_t c=mapa_fx_defaults();c.reverb=1;c.reverb_decay=.8f;c.reverb_mix=.4f;c.reverb_predelay=30;
    mapa_audio_fx_init(&fx,rate,&c);mapa_audio_fx_reverb_buffer(&fx,memory,MAPA_REVERB_SAMPLES);
    for(int i=0;i<(int)rate;++i){float l=0,r=0;mapa_audio_fx_filter(&fx,&l,&r);assert(l==0&&r==0);}
    double early=0,late=0,rightEnergy=0,difference=0;int nonzero=0;
    for(int i=0;i<(int)rate*3;++i){
        float l=i==0?1:0,r=0;mapa_audio_fx_filter(&fx,&l,&r);assert(isfinite(l)&&isfinite(r));
        if(i>0 && i<(int)(rate*.055f)) assert(l==0&&r==0); // pre-delay + shortest FDN line
        if(i>(int)(rate*.055f)&&i<(int)rate){early+=l*l+r*r;rightEnergy+=r*r;difference+=(l-r)*(l-r);if(fabsf(l)>1e-7f)++nonzero;}
        if(i>(int)rate*2)late+=l*l+r*r;
    }
    assert(early>1e-5 && rightEnergy>1e-6 && difference>1e-6 && nonzero>1000);
    assert(late<early*1e-8); // the tail actually decays, including the damped feedback
    mapa_audio_fx_clear(&fx);
    for(int i=0;i<(int)rate;++i){float l=0,r=0;mapa_audio_fx_filter(&fx,&l,&r);assert(l==0&&r==0);}
    c.reverb_decay=8;c.reverb_damping=0;c.reverb_mix=.6f;
    for(int i=0;i<(int)rate*3;++i){
        if(i%240==0){c.reverb_predelay=(i/240)%2?0:100;assert(mapa_audio_fx_set(&fx,&c));}
        float l=.2f*sinf(i*.13f),r=.2f*cosf(i*.11f);mapa_audio_fx_filter(&fx,&l,&r);
        assert(isfinite(l)&&isfinite(r)&&fabsf(l)<4&&fabsf(r)<4);
    }
    c.modules&=~MAPA_FX_REVERB;
    for(int i=0;i<(int)rate;++i){if(i%240==0)assert(mapa_audio_fx_set(&fx,&c));float l=.1f,r=-.2f;mapa_audio_fx_filter(&fx,&l,&r);if(i>(int)rate/2)assert(fabsf(l-.1f)<1e-5f&&fabsf(r+.2f)<1e-5f);}
    free(memory);
}
static void protocol_tests(void)
{
    mapa_fx_config_t c=mapa_fx_defaults(), decoded;
    c.delay=1; c.hpf_hz=80; c.eq[2].db=3; c.limiter=1;
    c.reverb=1;c.reverb_decay=3.2f;c.reverb_damping=.63f;c.reverb_mix=.41f;c.reverb_predelay=83;
    c.eq_on=0;c.modules=MAPA_FX_REVERB|MAPA_FX_DELAY;
    uint8_t data[192]; int32_t revision=0;
    int n=mapa_fx_encode(data,sizeof data,123,&c); assert(n>0);
    mapa_osc_msg_t m; assert(mapa_osc_parse(data,(size_t)n,&m)==0);
    assert(mapa_fx_decode(&m,&revision,&decoded) && revision==123 && mapa_fx_equal(&c,&decoded));
    m.argv[22].v.f=NAN;assert(!mapa_fx_decode(&m,&revision,&decoded));m.argv[22].v.f=c.reverb_decay;
    m.argv[28].v.i=32;assert(!mapa_fx_decode(&m,&revision,&decoded));m.argv[28].v.i=c.modules;
    m.argv[2].v.f=NAN; assert(!mapa_fx_decode(&m,&revision,&decoded));
    assert(mapa_fx_equal(&c,&decoded)); /* rejection leaves destination untouched */
    m.argv[2].v.f=80; m.argv[0].type='f'; assert(!mapa_fx_decode(&m,&revision,&decoded));
    c.feedback=.9f; assert(!mapa_fx_valid(&c) && mapa_fx_encode(data,sizeof data,1,&c)<0);
    c=mapa_fx_defaults(); c.eq[1].q=0; assert(!mapa_fx_valid(&c));
}
int main(int argc, char **argv)
{
    if(argc>1){
        uint8_t packet[256];FILE *file=fopen(argv[1],"rb");assert(file);
        size_t size=fread(packet,1,sizeof packet,file);fclose(file);
        mapa_osc_msg_t msg;mapa_fx_config_t c;int32_t revision=0;
        assert(mapa_osc_parse(packet,size,&msg)==0 && mapa_fx_decode(&msg,&revision,&c));
        assert(revision==987 && c.reverb==1 && fabsf(c.reverb_decay-3.25f)<1e-6f && c.modules==31 && c.eq_on==0);
    }
    protocol_tests(); response_tests(44100); response_tests(48000);
    limiter_tests(); delay_tests(44100); delay_tests(48000); reverb_tests(44100); reverb_tests(48000); transitions();
    puts("Effets : réponses 44,1/48 kHz, bypass, stéréo, limiteur, écho, réverbération, transitions et OSC invalides OK");
    return 0;
}
