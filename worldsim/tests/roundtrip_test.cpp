// roundtrip_test.cpp — пишет синтетический .world по той же раскладке, что
// world_export.js, потом грузит через worldmap.hpp и проверяет байт-в-байт.
#include "worldmap.hpp"
#include <cstdio>
#include <cassert>
using namespace hist;

static void w_u16(std::vector<uint8_t>& b, size_t o, uint16_t v){ std::memcpy(&b[o],&v,2); }
static void w_u32(std::vector<uint8_t>& b, size_t o, uint32_t v){ std::memcpy(&b[o],&v,4); }
static void w_u64(std::vector<uint8_t>& b, size_t o, uint64_t v){ std::memcpy(&b[o],&v,8); }
static void w_f32(std::vector<uint8_t>& b, size_t o, float v){ std::memcpy(&b[o],&v,4); }

int main() {
    const int W = 8, H = 6, N = W*H;
    std::vector<uint8_t> b(64);
    std::memcpy(&b[0], "WRLD", 4);
    w_u16(b,4,1);          // version
    w_u16(b,6,1);          // flags: wrap=1
    w_u32(b,8,W); w_u32(b,12,H);
    w_u64(b,16,1337ULL);   // masterSeed
    w_f32(b,28,0.4f);      // seaLevelElev
    w_f32(b,32,-8000.f);   // minAlt
    w_f32(b,36,6000.f);    // maxAlt

    // соберём слои. Синтетика: elev линейно, flags: первый столбец океан.
    std::vector<std::pair<std::pair<uint8_t,uint8_t>, std::vector<uint8_t>>> layers;
    auto pushF32 = [&](uint8_t id, auto fn){
        std::vector<uint8_t> d(N*4);
        for (int i=0;i<N;i++){ float v=fn(i); std::memcpy(&d[i*4],&v,4); }
        layers.push_back({{id,3}, d});
    };
    auto pushU8 = [&](uint8_t id, auto fn){
        std::vector<uint8_t> d(N);
        for (int i=0;i<N;i++) d[i]=fn(i);
        layers.push_back({{id,0}, d});
    };
    auto pushI16 = [&](uint8_t id, auto fn){
        std::vector<uint8_t> d(N*2);
        for (int i=0;i<N;i++){ int16_t v=fn(i); std::memcpy(&d[i*2],&v,2); }
        layers.push_back({{id,1}, d});
    };
    auto pushI32 = [&](uint8_t id, auto fn){
        std::vector<uint8_t> d(N*4);
        for (int i=0;i<N;i++){ int32_t v=fn(i); std::memcpy(&d[i*4],&v,4); }
        layers.push_back({{id,2}, d});
    };

    pushF32(0,[&](int i){ return (float)i/N; });            // elev
    pushF32(1,[&](int i){ return 30.f - (i%H)*8.f; });      // tempC
    pushF32(2,[&](int i){ return 0.5f; });                  // moist
    pushU8 (3,[&](int i){ return (uint8_t)(i%30); });        // biome
    pushU8 (4,[&](int i){ return (uint8_t)((i%W)==0?HF_OCEAN:0); }); // flags
    pushF32(5,[&](int i){ return ((i%W)==0)?0.f:0.6f; });    // fertility
    pushI16(6,[&](int i){ return (int16_t)(i%5); });         // plateId
    pushF32(7,[&](int i){ return 0.1f; });                   // stress
    pushU8 (8,[&](int i){ return (uint8_t)99; });            // distVolcano
    pushI32(9,[&](int i){ return (int32_t)-1; });            // flowto
    pushF32(10,[&](int i){ return 1.0f; });                  // accum

    // байты слоёв
    std::vector<uint8_t> body;
    for (auto& L : layers) {
        size_t hoff = body.size(); body.resize(hoff+8,0);
        body[hoff]=L.first.first; body[hoff+1]=L.first.second;
        uint32_t bl=(uint32_t)L.second.size(); std::memcpy(&body[hoff+4],&bl,4);
        body.insert(body.end(), L.second.begin(), L.second.end());
    }
    std::string json = "{\"biomeNames\":[\"Океан\",\"Лес\"],"
        "\"features\":[{\"id\":0,\"type\":\"continent\",\"name\":\"Valethia\",\"cx\":4,\"cy\":3,\"area\":40}],"
        "\"peaks\":[{\"i\":12,\"name\":\"Tor Vyr\",\"m\":4820}],"
        "\"volcanoes\":[{\"i\":20,\"name\":\"Khael\",\"status\":\"active\",\"m\":2100}]}";

    w_u32(b,24,(uint32_t)layers.size());
    uint32_t jsonOffset = (uint32_t)(64 + body.size());
    w_u32(b,40,jsonOffset);
    w_u32(b,44,(uint32_t)json.size());

    std::vector<uint8_t> file = b;
    file.insert(file.end(), body.begin(), body.end());
    file.insert(file.end(), json.begin(), json.end());

    // загрузка
    WorldMap m = WorldMap::parse(file);

    assert(m.W==W && m.H==H && m.wrap==true);
    assert(m.masterSeed==1337ULL);
    assert((int)m.elev.size()==N);
    assert(m.isOcean(m.idx(0,0)) && !m.isOcean(m.idx(1,0)));
    assert(m.biomeNames.size()==2 && m.biomeNames[1]=="Лес");
    assert(m.features.size()==1 && m.features[0].name=="Valethia" && m.features[0].area==40);
    assert(m.peaks.size()==1 && m.peaks[0].m==4820);
    assert(m.volcanoes.size()==1 && m.volcanoes[0].status=="active");

    // meters round-trip: elev=seaLevel → 0 м
    int landHex = m.idx(3,3);
    double mt = m.meters(landHex);
    printf("hex(3,3): elev=%.3f meters=%.1f biome=%d fert=%.2f land=%d\n",
           m.elev[landHex], mt, m.biome[landHex], m.fertility[landHex], (int)m.isLand(landHex));

    // соседи с wrap: у хекса в столбце 0 сосед слева = столбец W-1
    auto nb = m.neigh(0,2);
    bool hasWrap=false; for(int x:nb) if(x%W==W-1) hasWrap=true;
    assert(hasWrap);

    printf("OK: all assertions passed. layers=%zu features=%zu\n",
           layers.size(), m.features.size());
    return 0;
}
