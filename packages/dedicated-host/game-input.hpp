#pragma once
// Enter the normal server-side command cycle. The human sample uses fixed
// local input. Only the original AI supplies commands for the other slots.
inline int activeSlot = 0;
inline void movementSound(int,const char *name,float volume,float attenuation,int flags,int pitch) {
    if (!activeSlot || !name || !*name || !std::isfinite(volume) || !std::isfinite(attenuation)) return;
    const auto &table=Precache::active->sounds;
    const auto it=table.find(Precache::canonical(name));
    if (it==table.end()) return;
    AmbientEvent event{activeSlot,it->second,flags,pitch,volume,attenuation,{}};
    const auto &v=client->slot(activeSlot).entity->vars;
    std::copy_n(v.origin,3,event.position.data());
    ambience.events.push_back(event);
}
inline const char *__cdecl physicsValue(const char *,const char *key) {
    if (!activeSlot || !key) return "";
    const auto &map = client->slot(activeSlot).physicsInfo;
    const auto it = map.find(key);
    return it == map.end() ? "" : it->second.c_str();
}
inline void moveOnMap(PlayerSlot &slot, const MoveCommand &cmd) {
    auto &e = *slot.entity;
    auto &v = e.vars;
    auto &m = *physics->move;
    std::memset(&m,0,sizeof(m));
    physics->configure();
    auto copy = [](float *dest,const float *src) { std::copy_n(src,3,dest); };
    m.player = indexOf(&e)-1;
    m.server = m.multiplayer = m.physicsCount = 1;
    m.time = world->globals.time;
    m.dt = 0.001f*cmd.ms;
    m.lookup = physicsValue;
    m.command = cmd;
    m.maxSpeed = physics->params.maximum;
    m.clientMax = v.maxspeed;
    m.gravity = v.gravity;
    m.friction = v.friction;
    m.flags = static_cast<int>(v.flags);
    m.effects = v.effects;
    m.type = v.moveType;
    m.ground = v.ground==entityAt(0) ? 0 : -1;
    m.hull = (v.flags & 0x4000) ? 1 : 0;
    if (client->liveBodies) listBodies(m,e);
    m.waterType = v.waterType; m.waterLevel = v.waterLevel;
    m.oldButtons = v.oldButtons;
    m.dead = v.dead != 0;
    m.deadFlag = v.dead;
    m.ducking = v.ducking;
    m.stepTime = v.stepTime;
    m.swimTime = static_cast<float>(v.swimTime);
    m.duckTime = static_cast<float>(v.duckTime);
    m.left = v.left;
    m.fall = v.fallVelocity;
    copy(m.origin,v.origin);
    copy(m.view,v.viewOffset);
    copy(m.velocity,v.velocity);
    copy(m.base,v.baseVelocity);
    copy(m.angles,v.viewAngles);
    copy(m.oldAngles,v.viewAngles);
    copy(m.recoil,v.punch);
    copy(m.direction,v.moveDir);
    const int count=m.physicsCount;
    scene->game.move(&m,1);
    if (m.touchCount<0 || m.touchCount>600 || m.physicsCount!=count || m.ground>=count || m.ground< -1 || m.hull<0 || m.hull>3 ||
        !std::isfinite(m.dt) || physics->errors || m.server!=1) throw "Invalid player movement output";
    for (int k=0;k<3;++k)
        if (!std::isfinite(m.velocity[k]) || !std::isfinite(m.origin[k]) || !std::isfinite(m.angles[k]))
            throw "Non-finite movement output";
    slot.distance += std::hypot(m.origin[0]-v.origin[0],m.origin[1]-v.origin[1]);
    v.flags = static_cast<unsigned>(m.flags);
    v.effects = m.effects;
    v.moveType = m.type;
    v.ground = m.ground<0 ? nullptr : !m.ground ? entityAt(0) : client->slot(m.physics[m.ground].info).entity;
    v.waterType = m.waterType; v.waterLevel = m.waterLevel;
    v.oldButtons = m.oldButtons;
    v.ducking = m.ducking;
    v.stepTime = m.stepTime;
    v.swimTime = static_cast<int>(m.swimTime);
    v.duckTime = static_cast<int>(m.duckTime);
    v.left = m.left;
    v.fallVelocity = m.fall;
    copy(v.viewOffset,m.view);
    copy(v.velocity,m.velocity);
    copy(v.baseVelocity,m.base);
    copy(v.viewAngles,m.angles);
    copy(v.punch,m.recoil);
    copy(v.moveDir,m.direction);
    setSize(&e,m.mins[m.hull],m.maxs[m.hull]);
    setOrigin(&e,m.origin);
    ++slot.steps;
}
inline void applyCommand(PlayerSlot &slot,MoveCommand cmd) {
    if (!cmd.ms) throw "Empty command duration";
    if (cmd.ms>50) {
        cmd.ms >>= 1;
        applyCommand(slot,cmd);
        cmd.rest[0] = 0;
        applyCommand(slot,cmd);
        return;
    }
    Entity *e = slot.entity;
    const auto &game = scene->game;
    activeSlot = indexOf(e);
    game.cmdStart(e,&cmd,scene->rng());
    auto &v=e->vars;
    v.buttons=cmd.buttons;
    if (cmd.rest[0]) v.impulse=cmd.rest[0];
    if (!v.fixAngle) std::copy_n(cmd.angles,3,v.viewAngles);
    world->globals.delta=cmd.ms*0.001f;
    world->globals.time+=world->globals.delta;
    game.beforeThink(e);
    if (!v.dead && v.moveType==3 && v.solid==3) moveOnMap(slot,cmd);
    game.afterThink(e);
    game.cmdEnd(e);
    if (slot.gait!=v.gait) { slot.gait=v.gait; slot.gaitStart=world->globals.time; }
    activeSlot=0;
}
inline void __cdecl runBotCommand(Entity *e,const float *angles,float forward,float side,float up,
                                  unsigned short buttons,unsigned char impulse,unsigned char ms) {
    auto &slot=client->actor(e);
    if (!slot.bot || !angles || !std::isfinite(forward) || !std::isfinite(side) || !std::isfinite(up) ||
        !ms || activeSlot) throw "Unexpected AI input";
    MoveCommand cmd{};
    cmd.ms = ms;
    std::copy_n(angles,3,cmd.angles);
    cmd.forward = forward; cmd.side = side; cmd.up = up;
    cmd.buttons = buttons; cmd.rest[0]=impulse;
    const auto t = world->globals.time, dt = world->globals.delta;
    world->globals.time += dt-0.001f*ms;
    ++slot.commands;
    if (forward || side || up) ++slot.directed;
    applyCommand(slot,cmd);
    world->globals.time = t; world->globals.delta=dt;
}
// Only this slot's directed messages and the original shared broadcasts
// reach its HUD. Other CurWeapon records are for third-person drawing.
inline bool hudMessageFor(const GameClient::Message &m,int seat) {
    return (m.target==seat && (m.dest==1 || m.dest==8)) || (m.target==0 && m.dest==2);
}
// CurWeapon also carries inactive items. Only the active item owns the clip.
struct PlayerHud {
    int health=-1, armor=-1, seconds=-1, weapon=-1, clip=-1, reserve=-1;
    int team=0;
    std::array<int,44> ammo;
    std::array<unsigned,44> ammoUpdates{};
    PlayerHud() { ammo.fill(-1); }
    void read(const GameClient &session,size_t &offset,int seat=1) {
        if (seat<1 || seat>session.lastSlot()) throw "Invalid HUD player slot";
        while (offset<session.updates.size()) {
            const auto &m=session.updates[offset++];
            if (!hudMessageFor(m,seat)) continue;
            auto number = [&](size_t i) {
                return m.bytes.at(i) | (m.bytes.at(i+1)<<8);
            };
            if (m.name=="Health") health=number(0);
            if (m.name=="Battery") armor=number(0);
            if (m.name=="RoundTime") seconds=number(0);
            if (m.name=="TeamInfo" && m.bytes.size()==3 && m.bytes[0]==seat)
                team=m.bytes[1]=='C'?2:m.bytes[1]=='T'?1:0;
            if (m.name=="ResetHUD") weapon=clip=-1;
            if (m.name=="CurWeapon") {
                const int id=number(1), count=number(3);
                if (m.bytes.at(0)==1) { weapon=id; clip=count; }
                else if ((!id && !count) || (id==65535 && count==65535)) weapon=clip=-1;
            }
            if (m.name=="AmmoX" && m.bytes.at(0)<ammo.size()) {
                ammo[m.bytes[0]]=number(1);
                ++ammoUpdates[m.bytes[0]];
            }
        }
        const auto found=scene->messages.weapons.find(weapon);
        reserve=found!=scene->messages.weapons.end() && found->second[0]<ammo.size() ? ammo[found->second[0]] : -1;
    }
};
inline void collectHud(GameClient &session, size_t &next,int seat=1) {
    const auto &v=session.slot(seat).entity->vars;
    auto &hud=*scene->hud;
    if (hud.frames.empty()) {
        const bool duoDeagle=scene->duo.seat==static_cast<unsigned>(seat) &&
            (scene->duo.kitMask & (1u<<(seat-1)))!=0;
        if (duoDeagle && scene->messages.weapons.at(DeagleKit::battle)!=std::array<BYTE,4>{9,255,26,0})
            throw "Original duo Deagle sign-on differs";
        for (const auto &[id, value]: scene->messages.weapons)
            if (id==16 || id==29 || ((scene->kit || duoDeagle) && id==DeagleKit::battle))
                hud.signOn.push_back({"WeaponList",{value.begin(),value.end()}});
    }
    // Live clients consume each frame immediately. Keep the replay buffer only for HUD fixtures.
    if (hud.view) hud.frames.clear();
    auto &frame=hud.frames.emplace_back();
    frame.time=world->globals.time;
    frame.hp=static_cast<int>(v.health);
    std::copy_n(v.weapons,8,frame.weapons);
    std::copy_n(v.origin,3,frame.origin);
    std::copy_n(v.viewAngles,3,frame.angles);
    while (next<session.updates.size()) {
        const auto &m=session.updates[next++];
        if (!hudMessageFor(m,seat)) continue;
        if (m.name=="ResetHUD" || m.name=="Health" || m.name=="Battery" || m.name=="RoundTime" ||
            m.name=="TeamInfo" || m.name=="ScoreAttrib" || m.name=="TeamScore" ||
            m.name=="CurWeapon" || m.name=="AmmoX") frame.messages.push_back({m.name,m.bytes});
    }
}
#include "game-round.hpp"
inline void stepPlayers(GameClient &session,int ticks) {
    auto &g=world->globals;
    auto &human=session.slot(1);
    physics->prepareMap(*assets->find("maps/bzm_bigtree.bsp"));
    const float start=g.time;
    constexpr int shoot=1200, reload=1300;
    PlayerHud hud, before, fired;
    size_t messages=0, firstEvent=0, afterFire=0, delivered=0;
    for (int frame=1;frame<=ticks;++frame) {
        g.delta=0.01f;
        g.time=start+frame*g.delta;
        scene->game.frame();
        drainCommands();
        MoveCommand cmd{};
        cmd.ms=10;
        std::copy_n(human.entity->vars.viewAngles,3,cmd.angles);
        cmd.forward=120;
        hud.read(session,messages);
        if (frame==shoot) {
            before=hud;
            firstEvent=session.events.size();
            cmd.buttons=1; // IN_ATTACK, one tick
        }
        if (frame==reload) {
            fired=hud;
            afterFire=session.events.size();
            cmd.buttons=1u<<13; // IN_RELOAD
        }
        applyCommand(human,cmd);
        g.time=start+frame*0.01f;
        if (scene->hud && (frame==1 || frame==350 || frame==shoot-1 || frame==reload-1 || frame==ticks))
            collectHud(session,delivered);
    }
    if (activeSlot || session.building.id || physics->errors || !scene->pending.empty())
        throw "Incomplete command cycle";
    hud.read(session,messages);
    unsigned shots=0, botShots=0;
    const int usp=Precache::active->events.at("events/usp.sc");
    for (size_t i=0;i<session.events.size();++i) {
        const auto &ev=session.events[i];
        if (ev.event!=usp) continue;
        if (session.slot(ev.source).bot) ++botShots;
        else if (i>=firstEvent && i<afterFire) ++shots;
        else throw "Unexpected test player shot";
    }
    if (before.health!=1000 || before.armor!=100 || before.seconds!=60*cvarFloat("mp_roundtime") ||
        before.weapon!=16 || fired.weapon!=16 || hud.weapon!=16 || shots!=1 ||
        before.clip!=12 || fired.clip!=before.clip-1 || hud.clip!=before.clip ||
        before.reserve!=24 || fired.reserve!=before.reserve || hud.reserve!=before.reserve-1)
        throw "Original weapon and ammunition update mismatch";
    std::printf("Fire: slot=1 weapon=%d shots=%u clip=%d/%d/%d reserve=%d/%d hp=%d armor=%d seconds=%d botShots=%u\n",
                hud.weapon,shots,before.clip,fired.clip,hud.clip,before.reserve,hud.reserve,
                before.health,before.armor,before.seconds,botShots);
    unsigned moving=0;
    for (int i=1;i<=session.botCount+1;++i) {
        auto &slot=session.slots[i];
        if (!std::isfinite(slot.distance) || slot.distance<1 || !slot.steps)
            throw "No horizontal player motion";
        if (slot.bot) {
            if (!slot.directed || slot.directed>slot.commands || slot.steps<slot.commands)
                throw "No verified original BOT input";
            ++moving;
        } else if (slot.steps!=static_cast<unsigned>(ticks) || slot.commands || slot.directed)
            throw "Incomplete test input";
        std::printf("Physics: slot=%d commands=%u directed=%u steps=%u horizontal=%.3f\n",
            i,slot.commands,slot.directed,slot.steps,slot.distance);
    }
    std::printf("Play: ticks=%d humans=1 spawned=%d moving=%u\n",ticks,scene->spawnedBots,moving);
    if (scene->timedRound) finishTimedRound(session,start,ticks,delivered);
}
