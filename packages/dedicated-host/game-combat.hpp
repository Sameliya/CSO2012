#pragma once
// Observe one round at a time. Only the 2012 module can assign
// teams, change health, generate a kill message or award the score.
struct CombatRecord {
    struct Participant {
        int health=0;
        bool zombie=false;
        int source=0, attackTick=0;
    };
    std::array<Participant,17> roster{};
    size_t next=0;
    int mother=0, selected=0, firstInfection=0, localInfection=0, spread=0;
    int damage=0, damageMessages=0, firstHealth=0, afterHealth=0;
    int scored=0, ct=-1, z=-1, reset=0, restarted=0;
    void inspect(GameClient &session,int tick,int priorCT,int priorT,int observer=1) {
        if (!session.liveBodies || restarted) { next=session.updates.size(); return; }
        const int count=session.lastSlot();
        for (;next<session.updates.size();++next) {
            const auto &m=session.updates[next];
            const auto &data=m.bytes;
            if (!scored && m.target>=1 && m.target<=count && (m.dest==1 || m.dest==8)) {
                auto &player=roster.at(m.target);
                if (m.name=="Health" && data.size()==2) {
                    const int hp=data[0]+256*data[1];
                    if (player.zombie && hp<player.health && hp>0) {
                        if (!damage) { firstHealth=player.health; afterHealth=hp; }
                        ++damage;
                    }
                    player.health=hp;
                }
                if (m.target==observer && m.name=="Damage" && data.size()==6) ++damageMessages;
            }
            if (!scored && !m.target && m.name=="DeathMsg" && data.size()>=4 && data[0] &&
                data[0]<=count && data[1] && data[1]<=count && data[3]==29 && roster.at(data[0]).zombie) {
                auto &target=roster.at(data[1]);
                target.source=data[0];
                target.attackTick=tick;
            }
            if (!m.target && m.dest==2 && m.name=="TeamInfo" && data.size()==3 && !data[2] &&
                data[0] && data[0]<=count) {
                const int slot=data[0];
                auto &target=roster.at(slot);
                if (data[1]=='T' && !target.zombie) {
                    if (!mother) { mother=slot; selected=tick; }
                    else if (target.source && target.attackTick==tick) {
                        if (!spread) firstInfection=tick;
                        if (slot==observer) localInfection=tick;
                        ++spread;
                    }
                    target.zombie=true;
                    const auto &e=*session.slot(slot).entity;
                    if (privateField<int>(e,0xfc)!=1 || !privateField<unsigned char>(e,0xfa8))
                        throw "Team announcement differs from infected player state";
                } else if (data[1]=='C') target=Participant{};
            }
            if (m.name=="TeamScore" && !m.target && m.dest==2 && data.size()==4 && !data[1]) {
                if (data[0]!='C' && data[0]!='T') throw "Unexpected scoring team";
                auto &points=data[0]=='C'?ct:z;
                if (points>=0) throw "Duplicate team score in round";
                points=data[2]+data[3]*256;
                if (ct>=0 && z>=0 && !scored) {
                    if (!mother || selected<=0 || selected>=tick || ct<priorCT || z<priorT || ct+z!=priorCT+priorT+1 ||
                        static_cast<unsigned>(ct+z)!=session.teamResults ||
                        ct!=session.ctPoints || z!=session.zombiePoints || session.winningSide!=(ct>priorCT?2:1)) throw "Team score and in-game results disagree";
                    scored=tick;
                }
            }
            if (scored && m.target==observer && m.dest==1) {
                if (m.name=="ResetHUD") reset=tick;
                if (reset && m.name=="RoundTime" && data.size()==2 && data[0]==120 && !data[1]) restarted=tick;
            }
        }
    }
    static void verifyRestart(GameClient &session) {
        for (int i=1;i<=session.botCount+1;++i) {
            const auto &e=*session.slot(i).entity;
            if (e.free || e.vars.dead || e.vars.health<=0 || privateField<int>(e,0xfc)!=2 ||
                privateField<unsigned char>(e,0xfa8)) throw "Incomplete human team reset";
        }
    }
    void report(GameClient &session,bool check) const {
        std::printf("View: combat mother=%d selected=%d damage=%d hp=%d/%d spread=%d first=%d local=%d damageMessages=%d\n",
                    mother,selected,damage,firstHealth,afterHealth,spread,firstInfection,localInfection,damageMessages);
        std::printf("View: round CT=%d T=%d scored=%d reset=%d restarted=%d\n",ct,z,scored,reset,restarted);
        if (!check) return;
        if (mother<1 || mother>session.botCount+1 || selected<=0 || scored<=selected ||
            reset<=scored || restarted<=reset || (spread && (firstInfection<=selected || firstInfection>scored)))
            throw "Unconfirmed local round";
        // A human timeout is a valid outcome. Only the nine-bot fixture
        // guarantees both damage and an infection in the opening round.
        if (session.botCount!=9) {
            std::puts("View: score and restart verified");
            return;
        }
        if (!session.bodyHits || !session.moveContacts || !damage || firstHealth<=afterHealth ||
            !spread || !session.pointNotices) throw "Unconfirmed local combat round";
        std::puts("View: damage, infection, score and restart verified");
    }
};

// A seat stays in the same map until the original rules emit the end
// statistics. The quick view still stops at its first confirmed restart.
struct MatchRecord {
    std::array<CombatRecord,13> rounds{};
    unsigned index=0;
    int ended=0;
    CombatRecord &current() { return rounds.at(index); }
    bool series() const { return scene->hud->localCharacter!=0; }
    bool finished() const { return ended || (!series() && rounds[0].restarted); }
    bool humansWon() const { return rounds.at(index).ct>(index?rounds[index-1].ct:0); }
    void inspect(GameClient &session,int tick) {
        auto &r=current();
        const auto *prior=index?&rounds[index-1]:nullptr;
        r.inspect(session,tick,prior?prior->ct:0,prior?prior->z:0);
        if (session.summaries) {
            if (!series() || session.summaries!=1 || !r.scored || tick<=r.scored ||
                session.teamResults!=rounds.size() || r.reset || r.restarted)
                throw "Unexpected original match end";
            ended=tick;
        }
        if (r.restarted==tick) {
            if (!r.reset || r.reset<=r.scored || r.restarted<=r.reset) throw "Invalid restart sequence";
            if (scene->hud->checkView) CombatRecord::verifyRestart(session);
            if (series()) {
                if (index+1>=rounds.size()) throw "Too many local rounds";
                ++index;
                current().next=r.next;
            }
        }
    }
    void report(GameClient &session,bool check) const {
        rounds.front().report(session,check);
        if (!series()) return;
        if (session.teamResults!=index+unsigned(rounds.at(index).scored!=0) ||
            (check && (!ended || session.teamResults!=rounds.size() || index+1!=rounds.size())))
            throw "Incomplete local match";
        for (unsigned i=0;i<session.teamResults;++i) {
            const auto &r=rounds.at(i);
            std::printf("View: point round=%u CT=%d T=%d selected=%d scored=%d reset=%d restarted=%d\n",
                        i+1,r.ct,r.z,r.selected,r.scored,r.reset,r.restarted);
        }
        std::printf("View: match rounds=%u CT=%d T=%d restarts=%u ended=%d\n",
                    session.teamResults,session.ctPoints,session.zombiePoints,index,ended);
    }
};
