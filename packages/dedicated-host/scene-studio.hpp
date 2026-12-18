#pragma once
#include "scene-data.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

namespace Scene2012 {
// Rigid bone meshes found in the supplied Studio v10 files. All offsets
// refer to an in-memory model, never to a path embedded in the asset.
class Studio {
    friend class HitBoxes;
    struct Data {
        const Bytes &bytes;
        void range(unsigned at, unsigned count, unsigned stride=1) const {
            if (at>bytes.size() || count>(bytes.size()-at)/stride)
                throw "Truncated Studio data";
        }
        template<class T> T get(unsigned at) const {
            range(at,1,sizeof(T));
            T value;
            std::memcpy(&value,bytes.data()+at,sizeof(T));
            return value;
        }
        unsigned index(unsigned at, unsigned maximum=0x04000000u) const {
            const auto value=get<unsigned>(at);
            if (value>maximum) throw "Invalid Studio index";
            return value;
        }
        unsigned table(unsigned at, unsigned count, unsigned stride) const {
            const unsigned offset=index(at);
            if (count && offset<244) throw "Invalid Studio offset";
            range(offset,count,stride);
            return offset;
        }
        void header() const {
            if (bytes.size()<244 || std::memcmp(bytes.data(),"IDST",4) ||
                index(4)!=10 || index(72)!=bytes.size()) throw "Expected a Studio v10 model";
        }
    };
    struct Vec {
        float x,y,z;
        void check() const {
            if (!(std::abs(x)<1e6f && std::abs(y)<1e6f && std::abs(z)<1e6f))
                throw "Invalid Studio vector";
        }
        Vec operator+(Vec b) const { return {x+b.x,y+b.y,z+b.z}; }
        Vec operator*(float k) const { return {x*k,y*k,z*k}; }
        Vec cross(Vec b) const { return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x}; }
    };
    struct Quat {
        Vec v;
        float w;
        static Quat angles(float x,float y,float z) {
            const float sx=std::sin(x*.5f),sy=std::sin(y*.5f),sz=std::sin(z*.5f);
            const float cx=std::cos(x*.5f),cy=std::cos(y*.5f),cz=std::cos(z*.5f);
            return {{sx*cy*cz-cx*sy*sz,cx*sy*cz+sx*cy*sz,cx*cy*sz-sx*sy*cz},cx*cy*cz+sx*sy*sz};
        }
        float dot(Quat b) const { return v.x*b.v.x+v.y*b.v.y+v.z*b.v.z+w*b.w; }
        Quat operator*(Quat b) const {
            return {b.v*w+v*b.w+v.cross(b.v), w*b.w-v.x*b.v.x-v.y*b.v.y-v.z*b.v.z};
        }
        Vec rotate(Vec p) const {
            const Vec t=v.cross(p)*2;
            return p+t*w+v.cross(t);
        }
        Quat mix(Quat b,float f) const {
            const float d=dot(b);
            float s=1-f, t=f;
            if (std::abs(d)<.9995f) {
                const float theta=std::acos(std::abs(d)), inverse=1/std::sin(theta);
                s=std::sin(s*theta)*inverse;
                t=std::sin(t*theta)*inverse;
            }
            if (d<0) t=-t;
            const Quat q{v*s+b.v*t,w*s+b.w*t};
            const float scale=1/std::sqrt(q.dot(q));
            return {q.v*scale,q.w*scale};
        }
    };
    struct Transform {
        Vec p;
        Quat q;
        Transform world(Transform local) const {
            return {p+q.rotate(local.p),q*local.q};
        }
        Transform mix(Transform b,float f) const {
            return {p*(1-f)+b.p*f,q.mix(b.q,f)};
        }
    };
    struct Bone {
        std::string name;
        int parent;
        float value[6],scale[6];
    };
    struct Sequence {
        unsigned frames,blends,offset;
        std::string label;
        float fps;
    };
    struct Point { Vec pos; unsigned bone; };
    struct Corner { std::uint16_t vertex,normal; std::int16_t u,v; };
    static_assert(sizeof(Corner)==8 && sizeof(Vec)==12);
    struct Mesh {
        unsigned skinRef;
        std::vector<Corner> corners;
    };
    struct Part {
        std::vector<Point> points,normals;
        std::vector<Mesh> meshes;
    };
    struct Group { unsigned base; std::vector<Part> parts; };
    Bytes bytes;
    std::vector<Bone> bones;
    std::vector<Sequence> sequences;
    std::vector<Group> groups;
    std::vector<unsigned> skinTable;
    std::vector<std::array<float,2>> uvScale;
    unsigned skinRefs=0,skins=0;
    void materials(Data d) {
        d.header();
        const unsigned count=d.index(180,256),start=d.table(184,count,80);
        skinRefs=d.index(192,256);
        skins=d.index(196,256);
        if (!count || !skinRefs || !skins) throw "Missing Studio textures";
        const unsigned table=d.table(200,skinRefs*skins,2);
        for (unsigned i=0;i<skins*skinRefs;++i) {
            const unsigned id=d.get<std::uint16_t>(table+2*i);
            if (id>=count) throw "Bad Studio skin";
            skinTable.push_back(id);
        }
        unsigned remaining=16*1024*1024;
        for (unsigned i=0;i<count;++i) {
            const unsigned at=start+i*80;
            const bool masked=(d.get<unsigned>(at+64)&64)!=0;
            const unsigned w=d.index(at+68,4096),h=d.index(at+72,4096),pixels=w*h;
            if (!pixels || pixels>remaining) throw "Bad Studio dimensions";
            remaining-=pixels;
            const unsigned offset=d.table(at+76,pixels+768,1);
            Image image;
            image.width=static_cast<int>(w);
            image.height=static_cast<int>(h);
            image.rgba.resize(pixels*4);
            const auto *src=d.bytes.data()+offset;
            for (unsigned n=0;n<pixels;++n) {
                std::memcpy(image.rgba.data()+4*n,src+pixels+3*src[n],3);
                image.rgba[4*n+3]=(masked && src[n]==255)?0:255;
            }
            uvScale.push_back({1.f/w,1.f/h});
            textures.push_back(std::move(image));
        }
    }
    void skeleton(Data d) {
        const unsigned count=d.index(140,128),start=d.table(144,count,112);
        if (!count || d.index(148)) throw "Unsupported Studio skeleton";
        for (unsigned n=0;n<count;++n) {
            const unsigned at=start+n*112;
            Bone b{};
            const auto name=d.get<std::array<char,32>>(at);
            b.name.assign(name.begin(),std::find(name.begin(),name.end(),'\0'));
            b.parent=d.get<int>(at+32);
            if (b.parent < -1 || b.parent>=static_cast<int>(n)) throw "Bad Studio bone hierarchy";
            for (unsigned i=0;i<6;++i) {
                b.value[i]=d.get<float>(at+64+4*i);
                b.scale[i]=d.get<float>(at+88+4*i);
                if (!(std::abs(b.value[i])<1e5f && std::abs(b.scale[i])<1e3f))
                    throw "Bad Studio bone value";
            }
            bones.push_back(std::move(b));
        }
        const unsigned total=d.index(164,1024),seq=d.table(168,total,176);
        if (!total) throw "Missing Studio sequences";
        for (unsigned n=0;n<total;++n) {
            const unsigned at=seq+n*176;
            const unsigned frames=d.index(at+56,65535),blends=d.index(at+120,9);
            if (!frames || (blends!=1 && blends!=2 && blends!=4 && blends!=9) || d.index(at+156))
                throw "Unsupported Studio sequence";
            const auto label=d.get<std::array<char,32>>(at);
            const auto end=std::find(label.begin(),label.end(),'\0');
            const float fps=d.get<float>(at+32);
            if (!std::isfinite(fps)) throw "Invalid Studio frame rate";
            sequences.push_back({frames,blends,d.table(at+124,count*blends,12),std::string(label.begin(),end),fps});
        }
    }
    // Server collision uses only the ordinary IDST skeleton, including
    // v21 player metadata. Keep graphics parsing restricted to v10.
    struct SkeletonOnly {};
    Studio(SkeletonOnly,const Bytes &model) {
        const Data d{model};
        if (model.size()<244 || std::memcmp(model.data(),"IDST",4) ||
            (d.index(4)!=10 && d.index(4)!=21) || d.index(72)!=model.size())
            throw "Invalid Studio collision model";
        const unsigned count=d.index(164,1024),start=d.table(168,count,176);
        if (!count) throw "Missing Studio collision sequences";
        // Both player models store all animation spans before this table.
        bytes.assign(model.begin(),model.begin()+start+176*count);
        skeleton(Data{bytes});
    }
    std::vector<Point> readPoints(Data d,unsigned at,unsigned &remaining) const {
        const unsigned count=d.index(at,32768),ids=d.table(at+4,count,1),start=d.table(at+8,count,12);
        if (count>remaining) throw "Too many Studio points";
        remaining-=count;
        std::vector<Point> out(count);
        for (unsigned i=0;i<count;++i) {
            auto &p=out[i];
            p.bone=d.bytes[ids+i];
            if (p.bone>=bones.size()) throw "Invalid Studio bone assignment";
            p.pos=d.get<Vec>(start+i*12);
            p.pos.check();
        }
        return out;
    }
    void geometry(Data d) {
        const unsigned count=d.index(204,32),start=d.table(208,count,76);
        unsigned remaining=262144,pointBudget=524288;
        if (!count) throw "Missing Studio body groups";
        for (unsigned g=0;g<count;++g) {
            const unsigned group=start+g*76,num=d.index(group+64,32),base=d.index(group+68);
            if (!num || !base) throw "Bad Studio body group";
            const unsigned models=d.table(group+72,num,112);
            Group body{base,{}};
            for (unsigned p=0;p<num;++p) {
                const unsigned model=models+p*112;
                const unsigned total=d.index(model+72,256),meshes=d.table(model+76,total,20);
                Part part;
                part.points=readPoints(d,model+80,pointBudget);
                part.normals=readPoints(d,model+92,pointBudget);
                for (unsigned m=0;m<total;++m) {
                    const unsigned at=meshes+m*20,triangles=d.index(at,remaining);
                    remaining-=triangles;
                    unsigned cursor=d.table(at+4,1,2);
                    Mesh mesh{d.index(at+8,skinRefs-1),{}};
                    auto &out=mesh.corners;
                    out.reserve(3*triangles);
                    for (;;) {
                        const int command=d.get<std::int16_t>(cursor);
                        cursor+=2;
                        if (!command) break;
                        const unsigned size=static_cast<unsigned>(std::abs(command));
                        if (size<3 || size-2>triangles-out.size()/3) throw "Bad Studio primitive";
                        Corner first{},last{};
                        for (unsigned i=0;i<size;++i) {
                            const Corner next=d.get<Corner>(cursor);
                            cursor+=8;
                            if (next.vertex>=part.points.size() || next.normal>=part.normals.size())
                                throw "Bad Studio corner";
                            if (i==0) first=next;
                            else if (i>=2) {
                                // Negative count is a fan. Strips alternate winding.
                                const bool flip=command>0 && (i&1);
                                out.push_back(flip?last:first);
                                out.push_back(flip?first:last);
                                out.push_back(next);
                                if (command>0) first=last;
                            }
                            last=next;
                        }
                    }
                    if (out.size()!=triangles*3) throw "Truncated Studio mesh";
                    part.meshes.push_back(std::move(mesh));
                }
                body.parts.push_back(std::move(part));
            }
            groups.push_back(std::move(body));
        }
    }
    // Each channel span gives 'valid' signed samples and then repeats
    // its last sample until 'total'. The next span begins immediately.
    int sample(unsigned offset,unsigned frame) const {
        const Data d{bytes};
        for (;;) {
            d.range(offset,2);
            const unsigned valid=bytes[offset],total=bytes[offset+1];
            if (!valid || valid>total) throw "Bad Studio animation span";
            offset+=2;
            d.range(offset,valid,2);
            if (frame<total)
                return d.get<std::int16_t>(offset+2*(std::min)(frame,valid-1));
            frame-=total;
            offset+=2*valid;
        }
    }
    Transform animation(const Sequence &seq,unsigned index,unsigned blend,float phase) const {
        const auto &bone=bones[index];
        const unsigned at=seq.offset+12*(blend*static_cast<unsigned>(bones.size())+index);
        const auto channel=Data{bytes}.get<std::array<std::uint16_t,6>>(at);
        const unsigned frame=static_cast<unsigned>(phase);
        const auto readFrame=[&](unsigned n) {
            float v[6];
            for (unsigned k=0;k<6;++k) {
                const int delta=channel[k]?sample(at+channel[k],n):0;
                v[k]=bone.value[k]+bone.scale[k]*static_cast<float>(delta);
            }
            return Transform{{v[0],v[1],v[2]},Quat::angles(v[3],v[4],v[5])};
        };
        auto first=readFrame(frame);
        return frame+1<seq.frames && phase>frame?first.mix(readFrame(frame+1),phase-frame):first;
    }
    Transform local(const Pose &pose,const Sequence &seq,unsigned i) const {
        const float phase=pose.frame*(seq.frames-1)/256.f;
        if (seq.blends==1) return animation(seq,i,0,phase);
        // The player has a 3 x 3 set of aim poses.
        const unsigned width=seq.blends==9?3:2;
        const auto axis=[width](unsigned char v) {
            return width==3?(v<=127?v/127.f:1.f+(v-127)/128.f):v/255.f;
        };
        const float x=axis(pose.blending[0]),y=axis(pose.blending[1]);
        const unsigned left=x>1?1:0,top=y>1?1:0;
        const auto row=[&](unsigned n) {
            const unsigned blend=n*width+left;
            const auto a=animation(seq,i,blend,phase);
            return x==left?a:a.mix(animation(seq,i,blend+1,phase),x-left);
        };
        const auto a=row(top);
        return seq.blends==2 || y==top?a:a.mix(row(top+1),y-top);
    }
    using Transforms=std::vector<Transform>;
    Transforms evaluate(const Pose &pose,const Studio *owner=nullptr,const Transforms *external=nullptr) const {
        if (static_cast<unsigned>(pose.sequence)>=sequences.size() || !(pose.frame>=0 && pose.frame<=256))
            throw "Bad Studio animation state";
        constexpr float radians=.01745329252f;
        const Vec position{pose.origin[0],pose.origin[1],pose.origin[2]};
        const Vec angles{pose.angles[0],pose.angles[1],pose.angles[2]};
        position.check();
        angles.check();
        const Transform root{position,Quat::angles(angles.z*radians,angles.x*radians,angles.y*radians)};
        Transforms result(bones.size());
        for (unsigned i=0;i<bones.size();++i) {
            const auto &b=bones[i];
            if (owner) {
                // Weapon bones that also occur on the player follow the
                // player's animated skeleton. Remaining bones are local.
                const auto &list=owner->bones;
                const auto it=std::find_if(list.begin(),list.end(),[&](const Bone &entry) {
                    return entry.name==b.name;
                });
                if (it!=list.end()) {
                    result[i]=external->at(it-list.begin());
                    continue;
                }
            }
            const Transform &parent=b.parent<0?root:result[b.parent];
            // The lower body has its own activity and phase. Retain the
            // original aim blend for the spine, arms and weapon attachment.
            if (pose.gait && (b.parent<0 || b.name=="Bip01 Pelvis" ||
                b.name.find(" Thigh")!=std::string::npos || b.name.find(" Calf")!=std::string::npos ||
                b.name.find(" Foot")!=std::string::npos || b.name.find(" Toe")!=std::string::npos)) {
                if (unsigned(pose.gait)>=sequences.size() || !(pose.gaitFrame>=0 && pose.gaitFrame<256))
                    throw "Invalid Studio gait";
                auto legs=pose;
                legs.frame=pose.gaitFrame;
                result[i]=parent.world(local(legs,sequences[pose.gait],i));
            } else result[i]=parent.world(local(pose,sequences[pose.sequence],i));
            result[i].p.check();
        }
        return result;
    }
    void emit(const Pose &pose,const Transforms &transforms,unsigned first,std::vector<Batch> &out) const {
        if (pose.body<0 || static_cast<unsigned>(pose.skin)>=skins) throw "Bad Studio body or skin";
        for (const auto &group:groups) {
            const auto &part=group.parts[(static_cast<unsigned>(pose.body)/group.base)%group.parts.size()];
            std::vector<Vec> positions;
            positions.reserve(part.points.size());
            for (const auto &point:part.points) {
                const auto &t=transforms[point.bone];
                positions.push_back(t.p+t.q.rotate(point.pos));
            }
            std::vector<std::uint32_t> colors;
            colors.reserve(part.normals.size());
            for (const auto &normal:part.normals) {
                const auto n=transforms[normal.bone].q.rotate(normal.pos);
                // Fixed ambient and directional light for unlightmapped models.
                const float diffuse=std::clamp(.36f*n.x-.48f*n.y+.8f*n.z,0.f,1.f);
                const unsigned intensity=static_cast<unsigned>(165.f+90.f*diffuse);
                colors.push_back(0xff000000u|intensity*0x010101u);
            }
            for (const auto &mesh:part.meshes) {
                const unsigned texture=skinTable[pose.skin*skinRefs+mesh.skinRef];
                const auto &scale=uvScale[texture];
                Batch batch{first+texture,{}};
                batch.triangles.reserve(mesh.corners.size());
                for (const auto &corner:mesh.corners) {
                    const auto &v=positions[corner.vertex];
                    const float u=corner.u*scale[0];
                    const float t=corner.v*scale[1];
                    batch.triangles.push_back({{v.x,v.y,v.z},{u,t},{},colors[corner.normal]});
                }
                out.push_back(std::move(batch));
            }
        }
    }
public:
    // Image data can be moved into the renderer after construction.
    std::vector<Image> textures;
    explicit Studio(Bytes model,const Bytes &externalTextures={}) : bytes(std::move(model)) {
        const Data data{bytes};
        data.header();
        materials(data.index(180)?data:Data{externalTextures});
        skeleton(data);
        geometry(data);
    }
    float phase(int sequence,float seconds) const {
        const auto &seq=sequences.at(sequence);
        return seq.frames>1 ? std::fmod(seconds*seq.fps*256.f/float(seq.frames-1),256.f) : 0.f;
    }
    void resolveHand(const char *name,Image image,unsigned uvSize) {
        const Data data{bytes};
        const auto start=data.index(184);
        for (unsigned i=0;i<textures.size();++i) {
            const auto at=start+i*80;
            const auto label=data.get<std::array<char,64>>(at);
            if (_strnicmp(name,label.data(),label.size())) continue;
            if (textures[i].width!=4 || textures[i].height!=1 || !uvSize || image.rgba.size()!=512u*512u*4u)
                throw "Invalid Studio hand material";
            textures[i]=std::move(image);
            uvScale.at(i)={1.f/uvSize,1.f/uvSize};
            return;
        }
        throw "Missing hand material reference";
    }
    // Animation cues in the supplied IDST, in frame units.
    struct Cue { float seconds; std::string path; };
    std::vector<Cue> sounds(int index) const {
        const auto &seq=sequences.at(index);
        const Data data{bytes};
        const unsigned at=data.index(168)+176*index;
        const auto count=data.index(at+48,64),start=data.table(at+52,count,76);
        std::vector<Cue> cues;
        for (unsigned i=0;i<count;++i) {
            const unsigned item=start+76*i;
            if (data.get<unsigned>(item+4)!=5004) continue;
            if (seq.fps<=0) throw "Invalid Studio audio timing";
            const auto text=data.get<std::array<char,64>>(item+12);
            const auto end=std::find(text.begin(),text.end(),'\0');
            if (end==text.end()) throw "Invalid Studio audio event";
            cues.push_back({data.index(item,seq.frames)/seq.fps,std::string(text.begin(),end)});
        }
        return cues;
    }
    const std::string &clipName(int index) const { return sequences.at(index).label; }
    int clipIndex(const std::string &name) const {
        for (unsigned i=0;i<sequences.size();++i) if (sequences[i].label==name) return static_cast<int>(i);
        return -1;
    }
    float duration(int index) const {
        const auto &seq=sequences.at(index);
        return seq.fps>0?(seq.frames-1)/seq.fps:0;
    }
    float clipTime(int index,float seconds) const {
        const auto length=duration(index);
        return length>0?std::clamp(seconds/length,0.f,1.f)*256.f:0.f;
    }
    // When a third-person weapon is supplied, its texture indices start
    // after this model's textures, in the same order as weapon->textures.
    std::vector<Batch> draw(const Pose &pose,const Studio *weapon=nullptr) const {
        std::vector<Batch> out;
        const auto transforms=evaluate(pose);
        emit(pose,transforms,0,out);
        if (weapon) {
            const Pose attachment{};
            const auto linked=weapon->evaluate(attachment,this,&transforms);
            weapon->emit(attachment,linked,static_cast<unsigned>(uvScale.size()),out);
        }
        return out;
    }
};
} // namespace Scene2012
