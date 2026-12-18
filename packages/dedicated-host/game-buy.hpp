#pragma once
// Inside Game2012. Resolve the original game's default buy lists and keep
// inventory identifiers separate from battle identifiers.
struct BuyMenu {
    struct Knife { int index, battleId, item; unsigned modes, restrictions; const char *name; };
    Knife knife{0,4000,161,~0u,~0u,"knife_Normal"};
    struct Item { std::string token, type; int category, battleId, team; };
    std::map<int,Item> items;
    std::map<std::string,int> teams;
    std::array<int,5> initial{};
    std::array<std::vector<int>,2> basicClasses;
    std::map<int,int> classItems;
    static int number(const std::string &s) {
        if (s.empty() || s.size()>7 || s.find_first_not_of("0123456789")!=std::string::npos)
            throw "Invalid buy menu value";
        return std::atoi(s.c_str());
    }
    template<class Fn> static void rows(const char *path, int skip, Fn fn) {
        const auto *data = assets->find(path);
        if (!data) throw "Missing original buy table";
        std::istringstream stream(std::string(data->begin(),data->end()));
        std::string line;
        while (std::getline(stream,line)) {
            if (!line.empty() && line.back()=='\r') line.pop_back();
            if (skip>0) { --skip; continue; }
            if (line.empty() || line[0]==';') continue;
            std::istringstream fields(line);
            std::vector<std::string> row;
            for (std::string value; std::getline(fields,value,',');) row.push_back(std::move(value));
            fn(row);
        }
    }
    void load() {
        rows("resource/item.csv",2,[&](const auto &row) {
            if (row.size()<8 || (row[3]!="Class" && row[3]!="Equipment")) return;
            const int id = number(row[0]);
            if (id > 161) return;
            items.emplace(id,Item{row[2],row[3],number(row[4]),number(row[5]),number(row[7])});
        });
        rows("resource/DefaultItems.csv",1,[&](const auto &row) {
            if (row.size()!=6 || initial[0]) throw "Invalid default loadout";
            for (size_t i=0; i<initial.size(); ++i) initial[i] = number(row[i]);
        });
        if (initial != std::array<int,5>{49,36,6,161,31}) throw "Unreviewed starter items";
        for (int id : initial) if (!items.count(id)) throw "Missing starter item";
        rows("resource/default_buy_menu.csv",2,[&](const auto &row) {
            if (row.size()!=16) throw "Unexpected buy menu width";
            for (size_t col=0; col<row.size(); ++col) {
                const int id = number(row[col]);
                if (!id || !items.count(id)) continue;
                const auto &item = items.at(id);
                if (item.type == "Class" && (col == 6 || col == 13)) {
                    const unsigned side = col==6 ? 0u : 1u;
                    if (item.category!=7 || item.team!=static_cast<int>(side)+1) throw "Wrong class team";
                    if (basicClasses[side].size() < 5) {
                        basicClasses[side].push_back(item.battleId);
                        classItems.emplace(item.battleId,id);
                    }
                }
                if (item.type != "Equipment") continue;
                const int team = col < 7 || col == 14 ? 1 : 2;
                if (item.team && team != item.team) throw "Equipment team mismatch";
                if (item.category<=5) {
                    if (const auto *weapon = services->weapons.byId(item.battleId)) teams[weapon->name] |= team;
                } else if (item.category==6) {
                    const char *aliases[]{"vest","vesthelm","flash","hegren","sgren","defuser","nvgs"};
                    const unsigned i = static_cast<unsigned>(item.battleId-2000);
                    if (i < std::size(aliases)) teams[aliases[i]] |= team;
                } else if (item.category == 11 && id==knife.item && item.battleId==knife.battleId)
                    teams[knife.name] |= team;
            }
        });
        if (basicClasses[0] != std::vector<int>{2,3,4,8,10} ||
            basicClasses[1] != std::vector<int>{1,5,7,6,11}) throw "Unexpected default character lists";
        if (teams[knife.name]!=3 || teams["k1a"]!=2 || teams["usp"]!=3)
            throw "Unexpected default equipment masks";
    }
};
