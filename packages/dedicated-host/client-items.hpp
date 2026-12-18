#pragma once
#include "client-surface.hpp"
#include <bcrypt.h>
#include <charconv>
#include <string_view>
#pragma comment(lib, "bcrypt.lib")

namespace Client2012 {
// Same-build read-only item definitions, independent of the player's inventory.
// Keep records and strings valid for the full lifetime of all GameUI panels.
struct ClientItems : Interface<ClientItems,7> {
    static constexpr const char *name = "ItemTable";
    static constexpr int source = 146;
    using Row = std::array<std::string,42>;
    void *local = nullptr; // VGUI_Localize003
    void *(__cdecl *allocate)(size_t) = nullptr; // same-build GameUI string owner
    unsigned reads = 0, misses = 0;
    static int number(std::string_view text) {
        if (text.empty()) return 0;
        while (!text.empty() && text.front() == ' ') text.remove_prefix(1);
        while (!text.empty() && text.back() == ' ') text.remove_suffix(1);
        int value = 0;
        const auto *end = text.data() + text.size();
        const auto result = std::from_chars(text.data(),end,value);
        if (result.ec != std::errc{} || result.ptr != end || value < 0)
            throw "Invalid item CSV number";
        return value;
    }
    static void verifyTable(std::vector<BYTE> &bytes,size_t length,const BYTE (&digest)[32]) {
        BYTE hash[32]{};
        if (bytes.size()!=length || BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,
            bytes.data(),static_cast<ULONG>(bytes.size()),hash,sizeof(hash))<0 ||
            std::memcmp(hash,digest,sizeof(hash))) throw "Unexpected 2012 item table";
    }
    struct Record : Interface<Record,28> {
        static constexpr const char *name = "ItemTableRecordImpl";
        static constexpr int source = 146;
        ClientItems *owner;
        std::array<int,42> fields{};
        std::string resource, className, box, model;
        std::array<std::vector<int>,5> ratings;
        std::map<std::string, std::wstring> translations;
        Record(ClientItems *tableOwner, const Row &row)
            : owner(tableOwner),resource(row[2]),className(row[3]),box(row[29]),model(row[36]) {
            for (auto i : {0,4,5,6,7,8,26,27,28,37,38,41}) fields[i] = number(row[i]);
            if (!resource.empty() && resource.front()=='#') resource.erase(0,1);
            if (resource.empty() || className.empty()) throw "Missing item identifiers";
            for (size_t i = 0; i < ratings.size(); ++i) {
                std::string_view value(row[21+i]);
                if (value.empty()) ratings[i].push_back(0);
                while (!value.empty()) {
                    auto pos = value.find(',');
                    ratings[i].push_back(number(value.substr(0,pos)));
                    if (pos == std::string_view::npos) break;
                    value.remove_prefix(pos+1);
                }
            }
            bind(0,&field<0>); bind(1,&localized<1>); bind(2,&modeTitle);
            bind(3,&field<6>); bind(4,&field<7>); bind(5,&valid);
            bind(6,&gameId<false>); bind(7,&gameId<true>); bind(8,&field<8>);
            bind(9,&localized<9>); bind(10,&field<4>); bind(11,&stringField<&Record::resource>);
            bind(12,&stringField<&Record::className>); bind(13,&localized<13>); bind(14,&localized<14>);
            bind(15,&period); bind(16,&rating); bind(17,&variants); bind(18,&field<26>);
            bind(19,&basket); bind(20,&field<28>); bind(21,&boxName); bind(23,&broadcast);
            bind(24,&stringField<&Record::model>); bind(25,&field<37>); bind(26,&recyclable);
            bind(27,&field<41>);
        }
        template<int N> static int __fastcall field(Record *s,void *) { return s->fields[N]; }
        struct StringResult { char *data,*end,*limit; };
        static StringResult *__fastcall basket(Record *s,void *,StringResult *result) {
            const auto path=std::string("gfx/vgui/basket/")+s->resource;
            if (!s->owner->allocate || path.size()>=160) throw "Invalid native basket path";
            // Native GameUI releases larger buffers through the shared heap.
            auto *data=static_cast<char *>(s->owner->allocate(160));
            if (!data) throw "Cannot allocate native basket path";
            std::memcpy(data,path.c_str(),path.size()+1);
            *result={data,data+path.size(),data+160};
            return result;
        }
        static int __fastcall valid(Record *, void *) { return 1; }
        template<bool character> static int __fastcall gameId(Record *s, void *) {
            return (s->fields[4]==7)==character ? s->fields[5] : 0;
        }
        template<std::string Record::*Member>
        static const char *__fastcall stringField(Record *s,void *) { return (s->*Member).c_str(); }
        static const char *__fastcall boxName(Record *s,void *) {
            // This host's earned decoder uses the pinned DecoderA reward set.
            return s->fields[0]==165 ? "DecoderA" : s->box.c_str();
        }
        const wchar_t *translate(const std::string &key) {
            if (!owner->local) throw "Missing item localization service";
            auto [it, fresh] = translations.try_emplace(key);
            if (fresh) {
                using Find = const wchar_t *(__thiscall *)(void *,const char *);
                auto value = method<Find>(owner->local,3)(owner->local,it->first.c_str());
                if (!value) throw "Item localization lookup failed";
                it->second = value;
            }
            return it->second.c_str();
        }
        template<int Slot> static const wchar_t *__fastcall localized(Record *s,void *) {
            constexpr auto prefix = Slot == 1 ? "CSO_Item_Name_" : Slot == 9 ? "CSO_Item_Desc_" :
                                   Slot == 13 ? "CSO_Item_Action_" : "CSO_Item_Usage_";
            return s->translate(prefix + s->resource);
        }
        static const wchar_t *__fastcall modeTitle(Record *s,void *,int type) {
            return s->translate("CSO_Item_Name_Mode" + std::to_string(static_cast<long long>(type)+1));
        }
        static bool __fastcall period(Record *s,void *) { return s->fields[27] == 1; }
        static bool __fastcall broadcast(Record *s,void *) { return s->fields[0] == 72 || s->fields[0] == 204; }
        static bool __fastcall recyclable(Record *s,void *) { return s->fields[38] > 0; }
        static int __fastcall rating(Record *s,void *,unsigned fieldIndex,unsigned variant) {
            if (fieldIndex >= s->ratings.size()) return 0;
            const auto &values = s->ratings[fieldIndex];
            return variant < values.size() ? values[variant] : 0;
        }
        static int __fastcall variants(Record *s,void *) {
            size_t count = 0;
            for (const auto &list : s->ratings) count = (std::max)(count,list.size());
            return static_cast<int>(count);
        }
    };
    std::map<int,Record> definitions;
    std::array<std::map<int,Record *>,2> inGame;
    std::vector<Record *> boxes;
    struct Prize : Interface<Prize,6> {
        static constexpr const char *name="ItemBoxReward";
        int product=0, grade=0;
        Record *item=nullptr;
        static int __fastcall productId(Prize *s,void *) { return s->product; }
        static int __fastcall effect(Prize *s,void *) { return s->grade; }
        Prize() { bind(0,&productId); bind(5,&effect); }
    };
    struct PrizeList : Interface<PrizeList,4> {
        static constexpr const char *name="ItemBox";
        std::array<Prize,50> rows;
        bool loaded=false;
        static unsigned __fastcall count(PrizeList *s,void *) { return static_cast<unsigned>(s->rows.size()); }
        static Prize *__fastcall row(PrizeList *s,void *,unsigned i) {
            return i<s->rows.size() ? &s->rows[i] : nullptr;
        }
        PrizeList() { bind(2,&count); bind(3,&row); }
    };
    struct PrizeTable : Interface<PrizeTable,1> {
        static constexpr const char *name="ItemBoxTable";
        PrizeList decoder;
        static PrizeList *__fastcall find(PrizeTable *s,void *,const char *key) {
            return s->decoder.loaded && key && !std::strcmp(key,"DecoderA") ? &s->decoder : nullptr;
        }
        PrizeTable() { bind(0,&find); }
    } prizes;
    ClientItems() {
        bind(0,&ensure); bind(1,&lookup<1>); bind(2,&lookup<2>); bind(3,&lookup<3>);
        bind(4,&prizeTable);
        bind(5,&boxCount); bind(6,&boxAt);
    }
    static PrizeTable *__fastcall prizeTable(ClientItems *s,void *) { return &s->prizes; }
    static void __fastcall ensure(ClientItems *s, void *) {
        if (s->definitions.size()!=595) throw "Original item table not loaded";
    }
    template<int Slot> static Record *__fastcall lookup(ClientItems *s,void *,int id) {
        ++s->reads;
        if constexpr (Slot == 1) {
            auto it = s->definitions.find(id);
            if (it != s->definitions.end()) return &it->second;
        } else {
            const auto &index = s->inGame[Slot - 2];
            auto it = index.find(id);
            if (it != index.end()) return it->second;
        }
        ++s->misses;
        return nullptr;
    }
    static int __fastcall boxCount(ClientItems *s,void *) { return static_cast<int>(s->boxes.size()); }
    static Record *__fastcall boxAt(ClientItems *s,void *,unsigned i) {
        return i < s->boxes.size() ? s->boxes[i] : nullptr;
    }
    template<size_t Width,class Visit> static size_t readRows(const std::vector<BYTE> &bytes,Visit visit) {
        size_t row=0,column=0;
        std::array<std::string,Width> fields;
        bool quoted=false;
        for (size_t i=0;i<=bytes.size();++i) {
            const char c=i==bytes.size() ? '\n' : static_cast<char>(bytes[i]);
            if (c=='"') { quoted=!quoted; continue; }
            if (!quoted && c=='\r') continue;
            if (!quoted && c==',') {
                if (++column>=fields.size()) throw "Excess item CSV columns";
                continue;
            }
            if (!quoted && c=='\n') {
                if (!column && fields[0].empty()) continue;
                if (column+1!=fields.size()) throw "Missing item CSV columns";
                visit(row++,fields);
                column=0;
                for (auto &field:fields) field.clear();
                continue;
            }
            fields[column].push_back(c);
        }
        if (quoted) throw "Unclosed item CSV quote";
        return row;
    }
    void load(ReadFileBytes reader) {
        if (!definitions.empty()) throw "Cannot reload item definitions in use";
        auto bytes = reader("Resource/item.csv");
        static constexpr BYTE digest[32] = {
            0xec,0x17,0xdd,0x52,0x3d,0x61,0x90,0x35,0xe8,0x62,0x35,0xf7,0x3b,0x80,0xf2,0x0e,
            0xab,0x98,0x7c,0x13,0x6d,0x6e,0x47,0x5a,0xed,0xe9,0x40,0x56,0x4e,0x20,0xf5,0x35};
        verifyTable(bytes,66499,digest);
        const auto count=readRows<42>(bytes,[&](size_t row,const Row &fields) {
            if (row<2) return;
            const int id=number(fields[0]);
            auto [it,fresh]=definitions.try_emplace(id,this,fields);
            if (!id || !fresh) throw "Bad item ID";
            auto &record=it->second;
            const int key=record.fields[5];
            if (key) inGame[record.fields[4]==7 ? 1 : 0].try_emplace(key,&record);
            if (!record.box.empty()) boxes.push_back(&record);
        });
        if (count!=597 || boxes.size()!=1 || boxes[0]->fields[0]!=173) throw "Invalid item CSV records";
        ensure(this,nullptr);
        std::printf("GameUI: 2012 item table entries=%zu boxes=%zu\n", definitions.size(), boxes.size());
    }

    void loadPrizes(const ReadFileBytes &reader) {
        auto &pool=prizes.decoder;
        if (pool.loaded) throw "Cannot reload decoder rewards in use";
        static constexpr BYTE boxHash[32]={
            0xdb,0xd5,0x47,0xce,0xea,0x2a,0x60,0x4e,0xff,0xc0,0x25,0x63,0x90,0x1b,0x1b,0x49,
            0xac,0x8e,0x44,0x97,0x32,0x11,0x40,0x20,0x0c,0x37,0xd1,0x4a,0x8a,0x36,0x17,0x4e};
        static constexpr BYTE relationHash[32]={
            0xc8,0xa6,0x81,0xf5,0xdd,0x23,0x27,0x34,0xb3,0x36,0x7d,0xa1,0xe0,0x17,0x33,0xf6,
            0xee,0x94,0x84,0xd1,0xdd,0x47,0x2e,0xe6,0xfb,0x64,0xdd,0x4b,0x5f,0x62,0x68,0x69};
        auto boxesBytes=reader("Resource/itemBox.csv");
        auto relationBytes=reader("Resource/relation_product_ver2.csv");
        verifyTable(boxesBytes,1186,boxHash);
        verifyTable(relationBytes,17530,relationHash);
        std::map<int,Prize *> byProduct;
        const auto boxesCount=readRows<6>(boxesBytes,[&](size_t row,const auto &fields) {
            if (row<2) return;
            if (fields[0]!="DecoderA") throw "Unexpected reward group";
            auto &prize=pool.rows.at(row-2);
            prize.product=number(fields[1]);
            if (prize.product!=10013 && (fields[2]!="-1" || fields[3]!="0"))
                throw "Unexpected original reward period";
            prize.grade=number(fields[4]);
            if (!prize.product || (prize.grade!=3 && prize.grade!=4) ||
                !byProduct.emplace(prize.product,&prize).second) throw "Invalid original reward";
        });
        unsigned mapped=0;
        const auto relationCount=readRows<11>(relationBytes,[&](size_t row,const auto &fields) {
            if (!row) return;
            auto found=byProduct.find(number(fields[0]));
            if (found==byProduct.end()) return;
            const int id=number(fields[1]);
            if (found->first==10013 && !id) return;
            auto *item=lookup<1>(this,nullptr,id);
            if (!item || found->second->item) throw "Invalid original prize relation";
            found->second->item=item;
            ++mapped;
        });
        if (boxesCount!=52 || relationCount!=689 || mapped!=49) throw "Missing original prize relations";
        pool.loaded=true;
    }
};
} // namespace Client2012
