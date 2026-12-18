#pragma once
// Included within Game2012. No network is opened. Collect the map sign-on
// records so their widths and the actual game-selected weapon IDs can be checked.
struct MessageRegistry {
    using Encoder = void (__cdecl *)(void *, const unsigned char *, const unsigned char *);
    struct Message { int id, size; };
    std::map<std::string,Encoder> encoders;
    std::map<std::string,Message> definitions;
    unsigned registrations = 0;
    int current = 0;
    std::vector<unsigned char> body;
    std::map<int,std::array<unsigned char,4>> weapons;
    std::map<std::string,int> ammunition;
    std::map<int,std::string> byIndex;
    int add(const char *name, int size) {
        if (!name || !*name || std::strlen(name) > 11 || size < -1 || size > 192)
            throw "Invalid user message";
        ++registrations;
        const int id = 64 + static_cast<int>(definitions.size());
        auto [it, added] = definitions.emplace(name,Message{id,size});
        if ((added && id > 255) || it->second.size != size) throw "Conflicting user message definition";
        return it->second.id;
    }
    void verify() const {
        if (encoders.size() != 3 || !encoders.count("Entity_Encode") || !encoders.count("Custom_Encode") ||
            !encoders.count("Player_Encode") || registrations != 119 || definitions.size() != 118 ||
            !definitions.count("WeaponList") || definitions.at("WeaponList").id != 75)
            throw "Incomplete map message registration";
        std::puts("World: 3 encoders and 118 message types registered");
    }
    void ammo(unsigned char id, const char *expected) {
        if (!expected || !*expected) {
            if (id != 255) {
                std::printf("World: ammo got=%u weapon=%u primary=%u secondary=%u\n",id,
                    body[2]|(body[3]<<8),body[0],body[1]);
                throw "Unexpected sign-on ammo ID";
            }
            return;
        }
        if (!id || id >= 44 || ammunition.emplace(expected,id).first->second != id ||
            byIndex.emplace(id,expected).first->second != expected)
            throw "Inconsistent sign-on ammo index";
    }
    void finish() {
        if (current != definitions.at("WeaponList").id || body.size() != 4) throw "Invalid weapon sign-on";
        const int id = body[2] | (body[3] << 8);
        const auto *weapon = services->weapons.byId(id);
        std::array<unsigned char,4> packet{};
        std::copy_n(body.data(),4,packet.data());
        if (!weapon || !weapons.emplace(id,packet).second) throw "Unknown or duplicate weapon";
        // The same-build game module overrides the default GetItemInfo
        // for these entities. Zombie bombs share the HE grenade supply.
        const char *primary = weapon->primary->name;
        switch (id) {
            case 4: case 44: primary = "HEGrenade"; break;
            case 6: primary = "C4"; break;
            case 9: primary = "SmokeGrenade"; break;
            case 25: primary = "Flashbang"; break;
            case 29: primary = nullptr; break;
        }
        ammo(body[0],primary);
        ammo(body[1],weapon->secondary->name);
        current = 0;
        body.clear();
    }
};
