#pragma once
#include "scene-audio.hpp"
#include "scene-pistol-events.hpp"
#include <map>
#include <set>

namespace Scene2012 {
// Offline engine sound table. Resolve only local PCM resources referenced by
// the mounted game. No executable paths or audio data go to the supervisor.
class Sounds {
    Audio mixer;
    const bool deagleEnabled;
    size_t nextEvent=Game2012::client->events.size();
    size_t nextSample=Game2012::ambience.events.size();
    std::map<int,std::string> names;
    std::map<std::string,Bytes> cache;
    size_t size=0;
    unsigned local=0, remote=0, moves=0, reload=0, infected=0, missing=0;
    unsigned deagleLocal=0, deagleRemote=0, deagleReload=0;
    struct Gunfire { unsigned usp=0, deagle=0; };
    std::array<Gunfire,17> gunfire{};
    PistolEvents eventWeapons{Game2012::Precache::active->events};
    bool sample(const std::string &key,float gain,float pan) {
        if (gain<=0.f || key.size()>100 || !Game2012::Precache::ends(key,".wav")) return false;
        auto found=cache.find(key);
        if (found==cache.end()) {
            if (cache.size()>=96 || size>=16u*1024*1024) return false;
            auto &bytes=cache[key];
            if (!Game2012::Precache::active->read("sound/"+key,bytes) || bytes.empty() ||
                bytes.size()>2u*1024*1024) {
                ++missing;
                Bytes{}.swap(bytes);
                return false;
            }
            size+=bytes.size();
            found=cache.find(key);
        }
        if (found->second.empty()) return false;
        const auto before=mixer.played;
        mixer.play(found->second,gain,pan);
        return mixer.played!=before;
    }
public:
    explicit Sounds(bool audible,bool enableDeagle=false) : mixer(audible),deagleEnabled(enableDeagle) {
        for (const auto &[key,id]:Game2012::Precache::active->sounds) names.emplace(id,key);
    }
    void localCue(const std::string &name) {
        const auto key=Game2012::Precache::canonical(name.c_str());
        if (key.rfind("weapons/",0)!=0) return;
        if (!sample(key,.17f,0)) return;
        if (key=="weapons/usp_clipout.wav" || key=="weapons/usp_clipin.wav" ||
            key=="weapons/usp_sliderelease.wav") ++reload;
        if (key=="weapons/de_clipout.wav" || key=="weapons/de_clipin.wav") {
            ++reload;
            ++deagleReload;
        }
    }
    void update(const float *eye,const float *right,int seat=1) {
        const auto &game=*Game2012::client;
        const int last=game.lastSlot();
        if (seat<1 || seat>last) throw "Invalid local listener slot";
        auto present=[&](int slot) {
            return slot>0 && slot<=last && game.slots.at(slot).entity && !game.slots.at(slot).entity->free;
        };
        auto emit=[&](int slot,const std::string &key,const float *at,float gain,float attenuation) {
            float pan=0;
            if (slot!=seat) {
                float dist=0;
                for (int i=0;i<3;++i) {
                    const float v=at[i]-eye[i];
                    pan+=right[i]*v;
                    dist+=v*v;
                }
                dist=std::sqrt(dist);
                gain*=.55f*(std::max)(0.f,1.f-dist*attenuation/1000.f);
                pan/=(std::max)(dist,16.f);
            }
            return sample(key,gain*.18f,pan);
        };
        // Only the USP callback uses b2 as a suppressor bit.
        while (nextEvent<game.events.size()) {
            const auto &e=game.events[nextEvent++];
            const int weapon=eventWeapons.weapon(e.event);
            const bool deagle=weapon==PistolEvents::deagle;
            if (!weapon || (deagle && !deagleEnabled) || !present(e.source)) continue;
            const char *wave=deagle ? "weapons/deagle-1.wav" :
                e.b2 ? "weapons/usp1.wav" : "weapons/usp_unsil-1.wav";
            const float attenuation=deagle ? .6f : e.b2 ? 2.f : .8f;
            const auto where=game.slots.at(e.source).entity->vars.origin;
            if (emit(e.source,wave,where,1.f,attenuation)) {
                auto &slot=gunfire.at(e.source);
                ++(deagle?slot.deagle:slot.usp);
                ++(e.source==seat?local:remote);
                if (deagle) ++(e.source==seat?deagleLocal:deagleRemote);
            }
        }
        const auto &events=Game2012::ambience.events;
        while (nextSample<events.size()) {
            const auto &ev=events[nextSample++];
            if (!present(ev.entity) || (ev.flags&32) || ev.volume<=0) continue;
            const auto it=names.find(ev.sample);
            if (it==names.end()) continue;
            const auto &key=it->second;
            if (emit(ev.entity,key,ev.position.data(),ev.volume,ev.attenuation)) {
                if (key.rfind("zombi/",0)==0) ++infected;
                if (key.rfind("player/pl_",0)==0) ++moves;
            }
        }
        mixer.tick();
    }
    // Run only after both the weapon and sound consumers have advanced.
    void discardPlayed(Game2012::GameClient &session,size_t &weaponCursor) {
        auto &samples=Game2012::ambience.events;
        if (nextEvent!=session.events.size() || weaponCursor!=nextEvent || nextSample!=samples.size())
            throw "Unconsumed local effects";
        samples.clear();
        session.events.clear();
        nextSample=nextEvent=weaponCursor=0;
    }
    unsigned shotSamples(int source,bool deagle) const {
        const auto &slot=gunfire.at(source);
        return deagle?slot.deagle:slot.usp;
    }
    unsigned reloadSamples() const { return reload; }
    void report(bool check,bool nineBots,bool deagle=false) const {
        std::printf("View: audio waveOut=%u local=%u remote=%u reload=%u steps=%u zombie=%u missing=%u rejected=%llu nonzero=%llu submitted=%llu deviceError=%u\n",
            unsigned(mixer.audible()),local,remote,reload,moves,infected,missing,mixer.rejected,mixer.nonzero,
            mixer.submitted,unsigned(mixer.lastError));
        if (deagleLocal || deagleRemote || deagleReload)
            std::printf("View: Deagle audio local=%u remote=%u reload=%u\n",deagleLocal,deagleRemote,deagleReload);
        // Other quotas can leave all opponents outside audible range.
        const bool reloadVerified=deagle ? deagleLocal==1 && reload==2 && deagleReload==2 :
            !deagleLocal && reload==3 && !deagleReload;
        if (check && (local!=1 || !reloadVerified || !mixer.nonzero || (nineBots && (!remote || !infected))))
            throw "Incomplete native sound events";
    }
};
}
