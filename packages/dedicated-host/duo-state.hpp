#pragma once
// Included inside Game2012 after GameClient. The two renderers already
// own their map, resource tables and entities. No engine objects cross the pipe.
struct DuoState {
    static constexpr unsigned magic=0x32564c44u, maxSize=49152;
private:
    using Bytes=std::vector<BYTE>;
    using Message=GameClient::Message;
    static_assert(sizeof(unsigned)==4 && sizeof(int)==4 && sizeof(float)==4);
    struct Wire {
        Bytes out;
        const Bytes *in=nullptr;
        size_t at=0;
        bool apply=false;
        Wire() { out.reserve(1024); }
        explicit Wire(const Bytes &data) : in(&data) {
            if (data.size()>maxSize) throw "Oversized duo state";
        }
        BYTE byte(unsigned value=0) {
            if (in) {
                if (at>=in->size()) throw "Short duo state";
                return (*in)[at++];
            }
            if (value>255 || out.size()>=maxSize) throw "Invalid duo byte";
            out.push_back(static_cast<BYTE>(value));
            return out.back();
        }
        unsigned word(unsigned value=0) {
            if (in) {
                if (in->size()-at<4) throw "Short duo word";
                std::memcpy(&value,in->data()+at,4);
                at+=4;
            } else {
                if (out.size()>maxSize-4) throw "Oversized duo state";
                const auto start=out.size();
                out.resize(start+4);
                std::memcpy(out.data()+start,&value,4); // x86 little endian
            }
            return value;
        }
        unsigned count(unsigned maximum) {
            const auto n=word();
            if (n>maximum) throw "Invalid duo record count";
            return n;
        }
        void finishCount(size_t start,unsigned n,unsigned maximum) {
            if (n>maximum) throw "Excess duo records";
            std::memcpy(out.data()+start,&n,4);
        }
        int integer(int &field,int lo,int hi) {
            int value=static_cast<int>(word(in?0u:static_cast<unsigned>(field)));
            if (value<lo || value>hi) throw "Invalid duo integer";
            if (apply) field=value;
            return value;
        }
        float real(float &field,float lo,float hi) {
            unsigned bits=0;
            if (!in) std::memcpy(&bits,&field,4);
            bits=word(bits);
            float value;
            std::memcpy(&value,&bits,4);
            if (!std::isfinite(value) || value<lo || value>hi) throw "Invalid duo scalar";
            if (apply) field=value;
            return value;
        }
        void vector(float *v,float bound) {
            for (int i=0;i<3;++i) real(v[i],-bound,bound);
        }
        void block(BYTE *v,unsigned n) {
            for (unsigned i=0;i<n;++i) {
                const BYTE b=byte(in?0:v[i]);
                if (apply) v[i]=b;
            }
        }
    };
    static void context(GameClient &s,unsigned seat,unsigned serial) {
        if (seat<1 || seat>2 || !serial || serial>100000 || !world || !scene || !Precache::active)
            throw "Missing duo context";
        for (int i=1;i<=3;++i)
            if (!s.slots[i].entity || s.slots[i].entity!=entityAt(i) || s.slots[i].bot!=(i==3))
                throw "Missing duo entity";
    }
    static bool present(unsigned mask,int slot) {
        return slot>=1 && slot<=3 && (mask & (1u<<(slot-1)))!=0;
    }
    static bool deagleSeat(int slot) {
        return slot>=1 && slot<=2 && (scene->duo.kitMask & (1u<<(slot-1)))!=0;
    }
    static void check(unsigned seat,unsigned tick,unsigned round,unsigned flags,unsigned mask) {
        if (!tick || tick>183000 || !round || round>13 || flags>15 || mask>7 ||
            !present(mask,static_cast<int>(seat)) || !present(mask,3)) throw "Invalid duo header";
    }
    // Position and pose for every visible actor, camera and HUD data only
    // for the local human. Ground is a boolean, never an entity address.
    static void actors(Wire &w,GameClient &s,unsigned mask,unsigned seat) {
        w.real(world->globals.time,0,4096);
        w.real(world->globals.delta,0,1);
        for (int i=1;i<=3;++i) {
            auto &p=s.slots[i];
            auto &e=*p.entity;
            if (w.apply) e.free=present(mask,i)?0:1;
            if (!present(mask,i)) continue;
            auto &v=e.vars;
            const auto index=w.word(w.in?0u:static_cast<unsigned>(v.modelIndex));
            if (index) {
                if (index>32767) throw "Invalid duo model index";
                // studioModel checks the index against this map's actual registry.
                const auto &name=world->studioModel(static_cast<int>(index)).name;
                if (name!="models/player/urban/urban.mdl" && name!="models/player.mdl" &&
                    name!="models/player/zombi_origin/zombi_origin.mdl" &&
                    name!="models/player/zombi_host/zombi_host.mdl") throw "Unexpected duo player model";
            }
            if (w.apply) v.modelIndex=static_cast<short>(index);
            w.vector(v.origin,65536);
            w.vector(v.angles,65536);
            w.vector(v.viewAngles,65536);
            w.real(v.frame,0,256);
            w.real(p.gaitStart,0,4096);
            w.integer(v.sequence,0,4095);
            const int gait=w.integer(v.gait,0,4095);
            if (w.apply) p.gait=gait;
            w.integer(v.body,0,65535);
            w.integer(v.skin,0,65535);
            w.integer(v.effects,0,0x7fffffff);
            w.block(v.controller,4);
            w.block(v.blending,2);
            if (static_cast<unsigned>(i)!=seat) continue;
            w.vector(v.velocity,65536);
            w.vector(v.viewOffset,1024);
            w.vector(v.punch,4096);
            w.real(v.health,-1000000,1000000);
            w.real(v.maxspeed,0,65536);
            w.integer(v.fixAngle,0,2);
            w.integer(v.animation,-1,4095);
            w.integer(v.waterLevel,0,3);
            w.integer(v.dead,0,4);
            w.block(v.weapons,8);
            const auto ground=w.byte(!w.in && v.ground ? 1 : 0);
            if (ground>1) throw "Invalid duo ground";
            if (w.apply) v.ground=ground?entityAt(0):nullptr;
        }
    }
    static constexpr const char *names[]={
        "ResetHUD","Health","Battery","RoundTime","TeamInfo","ScoreAttrib","TeamScore","CurWeapon","AmmoX"
    };
    static bool validHud(unsigned code,const Bytes &body) {
        const auto n=body.size();
        switch (code) {
        case 0: return n<=2; // use the registered ResetHUD width below
        case 1: case 2: case 3: return n==2;
        case 4: case 6: {
            const bool team=code==4;
            if (n<(team?2u:4u) || n>16 || (team && (!body[0] || body[0]>3))) return false;
            const size_t begin=team?1:0, end=n-(team?1:3);
            if (body[end]) return false;
            for (size_t i=begin;i<end;++i)
                if (body[i]<'A' || body[i]>'Z') return false;
            return true;
        }
        case 5: return n==2 && body[0]>=1 && body[0]<=3;
        case 7: {
            if (n!=5) return false;
            const int weapon=body[1]|(body[2]<<8);
            return (!body[0] && (weapon==0 || weapon==65535)) || scene->messages.weapons.count(weapon)!=0;
        }
        case 8: return n==3 && body[0]<44;
        default: return false;
        }
    }
    // The world releases the entity before the next snapshot. Preserve only
    // the native dead/unassigned notices for the just-vacated human slot.
    static bool departure(unsigned code,const Bytes &body,int seat) {
        return !body.empty() && body[0]==3-seat &&
            ((code==5 && body.size()==2 && body[1]==1) ||
             (code==4 && body.size()==3 && body[1]=='U' && !body[2]));
    }
    static const MessageRegistry::Message &validate(unsigned code,int dest,int target,
                                                      const Bytes &body,unsigned mask,int seat) {
        if (code>=std::size(names)) throw "Invalid duo HUD tag";
        const auto it=scene->messages.definitions.find(names[code]);
        if (it==scene->messages.definitions.end()) throw "Missing duo HUD registration";
        const auto &entry=it->second;
        if ((entry.size!=-1 && entry.size!=static_cast<int>(body.size())) || !validHud(code,body)) {
            std::printf("View: invalid duo HUD %s size=%zu registered=%d\n",names[code],body.size(),entry.size);
            throw "Invalid duo HUD body";
        }
        if ((code==4 || code==5) && !present(mask,body[0]) && !departure(code,body,seat))
            throw "Invalid duo HUD player";
        if ((code==7 || code==8) && !target) throw "Unaddressed duo weapon HUD";
        if (code==7 && body[0]==1 && (body[1]|(body[2]<<8))==DeagleKit::battle && !deagleSeat(target))
            throw "Unexpected duo Deagle weapon";
        if (dest!=2 || target) {
            if ((dest!=1 && dest!=8) || !present(mask,target)) throw "Invalid duo HUD recipient";
            if (target!=seat && (code!=7 || body[0]!=1 || body[3] || body[4]))
                throw "Unexpected remote HUD data";
        }
        return entry;
    }
    static void messages(Wire &w,GameClient &s,unsigned mask,int seat) {
        const auto start=w.out.size();
        w.word();
        unsigned count=0;
        for (const auto &m:s.updates) {
            if (!(m.dest==2 && !m.target) && !((m.dest==1 || m.dest==8) && present(mask,m.target))) continue;
            const bool remote=m.target && m.target!=seat;
            if (remote && (m.name!="CurWeapon" || m.bytes.size()!=5 || !m.bytes[0])) continue;
            unsigned code=0;
            while (code<std::size(names) && m.name!=names[code]) ++code;
            if (code==std::size(names)) continue;
            // No HUD rows for unused seats during initial scoreboard setup.
            if ((code==4 || code==5) && !m.bytes.empty() && !present(mask,m.bytes[0]) &&
                !departure(code,m.bytes,seat)) continue;
            const Bytes visual=remote?Bytes{1,m.bytes[1],m.bytes[2],0,0}:Bytes{};
            const auto &body=remote?visual:m.bytes;
            validate(code,m.dest,m.target,body,mask,seat);
            w.byte(code); w.byte(m.dest); w.byte(m.target); w.byte(static_cast<unsigned>(body.size()));
            for (auto b:body) w.byte(b);
            ++count;
        }
        w.finishCount(start,count,4096);
    }
    static void readMessages(Wire &w,std::vector<Message> &out,unsigned mask,int seat) {
        const auto n=w.count(4096);
        for (unsigned i=0;i<n;++i) {
            const auto code=w.byte(), dest=w.byte(), target=w.byte(), size=w.byte();
            if (size>16) throw "Oversized duo HUD body";
            Bytes body(size);
            for (auto &b:body) b=w.byte();
            const auto &entry=validate(code,dest,target,body,mask,seat);
            out.push_back({dest,entry.id,target,entry.size,names[code],std::move(body)});
        }
    }
    // Both sides resolve the original pistol IDs locally. Only the source
    // and the animation flags leave the world.
    static void shots(Wire &w,std::vector<GameClient::Event> &events,unsigned mask) {
        constexpr unsigned deagleBit=4;
        const auto &scripts=Precache::active->events;
        const int usp=scripts.at("events/usp.sc");
        int deagle=0;
        if (scene->duo.kitMask) {
            deagle=scripts.at("events/deagle.sc");
            if (deagle<=0 || deagle==usp) throw "Invalid duo pistol events";
        }
        if (!w.in) {
            const auto start=w.out.size();
            w.word();
            unsigned count=0;
            for (const auto &e:events) {
                if (!present(mask,e.source)) continue;
                const bool isDeagle=deagle && e.event==deagle;
                if (!isDeagle && e.event!=usp) continue;
                if (isDeagle && !deagleSeat(e.source)) throw "Unexpected duo Deagle event";
                w.byte(e.source);
                w.byte((e.b1?1:0)|(e.b2?2:0)|(isDeagle?deagleBit:0));
                ++count;
            }
            w.finishCount(start,count,4096);
        } else {
            const auto n=w.count(4096);
            for (unsigned i=0;i<n;++i) {
                const auto source=w.byte(), bits=w.byte();
                const bool isDeagle=(bits&deagleBit)!=0;
                if (!present(mask,source) || bits>7 || (isDeagle && !deagleSeat(source)))
                    throw "Invalid duo shot";
                auto &e=events.emplace_back();
                e.source=source; e.event=isDeagle?deagle:usp; e.b1=bits&1; e.b2=(bits>>1)&1;
            }
        }
    }
    static void sample(Wire &w,AmbientEvent &e,unsigned mask) {
        if (!present(mask,w.integer(e.entity,1,3))) throw "Invalid duo sound source";
        // Game2012::Precache assigns consecutive one-based sample indices.
        w.integer(e.sample,1,static_cast<int>(Precache::active->sounds.size()));
        w.integer(e.flags,0,65535);
        w.integer(e.pitch,0,255);
        w.real(e.volume,0,4); w.real(e.attenuation,0,16);
        w.vector(e.position.data(),65536);
    }
public:
    static Bytes pack(GameClient &s,unsigned seat,unsigned serial,unsigned tick,unsigned round,unsigned flags) {
        context(s,seat,serial);
        unsigned mask=0;
        for (int i=1;i<=3;++i) if (!s.slots[i].entity->free) mask|=1u<<(i-1);
        check(seat,tick,round,flags,mask);
        Wire w;
        for (unsigned value:{magic,seat,serial,tick,round,flags,mask}) w.word(value);
        actors(w,s,mask,seat);
        messages(w,s,mask,static_cast<int>(seat));
        shots(w,s.events,mask);
        const auto start=w.out.size();
        w.word();
        unsigned count=0;
        for (auto &e:ambience.events) {
            if (!present(mask,e.entity) || (e.flags&32) || e.volume<=0) continue;
            sample(w,e,mask);
            ++count;
        }
        w.finishCount(start,count,maxSize/36);
        return std::move(w.out);
    }
    static void unpack(GameClient &s,const Bytes &bytes,unsigned seat,unsigned serial,
                       unsigned &tick,unsigned &round,unsigned &flags) {
        context(s,seat,serial);
        Wire w(bytes);
        if (w.word()!=magic || w.word()!=seat || w.word()!=serial) throw "Mismatched duo state";
        const auto nextTick=w.word(), nextRound=w.word(), nextFlags=w.word(), mask=w.word();
        check(seat,nextTick,nextRound,nextFlags,mask);
        const auto begin=w.at;
        actors(w,s,mask,seat); // dry run, no changes to local entities
        std::vector<Message> updates;
        std::vector<GameClient::Event> events;
        std::vector<AmbientEvent> samples;
        readMessages(w,updates,mask,static_cast<int>(seat));
        shots(w,events,mask);
        const auto count=w.count(maxSize/36);
        if (bytes.size()-w.at!=count*36) throw "Invalid duo sound payload";
        w.apply=true;
        for (unsigned i=0;i<count;++i) sample(w,samples.emplace_back(),mask);
        // The entire immutable packet passed validation. Replay only the
        // fixed-width fields so entity, user and model ownership stays local.
        w.at=begin;
        actors(w,s,mask,seat);
        s.updates.swap(updates);
        s.events.swap(events);
        ambience.events.swap(samples);
        tick=nextTick;
        round=nextRound;
        flags=nextFlags;
    }
};
