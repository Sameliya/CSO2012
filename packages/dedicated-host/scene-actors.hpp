#pragma once
#include "scene-d3d.hpp"
#include "scene-studio.hpp"
#include "scene-pistol-events.hpp"
#include <optional>

namespace Scene2012 {
struct Actors {
    Graphics &graphics;
    Graphics::Mesh foliage, players;
    // Retail 2012 cosmetic set. No changes to game-side model indices,
    // hitboxes, weapons, character items, AI or inventory.
    Studio urban, pistol, knife, origin, host;
    std::optional<Studio> deagle;
    unsigned knifeOffset=0, deagleOffset=0, originBase=0, hostBase=0;
    unsigned motherDraws=0, childDraws=0, missingClips=0;
    static int clip(const Studio &skin,const HitBoxes &body,int index) {
        if (!index) return 0;
        return skin.clipIndex(body.clipName(index));
    }
    struct State {
        int weapon=0;
        unsigned uspDraws=0, deagleDraws=0;
    };
    std::array<State,17> states{};
    size_t next=0;
    unsigned displayed=0, unsupported=0;
    static Pose sample(const Game2012::Variables &v) {
        Pose p;
        p.frame=v.frame;
        p.sequence=v.sequence;
        p.body=v.body;
        p.skin=v.skin;
        std::copy_n(v.angles,3,p.angles);
        std::copy_n(v.origin,3,p.origin);
        std::copy_n(v.controller,4,p.controllers);
        std::copy_n(v.blending,2,p.blending);
        return p;
    }
    Actors(Graphics &surface,const Reader &read,bool showDeagle=false) : graphics(surface),
        urban(read("models/player/urban/urban.mdl")),pistol(read("models/p_usp.mdl")),knife(read("models/p_knife.mdl")),
        origin(read("models/player/witch_zombi_origin/witch_zombi_origin.mdl")),
        host(read("models/player/witch_zombi_host/witch_zombi_host.mdl")) {
        Geometry plants;
        unsigned total=0;
        const auto &map=*Game2012::world;
        for (const auto &[path,info]:Game2012::cyclerAssets) {
            Bytes external;
            if (path=="models/rat.mdl" && !Game2012::Precache::active->read("models/ratT.mdl",external)) {
                std::puts("View: rat texture file unavailable");
                continue;
            }
            Studio model(read(path.c_str()),external);
            const auto base=static_cast<unsigned>(plants.textures.size());
            for (auto &image:model.textures) plants.textures.push_back(std::move(image));
            unsigned used=0;
            for (int i=map.globals.maxClients+1;i<map.extent;++i) {
                const auto &e=map.entities.at(i);
                if (e.free || e.vars.modelIndex<=38 || Game2012::world->studioModel(e.vars.modelIndex).name!=path) continue;
                auto batches=model.draw(sample(e.vars));
                for (auto &batch:batches) {
                    batch.texture+=base;
                    plants.batches.push_back(std::move(batch));
                }
                ++used;
            }
            if (used!=info.references) throw "Map model count differs";
            total+=used;
        }
        foliage=graphics.create(plants);
        if (total<32) throw "Incomplete map foliage";
        Geometry images;
        for (auto *model:{&urban,&pistol,&knife})
            for (auto &image:model->textures) images.textures.push_back(std::move(image));
        knifeOffset=static_cast<unsigned>(pistol.textures.size());
        deagleOffset=knifeOffset+static_cast<unsigned>(knife.textures.size());
        if (showDeagle) {
            deagle.emplace(read("models/p_deagle.mdl"));
            for (auto &image:deagle->textures) images.textures.push_back(std::move(image));
        }
        originBase=static_cast<unsigned>(images.textures.size());
        for (auto &image:origin.textures) images.textures.push_back(std::move(image));
        hostBase=static_cast<unsigned>(images.textures.size());
        for (auto &image:host.textures) images.textures.push_back(std::move(image));
        players=graphics.create(images);
        std::puts("View: 2012 skins witch_zombi_origin, witch_zombi_host, v_uspred, p_usp");
        std::printf("View: Studio map objects=%u triangles=%u\n",total,foliage.capacity/3);
    }
    void readWeapons(const Game2012::GameClient &game) {
        const int last=game.lastSlot();
        while (next<game.updates.size()) {
            const auto &m=game.updates[next++];
            if (m.target<=0 || m.target>last) continue;
            auto &weapon=states.at(m.target).weapon;
            if (m.name=="ResetHUD") {
                weapon=0;
                continue;
            }
            if (m.name!="CurWeapon" || m.bytes.size()!=5) continue;
            const int id=m.bytes[1]|(m.bytes[2]<<8);
            const int clip=m.bytes[3]|(m.bytes[4]<<8);
            if (m.bytes[0]) weapon=id;
            else if ((!id && !clip) || (id==65535 && clip==65535)) weapon=0;
        }
    }
    void paint(Game2012::GameClient &game,int seat=1) {
        const int last=game.lastSlot();
        if (seat<1 || seat>last) throw "Invalid local actor slot";
        graphics.draw(foliage);
        readWeapons(game);
        Geometry actors;
        unsigned visible=0;
        for (int i=1;i<=last;++i) {
            const auto *entity=game.slots.at(i).entity;
            if (i==seat || !entity || entity->free) continue;
            const auto &v=entity->vars;
            if ((v.effects&128) || !v.modelIndex) continue;
            const auto &path=Game2012::world->studioModel(v.modelIndex).name;
            const bool leader=path=="models/player/zombi_origin/zombi_origin.mdl";
            if (leader || path=="models/player/zombi_host/zombi_host.mdl") {
                // Match attack, crouch and gait tracks by their actual IDST names.
                const auto &skin=leader?origin:host;
                const auto &body=game.rig(v.modelIndex);
                auto pose=game.slots.at(i).pose(body);
                pose.sequence=clip(skin,body,v.sequence);
                pose.gait=clip(skin,body,v.gait);
                if (pose.sequence<0 || pose.gait<0) {
                    if (!missingClips++) std::printf("View: unavailable animation %s gait=%s\n",
                        body.clipName(v.sequence).c_str(),body.clipName(v.gait).c_str());
                    pose.sequence=(std::max)(0,pose.sequence);
                    pose.gait=(std::max)(0,pose.gait);
                }
                pose.skin=pose.body=0;
                auto batches=skin.draw(pose);
                for (auto &b:batches) {
                    b.texture+=leader?originBase:hostBase;
                    actors.batches.push_back(std::move(b));
                }
                ++(leader?motherDraws:childDraws);
                ++visible;
                continue;
            }
            if (path!="models/player/urban/urban.mdl") {
                if (!unsupported++) std::printf("View: unsupported model=%s\n",path.c_str());
                continue;
            }
            const auto pose=game.slots.at(i).pose(game.rig(v.modelIndex));
            auto &state=states.at(i);
            const Studio *weapon=nullptr;
            unsigned offset=0;
            if (state.weapon==PistolEvents::usp) weapon=&pistol;
            else if (state.weapon==29) {
                weapon=&knife;
                offset=knifeOffset;
            } else if (state.weapon==PistolEvents::deagle && deagle && !v.dead) {
                weapon=&*deagle;
                offset=deagleOffset;
            }
            auto batches=urban.draw(pose,weapon);
            bool attached=false;
            for (auto &b:batches) {
                if (b.texture>=urban.textures.size()) {
                    attached=attached || !b.triangles.empty();
                    b.texture+=offset;
                }
                actors.batches.push_back(std::move(b));
            }
            if (attached && state.weapon==PistolEvents::usp) ++state.uspDraws;
            if (attached && state.weapon==PistolEvents::deagle) ++state.deagleDraws;
            ++visible;
        }
        displayed=(std::max)(displayed,visible);
        graphics.upload(players,actors);
        graphics.draw(players);
    }
    unsigned pistolDraws(int slot,bool equippedDeagle) const {
        const auto &state=states.at(slot);
        return equippedDeagle?state.deagleDraws:state.uspDraws;
    }
};
}
