// Extended market. Many goods across categories; each market has an economy
// type that produces some goods (abundant, cheap) and consumes others (scarce,
// dear). A tick drifts stock toward the economy-adjusted equilibrium, inflation
// lifts base prices over time, and event shocks (epidemics, shortages) move
// prices sharply. Buying/selling moves local prices so routes saturate.
//
// This is the seed of the "very advanced exchange" — enough to really trade and
// earn, structured so production chains and NPC traders can be layered on later.
#pragma once
#include <array>
#include <string>
#include <cmath>
#include "rng.hpp"
#include "vec2.hpp"

namespace sim {

enum class Good {
    Ore, Crystals, Gas, Water, Organics,        // raw
    Food, Livestock, Spices,                     // agri
    Fuel, Alloys, Electronics, Machinery, Robotics, // industrial
    Textiles, Medicine, Alcohol, Luxury, Narcotics, Weapons, Artifacts, // consumer/high value
    COUNT
};
constexpr int GOOD_COUNT = static_cast<int>(Good::COUNT);

enum class GoodCategory { Raw, Agri, Industrial, Consumer };

struct GoodInfo { const char* name; float base; GoodCategory cat; };

inline const GoodInfo& goodInfo(Good g) {
    static const GoodInfo t[GOOD_COUNT] = {
        {"Ore", 22, GoodCategory::Raw}, {"Crystals", 90, GoodCategory::Raw},
        {"Gas", 35, GoodCategory::Raw}, {"Water", 15, GoodCategory::Raw},
        {"Organics", 30, GoodCategory::Raw},
        {"Food", 28, GoodCategory::Agri}, {"Livestock", 55, GoodCategory::Agri},
        {"Spices", 120, GoodCategory::Agri},
        {"Fuel", 60, GoodCategory::Industrial}, {"Alloys", 110, GoodCategory::Industrial},
        {"Electronics", 180, GoodCategory::Industrial}, {"Machinery", 240, GoodCategory::Industrial},
        {"Robotics", 360, GoodCategory::Industrial},
        {"Textiles", 70, GoodCategory::Consumer}, {"Medicine", 150, GoodCategory::Consumer},
        {"Alcohol", 160, GoodCategory::Consumer}, {"Luxury", 300, GoodCategory::Consumer},
        {"Narcotics", 520, GoodCategory::Consumer}, {"Weapons", 340, GoodCategory::Consumer},
        {"Artifacts", 900, GoodCategory::Consumer},
    };
    return t[static_cast<int>(g)];
}
inline const char* goodName(Good g) { return goodInfo(g).name; }
inline float basePrice(Good g) { return goodInfo(g).base; }

enum class EconomyType { Agrarian, Mining, Refinery, Industrial, HighTech, Trade };

// Economy-adjusted target stock multiplier for a good: >1 producer (cheap),
// <1 consumer (dear), 1 neutral. This is what creates trade gradients.
inline float econTarget(EconomyType e, Good g) {
    auto is = [&](Good x) { return g == x; };
    switch (e) {
        case EconomyType::Agrarian:
            if (is(Good::Food) || is(Good::Livestock) || is(Good::Organics)) return 2.2f;
            if (is(Good::Machinery) || is(Good::Robotics) || is(Good::Electronics)) return 0.5f;
            break;
        case EconomyType::Mining:
            if (is(Good::Ore) || is(Good::Crystals) || is(Good::Gas)) return 2.4f;
            if (is(Good::Food) || is(Good::Machinery)) return 0.55f;
            break;
        case EconomyType::Refinery:
            if (is(Good::Fuel) || is(Good::Alloys)) return 2.2f;
            if (is(Good::Ore) || is(Good::Gas)) return 0.5f;
            break;
        case EconomyType::Industrial:
            if (is(Good::Machinery) || is(Good::Electronics) || is(Good::Weapons)) return 2.2f;
            if (is(Good::Alloys) || is(Good::Ore) || is(Good::Fuel)) return 0.5f;
            break;
        case EconomyType::HighTech:
            if (is(Good::Robotics) || is(Good::Electronics) || is(Good::Medicine)) return 2.2f;
            if (is(Good::Crystals) || is(Good::Alloys)) return 0.55f;
            break;
        case EconomyType::Trade:
            return 1.0f;
    }
    return 1.0f;
}

struct MarketGood { float stock = 100.0f; float equilibrium = 100.0f; bool illegal = false; };

struct Market {
    std::string name;
    EconomyType economy = EconomyType::Trade;
    float inflation = 1.0f; // grows slowly over time
    std::array<MarketGood, GOOD_COUNT> goods;

    float price(Good g) const {
        const MarketGood& mg = goods[(int)g];
        float ratio = mg.equilibrium / std::max(1.0f, mg.stock);
        float mult = clampf(std::pow(ratio, 0.6f), 0.35f, 3.5f);
        return basePrice(g) * inflation * mult;
    }

    float buy(Good g, float qty, float& filled) {
        MarketGood& mg = goods[(int)g];
        filled = qty < mg.stock ? qty : mg.stock;
        float cost = 0, done = 0, step = 5;
        while (done < filled) { float c = (filled-done)<step?(filled-done):step; cost += price(g)*c; mg.stock -= c; done += c; }
        return cost;
    }
    float sell(Good g, float qty) {
        MarketGood& mg = goods[(int)g];
        float rev = 0, done = 0, step = 5;
        while (done < qty) { float c = (qty-done)<step?(qty-done):step; rev += price(g)*c; mg.stock += c; done += c; }
        return rev;
    }

    // Advance production/consumption + inflation. `events` chance adds shocks.
    void tick(Rng& rng, float dt) {
        inflation = std::min(inflation + 0.0008f * dt, 2.5f);
        for (int i = 0; i < GOOD_COUNT; ++i) {
            Good g = (Good)i;
            float target = goods[i].equilibrium * econTarget(economy, g);
            goods[i].stock += (target - goods[i].stock) * 0.15f * dt;    // mean reversion
            goods[i].stock += rng.range(-1.0f, 1.0f) * dt;               // noise
            if (goods[i].stock < 1.0f) goods[i].stock = 1.0f;
        }
        // occasional shock
        if (rng.chance(0.02f * dt)) {
            Good g = (Good)rng.rangeI(0, GOOD_COUNT - 1);
            goods[(int)g].stock *= rng.chance(0.5f) ? 0.4f : 1.8f; // shortage or glut
        }
    }
};

inline Market makeMarket(const std::string& name, EconomyType e, Rng& rng) {
    Market m; m.name = name; m.economy = e;
    for (int i = 0; i < GOOD_COUNT; ++i) {
        auto& mg = m.goods[i];
        mg.equilibrium = rng.range(80, 160);
        mg.stock = mg.equilibrium * econTarget(e, (Good)i) * rng.range(0.85f, 1.15f);
        if (mg.stock < 1.0f) mg.stock = 1.0f;
    }
    return m;
}

} // namespace sim
