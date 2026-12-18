#pragma once
// Local purchase rules for the one secondary weapon authorized by the room.
inline DeagleKit::DeagleKit(unsigned seats,Client2012::ClientItems &items):mask(seats) {
    if (!mask || mask>3) throw "Invalid Deagle seat mask";
    const auto *definition=Client2012::ClientItems::lookup<1>(&items,nullptr,item);
    purchase=purchaseById(nullptr,nullptr,battle);
    weapon=services->weapons.byId(battle);
    if (!definition || definition->className!="Equipment" || definition->fields[4]!=1 ||
        definition->fields[5]!=battle || definition->fields[7]!=0 ||
        !purchase || purchase->category!=2 || purchase->teams!=3 || purchase->cost!=650 ||
        !weapon || !weapon->primary || weapon->slot!=2 || weapon->clip!=7 ||
        std::strcmp(weapon->name,purchase->command) ||
        std::strcmp(weapon->entity,"weapon_deagle") || weapon->primary->amount!=7 ||
        weapon->primary->capacity!=35 || std::strcmp(weapon->primary->name,"50AE"))
        throw "Unexpected original Deagle purchase data";
}

inline bool DeagleKit::eligible(int classId) const {
    return services->room.mode==24 && !services->room.weaponRestriction && (classId==0 || classId==1) &&
           (purchase->classMask[0] & (1u << classId)) != 0;
}

// Original default HE grenade row used by the stock BOT spawn callbacks.
struct StarterGrenade {
    int index=3, battle=2003, item=31;
    unsigned modes=~0u, restrictions=71;
    const char *entity="weapon_hegrenade", *model="d_grenade";
};
static_assert(sizeof(StarterGrenade)==28);
inline constexpr StarterGrenade starterGrenade;

inline bool __fastcall localPurchaseAllowed(void *,void *,int side,int classId,int battle,bool) {
    auto &kit=*scene->kit;
    if (battle==kit.battle) {
        ++kit.eligibilityChecks;
        return kit.authorized(kit.buyer) && services->data.playerSeat(client->id)==kit.buyer &&
            (kit.inventoryMask&(1u<<(kit.buyer-1))) && side==1 && classId==1 &&
            (kit.purchase->teams&2) && kit.eligible(classId);
    }
    const auto &menu=client->buy;
    if (battle!=starterGrenade.battle || starterGrenade.item!=menu.initial[4] || side<0 || side>1 ||
        classId<0 || classId>=56 || services->room.weaponRestriction!=0 ||
        !(starterGrenade.modes & (1u << services->room.mode)) || !(starterGrenade.restrictions & 1u)) return false;
    const auto &item=menu.items.at(starterGrenade.item);
    const auto *entry=purchaseById(nullptr,nullptr,battle);
    return item.category==6 && item.battleId==battle && entry && (entry->teams & (1 << side)) &&
           (entry->classMask[classId/32] & (1u << (classId%32)));
}

inline bool __fastcall starterGrenadeAllowed(void *,void *,int side,int classId,int *variant,bool restriction) {
    return variant && *variant==0 &&
        localPurchaseAllowed(nullptr,nullptr,side,classId,starterGrenade.battle,restriction);
}

inline const StarterGrenade *__fastcall starterGrenadeData(void *,void *,int index) {
    if (index!=0) throw "Unsupported grenade variant";
    return &starterGrenade;
}

inline int __fastcall localPurchasePrice(void *,void *,int battle) {
    auto &kit=*scene->kit;
    if (battle==kit.battle && kit.authorized(kit.buyer) && services->data.playerSeat(client->id)==kit.buyer) {
        ++kit.priceChecks;
        return kit.purchase->cost;
    }
    if (battle==starterGrenade.battle) return purchaseById(nullptr,nullptr,battle)->cost;
    throw "Unexpected local purchase price request";
}

inline int __fastcall emptyCostumeSet(void *,void *,const int *items) {
    if (!items || items[0]!=0 || items[1]!=0 || items[2]!=0) throw "Unexpected local costume item";
    return -1;
}

inline void *__fastcall findCostumeInEmptyList(void *,void *,int) {
    if (scene->classes.first!=scene->classes.end) throw "Unexpected local costume list";
    return nullptr;
}
