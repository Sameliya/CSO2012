#pragma once
// Local notifications for the 12-seat, 9 BOT fixture. These callbacks do
// not have a connection to the accounts or match settlement service.
inline void __cdecl playerRoundNotice(int id,int a,int b,int c) {
    if (client && client->disconnecting && (scene->pair || (scene->hud && scene->hud->view))) {
        if (id && !client->known(id)) throw "Unknown departing player";
        return;
    }
    if (client && client->liveBodies) {
        // The equipped-seat series can report -1 for a BOT's first result field.
        // Player reports and original team scores still use their existing checks.
        const bool botResultWithoutStatus=scene->kit && !id && a==-1;
        if ((!botResultWithoutStatus && (a<0 || a>3)) || c<0 || c>2 || (id && !client->known(id))) {
            std::printf("Round: unexpected player notice id=%d a=%d b=%d c=%d completed=%u\n",
                        id,a,b,c,client->teamResults);
            throw "Unexpected local round notice";
        }
        if (botResultWithoutStatus) std::printf("Round: BOT notice a=%d b=%d c=%d completed=%u\n",a,b,c,client->teamResults);
        if (id) ++client->localResults;
        else ++client->botResults;
        return;
    }
    if (!client || (id && !client->known(id)) || a!=2 || b!=2 || c!=2)
        throw "Unexpected player round notice";
    if (id) ++client->localResults;
    else ++client->botResults;
}
// End-of-game statistics would normally go to a remote receiver.
// Offline, just validate the fixed-length payload and count the callback.
inline void __cdecl localSummary(const unsigned char *data,int length) {
    if (!client || !data || length!=8 || data[1] || data[2] || data[3])
        throw "Unexpected match statistics";
    if (client->liveBodies && !client->disconnecting) ++client->summaries;
}
inline void __cdecl teamRoundNotice(int a,int b,int c) {
    // Removing the last zombie or survivor can trigger a fresh rules notice.
    // In teardown it must never reach a score counter or the account service.
    if (client && client->disconnecting && (scene->pair || (scene->hud && scene->hud->view))) {
        std::printf("View: end notice during disconnect (%d %d %d)\n",a,b,c);
        return;
    }
    if (client && client->liveBodies) {
        if (a<1 || a>2 || b<0 || c<0 || b+c!=int(client->teamResults)+1)
            throw "Unexpected team score notification";
        client->winningSide=a;
        client->zombiePoints=b;
        client->ctPoints=c;
        ++client->teamResults;
        return;
    }
    if (!client || a!=2 || b!=0 || c!=1) throw "Unexpected round notification";
    ++client->teamResults;
}
inline void __cdecl encounterNotice(int first,int,unsigned char side,float x,float y,float z,
                                  int second,unsigned char other,float u,float v,float w,int) {
    if (!client || (!client->liveBodies && !client->disconnecting) ||
        (first && !client->known(first)) || (second && !client->known(second)) || side>2 || other>2)
        throw "Unexpected encounter notice";
    for (float f:{x,y,z,u,v,w}) if (!std::isfinite(f)) throw "Invalid encounter position";
    if (!client->disconnecting) ++client->encounters;
}
inline void __cdecl playerPointNotice(int id,int,int,int team) {
    if (!client || (!client->liveBodies && !client->disconnecting) || (id && !client->known(id)) ||
        team<1 || team>2) throw "Unexpected in-game scoring notice";
    if (!client->disconnecting) ++client->pointNotices;
}
inline void finishTimedRound(GameClient &session,float start,int ticks,size_t &delivered) {
    auto &g=world->globals;
    auto &human=session.slot(1);
    auto offset=session.updates.size();
    const auto initialPositions=session.spawnReports.size();
    int selected=0, scoreC=-1, scoreT=-1, restart=0, next=0, scored=0;
    unsigned countdown=0;
    const auto inspectTeams = [&](int expected) {
        int found=0;
        for (int i=1; i<=session.botCount+1; ++i) {
            const auto &e=*session.slot(i).entity;
            const bool infected=privateField<unsigned char>(e,0xfa8)!=0;
            if (e.free || e.vars.dead || e.vars.health<=0 || privateField<int>(e,0xfc)!=(infected?1:2))
                throw "Unexpected team or death in timed round";
            if (infected) {
                if (found) throw "Multiple zombies in timeout fixture";
                found=i;
            }
        }
        if (found!=expected) throw "Team report differs from the game";
    };
    inspectTeams(0);
    constexpr int last=14500;
    for (int frame=ticks+1;frame<=last;++frame) {
        g.delta=0.01f;
        g.time=start+frame*g.delta;
        scene->game.frame();
        drainCommands();
        MoveCommand cmd{};
        cmd.ms=10;
        std::copy_n(human.entity->vars.viewAngles,3,cmd.angles);
        applyCommand(human,cmd);
        g.time=start+frame*0.01f;
        for (;offset<session.updates.size();++offset) {
            const auto &m=session.updates[offset];
            const auto &data=m.bytes;
            if (m.target==0 && !selected && m.name=="TextMsg" && m.dest==0) {
                const std::string key="#CSO_ZombiSelectCount";
                if (data.size()<key.size()+7 || !std::equal(key.begin(),key.end(),data.begin()+4)) continue;
                const auto value=std::to_string(10-countdown);
                if (countdown>=10 || data.size()!=key.size()+value.size()+6 || data[4+key.size()] || data.back() ||
                    !std::equal(value.begin(),value.end(),data.begin()+5+key.size())) throw "Bad selection countdown";
                ++countdown;
            }
            if (m.name=="TeamInfo" && m.dest==2 && !selected && data.size()==3 && data[1]=='T' && !data[2]) {
                selected=data[0];
                if (!session.slot(selected).bot || countdown!=10) throw "Bad initial zombie selection";
                inspectTeams(selected);
            }
            if (m.name=="TeamScore" && m.dest==2) {
                if (!selected || restart || data.size()!=4 || data[1] || data[3] || (data[0]!='C' && data[0]!='T'))
                    throw "Unexpected original score";
                auto &points=data[0]=='C'?scoreC:scoreT;
                if (points!=-1 || (scored && frame!=scored)) throw "Duplicate team result";
                points=data[2];
                scored=frame;
            }
            if (m.target==1 && m.dest==1) {
                if (m.name=="ResetHUD" && scored) restart=frame;
                if (m.name=="RoundTime" && restart && data==std::vector<BYTE>{120,0}) next=frame;
            }
        }
        if (scene->hud && (frame==3000 || frame==13000 || frame==last)) collectHud(session,delivered);
    }
    inspectTeams(0);
    if (activeSlot || session.building.id || physics->errors || !scene->pending.empty() ||
        human.steps!=last || scoreC!=1 || scoreT!=0 || scored<12000 || restart<=scored || next<=restart ||
        session.spawnReports.size()<=initialPositions || session.teamResults!=1 || session.localResults!=1 ||
        session.botResults!=8) throw "Missing timed round or restart";
    std::printf("Round: ticks=%d selected=%d CT=%d T=%d scoreAt=%d resetAt=%d nextAt=%d\n",
                last,selected,scoreC,scoreT,scored,restart,next);
}
