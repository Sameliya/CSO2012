#pragma once
// Client2012. This process renders exactly one seat. Only the world process
// may run a game tick, decide a hit or advance the round.
inline Scene2012::FrameReply showDuoFrame(const Scene2012::FrameHeader &header,Sprites &sprites) {
    const auto send=[](const void *p,DWORD size) {
        DWORD n=0;
        if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE),p,size,&n,nullptr) || n!=size)
            throw "Cannot display duo frame";
    };
    send(&header,sizeof(header));
    send(sprites.pixels().data(),Scene2012::FrameHeader::pixelBytes);
    Scene2012::FrameReply reply{};
    duoRead(&reply,sizeof(reply));
    if (!reply.valid(header.serial)) throw "Invalid duo window input";
    return reply;
}
template<class Update,class Draw> inline void runDuoView(Scene &scene,Sprites &sprites,HudTransfer &hud,
                                HMODULE module,Update update,Draw draw) {
    using Header=Scene2012::FrameHeader;
    const int seat=static_cast<int>(hud.viewer);
    if (!hud.interactive || seat<1 || seat>2 || scene.player.index!=seat) throw "Invalid duo seat";
    const auto calculate=resolve<CalcCamera>(module,"V_CalcRefdef");
    const auto create=resolve<CreateMove>(module,"CL_CreateMove");
    ViewLoop loop(seat);
    auto &game=loop.session;
    auto &p=loop.player;
    game.events.clear();
    Game2012::ambience.events.clear();
    const auto &mode=Game2012::scene->duo;
    const int peer=3-seat;
    const bool deagle=(mode.kitMask & (1u<<(seat-1)))!=0;
    const bool peerDeagle=(mode.kitMask & (1u<<(peer-1)))!=0;
    const bool checking=hud.checkView || mode.probe;
    const int pistol=deagle?Scene2012::PistolEvents::deagle:Scene2012::PistolEvents::usp;
    const int magazine=deagle?7:12, supply=deagle?70:24;
    Scene2012::Graphics graphics(*Game2012::assets->find("maps/bzm_bigtree.bsp"),readViewAsset);
    Scene2012::Actors actors(graphics,readViewAsset,peerDeagle);
    Scene2012::Hands hands(graphics,readViewAsset,deagle);
    Scene2012::Sounds sounds(!checking,mode.kitMask!=0);
    Scene2012::NetworkAim aim;
    Game2012::PlayerHud status;
    const bool rightHand=active->variables.at("cl_righthand").value.number!=0;
    unsigned frame=0,tick=0,round=0,flags=0,ammoStage=0,ammoIcons=0;
    bool retainedInput=false,peerGone=false;
    const bool both=mode.both;
    for (unsigned serial=1;;++serial) {
        const auto previous=tick;
        const auto lastRound=round;
        const auto body=duoBody(DuoMode::maxBody,mode.probe);
        if (mode.probe && body.empty()) break;
        Game2012::DuoState::unpack(game,body,seat,serial,tick,round,flags);
        if (tick<=previous || (serial==1 && tick!=1) || (serial==2 && tick!=350) ||
            (serial==3 && tick!=940) || round<lastRound || round>lastRound+1 ||
            (serial<=3 && (round!=1 || flags)) || ((flags&8) && round!=13))
            throw "Invalid duo time progression";
        // The same predicted orientation feeds the camera, the HUD and the
        // next mouse delta. Never include camera recoil in a sent direction.
        const bool alive=!p.dead && p.health>0;
        if (mode.network) aim.apply(p.viewAngles,round,alive,p.fixAngle!=0);
        for (int i=1;i<=3;++i) scene.setPresent(i,!game.slots[i].entity->free);
        const bool left=game.slots[peer].entity->free!=0;
        if (peerGone && !left) throw "Unexpected player re-entry";
        const bool justLeft=left && !peerGone;
        peerGone=left;
        size_t offset=0,ammoOffset=0;
        Game2012::collectHud(game,offset,seat);
        status.read(game,ammoOffset,seat);
        std::copy_n(p.origin,3,scene.data.origin);
        std::copy_n(p.viewAngles,3,scene.data.angles);
        std::copy_n(p.weapons,8,scene.data.weapons);
        scene.frame(loop.g.time,static_cast<int>(p.health));
        if (serial==1) for (auto &m:hud.signOn) deliverHud(m);
        for (auto &m:hud.frames.back().messages) deliverHud(m);
        if (update(&scene.data,loop.g.time)!=1) throw "Duo player update failed";
        sprites.beginFrame(0xff000000,loop.g.time);
        DuoCommand command{};
        command.seat=seat;
        command.serial=serial;
        actors.next=0;
        if (serial<3) {
            // Preserve the remote weapon selection across pre-spawn messages.
            actors.readWeapons(game);
            if (draw(loop.g.time,0)!=1) throw "Incomplete duo HUD initialization";
        } else {
            const float dt=(std::min)(.1f,.01f*(tick-previous));
            const auto view=loop.camera(calculate,dt);
            float front[3],right[3],up[3];
            Game2012::angleVectors(view.angles,front,right,up);
            graphics.begin(view.eye,front,right,up,scene.data.fov);
            actors.paint(game,seat);
            hands.paint(scene.viewModel.origin,scene.viewModel.angles,status,(flags&1)!=0,rightHand,seat);
            hands.playCues(sounds);
            sounds.update(view.eye,right,seat);
            sounds.discardPlayed(game,hands.next);
            graphics.finish(sprites.scenePixels());
            if (draw(loop.g.time,0)!=1 || !sprites.changedPixels()) throw "Missing duo HUD frame";
            sprites.drawCrosshair();
            const auto state=(flags&8)?Header::finished:(flags&2)?((flags&4)?Header::humansWin:Header::zombiesWin):
                (flags&1)?Header::infected:Header::human;
            const auto reply=showDuoFrame({0x57454956,++frame,state,round},sprites);
            if (status.weapon==pistol && ammoStage<3) {
                const int clip=magazine-(ammoStage==1),reserve=supply-(ammoStage==2);
                if (status.clip==clip && status.reserve==reserve) {
                    ++ammoStage;
                    if (checking && mode.kitMask)
                        std::printf("Seat kit: seat=%d mask=%u frame=%u weapon=%d clip=%d reserve=%d\n",
                            seat,mode.kitMask,frame,status.weapon,status.clip,status.reserve);
                }
            }
            if (checking && (frame==1 || justLeft)) {
                int t=-1,c=-1;
                for (const auto &call:sprites.calls()) {
                    if (call.slot!=7 || !call.changed || call.y!=32 || call.source.top ||
                        _stricmp(sprites.path(call.handle),"sprites/Scoreboard_Text.spr")) continue;
                    if (call.x==582) t=(call.source.left-130)/10;
                    if (call.x==698) c=(call.source.left-130)/10;
                }
                std::printf("Seat: %d frame=%u departing=%d ct=%d t=%d\n",seat,frame,int(justLeft),c,t);
                if (hud.checkView && (t!=0 || c!=(justLeft?2:3))) throw "Duo scoreboard disagrees with roster";
            }
            if (checking && frame<=200) {
                const int ammoSprite=deagle?24:96;
                for (const auto &call:sprites.calls()) if (call.changed && call.x>=1200 &&
                    call.source.left==ammoSprite && call.source.top==72 &&
                    !std::strcmp(sprites.path(call.handle),"sprites/640hud7.spr")) {
                    ++ammoIcons;
                    break;
                }
                if (hud.checkView && frame==40 && (status.weapon!=pistol ||
                    status.clip!=magazine-(seat==1) || status.reserve!=supply))
                    throw "Crossed duo ammunition";
            }
            if ((checking && (frame==1 || frame==40 || frame==50 || frame==200)) ||
                (mode.probe && (frame==25 || frame==300 || frame==359 || justLeft)))
                std::printf("Seat: %d frame=%u eye=%.1f %.1f %.1f yaw=%.2f clip=%d reserve=%d\n",
                    seat,frame,view.eye[0],view.eye[1],view.eye[2],view.angles[1],status.clip,status.reserve);
            if (state==Header::finished) command.close=2;
            else if (reply.close) command.close=1;
            else {
                loop.buttons(reply.input.buttons);
                float look[3]{p.viewAngles[0],p.viewAngles[1],0};
                reply.input.look(look);
                std::copy_n(look,3,scene.data.angles);
                create(dt,&loop.cmd,1);
                if (loop.cmd.rest[0]) throw "Unexpected duo impulse";
                command.buttons=loop.cmd.buttons;
                command.pitch=loop.cmd.angles[0];
                command.yaw=loop.cmd.angles[1];
                command.forward=loop.cmd.forward;
                command.side=loop.cmd.side;
                if (peerGone && command.forward) retainedInput=true;
            }
        }
        if (!command.valid(seat,serial)) throw "Invalid duo command from client";
        Game2012::duoSend("command",seat,serial,reinterpret_cast<const BYTE *>(&command),sizeof(command));
        if (command.close) break;
        if (mode.network && serial>=3) aim.sent(round,alive,command.pitch,command.yaw);
    }
    loop.buttons(0);
    std::printf("Seat: %d frames=%u round=%u ammo=%u icons=%u shots=%u reload=%u actors=%u retained=%d\n",
                seat,frame,round,ammoStage,ammoIcons,hands.fired,hands.reloaded,actors.displayed,int(retainedInput));
    if (checking && mode.kitMask) {
        const unsigned remoteModels=actors.pistolDraws(peer,peerDeagle);
        const unsigned localAudio=sounds.shotSamples(seat,deagle), remoteAudio=sounds.shotSamples(peer,peerDeagle);
        std::printf("Seat kit: seat=%d mask=%u weapon=%d ammo=%u icons=%u hands=%u remoteModels=%u "
                    "shots=%u reload=%u localAudio=%u remoteAudio=%u reloadAudio=%u\n",
            seat,mode.kitMask,pistol,ammoStage,ammoIcons,deagle?hands.deagleDraws:hands.gunDraws,remoteModels,
            hands.fired,hands.reloaded,localAudio,remoteAudio,sounds.reloadSamples());
        if (hud.checkView && (!remoteModels || localAudio!=1 || remoteAudio!=1 ||
            sounds.shotSamples(seat,!deagle) || sounds.shotSamples(peer,!peerDeagle) ||
            (deagle && (!hands.deagleDraws || hands.deagleFired!=1 || hands.deagleReloaded!=1))))
            throw "Incomplete duo pistol presentation";
    }
    sounds.report(hud.checkView,false,deagle);
    if (hud.checkView && (frame<200 || ammoStage!=3 || ammoIcons!=200 || hands.fired!=1 ||
        !hands.reloaded || actors.displayed!=2 || actors.unsupported || actors.missingClips ||
        (both ? peerGone || round!=13 || !(flags&8) :
            seat==1 ? round!=2 || peerGone : round!=13 || !retainedInput || !(flags&8))))
        throw "Incomplete duo presentation";
}
