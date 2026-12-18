#pragma once
// One supervised map advances the game DLL. Independent rendering
// processes initialize the same map assets and present the snapshots.
inline void duoSend(const char *label,unsigned seat,unsigned serial,const BYTE *data,unsigned size) {
    if (!size || size>DuoMode::maxBody) throw "Invalid match output length";
    DWORD n=((size+2)/3)*4+1;
    std::vector<char> text(n);
    if (!CryptBinaryToStringA(data,size,CRYPT_STRING_BASE64|CRYPT_STRING_NOCRLF,text.data(),&n))
        throw "Cannot encode match output";
    std::printf("Duo: %s %u %u %s\n",label,seat,serial,text.data());
    std::fflush(stdout);
}

inline void GameClient::presentDuo() {
    if (!scene->hud || !scene->hud->view || !scene->duo.seat || !scene->pair ||
        scene->hud->viewer!=scene->duo.seat) throw "Invalid presentation seat";
    physics->prepareMap(*assets->find("maps/bzm_bigtree.bsp"));
    botCount=1;
    for (int i=1;i<=3;++i) {
        auto &s=slots[i];
        auto &e=*entityAt(i);
        if (!e.free || e.data) throw "Presentation slot occupied";
        s.entity=s.view=&e;
        s.bot=i==3;
        e.vars.userId=s.bot?0:i;
        e.vars.entityNumber=i;
        e.free=0;
    }
    // Never simulate these presentation entities in the rendering process.
    scene->hud->view();
    for (int i=1;i<=3;++i) {
        auto &e=*entityAt(i);
        if (e.data || !world->storage.at(i).empty()) throw "Unexpected presentation physics";
        e.free=1;
        e.vars.userId=0;
    }
    std::puts("Seat: presentation released");
}

inline void GameClient::runDuo(const Game &game) {
    using Clock=std::chrono::steady_clock;
    auto &data=services->data;
    auto &g=world->globals;
    physics->onSound=movementSound;
    struct Detach { ~Detach() { physics->onSound=nullptr; } } detach;
    const bool checking=scene->duo.check, both=scene->duo.both;
    const float start=g.time;
    unsigned mask=3,serial=0;
    int frame=0, winnerCT=0, winnerT=0, restarted=0;
    CombatRecord current;
    unsigned round=1;
    bool finished=false;
    unsigned shots[3]{},changes[3]{};
    float initial[3][3]{};
    std::array<std::optional<DeagleRounds>,2> kits;
    std::array<PlayerHud,2> status;
    std::array<size_t,2> statusOffsets{};
    std::array<unsigned,2> departureRounds{};
    if (scene->kit) for (int i=1;i<=2;++i)
        if (scene->kit->authorized(i)) kits[i-1].emplace(*this,i);
    auto requireKits=[&] {
        for (int i=0;i<2;++i)
            if ((mask&(1u<<i)) && kits[i] && !kits[i]->confirmed(round))
                throw "Missing native duo Deagle before combat";
    };
    auto leave=[&](int i) {
        auto &e=*slot(i).entity;
        game.disconnect(&e);
        if (e.data) freeSlotData(&e);
        if (e.data || !world->storage.at(i).empty()) throw "Unreleased duo player";
        world->constructing=nullptr;
        e.free=1;
        ++e.serial;
        if (i==1) { data.currentPlayer=nullptr; data.playerId=0; id=data.secondId; }
        if (i==2) { data.secondPlayer=nullptr; data.secondId=0; }
    };
    auto advance=[&](const DuoCommand (&input)[2]) {
        if (++frame>183000) throw "Duo match exceeded game clock";
        const int observer=(mask&2)?2:1;
        bool changedView=false;
        g.delta=.01f;
        g.time=start+frame*.01f;
        game.frame();
        drainCommands();
        for (int i=1;i<=2;++i) if (mask&(1u<<(i-1))) {
            auto &s=slot(i);
            auto &v=s.entity->vars;
            const auto &control=input[i-1];
            MoveCommand cmd{};
            cmd.ms=10;
            if (frame>940) {
                cmd.angles[0]=control.pitch; cmd.angles[1]=control.yaw;
                cmd.forward=control.forward; cmd.side=control.side; cmd.buttons=control.buttons;
                // The starting pistol is being replaced by native callbacks.
                if (kits[i-1] && !kits[i-1]->confirmed(round))
                    cmd.buttons&=static_cast<unsigned short>(~(1u|(1u<<11)|(1u<<13)));
            } else std::copy_n(v.viewAngles,3,cmd.angles);
            g.time=start+(frame-1)*.01f;
            applyCommand(s,cmd);
            if (v.fixAngle && frame>=940) {
                std::copy_n(v.angles,3,v.viewAngles);
                v.fixAngle=0;
                changedView=true;
            } else if (frame>940) {
                // The next input is relative to the server-confirmed aim.
                // Recoil is applied by V_CalcRefdef, never fed back into aim.
                std::copy_n(cmd.angles,3,v.viewAngles);
            }
        }
        g.time=start+frame*.01f;
        for (int i=0;i<2;++i) if ((mask&(1u<<i)) && kits[i]) {
            status[i].read(*this,statusOffsets[i],i+1);
            kits[i]->advance(*this,round,restarted,current,status[i],statusOffsets[i],frame);
        }
        if (activeSlot || building.id || physics->errors || !scene->pending.empty())
            throw "Incomplete duo command cycle";
        if (frame==940) requireKits();
        if (frame<=940) { current.next=updates.size(); return false; }
        const auto picked=current.mother,oldScore=current.scored,oldSpread=current.spread;
        current.inspect(*this,frame,winnerCT,winnerT,observer);
        if (picked!=current.mother || current.scored || summaries) requireKits();
        if (summaries) {
            if (summaries!=1 || !current.scored || frame<=current.scored || teamResults!=13 ||
                round!=13 || current.reset || current.restarted) throw "Invalid duo match end";
            finished=true;
            return true;
        }
        if (current.restarted) {
            if (current.reset<=current.scored || current.restarted<=current.reset || teamResults!=round || round>=13)
                throw "Invalid duo match restart";
            winnerCT=current.ct;
            winnerT=current.z;
            restarted=current.restarted;
            ++round;
            current=CombatRecord{};
            current.next=updates.size();
            return true;
        }
        return changedView || picked!=current.mother || oldScore!=current.scored || oldSpread!=current.spread;
    };
    DuoCommand control[2]{};
    Clock::time_point started{};
    const int usp=Precache::active->events.at("events/usp.sc");
    const int deagle=scene->kit?Precache::active->events.at("events/deagle.sc"):0;
    for (;;) {
        if (++serial>DuoMode::maxSerial) throw "Too many duo frames";
        int target=serial==1?1:serial==2?350:940;
        if (serial>3) {
            if (checking) target=frame+(serial<=203?2:120);
            else {
                if (serial==4) started=Clock::now();
                const auto due=started+std::chrono::milliseconds((frame-940+2)*10);
                if (Clock::now()<due) std::this_thread::sleep_until(due);
                const auto actual=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-started).count();
                target=std::clamp(940+static_cast<int>(actual/10),frame+2,frame+10);
            }
        }
        while (frame<target) if (advance(control)) break;
        if (serial==3) for (int i=1;i<=2;++i) if (mask&(1u<<(i-1)))
            std::copy_n(slot(i).entity->vars.origin,3,initial[i]);
        for (const auto &event:events) {
            if (deagle && event.event==deagle && !scene->kit->authorized(event.source))
                throw "Unauthorized native Deagle shot";
            if (event.source>=1 && event.source<=2 &&
                event.event==(kits[event.source-1]?deagle:usp)) ++shots[event.source];
        }
        for (unsigned i=1;i<=2;++i) if (mask&(1u<<(i-1))) {
            const auto &v=slot(i).entity->vars;
            const unsigned flags=(privateField<unsigned char>(*slot(i).entity,0xfa8)?1u:0u) |
                (current.scored?2u:0u) | (current.ct>winnerCT?4u:0u) | (finished?8u:0u);
            if (frame==940 || (checking && serial==203)) {
                const auto distance=std::hypot(v.origin[0]-initial[i][0],v.origin[1]-initial[i][1]);
                std::printf("World view: seat=%u frame=%u shots=%u distance=%.2f yaw=%.2f\n",
                            i,serial,shots[i],distance,v.viewAngles[1]);
                if (serial==203 && (shots[i]!=1 || changes[i]<1 || distance<10.f || !std::isfinite(distance)))
                    throw "Missing independent controls";
            }
            const auto bytes=DuoState::pack(*this,i,serial,frame,round,flags);
            duoSend("state",i,serial,bytes.data(),static_cast<unsigned>(bytes.size()));
        }
        if (current.next!=updates.size()) throw "Unobserved duo game messages";
        updates.clear(); current.next=0;
        statusOffsets={};
        events.clear(); ambience.events.clear();
        const auto bytes=duoBody(64);
        if (bytes.size()!=64) throw "Missing command pair";
        const unsigned nextMask=DuoCommand::batch(bytes.data(),serial,mask,control);
        for (int i=1;i<=2;++i) if (mask&(1u<<(i-1))) {
            const auto &input=control[i-1];
            if ((input.close==2)!=finished) throw "Duo finish mismatch";
            if (input.side || input.forward) ++changes[i];
        }
        if (!nextMask || finished) {
            if (checking && (!finished || mask!=(both?3u:2u) || round!=13)) throw "Incomplete checked duo session";
            if (scene->kit) for (int i=0;i<2;++i) {
                if (kits[i])
                    kits[i]->reportDuo(*this,departureRounds[i]?departureRounds[i]:round,
                                       finished && (mask&(1u<<i)));
                else std::printf("World kit: seat=%d equipped=0 pickups=0\n",i+1);
            }
            std::printf("Duo: end %u %d %d %d %d\n",serial,int(finished),ctPoints,zombiePoints,
                        int((nextMask&1)!=0)+int((nextMask&2)!=0));
            break;
        }
        if (mask!=nextMask) {
            const int departing=(mask&1 && !(nextMask&1))?1:2;
            const int stayed=3-departing;
            if (checking && (both || departing!=1 || round!=2)) throw "Unexpected checked departure";
            const auto &retained=*slot(stayed).entity;
            const auto old=retained.serial;
            const auto *same=retained.data;
            departureRounds[departing-1]=round;
            leave(departing);
            if (retained.free || retained.serial!=old || retained.data!=same || id!=retained.vars.userId ||
                playerCount(nullptr,nullptr)!=1) throw "Duo owner handoff failed";
            mask=nextMask;
            std::printf("World view: left=%d retained=%d round=%u\n",departing,stayed,round);
        }
    }
    disconnecting=true;
    leave(3);
    for (int i=2;i>=1;--i) if (mask&(1u<<(i-1))) leave(i);
    if (data.currentPlayer || data.secondPlayer) throw "Duo cleanup incomplete";
    std::puts("World view: native players released");
}
