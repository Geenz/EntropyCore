#include "OverloadDispatch.h"
#include "fixture.h"
#include <cstdio>

int main()
{
    fixture::DefaultToken token(29);
    auto* foreignToken = reinterpret_cast<fixture_DefaultToken*>(&token);
    const int chosen = fixture_choose(0);
    const int chosenDefault = fixture_chooseDefault(3, foreignToken);
    if (chosen != 22 || chosenDefault != 32) {
        std::printf("choose=%d chooseDefault=%d\n", chosen, chosenDefault);
        return 1;
    }
    fixture_Probe* probe = fixture_Probe_new();
    if (!probe)
        return 2;
    const int value = fixture_Probe_value(probe);
    const int qualified = fixture_Probe_qualified(probe);
    const int virtualValue = fixture_Probe_virtualValue(probe);
    const int defaultValue = fixture_Probe_defaultValue(probe, foreignToken);
    if (value != 22 || qualified != 33 || virtualValue != 44 || defaultValue != 29) {
        std::printf("value=%d qualified=%d virtual=%d default=%d\n", value, qualified, virtualValue, defaultValue);
        return 2;
    }
    fixture_Probe_remember(probe, 77);
    if (fixture_Probe_remembered(probe) != 77)
        return 3;
    fixture_Probe_delete(probe);
    fixture::DerivedProbe derived;
    if (fixture_Probe_virtualValue(reinterpret_cast<fixture_Probe*>(static_cast<fixture::Probe*>(&derived))) != 55)
        return 4;
    return 0;
}
