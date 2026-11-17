#include "audio_fx.h"
#include <math.h>
#include <string.h>

/* Biquads: Robert Bristow-Johnson / W3C Audio EQ Cookbook.
 * https://www.w3.org/TR/audio-eq-cookbook/
 * Coefficients computed in double, processing float on ESP32's FPU. */
static void design(mapa_biquad_t *b, int type, float hz, float db, float q, float rate)
{
    memset(b, 0, sizeof *b);
    if (hz == 0 || (type == 2 && db == 0)) return;
    double f = fmin((double)hz, (double)rate * .45);
    double w = 6.283185307179586 * f / rate, c = cos(w), alpha = sin(w)/(2.0*q);
    double b0, b1, b2, a0 = 1+alpha, a1 = -2*c, a2 = 1-alpha;
    if (type == 0) { b0=(1+c)*.5; b1=-(1+c); b2=b0; }
    else if (type == 1) { b0=(1-c)*.5; b1=1-c; b2=b0; }
    else {
        double a=pow(10.0, db/40.0);
        b0=1+alpha*a; b1=-2*c; b2=1-alpha*a;
        a0=1+alpha/a; a2=1-alpha/a;
    }
    b->b0=(float)(b0/a0); b->b1=(float)(b1/a0); b->b2=(float)(b2/a0);
    b->a1=(float)(a1/a0); b->a2=(float)(a2/a0); b->active=true;
}
static void bank_configure(mapa_fx_bank_t *bank, const mapa_fx_config_t *c, float rate)
{
    memset(bank, 0, sizeof *bank);
    if (!c->enabled) return;
    if (c->filters_on && (c->modules & MAPA_FX_FILTERS)) {
        design(&bank->filters[0], 0, c->hpf_hz, 0, .70710678f, rate);
        design(&bank->filters[1], 1, c->lpf_hz, 0, .70710678f, rate);
    }
    if (c->eq_on && (c->modules & MAPA_FX_EQ))
        for (int i=0; i<MAPA_FX_BANDS; ++i) design(&bank->filters[i+2], 2, c->eq[i].hz, c->eq[i].db, c->eq[i].q, rate);
}
static float sample(mapa_fx_bank_t *bank, float x, int ch)
{
    for (int i=0; i<5; ++i) {
        mapa_biquad_t *b=&bank->filters[i];
        if (!b->active) continue;
        float y=b->b0*x+b->z1[ch];
        b->z1[ch]=b->b1*x-b->a1*y+b->z2[ch];
        b->z2[ch]=b->b2*x-b->a2*y;
        /* Prevent subnormals from lingering after the input stops. */
        if (fabsf(b->z1[ch]) < 1e-20f) b->z1[ch]=0;
        if (fabsf(b->z2[ch]) < 1e-20f) b->z2[ch]=0;
        x=y;
    }
    return x;
}
static void reverb_configure(mapa_audio_fx_t *fx)
{
    for (int i=0; i<4; ++i) fx->rev_goal[i]=powf(.001f, fx->rev_length[i]/(fx->rev_rate*fx->current.reverb_decay));
    float cutoff=fx->rev_rate*.42f*powf(1000.0f/(fx->rev_rate*.42f), fx->current.reverb_damping);
    fx->rev_alpha=1-expf(-6.28318530718f*cutoff/fx->rev_rate);
    int next=(int)(fx->current.reverb_predelay*fx->rev_rate*.001f);
    if (next != fx->pre_new) { fx->pre_old=fx->pre_new; fx->pre_new=next; fx->pre_transition=fx->transition_length/4; }
}
void mapa_audio_fx_init(mapa_audio_fx_t *fx, float rate, const mapa_fx_config_t *config)
{
    memset(fx, 0, sizeof *fx);
    fx->rate=isfinite(rate) && rate >= 8000 ? rate : 48000;
    fx->current=fx->target=mapa_fx_valid(config) ? *config : mapa_fx_defaults();
    fx->transition_length=(int)(fx->rate*.02f); /* 20 ms crossfade, no added delay */
    fx->smooth=1.0f/fx->transition_length;
    fx->rev_rate=fx->rate*.25f;
    bank_configure(&fx->bank[0], &fx->current, fx->rate);
    fx->ceiling=powf(10, fx->current.ceiling_db/20);
    fx->release=expf(-1/(fx->rate*fx->current.release_ms*.001f));
    fx->limiter_gain=1;
    fx->delay_old=fx->delay_new=fx->current.delay_ms*fx->rate*.001f;
    fx->delay_feedback=fx->current.feedback;
    fx->delay_tone=1-expf(-6.28318530718f*fx->current.tone_hz/fx->rate);
    const int lengths[4]={1423,1789,1999,2137};
    for (int i=0; i<4; ++i) {
        int n=(int)(lengths[i]*fx->rev_rate/48000);
        fx->rev_length[i]=n < MAPA_REVERB_LINE_CAP ? n|1 : MAPA_REVERB_LINE_CAP-1;
    }
    reverb_configure(fx);
    for (int i=0; i<4; ++i) fx->rev_gain[i]=fx->rev_goal[i];
}
static bool same_filters(const mapa_fx_config_t *a,const mapa_fx_config_t *b)
{
    if(a->enabled!=b->enabled || a->hpf_hz!=b->hpf_hz || a->lpf_hz!=b->lpf_hz || a->filters_on!=b->filters_on ||
       a->eq_on!=b->eq_on || ((a->modules^b->modules)&(MAPA_FX_FILTERS|MAPA_FX_EQ))) return false;
    for(int i=0;i<MAPA_FX_BANDS;++i)if(a->eq[i].hz!=b->eq[i].hz || a->eq[i].db!=b->eq[i].db || a->eq[i].q!=b->eq[i].q)return false;
    return true;
}
bool mapa_audio_fx_set(mapa_audio_fx_t *fx, const mapa_fx_config_t *config)
{
    if (!mapa_fx_valid(config)) return false;
    fx->target=*config;
    if (!fx->transition && !mapa_fx_equal(&fx->current, &fx->target)) {
        /* Start a new bank, crossfade instead of interpolating unstable coefficients.
         * Further edits wait for this transition to end, then use the latest target. */
        if(!same_filters(&fx->current,&fx->target)) {
            bank_configure(&fx->bank[1-fx->front], &fx->target, fx->rate);
            fx->transition=fx->transition_length;
        }
        fx->current=fx->target;
        fx->ceiling=powf(10, fx->current.ceiling_db/20);
        fx->release=expf(-1/(fx->rate*fx->current.release_ms*.001f));
        float next=fx->current.delay_ms*fx->rate*.001f;
        if (next != fx->delay_new) {
            fx->delay_old=fx->delay_new; fx->delay_new=next;
            fx->delay_transition=fx->transition_length;
        }
        fx->delay_tone=1-expf(-6.28318530718f*fx->current.tone_hz/fx->rate);
        reverb_configure(fx);
    }
    return true;
}
void mapa_audio_fx_delay_buffer(mapa_audio_fx_t *fx, float *buffer, int frames)
{
    fx->delay_buffer=buffer; fx->delay_capacity=frames;
    fx->delay_write=fx->delay_valid=0;
}
void mapa_audio_fx_clear(mapa_audio_fx_t *fx)
{
    for (int bank=0; bank<2; ++bank)
        for (int i=0; i<5; ++i) {
            memset(fx->bank[bank].filters[i].z1, 0, sizeof fx->bank[bank].filters[i].z1);
            memset(fx->bank[bank].filters[i].z2, 0, sizeof fx->bank[bank].filters[i].z2);
        }
    fx->delay_valid=0; fx->delay_lp[0]=fx->delay_lp[1]=0;
    memset(fx->rev_valid,0,sizeof fx->rev_valid);
    memset(fx->diff_valid,0,sizeof fx->diff_valid);
    memset(fx->rev_lp,0,sizeof fx->rev_lp);
    memset(fx->rev_input,0,sizeof fx->rev_input);memset(fx->rev_output,0,sizeof fx->rev_output);memset(fx->rev_step,0,sizeof fx->rev_step);
    fx->rev_phase=0;
    fx->pre_valid=0;
}
void mapa_audio_fx_reverb_buffer(mapa_audio_fx_t *fx, float *buffer, int samples)
{
    fx->reverb_buffer=samples >= MAPA_REVERB_SAMPLES ? buffer : NULL;
    memset(fx->rev_valid,0,sizeof fx->rev_valid);
    memset(fx->diff_valid,0,sizeof fx->diff_valid);
    memset(fx->rev_lp,0,sizeof fx->rev_lp);
    memset(fx->rev_input,0,sizeof fx->rev_input);memset(fx->rev_output,0,sizeof fx->rev_output);memset(fx->rev_step,0,sizeof fx->rev_step);
    fx->rev_phase=0;
    fx->pre_valid=0;
}
static float tap(const mapa_audio_fx_t *fx, float delay, int ch)
{
    int whole=(int)delay;
    if (whole+1 >= fx->delay_capacity || fx->delay_valid <= whole+1) return 0;
    int p=fx->delay_write-whole;
    if (p < 0) p+=fx->delay_capacity;
    int previous=p == 0 ? fx->delay_capacity-1 : p-1;
    float a=fx->delay_buffer[2*p+ch], b=fx->delay_buffer[2*previous+ch];
    return a+(b-a)*(delay-whole);
}
static void delay_process(mapa_audio_fx_t *fx, float *l, float *r)
{
    if (!fx->delay_buffer) return;
    bool active=fx->current.enabled && fx->current.delay && (fx->current.modules & MAPA_FX_DELAY);
    float wanted=active ? fx->current.mix : 0;
    if (wanted == 0 && fx->delay_mix < 1e-6f) {
        fx->delay_mix=0; fx->delay_valid=0;
        fx->delay_lp[0]=fx->delay_lp[1]=0;
        return;
    }
    fx->delay_mix += (wanted-fx->delay_mix)*fx->smooth;
    fx->delay_feedback += (fx->current.feedback-fx->delay_feedback)*fx->smooth;
    float wet[2];
    for (int ch=0; ch<2; ++ch) {
        wet[ch]=tap(fx, fx->delay_new, ch);
        if (fx->delay_transition) {
            float t=1-(float)fx->delay_transition/fx->transition_length;
            float old=tap(fx, fx->delay_old, ch);
            wet[ch]=old+(wet[ch]-old)*t;
        }
        fx->delay_lp[ch] += fx->delay_tone*(wet[ch]-fx->delay_lp[ch]);
        if (fabsf(fx->delay_lp[ch]) < 1e-20f) fx->delay_lp[ch]=0;
        float dry=ch == 0 ? *l : *r;
        float feedback=fx->delay_lp[ch]*fx->delay_feedback;
        /* Bound the feedback line under extreme EQ boosts; avoid runaway echoes. */
        float stored=(active ? dry : 0)+feedback;
        fx->delay_buffer[2*fx->delay_write+ch]=stored < -4 ? -4 : stored > 4 ? 4 : stored;
    }
    if (fx->delay_transition) --fx->delay_transition;
    if (++fx->delay_write == fx->delay_capacity) fx->delay_write=0;
    if (fx->delay_valid < fx->delay_capacity) ++fx->delay_valid;
    *l += (fx->delay_lp[0]-*l)*fx->delay_mix;
    *r += (fx->delay_lp[1]-*r)*fx->delay_mix;
}
/* Compact stereo FDN: orthonormal Hadamard feedback, per-line RT60 losses,
 * low-pass damping and two input allpasses. Original implementation; topology:
 * J. O. Smith, Physical Audio Signal Processing, FDN Reverberation.
 * https://www.dsprelated.com/freebooks/pasp/FDN_Reverberation.html
 * All buffers are provided by the owner. Valid counters avoid dirty PSRAM reads. */
static float predelay(mapa_audio_fx_t *fx, int frames, int ch, float dry)
{
    if (frames == 0) return dry;
    if (frames >= MAPA_REVERB_PRE_CAP || fx->pre_valid < frames) return 0;
    int p=fx->pre_pos-frames; if (p<0) p+=MAPA_REVERB_PRE_CAP;
    return fx->reverb_buffer[4*MAPA_REVERB_LINE_CAP+2*p+ch];
}
static float diffuse(mapa_audio_fx_t *fx, float x, int line)
{
    const int lengths[4]={241,73,269,89};
    int n=(int)(lengths[line]*fx->rev_rate/48000); if (n>=MAPA_REVERB_DIFF_CAP) n=MAPA_REVERB_DIFF_CAP-1;
    float *buffer=fx->reverb_buffer+4*MAPA_REVERB_LINE_CAP+2*MAPA_REVERB_PRE_CAP+line*MAPA_REVERB_DIFF_CAP;
    int p=fx->diff_pos[line];
    float delayed=fx->diff_valid[line] >= n ? buffer[p] : 0;
    float y=delayed-.6f*x;
    buffer[p]=x+.6f*y;
    fx->diff_pos[line]=p+1>=n ? 0 : p+1;
    if (fx->diff_valid[line]<n) ++fx->diff_valid[line];
    return y;
}
static void reverb_tick(mapa_audio_fx_t *fx, const float input[2], float output[2])
{
    const float smooth=4*fx->smooth;
    float diff[2];
    for (int ch=0; ch<2; ++ch) {
        float p=predelay(fx,fx->pre_new,ch,input[ch]);
        if (fx->pre_transition) { float old=predelay(fx,fx->pre_old,ch,input[ch]); p=old+(p-old)*(1-fx->pre_transition*smooth); }
        diff[ch]=diffuse(fx,diffuse(fx,p,ch*2),ch*2+1);
        fx->reverb_buffer[4*MAPA_REVERB_LINE_CAP+2*fx->pre_pos+ch]=input[ch];
    }
    if (++fx->pre_pos==MAPA_REVERB_PRE_CAP) fx->pre_pos=0;
    if (fx->pre_valid<MAPA_REVERB_PRE_CAP) ++fx->pre_valid;
    if (fx->pre_transition) --fx->pre_transition;
    float y[4];
    for (int i=0; i<4; ++i) {
        float v=fx->rev_valid[i]>=fx->rev_length[i] ? fx->reverb_buffer[i*MAPA_REVERB_LINE_CAP+fx->rev_pos[i]] : 0;
        fx->rev_lp[i]+=fx->rev_alpha*(v-fx->rev_lp[i]);
        if (fabsf(fx->rev_lp[i])<1e-20f) fx->rev_lp[i]=0;
        fx->rev_gain[i]+=(fx->rev_goal[i]-fx->rev_gain[i])*smooth;
        y[i]=fx->rev_lp[i]*fx->rev_gain[i];
    }
    float h[4]={y[0]+y[1]+y[2]+y[3],y[0]-y[1]+y[2]-y[3],y[0]+y[1]-y[2]-y[3],y[0]-y[1]-y[2]+y[3]};
    float in[4]={diff[0],diff[1],-diff[0],-diff[1]};
    for (int i=0; i<4; ++i) {
        float stored=.5f*h[i]+.35f*in[i];
        fx->reverb_buffer[i*MAPA_REVERB_LINE_CAP+fx->rev_pos[i]]=stored < -4 ? -4 : stored > 4 ? 4 : stored;
        if (++fx->rev_pos[i]==fx->rev_length[i]) fx->rev_pos[i]=0;
        if (fx->rev_valid[i]<fx->rev_length[i]) ++fx->rev_valid[i];
    }
    output[0]=.5f*(y[0]+y[1]-y[2]-y[3]);output[1]=.5f*(y[0]-y[1]-y[2]+y[3]);
}
static void reverb_process(mapa_audio_fx_t *fx, float *l, float *r)
{
    if(!fx->reverb_buffer) return;
    bool active=fx->current.enabled && fx->current.reverb && (fx->current.modules & MAPA_FX_REVERB);
    float wanted=active ? fx->current.reverb_mix : 0;
    if(wanted==0 && fx->rev_mix<1e-6f) {
        if(fx->rev_mix!=0) {
            fx->pre_valid=0;memset(fx->rev_valid,0,sizeof fx->rev_valid);memset(fx->diff_valid,0,sizeof fx->diff_valid);
            memset(fx->rev_lp,0,sizeof fx->rev_lp);memset(fx->rev_input,0,sizeof fx->rev_input);
            memset(fx->rev_output,0,sizeof fx->rev_output);memset(fx->rev_step,0,sizeof fx->rev_step);
        }
        fx->rev_mix=0;return;
    }
    fx->rev_mix+=(wanted-fx->rev_mix)*fx->smooth;
    /* Wet path only at Fs/4 (11.025/12 kHz): two lowpass poles before decimation,
     * linear reconstruction afterwards. Dry, EQ and echo remain full-rate.
     * A deliberately dark, compact reverb that fits the ESP32 audio deadline. */
    float input[2]={active ? *l : 0,active ? *r : 0};
    for(int ch=0;ch<2;++ch){
        fx->rev_input[ch][0]+=.3f*(input[ch]-fx->rev_input[ch][0]);
        fx->rev_input[ch][1]+=.3f*(fx->rev_input[ch][0]-fx->rev_input[ch][1]);
    }
    if(++fx->rev_phase==4){
        fx->rev_phase=0;float out[2],in[2]={fx->rev_input[0][1],fx->rev_input[1][1]};reverb_tick(fx,in,out);
        for(int ch=0;ch<2;++ch)fx->rev_step[ch]=(out[ch]-fx->rev_output[ch])*.25f;
    }
    for(int ch=0;ch<2;++ch)fx->rev_output[ch]+=fx->rev_step[ch];
    *l+=(fx->rev_output[0]-*l)*fx->rev_mix;*r+=(fx->rev_output[1]-*r)*fx->rev_mix;
}
void mapa_audio_fx_filter(mapa_audio_fx_t *fx, float *left, float *right)
{
    if (!isfinite(*left)) *left=0;
    if (!isfinite(*right)) *right=0;
    float l=sample(&fx->bank[fx->front], *left, 0), r=sample(&fx->bank[fx->front], *right, 1);
    if (fx->transition) {
        float t=(float)(fx->transition_length-fx->transition+1)/(float)fx->transition_length;
        l += (sample(&fx->bank[1-fx->front], *left, 0)-l)*t;
        r += (sample(&fx->bank[1-fx->front], *right, 1)-r)*t;
        if (--fx->transition == 0) fx->front=1-fx->front;
    }
    delay_process(fx, &l, &r);
    reverb_process(fx, &l, &r);
    *left=l; *right=r;
}
void mapa_audio_fx_limit(mapa_audio_fx_t *fx, float *left, float *right)
{
    if (!isfinite(*left) || !isfinite(*right)) { *left=*right=0; return; }
    float peak=fmaxf(fabsf(*left), fabsf(*right));
    bool enabled=fx->current.enabled && fx->current.limiter && (fx->current.modules & MAPA_FX_LIMITER);
    float target=enabled && peak > fx->ceiling ? fx->ceiling/peak : 1;
    /* Instant attack, exponential release, no auto make-up gain. At any sample
     * the stereo peak stays at/below ceiling; this is not a true-peak limiter. */
    if (target < fx->limiter_gain) fx->limiter_gain=target;
    else fx->limiter_gain=target+(fx->limiter_gain-target)*fx->release;
    *left *= fx->limiter_gain; *right *= fx->limiter_gain;
}
