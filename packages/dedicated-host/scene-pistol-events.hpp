#pragma once
#include <map>
#include <string>

namespace Scene2012 {
class PistolEvents {
    int uspEvent, deagleEvent=0;
public:
    static constexpr int usp=16, deagle=26;
    static constexpr const char *deagleScript="events/deagle.sc";

    explicit PistolEvents(const std::map<std::string,int> &events) : uspEvent(events.at("events/usp.sc")) {
        const auto found=events.find(deagleScript);
        if (found!=events.end()) deagleEvent=found->second;
    }
    bool hasDeagle() const { return deagleEvent>0; }
    int weapon(int event) const {
        if (event==uspEvent) return usp;
        if (hasDeagle() && event==deagleEvent) return deagle;
        return 0;
    }
};
}
