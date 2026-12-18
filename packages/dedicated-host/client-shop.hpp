#pragma once
#include "client-items.hpp"
#include "client-menu.hpp"

namespace Client2012 {
// Engine service 153 exposes five single-item offers priced in personal points.
struct ItemShop : Interface<ItemShop,32> {
    static constexpr const char *name = "ItemShop";
    static constexpr int source = 153;
    std::vector<void *> panels;
    unsigned requestedOffer = 0;
    int requestedItem = 0;

    // The native panel reads this expanded layout directly. Wire options
    // are only 22 bytes and have a different field order.
    struct Option {
        short days, quantity;
        unsigned offerId, price, extraA, extraB, extraC;
        bool flag;
    };
    struct Data {
        int productId, currency, count;
        Option options[4];
    };
    static_assert(sizeof(Option)==0x1c && offsetof(Option,offerId)==4 && offsetof(Option,flag)==0x18);
    static_assert(sizeof(Data)==0x7c && offsetof(Data,options)==0xc);

    // In the pinned relation_product_ver2.csv these products inherit all
    // display fields from item.csv and have no ads or separate image name.
    template<class Owner, size_t Count> struct ItemView : Interface<Owner,Count> {
        static constexpr int source = 153;
        template<int Column> static int __fastcall field(Owner *s,void *) {
            return s->definition()->fields[Column];
        }
        template<int Slot> static const wchar_t *__fastcall label(Owner *s,void *) {
            return ClientItems::Record::localized<Slot>(s->definition(),nullptr);
        }
        static const char *__fastcall resource(Owner *s,void *) { return s->definition()->resource.c_str(); }
        static const char *__fastcall noAd(Owner *,void *) { return ""; }
        static int __fastcall zero(Owner *,void *) { return 0; }
        static ClientItems::Record *__fastcall item(Owner *s,void *) { return s->definition(); }
        ItemView(size_t adSlot,size_t itemSlot) {
            this->bind(0,&field<0>); // relation ID equals item ID for these five entries
            this->bind(1,&field<7>); this->bind(2,&field<4>); this->bind(3,&resource);
            this->bind(4,&field<8>); this->bind(5,&label<1>); this->bind(6,&label<9>);
            this->bind(adSlot,&noAd); this->bind(adSlot+1,&noAd);
            this->bind(adSlot+2,&resource); this->bind(adSlot+3,&zero);
            this->bind(itemSlot,&field<0>); this->bind(itemSlot+1,&item);
        }
    };
    struct RelationRecord : ItemView<RelationRecord,16> {
        static constexpr const char *name = "RelationRecord";
        ClientItems::Record *record = nullptr;
        int relationId = 0, sortOrder = 0;
        ClientItems::Record *definition() { return record; }
        static int __fastcall id(RelationRecord *s,void *) { return s->relationId; }
        static int __fastcall order(RelationRecord *s,void *) { return s->sortOrder; }
        RelationRecord() : ItemView(9,14) {
            bind(0,&id);
            bind(7,&order); bind(8,&zero); bind(13,&field<28>);
        }
    };
    struct Product : ItemView<Product,19> {
        static constexpr const char *name = "RelationProduct";
        RelationRecord relation;
        Data data{};
        ClientItems::Record *definition() { return relation.record; }
        static Data *__fastcall details(Product *s,void *) { return &s->data; }
        static bool __fastcall clan(Product *s,void *) { return s->definition()->fields[28]==1; }
        static bool __fastcall restricted(Product *,void *) { return false; }
        static RelationRecord *__fastcall metadata(Product *s,void *) { return &s->relation; }
        Product() : ItemView(10,16) {
            bind(7,&details); bind(8,&clan);
            bind(9,&zero); bind(14,&restricted); // extraC is validated as zero
            bind(18,&metadata);
        }
    };
    struct RelationTable : Interface<RelationTable,2> {
        static constexpr const char *name = "RelationProductTable";
        static constexpr int source = 153;
        ItemShop *shop;
        static void __fastcall ensure(RelationTable *,void *) {} // populated together with the products
        static RelationRecord *__fastcall lookup(RelationTable *s,void *,int id) {
            auto *product = find(s->shop,nullptr,id);
            if (product) return &product->relation;
            auto prize=s->shop->prizes.find(id);
            return prize==s->shop->prizes.end() ? nullptr : &prize->second;
        }
        explicit RelationTable(ItemShop *s) : shop(s) { bind(0,&ensure); bind(1,&lookup); }
    } relations{this};

    // Wire order and economics match rules.shop. sortOrder comes from the
    // same-build relation table. Never sort or relocate the objects themselves.
    struct Rule { int id; unsigned price; short days; int sortOrder; };
    static constexpr std::array<Rule,5> rules{{
        {4,50,3,54}, {15,100,10,59}, {21,100,10,57}, {14,250,30,61}, {12,500,-1,44}
    }};
    std::array<Product,rules.size()> products;
    std::array<Product *,rules.size()> display{};
    std::map<int,RelationRecord> prizes;

    void loadPrizes(const ClientItems::PrizeList &pool) {
        for (const auto &prize:pool.rows) {
            if (!prize.item) continue; // This build has no item mapping for 10013.
            auto &record=prizes.try_emplace(prize.product).first->second;
            record.relationId=prize.product;
            record.record=prize.item;
        }
    }

    template<class T> static T read(const BYTE *p) {
        T value;
        std::memcpy(&value,p,sizeof(value)); // little-endian x86, unaligned fields
        return value;
    }
    void load(ClientItems &items,const BYTE *packet,size_t length) {
        constexpr size_t stride = 28;
        if (!packet || length!=3+stride*rules.size() || packet[0]!=0x48 || packet[1] || packet[2]!=rules.size())
            throw "Invalid local shop packet";
        std::array<Data,rules.size()> next{};
        std::array<ClientItems::Record *,rules.size()> records{};
        for (size_t i=0;i<rules.size();++i) {
            const auto &rule = rules[i];
            const BYTE *p = packet+3+stride*i;
            const auto offer = read<unsigned>(p+6);
            if (read<int>(p)!=rule.id || p[4]!=1 || p[5]!=1 || offer<100000 ||
                read<short>(p+10)!=rule.days || p[12] || p[13] || p[14] ||
                read<unsigned>(p+15)!=rule.price || read<unsigned>(p+19) || read<unsigned>(p+23) || p[27])
                throw "Invalid local shop option";
            for (size_t j=0;j<i;++j)
                if (next[j].options[0].offerId==offer) throw "Duplicate local shop offer";
            records[i] = ClientItems::lookup<1>(&items,nullptr,rule.id);
            if (!records[i]) throw "Missing shop item definition";
            next[i] = {rule.id,1,1,{{rule.days,0,offer,rule.price}}};
        }
        // Commit after validating the entire list. Both the panel's Product*
        // and the buying dialog's Data* remain valid across quote rotation.
        for (size_t i=0;i<rules.size();++i) {
            auto &product = products[i];
            product.relation.record = records[i];
            product.relation.relationId = rules[i].id;
            product.relation.sortOrder = rules[i].sortOrder;
            product.data = next[i];
            display[i] = &product;
        }
        std::sort(display.begin(),display.end(),[](const Product *a,const Product *b) {
            if (a->relation.sortOrder!=b->relation.sortOrder) return a->relation.sortOrder>b->relation.sortOrder;
            return a->data.productId<b->data.productId;
        });
        requestedOffer = 0;
        requestedItem = 0;
    }

    using Visitor = bool (__cdecl *)(Product *,void *);
    static void __fastcall receive(ItemShop *s,void *,void *p) { s->panels.push_back(p); }
    static bool __fastcall empty(ItemShop *s,void *) { return !s->display.front(); }
    static Product *__fastcall enumerate(ItemShop *s,void *,Visitor visit,void *context) {
        if (!empty(s,nullptr))
            for (auto *product : s->display) if (!visit(product,context)) return product;
        return nullptr;
    }
    static Product *__fastcall find(ItemShop *s,void *,int id) {
        for (auto *p : s->display) if (p && p->data.productId==id) return p;
        return nullptr;
    }
    static Product *__fastcall byOffer(ItemShop *s,void *,unsigned offer) {
        for (auto *p : s->display) if (p && p->data.options[0].offerId==offer) return p;
        return nullptr;
    }
    static void __fastcall buy(ItemShop *s,void *,unsigned offer) {
        auto *p = byOffer(s,nullptr,offer);
        if (!p || s->requestedOffer) throw "Unexpected shop selection";
        s->requestedOffer = offer;
        s->requestedItem = p->data.productId;
    }
    static RelationTable *__fastcall tableFor(ItemShop *s,void *) { return &s->relations; }
    ItemShop() {
        bind(5,&receive); bind(6,&enumerate); bind(7,&empty); bind(8,&find);
        bind(9,&byOffer); bind(14,&buy); bind(18,&tableFor);
    }
    void refresh() {
        using Update = void (__thiscall *)(void *);
        // A callback can register another panel and grow the vector.
        for (size_t i=0;i<panels.size();++i) {
            void *p = panels[i];
            method<Update>(p,0)(p);
        }
    }
    // The game reads the decoded string and the empty list of auto-buy
    // suggestions synchronously. Deliver after its confirmation handler returns.
    struct Reply {
        bool ok;
        const char *begin, *end, *limit;
        const int *items, *itemsEnd, *itemsLimit;
    };
    static_assert(offsetof(Reply,begin)==4 && offsetof(Reply,items)==0x10 && sizeof(Reply)==0x1c);
    void receipt(bool ok,const char *hint) {
        if (!hint) hint = "";
        const char *end = hint+std::strlen(hint);
        const Reply reply{ok,hint,end,end+1,nullptr,nullptr,nullptr};
        using Notify = void (__thiscall *)(void *,const Reply *);
        for (size_t i=0;i<panels.size();++i) {
            void *p = panels[i];
            method<Notify>(p,1)(p,&reply);
        }
    }
};
} // namespace Client2012
