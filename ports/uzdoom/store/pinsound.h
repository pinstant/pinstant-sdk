// SPDX-License-Identifier: GPL-3.0-or-later
#include <pinstant/pin_audio.h>
#include <pinstant/pin.h>
extern "C" void uz_music_volume(float);
class PinSound final: public NullSoundRenderer {
    struct Sample {pin_sound_t id; unsigned length,rate;};
    struct Voice {
        FISoundChannel *chan;
        pin_voice_t id;
        Sample *sample;
        float gain,attenuation,pitch;
        bool paused;
    } voices[28]{};
    float master=1;
    unsigned count=0;
    int fixed(float x){return (int)(65536.f*clamp<float>(x,0,1));}
    void volume(Voice &v){pin_voice_volume(v.id,fixed(master*v.gain*v.attenuation),0);}
    void spatial(Voice &v,SoundListener *l,const FVector3 &p, FRolloffInfo *r,float scale){
        if(!l||!l->valid||!r)return;
        auto d=p-l->position;
        float dist=d.Length();
        v.attenuation=soundEngine->GetRolloff(r,dist*scale);
        float pan=dist>1.f?(d.X*sinf(l->angle)-d.Z*cosf(l->angle))/dist:0;
        pin_voice_pan(v.id,(int)(clamp<float>(pan,-1,1)*27000));
        volume(v);
    }
    Voice *voice(FISoundChannel *ch){return ch?(Voice*)ch->SysChannel:nullptr;}
public:
    bool IsNull() override{return false;}
    bool IsValid() override{return true;}
    void SetMusicVolume(float v) override{uz_music_volume(v);}
    void SetSfxVolume(float v) override{master=v;for(auto &a:voices)if(a.chan)volume(a);}
    float GetOutputRate() override{return 48000;}
    SoundHandle LoadSoundRaw(uint8_t *pcm,int bytes,int rate,int channels,int bits,int,int) override{
        if(!pcm||bytes<1||rate<4000||rate>96000||(channels!=1&&channels!=2)||(bits!=8&&bits!=16))return {nullptr};
        pin_audio_fmt f{}; f.rate=rate; f.channels=channels; f.format=bits==8?PIN_AUDIO_U8:PIN_AUDIO_S16;
        auto h=pin_sound_load(pcm,bytes,&f);
        if(h<0)return {nullptr};
        return {new Sample{h,unsigned(bytes/(channels*(bits/8))),unsigned(rate)}};
    }
    void UnloadSound(SoundHandle s) override {
        auto a=(Sample*)s.data;if(!a)return;
        for(auto &v:voices)if(v.chan && v.sample==a)StopChannel(v.chan);
        pin_sound_free(a->id);delete a;
    }
    unsigned GetMSLength(SoundHandle s) override{auto a=(Sample*)s.data;return a?uint64_t(a->length)*1000/a->rate:0;}
    unsigned GetSampleLength(SoundHandle s) override{return s.data?((Sample*)s.data)->length:0;}
    FISoundChannel *StartSound(SoundHandle s,float vol,float pitch,int flags,FISoundChannel *reuse,float) override{
        if(!s.data)return nullptr;
        for(auto &a:voices)if(!a.chan){
            pin_voice_cfg c{}; c.size=sizeof c;c.flags=PIN_VOICE_HQ|PIN_VOICE_GROUP_SFX;
            if(flags & CHANF_LOOP)c.flags|=PIN_VOICE_LOOP;
            c.volume=fixed(master*vol);if(c.volume==0)c.volume=1;
            c.pitch=65536*clamp<float>(pitch,0.25f,4.f);
            auto sample=(Sample*)s.data;
            auto id=pin_play(sample->id,&c);
            if(id<0)return nullptr;
            FISoundChannel *ch=reuse?reuse:soundEngine->GetChannel(&a);
            if(!ch){pin_voice_stop(id);return nullptr;}
            ch->SysChannel=&a; ch->Rolloff={};ch->ManualRolloff=false;
            a={ch,id,sample,vol,1.f,pitch,false};
            if(++count==1||count==10) pin_log("UZ mixer effect %u at %u Hz",count,sample->rate);
            return ch;
        }
        return nullptr;
    }
    FISoundChannel *StartSound3D(SoundHandle s,SoundListener *l,float v,FRolloffInfo *r,float scale,float pitch,int,const FVector3 &p,const FVector3 &,int,int flags,FISoundChannel *reuse,float time) override{
        auto ch=StartSound(s,v,pitch,flags,reuse,time);
        if(ch&&r){ch->Rolloff=*r;ch->DistanceScale=scale;ch->ManualRolloff=true;spatial(*voice(ch),l,p,r,scale);}
        return ch;
    }
    void StopChannel(FISoundChannel *ch) override{
        auto a=voice(ch);if(!a||a->chan!=ch)return;
        soundEngine->ChannelEnded(ch);
        pin_voice_stop(a->id);a->chan=nullptr;ch->SysChannel=nullptr;
        if(!(ch->ChanFlags & CHANF_EVICTED))soundEngine->SoundDone(ch);
    }
    unsigned GetPosition(FISoundChannel *ch) override{
        auto a=voice(ch);if(!a)return 0;
        struct pin_voice_state st{};
        if(pin_voice_state(a->id,&st)<0 || st.state==PIN_VSTATE_DRAINED)return a->sample->length;
        return st.frames_played*a->sample->rate*a->pitch/48000;
    }
    float GetAudibility(FISoundChannel *ch) override{
        auto a=voice(ch);return a?master*a->gain*a->attenuation:0;
    }
    void ChannelVolume(FISoundChannel *ch,float v) override{if(auto a=voice(ch)){a->gain=v;volume(*a);}}
    void ChannelPitch(FISoundChannel *ch,float v) override{if(auto a=voice(ch)){a->pitch=v;pin_voice_pitch(a->id,65536*clamp<float>(v,0.25f,4.f));}}
    void SetSfxPaused(bool pause,int) override{
        for(auto &a:voices)if(a.chan && !(a.chan->ChanFlags & CHANF_NOPAUSE) && a.paused!=pause){
            if(pause)pin_voice_pause(a.id);else pin_voice_resume(a.id);
            a.paused=pause;
        }
    }
    void UpdateSounds() override{
        for(auto &a:voices)if(a.chan){
            struct pin_voice_state st{};
            if(pin_voice_state(a.id,&st)<0||st.state==PIN_VSTATE_DRAINED||!st.state)StopChannel(a.chan);
        }
    }
    void UpdateSoundParams3D(SoundListener *l,FISoundChannel *ch,bool,const FVector3 &p,const FVector3 &) override{
        if(auto a=voice(ch))spatial(*a,l,p,&ch->Rolloff,ch->DistanceScale);
    }
    void PrintStatus() override{Printf("Pinstant mixer, 28 available sound voices.\n");}
};
