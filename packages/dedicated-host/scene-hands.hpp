#pragma once
#include "scene-d3d.hpp"
#include "scene-studio.hpp"
#include "scene-pistol-events.hpp"
#include <optional>

namespace Scene2012 {
// The game module supplies the weapon animation, the client calculates
// camera bob and the view entity orientation. Keep the standard game stats.
struct Hands {
    Graphics &graphics;
    Studio gun,claws;
    std::optional<Studio> deagle;
    Graphics::Mesh mesh;
    unsigned clawBase=0, deagleBase=0, gunDraws=0, clawDraws=0, fired=0, reloaded=0;
    unsigned deagleDraws=0, deagleFired=0, deagleReloaded=0;
    size_t next=0,nextCue=0;
    std::vector<Studio::Cue> cues;
    std::mt19937 cosmetic{2012};
    int previous=-1, sequence=-1;
    const Studio *last=nullptr;
    float started=0;
    PistolEvents eventWeapons{Game2012::Precache::active->events};
    static constexpr std::array<const char *,6> deagleClips={
        "idle1","shoot1","shoot2","shoot_empty","reload","draw"
    };
    static constexpr int deagleReload=4;
    static Image handTexture(const Bytes &tga) {
        const Bsp::Span file{tga.data(),tga.size()};
        if (file.u16(0)!=256 || tga.at(2)!=1 || file.u16(3)!=0 || file.u16(5)!=256 || tga.at(7)!=24 ||
            file.u16(12)!=512 || file.u16(14)!=512 || tga.at(16)!=8 || tga.at(17)!=8)
            throw "Unexpected 2012 hand TGA format";
        const auto palette=file.slice(18,768).data;
        const auto indices=file.slice(18+768,512*512).data;
        const bool top=(tga[17]&32)!=0;
        Image image{512,512,Bytes(512*512*4,255)};
        for (int y=0;y<512;++y) for (int x=0;x<512;++x) {
            const auto color=3*indices[512*(top?y:511-y)+x];
            for (int k=0;k<3;++k) image.rgba[4*(y*512+x)+k]=palette[color+2-k];
        }
        return image;
    }
    static void configureDeagle(Studio &model,const Image &hand) {
        model.resolveHand("#256256hand.BMP",hand,256);
        for (size_t i=0;i<deagleClips.size();++i) {
            if (model.clipName(static_cast<int>(i))!=deagleClips[i])
                throw "Unrecognized 2012 Deagle animation";
        }
    }
    static int deagleShot(bool lastRound,std::mt19937 &random) {
        return lastRound?3:std::uniform_int_distribution<int>(1,2)(random);
    }
    Hands(Graphics &surface,const Reader &read,bool showDeagle=false) : graphics(surface),
        gun(read("models/v_uspred.mdl")),claws(read("models/v_knife_zombi.mdl")) {
        const auto hand=handTexture(read("gfx/tattoo/MaleOrg.tga"));
        gun.resolveHand("#256256hand.BMP",hand,256);
        Geometry images;
        for (auto &image:gun.textures) images.textures.push_back(std::move(image));
        clawBase=static_cast<unsigned>(images.textures.size());
        for (auto &image:claws.textures) images.textures.push_back(std::move(image));
        if (showDeagle) {
            if (!eventWeapons.hasDeagle()) throw "Missing original Deagle precache event";
            // The standard first-person model uses the original v20 asset format.
            // The mounted archive also supplies this v10 red model with the same sequence IDs.
            deagle.emplace(read("models/v_deaglered.mdl"));
            configureDeagle(*deagle,hand);
            deagleBase=static_cast<unsigned>(images.textures.size());
            for (auto &image:deagle->textures) images.textures.push_back(std::move(image));
        }
        mesh=surface.create(images);
        if (gun.clipName(8)!="idle_unsil" || gun.clipName(13)!="reload_unsil" ||
            gun.clipName(9)!="shoot1_unsil" || claws.clipName(0)!="idle") throw "Unrecognized 2012 view model";
        next=Game2012::client->events.size();
    }
    template<class Output> void playCues(Output &output) {
        const auto elapsed=Game2012::world->globals.time-started;
        while (nextCue<cues.size() && cues[nextCue].seconds<=elapsed) {
            output.localCue(cues[nextCue].path);
            ++nextCue;
        }
    }
    void paint(const float *origin,const float *angles,const Game2012::PlayerHud &hud,bool infected,bool rightHand,
               int seat=1) {
        auto &session=*Game2012::client;
        const auto &player=session.slot(seat).entity->vars;
        const Studio *display=nullptr;
        unsigned textureBase=0;
        int idle=0, clipCount=0, reload=-1;
        if (infected) {
            display=&claws;
            textureBase=clawBase;
            clipCount=8;
        } else if (hud.weapon==PistolEvents::usp) {
            display=&gun;
            idle=8;
            clipCount=16;
            reload=13;
        } else if (hud.weapon==PistolEvents::deagle && deagle) {
            display=&*deagle;
            textureBase=deagleBase;
            clipCount=static_cast<int>(deagleClips.size());
            reload=deagleReload;
        }
        if (player.dead || !display) {
            next=session.events.size();
            previous=-1;
            last=nullptr;
            cues.clear();
            return;
        }
        const auto &model=*display;
        const auto time=Game2012::world->globals.time;
        auto play=[&](int anim) {
            sequence=anim;
            cues=model.sounds(anim);
            nextCue=0;
            started=time;
        };
        if (previous!=player.animation || last!=display) {
            previous=player.animation;
            last=display;
            if (!infected && previous==reload) {
                ++reloaded;
                if (hud.weapon==PistolEvents::deagle) ++deagleReloaded;
            }
            play(previous>=0 && previous<clipCount?previous:idle);
        }
        while (next<session.events.size()) {
            const auto &ev=session.events[next++];
            if (ev.source!=seat || infected || eventWeapons.weapon(ev.event)!=hud.weapon) continue;
            const int shot=hud.weapon==PistolEvents::deagle ? deagleShot(ev.b1!=0,cosmetic) :
                (ev.b2?1:9)+(ev.b1?3:std::uniform_int_distribution<int>(0,2)(cosmetic));
            play(shot);
            ++fired;
            if (hud.weapon==PistolEvents::deagle) ++deagleFired;
        }
        if (sequence!=idle && time-started>=model.duration(sequence)) play(idle);
        Pose pose;
        std::copy_n(origin,3,pose.origin);
        pose.angles[0]=-angles[0];
        pose.angles[1]=angles[1];
        pose.angles[2]=angles[2];
        pose.sequence=sequence;
        pose.frame=sequence==idle?model.phase(sequence,time-started):model.clipTime(sequence,time-started);
        Geometry current;
        current.batches=model.draw(pose);
        float right[3];
        Game2012::angleVectors(pose.angles,nullptr,right,nullptr);
        for (auto &batch:current.batches) {
            batch.texture+=textureBase;
            if (rightHand) for (auto &vertex:batch.triangles) {
                float y=0;
                for (int k=0;k<3;++k) y+=(vertex.xyz[k]-origin[k])*right[k];
                for (int k=0;k<3;++k) vertex.xyz[k]-=2.f*y*right[k];
            }
        }
        graphics.upload(mesh,current);
        graphics.drawViewModel(mesh);
        ++(infected?clawDraws:gunDraws);
        if (!infected && hud.weapon==PistolEvents::deagle) ++deagleDraws;
    }
};
}
