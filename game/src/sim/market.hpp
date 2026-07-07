// Basic market so the player can really buy low, sell high and earn. This is the
// seed of the "very advanced exchange" — for now it models per-good stock with
// a price that responds to supply, plus buy/sell that moves the stock (so a
// single route saturates and stops paying). Later: production chains, NPC
// traders on the same books, events, inflation (see docs 02-economy).
#pragma once
#include <array>
#include <string>
#include <cmath>
#include "rng.hpp"
#include "vec2.hpp"

namespace sim {

enum class Good { Food, Minerals, Medicine, Alcohol, Luxury, Equipment, Weapons, Narcotics, COUNT };
constexpr int GOOD_COUNT = static_cast<int>(Good::COUNT);

inline const char* goodName(Good g) {
    switch (g) {
        case Good::Food: return "Food";
        case Good::Minerals: return "Minerals";
        case Good::Medicine: return "Medicine";
        case Good::Alcohol: return "Alcohol";
        case Good::Luxury: return "Luxury";
        case Good::Equipment: return "Equipment";
        case Good::Weapons: return "Weapons";
        case Good::Narcotics: return "Narcotics";
        default: return "?";
    }
}

// Rough base prices (credits/ton), ascending like the originals.
inline float basePrice(Good g) {
    static const float p[GOOD_COUNT] = {28, 40, 75, 160, 300, 260, 340, 520};
    return p[static_cast<int>(g)];
}

enum class EconomyType { Agrarian, Industrial, Mining, Trade };

struct MarketGood {
    float stock = 100.0f;     // tons available
    float equilibrium = 100.0f; // "normal" stock level for this market
    bool illegal = false;     // contraband here
};

// A single market (a planet or station). Price rises as stock falls below its
// equilibrium and falls as stock climbs above it — so dumping cargo tanks the
// local price, and a route saturates instead of printing infinite money.
struct Market {
    std::string name;
    EconomyType economy = EconomyType::Trade;
    std::array<MarketGood, GOOD_COUNT> goods;

    float price(Good g) const {
        const MarketGood& mg = goods[static_cast<int>(g)];
        float ratio = mg.equilibrium / std::max(1.0f, mg.stock); // scarce => >1
        float mult = clampf(std::pow(ratio, 0.6f), 0.4f, 3.0f);
        return basePrice(g) * mult;
    }

    // Player buys `qty` tons: pays current price, stock drops (price rises).
    // Returns total cost; clamps to available stock.
    float buy(Good g, float qty, float& filled) {
        MarketGood& mg = goods[static_cast<int>(g)];
        filled = qty < mg.stock ? qty : mg.stock;
        float cost = 0.0f;
        // integrate in small steps so large orders move the price mid-fill
        float step = 5.0f, done = 0.0f;
        while (done < filled) {
            float chunk = (filled - done) < step ? (filled - done) : step;
            cost += price(g) * chunk;
            mg.stock -= chunk;
            done += chunk;
        }
        return cost;
    }

    // Player sells `qty` tons: receives current price, stock rises (price falls).
    float sell(Good g, float qty) {
        MarketGood& mg = goods[static_cast<int>(g)];
        float revenue = 0.0f;
        float step = 5.0f, done = 0.0f;
        while (done < qty) {
            float chunk = (qty - done) < step ? (qty - done) : step;
            revenue += price(g) * chunk;
            mg.stock += chunk;
            done += chunk;
        }
        return revenue;
    }
};

// Skew a fresh market by its economy type: producers are cheap (overstocked),
// consumers are dear (understocked). This is what creates trade routes.
inline Market makeMarket(const std::string& name, EconomyType e, Rng& rng) {
    Market m; m.name = name; m.economy = e;
    for (int i = 0; i < GOOD_COUNT; ++i) {
        auto& mg = m.goods[i];
        mg.equilibrium = rng.range(80, 160);
        mg.stock = mg.equilibrium * rng.range(0.7f, 1.3f);
    }
    auto boost = [&](Good g, float f) { m.goods[(int)g].stock *= f; };
    switch (e) {
        case EconomyType::Agrarian:
            boost(Good::Food, 2.5f); boost(Good::Equipment, 0.4f); boost(Good::Weapons, 0.5f); break;
        case EconomyType::Industrial:
            boost(Good::Equipment, 2.5f); boost(Good::Weapons, 1.8f); boost(Good::Minerals, 0.4f); break;
        case EconomyType::Mining:
            boost(Good::Minerals, 2.8f); boost(Good::Food, 0.6f); boost(Good::Equipment, 0.7f); break;
        case EconomyType::Trade:
            break;
    }
    return m;
}

} // namespace sim
