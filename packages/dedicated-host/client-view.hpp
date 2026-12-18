#pragma once
// Client2012, in the same isolated process as one Game2012 map.
// The engine only forwards in-game numeric state and registered callbacks.
struct Camera {
    float eye[3]{}, angles[3]{}, forward[3]{}, right[3]{}, up[3]{};
    float delta=0, time=0;
    int intermission=0, paused=0, spectator=0, onGround=-1, water=0;
    float velocity[3]{}, position[3]{}, height[3]{}, idealPitch=0, look[3]{};
    int health=0;
    float crosshair[3]{}, viewSize=100, recoil[3]{};
    int maxClients=0, entity=1, slot=0, maxEntities=0, demo=0, hardware=1, smoothing=0;
    Game2012::MoveCommand *input=nullptr;
    Game2012::MoveParameters *params=nullptr;
    int viewport[4]{0,0,1280,720}, nextView=0, onlyClientDraw=0;
};
static_assert(offsetof(Camera,look)==0x80 && offsetof(Camera,params)==0xcc &&
              offsetof(Camera,nextView)==0xe0 && sizeof(Camera)==0xe8);
inline void __cdecl notifyCamera(Camera **view) {
    if (!view || !*view) throw "Empty view callback";
}
inline void __cdecl notifyInput(float *dt, Game2012::MoveCommand **move,int *enabled) {
    if (!dt || !move || !*move || !enabled || !*enabled) throw "Empty command callback";
}
inline void __cdecl consoleLine(const char *,...) { ++active->offlineRequests; }
inline void viewServices(ClientServices &engine) {
    auto bind=[&](size_t n,auto fn) { engine.at(n)=reinterpret_cast<void *>(fn); };
    bind(24, &Game2012::angleVectors);
    bind(38,+[]() {return 2;});
    bind(39,+[](int i) -> const char * {return i==1?"1":"";});
    bind(40,&consoleLine);
    bind(55,+[]() {}); // no screen shake messages in this sample
    bind(56,+[](float *,float *,float) {});
    bind(57,+[](const float *pos,int *real) {
        const int result=Game2012::pointContents(pos);
        if (real) *real=result;
        return result;
    });
    bind(169,+[]() { return 0; }); // local, not a spectator feed
    bind(89,+[](const char *) -> void * { return nullptr; }); // overview sprite is optional
    bind(64,+[](int type,const char *path) -> unsigned short {
        if (!path || type!=1) throw "Invalid client event";
        const auto &table=Game2012::Precache::active->events;
        auto it=table.find(Game2012::Precache::canonical(path));
        return it==table.end()?0:static_cast<unsigned short>(it->second);
    });
    bind(74,+[]() { return "maps/bzm_bigtree.bsp"; });
}
using CalcCamera=void (__cdecl *)(Camera *);
using CreateMove=void (__cdecl *)(float,Game2012::MoveCommand *,int);
struct ViewLoop {
    Game2012::GameClient &session=*Game2012::client;
    int seat=1;
    Game2012::Variables &player;
    explicit ViewLoop(int local=1):seat(local),player(session.slot(local).entity->vars) {}
    Game2012::Globals &g=Game2012::world->globals;
    Game2012::MoveCommand cmd{};
    int tick=0;
    unsigned held=0;
    void buttons(unsigned next) {
        static const char *keys[]={"forward","back","moveleft","moveright","jump","duck","attack","reload"};
        for (unsigned i=0;i<8;++i) {
            const unsigned flag=1u<<i;
            if (!((held^next)&flag)) continue;
            const auto it=active->commands.find(std::string((next&flag)?"+":"-")+keys[i]);
            if (it==active->commands.end()) throw "No client input binding";
            it->second();
        }
        held=next;
    }
    float epoch=g.time;
    Game2012::MatchRecord match;
    std::optional<Game2012::DeagleRounds> deagle;
    Game2012::PlayerHud status;
    size_t ammoOffset=0;
    void simulate() {
        g.delta=0.01f;
        g.time=epoch+(++tick)*g.delta;
        Game2012::scene->game.frame();
        Game2012::drainCommands();
        cmd.ms=10;
        Game2012::applyCommand(session.slot(1),cmd);
        g.time=epoch+tick*0.01f;
        if (deagle) {
            status.read(session,ammoOffset);
            deagle->advance(session,match,status,ammoOffset,tick);
        }
        match.inspect(session,tick);
    }
    void warmup(int end) {
        if (!tick) Game2012::physics->prepareMap(*Game2012::assets->find("maps/bzm_bigtree.bsp"));
        while (tick<end) {
            std::copy_n(player.viewAngles,3,cmd.angles);
            simulate();
        }
        if (tick<940) return;
        if (player.fixAngle) {
            std::printf("View: forced orientation %.1f %.1f %.1f\n",player.angles[0],player.angles[1],player.angles[2]);
            std::copy_n(player.angles,3,player.viewAngles);
            player.fixAngle=0;
        }
        std::printf("View: spawned at %.1f %.1f %.1f angles=%.1f %.1f height=%.1f fix=%d maxspeed=%.1f\n",
                    player.origin[0],player.origin[1],player.origin[2],player.viewAngles[0],player.viewAngles[1],
                    player.viewOffset[2],player.fixAngle,player.maxspeed);
    }
    Camera camera(CalcCamera calculate,float dt) {
        Camera view;
        view.entity=seat;
        view.slot=seat-1;
        view.time=g.time;
        view.delta=dt;
        view.onGround=player.ground?0:-1;
        view.water=player.waterLevel;
        view.health=static_cast<int>(player.health);
        view.maxClients=g.maxClients;
        view.maxEntities=g.maxEntities;
        view.input=&cmd;
        view.params=&Game2012::physics->params;
        std::copy_n(player.velocity,3,view.velocity);
        std::copy_n(player.origin,3,view.position);
        std::copy_n(player.viewOffset,3,view.height);
        std::copy_n(player.viewAngles,3,view.look);
        std::copy_n(player.punch,3,view.recoil);
        calculate(&view);
        for (int k=0;k<3;++k) {
            if (!std::isfinite(view.eye[k]) || !std::isfinite(view.angles[k]) ||
                std::abs(view.eye[k]-player.origin[k])>80) throw "Bad camera position";
        }
        return view;
    }
};
inline Scene2012::Bytes readViewAsset(const char *path) {
    Scene2012::Bytes data;
    if (!Game2012::Precache::active->read(path,data)) throw "Scene resource unavailable";
    return data;
}
inline void deliverHud(HudTransfer::Message &m) {
    const auto it=active->messages.find(m.name);
    if (it==active->messages.end()) throw "Missing HUD receiver";
    const int code=it->second(m.name.c_str(),static_cast<int>(m.body.size()),m.body.data());
    // The original HUD reports no active item for both an empty
    // inventory and the death marker (weapon and clip are both -1).
    const bool inactive=m.name=="CurWeapon" && (m.body==std::vector<BYTE>(5,0) ||
        m.body==std::vector<BYTE>{0,255,255,255,255});
    if (code!=1 && !(code==0 && inactive)) throw "Unexpected in-game message result";
}
template<class Update,class Draw> inline void runView(Scene &scene,Sprites &sprites,HudTransfer &hud,
                                HMODULE module,Update update,Draw draw) {
    const auto calculate=resolve<CalcCamera>(module,"V_CalcRefdef");
    const auto create=resolve<CreateMove>(module,"CL_CreateMove");
    ViewLoop loop;
    if (Game2012::scene->kit) {
        if (!active->events.count(Scene2012::PistolEvents::deagleScript)) throw "Missing original Deagle event hook";
        loop.deagle.emplace(loop.session);
    }
    const bool deagle=bool(loop.deagle);
    const int expectedWeapon=deagle?Scene2012::PistolEvents::deagle:Scene2012::PistolEvents::usp;
    const int magazine=deagle?7:12, supply=deagle?70:24;
    if (hud.room.bots!=loop.session.botCount || hud.room.bots<1 || hud.room.bots>11 ||
        (!loop.match.series() && hud.room.bots!=9)) throw "Unexpected playable BOT count";
    const bool nineBots=hud.room.bots==9;
    struct Detach {
        Game2012::GameClient &session;
        ~Detach() { Game2012::physics->onSound=nullptr; Game2012::physics->players=nullptr; session.liveBodies=false; Game2012::services->data.localBattle=false; }
    } detach{loop.session};
    const auto read=readViewAsset;
    Scene2012::Graphics graphics(*Game2012::assets->find("maps/bzm_bigtree.bsp"),read);
    auto &p=loop.player;
    size_t offset=0;
    unsigned packets=0;
    auto &status=loop.status;
    unsigned ammoStage=0;
    std::array<int,3> clipProof{},reserveProof{};
    auto sync=[&]() {
        Game2012::collectHud(loop.session,offset);
        status.read(loop.session,loop.ammoOffset);
        if (status.weapon==expectedWeapon && ammoStage<3) {
            const int clip=magazine-(ammoStage==1), reserve=supply-(ammoStage==2);
            if (status.clip==clip && status.reserve==reserve) {
                clipProof[ammoStage]=status.clip;
                reserveProof[ammoStage++]=status.reserve;
            }
        }
        std::copy_n(p.origin,3,scene.data.origin);
        std::copy_n(p.viewAngles,3,scene.data.angles);
        std::copy_n(p.weapons,8,scene.data.weapons);
        scene.frame(loop.g.time,static_cast<int>(p.health));
        if (!packets) for (auto &m:hud.signOn) { deliverHud(m); ++packets; }
        for (auto &m:hud.frames.back().messages) { deliverHud(m); ++packets; }
        hud.frames.back().messages.clear();
        if (update(&scene.data,loop.g.time)!=1) throw "Player update failed";
    };
    for (int tick:{1,350,940}) {
        loop.warmup(tick);
        sync();
        sprites.beginFrame(0xff000000,loop.g.time);
        if (draw(loop.g.time,0)!=1) throw "Incomplete HUD initialization";
    }
    loop.session.liveBodies=true;
    Game2012::physics->players=Game2012::sweepPlayers;
    Game2012::physics->onSound=Game2012::movementSound;
    Game2012::services->data.localBattle=true;
    Scene2012::Actors actors(graphics,read,deagle);
    Scene2012::Hands hands(graphics,read,deagle);
    Scene2012::Sounds sounds(!hud.checkView,deagle);
    const bool rightHand=active->variables.at("cl_righthand").value.number!=0;
    std::unique_ptr<void,decltype(&CloseHandle)> pacing(
        CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                               TIMER_MODIFY_STATE|SYNCHRONIZE),CloseHandle);
    const auto started=std::chrono::steady_clock::now();
    auto now=[&]() {return std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();};
    unsigned frame=0;
    float look[3]{p.viewAngles[0],p.viewAngles[1],0};
    unsigned actions=0;
    bool jumped=false,turned=false;
    float peak=p.origin[2];
    float initial[3]; std::copy_n(p.origin,3,initial);
    int steps=2;
    auto advance=[&]() {
        loop.simulate();
        if (p.fixAngle) {
            std::copy_n(p.angles,3,look);
            std::copy_n(look,3,loop.cmd.angles);
            p.fixAngle=0;
        }
        std::copy_n(loop.cmd.angles,3,p.viewAngles);
    };
    unsigned reticleFrames=0,ammoFrames=0;
    auto renderScene=[&](float dt,bool tail=false) {
        const auto view=loop.camera(calculate,dt);
        if (!tail && (frame==1 || frame%100==0))
            std::printf("View: frame %u eye=%.1f %.1f %.1f yaw=%.2f pitch=%.2f dt=%.3f\n",
                frame,view.eye[0],view.eye[1],view.eye[2],view.angles[1],view.angles[0],dt);
        sprites.beginFrame(0xff000000,loop.g.time);
        float front[3],right[3],up[3];
        Game2012::angleVectors(view.angles,front,right,up);
        if (hud.checkView && loop.match.series() && loop.match.index>0 &&
            loop.match.rounds[loop.match.index-1].restarted==loop.tick) {
            const auto test=loop.session.hulls.trace(view.eye,view.eye,2);
            if (test.startSolid || test.allSolid) throw "Respawn camera inside map geometry";
        }
        graphics.begin(view.eye,front,right,up,scene.data.fov);
        actors.paint(loop.session);
        hands.paint(scene.viewModel.origin,scene.viewModel.angles,status,loop.match.current().roster[1].zombie,rightHand);
        hands.playCues(sounds);
        sounds.update(view.eye,right);
        sounds.discardPlayed(loop.session,hands.next);
        // All four readers now hold their own state. Never retain earlier
        // rounds in the bounded game-message buffer.
        auto &cursor=loop.match.current().next;
        if (offset!=loop.session.updates.size() || loop.ammoOffset!=offset || actors.next!=offset || cursor!=offset)
            throw "Unconsumed local messages";
        loop.session.updates.clear();
        offset=loop.ammoOffset=actors.next=cursor=0;
        graphics.finish(sprites.scenePixels());
        if (draw(loop.g.time,0)!=1 || !sprites.changedPixels()) throw "Missing HUD frame";
        sprites.drawCrosshair();
        if (!tail) {
            unsigned bars=0;
            bool icon=false;
            for (const auto &drawn:sprites.calls()) {
                if (drawn.slot==11 && drawn.changed && ((drawn.x==640 && drawn.source.right==1) ||
                    (drawn.y==360 && drawn.source.bottom==1))) ++bars;
                if (drawn.changed && drawn.x>=1200 && drawn.source.left==(deagle?24:96) && drawn.source.top==72 &&
                    !std::strcmp(sprites.path(drawn.handle),"sprites/640hud7.spr")) icon=true;
            }
            if (bars>=4) ++reticleFrames;
            if (icon) ++ammoFrames;
        }
    };
    auto captureFrame=[&](unsigned number) {
        std::printf("View: frame=%u\n",number); std::fflush(stdout);
        DWORD n=0;
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),sprites.pixels().data(),1280*720*4,&n,nullptr) ||
            n!=1280*720*4) throw "Cannot send 3D view";
        std::puts("");
    };
    for (;;) {
        ++frame;
        renderScene(.01f*steps);
        Scene2012::InputFrame input{};
        if (hud.interactive) {
            using Header=Scene2012::FrameHeader;
            const auto state=loop.match.finished()?Header::finished:
                loop.match.current().scored?(loop.match.humansWon()?Header::humansWin:Header::zombiesWin):
                loop.match.current().roster[1].zombie?Header::infected:Header::human;
            const Header header{0x57454956,frame,state,loop.match.index+1};
            const auto send=[](const void *data,DWORD size) {
                DWORD wrote=0;
                if (!WriteFile(GetStdHandle(STD_ERROR_HANDLE),data,size,&wrote,nullptr) || wrote!=size)
                    throw "Cannot display map";
            };
            send(&header,sizeof(header));
            send(sprites.pixels().data(),Scene2012::FrameHeader::pixelBytes);
            Scene2012::FrameReply reply{};
            DWORD n=0;
            if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE),&reply,sizeof(reply),&n,nullptr) ||
                n!=sizeof(reply) || !reply.valid(frame)) throw "Bad view input";
            if (reply.close) break;
            input=reply.input;
            // Keep a 10 ms server clock, independently of rendering latency.
            const int elapsed=loop.tick-940;
            const double left=(elapsed+2)*.01-now();
            if (!hud.checkView) {
                if (left>.0001) {
                    LARGE_INTEGER delay{};
                    delay.QuadPart=-static_cast<LONGLONG>(left*1e7);
                    if (pacing && SetWaitableTimer(pacing.get(),&delay,0,nullptr,nullptr,FALSE))
                        WaitForSingleObject(pacing.get(),30);
                    else std::this_thread::sleep_for(std::chrono::duration<double>(left));
                }
                steps=std::clamp(static_cast<int>(now()*100.)-elapsed,1,10);
            }
        } else {
            if (frame==1 || frame==28 || frame==68 || frame==100 || frame==200) captureFrame(frame);
            if (frame==200) break;
            if (frame<30) {input.buttons=1;input.dx=-40;}
            if (frame==12) input.buttons|=16;
            if (frame==35) input.buttons=64;
            if (frame==55) input.buttons=128;
            if (frame>60 && frame<110) {input.buttons=8;input.dx=46;}
            if (frame>115 && frame<180) input.buttons=1;
        }
        loop.buttons(input.buttons);
        input.look(look);
        std::copy_n(look,3,scene.data.angles);
        create(steps*.01f,&loop.cmd,1);
        if (loop.cmd.rest[0]) throw "Unexpected client impulse";
        for (int k=0;k<3;++k) if (!std::isfinite(loop.cmd.angles[k])) throw "Invalid input angle";
        actions|=loop.cmd.buttons;
        for (int i=0;i<steps && !loop.match.finished();++i) advance();
        if ((input.buttons&16) && p.velocity[2]>0) jumped=true;
        if (std::abs(std::remainder(p.viewAngles[1]-270.f,360.f))>10) turned=true;
        peak=(std::max)(peak,p.origin[2]);
        sync();
    }
    loop.buttons(0);
    std::printf("View: native HUD reticle=%u ammoIcon=%u\n",reticleFrames,ammoFrames);
    const unsigned shots=hands.fired;
    const float distance=std::hypot(initial[0]-p.origin[0],initial[1]-p.origin[1]);
    std::printf("View: frames=%u seconds=%.3f packets=%u maxBots=%u unsupported=%u steps=%d moved=%.2f jump=%.2f turn=%d shots=%u buttons=%x\n",
        frame,now(),packets,actors.displayed,actors.unsupported,loop.tick-940,distance,peak-initial[2],turned,shots,actions);
    std::printf("View: ammo stages=%u weapon=%d clip=%d reserve=%d\n",ammoStage,status.weapon,status.clip,status.reserve);
    if (hud.checkView && (reticleFrames!=frame || ammoFrames!=frame || ammoStage!=3 || status.weapon!=expectedWeapon ||
        status.clip!=magazine || status.reserve!=supply-1 || frame!=200 || !turned || !jumped || shots!=1 || !(actions&8192) ||
        distance<30 || peak-initial[2]<20 || actors.displayed!=static_cast<unsigned>(hud.room.bots) || actors.unsupported))
        throw "Unconfirmed game controls";
    if (deagle && hud.checkView) {
        if (hands.deagleFired!=1) throw "Missing native Deagle shot event";
        std::printf("Kit: fire weapon=%d shots=%u clip=%d/%d/%d reserve=%d/%d/%d\n",status.weapon,hands.deagleFired,
            clipProof[0],clipProof[1],clipProof[2],reserveProof[0],reserveProof[1],reserveProof[2]);
    }
    if (hud.checkView) {
        // Advance the same server clock, still sending all actual messages
        // to the client. Check that a respawned player can turn again.
        loop.cmd={};
        std::copy_n(p.viewAngles,3,loop.cmd.angles);
        float respawnYaw=0;
        bool turnedAgain=false;
        while (loop.tick<(loop.match.series()?183000:14500) && !loop.match.finished()) {
            if (loop.match.index==1) {
                const int elapsed=loop.tick-loop.match.rounds[0].restarted;
                if (!elapsed) respawnYaw=p.viewAngles[1];
                if (elapsed<60 && !(elapsed%2)) {
                    Scene2012::InputFrame turn{0,46,0};
                    turn.look(look);
                    std::copy_n(look,3,scene.data.angles);
                    create(.02f,&loop.cmd,1);
                }
                if (elapsed==60) turnedAgain=std::abs(std::remainder(p.viewAngles[1]-respawnYaw,360.f))>80;
            }
            const unsigned current=loop.match.index;
            advance();
            const auto &record=loop.match.current();
            const bool change=loop.match.index!=current || record.selected==loop.tick ||
                record.scored==loop.tick || record.localInfection==loop.tick;
            if (loop.tick%10==0 || change || loop.match.finished()) {
                sync();
                // Sample later rounds at one-second intervals as well as key
                // transitions. All HUD messages still reach the native client.
                if ((loop.tick>=2900 && (!current || loop.tick%100==0) && !loop.match.finished()) ||
                    (loop.match.series() && (change || loop.match.finished()))) {
                    renderScene(.1f,true);
                    if (!hud.interactive && (loop.tick==3070 || loop.tick==3140 || loop.tick==3550 ||
                        loop.tick==5200)) {
                        const auto &first=loop.match.rounds.front();
                        if (!first.mother || (loop.tick<3550 && first.localInfection) ||
                            (loop.tick==3550 && (!first.localInfection || p.dead)) ||
                            (loop.tick==5200 && (!first.scored || first.z!=1)))
                            throw "Unexpected state at fixed scene capture";
                        captureFrame(loop.tick);
                    }
                }
            }
        }
        if (loop.match.series() && !turnedAgain) throw "Missing view input after respawn";
    }
    std::printf("View: hands gun=%u claws=%u fired=%u reloaded=%u zombieDraws=%u/%u missing=%u\n",
        hands.gunDraws,hands.clawDraws,hands.fired,hands.reloaded,actors.motherDraws,actors.childDraws,actors.missingClips);
    // The local player can be the mother. In a two-player match the
    // other player may survive, so no secondary zombie is guaranteed.
    if (hud.checkView && (!hands.gunDraws || hands.fired!=1 || hands.reloaded!=1 ||
        (!actors.motherDraws && !hands.clawDraws) ||
        (nineBots && (!hands.clawDraws || !actors.motherDraws || !actors.childDraws)) ||
        actors.missingClips || actors.unsupported))
        throw "Missing first-person or infected animation";
    if (deagle) {
        if (hud.checkView && (!hands.deagleDraws || hands.deagleReloaded!=1)) throw "Missing Deagle model or reload pose";
        sounds.report(hud.checkView,nineBots,true);
        loop.deagle->report(loop.session,loop.match);
    } else sounds.report(hud.checkView,nineBots);
    loop.match.report(loop.session,hud.checkView);
    std::printf("View: body traces=%u contacts=%u movement=%u\n",
        loop.session.bodyTraces,loop.session.bodyHits,loop.session.moveContacts);
    std::puts("View: stopped");
}
