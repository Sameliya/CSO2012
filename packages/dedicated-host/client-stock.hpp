#pragma once
#include "client-items.hpp"
#include <ctime>
#include <initializer_list>

namespace Client2012 {
// First full ProfileFeed2012 snapshot. The 98 and 9A lists have independent
// keys. Password boxes belong to the separate 9D progression message.
struct Stock {
    struct Item : Interface<Item,43> {
        static constexpr const char *name = "InventoryItem";
        static constexpr int source = 139;
        using Record = ClientItems::Record;
        Record *definition;
        int key, amount, expires;
        bool active;

        Item(Record *record,int instance,int quantity,int end,bool enabled)
            : definition(record),key(instance),amount(quantity),expires(end),active(enabled) {
            bind(0,&isBag); bind(1,&isDefault);
            for (int index : {2,3,4,5,32,34}) bind(index,&absent);
            bind(6,&slot); bind(7,&instanceKey); bind(8,&field<0>);
            bind(9,&field<6>); bind(10,&field<7>); bind(11,&weapon);
            bind(12,&localized<1>); bind(13,&expiry);
            bind(14,&remaining<false>); bind(15,&remaining<true>);
            bind(16,&recordValue<5>); bind(17,&recordValue<6>); bind(18,&recordValue<7>);
            bind(19,&recordOf); bind(20,&field<4>); bind(21,&resource); bind(22,&className);
            bind(23,&localized<9>); bind(24,&localized<14>); bind(25,&enabledItem);
            bind(26,&period); bind(27,&quantityOf); bind(28,&field<8>); bind(29,&rating);
            bind(30,&field<26>); bind(31,&basket); bind(33,&hasBox); bind(35,&zero);
            bind(36,&broadcast); bind(37,&recyclable); bind(38,&enhanceable);
            bind(39,&zero); bind(40,&enhancement); bind(41,&zero); bind(42,&zero);
        }

        static bool __fastcall isBag(Item *s,void *) { return s->key < 0x40000; }
        static bool __fastcall isDefault(Item *s,void *) { return s->key >= 0x40000; }
        static bool __fastcall absent(Item *,void *) { return false; }
        static int __fastcall slot(Item *s,void *) { return s->key & 0xffff; }
        static int __fastcall instanceKey(Item *s,void *) { return s->key; }
        static int __fastcall quantityOf(Item *s,void *) { return s->amount; }
        static int __fastcall expiry(Item *s,void *) { return s->expires; }
        static bool __fastcall enabledItem(Item *s,void *) { return s->active; }
        static int __fastcall zero(Item *,void *) { return 0; }
        static int __fastcall enhancement(Item *,void *,unsigned) { return 0; }
        static Record *__fastcall recordOf(Item *s,void *) { return s->definition; }
        template<int N> static int __fastcall field(Item *s,void *) { return s->definition->fields[N]; }
        template<int N> static int __fastcall recordValue(Item *s,void *) {
            return method<int (__thiscall *)(void *)>(s->definition,N)(s->definition);
        }
        static bool __fastcall weapon(Item *s,void *) { return s->definition->fields[4]<6; }
        static const char *__fastcall resource(Item *s,void *) { return s->definition->resource.c_str(); }
        static const char *__fastcall className(Item *s,void *) { return s->definition->className.c_str(); }
        template<int N> static const wchar_t *__fastcall localized(Item *s,void *) {
            return Record::localized<N>(s->definition,nullptr);
        }
        static Record::StringResult *__fastcall basket(Item *s,void *,Record::StringResult *out) {
            return Record::basket(s->definition,nullptr,out);
        }
        static int __fastcall rating(Item *s,void *,unsigned fieldIndex,unsigned variant) {
            return Record::rating(s->definition,nullptr,fieldIndex,variant);
        }
        static bool __fastcall period(Item *s,void *) { return Record::period(s->definition,nullptr); }
        bool equipPistol(std::time_t now) const {
            if (!active || amount<1 || definition->fields[4]!=1) return false;
            const int id=definition->fields[0];
            return id==4 ? key==4 && expires>0 && expires>now : id==6 && key==0x40003 && !expires;
        }
        // Only the ordinary decoder in the local 9A snapshot is spendable.
        static bool __fastcall hasBox(Item *s,void *) { return s->definition->fields[0]==165; }
        static bool __fastcall broadcast(Item *s,void *) { return Record::broadcast(s->definition,nullptr); }
        static bool __fastcall recyclable(Item *s,void *) {
            return isBag(s,nullptr) && Record::recyclable(s->definition,nullptr) &&
                (!period(s,nullptr) || s->expires!=0);
        }
        static int __fastcall enhanceable(Item *s,void *) {
            return isBag(s,nullptr) ? s->definition->fields[41] : 0;
        }

        // Only substitute the integer placeholders in the client's own
        // localized quantity/date labels. Never use a resource as a printf format.
        static std::wstring numbers(std::wstring_view format,std::initializer_list<int> values) {
            std::wstring text;
            auto value=values.begin();
            for (size_t i=0;i<format.size();++i) {
                if (format[i]!=L'%') { text+=format[i]; continue; }
                if (++i==format.size()) throw "Incomplete inventory format";
                if (format[i]==L'%') { text+=L'%'; continue; }
                const wchar_t pad=format[i]==L'0'?L'0':L' ';
                size_t width=0;
                while (i<format.size() && format[i]>=L'0' && format[i]<=L'9') {
                    width=10*width+(format[i++]-L'0');
                    if (width>16) throw "Excess inventory field width";
                }
                if (i==format.size() || (format[i]!=L'd' && format[i]!=L'u' && format[i]!=L'i') ||
                    value==values.end()) throw "Unexpected inventory format";
                auto digits=std::to_wstring(*value++);
                if (width>digits.size()) text.append(width-digits.size(),pad);
                text+=digits;
            }
            if (value!=values.end()) throw "Missing inventory format field";
            return text;
        }
        template<bool compact> static wchar_t *__fastcall remaining(Item *s,void *,wchar_t *out,int capacity) {
            if (!out || capacity<=0) throw "Invalid inventory text buffer";
            auto label=[&](const char *base) {
                return s->definition->translate(std::string(base)+(compact?"_Short":""));
            };
            std::wstring text;
            if (!period(s,nullptr)) {
                text=numbers(label("CSO_Item_Remain_Amount_Format"),{s->amount});
            } else if (s->active && s->expires) {
                const __time64_t epoch=s->expires;
                std::tm date{};
                if (_localtime64_s(&date,&epoch)) throw "Invalid inventory expiration";
                text=numbers(label("CSO_Item_Active_And_ExpireTime_Format"),
                             {date.tm_year+1900,date.tm_mon+1,date.tm_mday});
            } else if (s->active) {
                text=s->definition->translate("CSO_Item_Active_Format");
            } else if (s->expires) {
                text=numbers(label("CSO_Item_Remain_Time_Format"),{s->expires});
            }
            const auto count=(std::min)(text.size(),static_cast<size_t>(capacity-1));
            std::copy_n(text.data(),count,out);
            out[count]=0;
            return out;
        }

        // Same ordering as the original inventory refresh for the two
        // supported sources. Weapon classes precede characters and supplies.
        unsigned order() const {
            const int category=definition->fields[4],team=definition->fields[7];
            unsigned rank=key & 0xffff;
            if (category>=1 && category<=6) rank+=0x40000000u+(7-category)*0x02000000u;
            else if (category==11) rank+=0x40000000u;
            else if (category==7) rank+=0x20000000u;
            if (team>=0 && team<=2) rank+=(3-team)*0x00800000u;
            return rank;
        }
    };

    void load(ClientItems &table,const BYTE *defaults,size_t dsize,const BYTE *bag,size_t bsize) {
        if (!entries.empty()) throw "Inventory snapshot already loaded";
        constexpr int starter[]={49,36,6,161,31};
        Stock next;
        auto read=[&](const BYTE *packet,size_t size,bool basic) {
            if (!packet || size<3 || packet[0]!=(basic?0x98:0x9a)) throw "Missing inventory snapshot";
            const size_t count=word(packet+1);
            if ((basic && count!=5) || count>table.definitions.size() || size!=3+21*count)
                throw "Invalid inventory snapshot length";
            for (size_t i=0;i<count;++i) {
                const BYTE *row=packet+3+i*21;
                const int slot=word(row),id=word(row+3),amount=word(row+5);
                const unsigned end=dword(row+13);
                const bool decoder=id==165;
                if (row[2]!=1 || !amount || id<1 || id>9999 || id==166 || row[7]!=(decoder?0:1) ||
                    row[8] || dword(row+9) || dword(row+17) || end>0x7fffffffu)
                    throw "Invalid inventory snapshot record";
                if (basic) {
                    if (slot!=static_cast<int>(i)+1 || id!=starter[i] || amount!=1 || end)
                        throw "Invalid starter inventory";
                } else if (decoder ? (slot<0x4000 || slot>0x7fff || end) : slot!=id) {
                    throw "Invalid inventory instance key";
                }
                auto *record=ClientItems::lookup<1>(&table,nullptr,id);
                if (!record || next.byItem(id)) throw "Unknown or duplicate inventory definition";
                if (end && !ClientItems::Record::period(record,nullptr)) throw "Unexpected expiration on quantity item";
                const int key=basic?0x40000+slot:slot;
                auto [it,fresh]=next.entries.try_emplace(key,record,key,amount,static_cast<int>(end),row[7]!=0);
                if (!fresh) throw "Duplicate inventory key";
                next.items.emplace(id,&it->second);
                next.order.push_back(&it->second);
            }
        };
        read(defaults,dsize,true);
        read(bag,bsize,false);
        std::stable_sort(next.order.begin(),next.order.end(),[](const Item *a,const Item *b) {
            return a->order()>b->order();
        });
        entries.swap(next.entries);
        items.swap(next.items);
        order.swap(next.order);
    }
    void *byKey(int key) {
        auto it=entries.find(key);
        return it==entries.end()?nullptr:&it->second;
    }
    void *byItem(int item) {
        auto it=items.find(item);
        return it==items.end()?nullptr:it->second;
    }
    void *each(bool (__cdecl *visitor)(void *,void *),void *context,bool subset) {
        if (!visitor) throw "Missing inventory visitor";
        // [20] is limited to type 1, distinct from both 98 (4) and 9A (0).
        if (!subset) for (auto *entry:order) if (!visitor(entry,context)) return entry;
        return nullptr;
    }
private:
    static int word(const BYTE *p) { return p[0] | (int(p[1])<<8); }
    static unsigned dword(const BYTE *p) { return unsigned(word(p)) | (unsigned(word(p+2))<<16); }
    std::map<int,Item> entries;
    std::map<int,Item *> items;
    std::vector<Item *> order;
};
} // namespace Client2012
