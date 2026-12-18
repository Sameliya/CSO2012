#pragma once
#include "arguments.hpp"
#include <charconv>
#include <ctime>

// Bounded private pipe from an authenticated local peer. ItemShop and
// Stock validate individual offers and item rows before notifying GameUI.
struct CommercePacket {
    static constexpr unsigned maxSize=2048, maxPages=25, basicSize=3+5*21, fixed=1+28+31+143+basicSize;
    static constexpr unsigned boxSuccess=6, boxFailure=7;
    static constexpr unsigned equipSuccess=8, equipFailure=9;
    struct EquipTarget {
        unsigned item=0, left=0, top=0, right=0, bottom=0;
        // Limits encompass all clipped equipment buttons at 1024x768.
        bool valid() const {
            return (item==4 || item==6) && left>=508 && right<=994 && top>=109 && bottom<=666 &&
                right>left && bottom>top && right-left<=59 && bottom-top<=23;
        }
        bool hit(unsigned x,unsigned y) const { return item && x>=left && x<right && y>=top && y<bottom; }
        bool read(std::string_view s) {
            for (auto *field : {&item,&left,&top,&right,&bottom}) {
                const auto end=s.data()+s.size();
                const auto parsed=std::from_chars(s.data(),end,*field);
                if (parsed.ec!=std::errc{} || (field==&bottom ? parsed.ptr!=end : parsed.ptr==end || *parsed.ptr!=' '))
                    return false;
                if (field!=&bottom) s.remove_prefix(static_cast<size_t>(parsed.ptr-s.data())+1);
            }
            return valid();
        }
    };
    struct Materials {
        unsigned boxes=0, chips=0, slot=0;
        bool ready() const { return boxes && chips; }
    };
    const BYTE *progress=nullptr, *loadout=nullptr, *offers=nullptr, *basic=nullptr, *bag=nullptr;
    size_t bagSize=0;
    unsigned character=0, coins=0, result=0;
    unsigned product=0, item=0, grade=0;
    std::string_view hint;
    static unsigned word(const BYTE *p) { return p[0] | (unsigned(p[1])<<8); }
    static unsigned number(const BYTE *p) { return word(p) | (word(p+2)<<16); }
    static bool decoderSlot(unsigned slot) { return slot>=0x4000 && slot<=0x7fff; }
    bool equipResult() const { return result==equipSuccess || result==equipFailure; }
    bool decode(const BYTE *p,size_t size,unsigned owner,unsigned page) {
        if (!p || size<fixed+3 || size>maxSize) return false;
        result=p[0];
        progress=p+1; loadout=progress+28; offers=loadout+31; basic=offers+143;
        bag=basic+basicSize; bagSize=3+21*word(bag+1);
        character=number(progress+1);
        coins=number(progress+18);
        if ((!owner && result) || (owner && (character!=owner ||
            (page==13 ? (result<1 || result>5) : (result!=boxSuccess && result!=boxFailure && !equipResult())))) ||
            bagSize>size-fixed) return false;
        if (!(character && character<=0x7fffffff && progress[0]==0x9d && number(progress+5)==0x100a8 &&
            progress[9] && progress[9]<=72 && progress[17]<128 && coins<=0x7fffffff && !number(progress+22) &&
            word(loadout)==0x024d && loadout[4]<3 && !loadout[5] && loadout[6]==4 &&
            word(offers)==0x0048 && offers[2]==5 && basic[0]==0x98 && word(basic+1)==5 && bag[0]==0x9a))
            return false;
        const auto *receipt=bag+bagSize;
        const size_t tail=size-fixed-bagSize;
        if (result<boxSuccess || equipResult()) return !tail;
        if (tail<4 || word(receipt)!=0x044e) return false;
        if (result==boxFailure) {
            if (receipt[2] || receipt[tail-1]) return false;
            hint={reinterpret_cast<const char *>(receipt+3),tail-4};
            return hint=="LOTTERY_FAIL_USEITEM" || hint=="LOTTERY_FAIL_NOITEM" || hint=="LOTTERY_FAIL_INVENTORY_FULL";
        }
        if (tail!=14 || receipt[2]!=1 || word(receipt+7)!=0xffff || word(receipt+9)) return false;
        product=number(receipt+3);
        grade=receipt[11];
        item=word(receipt+12);
        return product && product<0x80000000 && item && item<=9999 && (grade==3 || grade==4);
    }
    bool materials(Materials &value) const {
        value={word(progress+26),0,0};
        for (size_t offset=3;offset<bagSize;offset+=21) {
            const BYTE *row=bag+offset;
            if (word(row+3)!=165) continue;
            const auto slot=word(row), amount=word(row+5);
            if (value.slot || !decoderSlot(slot) || row[2]!=1 || !amount || row[7] || number(row+13)) return false;
            value.slot=slot;
            value.chips=amount;
        }
        return true;
    }
    bool includesPrize() const {
        for (size_t offset=3;offset<bagSize;offset+=21) {
            const BYTE *row=bag+offset;
            if (word(row)==item && row[2]==1 && word(row+3)==item && word(row+5) && row[7]==1 && !number(row+13))
                return true;
        }
        return false;
    }
    unsigned secondaryOffset() const { return 9 + 8*loadout[4]; }
    const BYTE *bagItem(unsigned id) const {
        const BYTE *found=nullptr;
        for (size_t offset=3;offset<bagSize;offset+=21) {
            const BYTE *row=bag+offset;
            if (word(row+3)!=id) continue;
            if (found) return nullptr;
            found=row;
        }
        return found;
    }
    bool ownsPistol(unsigned id,std::time_t now) const {
        if ((id!=4 && id!=6) || now<0) return false;
        const BYTE *row=id==4 ? bagItem(4) : basic+3+2*21;
        if (!row || word(row)!=(id==4 ? 4u : 3u) || word(row+3)!=id || row[2]!=1 || !word(row+5) ||
            row[7]!=1 || row[8] || number(row+9) || number(row+17)) return false;
        const auto end=number(row+13);
        return id==4 ? end>now && end<=0x7fffffffu : !end && word(row+5)==1;
    }
    bool allowsEquip(unsigned id,std::time_t now) const {
        const auto equipped=word(loadout+secondaryOffset());
        return ((id==4 && equipped==6) || (id==6 && equipped==4)) && ownsPistol(id,now);
    }
    bool equipmentReceipt(const CommercePacket &before,unsigned id,std::time_t requestedAt,std::time_t now) const {
        if (!equipResult() || now<0 || !before.allowsEquip(id,requestedAt) || std::memcmp(loadout,before.loadout,7) ||
            std::memcmp(progress,before.progress,28) ||
            std::memcmp(basic,before.basic,basicSize)) return false;
        Materials oldStock,newStock;
        if (!before.materials(oldStock) || !materials(newStock) ||
            oldStock.chips!=newStock.chips || oldStock.slot!=newStock.slot) return false;
        const bool success=result==equipSuccess;
        // The same rental can expire after the server saves the selection.
        if (success && !ownsPistol(id,now) && (id!=4 || !ownsPistol(id,requestedAt) ||
            std::memcmp(bagItem(id),before.bagItem(id),21))) return false;
        constexpr unsigned fallback[]={36,6,161,31};
        for (unsigned offset=7;offset<31;offset+=2) {
            const auto prior=word(before.loadout+offset), next=word(loadout+offset);
            if (success && offset==secondaryOffset()) {
                if (next!=id) return false;
            } else if (next!=prior) {
                // A rental can expire while the UI is open. A fresh profile
                // then exposes the starter item for that same slot.
                const auto *old=before.bagItem(prior);
                if (!old || !number(old+13) || number(old+13)>now || next!=fallback[((offset-7)/2)%4])
                    return false;
            }
        }
        return true;
    }
    bool dropExpiredDeagle(std::vector<BYTE> &profile,std::time_t now) const {
        if (result!=equipSuccess || !ownsPistol(4,0)) return false;
        const auto *row=bagItem(4);
        if (number(row+13)>now) return false;
        // Keep the server receipt code and refresh the local warehouse view.
        for (unsigned offset=9;offset<31;offset+=8) {
            if (word(loadout+offset)!=4) continue;
            auto *slot=profile.data()+1+28+offset;
            slot[0]=6;
            slot[1]=0;
        }
        const auto count=word(bag+1)-1;
        profile[fixed+1]=static_cast<BYTE>(count);
        profile[fixed+2]=static_cast<BYTE>(count>>8);
        const auto entry=profile.begin()+(row-(progress-1));
        profile.erase(entry,entry+21);
        return true;
    }
    // Native VGUI clip rectangles at the fixed 1024x768 viewport.
    static bool opensBox(unsigned x,unsigned y) { return x>=895 && x<1019 && y>=737 && y<767; }
    static bool confirmsBox(unsigned x,unsigned y) { return x>=405 && x<606 && y>=500 && y<621; }
    static bool gesture(const BYTE *p,size_t size,unsigned page) {
        return p && size==6 && p[0]==page && (p[1]==2 ? !number(p+2) :
            p[1]<2 && word(p+2)<1024 && word(p+4)<768);
    }
};

class CommerceFlow {
    enum class Step { Start, Profile, Rendering, View, Receipt, EquipReceipt, Closing, Done };
    Step step=Step::Start;
    unsigned page, owner=0, pages=0;
    char current='0';
    bool approve=false, confirm=false, received=false, skipped=false;
    CommercePacket::Materials materials;
    CommercePacket::EquipTarget equipTarget;
    unsigned requestedEquip=0;
    std::time_t equipRequestedAt=0;
    std::vector<BYTE> warehouseProfile;
    unsigned coins=0;
    std::string partial;
    bool currentWarehouse(CommercePacket &packet) const {
        return !warehouseProfile.empty() && packet.decode(warehouseProfile.data(),warehouseProfile.size(),
                                                          warehouseProfile[0] ? owner : 0,page);
    }
    bool line(std::string_view s) {
        if (s.substr(0,10)!="Commerce: ") return true;
        if (s=="Commerce: profile") {
            if (step!=Step::Start) return false;
            step=Step::Profile;
        } else if (s.substr(0,23)=="Commerce: equip-target ") {
            CommercePacket::EquipTarget reported;
            CommercePacket before;
            if (page!=14 || step!=Step::Rendering || received || equipTarget.item ||
                !reported.read(s.substr(23)) || !currentWarehouse(before) || !before.allowsEquip(reported.item,0))
                return false;
            equipTarget=reported;
        } else if (s.substr(0,15)=="Commerce: page=") {
            const auto prefix="Commerce: page="+std::to_string(page)+" state=";
            if (step!=Step::Rendering || pages==CommercePacket::maxPages ||
                s.substr(0,prefix.size())!=prefix || s.size()!=prefix.size()+1) return false;
            const char state=s[prefix.size()];
            if (page==14) {
                if ((state!='0' && state!='4' && state!='5') || (!pages && state!='0') ||
                    (equipTarget.item && state!='0') ||
                    (received && state!='5') || (state=='5' && !received && current!='5') ||
                    (state=='4' && !(approve || current=='4' || current=='5'))) return false;
            } else if (state<'0' || state>'3' || (state=='2' && !approve) || (state=='3')!=received) return false;
            ++pages;
            current=state;
            requestedEquip=0;
            equipRequestedAt=0;
            received=confirm=approve=false;
            step=Step::View;
        } else if (s.substr(0,14)=="Commerce: buy ") {
            if (page!=13 || step!=Step::Rendering || !confirm) return false;
            step=Step::Receipt;
            confirm=false;
        } else if (s.substr(0,15)=="Commerce: draw ") {
            if (page!=14 || step!=Step::Rendering || !confirm || !materials.ready() ||
                s.substr(15)!=std::to_string(materials.slot)) return false;
            step=Step::Receipt;
            confirm=false;
        } else if (s.substr(0,16)=="Commerce: equip ") {
            if (page!=14 || step!=Step::Rendering || current!='0' || !requestedEquip ||
                s.substr(16)!=std::to_string(requestedEquip)) return false;
            step=Step::EquipReceipt;
        } else if (s=="Commerce: closed") {
            if (step!=Step::Closing) return false;
            step=Step::Done;
        } else return false;
        return true;
    }
public:
    explicit CommerceFlow(unsigned number):page(number) {}
    bool observe(std::string_view chunk) {
        while (!chunk.empty()) {
            const auto end=chunk.find('\n');
            const auto part=chunk.substr(0,end);
            if (!skipped && part.size()>128-partial.size()) skipped=true;
            if (!skipped) partial.append(part);
            if (end==std::string_view::npos) break;
            const bool valid=skipped || line(partial);
            partial.clear();
            if (!valid) return false;
            skipped=false;
            chunk.remove_prefix(end+1);
        }
        return true;
    }
    LobbyFrame inspect(const BYTE *data,size_t used,std::time_t now=std::time(nullptr)) {
        if (!data || (step!=Step::Profile && step!=Step::View && step!=Step::Receipt && step!=Step::EquipReceipt))
            return LobbyFrame::Invalid;
        if (used<2) return LobbyFrame::Incomplete;
        const size_t size=CommercePacket::word(data);
        if (used>size+2 || size>CommercePacket::maxSize || (step==Step::View && size!=6)) return LobbyFrame::Invalid;
        if (used<size+2) return LobbyFrame::Incomplete;
        data+=2;
        if (step==Step::View) {
            if (!CommercePacket::gesture(data,size,page) || (pages==CommercePacket::maxPages && data[1]!=2))
                return LobbyFrame::Invalid;
            const auto x=CommercePacket::word(data+2),y=CommercePacket::word(data+4);
            if (page==14) {
                approve=current=='0' && !data[1] && materials.ready() && CommercePacket::opensBox(x,y);
                confirm=current=='4' && !data[1] && materials.ready() && CommercePacket::confirmsBox(x,y);
                CommercePacket before;
                if (current=='0' && !data[1] && equipTarget.hit(x,y) && currentWarehouse(before) &&
                    before.allowsEquip(equipTarget.item,now)) {
                    requestedEquip=equipTarget.item;
                    equipRequestedAt=now;
                }
                equipTarget={};
            } else {
                approve=current=='2' || (current=='1' && !data[1] && x>=578 && x<676 && y>=515 && y<547);
                confirm=current=='2' && !data[1] && x>=586 && x<684 && y>=451 && y<483;
            }
            step=data[1]==2 ? Step::Closing : Step::Rendering;
        } else {
            CommercePacket packet;
            if (!packet.decode(data,size,owner,page) || packet.equipResult()!=(step==Step::EquipReceipt))
                return LobbyFrame::Invalid;
            if (page==14) {
                CommercePacket::Materials next;
                if (!packet.materials(next)) return LobbyFrame::Invalid;
                if (step==Step::EquipReceipt) {
                    CommercePacket before;
                    if (!currentWarehouse(before) || !packet.equipmentReceipt(before,requestedEquip,equipRequestedAt,now))
                        return LobbyFrame::Invalid;
                } else if (step==Step::Receipt) {
                    const bool success=packet.result==CommercePacket::boxSuccess;
                    const unsigned debit=success ? 1u : 0u;
                    if (packet.coins!=coins || next.boxes!=materials.boxes-debit || next.chips!=materials.chips-debit ||
                        (success && (next.slot==materials.slot || !packet.includesPrize())) ||
                        (!success && next.slot!=materials.slot)) return LobbyFrame::Invalid;
                }
                materials=next;
                coins=packet.coins;
                warehouseProfile.assign(data,data+size);
                packet.dropExpiredDeagle(warehouseProfile,now);
            }
            received=step==Step::Receipt;
            owner=packet.character;
            step=Step::Rendering;
        }
        return LobbyFrame::Ready;
    }
    bool done() const { return step==Step::Done; }
};
