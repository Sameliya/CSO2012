#pragma once
// Two scripted human seats in one supervised 2012 map. There is no network,
// window or settlement path for this test. Both use the normal DLL callbacks.
inline void GameClient::verifyPair(const Game &game) {
    auto &data=services->data;
    auto &g=world->globals;
    if (scene->botLimit!=1 || scene->hud || g.maxClients!=12) throw "Unexpected pair fixture";
    data.currentPlayer=WorldManager<1001>::get();
    data.secondPlayer=WorldManager<1002>::get();
    PairFlow flow;
    if (scene->pairRoom) flow.receive("Pair: identities");
    if (scene->duo.world) {
        std::puts("Duo: identities");
        const auto bytes=duoBody(8);
        if (bytes.size()!=8 || !DuoMode::ids(bytes.data())) throw "Invalid private room seats";
        flow.owner=DuoMode::word(bytes.data());
        flow.guest=DuoMode::word(bytes.data()+4);
    }
    const int owner=flow.owner ? static_cast<int>(flow.owner) : id;
    data.playerId=id=owner;
    data.secondId=flow.guest ? static_cast<int>(flow.guest) : 3102;
    pending={data.playerId,data.secondId};
    liveBodies=data.localBattle=true;
    for (int i=1;i<=2;++i) {
        auto &e=*entityAt(i);
        auto &s=slots[i];
        s.init(e,i==1?"FirstGuest":"SecondGuest",false);
        e.vars.userId=i==1 ? id : data.secondId;
        char reject[256]{};
        if (game.connect(&e,s.name,"127.0.0.1",reject)!=1) throw "Pair connection refused";
        world->constructing=&e;
        world->expected=0x176c;
        game.putInServer(&e);
        world->constructing=nullptr;
        if (!e.data || privateField<Variables *>(e,4)!=&e.vars || pending.count(e.vars.userId) ||
            building.id || e.vars.dead!=2 || e.vars.solid || actor(&e).bot)
            throw "Incomplete player entry";
        if (scene->duo.world) std::printf("Pair: entered slot=%d pending=%zu\n",i,pending.size());
        else std::printf("Pair: entered slot=%d id=%d pending=%zu\n",i,e.vars.userId,pending.size());
    }
    for (int step=0;step<3;++step) {
        g.time+=g.delta;
        for (int i=1;i<=2;++i) {
            auto &e=*slot(i).entity;
            if (step==2) {
                command={"joinclass","1"};
                args="1";
                game.clientCommand(&e);
                args.clear();
                command.clear();
            }
            game.beforeThink(&e);
            std::printf("Pair: step=%d slot=%d state=%d team=%d class=%d\n",step,i,
                privateField<int>(e,0x260),privateField<int>(e,0xfc),i==1?data.chosenClass:data.secondClass);
        }
    }
    if (!pending.empty() || data.chosenClass!=49 || data.secondClass!=49 || botCount!=1 ||
        assignedTeam!=2 || secondTeam!=2 || spawnReports.size()!=4) throw "Unexpected pair class or team";
    world->constructing=nullptr;
    game.beforeThink(slot(3).entity);
    for (int i=1;i<=3;++i) validateSpawn(i);
    ++scene->spawnedBots;
    physics->prepareMap(*assets->find("maps/bzm_bigtree.bsp"));
    physics->players=sweepPlayers;
    struct Release {
        ~Release() { physics->players=nullptr; services->data.localBattle=false; }
    } release;
    if (scene->duo.world) return runDuo(game);
    const float start=g.time;
    auto tick=[&](int frame,int first) {
        g.delta=0.01f;
        g.time=start+frame*g.delta;
        scene->game.frame();
        drainCommands();
        for (int i=first;i<=2;++i) {
            auto &s=slot(i);
            MoveCommand cmd{};
            cmd.ms=10;
            if (i==1) cmd.forward=120;
            else cmd.side=frame>1200 && (frame/125)%2==0 ? -150.f : 130.f;
            std::copy_n(s.entity->vars.viewAngles,3,cmd.angles);
            if (frame==1100+10*i || (frame==1650 && i==2)) cmd.buttons=1;
            g.time=start+(frame-1)*0.01f;
            applyCommand(s,cmd);
        }
        g.time=start+frame*0.01f;
        if (activeSlot || building.id || physics->errors || !scene->pending.empty()) {
            std::printf("Pair: input failure frame=%d slot=%d writing=%d movement=%u pending=%zu\n",
                frame,activeSlot,building.id,static_cast<unsigned>(physics->errors),scene->pending.size());
            throw "Pair command failed";
        }
    };
    auto leave=[&](int i) {
        auto &e=*slot(i).entity;
        game.disconnect(&e);
        if (e.data) freeSlotData(&e);
        if (e.data || !world->storage.at(i).empty()) throw "Retained pair player";
        world->constructing=nullptr;
        e.free=1;
        ++e.serial;
    };
    for (int frame=1;frame<=1200;++frame) tick(frame,1);
    for (int i=1;i<=2;++i) {
        const auto &s=slot(i);
        std::printf("Pair: slot=%d steps=%u horizontal=%.3f\n",i,s.steps,s.distance);
        if (s.bot || s.commands || s.steps!=1200 || !std::isfinite(s.distance) || s.distance<1)
            throw "Missing pair movement";
    }
    unsigned shots[3]{};
    for (const auto &event:events) {
        if (event.event==Precache::active->events.at("events/usp.sc") && event.source>=1 && event.source<=2)
            ++shots[event.source];
    }
    if (shots[1]!=1 || shots[2]!=1 || !slot(3).bot || !slot(3).commands)
        throw "Unexpected pair weapon or BOT input";
    std::printf("Pair: shots slot1=%u slot2=%u\n",shots[1],shots[2]);
    CombatRecord firstRound;
    int frame=1200;
    firstRound.next=updates.size();
    for (;frame<15000 && !firstRound.restarted;) {
        tick(++frame,1);
        firstRound.inspect(*this,frame,0,0,2);
    }
    std::printf("Pair: first mother=%d selected=%d CT=%d T=%d score=%d reset=%d restart=%d summaries=%u\n",
        firstRound.mother,firstRound.selected,firstRound.ct,firstRound.z,firstRound.scored,firstRound.reset,
        firstRound.restarted,summaries);
    if (!firstRound.restarted || teamResults!=1 || firstRound.mother!=3 ||
        firstRound.reset<=firstRound.scored || firstRound.restarted<=firstRound.reset || summaries) throw "Pair did not reach a second round";
    for (int i=1;i<=3;++i) {
        const auto &e=*slot(i).entity;
        if (e.free || e.vars.dead || e.vars.health<=0 || privateField<int>(e,0xfc)!=2 ||
            privateField<unsigned char>(e,0xfa8)) throw "Invalid pair first restart";
    }
    const int departure=frame;
    auto &second=slot(2);
    auto *same=second.entity->data;
    const auto distance=second.distance;
    const auto serial=second.entity->serial;
    const auto humanStart=second.steps;
    const auto botStart=slot(3).steps;
    if (scene->pairRoom) flow.receive("Pair: departure requested");
    leave(1);
    data.currentPlayer=nullptr;
    data.playerId=0;
    id=data.secondId;
    std::puts("Pair: owner removed");
    for (int next=departure+1;next<=departure+600;++next) tick(next,2);
    if (data.player(owner) || !data.player(id) || playerCount(nullptr,nullptr)!=1 ||
        second.entity->data!=same || second.entity->serial!=serial || second.entity->vars.userId!=id ||
        second.steps!=humanStart+600 || second.distance<=distance+1 || botCount!=1) throw "Lost remaining player";
    std::printf("Pair: stayed slot=2 id=%d steps=%u extra=%.3f\n",id,second.steps,second.distance-distance);
    if (teamResults!=1 || summaries || firstRound.ct!=ctPoints || firstRound.z!=zombiePoints ||
        !slots[1].entity->free || localPlayer(nullptr,nullptr)!=data.secondPlayer ||
        playerByOrder(nullptr,nullptr,0)!=data.secondPlayer) throw "Pair handoff lost the room";
    unsigned restarts=1;
    int prevCT=firstRound.ct, prevT=firstRound.z;
    frame=departure+600;
    size_t nextMessage=firstRound.next;
    while (teamResults<13) {
        CombatRecord current;
        current.next=nextMessage;
        const int limit=frame+15500;
        for (;frame<limit && !current.restarted && !summaries;) {
            tick(++frame,2);
            current.inspect(*this,frame,prevCT,prevT,2);
            if (current.next==updates.size()) {
                current.next=0;
                updates.clear();
            }
            events.clear();
            ambience.events.clear();
        }
        std::printf("Pair: round=%u mother=%d selected=%d CT=%d T=%d score=%d reset=%d restart=%d end=%u\n",
            teamResults,current.mother,current.selected,current.ct,current.z,current.scored,current.reset,
            current.restarted,summaries);
        if (!current.scored || !current.mother || current.mother==1 || current.selected<=departure ||
            teamResults!=restarts+1 || current.scored>=frame || second.entity->data!=same ||
            second.entity->serial!=serial || second.entity->vars.userId!=id || !slots[1].entity->free)
            throw "Unexpected continuation after owner exit";
        if (current.restarted) {
            if (second.entity->vars.dead || second.entity->vars.health<=0 || privateField<int>(*second.entity,0xfc)!=2 ||
                privateField<unsigned char>(*second.entity,0xfa8)) throw "Remaining player did not respawn";
            if (summaries || current.reset<=current.scored || current.restarted<=current.reset)
                throw "Pair restart out of sequence";
            ++restarts;
        } else if (summaries!=1 || teamResults!=13 || current.reset) throw "Missing pair end";
        prevCT=current.ct;
        prevT=current.z;
        nextMessage=current.next;
    }
    std::printf("Pair: after exit remaining=%u ai=%u contacts=%u bodyHits=%u points=%u\n",
        second.steps-humanStart,slot(3).steps-botStart,moveContacts,bodyHits,pointNotices);
    if (restarts!=12 || ctPoints+zombiePoints!=13 || summaries!=1 ||
        !slot(3).bot || slot(3).steps<=botStart || second.steps<=humanStart || second.commands)
        throw "Incomplete pair final score";
    std::printf("Pair: finished id=%d rounds=%u restarts=%u CT=%d T=%d end=%u\n",
        id,teamResults,restarts,ctPoints,zombiePoints,summaries);
    disconnecting=true;
    leave(3);
    leave(2);
    data.secondPlayer=nullptr;
    data.secondId=id=0;
    std::puts("Pair: native disconnect complete");
}
