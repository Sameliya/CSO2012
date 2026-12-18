#pragma once
// Equip once per native human round using the authenticated seat inventory.
class DeagleRounds {
    DeagleKit &kit=*scene->kit;
    const int seat, character;
    const unsigned entrySpawns;
    const int ammo;
    int opening=0, requestedAt=0;
    unsigned requested=0, equipped=0, priorLoadouts=0, priorAmmo=0;
    bool ammoOrdered=false;
    struct Armed { int tick=0, weapon=0, clip=0, reserve=0; } armed;

    static int checkSignOn(const DeagleKit &kit) {
        const auto &record=scene->messages.weapons.at(kit.battle);
        if (record!=std::array<unsigned char,4>{9,255,26,0} ||
            scene->messages.byIndex.at(record[0])!=kit.weapon->primary->name)
            throw "Original Deagle sign-on differs";
        if (!scene->duo.world)
            std::printf("Kit: deagle item=%d battle=%d ammo=%u signon=%02X-%02X-%02X-%02X buySeconds=%d\n",
                kit.item,kit.battle,record[0],record[0],record[1],record[2],record[3],services->room.get2c());
        return record[0];
    }
    static void submit(GameClient &session,Entity &player,const char *name) {
        if (!session.command.empty() || !session.args.empty() || activeSlot) throw "Busy local command context";
        struct Restore {
            GameClient &session;
            int id;
            ~Restore() { session.command.clear(); session.id=id; }
        } restore{session,std::exchange(session.id,player.vars.userId)};
        session.command={name};
        scene->game.clientCommand(&player);
    }
    static std::string_view heldPistol(const Entity &player) {
        const auto *pistol=privateField<void *>(player,0x544);
        if (!pistol) return {};
        const auto &items=world->pickupNames;
        const auto found=std::find_if(items.begin(),items.end(),[&](const auto &entry) {
            return !entry.first->free && entry.first->data==pistol;
        });
        if (found==items.end() || privateField<void *>(*found->first,0x11c)!=player.data ||
            privateField<void *>(*found->first,0x120))
            throw "Invalid original pistol ownership";
        return found->second;
    }
    void purchase(GameClient &session,Entity &player) {
        const auto bit=1u<<(seat-1);
        if (!(kit.inventoryMask&bit)) {
            // The room passed this one owned item for this admitted character.
            unsigned short item=kit.item, quantity=1;
            unsigned variant=0;
            scene->game.updateInventory(0,character,1,&item,&quantity,&variant);
            kit.inventoryMask|=bit;
        }
        const auto eligibility=kit.eligibilityChecks, prices=kit.priceChecks;
        priorLoadouts=services->data.loadouts[seat-1].deagle;
        if (kit.buyer) throw "Already issuing a Deagle";
        struct ReleaseBuyer { DeagleKit &kit; ~ReleaseBuyer() { kit.buyer=0; } } release{kit};
        kit.buyer=seat;
        submit(session,player,kit.purchase->command);
        const auto pickups=session.deaglePickups[seat-1];
        if (kit.eligibilityChecks<=eligibility || kit.priceChecks<=prices || pickups!=requested) {
            std::printf("Kit: seat=%d round=%u purchase tick=%d eligibility=%u prices=%u pickups=%u\n",
                        seat,requested,requestedAt,kit.eligibilityChecks-eligibility,kit.priceChecks-prices,pickups);
            throw "Original Deagle purchase was refused";
        }
    }
    void orderAmmo(GameClient &session,Entity &player) {
        const auto *secondaryAmmo=purchaseById(nullptr,nullptr,1007);
        if (!secondaryAmmo || std::strcmp(secondaryAmmo->command,"secammo"))
            throw "Missing original secondary ammo alias";
        submit(session,player,secondaryAmmo->command);
        submit(session,player,kit.weapon->entity);
    }

public:
    explicit DeagleRounds(const GameClient &session,int originalSeat=1):
        seat(originalSeat),character(session.slots.at(seat).entity->vars.userId),
        entrySpawns(session.slots[seat].spawns),ammo(checkSignOn(kit)) {
        const auto &data=services->data;
        if (!kit.authorized(seat) || data.playerSeat(character)!=seat || session.slots[seat].bot ||
            (seat==1?session.assignedTeam:session.secondTeam)!=2 ||
            (seat==1?data.chosenClass:data.secondClass)!=49 ||
            (!scene->duo.world && (scene->hud->localCharacter!=character || session.column!=1)))
            throw "Deagle loadout seat mismatch";
    }

    void advance(GameClient &session,MatchRecord &match,PlayerHud &hud,size_t &offset,int tick) {
        const unsigned round=match.index+1;
        const int restarted=round==1?0:match.rounds.at(round-2).restarted;
        advance(session,round,restarted,match.current(),hud,offset,tick);
    }
    void advance(GameClient &session,unsigned round,int restarted,const CombatRecord &combat,
                 PlayerHud &hud,size_t &offset,int tick) {
        if (equipped==round || session.summaries) return;
        if (!opening && session.slots[seat].spawns>entrySpawns) opening=tick;
        const int ready=round==1?opening:restarted;
        if (!ready) return;
        auto &player=*session.slot(seat).entity;
        if (player.vars.userId!=character || services->data.playerSeat(character)!=seat)
            throw "Deagle character changed seats";
        const bool human=hud.team==2 && !combat.roster[seat].zombie && !player.vars.dead &&
                         player.vars.health>0 && player.vars.moveType==3 && player.vars.solid==3;
        if (requested!=round) {
            if (equipped+1!=round || combat.selected || tick-ready>=kit.buySeconds*100)
                throw "Missed the original Deagle buy window";
            if (!human || hud.weapon!=16 || tick-ready<(round==1?25:1)) return;
            if (heldPistol(player)!="weapon_usp")
                throw "Original pistol did not reset";
            requested=round;
            requestedAt=tick;
            ammoOrdered=false;
            armed={};
            purchase(session,player);
            hud.read(session,offset,seat);
        }
        if (!human || tick-requestedAt>600) {
            const auto &loadout=services->data.loadouts[seat-1];
            std::printf("Kit: seat=%d round=%u pending since=%d tick=%d team=%d hp=%.0f weapon=%d clip=%d reserve=%d loadout=%d reports=%u\n",
                        seat,round,requestedAt,tick,hud.team,player.vars.health,hud.weapon,hud.clip,hud.reserve,
                        loadout.secondary,loadout.deagle-priorLoadouts);
            throw "Native Deagle loadout not confirmed";
        }
        if (!ammoOrdered && tick-requestedAt>=15 && hud.weapon==kit.battle) {
            ammoOrdered=true;
            priorAmmo=hud.ammoUpdates[ammo];
            orderAmmo(session,player);
            hud.read(session,offset,seat);
        }
        if (!armed.tick && ammoOrdered && hud.weapon==kit.battle && hud.clip==kit.weapon->clip &&
            hud.reserve==70 && hud.ammoUpdates[ammo]>priorAmmo && heldPistol(player)==kit.weapon->entity)
            armed={tick,hud.weapon,hud.clip,hud.reserve};
        const auto &loadout=services->data.loadouts[seat-1];
        if (!armed.tick || loadout.secondary!=kit.item || loadout.deagle<=priorLoadouts) return;
        ++equipped;
        if (scene->duo.world)
            std::printf("World kit: seat=%d round=%u tick=%d weapon=%d clip=%d reserve=%d\n",
                seat,round,tick,armed.weapon,armed.clip,armed.reserve);
        else std::printf("Kit: armed round=%u tick=%d weapon=%d clip=%d reserve=%d\n",
                round,armed.tick,armed.weapon,armed.clip,armed.reserve);
    }

    bool confirmed(unsigned round) const { return equipped==round; }

    void reportDuo(const GameClient &session,unsigned through,bool finished) const {
        const auto pickups=session.deaglePickups[seat-1];
        if (equipped+1<through || equipped>through || pickups>through || (finished && equipped!=through) ||
            pickups!=requested || pickups<equipped || pickups>equipped+1)
            throw "Incomplete native duo Deagle series";
        std::printf("World kit: seat=%d equipped=%u pickups=%u\n",seat,equipped,pickups);
    }

    void report(const GameClient &session,const MatchRecord &match) const {
        const auto pickups=session.deaglePickups[seat-1];
        if (!equipped || requested!=pickups || requested<equipped || requested>equipped+1 ||
            (match.ended && (equipped!=match.rounds.size() || match.index+1!=equipped || requested!=equipped)))
            throw "Incomplete native Deagle loadout series";
        std::printf("Kit: match equipped=%u pickups=%u restarts=%u\n",equipped,pickups,match.index);
    }
};
