#pragma once
// Server-side collision in the single local match. No hit is reported past
// the closest BSP plane. Only the original game rules decide what it means.
inline bool solidPlayer(const Entity *e) {
    return e && !e->free && e->data && e->vars.solid==3 && !e->vars.dead && e->vars.modelIndex>38;
}
#include "game-sweep.hpp"
inline void traceBodies(const float *a,const float *b,int hull,const Entity *ignore,GameTrace &out) {
    ++client->bodyTraces;
    float nearest=out.fraction;
    for (int i=1;i<=client->lastSlot() && nearest>0;++i) {
        auto &player=client->slots.at(i);
        auto *e=player.entity;
        if (e==ignore || !solidPlayer(e)) continue;
        BodySweep contact{nearest};
        if (!contact.test(a,b,e->vars,hull,hull==2)) continue;
        if (hull==2) {
            const auto &rig=client->rig(e->vars.modelIndex);
            if (!rig.trace(player.pose(rig),a,b,out.fraction,out.group,out.normal)) continue;
            nearest=out.fraction;
            out.startSolid=out.fraction==0;
            out.allSolid=out.startSolid && std::equal(a,a+3,b);
        } else {
            nearest=contact.entry;
            out.fraction=contact.fraction;
            out.startSolid=contact.inside;
            out.allSolid=contact.all;
            out.group=0;
            std::copy_n(contact.normal,3,out.normal);
        }
        out.hit=e;
        out.open=!out.allSolid;
        out.distance=0;
        for (int k=0;k<3;++k) {
            out.end[k]=a[k]+(b[k]-a[k])*out.fraction;
            out.distance+=out.end[k]*out.normal[k];
        }
    }
    if (out.hit && indexOf(out.hit)>0 && indexOf(out.hit)<=world->globals.maxClients) ++client->bodyHits;
}
inline void sweepPlayers(const float *a,const float *b,int hull,int skip,MoveTrace &out) {
    const auto &m=*physics->move;
    if (m.physicsCount<1 || m.physicsCount>world->globals.maxClients)
        throw "Invalid player collision list";
    sweepPlayerBounds(a,b,hull,skip,m.physicsCount,[&](int i) -> const Variables & {
        return client->slot(m.physics[i].info).entity->vars;
    },out);
    if (out.entity>0) ++client->moveContacts;
}
inline void listBodies(Movement &m,const Entity &self) {
    m.physics[0].solid=4;
    strcpy_s(m.physics[0].name,"worldspawn");
    for (int i=1;i<=client->lastSlot();++i) {
        auto *e=client->slots.at(i).entity;
        if (e==&self || !solidPlayer(e)) continue;
        const auto &v=e->vars;
        // Map spawns can overlap when the live PM list first becomes active,
        // or after a simultaneous respawn. Let the pair move apart, without
        // suppressing any solid they were not already inside.
        BodySweep overlap;
        if (overlap.test(self.vars.origin,self.vars.origin,v,m.hull) && overlap.inside) continue;
        if (self.vars.ground==e) m.ground=m.physicsCount;
        auto &body=m.physics[m.physicsCount++];
        strcpy_s(body.name,"player");
        body.player=body.info=i;
        std::copy_n(v.origin,3,body.origin);
        std::copy_n(v.angles,3,body.angles);
        std::copy_n(v.mins,3,body.mins);
        std::copy_n(v.maxs,3,body.maxs);
        body.solid=v.solid;
        body.moveType=v.moveType;
        body.takeDamage=static_cast<int>(v.takeDamage);
        body.team=v.team;
    }
}
