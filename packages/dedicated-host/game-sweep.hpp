#pragma once
// Included inside Game2012. The sweep depends only on three-axis bounds,
// with no model loader or DLL callbacks.
struct BodySweep {
    // Compare true entry times. Only the returned stop point is backed off
    // by 1/32 of a unit, otherwise close contacts depend on slot order.
    float entry=1, fraction=1, normal[3]{};
    bool inside=false, all=false;
    explicit BodySweep(float limit=1) : entry(limit),fraction(limit) {
        if (!(limit>=0 && limit<=1)) throw "Invalid player trace fraction";
    }
    // Sweep the centre of a standing, crouched, point or large PM hull
    // against the other player's bounds. Tangential contact allows sliding.
    template<class Bounds> bool test(const float *a,const float *b,const Bounds &v,int hull,bool coarse=false) {
        if (!a || !b || hull<0 || hull>3) throw "Invalid player sweep";
        if (!entry) return false;
        float enter=-1, leave=2, sign=0;
        unsigned face=0;
        constexpr float sizes[4][3]={{16,16,36},{16,16,18},{0,0,0},{32,32,32}};
        float lower[3],upper[3],delta[3];
        for (unsigned k=0;k<3;++k) {
            const auto extent=sizes[hull][k];
            lower[k]=v.origin[k]+(coarse?-96.f:v.mins[k])-extent;
            upper[k]=v.origin[k]+(coarse?96.f:v.maxs[k])+extent;
            delta[k]=b[k]-a[k];
            if (!std::isfinite(lower[k]) || !std::isfinite(upper[k]) || !std::isfinite(delta[k]) ||
                (!coarse && v.mins[k]>v.maxs[k])) throw "Invalid player sweep bounds";
        }
        for (unsigned k=0;k<3;++k) {
            const float lo=lower[k], hi=upper[k], d=delta[k];
            if (d==0) {
                if (a[k]<=lo || a[k]>=hi) return false;
                continue;
            }
            float t0=(lo-a[k])/d,t1=(hi-a[k])/d;
            if (d<0) std::swap(t0,t1);
            if (t0>enter) { enter=t0; face=k; sign=d<0?1.f:-1.f; }
            leave=(std::min)(leave,t1);
            if (leave<=enter || leave<=0 || enter>=entry) return false;
        }
        std::fill_n(normal,3,0.f);
        if (enter<0) {
            inside=true;
            all=leave>1;
            fraction=entry=0;
        } else {
            entry=enter;
            normal[face]=sign;
            fraction=(std::max)(0.f,enter-.03125f/std::abs(delta[face]));
        }
        return true;
    }
};

// Index zero is the BSP result. Ignore a compact PM list index, not the
// corresponding server slot number.
template<class BoundsAt,class Trace>
inline void sweepPlayerBounds(const float *a,const float *b,int hull,int skip,int count,BoundsAt bounds,Trace &out) {
    BodySweep contact{out.fraction};
    int hit=0;
    for (int i=1;i<count && contact.entry>0;++i) {
        if (i==skip) continue;
        if (contact.test(a,b,bounds(i),hull)) hit=i;
    }
    if (!hit) return;
    out.fraction=contact.fraction;
    out.startSolid=contact.inside;
    out.allSolid=contact.all;
    out.inOpen=!out.allSolid;
    out.entity=hit;
    out.distance=0;
    for (int k=0;k<3;++k) {
        out.normal[k]=contact.normal[k];
        out.end[k]=a[k]+(b[k]-a[k])*out.fraction;
        out.distance+=out.end[k]*out.normal[k];
    }
}
