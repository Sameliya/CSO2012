#pragma once
#include "scene-studio.hpp"

namespace Scene2012 {
// A model's boxes are stored in bone-local coordinates. Evaluate exactly
// the same animation and gait as the visible model, then transform the
// finite segment into each box's frame. No graphics resources are needed.
class HitBoxes {
    using Vec=Studio::Vec;
    using Axis=std::array<float,3>;
    struct Box {
        unsigned bone;
        int group;
        Axis lower,upper;
    };
    Studio rig;
    std::vector<Box> boxes;

    static bool intersect(const Box &box, const Studio::Transform &bone,
                          Vec start, Vec end, float &best, Vec &normal) {
        const auto &q=bone.q;
        const Studio::Quat inverse{q.v*(-1.f),q.w};
        const auto local=[&](Vec p) {
            const auto v=inverse.rotate(p+bone.p*(-1.f));
            return Axis{v.x,v.y,v.z};
        };
        const auto a=local(start),b=local(end);
        float entry=0.f,exit=1.f,sign=0.f;
        unsigned axis=0;
        for (unsigned k=0;k<3;++k) {
            const float delta=b[k]-a[k];
            if (delta==0.f) {
                if (a[k]<box.lower[k] || a[k]>box.upper[k]) return false;
                continue;
            }
            float nearT=(box.lower[k]-a[k])/delta,farT=(box.upper[k]-a[k])/delta;
            if (nearT>farT) std::swap(nearT,farT);
            if (nearT>entry) {
                entry=nearT;
                axis=k;
                sign=delta>0.f?-1.f:1.f;
            }
            exit=(std::min)(exit,farT);
            if (entry>exit || entry>=best) return false;
        }
        Axis face{};
        face[axis]=sign;
        normal=q.rotate({face[0],face[1],face[2]});
        best=entry;
        return true;
    }
public:
    // Group 8 is a separate hand-mounted shield volume on both player
    // models. It only blocks a trace if a shield is actually in use.
    explicit HitBoxes(const Bytes &model,bool shield=false) : rig(Studio::SkeletonOnly{},model) {
        const Studio::Data data{rig.bytes};
        const unsigned count=data.index(156,128),offset=data.table(160,count,32);
        for (unsigned i=0;i<count;++i) {
            const unsigned at=offset+32*i;
            const unsigned id=data.index(at);
            if (id>=rig.bones.size()) throw "Invalid Studio hitbox bone";
            const int group=static_cast<int>(data.index(at+4,8));
            const auto lo=data.get<Axis>(at+8),hi=data.get<Axis>(at+20);
            for (unsigned k=0;k<3;++k) {
                if (!(lo[k]>-1e6f && lo[k]<hi[k] && hi[k]<1e6f))
                    throw "Invalid Studio hitbox bounds";
            }
            if (group!=8 || shield) boxes.push_back({id,group,lo,hi});
        }
        if (boxes.empty()) throw "Missing Studio hitboxes";
    }
    const std::string &clipName(int index) const { return rig.clipName(index); }
    float phase(int sequence,float seconds) const { return rig.phase(sequence,seconds); }

    // Only replace a strictly farther result. Start inside returns zero
    // fraction and zero normal because there is no entering plane.
    bool trace(const Pose &pose,const float *start,const float *end,
               float &fraction,int &group,float *normal) const {
        if (!start || !end || !(fraction>0.f)) return false;
        const Vec a{start[0],start[1],start[2]},b{end[0],end[1],end[2]};
        a.check();
        b.check();
        const auto transforms=rig.evaluate(pose);
        float best=fraction;
        int closest=0;
        Vec face{};
        for (const auto &box:boxes) {
            if (intersect(box,transforms[box.bone],a,b,best,face)) {
                closest=box.group;
                if (!best) break;
            }
        }
        if (!(best<fraction)) return false;
        fraction=best;
        group=closest;
        if (normal) {
            normal[0]=face.x;
            normal[1]=face.y;
            normal[2]=face.z;
        }
        return true;
    }
};
} // namespace Scene2012
