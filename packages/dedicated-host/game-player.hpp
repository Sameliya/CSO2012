#pragma once
#include "game-buy.hpp"
// Inside Game2012. This test actor belongs to the isolated map and has
// no credentials, network session, or access to external player data.
struct PlayerSlot {
    Entity *entity = nullptr, *view = nullptr;
    char name[32]{};
    char info[512]{};
    std::string model;
    std::map<std::string,std::string> physicsInfo;
    bool bot = false;
    unsigned commands=0,directed=0,steps=0,spawns=0;
    float distance=0;
    int gait=0;
    float gaitStart=0;
    Scene2012::Pose pose(const Scene2012::HitBoxes &rig) const {
        const auto &v=entity->vars;
        Scene2012::Pose p;
        p.frame=v.frame;
        p.sequence=v.sequence;
        p.body=v.body;
        p.skin=v.skin;
        p.angles[1]=v.angles[1];
        std::copy_n(v.origin,3,p.origin);
        std::copy_n(v.controller,4,p.controllers);
        p.blending[0]=127;
        p.blending[1]=static_cast<unsigned char>(std::clamp((90.f+v.viewAngles[0])*255.f/180.f,0.f,255.f));
        p.gait=v.gait;
        p.gaitFrame=rig.phase(v.gait,(std::max)(0.f,world->globals.time-gaitStart));
        return p;
    }
    void init(Entity &e, const char *label, bool ai) {
        if (!label || !*label || strnlen_s(label,64)>=64 || std::strchr(label,'\\') ||
            !e.free || e.data || e.vars.owner!=&e || entity) throw "Invalid player slot";
        bot = ai;
        entity = &e;
        view = &e;
        strncpy_s(name,label,_TRUNCATE);
        model = ai ? "gordon" : "";
        sprintf_s(info,"\\name\\%s\\model\\%s",name,model.c_str());
        e.free = 0;
        e.serial = 1;
        e.vars.className = world->add("player");
        e.vars.netname = world->add(name);
        e.vars.entityNumber = indexOf(entity);
        if (ai) e.vars.flags = 0x2008;
    }
};
struct GameClient {
    std::array<PlayerSlot,17> slots{};
    struct Event {
        int flags, source, event;
        float time, delay, position[3], angles[3], f1, f2;
        int i1,i2,b1,b2;
    };
    std::vector<Event> events;
    bool disconnecting = false;
    unsigned botRequests = 0;
    unsigned localResults=0, botResults=0, teamResults=0, summaries=0;
    std::array<unsigned,2> deaglePickups{};
    int botCount = 0;
    PlayerSlot &slot(int index) {
        if (index <= 0 || index > world->globals.maxClients || !slots.at(index).entity ||
           slots[index].entity->free) throw "No matching player slot";
        return slots[index];
    }
    PlayerSlot &actor(const Entity *e) {
        auto &p = slot(indexOf(e));
        if (p.entity!=e || p.bot!=(e->vars.userId==0)) throw "Unknown player entity";
        return p;
    }
    MapHulls hulls{*assets->find("maps/bzm_bigtree.bsp")};
    unsigned traces = 0;
    bool liveBodies=false;
    unsigned bodyTraces=0, bodyHits=0, moveContacts=0;
    int winningSide=0, ctPoints=0, zombiePoints=0;
    unsigned pointNotices=0, encounters=0;
    std::map<int,Scene2012::HitBoxes> bodies;
    const Scene2012::HitBoxes &rig(int index) {
        auto it=bodies.find(index);
        if (it!=bodies.end()) return it->second;
        const auto &path=world->studioModel(index).name;
        if (path!="models/player/urban/urban.mdl" && path!="models/player/zombi_origin/zombi_origin.mdl" &&
            path!="models/player/zombi_host/zombi_host.mdl" && path!="models/player.mdl")
            throw "Unsupported local player skeleton";
        Scene2012::Bytes bytes;
        if (!Precache::active->read(path,bytes) || bytes.size()<244) throw "Missing player skeleton";
        std::printf("View: player body=%s version=%u\n",path.c_str(),static_cast<unsigned>(bytes[4]));
        return bodies.try_emplace(index,bytes).first->second;
    }
    std::map<int,std::vector<unsigned char>> modelData;
    std::vector<std::array<float,3>> spawnReports;
    BuyMenu buy;
    int id = 3101, column = 1, assignedTeam = 0;
    int secondTeam=0;
    int lastSlot() const { return (scene->pair ? 2 : 1)+botCount; }
    bool known(int character) const { return services->data.player(character)!=nullptr; }
    void verifyPair(const Game &game);
    void runDuo(const Game &game);
    void presentDuo();
    std::set<int> pending;
    int groups[2][3]{};
    bool routes[17][17]{};
    std::string args;
    struct Message {
        int dest, id, target, size;
        std::string name;
        std::vector<unsigned char> bytes;
    };
    Message building{};
    std::vector<Message> updates;
    std::vector<std::string> command;
    void begin(int dest, int type, Entity *target) {
        if (building.id || type < 1 || type > 255 || dest < 0 || dest > 10 || updates.size() >= 16384)
            throw "Unexpected in-game message";
        std::string label;
        int size = -1;
        if (type >= 64) {
            for (const auto &[key, entry] : scene->messages.definitions) {
                if (entry.id != type) continue;
                label = key;
                size = entry.size;
                break;
            }
            if (label.empty()) throw "Unknown registered game message";
        } else label = "svc_" + std::to_string(type);
        if ((dest == 1 || dest == 8) && (!target || !actor(target).entity))
            throw "Unexpected unicast target";
        building = {dest, type, target ? indexOf(target) : 0, size, label, {}};
    }
    void append(int value) {
        if (!building.id || building.bytes.size() >= 192) throw "Invalid game message body";
        building.bytes.push_back(static_cast<unsigned char>(value));
    }
    void finish() {
        if (!building.id || (building.size != -1 && static_cast<int>(building.bytes.size()) != building.size)) {
            std::printf("Player: bad length %s expected=%d actual=%zu\n",
                        building.name.c_str(),building.size,building.bytes.size());
            throw "Mismatched game message size";
        }
        if (building.name=="WeapPickup" && building.bytes.size()==1 && building.bytes[0]==DeagleKit::battle) {
            const auto seat=building.target;
            if (!scene->kit || !scene->kit->authorized(seat) || scene->kit->buyer!=seat ||
                (building.dest!=1 && building.dest!=8))
                throw "Unexpected Deagle pickup recipient";
            ++deaglePickups.at(seat-1);
        }
        if (scene->duo.world && building.name=="CurWeapon" && building.bytes.size()==5 &&
            (building.bytes[1]|(building.bytes[2]<<8))==DeagleKit::battle &&
            (!scene->kit || !scene->kit->authorized(building.target)))
            throw "Unauthorized native Deagle selection";
        updates.push_back(std::move(building));
        building = {};
    }
    void check(const Entity *e) const {
        if (!e || e != slots[1].entity || e->free || e->vars.userId != id || indexOf(e) != 1)
            throw "Unknown local player";
    }
    void validateSpawn(int index) {
        const auto &who = slot(index);
        auto &e = *who.entity;
        const auto &v = e.vars;
        if (!e.data || who.bot != (index > (scene->pair ? 2 : 1)) || &actor(&e) != &who || v.owner != &e ||
            world->storage.at(index).size()*sizeof(unsigned) != (who.bot ? 0x3a60u : 0x176cu) ||
            privateField<Variables *>(e,4) != &v || v.health != 1000 || v.armor != 100 ||
            v.dead || v.takeDamage != 2 || v.moveType != 3 || v.solid != 3 ||
            (v.flags & 0x04002008) != (who.bot ? 0x2008u : 8u) || privateField<int>(e,0x260) != 0)
            throw "Invalid initial player state";
        const auto team=privateField<int>(e,0xfc);
        const auto zombie=privateField<unsigned char>(e,0xfa8);
        unsigned knives=0, pistols=0;
        for (const auto &[weapon,type] : world->pickupNames) {
            if (privateField<void *>(*weapon,0x11c)!=e.data) continue;
            if (type=="weapon_knife") ++knives;
            if (type=="weapon_usp") ++pistols;
        }
        auto received = [&](const char *name, const std::vector<unsigned char> &body) {
            return std::any_of(updates.begin(),updates.end(),[&](const Message &m) {
                return (m.dest==1 || m.dest==8) && m.target==index && m.name==name && m.bytes==body;
            });
        };
        if ((team!=1 && team!=2) || (!who.bot && team!=(index==1 ? assignedTeam : secondTeam)) || zombie!=(team==1) ||
            knives!=1 || pistols!=(team==2 ? 1u : 0u) || !received("Health",{0xe8,3}) ||
            !received("WeapPickup",{29}) || received("WeapPickup",{16})!=(team==2) ||
            received("AmmoPickup",{12,24})!=(team==2) || building.id)
            throw "Spawn loadout and player messages differ";
        std::printf("Spawn: slot=%d bot=%d team=%d zombie=%u knife=%u usp=%u hp=%.0f armor=%.0f\n",
                    index,int(who.bot),team,static_cast<unsigned>(zombie),knives,pistols,v.health,v.armor);
    }
    void verify(const Game &game);
};
inline GameClient *client = nullptr;
inline void __cdecl writeByte(int value);
inline void __cdecl writeShort(int value);
inline void __cdecl writeLong(int value) {
    writeShort(value);
    writeShort(static_cast<unsigned>(value) >> 16);
}
inline void __cdecl writeString(const char *text) {
    if (!text) throw "Missing game message text";
    do { writeByte(*text); } while (*text++);
}
inline void __cdecl writeCoord(float value) {
    if (!std::isfinite(value) || std::abs(value) > 4096) throw "Invalid world coordinate";
    writeShort(static_cast<int>(value*8));
}
inline void __cdecl writeEntity(int value) {
    if (!entityAt(value)) throw "Message entity outside world";
    writeShort(value);
}
struct GameTrace {
    int allSolid, startSolid, open, water;
    float fraction, end[3], distance, normal[3];
    Entity *hit;
    int group;
};
static_assert(sizeof(GameTrace)==56 && offsetof(GameTrace,hit)==48);
#include "game-contact.hpp"
inline void __cdecl traceHull(const float *start, const float *end, int flags, int hull, Entity *ignore, GameTrace *out) {
    // Engine hull order is point, standing, large, crouched. PM uses
    // standing, crouched, point, large. The map sets the maximum trace distance.
    static constexpr int indices[]{2,0,3,1};
    if (!out || hull < 0 || hull > 3 || (ignore && indexOf(ignore) >= world->extent))
        throw "Invalid player collision query";
    const auto result = client->hulls.trace(start,end,indices[hull]);
    ++client->traces;
    *out = {};
    out->allSolid = result.allSolid;
    out->startSolid = result.startSolid;
    out->open = !result.allSolid;
    out->fraction = result.fraction;
    out->distance = result.distance;
    out->hit = result.entity >= 0 ? entityAt(result.entity) : nullptr;
    std::copy_n(result.end,3,out->end);
    std::copy_n(result.normal,3,out->normal);
    if (client->liveBodies && !(flags&1) && !out->startSolid && out->fraction>0)
        traceBodies(start,end,indices[hull],ignore,*out);
    auto *globals = reinterpret_cast<unsigned char *>(&world->globals);
    auto write = [globals](size_t offset, const auto &value) { std::memcpy(globals+offset,&value,sizeof(value)); };
    write(0x4c, float(out->allSolid)); write(0x50, float(out->startSolid));
    write(0x54, out->fraction); write(0x58, out->end);
    write(0x64, out->normal); write(0x70, out->distance);
    write(0x74, out->hit); write(0x78, float(out->open));
    write(0x7c, float(out->water)); write(0x80, out->group);
}
inline void __cdecl traceLine(const float *start,const float *end,int flags,Entity *ignore,GameTrace *out) {
    traceHull(start,end,flags,0,ignore,out);
}
inline int __cdecl pointContents(const float *p) { return client->hulls.contents(p); }
inline void __cdecl vectorAngles(const float *v,float *out) {
    if (!v || !out) throw "Missing view vector";
    const double x=v[0], y=v[1], z=v[2];
    const auto degrees = [](double angle) -> float {
        if (!std::isfinite(angle)) throw "Invalid camera orientation";
        const float d = static_cast<float>(angle*57.29577951308232);
        return d < 0 ? d+360 : d;
    };
    const double h = std::hypot(x,y);
    out[0] = h ? degrees(std::atan2(z,h)) : (z>0?90.f:270.f);
    out[1] = h ? degrees(std::atan2(y,x)) : 0.f;
    out[2] = 0;
}
inline void *__cdecl modelData(Entity *e) {
    if (!e || !e->vars.modelIndex) return nullptr;
    const int index = e->vars.modelIndex;
    const auto &model = world->studioModel(index);
    auto &data = client->modelData[index];
    if (data.empty()) {
        auto path = Precache::serverModel(model.name);
        if (!Precache::active->geometry.count(path)) path = model.name;
        if (!Precache::active->read(path,data) || data.size()<244 ||
            std::memcmp(data.data(),"IDST",4)) throw "Missing player model data";
    }
    return data.data();
}
inline void __cdecl spawnReport(int id,float x,float y,float z) {
    const auto seat=services->data.playerSeat(id);
    if (!seat || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
        throw "Unexpected player position";
    ++client->slot(seat).spawns;
    client->spawnReports.push_back({x,y,z});
    std::printf("Player: game position %.2f %.2f %.2f\n",x,y,z);
}
inline void __cdecl setInfo(int index,char *buffer,const char *key,const char *value) {
    auto &p=client->slot(index);
    if (buffer!=p.info || !key || !value || std::strlen(value)>63 || std::strchr(value,'\\'))
        throw "Invalid player setting";
    if (!std::strcmp(key,"model")) p.model=value;
    else if (!(p.bot && !std::strcmp(key,"*bot") && !std::strcmp(value,"1")))
        throw "Unreviewed user info key";
    sprintf_s(p.info,"\\name\\%s\\model\\%s%s",p.name,p.model.c_str(),p.bot ? "\\*bot\\1" : "");
}
inline int __cdecl gameUserId(Entity *e) {
    if (!e || e->free || !indexOf(e) || indexOf(e)>world->globals.maxClients) return -1;
    client->actor(e);
    return indexOf(e);
}
inline void __cdecl setPlayerSpeed(Entity *e,float value) {
    client->actor(e);
    if (!std::isfinite(value)) throw "Bad player speed";
    e->vars.maxspeed = value;
}
inline void __cdecl setView(Entity *e,Entity *view) {
    if (!view || view->free || indexOf(view) >= world->extent) throw "Bad view entity";
    client->actor(e).view = view;
}
inline char *__cdecl infoBuffer(Entity *e) { return client->actor(e).info; }
inline const char *__cdecl infoValue(const char *info, const char *key) {
    if (info && key) for (auto &p: client->slots) if (p.entity && info==p.info) {
        if (!std::strcmp(key,"model")) return p.model.c_str();
        if (!std::strcmp(key,"name")) return p.name;
        if (!std::strcmp(key,"*bot") && p.bot) return "1";
        return "";
    }
    throw "Bad player info request";
}
inline void __cdecl physicsInfo(Entity *e,const char *key,const char *value) {
    if (!key || !value || std::strlen(key)>63 || std::strlen(value)>63) throw "Bad physics key";
    client->actor(e).physicsInfo[key] = value;
}
inline Entity *__cdecl createBotSlot(const char *name) {
    if (!client || scene->stage!=6) throw "Unexpected bot request";
    ++client->botRequests;
    if (client->botCount>=scene->botLimit) return nullptr;
    const int index = client->lastSlot()+1;
    if (index>world->globals.maxClients) return nullptr;
    auto &slot = client->slots.at(index);
    slot.init(*entityAt(index),name,true);
    ++client->botCount;
    return slot.entity;
}
inline void __cdecl freeSlotData(Entity *e) {
    auto &slot = client->actor(e);
    if (e->data) {
        auto &block=world->storage.at(indexOf(e));
        const bool restore = slot.bot && block.size()*4 == 0x3a60;
        scene->extra.release(e);
        e->data = nullptr;
        block.clear();
        if (restore) {
            world->constructing = e;
            world->expected = 0x176c;
        }
        return;
    }
    if (!slot.bot || (world->constructing && !world->constructing->data))
        throw "Unexpected private data reset";
    world->constructing = e;
    world->expected = 0x3a60;
}
inline int __fastcall playerId(void *, void *) { return client->id; }
inline int __fastcall memberId(void *p,void *) {
    if (p==services->data.currentPlayer) return services->data.playerId;
    if (p==services->data.secondPlayer) return services->data.secondId;
    throw "Missing room member";
}
inline bool __fastcall noFlag(void *, void *) { return false; }
inline void __fastcall leavePending(void *, void *, int id) { client->pending.erase(id); }
inline const BuyEntry *__fastcall purchaseById(void *,void *,int id) {
    for (const auto &row : purchaseTable) if (row.id == id) return &row;
    return nullptr;
}
inline const BuyEntry *purchaseByName(const char *token) {
    if (token && *token) for (const auto &row : purchaseTable)
        if (row.command && !std::strcmp(row.command,token)) return &row;
    return nullptr;
}
inline int __fastcall buyTeams(void *,void *, const char *name) {
    const auto *item = purchaseByName(name);
    return item ? item->teams : 0;
}
inline int __fastcall buyId(void *,void *,const char *name) {
    const auto *item = purchaseByName(name);
    return item ? item->id : -1;
}
inline const char *__fastcall buyCommand(void *,void *,int id) {
    const auto *item = purchaseById(nullptr,nullptr,id);
    return item && item->command ? item->command : "";
}
inline const BuyMenu::Knife *__fastcall selectedKnife(void *,void *,int index) {
    if (index > 0 && index < 18) throw "Only the initial knife has been loaded";
    return &client->buy.knife;
}
#include "game-kit-purchase.hpp"
inline bool __fastcall eligibleKnife(void *,void *,int id,int classId) {
    if (scene->kit && id==DeagleKit::battle) return scene->kit->eligible(classId);
    // The standard starter knife has both class mask words set to all bits.
    const auto &menu = client->buy;
    return classId >= 0 && classId < 56 && id == menu.knife.battleId && menu.knife.item == menu.initial[3] &&
        menu.items.at(menu.knife.item).category == 11 && (menu.knife.modes & (1u << services->room.mode)) &&
        (menu.knife.restrictions & 1u);
}
inline int __fastcall playerCount(void *,void *) { return int(services->data.currentPlayer!=nullptr)+int(services->data.secondPlayer!=nullptr); }
inline int __fastcall pendingCount(void *,void *) { return static_cast<int>(client->pending.size()); }
inline void *__fastcall playerById(void *,void *,int id) { return services->data.player(id); }
inline int __fastcall rosterColumn(void *p,void *) { return p==services->data.secondPlayer ? 2 : client->column; }
inline int __fastcall noClan(void *,void *) { return 0; }
inline int *__fastcall teamData(void *,void *,int side) {
    if (side < 0 || side > 1) throw "Bad group index";
    return client->groups[side];
}
inline void __cdecl assignTeam(int id,int team,int option) {
    if (!id && client->botCount) return;
    if (!client->known(id) || (option && !(client->liveBodies && option==1)) || team < 0 || team > 3) throw "Unexpected team";
    (id==services->data.secondId ? client->secondTeam : client->assignedTeam) = team;
}
inline int __fastcall classItem(void *,void *,int index) {
    const auto &ids = client->buy.classItems;
    auto it = ids.find(index);
    return it==ids.end() ? 0 : it->second;
}
inline int __fastcall botClass(void *,void *,int team) {
    if (team!=1 && team!=2) throw "Unknown team for default class";
    return client->buy.basicClasses[team-1].at(randomInteger(0,4));
}
inline unsigned char __fastcall classType(void *,void *,int index) {
    if (!classItem(nullptr,nullptr,index)) throw "Unknown player class";
    return 1;
}
inline bool __fastcall classAllowed(void *,void *,int team,int index) {
    const int id = classItem(nullptr,nullptr,index);
    if (!id) return false;
    const auto &item = client->buy.items.at(id);
    return item.category == 7 && item.type == "Class" && ((team ? team : 3) & item.team);
}
inline int __cdecl argumentCount() { return static_cast<int>(client->command.size()); }
inline const char *__cdecl argument(int n) {
    return n < 0 || n >= argumentCount() ? "" : client->command[n].c_str();
}
inline const char *__cdecl arguments() { return client->args.c_str(); }
inline void *__fastcall playerByOrder(void *,void *,int order) {
    const auto &data=services->data;
    if (!order && data.currentPlayer) return data.currentPlayer;
    if (order==int(data.currentPlayer!=nullptr) && data.secondPlayer) return data.secondPlayer;
    throw "Unexpected member order";
}
inline void *__fastcall localPlayer(void *,void *) { return services->data.player(client->id); }
inline bool __fastcall isEntered(void *,void *,int id) { return !client->pending.count(id); }
// No external platform identity is available for a local test player.
inline const char *__cdecl logIdentity(Entity *e) { client->actor(e); return ""; }
inline int __cdecl localId() { return scene->pair && client ? client->id : services->data.playerId; }
// This offline world has no external event provider.
inline bool __cdecl eventInactive() { return false; }
inline void __cdecl weaponSound(Entity *source,int channel,const char *name,float volume,float attn,
                                int flags,int pitch) {
    if (!source || source->free || channel<0 || !name || !std::isfinite(volume) || !std::isfinite(attn) ||
        pitch<0 || pitch>255) throw "Invalid sound event";
    // This build emits an empty channel-1 sample on some infected attacks.
    if (!*name && client && client->liveBodies && channel==1 && !flags) return;
    const auto key=Precache::canonical(name);
    const auto it=Precache::active->sounds.find(key);
    if (it==Precache::active->sounds.end()) throw "Sound missing from world table";
    AmbientEvent event{indexOf(source),it->second,flags,pitch,volume,attn,{}};
    std::copy_n(source->vars.origin,3,event.position.data());
    ambience.events.push_back(event);
}
// There is no prediction client connected to this in-process test actor.
inline int __cdecl canSkipPlayer(const Entity *e) { client->actor(e); return 0; }
inline float __cdecl yawFor(const float *v) {
    if (!v || !std::isfinite(v[0]) || !std::isfinite(v[1])) throw "Invalid yaw";
    if (v[0]==0 && v[1]==0) return 0;
    const auto angle = static_cast<int>(std::atan2(double(v[1]),double(v[0]))*57.29577951308232);
    return static_cast<float>(angle < 0 ? angle+360 : angle);
}
inline void __cdecl angleVectors(const float *angles,float *forward,float *right,float *up) {
    std::array<float,9> saved{},computed{};
    auto *ptr=world->globals.beforeLimits+8;
    std::memcpy(saved.data(),ptr,sizeof(saved));
    makeVectors(angles);
    std::memcpy(computed.data(),ptr,sizeof(computed));
    std::memcpy(ptr,saved.data(),sizeof(saved));
    if (forward) std::copy_n(computed.data(),3,forward);
    if (up) std::copy_n(computed.data()+3,3,up);
    if (right) std::copy_n(computed.data()+6,3,right);
}
inline bool validSeat(int n) { return n>0 && n<=world->globals.maxClients; }
inline int __cdecl canHear(int listener,int source) {
    return validSeat(listener) && validSeat(source) && client->routes[listener][source];
}
inline int __cdecl setHearing(int listener,int source,int enabled) {
    if (!validSeat(listener) || !validSeat(source)) return 0;
    client->routes[listener][source] = enabled!=0;
    return 1;
}
inline const char *__cdecl materialAt(Entity *e,const float *start,const float *end) {
    if (!physics->surfaces || (e && (e->vars.modelIndex<1 || e->vars.modelIndex>38))) return nullptr;
    return physics->surfaces->trace(start,end);
}
inline void __cdecl playback(int flags,const Entity *e,unsigned short event,float delay,
        const float *pos,const float *angles,float f1,float f2,int i1,int i2,int b1,int b2) {
    if (!Precache::active->scripts.count(event) || client->events.size()>=4096)
        throw "Unexpected original event";
    GameClient::Event data{flags,indexOf(e),event,world->globals.time,delay,{},{},f1,f2,i1,i2,b1,b2};
    if (pos || e) std::copy_n(pos?pos:e->vars.origin,3,data.position);
    if (angles || e) std::copy_n(angles?angles:e->vars.angles,3,data.angles);
    client->events.push_back(data);
}
inline void __cdecl worldSound(Entity *e,const float *pos, const char *sound,float volume,float attn,int flags,int pitch) {
    if (!client) return emitAmbient(e,pos,sound,volume,attn,flags,pitch);
    if (!pos || !sound || !std::isfinite(volume) || !std::isfinite(attn)) throw "Invalid world sound";
    if (!*sound) { std::printf("View: empty ambient flags=%d\n",flags); return; }
    const auto key=Precache::canonical(sound);
    const auto it=Precache::active->sounds.find(key);
    if (it==Precache::active->sounds.end()) throw "Unknown live world sound";
    AmbientEvent event{indexOf(e),it->second,flags,pitch,volume,attn,{}};
    std::copy_n(pos,3,event.position.data());
    ambience.events.push_back(event);
}
// The local participant has no extra inventory class options.
inline int __fastcall extraClassCount(void *, void *) { return 0; }
// The offline seat has no network samples.
inline void __fastcall localNetworkAverages(void *,void *,unsigned *a,unsigned *b) {
    if (!a || !b) throw "Missing local network sample outputs";
    *a=0;
    *b=0;
}
inline void bindPlayerManagers() {
    if (scene->pair || (scene->hud && scene->hud->view))
        WorldManager<163>::get()->methods[8]=reinterpret_cast<void *>(&localNetworkAverages);
    auto &classes = WorldManager<159>::get()->methods;
    classes[9] = reinterpret_cast<void *>(&botClass);
    classes[10] = reinterpret_cast<void *>(&classAllowed);
    classes[16] = reinterpret_cast<void *>(&classItem);
    classes[17] = reinterpret_cast<void *>(&classType);
    if (scene->pair || (scene->hud && scene->hud->view)) classes[20]=reinterpret_cast<void *>(&extraClassCount);
    auto &menu = WorldManager<160>::get()->methods;
    menu[1] = reinterpret_cast<void *>(&purchaseById);
    menu[8] = reinterpret_cast<void *>(&buyCommand);
    menu[7] = reinterpret_cast<void *>(&eligibleKnife);
    menu[19] = reinterpret_cast<void *>(&buyId);
    menu[17] = reinterpret_cast<void *>(&buyTeams);
    if (scene->kit) {
        classes[34] = reinterpret_cast<void *>(&findCostumeInEmptyList);
        classes[36] = reinterpret_cast<void *>(&emptyCostumeSet);
        menu[14] = reinterpret_cast<void *>(&localPurchaseAllowed);
        menu[16] = reinterpret_cast<void *>(&starterGrenadeAllowed);
        menu[31] = reinterpret_cast<void *>(&starterGrenadeData);
        menu[58] = reinterpret_cast<void *>(&localPurchasePrice);
    }
    menu[25] = reinterpret_cast<void *>(&selectedKnife);
    auto &players = WorldManager<162>::get()->methods;
    players[1] = reinterpret_cast<void *>(&playerId);
    players[17] = reinterpret_cast<void *>(&playerCount);
    players[20] = reinterpret_cast<void *>(&playerById);
    players[31] = reinterpret_cast<void *>(&teamData);
    players[49] = reinterpret_cast<void *>(&pendingCount);
    players[21] = reinterpret_cast<void *>(&playerByOrder);
    players[22] = reinterpret_cast<void *>(&localPlayer);
    players[48] = reinterpret_cast<void *>(&isEntered);
    players[47] = reinterpret_cast<void *>(&leavePending);
    auto &person = WorldManager<1001>::get()->methods;
    person[0] = reinterpret_cast<void *>(&memberId);
    person[30] = reinterpret_cast<void *>(&noClan);
    person[48] = reinterpret_cast<void *>(&noFlag);
    person[55] = reinterpret_cast<void *>(&rosterColumn);
    person[50] = reinterpret_cast<void *>(&noFlag);
    if (scene->pair) WorldManager<1002>::get()->methods=person;
}
#include "game-combat.hpp"
#include "game-input.hpp"
#include "game-kit-round.hpp"
#include "duo-state.hpp"
#include "game-duo.hpp"
#include "game-pair.hpp"
inline void GameClient::verify(const Game &game) {
    if (!game.connect || !game.putInServer || !game.disconnect || !game.clientCommand || !game.beforeThink ||
        !game.afterThink || !game.cmdStart || !game.cmdEnd || !game.move)
        throw "Missing 2012 player callbacks";
    client = this;
    struct Reset { ~Reset() { client = nullptr; } } reset;
    buy.load();
    if (scene->duo.seat) return presentDuo();
    if (scene->pair) return verifyPair(game);
    auto &e = *entityAt(1);
    const int local=scene->hud ? scene->hud->localCharacter : 0;
    if (local) {
        if (local<1 || !scene->hud->view ||
            (scene->hud->localColumn!=1 && scene->hud->localColumn!=2)) throw "Invalid local room member";
        id=local;
        column=scene->hud->localColumn;
    }
    slots[1].init(e,local?"LocalGuest":"TreeGuest",false);
    e.vars.userId = id;
    pending.insert(id);
    services->data.playerId = id;
    services->data.currentPlayer = WorldManager<1001>::get();
    char reject[256]{};
    if (game.connect(&e, slots[1].name, "127.0.0.1", reject) != 1) throw "Player refused by game rules";
    world->constructing = &e;
    world->expected = 0x176c;
    game.putInServer(&e);
    world->constructing = nullptr;
    check(&e);
    if (!e.data || privateField<Variables *>(e,4) != &e.vars || !pending.empty() || building.id)
        throw "Incomplete player construction";
    if (spawnReports.size()!=1 || e.vars.dead!=2 || e.vars.solid || (e.vars.flags & 0x04002008)!=0x04000008 ||
        privateField<int>(e,0xfc) || e.vars.origin[0]!=-144 || e.vars.origin[1]!=876 || e.vars.origin[2]!=211)
        throw "Unexpected initial spectator camera";
    for (int i=0; i<2; ++i) {
        world->globals.time += world->globals.delta;
        game.beforeThink(&e);
        if (privateField<int>(e,0x260)!=i+3 || privateField<int>(e,0x3b0)!=(i?3:0) ||
            privateField<int>(e,0xfc)!=(i?2:0)) throw "Unexpected team selection sequence";
    }
    if (assignedTeam!=2) throw "No player class menu";
    command = {"joinclass","1"};
    args = "1";
    game.clientCommand(&e);
    args.clear(); command.clear();
    if (privateField<int>(e,0x274)!=1 || services->data.chosenClass!=49 ||
        privateField<int>(e,0x260)!=5) throw "Expected starting class selection";
    world->globals.time += world->globals.delta;
    game.beforeThink(&e);
    if (spawnReports.size()!=2 || !std::equal(spawnReports.back().begin(),spawnReports.back().end(),e.vars.origin))
        throw "Game did not report the player's spawn position";
    if (botCount!=scene->botLimit || botRequests<static_cast<unsigned>(botCount))
        throw "Game did not allocate requested BOT slots";
    std::printf("Player: class=49 team=%d requests=%u bots=%d\n",assignedTeam,botRequests,botCount);
    world->constructing = nullptr;
    for (int i=2; i<=1+botCount; ++i) game.beforeThink(slot(i).entity);
    for (int i=1; i<=1+botCount; ++i) {
        validateSpawn(i);
        if (slots[i].bot) ++scene->spawnedBots;
    }
    if (local) {
        check(&e);
        if (services->data.player(local)!=services->data.currentPlayer || assignedTeam!=2)
            throw "Room actor was not admitted";
        std::printf("Seat: character=%d slot=1 column=%d class=%d bots=%d%s\n",id,column,
                    services->data.chosenClass,botCount,scene->kit?" secondary=4":"");
    }
    if (scene->hud && scene->hud->view) scene->hud->view();
    else stepPlayers(*this,1800);
    disconnecting=true;
    for (int i=botCount+1;i>=2;--i) {
        auto &bot = *slot(i).entity;
        game.disconnect(&bot);
        if (bot.data) freeSlotData(&bot);
        world->constructing = nullptr;
        bot.free=1;
        ++bot.serial;
    }
    game.disconnect(&e);
    if (e.data) freeSlotData(&e);
    e.free = 1;
    ++e.serial;
    for (int i=1; i<=1+botCount; ++i)
        if (slots[i].entity->data || !world->storage.at(i).empty()) throw "Retained player data";
    services->data.currentPlayer = nullptr;
    services->data.playerId = 0;
    std::puts("Player: native disconnect complete");
}
