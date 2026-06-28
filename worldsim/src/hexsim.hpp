// hexsim.hpp — методы симуляции на карте: рост территории, города, длительные
// войны (грабёж/сожжение/восстановление), договоры и предательства.
//
// Спроектировано как mixin-набор для класса Simulation: ожидает, что в
// окружающем классе есть поля rng, year, states, sites, figures, chron,
// peoples, и методы makeSite/addRecord/spawnFigure/killState/dynById/
// currentRuler/peopleById/demonym. Чтобы протестировать автономно, ниже есть
// лёгкий хост HexEngine, реализующий минимум этих зависимостей.
//
// Здесь — чистая логика; в реальной сборке тело методов копируется в Simulation
// (или Simulation наследует HexSystems<Simulation> через CRTP). Для ясности и
// тестируемости используем CRTP-базу.
#pragma once
#include "hexworld.hpp"
#include <functional>
#include <algorithm>
#include <array>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <set>

namespace hist {

// CRTP-база: Derived должен предоставить интерфейс ниже (см. HexEngine в тесте).
template <class Derived>
struct HexSystems {
    Derived& self() { return *static_cast<Derived*>(this); }

    // --- общие данные карты/территории (живут в Derived) -----------------
    // WorldMap*           map;
    // std::vector<int>    hexOwner;      // map.N(), -1 = ничьё
    // std::vector<City>   cities;
    // std::vector<War>    wars;
    // std::vector<Treaty> treaties;

    // ===================================================================
    // РАЗМЕЩЕНИЕ И РОСТ
    // ===================================================================

    // Многофакторная пригодность land-хекса для жизни (0..~1.5): плодородность,
    // климат, рельеф, вода И БИОМ — а не только высота.
    double hexHabitability(int i) {
        auto& D = self(); auto& m = *D.map;
        if (m.isOcean(i)) return 0.0;
        double meters = std::max(0.0, m.meters(i));
        double f = m.fertility[i];                 // 0..1 — главный фактор
        double climate = 1.0 - std::min(1.0, std::fabs((double)m.tempC[i]-14.0)/30.0);
        double alt = std::max(0.0, 1.0 - meters/3000.0);
        double river = 0; for(int nb: m.neigh(i)) if(m.isRiver(nb)){river=0.22;break;}
        double coast = 0; for(int nb: m.neigh(i)) if(m.isOcean(nb)){coast=0.10;break;}
        double h = f*0.95 + climate*0.32 + alt*0.18 + river + coast;
        // практически мёртвые биомы: ледник(11)/выжженная пустошь(34) — почти ноль,
        // полярная пустыня(12) — очень мало. Высокогорная тайга при этом остаётся жилой.
        int b = m.biome[i];
        if (b==11 || b==34) h *= 0.06;
        else if (b==12)     h *= 0.18;
        return std::max(0.0, h);
    }

    // Найти лучший свободный land-хекс для зарождения племени (детерминир.).
    int findHomeland(uint64_t salt) {
        auto& D = self(); auto& m = *D.map;
        RNG q = D.rng.fork(salt);
        int best=-1; double bestScore=-1;
        int tries = std::max(40, m.N()/200);
        for (int t=0;t<tries;++t){
            int i = q.below((uint32_t)m.N());
            if (m.isOcean(i) || D.hexOwner[i]>=0) continue;
            double sc = hexHabitability(i) + q.real()*0.3;
            if (sc>bestScore){bestScore=sc; best=i;}
        }
        return best;
    }

    // Присвоить хекс государству (поддерживает hexOwner + State.hexes).
    void claimHex(int stateId, int hex) {
        auto& D = self();
        if (D.hexOwner[hex]==stateId) return;
        if (D.hexEconCache.empty()) D.buildHexEconCache();   // нужно для sumMineral
        double fh = D.map->fertility[hex];
        double mn = (hex<(int)D.hexEconCache.size()) ? (double)D.hexEconCache[hex] : 0.0;
        int    pr = (fh>0.12) ? 1 : 0;
        int prev = D.hexOwner[hex];
        if (prev>=0){
            State& P = D.states[prev]; auto& ph = P.hexes;
            ph.erase(std::remove(ph.begin(),ph.end(),hex),ph.end());
            P.territory = (int)ph.size();
            P.sumFert -= fh; P.sumMineral -= mn; P.sumProd -= pr;
        }
        D.hexOwner[hex]=stateId;
        State& S = D.states[stateId];
        S.hexes.push_back(hex); S.territory = (int)S.hexes.size();
        S.sumFert += fh; S.sumMineral += mn; S.sumProd += pr;
    }

    // Стоимость захода в хекс. <0 = непроходимо для ЭТОГО государства сейчас.
    // Трудность складывается ПЛАВНО из высоты/климата/плодородности/биома — без
    // обрыва на 3200 м. Племена не осваивают по-настоящему трудные земли; чем выше
    // развитие державы, тем большую трудность она способна одолеть.
    double expandCost(State& s, int hex) {
        auto& D = self(); auto& m = *D.map;
        if (m.isOcean(hex)){
            bool seafaring = s.ethos.mercantile>65 || s.govTier>=2;
            return seafaring ? 6.0 : -1.0;
        }
        double meters = std::max(0.0, m.meters(hex));
        if (meters>5000) return -1.0;                 // выше ~5 км не живёт никто
        double t = m.tempC[hex], f = m.fertility[hex];
        int b = m.biome[hex];
        double cost = 1.0;
        cost += std::max(0.0, (meters-700.0)/850.0);  // плавный подъём с высотой
        if (f < 0.06) cost += 2.2;                    // бесплодная земля
        else cost -= std::min(0.6, f*0.6);            // плодородие удешевляет освоение
        if (t < -8) cost += (-8 - t)*0.18;            // лютый мороз
        if (t > 34) cost += (t - 34)*0.18;            // зной
        if (b==11 || b==34) cost += 3.5;              // ледник / выжженная пустошь
        else if (b==12 || b==13 || b==23) cost += 1.4;// полярная пустыня / тундра / жаркая пустыня

        int owner = D.hexOwner[hex];
        if (owner>=0 && owner!=s.id){
            if (s.devLevel>=DEV_SETTLED && D.states[owner].devLevel<=DEV_CHIEFDOM)
                cost *= 0.4;        // цивилизованные теснят варваров
            else return -1.0;       // занятую не-племенем землю границей не возьмёшь (это война)
        }
        // ДОПУСК ПО РАЗВИТИЮ: племя/вождество одолевает лишь лёгкие земли, оседлые —
        // трудные, феодальные/имперские — самые суровые (но ценой ресурсов).
        double reach = (s.devLevel>=DEV_FEUDAL) ? 7.5
                     : (s.devLevel>=DEV_SETTLED) ? 5.0 : 2.4;
#ifndef Z1_NO_TRIBE_RESOURCE
        // Z1 (зоны влияния): племя/вождество дотягивается до СОСЕДНЕГО ценного гекса
        // (золото/самоцветы/редкий металл/богатый промысел) — но лишь пока само мало
        // (<20 гексов), чтобы тянуться за прииском, а не расползаться по пустыне.
        // Ценность даёт ограниченный «дотяг» сверх базовых 2.4; глубокий лёд/выжженная
        // пустошь (cost 4.5+) всё равно остаются недоступны.
        if (s.devLevel<DEV_SETTLED && s.hexes.size()<24 && hex<(int)D.hexEconCache.size()){
            double w = D.hexEconCache[hex];
            if (w>=2.2) reach += std::min(1.8, 1.2 + (w-2.2)*0.3);
        }
#endif
#ifndef Z2_NO_TRADE_STRATEGIC
        // Z2: оседлая+ держава дотягивается через суровый гекс, если он лежит на
        // сильном торговом коридоре (контроль перевала/оазиса/брода) — но лишь
        // настолько, чтобы взять сам узловой гекс, а не весь хребет.
        if (s.devLevel>=DEV_SETTLED && hex<(int)D.tradeCorridorCache.size()){
            double corr = D.tradeCorridorCache[hex];
            if (corr>1.5) reach += std::min(2.0, corr*0.45);
        }
#endif
        if (cost > reach) return -1.0;

        return owner<0 ? std::max(0.2, cost) : cost;
    }

    // Пригодность гекса для державы: 1 — удобный (плодородный, низкий), ~0 — суровый
    // (горы/лёд/пустыня), но всё же >0 (территорию можно занять и там). <0 —
    // непроходимо (океан / пик >5000 м): такое страна не занимает.
    double hexSuitability(State& s, int hex) {
        auto& m=*self().map; (void)s;
        if (m.isOcean(hex)) return -1.0;
        double meters=std::max(0.0,m.meters(hex));
        if (meters>5000.0) return -1.0;
        double f=m.fertility[hex]; int b=m.biome[hex];
        double cost=1.0 + std::max(0.0,(meters-700.0)/850.0);
        if (f<0.06) cost+=2.0; else cost-=std::min(0.6,f*0.6);
        if (b==11||b==34) cost+=3.0; else if (b==12||b==13||b==23) cost+=1.4;
        return std::clamp(1.0 - cost/6.5, 0.05, 1.0);
    }
    // Занять кусок НИЧЕЙНОЙ суши разом (любой рельеф) — заселение пустого края
    // (как Сибирь/Австралия одним движением). До maxHexes связных гексов.
    void annexRegion(State& s, int startHex, int maxHexes) {
        auto& D=self(); auto& m=*D.map;
        std::vector<int> q; q.push_back(startHex); size_t qi=0; int claimed=0;
        while (qi<q.size() && claimed<maxHexes){
            int h=q[qi++];
            for (int nb : m.neigh(h)){
                if (claimed>=maxHexes) break;
                if (D.hexOwner[nb]!=-1 || m.isOcean(nb)) continue;
                if (std::max(0.0,m.meters(nb))>5000.0) continue;
                claimHex(s.id, nb); claimed++; q.push_back(nb);
            }
        }
    }

    // Рост границ: страна РАСПРОСТРАНЯЕТСЯ на соседние гексы — чем удобнее гекс, тем
    // быстрее он переходит к ней (вес = пригодность); суровые тоже занимаются, но
    // медленнее. Конвертируются СРАЗУ несколько соседей (органичный рост «пятном», без
    // линий-артефактов). Развитые осваивают пустые края кусками. Так страны к ~2–3 тыс.
    // лет занимают бо́льшую часть карты, отнимают чужое и спорят за гексы.
    void growFrontiers() {
        auto& D = self(); auto& m = *D.map;
        if (D.hexEconCache.empty()) D.buildHexEconCache();
        double era = std::min(1.0, D.year/120.0);
        // Цели экспансии масштабируются под РАЗМЕР КАРТЫ: развитая держава метит занять
        // ощутимую долю «своей» части суши (земля / число живых держав), поэтому к
        // зрелости мир покрыт на ~50–60%+ и на большой карте, а не только на средней.
        // Доля по уровню развития (от равной доли суши на державу).
        static const double shareByDev[5] = {0.06, 0.18, 0.55, 1.1, 1.8};
        if (D.landCount<0) D.buildHexEconCache();
        int aliveR = std::max(1, (int)D.livingCache.size());
        double landPerRealm = (double)std::max(1,D.landCount) / (double)aliveR;
        // минимальные «исторические» цели, чтобы ранний мир тоже рос осмысленно
        static const int floorByDev[5] = {15, 45, 140, 320, 700};
        for (auto& s : D.states) {
            if (s.ended>=0 || s.hexes.empty()) continue;
            int dv = s.devLevel<0?0:(s.devLevel>4?4:s.devLevel);
            int sz = (int)s.hexes.size();
            int target = std::max(floorByDev[dv], (int)(shareByDev[dv]*landPerRealm));
            double fill = std::clamp(1.0 - (double)sz/(double)target, 0.12, 1.0);
            double drive = (0.16 + 0.0008*s.population + 0.0025*(s.ethos.militarism-40)) * fill;
            drive *= (0.4 + 0.6*era);
            drive *= (s.stability>40?1.0:0.6);
            if (s.devLevel<=DEV_CHIEFDOM) drive *= 0.7;
            else if (s.devLevel>=DEV_FEUDAL) drive *= 1.5;
            if (stateSavage(s)){
                double sfill = std::max(0.0, 1.0 - (double)sz/18.0);
                drive = (0.07 + 0.002*(s.ethos.militarism-40)) * sfill * (0.4 + 0.6*era);
            }
            if (drive <= 0.0) continue;
            // окно фронтира (периметр, а не вся площадь) — производительность
            const int n = (int)s.hexes.size();
            const int window = (n > 110) ? 110 : n;
            const int start = (n > 0) ? (s.scanCursor % n) : 0;
            bool grew=false;
            for (int wi = 0; wi < window; ++wi) {
                int h = s.hexes[(start + wi) % n];
                int nb6[6]; int nn=m.neighInto(h,nb6);
                for (int ki=0; ki<nn; ++ki) { int nb=nb6[ki];
                    int owner = D.hexOwner[nb];
                    if (owner == s.id) continue;
                    // у чужой державы мирно перенять можно лишь слабые племенные земли
                    if (owner >= 0 && !(s.devLevel>=DEV_SETTLED && D.states[owner].devLevel<=DEV_CHIEFDOM))
                        continue;
                    double suit = hexSuitability(s, nb);
                    if (suit < 0.0) continue;               // океан/непроходимый пик
                    // ПОДДЕРЖКА: сколько соседей кандидата уже наши. Рост идёт ШИРОКИМ
                    // фронтом (компактно), а не нитью в 1 гекс: хекс с одной опорой
                    // (кончик нити) берётся редко, с двумя+ — обычно. Так устраняются
                    // «ровные линии»-усики, тянущиеся по узким перешейкам.
                    int support=0; { int sb[6]; int sn=m.neighInto(nb,sb);
                        for(int si=0;si<sn;si++) if(D.hexOwner[sb[si]]==s.id) ++support; }
                    double pConv = drive * (0.12 + 0.88*suit); // удобный — быстро, суровый — медленно
                    if (owner >= 0) pConv *= 0.5;            // отнять у племени труднее
                    // малые державы растут от ядра свободно; зрелые — только компактно:
                    // одиночная опора (кончик нити) ЗАПРЕЩЕНА — никаких усиков в 1 гекс.
                    if (support<=1 && sz>=8) continue;
                    else if (support==2)     pConv *= 0.80;
                    else if (support>=4)     pConv *= 1.25;  // вогнутые «карманы» заполняются охотнее
                    if (!D.rng.chance(std::min(0.95, pConv))) continue;
                    { double me=std::max(0.0,m.meters(nb)); int b=m.biome[nb];
                      if (me>2500||b==11||b==12||b==13||b==23||b==34){
                          if (s.devLevel>=DEV_SETTLED) D.harshClaimsDev++; else D.harshClaimsTribe++; } }
                    claimHex(s.id, nb); grew=true;
                    // ЧАНК: развитая держава осваивает пустой край куском (Сибирь/Австралия)
                    if (owner<0 && s.devLevel>=DEV_FEUDAL && D.rng.chance(0.06))
                        annexRegion(s, nb, D.rng.range(6, 18));
                }
            }
            s.scanCursor = (n > 0) ? (s.scanCursor + window) % n : 0;
            if (grew) maybeTierUp(s);
        }
    }

    // Занять непрерывную суровую ОБЛАСТЬ (провинцию) одним рывком: до maxHexes
    // соседних незанятых суровых гексов. Земля становится частью державы, но
    // экономически инертна (низкая плодородность → нулевая ёмкость в economyTick).
    void annexFrontierRegion(State& s, int startHex, int maxHexes) {
        auto& D = self(); auto& m = *D.map;
        std::vector<int> q; q.push_back(startHex);
        int claimed = 0; size_t qi = 0;
        while (qi < q.size() && claimed < maxHexes) {
            int h = q[qi++];
            int c=h%m.W, r=h/m.W;
            for (int nb : m.neigh(c,r)) {
                if (claimed >= maxHexes) break;
                if (D.hexOwner[nb] != -1) continue;          // только ничейные земли
                double me=std::max(0.0,m.meters(nb)); int b=m.biome[nb];
                bool harsh = me>2500 || b==11||b==12||b==13||b==23||b==34;
                if (!harsh) continue;                        // расширяем только в суровое
                if (expandCost(s, nb) < 0) continue;         // в пределах досягаемости развития
                claimHex(s.id, nb); claimed++;
                D.harshClaimsDev++;
                double w = nb<(int)D.hexEconCache.size()? D.hexEconCache[nb]:0;
                if (w>0.8){ D.harshRichClaims+=w; D.harshRichN++; }
                q.push_back(nb);
            }
        }
    }

    // ПОГЛОЩЕНИЕ АНКЛАВОВ: реальное государство не оставляет «дыр» внутри границ —
    // незанятая земля, со всех сторон окружённая ОДНОЙ державой (даже непригодная:
    // горы/пустыни/льды), становится её территорией. Заполняет небольшие внутренние
    // области (до cap гексов), не трогая открытую глушь у краёв/нескольких держав.
    // Чисто (без RNG), детерминированно. Вызывается периодически.
    void absorbEnclaves() {
        auto& D=self(); auto& m=*D.map; int N=m.N(), W=m.W, H=m.H;
        const size_t cap = 120;                 // макс. размер внутренней области для поглощения
        std::vector<char> visited(N,0);
        std::vector<int> comp; comp.reserve(256);
        std::vector<int> stack; stack.reserve(256);
        for (int i=0;i<N;++i){
            if (visited[i]) continue;
            if (m.isOcean(i) || D.hexOwner[i]>=0){ visited[i]=1; continue; }
            // BFS по связной области НИЧЕЙНОЙ СУШИ
            comp.clear(); stack.clear(); stack.push_back(i); visited[i]=1;
            bool edge=false, multi=false, tooBig=false; int neigh=-2;
            while(!stack.empty()){
                int h=stack.back(); stack.pop_back(); comp.push_back(h);
                if (comp.size()>cap){ tooBig=true; }
                int c=h%W, r=h/W;
                if (r==0||r==H-1 || (!m.wrap && (c==0||c==W-1))) edge=true;
                int nb6[6]; int nn=m.neighInto(h,nb6);
                for (int ki=0; ki<nn; ++ki){ int nb=nb6[ki];
                    if (m.isOcean(nb)) continue;
                    int o=D.hexOwner[nb];
                    if (o>=0){ if(neigh==-2) neigh=o; else if(neigh!=o) multi=true; continue; }
                    if (!visited[nb]){ visited[nb]=1; if(!tooBig) stack.push_back(nb); }
                }
            }
            // внутренний анклав одной державы → поглотить целиком (любой рельеф)
            if (!edge && !multi && !tooBig && neigh>=0 && !comp.empty())
                for (int h:comp) claimHex(neigh, h);
        }
    }

    void maybeTierUp(State& s) {
        auto& D = self();
        int n = (int)s.hexes.size();
        int want = n>=24?3 : n>=10?2 : n>=4?1 : 0;
        if (want>s.govTier) {
            s.govTier = want;
            s.name = genStateName(D.rng, s.core, s.govTier, s.ethos.theme(), (s.dominantPeople>=0?D.peoples[s.dominantPeople].race:std::string("")));
            D.chron.log(D.year,"rise","["+s.name+"] grows into a greater power ("+
                        std::to_string(n)+" lands).");
        }
    }

    // ===================================================================
    // ГОРОДА
    // ===================================================================

    int foundCity(int stateId, int hex, bool capital) {
        auto& D = self();
        City c; c.id=(int)D.cities.size(); c.hex=hex; c.stateId=stateId;
        c.founded=D.year; c.capital=capital;
        c.population = capital ? std::max(3.0, D.states[stateId].population*0.4)
                               : 2.0 + D.rng.real()*4.0;
        // имя в стиле народа
        int pid = D.states[stateId].dominantPeople;
        int x = hex % D.map->W, y = hex / D.map->W;
        c.siteId = D.makeSite(capital?"capital":"city", pid, stateId, x, y);
        c.name = D.sites[c.siteId].name;
        D.cities.push_back(c);
        D.states[stateId].cityIds.push_back(c.id);
        if (capital){ D.states[stateId].capitalCity=c.id;
                      D.states[stateId].capitalSite=c.siteId; }
        // C1: основание города/столицы — первый слой истории места
        D.addRecord(c.siteId,"founding",
            (capital?"The capital ":"The city ")+c.name+" was founded by ["+
            D.states[stateId].name+"]"+(capital?" as its seat of power.":"."),
            -1, stateId);
        return c.id;
    }

    // Сколько городов «хочет» государство по населению (с жёстким потолком).
    int targetCityCount(State& s) {
        // ЛОГИЧНОЕ число городов: одна столица + ещё несколько по размеру страны
        // (≈1 город на 60 гексов), но не больше ~10 на державу. Дополнительно
        // ограничено населением, чтобы малолюдные земли не плодили города.
        int sz = (int)s.hexes.size();
        int bySize = 1 + sz/60;                                   // столица + по площади
        int byPop  = 1 + (int)std::floor(s.population/80.0);      // и по людям
        int want = std::min(bySize, byPop);
        return std::max(1, std::min(want, 10));                   // 1..10
    }

    void updateCities() {
        auto& D = self(); auto& m = *D.map;
        for (auto& s : D.states) {
            if (s.ended>=0 || s.hexes.empty()) continue;
            // живые города государства
            std::vector<int> live;
            for (int cid : s.cityIds) if(!D.cities[cid].razed) live.push_back(cid);
#ifndef NO_ABSOLUTE_DAMAGE
            // K3: ВОССТАНОВЛЕНИЕ — давно лежащие в руинах города могут быть заново
            // заселены, если держава здорова, в мире, и народу хватает.
            if (!(s.darkAgeUntil>=0 && D.year<s.darkAgeUntil) &&
                s.prosperity>45 && s.stability>45 && s.population>std::max(6.0,s.peakPop*0.55)){
                bool atWar=false; for(auto&w:D.wars) if(w.active&&(w.attacker==s.id||w.defender==s.id)){atWar=true;break;}
                if(!atWar) for(int cid:s.cityIds){ City& c=D.cities[cid];
                    if(c.razed && D.year-c.razedYear>45){
                        RNG rf((uint64_t)(s.id+1)*0xD1B54A32D192ED03ULL
                             ^ (uint64_t)(D.year+1)*0x94D049BB133111EBULL
                             ^ (uint64_t)(cid+1)*0xBF58476D1CE4E5B9ULL);
                        if(!rf.chance(0.03)) continue;
                        c.razed=false; c.sacked=true; c.sackedYear=D.year;
                        c.population=std::max(1.0, s.population*0.06);
                        D.ruinsResettled++;
                        D.chron.log(D.year,"develop","["+s.name+"] resettles the ruins of "+c.name+
                            ", and life returns to the old stones.");
                        if(c.siteId>=0) D.addRecord(c.siteId,"founding",c.name+
                            " was resettled and rebuilt after long lying in ruin.",-1,s.id);
                        break; // не более одной отстройки за год на державу
                    } }
            }
            live.clear(); for (int cid : s.cityIds) if(!D.cities[cid].razed) live.push_back(cid);
#endif
            // рост населения городов вслед за государством
            for (int cid : live) {
                City& c = D.cities[cid];
                double target = (c.capital? s.population*0.4 : s.population*0.12);
                if (c.sacked) target *= 0.5; // восстановление медленнее
                c.population += (target - c.population)*0.05;
                if (c.population<0.5) c.population=0.5;
                // восстановление после грабежа
                if (c.sacked && D.year - c.sackedYear > 15 && c.population > target*0.8){
                    c.sacked=false;
                }
            }
            // основать новый город, если населения хватает
            int want = targetCityCount(s);
            if ((int)live.size() < want && D.rng.chance(0.15)) {
                // лучший свободный от городов владеемый хекс, подальше от прочих
                int bestHex=-1; double best=-1e9;
                for (int h : s.hexes) {
                    bool occupied=false;
                    for (int cid : s.cityIds) if(D.cities[cid].hex==h){occupied=true;break;}
                    if (occupied) continue;
                    double mindist=1e9;
                    for (int cid : live){ int oh=D.cities[cid].hex;
                        double dx=(oh%m.W)-(h%m.W), dy=(oh/m.W)-(h/m.W);
                        mindist=std::min(mindist,dx*dx+dy*dy); }
                    double score = hexHabitability(h) + std::min(8.0,std::sqrt(mindist))*0.15;
                    if (score>best){best=score; bestHex=h;}
                }
                if (bestHex>=0){
                    int cid=foundCity(s.id,bestHex,false);
                    // крупные города в больших державах — центры областей
                    if (s.govTier>=2 && (int)live.size()>=2 && D.rng.chance(0.5))
                        D.cities[cid].provinceCenter=true;
                    D.chron.log(D.year,"city","["+s.name+"] founds the city of "+
                                D.cities[cid].name+".");
                }
            }
            // КОНСОЛИДАЦИЯ: держава не содержит бесконечно много городов. Если живых
            // городов заметно больше нормы (например, после завоеваний), мельчайший
            // НЕ столичный/не-областной город постепенно приходит в упадок (хиреет
            // в деревню). Так число городов на державе остаётся логичным (~1..10+обл.).
            int cap = want + 2;   // небольшой запас сверх нормы (центры областей)
            int liveN=0; for(int cid:s.cityIds) if(!D.cities[cid].razed) ++liveN;
            // чем сильнее превышение (после крупных завоеваний), тем быстрее упадок
            double consolidP = std::min(0.85, 0.2 + 0.15*(liveN-cap));
            if (liveN > cap && D.rng.chance(consolidP)){
                int worst=-1; double wpop=1e18;
                for(int cid:s.cityIds){ City& c=D.cities[cid];
                    if(c.razed||c.capital||c.provinceCenter) continue;
                    if(c.population<wpop){ wpop=c.population; worst=cid; } }
                if(worst>=0){ City& c=D.cities[worst];
                    c.razed=true; c.razedYear=D.year; c.population=0.1;
                    if(c.siteId>=0) D.sites[c.siteId].kind="ruin";
                    D.chron.log(D.year,"decline","The town of "+c.name+" in ["+s.name+
                        "] dwindled to a village, its walls left to the wind.");
                }
            }
        }
    }

    void relocateCapital(State& s) {
        auto& D = self();
        int best=-1; double bestPop=-1;
        for (int cid : s.cityIds){ City&c=D.cities[cid];
            if(c.razed) continue;
            if(c.population>bestPop){bestPop=c.population; best=cid;} }
        if (best<0){ // нет уцелевших городов — основать новую на лучшем хексе
            int bestHex=-1; double bs=-1e9;
            for(int h:s.hexes){double sc=hexHabitability(h); if(sc>bs){bs=sc;bestHex=h;}}
            if(bestHex>=0) best=foundCity(s.id,bestHex,true);
        }
        if (best>=0){
            for(int cid:s.cityIds) D.cities[cid].capital=false;
            D.cities[best].capital=true;
            s.capitalCity=best; s.capitalSite=D.cities[best].siteId;
            s.legitimacy=std::max(0.0,s.legitimacy-20);
            D.chron.log(D.year,"city","["+s.name+"] moves its seat to "+
                        D.cities[best].name+" after the loss of its capital.");
        }
    }

    // ===================================================================
    // ВОЙНЫ
    // ===================================================================

    // Подобрать casus belli по соседним вражеским хексам/состоянию.
    std::string pickCasus(State& a, State& b, int& targetHexOut) {
        auto& D = self(); auto& m = *D.map;
        targetHexOut=-1;
        // РАСОВАЯ ВРАЖДА: дикие и цивилизованные — непримиримы (зло vs добро)
        bool sa=stateSavage(a), sb=stateSavage(b);
        if (sa!=sb){
            if (sa) return "raid";        // дикая орда грабит цивилизованных
            return "purge";               // цивилизованные идут истребить злое царство
        }
        // ищем «приз» на территории b у границы с a
        double bestFert=0; int fertHex=-1; int goldHex=-1; int riverHex=-1;
        for (int h : a.hexes){
            int nb6[6]; int nn=m.neighInto(h,nb6);
            for (int ki=0; ki<nn; ++ki){ int nb=nb6[ki];
                if (D.hexOwner[nb]!=b.id) continue;
                if (m.fertility[nb]>bestFert){bestFert=m.fertility[nb]; fertHex=nb;}
                { int gg=D.hexGoodCached(nb); if (gg==G_GOLD||gg==G_RARE) goldHex=nb; }
                if (m.isRiver(nb)) riverHex=nb;
            }
        }
        // вражда/реваншизм
        bool foe = std::find(a.enemies.begin(),a.enemies.end(),b.id)!=a.enemies.end();
        if (foe && D.rng.chance(0.5)){ return "revenge"; }
        // ВОЙНА ВЕРЫ: благочестивая/фанатичная держава охотно идёт на иноверца, а
        // законопослушная — крестовым походом на тёмный культ. Проверяем РАНЬШЕ
        // ресурсных поводов, иначе вера всегда тонет в борьбе за золото/долины.
        if (a.religionId>=0 && a.religionId!=b.religionId){
            bool aZeal = a.ethos.piety>60 ||
                (a.religionId<(int)D.religions.size() && D.religions[a.religionId].zeal>65);
            bool bEvil = b.religionId>=0 && b.religionId<(int)D.religions.size() && D.religions[b.religionId].evil;
            bool aHoly = a.religionId<(int)D.religions.size() && !D.religions[a.religionId].evil;
            // против иноверца — при рвении; крестовый поход на тёмную веру — почти всегда
            if (bEvil && aHoly && a.ethos.order>50 && D.rng.chance(0.7)) return "religious";
            if (b.religionId>=0 && aZeal && D.rng.chance(0.55)) return "religious";
            // обращать язычников-безбожников огнём и мечом тоже бывает (реже)
            if (b.religionId<0 && aZeal && a.ethos.militarism>55 && D.rng.chance(0.25)) return "religious";
        }
        if (goldHex>=0 && D.rng.chance(0.6)){ targetHexOut=goldHex; return "gold"; }
        if (fertHex>=0 && bestFert>0.6 && D.rng.chance(0.6)){ targetHexOut=fertHex; return "fertile-valley"; }
        // T2: контроль торгового узла. Если сосед наживается на транзите нашей
        // торговли (берёт с неё пошлину), война за узел имеет реальную экономическую
        // ставку — выше слабого речного повода.
        {
            int nodeHex=tradeNodeHexAgainst(a,b);
            if (nodeHex>=0 && D.rng.chance(0.6)){ targetHexOut=nodeHex; return "trade-route"; }
        }
        if (riverHex>=0 && D.rng.chance(0.4)){ targetHexOut=riverHex; return "river-trade"; }
        return "conquest";
    }

    bool sharesBorder(State& a, State& b) {
        auto& D = self(); auto& m=*D.map;
        for (int h:a.hexes) for(int nb:m.neigh(h)) if(D.hexOwner[nb]==b.id) return true;
        return false;
    }

    // Кэш приграничного соседства, строится ОДИН раз за тик одним проходом по
    // hexOwner — устраняет O(states^2 * hexes) сканы в войне/дипломатии/торговле.
    void rebuildBorderCache() {
        auto& D = self();
        D.borderAdj.clear();
        auto& m = *D.map;
        int nb6[6];
        for (int i=0;i<m.N();++i){
            int o=D.hexOwner[i]; if(o<0) continue;
            int nn = m.neighInto(i, nb6);
            for (int k=0;k<nn;++k){
                int p=D.hexOwner[nb6[k]];
                if (p>=0 && p!=o){
                    D.borderAdj.insert(((uint64_t)std::min(o,p)<<32)|(uint32_t)std::max(o,p));
                }
            }
        }
    }
    bool borderCached(int a,int b){
        if(a==b) return false;
        return self().borderAdj.count(((uint64_t)std::min(a,b)<<32)|(uint32_t)std::max(a,b))>0;
    }

    bool hasTreatyBlocking(int a, int b) {
        auto& D = self();
        for (auto& t : D.treaties){
            if (!t.active||t.broken) continue;
            if ((t.kind==Treaty::NonAggression||t.kind==Treaty::Alliance) &&
                ((t.a==a&&t.b==b)||(t.a==b&&t.b==a))) return true;
        }
        return false;
    }

    int findWarBetween(int a, int b) {
        auto& D = self();
        for (auto& w : D.wars){ if(!w.active) continue;
            if ((w.attacker==a&&w.defender==b)||(w.attacker==b&&w.defender==a)) return w.id; }
        return -1;
    }

    void maybeDeclareWar() {
        auto& D = self();
        if (D.livingCache.size()<2) return;
        // ГЛОБАЛЬНАЯ УСТАЛОСТЬ ОТ ВОЙНЫ: чем выше доля воюющих держав, тем меньше
        // охоты начинать новые войны — мир может «выдыхаться» в покой.
        int activeW=0; for(auto&w:D.wars) if(w.active)activeW++;
        double warSat=(double)activeW/std::max(1,(int)D.livingCache.size());
        double weariness=std::max(0.0,1.0-warSat*1.4);
        bool darknessAbroad = activeGlobalThreat();
        if (weariness<0.03 && !darknessAbroad) return;
        std::vector<std::pair<int,int>> borders;
        for (uint64_t key : D.borderAdj){
            int ai=(int)(key>>32), bi=(int)(key&0xffffffff);
            if (D.states[ai].ended>=0 || D.states[bi].ended>=0) continue;
            if (findWarBetween(ai,bi)>=0) continue;
            borders.push_back({ai,bi});
        }
        if (borders.empty()) return;
        for (auto& pr : borders) {
            int ai=pr.first, bi=pr.second;
            if (D.rng.chance(0.5)) std::swap(ai,bi);
            State&A=D.states[ai], &B=D.states[bi];
            // держава в тёмном веке зализывает раны, не нападает
            if (A.darkAgeUntil>=0 && D.year<A.darkAgeUntil) continue;
            // расовая война (зло vs добро) идёт почти независимо от общей усталости
            bool raceWar = stateSavage(A)!=stateSavage(B);
            double wear = raceWar ? std::max(weariness,0.6) : weariness;
            double drive = (0.03 + 0.0015*(A.ethos.militarism-40)
                         + 0.001*currentAmbition(A)) * wear;
            drive *= D.curDirective.warDrive;     // R: режиссёрская ритмика (×1.0 по умолчанию)
            if (raceWar) drive += 0.10;          // непримиримая вражда добра и зла
            // D3: доверие влияет на порыв к войне (+/-0.04 при доверии 0/100).
            // Долгие союзы/торговля копят доверие → реже воюют; вероломство при
            // высоком cunning остаётся явным исключением (ветка betrayal ниже).
            drive += -0.04 * (trustOf(A,bi) - 50.0)/50.0;
            int peekHex=-1; std::string peek=pickCasus(A,B,peekHex);
            if (peek=="gold"||peek=="fertile-valley") drive+=0.03*wear;
            if (peek=="trade-route") drive+=0.05*wear;   // T2: узел стоит войны
            if (peek=="revenge") drive+=0.05;    // месть сильнее усталости
            // ВО ВРЕМЯ МИРОВОЙ УГРОЗЫ: честные заняты тьмой, но корыстные (жестокие/
            // хаотичные/честолюбивые/дикие) пользуются хаосом и бьют в спину ослабленным;
            // далёкие могут вовсе не вмешиваться. Это расшатывает «застывший» поздний мир.
            if (darknessAbroad){
                bool opportunist = stateSavage(A)||A.ethos.cruelty>58||A.ethos.order<42||currentAmbition(A)>72;
                if (inActiveCoalition(ai) && !opportunist) continue;
                if (!opportunist && !raceWar && D.rng.chance(0.6)) continue;
                bool targetWeak = B.stability<48 || (B.darkAgeUntil>=0&&D.year<B.darkAgeUntil) || inActiveCoalition(bi);
                if (opportunist){ drive += 0.05; if(targetWeak) drive += 0.07; }
            }
            if (A.power < B.power*0.6) drive*=0.3;
            bool blocked = hasTreatyBlocking(ai,bi);
            bool betrayal=false;
            if (blocked){
                bool tempting = (peek=="gold"||peek=="fertile-valley"||peek=="revenge");
                if (currentCunning(A)>60 && A.power>B.power*1.2 &&
                    (tempting||D.rng.chance(0.3)) && D.rng.chance(0.12))
                    betrayal=true;
                else continue;
            }
            if (!D.rng.chance(std::min(0.6,drive))) continue;
            int targetHex=-1;
            std::string casus = betrayal? "betrayal" : pickCasus(A,B,targetHex);
            if (betrayal) breakTreatiesBetween(ai,bi,ai);
            declareWar(ai,bi,casus,targetHex);
            return;  // не более одной новой войны за год — гасит эскалацию
        }
    }

    void declareWar(int ai, int bi, const std::string& casus, int targetHex) {
        auto& D = self();
        War w; w.id=(int)D.wars.size(); w.attacker=ai; w.defender=bi;
        w.casus=casus; w.targetHex=targetHex; w.startYear=D.year;
        State&A=D.states[ai], &B=D.states[bi];
        w.intensity = std::max(20, std::min(95,
            (int)(40 + (A.ethos.militarism-50)*0.4 + (casus=="revenge"?20:0)
                  + (casus=="betrayal"?15:0))));
        w.attackerSide.push_back(ai); w.defenderSide.push_back(bi);
        // союзники втягиваются (по альянсам)
        for (int al : A.allies) if(D.states[al].ended<0 && al!=bi) w.attackerSide.push_back(al);
        for (int al : B.allies) if(D.states[al].ended<0 && al!=ai) w.defenderSide.push_back(al);
        // D2: сюзерен призывает вассалов; данник с низким доверием/высокой амбицией откажет
        auto levy=[&](std::vector<int>& side, State& lord, int enemy){
            for(int v : lord.vassals){
                if(v<0||v>=(int)D.states.size()||D.states[v].ended>=0||v==enemy) continue;
                if(std::find(side.begin(),side.end(),v)!=side.end()) continue; // уже втянут союзником
                double tr=trustOf(D.states[v],lord.id);
                double refuseP=std::clamp(0.18 + (50.0-tr)/150.0
                              + (currentAmbition(D.states[v])-50)/200.0, 0.05, 0.80);
                if(D.rng.chance(refuseP)) continue;     // вассал уклонился от призыва
                side.push_back(v); D.vassalLevies++;
            }
        };
        levy(w.attackerSide, A, bi);
        levy(w.defenderSide, B, ai);
        D.wars.push_back(w);
        if (casus=="trade-route") D.tradeNodeWars++;   // T2 diagnostic
        // вражда фиксируется
        addEnemy(ai,bi); addEnemy(bi,ai);
        std::string why =
            casus=="fertile-valley"?"over the fertile valleys of the frontier":
            casus=="gold"?"to seize the gold and ore of the borderlands":
            casus=="river-trade"?"for control of the river trade":
            casus=="trade-route"?"to seize a toll-rich trade node":
            casus=="religious"?"as a war of faith":
            casus=="raid"?"in a savage raid for plunder and slaves":
            casus=="purge"?"in a crusade to scour the dark folk from the land":
            casus=="revenge"?"to avenge old wrongs":
            casus=="betrayal"?"in a sudden treacherous strike":
            casus=="reclaim"?"to reclaim lost lands":"of conquest";
        D.chron.log(D.year,"war","["+A.name+"] declares war on ["+B.name+"] "+why+".");
        // D1: союзники, втянутые в войну — отразить в хронике
        auto nameJoin=[&](const std::vector<int>& side,int leader)->std::string{
            std::string s; int n=0; for(int al:side){ if(al==leader) continue;
                if(n++) s+=", "; s+="["+D.states[al].name+"]"; } return s; };
        std::string aAllies=nameJoin(w.attackerSide,ai), bAllies=nameJoin(w.defenderSide,bi);
        if(!aAllies.empty()) D.chron.log(D.year,"war",aAllies+" march to the aid of ["+A.name+"].");
        if(!bAllies.empty()) D.chron.log(D.year,"war",bAllies+" stand with ["+B.name+"] against the invader.");
        // запись о вероломстве у столицы предателя
        if (casus=="betrayal" && A.capitalSite>=0)
            D.addRecord(A.capitalSite,"war","["+A.name+"] broke its oath and fell upon ["+
                        B.name+"] in year "+std::to_string(D.year)+".", -1, ai);
    }

    // Один тик активной войны: битвы, грабёж, истощение, проверка мира.
    void updateWars() {
        auto& D = self();
        for (auto& w : D.wars) {
            if (!w.active) continue;
            State&A=D.states[w.attacker], &B=D.states[w.defender];
            if (A.ended>=0 || B.ended>=0){ endWar(w, A.ended>=0?"defender prevails":"attacker prevails"); continue; }
            // пауза (серия конфликтов — «столетняя война»)
            if (w.lullUntil>=0 && D.year<w.lullUntil) continue;
            if (w.lullUntil>=0 && D.year>=w.lullUntil){ w.lullUntil=-1;
                D.chron.log(D.year,"war","War between ["+A.name+"] and ["+B.name+
                            "] flares up again."); }

            // число сражений в этом году ~ intensity
            int nb = (w.intensity>70?2:1);
            for (int b=0;b<nb;++b){
                if (!D.rng.chance(0.55)) continue;
                resolveBattle(w);
            }
            // истощение копится
            double base = 0.5 + w.intensity*0.02;
            w.exhaustA += base*(0.5+D.rng.real()) * (A.prosperity<40?1.4:1.0);
            w.exhaustB += base*(0.5+D.rng.real()) * (B.prosperity<40?1.4:1.0);
            // экономический урон от ведения войны
            A.treasury=std::max(0.0,A.treasury-0.5); B.treasury=std::max(0.0,B.treasury-0.5);
            A.stability-=0.2; B.stability-=0.2;

            // условия мира
            int dur = D.year - w.startYear;
            bool aBroken = A.hexes.size()<=1 || (A.capitalCity>=0 && D.cities[A.capitalCity].razed);
            bool bBroken = B.hexes.size()<=1 || (B.capitalCity>=0 && D.cities[B.capitalCity].razed);
            if (bBroken){ occupyLoser(w, w.attacker, w.defender); endWar(w,"attacker victory"); continue; }
            if (aBroken){ occupyLoser(w, w.defender, w.attacker); endWar(w,"defender victory"); continue; }

            // обоюдное истощение → пауза (серия конфликтов) или мир
            // «равные» = истощение копится симметрично (ни один не доминирует)
            double exMax=std::max(w.exhaustA,w.exhaustB), exMin=std::min(w.exhaustA,w.exhaustB);
            bool evenlyMatched = exMin > exMax*0.7;
            if (w.exhaustA>50 && w.exhaustB>50){
                if (evenlyMatched && dur<110 && w.lullCount<4 && D.rng.chance(0.75)){
                    w.lullUntil = D.year + D.rng.range(8,25);
                    w.exhaustA*=0.4; w.exhaustB*=0.4; w.lullCount++;
                    D.chron.log(D.year,"war","["+A.name+"] and ["+B.name+
                                "] agree an uneasy truce — but the quarrel is not settled.");
                } else {
                    endWar(w,"exhausted peace");
                }
                continue;
            }
            if (w.exhaustA>85 || w.exhaustB>85){
                endWar(w, w.exhaustA>w.exhaustB?"defender holds":"attacker prevails");
            }
        }
    }

    // ── D1: вклад союзников в сражение ───────────────────────────────────
    // Столичный гекс державы (для логистики/дистанции); запасной — первый гекс.
    int capitalHexOf(State& s){
        auto&D=self();
        if(s.capitalCity>=0 && s.capitalCity<(int)D.cities.size()){
            int h=D.cities[s.capitalCity].hex; if(h>=0) return h; }
        return s.hexes.empty()? -1 : s.hexes.front();
    }
    int hexGridDist(int h1,int h2){
        auto&m=*self().map; if(h1<0||h2<0) return 999;
        int dc=std::abs(h1%m.W - h2%m.W), dr=std::abs(h1/m.W - h2/m.W);
        return std::max(dc,dr);                       // Chebyshev — дёшево, годится для затухания
    }
    // Доля участия союзника 0..0.6: тем выше, чем ближе раса (pairAffinity) и
    // столицы (логистика). Для самого лидера стороны — 1.0.
    double allyInvolvement(int leaderId, int memberId){
        auto&D=self();
        if(memberId==leaderId) return 1.0;
        State&L=D.states[leaderId], &M=D.states[memberId];
        double affF = std::clamp(0.5 + pairAffinity(L,M)*0.5, 0.2, 1.0);   // ~0.2..1.0
        double distF= 1.0/(1.0 + hexGridDist(capitalHexOf(L),capitalHexOf(M))/8.0);
        return std::clamp(0.45*affF*distF, 0.0, 0.6); // потолок 0.6 — не «мировая война»
    }
    // E1: мобресурс — доля населения, выставляемая под ружьё (выше у милитаристов),
    // и качество войск (растёт с уровнем развития).
    double levyOf(State& s){
        double factor = std::clamp(0.04 + 0.0006*(s.ethos.militarism-50), 0.02, 0.10);
        return std::max(0.0, s.population*factor);
    }
    double troopQuality(State& s){ return 0.6 + 0.15*std::min(4,s.devLevel); } // 0.6..1.2
    // Вклады стороны: для каждого живого участника — (id, участие, выставленный мобресурс).
    // total = боевая сила стороны (levy·quality·involvement); engaged = живой состав;
    // pop = задействованное население (для относительной убыли/истощения).
    struct SideContrib { std::vector<std::array<double,3>> mem; double total=0,engaged=0,pop=0; };
    SideContrib computeSide(const std::vector<int>& side, int leaderId){
        auto&D=self(); SideContrib sc;
        for(int id : side){
            if(id<0 || id>=(int)D.states.size() || D.states[id].ended>=0) continue;
            double inv = allyInvolvement(leaderId, id);
            if(id!=leaderId){
                double trustML = trustOf(D.states[id], leaderId);
                double evadeP  = std::clamp(0.10 + (50.0-trustML)/200.0, 0.02, 0.45);
                if(D.rng.chance(evadeP)) inv = 0.0;                          // уклонился в этом бою
            }
            double lv = levyOf(D.states[id]);
            sc.mem.push_back({(double)id, inv, lv});
            sc.total   += lv * troopQuality(D.states[id]) * inv;
            sc.engaged += lv * inv;
            sc.pop     += D.states[id].population * inv;
        }
        return sc;
    }
    // E2: списать АБСОЛЮТНЫЕ потери по стороне (пропорц. выставленному мобресурсу),
    // прямо из населения; накопить истощение по относительной убыли мобресурса.
    void applyCasualties(SideContrib& sc, double pool, double& exhaustField){
        auto&D=self();
        if(sc.engaged<=1e-6){ return; }
        double dealt=0;
        for(auto&e : sc.mem){ int id=(int)e[0]; double inv=e[1], lv=e[2];
            if(inv<=0) continue;
            double share = (lv*inv)/sc.engaged;
            double cas = pool*share;
            State&S=D.states[id];
            S.population = std::max(1.0, S.population - cas);
            S.warCas += cas; dealt += cas;
        }
        // истощение тем быстрее, чем больше выбито относительно населения стороны
        exhaustField = std::min(100.0, exhaustField + std::min(9.0, 60.0*dealt/std::max(1.0,sc.pop)));
        D.warDeaths += dealt;
    }

    // Сражение: мощь СТОРОНЫ (лидер + союзники) толкает фронт; потери
    // размазываются по стороне пропорционально вкладу; захват хекса — у главных.
    void resolveBattle(War& w) {
        auto& D = self(); auto& m=*D.map;
        State&A=D.states[w.attacker], &B=D.states[w.defender];
        w.battles++;
        SideContrib sa = computeSide(w.attackerSide, w.attacker);
        SideContrib sb = computeSide(w.defenderSide, w.defender);
        double basePa = sa.total>1e-6 ? sa.total : A.power;   // защита от «все уклонились»
        double basePb = sb.total>1e-6 ? sb.total : B.power;
        double pa = basePa*(0.7+D.rng.real()*0.6);
        double pb = basePb*(0.7+D.rng.real()*0.6);
        bool aWins = pa>pb;
        State& winner = aWins?A:B; State& loser = aWins?B:A;
        // E2: масштаб сражения задаёт МЕНЬШИЙ выставленный мобресурс; потери —
        // абсолютные (в людях), тяжелее у проигравшего. Крупные армии теряют больше
        // людей абсолютно; мелкая держава может «надорваться» одной войной.
        double scale = std::max(1.0, std::min(sa.engaged, sb.engaged));
        double loseRate=0.22, winRate=0.09;
        double poolA = (aWins?winRate:loseRate)*scale;   // потери стороны-атакующего
        double poolB = (aWins?loseRate:winRate)*scale;   // потери стороны-обороняющегося
        applyCasualties(sa, poolA, w.exhaustA);
        applyCasualties(sb, poolB, w.exhaustB);
        (void)winner; (void)loser;
        // переход 1 пограничного хекса от проигравшего к победителю (главные участники)
        int grab=-1;
        for (int h : winner.hexes){
            for (int nb2 : m.neigh(h)) if(D.hexOwner[nb2]==loser.id){ grab=nb2; break; }
            if (grab>=0) break;
        }
        if (grab>=0){ claimHex(winner.id,grab); w.hexesTaken++;
            // есть ли на этом/соседнем хексе город проигравшего → марш на город
            int cityHere=-1;
            for (int cid:loser.cityIds){ if(D.cities[cid].razed) continue;
                if(D.cities[cid].hex==grab){cityHere=cid;break;} }
            if (cityHere<0)
                for(int cid:loser.cityIds){ if(D.cities[cid].razed)continue;
                    for(int nb2:m.neigh(grab)) if(D.cities[cid].hex==nb2){cityHere=cid;break;}
                    if(cityHere>=0)break; }
            if (cityHere>=0) marchOnCity(w, winner, loser, cityHere);
        }
    }

    // Грабёж / сожжение / захват города.
    void marchOnCity(War& w, State& attacker, State& defender, int cityId) {
        auto& D = self();
        City& c = D.cities[cityId];
        double cruelty = attacker.ethos.cruelty;
        // решаем исход
        double razeP = 0.06 + cruelty*0.004 + (w.intensity>70?0.05:0);
        double occupyP = (attacker.power>defender.power*1.5)?0.35:0.10;
        if (stateSavage(attacker)){ razeP += 0.15; occupyP = 0.0; }  // орды жгут и грабят, но не удерживают
        double roll = D.rng.real();
        if (c.capital) razeP*=0.7; // столицу жгут реже, но эффект катастрофичен

        if (roll < razeP) {
            // СОЖЖЕНИЕ
            double urbanDead = c.population;          // E3(b): горожане гибнут/бегут
            c.razed=true; c.razedYear=D.year; c.population=0.2;
            defender.population = std::max(1.0, defender.population - urbanDead*0.85);
            defender.warCas += urbanDead*0.85;
            w.citiesRazed++;
            if (c.siteId>=0){ D.sites[c.siteId].abandoned=D.year;
                D.sites[c.siteId].kind = D.sites[c.siteId].kind=="capital-tomb"?
                    "ruined-catacomb":"ruins";
                D.addRecord(c.siteId,"war","The city of "+c.name+" was put to the torch by ["+
                    attacker.name+"] in year "+std::to_string(D.year)+".",-1,attacker.id); }
            defender.stability-=8; defender.prosperity-=10;
            if (c.capital) D.ambientFate(defender.id,"saw the capital "+c.name+" fall and burn to ["+attacker.name+"]");
            D.chron.log(D.year,"war","["+attacker.name+"] burns "+c.name+
                (c.capital?", the capital of ["+defender.name+"], to the ground!":" to the ground."));
            // hex освобождается (выжженная земля), не присоединяется
            if (c.capital){
                defender.legitimacy-=25; defender.stability-=12;
                relocateCapital(defender);
                // государство может не пережить потерю столицы
                if (defender.hexes.size()<=2 || defender.stability<10){
                    if (D.aliveCount()>8) D.killState(defender,
                        "destruction of its capital by "+attacker.name);
                }
            }
        } else if (roll < razeP+occupyP) {
            // ЗАХВАТ города (хекс переходит, население частично сохраняется)
            int oldOwner=c.stateId;
            claimHex(attacker.id, c.hex);
            // переписать принадлежность города
            auto& oc = D.states[oldOwner].cityIds;
            oc.erase(std::remove(oc.begin(),oc.end(),cityId),oc.end());
            c.stateId=attacker.id; double sackLoss=c.population*0.3; c.population*=0.7; c.sacked=true; c.sackedYear=D.year;
            defender.population=std::max(1.0,defender.population-sackLoss*0.7); defender.warCas+=sackLoss*0.7;
            c.capital=false;
            attacker.cityIds.push_back(cityId);
            absorbPeople(attacker, defender.dominantPeople);
            w.citiesSacked++;
            if(c.siteId>=0) D.sites[c.siteId].ownerHistory.push_back(attacker.id);
            D.chron.log(D.year,"war","["+attacker.name+"] takes the city of "+c.name+
                        " from ["+defender.name+"].");
        } else {
            // ГРАБЁЖ и отступление (хекс не переходит)
            double loot = c.population*0.8 + defender.treasury*0.3;
            attacker.treasury += loot*0.5; attacker.wealth += loot*0.2;
            defender.treasury *= 0.6; defender.wealth*=0.85;
            double sackLoss=c.population*0.3; c.population*=0.7; c.sacked=true; c.sackedYear=D.year;
            defender.population=std::max(1.0,defender.population-sackLoss*0.5); defender.warCas+=sackLoss*0.5;
            defender.prosperity-=6;
            w.citiesSacked++;
            D.chron.log(D.year,"war","["+attacker.name+"] sacks and plunders "+c.name+
                        ", then withdraws with the spoils.");
        }
        defender.prosperity=std::max(0.0,defender.prosperity);
        defender.stability=std::max(0.0,defender.stability);
    }

    // Полный разгром: победитель забирает хексы/города проигравшего state.
    void occupyLoser(War& w, int winnerId, int loserId) {
        auto& D = self();
        State& W=D.states[winnerId]; State& L=D.states[loserId];
        // ДИКАЯ ОРДА не управляет завоёванным — она грабит и уходит: держава
        // проигравшего рушится, а земли возвращаются в дикость (их освободит killState).
        if (stateSavage(W)){
            W.power+=L.power*0.25; W.wealth=std::min(200.0,W.wealth+L.wealth*0.4);
            std::string cause="overrun and sacked by the "+stateRace(W)+" of "+W.name;
            if (D.aliveCount()>8) D.killState(L,cause);
            return;
        }
        std::string cause = "conquered by "+W.name;
        if (W.ethos.cruelty>70) cause+=" (population subjugated)";
        // перенести хексы
        std::vector<int> toMove = L.hexes;
        for (int h: toMove) claimHex(winnerId,h);
        // перенести уцелевшие города
        for (int cid : L.cityIds){ City&c=D.cities[cid]; if(c.razed) continue;
            c.stateId=winnerId; c.capital=false; W.cityIds.push_back(cid);
            if(c.siteId>=0) D.sites[c.siteId].ownerHistory.push_back(winnerId); }
        W.power+=L.power*0.4;
        absorbPeople(W, L.dominantPeople);
        for(int p:L.peoples) absorbPeople(W,p);
        if (D.aliveCount()>8) D.killState(L,cause);
        maybeTierUp(W);
    }

    void endWar(War& w, const std::string& outcome) {
        auto& D = self();
        w.active=false; w.endYear=D.year; w.outcome=outcome;
        int dur = D.year-w.startYear;
        D.chron.log(D.year,"war","The war between ["+D.states[w.attacker].name+
            "] and ["+D.states[w.defender].name+"] ends after "+std::to_string(dur)+
            " years ("+outcome+"; "+std::to_string(w.battles)+" battles, "+
            std::to_string(w.hexesTaken)+" lands changed hands, "+
            std::to_string(w.citiesSacked)+" sacked, "+std::to_string(w.citiesRazed)+" razed).");
        // долгая кровавая война оставляет вражду; короткая может «обнулиться»
        if (dur>40 || w.citiesRazed>0){ /* вражда остаётся в enemies */ }
        else if (D.rng.chance(0.4)){ removeEnemy(w.attacker,w.defender);
                                     removeEnemy(w.defender,w.attacker); }
        // C2/C3: судьба правителей по итогам войны
        std::string an=D.states[w.attacker].name, bn=D.states[w.defender].name;
        bool decisive = outcome.find("victory")!=std::string::npos;
        int winnerId=-1;
        if(outcome.find("attacker")!=std::string::npos) winnerId=w.attacker;
        else if(outcome.find("defender")!=std::string::npos) winnerId=w.defender;
        if(winnerId>=0){
            int loserId = (winnerId==w.attacker)?w.defender:w.attacker;
            D.ambientFate(winnerId,"prevailed in the war against ["+D.states[loserId].name+"]");
            D.ambientFate(loserId, "was defeated in the war against ["+D.states[winnerId].name+"]");
            bool great = dur>=40 || w.citiesRazed>0 || w.battles>=8;   // великая война
            if(decisive && great && D.states[winnerId].royalDynastyId>=0)
                D.promoteToFigure(D.currentRuler(D.states[winnerId]).gid,"warlord","the Conqueror",
                    std::string("won ")+(dur>=40?"the decades-long war":"a great war")+" against ["+D.states[loserId].name+"]");
        } else {
            D.ambientFate(w.attacker,"fought a long war with ["+bn+"] that ended in an uneasy peace");
            D.ambientFate(w.defender,"fought a long war with ["+an+"] that ended in an uneasy peace");
        }
    }

    // ===================================================================
    // ДИПЛОМАТИЯ / ДОГОВОРЫ / ДОВЕРИЕ
    // ===================================================================
    double& trustOf(State& s, int other){
        auto it=s.trust.find(other); if(it==s.trust.end()){ s.trust[other]=50.0; }
        return s.trust[other];
    }
    void addEnemy(int a,int b){ auto&e=self().states[a].enemies;
        if(std::find(e.begin(),e.end(),b)==e.end()) e.push_back(b);
        trustOf(self().states[a],b)=std::max(0.0,trustOf(self().states[a],b)-40); }
    void removeEnemy(int a,int b){ auto&e=self().states[a].enemies;
        e.erase(std::remove(e.begin(),e.end(),b),e.end()); }
    void addAlly(int a,int b){ auto&v=self().states[a].allies;
        if(std::find(v.begin(),v.end(),b)==v.end()) v.push_back(b); }

    void breakTreatiesBetween(int a,int b,int by){
        auto& D=self();
        for (auto& t : D.treaties){
            if(!t.active||t.broken) continue;
            if(((t.a==a&&t.b==b)||(t.a==b&&t.b==a))){
                t.broken=true; t.brokenYear=D.year; t.brokenBy=by; t.active=false;
            }
        }
        // союз разрывается
        auto& al=D.states[a].allies; al.erase(std::remove(al.begin(),al.end(),b),al.end());
        auto& bl=D.states[b].allies; bl.erase(std::remove(bl.begin(),bl.end(),a),bl.end());
        // репутация рушится у всех наблюдателей
        for (auto& s : D.states){ if(s.ended>=0||s.id==by) continue;
            trustOf(s,by)=std::max(0.0,trustOf(s,by)-15); }
        D.chron.log(D.year,"diplomacy","["+D.states[by].name+
            "] treacherously breaks its treaty with ["+
            D.states[by==a?b:a].name+"] — its word is now suspect across the world.");
    }

    void signTreaty(int a,int b,Treaty::Kind k){
        auto& D=self();
        Treaty t; t.id=(int)D.treaties.size(); t.kind=k; t.a=a; t.b=b;
        t.signedYear=D.year;
        if (k==Treaty::NonAggression||k==Treaty::Trade) t.expiresYear=D.year+D.rng.range(20,60);
        D.treaties.push_back(t);
        if (k==Treaty::Alliance){ addAlly(a,b); addAlly(b,a); }
        trustOf(D.states[a],b)+=10; trustOf(D.states[b],a)+=10;
        D.chron.log(D.year,"diplomacy","["+D.states[a].name+"] and ["+D.states[b].name+
                    "] sign a "+treatyName(k)+".");
    }

    void updateDiplomacy2() {
        auto& D=self();
        auto& living = D.livingCache;
        if (living.size()<2) return;

        // истечение договоров
        for (auto& t : D.treaties){ if(!t.active) continue;
            if(t.expiresYear>=0 && D.year>=t.expiresYear){ t.active=false; } }

        // дрейф доверия ТОЛЬКО по релевантным парам (союзники/враги/партнёры/границы)
        // — вместо O(n^2) скана всех пар. Базовый дрейф к нейтралам не нужен:
        // доверие меняется там, где есть отношения.
        for (int id : living){ State&s=D.states[id];
            for (int al : s.allies){ if(D.states[al].ended<0) trustOf(s,al)=std::min(100.0,trustOf(s,al)+0.3); }
            for (int p : s.tradePartners){ if(D.states[p].ended<0) trustOf(s,p)=std::min(100.0,trustOf(s,p)+0.05); }
        }
        // D4: затухание вражды. В мирные годы старые обиды остывают — доверие к
        // бывшему врагу медленно растёт; перешагнув порог примирения, пара покидает
        // enemies (путь «война → вражда → затухание → возможный союз»). Пары
        // «добро vs зло» ниже обнуляются заново — их вражда вечна.
        for (int id : living){ State&s=D.states[id];
            if(s.enemies.empty()) continue;
            std::vector<int> reconciled;
            for(int e : s.enemies){
                if(e<0||e>=(int)D.states.size()||D.states[e].ended>=0){ reconciled.push_back(e); continue; }
                if(findWarBetween(id,e)>=0) continue;        // пока воюют — обида не остывает
                double& t=trustOf(s,e); t=std::min(100.0, t+0.45);
                if(t>=38.0) reconciled.push_back(e);         // примирение
            }
            for(int e : reconciled){ if(findWarBetween(id,e)<0 && D.states[e].ended<0) D.grudgesHealed++; removeEnemy(id,e); }
        }
        // приграничные пары: милитаристы косятся на соседей (из кэша borderAdj)
        for (uint64_t key : D.borderAdj){
            int a=(int)(key>>32), b=(int)(key&0xffffffff);
            if (D.states[a].ended>=0||D.states[b].ended>=0) continue;
            if (findWarBetween(a,b)>=0) continue;
            // ДОБРО vs ЗЛО на одной границе: вечная вражда. Доверие в ноль, и они
            // числятся врагами — поэтому цивилизованные соседи с общим диким врагом
            // охотно сбиваются во временные союзы против него.
            if (stateSavage(D.states[a])!=stateSavage(D.states[b])){
                trustOf(D.states[a],b)=0; trustOf(D.states[b],a)=0;
                if(std::find(D.states[a].enemies.begin(),D.states[a].enemies.end(),b)==D.states[a].enemies.end())
                    addEnemy(a,b);
                if(std::find(D.states[b].enemies.begin(),D.states[b].enemies.end(),a)==D.states[b].enemies.end())
                    addEnemy(b,a);
                continue;
            }
            double aff = pairAffinity(D.states[a],D.states[b]);
            if (D.states[a].ethos.militarism>60) trustOf(D.states[a],b)=std::max(0.0,trustOf(D.states[a],b)-0.1);
            if (D.states[b].ethos.militarism>60) trustOf(D.states[b],a)=std::max(0.0,trustOf(D.states[b],a)-0.1);
            // расовая приязнь/неприязнь медленно тянет доверие в свою сторону
            trustOf(D.states[a],b)=std::clamp(trustOf(D.states[a],b)+aff*0.12,0.0,100.0);
            trustOf(D.states[b],a)=std::clamp(trustOf(D.states[b],a)+aff*0.12,0.0,100.0);
            bool foeAB=std::find(D.states[a].enemies.begin(),D.states[a].enemies.end(),b)!=D.states[a].enemies.end();
            if(!foeAB){ trustOf(D.states[a],b)=std::min(100.0,trustOf(D.states[a],b)+0.06);
                        trustOf(D.states[b],a)=std::min(100.0,trustOf(D.states[b],a)+0.06); }
        }

        // заключить договор: кандидаты из приграничных пар + общая вера/враг
        if (D.rng.chance(0.20)){
            std::vector<std::pair<int,int>> cand;
            for (uint64_t key : D.borderAdj){
                int a=(int)(key>>32), b=(int)(key&0xffffffff);
                if (D.states[a].ended>=0||D.states[b].ended>=0) continue;
                State&A=D.states[a],&B=D.states[b];
                if (findWarBetween(a,b)>=0) continue;
                if (stateSavage(A)!=stateSavage(B)) continue;   // добро и зло не заключают союзов
                if (std::find(A.enemies.begin(),A.enemies.end(),b)!=A.enemies.end()) continue;
                if (std::find(A.allies.begin(),A.allies.end(),b)!=A.allies.end()) continue;
                cand.push_back({a,b});
            }
            if (!cand.empty()){
                auto pr = cand[D.rng.below((uint32_t)cand.size())];
                int a=pr.first,b=pr.second; State&A=D.states[a],&B=D.states[b];
                if (trustOf(A,b)>50){
                    bool sameFaith=A.religionId>=0&&A.religionId==B.religionId;
                    bool sharedEnemy=false;
                    for(int e:A.enemies) if(std::find(B.enemies.begin(),B.enemies.end(),e)!=B.enemies.end()){sharedEnemy=true;break;}
                    Treaty::Kind k = (sameFaith||sharedEnemy)?Treaty::Alliance :
                                     (A.ethos.mercantile>55&&B.ethos.mercantile>55)?Treaty::Trade :
                                     Treaty::NonAggression;
                    if (k==Treaty::NonAggression && (A.ethos.militarism>62||B.ethos.militarism>62)
                        && !D.rng.chance(0.3)) { /* skip */ }
                    else signTreaty(a,b,k);
                }
            }
        }

        // сильный милитарист делает слабого соседа данником (вместо войны)
        if (D.rng.chance(0.04)){
            int a=living[D.rng.below((uint32_t)living.size())];
            State&A=D.states[a];
            if (A.ethos.militarism>50 && A.power>10){
                int best=-1; double bp=1e9;
                for(int id:living){ if(id==a)continue; State&T=D.states[id];
                    if(T.overlord>=0)continue;
                    if(!sharesBorder(A,T))continue;
                    if(T.power<bp){bp=T.power;best=id;} }
                if(best>=0 && A.power>D.states[best].power*2.0){
                    State&T=D.states[best]; T.overlord=a; A.vassals.push_back(best);
                    signTreaty(a,best,Treaty::Tribute);
                    D.chron.log(D.year,"diplomacy","["+T.name+"] bends the knee to ["+
                                A.name+"] as a tributary.");
                }
            }
        }
    }

    // --- мелкие хелперы доступа к характеру правителя -------------------
    int currentAmbition(State& s){ return self().currentRuler(s).ambition; }
    int currentCunning(State& s){ return self().currentRuler(s).cunning; }

    // ===================================================================
    // ЗДОРОВЬЕ МИРА (для исхода нашествий и катастроф)
    // ===================================================================
    double worldHealth() {
        auto& D=self(); auto& living=D.livingCache;
        if (living.empty()) return 0.0;
        double tre=0,pop=0,sta=0; int n=(int)living.size();
        for (int id:living){ State&s=D.states[id];
            tre+=s.wealth; pop+=s.population; sta+=s.stability; }
        double hTre=std::min(1.0,(tre/n)/80.0);
        double hPop=std::min(1.0,(pop/n)/400.0);
        double hSta=std::min(1.0,(sta/n)/80.0);
        // интенсивность недавних войн
        int wars=0; for(auto&w:D.wars) if(w.active)wars++;
        double hPeace=std::max(0.0,1.0-wars/(double)std::max(4,n));
        double h=0.28*hTre+0.30*hPop+0.24*hSta+0.18*hPeace;
        return std::max(0.0,std::min(1.0,h));
    }

    // ===================================================================
    // КАТАСТРОФЫ (эпидемии, наводнения, извержения, засухи) — пространственные
    // ===================================================================
    int pickCataclysmHex(const std::string& kind, bool preferCiv=false) {
        auto& D=self(); auto& m=*D.map;
        RNG q=D.rng.fork(91000+D.year);
        // извержение — рядом с вулканом; наводнение — у воды; чума — в людном городе.
        // Z3: фэнтези-угрозы тяготеют к ЗАСЕЛЁННЫМ землям (тёмный владыка восстаёт там,
        // где есть смертные) — в первых попытках требуем цивилизацию в досягаемости;
        // если так и не нашли (мир пустынен), падаем на любую сушу, а эскалацию уже
        // отсечёт гейт civNearHex. Безлюдный/неоткрытый континент так остаётся тихим.
        for (int t=0;t<80;++t){
            int i=q.below((uint32_t)m.N());
            if (kind=="volcano"){ if(m.distVolcano[i]<=2) return i; }
            else if (kind=="flood"){ if(m.isLand(i)){ for(int nb:m.neigh(i)) if(m.isRiver(nb)||m.isOcean(nb)) return i; } }
            else if (kind=="plague"){ if(D.hexOwner[i]>=0) return i; } // в заселённой земле
            else {
                if(!m.isLand(i)) continue;
                if(preferCiv && t<64 && !civNearHex(i,14.0)) continue; // тянемся к цивилизации
                return i;
            }
        }
        // fallback: столица случайной державы
        if(!D.livingCache.empty()){ State&s=D.states[D.livingCache[q.below((uint32_t)D.livingCache.size())]];
            if(s.capitalCity>=0) return D.cities[s.capitalCity].hex; }
        return -1;
    }

    // Создать катастрофу заданного вида/силы в конкретном хексе. Возвращает индекс.
    // Используется и для случайных бедствий, и для причинных следствий (засуха→голод).
    int spawnCataclysm(const std::string& kind, bool fantasy, double power,
                       int originHex, bool fromParent) {
        auto& D=self();
        Cataclysm c; c.kind=kind; c.fantasy=fantasy;
        c.startYear=D.year; c.severity=std::min(1.0,power*0.55);
        int dur = fantasy ? D.rng.range(6,40)
                          : (kind=="famine"?D.rng.range(3,12):D.rng.range(4,30));
        c.peakYear=D.year+dur/2; c.endYear=D.year+dur;
        RNG sub=D.rng.fork(900+D.year+(int)D.cataclysms.size()*7);
        if(kind=="demon")c.name="The "+godName(sub,9)+" Incursion";
        else if(kind=="undead")c.name="The Rising of "+godName(sub,9);
        else if(kind=="sea-beasts")c.name="The Devouring Tides";
        else if(kind=="dragon")c.name="The Waking of "+godName(sub,9);
        else if(kind=="titan")c.name="The March of the "+godName(sub,2)+" Titan";
        else if(kind=="fae")c.name="The "+godName(sub,1)+" Hunt";
        else if(kind=="swarm")c.name="The "+godName(sub,9)+" Swarm";
        else if(kind=="void")c.name="The "+godName(sub,9)+" Unmaking";
        else if(kind=="volcano")c.name="The Burning of "+godName(sub,9);
        else if(kind=="plague")c.name="The "+godName(sub,9)+" Plague";
        else if(kind=="flood")c.name="The Great Flood";
        else if(kind=="famine")c.name="The Great Famine";
        else c.name="The Long Drought";

        CataclysmHex ch; ch.originHex=originHex; ch.power=power;
        ch.level=cataclysmLevel(power); ch.fromParent=fromParent;
        ch.radius = 2 + (int)(power*4);
        if (ch.originHex>=0){
            int x=ch.originHex%D.map->W, y=ch.originHex/D.map->W;
            std::string skind = !fantasy ? (kind=="volcano"?"scorched-land":"blighted-land")
                : kind=="demon"?"portal" : kind=="undead"?"barrow" : kind=="sea-beasts"?"sunken-ruin"
                : kind=="dragon"?"dragon-lair" : kind=="titan"?"titan-grave" : kind=="fae"?"fae-ring"
                : kind=="swarm"?"hollow-warren" : kind=="void"?"void-rift" : "blighted-land";
            c.siteHint=D.makeSite(skind,-1,-1,x,y);
            D.sites[c.siteHint].name=c.name;
            D.addRecord(c.siteHint,"cataclysm","From here "+c.name+" issued forth in year "+
                std::to_string(D.year)+".",-1,-1);
        }
        int idx=(int)D.cataclysms.size();
        D.cataclysms.push_back(c);
        D.cataclysmHex.push_back(ch);
        int lv=ch.level;
        D.chron.log(D.year,"cataclysm",std::string(fromParent?"In its wake, ":"CATACLYSM: ")+c.name+
            " ("+std::string(cataclysmLevelName(lv))+" "+kind+") "+
            (fromParent?"follows":"begins")+".");
        return idx;
    }

    void maybeSpawnCataclysm() {
        auto& D=self();
        if (D.curDirective.vetoCataclysm) return;          // R: режиссёр даёт миру передышку
        if (!D.rng.chance(0.035 * D.curDirective.cataclysmFreq)) return;  // R: частота (×1.0 по умолчанию)
        // сперва категория (доля потусторонних ~как раньше), затем вид внутри неё
        bool fantasy = D.rng.chance(0.45);
        std::string kind = fantasy
            ? D.rng.pick(std::vector<std::string>{"demon","undead","sea-beasts",
                  "dragon","titan","fae","swarm","void"})
            : D.rng.pick(std::vector<std::string>{"volcano","plague","flood","drought"});
        // начальная сила: обычно умеренная, изредка мощная, РЕДКО — катастрофическая
        double power = 0.3 + D.rng.real()*0.8;
        if (D.rng.chance(0.12)) power += 0.5;     // редкое крупное бедствие
        if (D.rng.chance(0.035)) power += 0.7;    // очень редкий катастрофический удар (жирный хвост)
        if (power > 1.2) D.lastMajorYear = D.year; // R: крупная катастрофа — значимое событие
#ifdef Z3_NO_CIV_GATE
        spawnCataclysm(kind, fantasy, power, pickCataclysmHex(kind), false);
#else
        spawnCataclysm(kind, fantasy, power, pickCataclysmHex(kind, fantasy), false);
#endif
    }

    // расстояние в хексах (быстрое евклидово по координатам)
    double hexDist(int a,int b){ auto&m=*self().map;
        double dx=(a%m.W)-(b%m.W),dy=(a/m.W)-(b/m.W); return std::sqrt(dx*dx+dy*dy); }

    // Z3 (зоны влияния): есть ли цивилизация в радиусе R вокруг гекса? Считаем по
    // ТЕРРИТОРИИ (hexOwner>=0), а не только по городам — фронтирный «суровый» гекс
    // державы тоже считается присутствием. Безлюдный/неоткрытый континент вернёт
    // false → мировая угроза там не поднимется. Скан ограничен рамкой (R мал, ~12),
    // вызывается лишь при редкой попытке эскалации — дёшево и детерминированно.
    bool civNearHex(int origin, double R){
        auto& D=self(); auto& m=*D.map;
        if(origin<0) return false;
        int ox=origin%m.W, oy=origin/m.W, ri=(int)std::ceil(R);
        for(int dy=-ri; dy<=ri; ++dy){
            int y=oy+dy; if(y<0||y>=m.H) continue;
            for(int dx=-ri; dx<=ri; ++dx){
                int x=ox+dx; if(x<0||x>=m.W) continue;
                if((double)dx*dx+(double)dy*dy > R*R) continue;
                int idx=y*m.W+x;
                int ow=D.hexOwner[idx];
                if(ow>=0 && ow<(int)D.states.size() && D.states[ow].ended<0) return true;
            }
        }
        return false;
    }

    // =====================================================================
    // БЛОК K — ЕДИНАЯ МОДЕЛЬ УРОНА КАТАСТРОФ/УГРОЗ (K1) + ПОСЛЕДСТВИЯ (K2)
    // Один канал урона для бедствий и мировых угроз: население (абсолютные
    // смерти + беженцы), экономика (богатство/промышленность/казна/процветание),
    // территория (выжженные земли → падение ёмкости, города в руины).
    // Множители stat-ов совпадают со старой процентной моделью (баланс), а
    // добавкой идут учёт абсолютных потерь, миграция беженцев и выжженные земли
    // (K2), которые затем залечиваются (K3, в модели роста населения).
    // =====================================================================
#ifndef NO_ABSOLUTE_DAMAGE
    int nearestHealthyNeighbor(State& s){
        auto& D=self(); int best=-1,bestd=1<<29;
        for(int id:D.livingCache){ if(id==s.id) continue; State& o=D.states[id];
            if(o.stability<40 || (o.darkAgeUntil>=0 && D.year<o.darkAgeUntil)) continue;
            int d=hexGridDist(capitalHexOf(s),capitalHexOf(o));
            if(d<bestd){ bestd=d; best=id; } }
        return best;
    }
    // hit ~ 0..~2 (интенсивность·близость). isThreat выбирает «профиль» урона,
    // совпадающий со старыми формулами катастрофы/угрозы.
    void disasterDamage(State& s, double hit, bool isThreat, const std::string& cause){
        auto& D=self();
        // КАНАЛ НАСЕЛЕНИЯ: абсолютные потери = столько же, сколько срезала бы старая
        // мультипликативная формула; часть гибнет, часть бежит беженцами к соседям.
        double popMul = std::max(0.0, isThreat ? (1.0-0.06*hit) : (1.0-0.03*hit));
        double before = s.population;
        double leaving = before * (1.0 - popMul);
        double refShare = isThreat ? 0.18 : 0.30;
        double refugees = leaving * refShare;
        double dead     = leaving - refugees;
        s.population = std::max(1.0, before - leaving);
        s.warCas += dead;
        D.disasterDeaths += (long)(dead*1000.0);
        // K2: беженцы УЧИТЫВАЮТСЯ и попадают в летопись, но НЕ раздувают население/
        // мощь соседа (иначе приток беженцев искусственно усиливал бы державы и
        // подталкивал войны). Небольшая доля оседает у благополучного соседа как
        // прибавка процветания (рабочие руки), без влияния на ёмкость/мощь.
        int nb = nearestHealthyNeighbor(s);
        if(nb>=0){ D.refugeesMoved += (long)(refugees*0.6*1000.0);
                   D.states[nb].prosperity = std::min(100.0, D.states[nb].prosperity+0.5); }
        else D.disasterDeaths += (long)(refugees*0.5*1000.0);
        // КАНАЛ ЭКОНОМИКИ/УСТОЙЧИВОСТИ (те же дельты, что в старой модели).
        if(isThreat){
            s.power*=(1.0-0.08*hit); s.stability-=9*hit;
            s.wealth*=(1.0-0.10*hit); s.industry*=(1.0-0.06*hit); s.prosperity-=10*hit;
        } else {
            s.power*=(1.0-0.05*hit); s.stability-=7*hit;
            s.wealth*=(1.0-0.05*hit); s.prosperity-=9*hit;
        }
        s.prosperity=std::max(0.0,s.prosperity); s.stability=std::max(0.0,s.stability);
        // КАНАЛ ТЕРРИТОРИИ (K2): тяжёлый удар выжигает земли (ёмкость падает, лечится
        // годами) и может обратить пограничный город в руины.
        if(hit>0.9){
            double scorch = std::min(0.3, (hit-0.9)*0.25 + 0.04);
            if(s.landScorched < scorch){ s.landScorched=scorch; D.landsScorched++; }
            s.darkAgeUntil = std::max(s.darkAgeUntil, D.year+(int)(4+hit*5));
            if(hit>1.2){
                // чистый ГСЧ (не D.rng) — выжигание города не сдвигает поток движка
                RNG kf((uint64_t)(s.id+1)*0x9E3779B97F4A7C15ULL
                     ^ (uint64_t)(D.year+1)*0xC2B2AE3D27D4EB4FULL
                     ^ (uint64_t)((long)s.warCas+1)*0x165667B19E3779F9ULL);
                if(kf.chance(0.2)){
                int victim=-1; double lo=1e18;
                for(int cid:s.cityIds){ City& c=D.cities[cid];
                    if(c.razed||c.capital) continue; if(c.population<lo){lo=c.population;victim=cid;} }
                if(victim>=0){ City& c=D.cities[victim]; c.razed=true; c.razedYear=D.year; c.population=0.2;
                    D.citiesScorched++;
                    if(c.siteId>=0) D.addRecord(c.siteId,"cataclysm",c.name+" was laid waste by "+cause+
                        " and left in ruins.",-1,s.id); }
                }
            }
        }
    }
#endif

    void applyCataclysms() {
        auto& D=self();
        for (size_t ci=0; ci<D.cataclysms.size(); ++ci){
            Cataclysm& c=D.cataclysms[ci];
            CataclysmHex& ch=D.cataclysmHex[ci];
            if (D.year<c.startYear||D.year>c.endYear) continue;
            if (c.escalated) continue;

            // ЭСКАЛАЦИЯ СИЛЫ: затяжные засухи/чумы/нашествия твари МОГУТ нарастать,
            // но лишь если мир не справляется (низкое здоровье) — иначе затухают.
            bool creeping = (c.kind=="drought"||c.kind=="plague"||c.kind=="famine"||
                             c.kind=="sea-beasts"||c.kind=="undead");
            if (creeping && D.year>c.startYear){
                double h = worldHealth();
                double drift = (0.55 - h)*0.12 + (D.rng.real()-0.5)*0.04;
                ch.power = std::clamp(ch.power + drift, 0.2, 2.2);
                int nl=cataclysmLevel(ch.power);
                if (nl>ch.level){ ch.level=nl;
                    D.chron.log(D.year,"cataclysm",c.name+" worsens into a "+
                        std::string(cataclysmLevelName(nl))+" disaster.");
                    c.endYear=std::max(c.endYear, D.year+D.rng.range(2,8));
                } else if (nl<ch.level){ ch.level=nl; }
            }

            double phase = (D.year<=c.peakYear ?
                (double)(D.year-c.startYear+1)/std::max(1,c.peakYear-c.startYear+1) :
                (double)(c.endYear-D.year+1)/std::max(1,c.endYear-c.peakYear+1));
            double intensity = ch.power * phase;

            // эскалация фэнтези-катастрофы в МИРОВУЮ угрозу. Не по расписанию:
            // тьма охотнее поднимается в уже ослабленном мире — поэтому череда
            // неудач (бедствия+войны уронили здоровье мира) сама делает катастрофу
            // вероятной, а в крепком мире угроза почти всегда затухает мелкой.
            bool cooldownOk = (D.year - D.lastThreatEndYear) > 60;
            double hNow = worldHealth();
            // редкое событие; но в УЖЕ ослабленном мире (квадратичная зависимость
            // от нездоровья) тьма поднимается заметно охотнее — так неудачная череда
            // бедствий/войн сама, без скрипта, открывает окно для катастрофы.
            double escP = 0.010 + ch.power*0.015 + (1.0-hNow)*(1.0-hNow)*0.05;
            if (c.fantasy && ch.power>0.9 && D.year>=c.peakYear &&
                !activeGlobalThreat() && cooldownOk && D.rng.chance(escP)){
                // Z3: мировая угроза поднимается лишь там, где есть кого ввергать в
                // ужас. В безлюдной глуши (неоткрытый/пустой континент) — нет
                // цивилизации в досягаемости → катастрофа остаётся локальной и гаснет.
                double civR = std::max(10.0, ch.radius*2.5);
                bool civThere =
#ifdef Z3_NO_CIV_GATE
                    true;                 // A/B base: старое поведение (без гейта)
#else
                    civNearHex(ch.originHex, civR);
#endif
                if (!civThere){
                    D.threatsSuppressedNoCiv++;
                    // остаётся обычной катастрофой: упускаем эскалацию в этот год
                } else {
                    D.threatsEscalated++;
                    escalateToGlobal((int)ci); continue;
                }
            }

            // ПРОСТРАНСТВЕННЫЙ УРОН: ближе к очагу — тяжелее
            for (int id : D.livingCache){
                State& s=D.states[id];
                double dist = ch.originHex<0 ? 99 :
                    (s.capitalCity>=0 ? hexDist(D.cities[s.capitalCity].hex, ch.originHex) : 99);
                if (dist > ch.radius*2.5) continue;
                double prox = std::max(0.15, 1.0 - dist/(ch.radius*2.5));
                double hit = intensity*prox;
#ifdef NO_ABSOLUTE_DAMAGE
                s.power*=(1.0-0.05*hit); s.stability-=7*hit;
                s.population*=(1.0-0.03*hit); s.prosperity-=9*hit;
                s.wealth*=(1.0-0.05*hit);
                s.prosperity=std::max(0.0,s.prosperity); s.stability=std::max(0.0,s.stability);
#else
                disasterDamage(s, hit, false, c.name);   // K1: единая модель урона
#endif
                if (D.rng.chance(0.02*hit) && D.aliveCount()>8)
                    D.killState(s,"destroyed by "+c.name);
            }

            // ЭМЕРДЖЕНТНЫЕ ПРИЧИННЫЕ ЦЕПОЧКИ (не скрипт — вероятностные следствия):
            //  засуха достаточной силы → голод; извержение (пепел) → голод;
            //  наводнение → вспышка чумы. Порождаем максимум одно следствие на событие.
            // ВНИМАНИЕ: spawnCataclysm делает push_back и инвалидирует ссылки c/ch —
            // поэтому захватываем нужное в локали и далее обращаемся строго по индексу.
            if (ch.spawnedChild<0 && D.year>=c.peakYear && !c.fantasy){
                double pw=ch.power; int oh=ch.originHex; std::string kind=c.kind;
                int child=-1;
                if ((kind=="drought"||kind=="volcano") && pw>0.7 && D.rng.chance(0.10)){
                    child=spawnCataclysm("famine",false,std::max(0.4,pw*0.8),oh,true);
                } else if (kind=="flood" && pw>0.6 && D.rng.chance(0.08)){
                    child=spawnCataclysm("plague",false,std::max(0.4,pw*0.7),oh,true);
                }
                if (child>=0) D.cataclysmHex[ci].spawnedChild=child;   // c/ch могли «уехать»
            }

            // ссылки могли инвалидироваться спавном — берём заново по индексу
            Cataclysm& cc=D.cataclysms[ci];
            if (D.year==cc.endYear){
                std::string verb=cc.fantasy?"is defeated and sealed away":"finally subsides";
                D.chron.log(D.year,"cataclysm",cc.name+" "+verb+".");
                if (cc.fantasy && cc.siteHint>=0){
                    int hp=D.peoples.empty()?-1:(int)D.rng.below((uint32_t)D.peoples.size());
                    int sh=cc.siteHint; std::string cn=cc.name;
                    int fid=D.spawnFigure("slayer",hp,-1,sh,true);
                    if(fid>=0){ D.figures[fid].deeds.push_back("ended "+cn+" in year "+std::to_string(D.year));
                        D.chron.log(D.year,"figure",D.figures[fid].name+" "+D.figures[fid].title+
                            ", a hero, vanquished "+cn+".");
                        D.addRecord(sh,"hero",D.figures[fid].name+" "+D.figures[fid].title+
                            " sealed "+cn+" here in year "+std::to_string(D.year)+".",fid,-1); }
                }
            }
        }
    }

    // Давление недавних катастроф: сколько серьёзных бедствий было за последние N лет.
    int recentCataclysmPressureImpl(int years){
        auto& D=self(); int n=0;
        for (size_t i=0;i<D.cataclysms.size();++i){
            const Cataclysm& c=D.cataclysms[i];
            if (c.endYear>=D.year-years && c.startYear<=D.year){
                int lv = D.cataclysmHex[i].level;
                if (lv>=3) n+=2; else if(lv>=2) n+=1;   // тяжёлые весят больше
            }
        }
        return n;
    }

    // ===================================================================
    // МИРОВЫЕ УГРОЗЫ (демоны/нежить/морские твари — именованный тёмный владыка)
    // ===================================================================
    std::string darkLordTitle(RNG& r,const std::string& kind){
        if(kind=="demon")return r.pick(std::vector<std::string>{
            "the Demon King","the Hell-Sovereign","the Burning Tyrant","the Lord of the Pit"});
        if(kind=="undead")return r.pick(std::vector<std::string>{
            "the Deathless Lich","the Bone Emperor","the Pale King","the Eternal Wight"});
        if(kind=="sea-beasts")return r.pick(std::vector<std::string>{
            "the Leviathan","the Drowned God","the Tide-Devourer"});
        if(kind=="dragon")return r.pick(std::vector<std::string>{
            "the Great Wyrm","the Worldfire Drake","the Ashen Serpent","the Elder Dragon"});
        if(kind=="titan")return r.pick(std::vector<std::string>{
            "the Titan of Ruin","the Colossus","the Mountain-Walker","the Stoneborn Devourer"});
        if(kind=="fae")return r.pick(std::vector<std::string>{
            "the Lord of the Wild Hunt","the Mirror-Queen","the Pale Court","the Thornèd King"});
        if(kind=="swarm")return r.pick(std::vector<std::string>{
            "the Hollow Hunger","the Locust-God","the Gnawing Tide","the Devouring Brood"});
        if(kind=="void")return r.pick(std::vector<std::string>{
            "the Star-Eater","the Unmaker","the Maw Between Worlds","the Hungering Void"});
        return r.pick(std::vector<std::string>{"the Warlord of Ruin","the World-Ender"});
    }
    // С чем приходит угроза (для летописи) и насколько свирепа (множитель урона).
    std::string threatArmy(const std::string& k){
        if(k=="undead")return "the dead"; if(k=="demon")return "the abyss";
        if(k=="sea-beasts")return "the deep"; if(k=="dragon")return "fire and wing";
        if(k=="titan")return "the titans of old"; if(k=="fae")return "the Wild Hunt";
        if(k=="swarm")return "the endless swarm"; if(k=="void")return "the things beyond the stars";
        return "ruin";
    }
    double threatFerocity(const std::string& k){
        if(k=="void")return 1.5; if(k=="titan")return 1.4; if(k=="dragon")return 1.3;
        if(k=="demon")return 1.2; if(k=="swarm")return 1.15; if(k=="sea-beasts")return 1.0;
        if(k=="undead")return 1.0; if(k=="fae")return 0.9; return 1.0;
    }
    bool activeGlobalThreat(){ for(auto&g:self().globalThreats) if(!g.defeated) return true; return false; }

    void escalateToGlobal(int ci){
        auto& D=self();
        Cataclysm& c=D.cataclysms[ci];
        c.escalated=true;
        GlobalThreat g; g.id=(int)D.globalThreats.size();
        g.kind=c.kind; g.startYear=D.year; g.menace=3.0+c.severity*4.0;
        g.originSite=c.siteHint;
        g.lordTitle=darkLordTitle(D.rng,c.kind);
        RNG sub=D.rng.fork(8000+D.year+g.id);
        std::string ln=godName(sub,9);
        int fid=D.spawnFigure((c.kind=="undead"||c.kind=="void"||c.kind=="fae")?"mage":"warrior",-1,-1,g.originSite,true);
        if(fid>=0){ D.figures[fid].name=ln; D.figures[fid].title=g.lordTitle; D.figures[fid].role="darklord";
            D.figures[fid].deeds.push_back("rose as "+g.lordTitle+" in year "+std::to_string(D.year)); }
        g.lordFigure=fid; g.name=ln+" "+g.lordTitle;
        g.healthAtStrike=worldHealth();
        ThreatHex th; th.originHex=D.cataclysmHex[ci].originHex; th.frontier=D.cataclysmHex[ci].radius;
        D.globalThreats.push_back(g);
        D.lastMajorYear = D.year;          // R: восхождение угрозы — крупное событие
        D.threatHex.push_back(th);
        // WORLD_THREATS §2.4 pageantry (richer parade for graver threats / mythic ages)
        // and §6.4 temperament — both pure display on a non-D.rng stream.
        {
            GlobalThreat& gg=D.globalThreats.back();
            RNG pf((uint64_t)(gg.id+11)*0xA24BAED4963EE407ULL ^ (uint64_t)(gg.startYear*2654435761u));
            int eraBoost = (self().divinePotency >= 0.30) ? 1 : 0; // mythic ages louder; Iron dry
            int sevBoost = c.severity>0.66?2 : c.severity>0.4?1 : 0;
            gg.pageantry = std::min(4, 1 + sevBoost + eraBoost);
            // temperament weighted by kind (§6.4 temperBias, compressed)
            std::vector<std::string> tb;
            const std::string& k=gg.kind;
            if(k=="demon")        tb={"wrathful","wrathful","cruel","cruel","proud","reckless","cunning"};
            else if(k=="undead")  tb={"patient","patient","patient","cruel","cunning","cunning","proud"};
            else if(k=="dragon")  tb={"proud","proud","proud","reckless","reckless","wrathful","cruel"};
            else if(k=="titan")   tb={"patient","patient","patient","wrathful","wrathful","proud","cruel"};
            else if(k=="fae")     tb={"cunning","cunning","cunning","proud","patient","patient","cruel"};
            else if(k=="swarm")   tb={"wrathful","wrathful","patient","patient","cruel","reckless"};
            else if(k=="void")    tb={"patient","patient","cunning","cunning","proud","cruel"};
            else                  tb={"patient","patient","wrathful","cruel","proud","cunning"};
            gg.temperament = tb[pf.below((uint32_t)tb.size())];
        }
        buildDarkHost(D.globalThreats.back(), c.severity);   // ★ войско тьмы (генералы + контингенты)
        // объявить состав воинства (для летописи и логики победы)
        {
            GlobalThreat& gg=D.globalThreats.back();
            std::string roster;
            for(size_t u=0;u<gg.host.size();++u){ if(u) roster+=", ";
                roster+=std::to_string(gg.host[u].count)+" "+gg.host[u].kind; }
            D.chron.log(D.year,"epic","THE DARK HOST gathers under "+gg.name+": "+
                std::to_string(gg.hostInitial)+" strong ("+roster+")"+
                (gg.generals.empty()?"":", led by "+std::to_string(gg.generals.size())+" dread generals" + (gg.lieutenants.empty()?"":" and "+std::to_string(gg.lieutenants.size())+" lieutenants"))+".");
        }
        std::string era = g.healthAtStrike>0.6?" The realms are prosperous and ready to resist.":
                          g.healthAtStrike<0.35?" The world is already exhausted and ill-prepared.":
                          " The realms brace themselves.";
        int savH=0; for(int id:D.livingCache) if(stateSavage(D.states[id])) savH++;
        if(savH>0) era += " The savage hordes flock to its banner.";
        D.chron.log(D.year,"epic","==== A WORLD THREAT RISES ==== "+g.name+
            " emerges from "+c.name+"! Armies of "+threatArmy(c.kind)+
            " march upon the realms."+era);
        if(g.originSite>=0)
            D.addRecord(g.originSite,"hero","Here "+g.name+" arose in year "+
                std::to_string(D.year)+" to wage war upon the world.",fid,-1);
    }

    // ── Bestiary naming (WORLD_THREATS §4.1): species phoneme pools + epithets.
    //    All on the pure hf/af stream — display only, never touches D.rng.
    static std::string darkSyllableName(RNG& r, const std::string& k){
        std::vector<std::string> br;
        if(k=="demon")        br={"az","gor","zhau","rax","neth","vor","scel","mal"};
        else if(k=="undead")  br={"sark","oss","mort","vael","brach","quell","har"};
        else if(k=="dragon")  br={"vyr","ax","sar","ign","throx","cind","glac","pyr"};
        else if(k=="titan")   br={"karag","ther","bront","velg","hramm","drog","aur"};
        else if(k=="fae")     br={"mael","syl","thandr","cerv","vesp","briar","pook"};
        else if(k=="swarm")   br={"kkith","skrix","vrr","hkall","ssura","mok","xik"};
        else if(k=="void")    br={"qoth","xul","xen","zhax","ssth","vael","qun","nul"};
        else if(k=="sea-beasts")br={"kraug","nagh","volk","saelv","hagra","morg","vess"};
        else                  br={"gru","mor","khaz","ulg","ruk","gor"};
        int n=r.range(2,3); std::string s;
        for(int i=0;i<n;++i) s += br[r.below((uint32_t)br.size())];
        if(!s.empty()) s[0]=(char)toupper(s[0]);
        if(r.chance(0.35) && s.size()>3){ s.insert(s.size()/2, "'"); }
        return s;
    }
    static std::string darkGeneralEpithet(RNG& r, const std::string& k){
        if(k=="demon")   return r.pick(std::vector<std::string>{"the Flensed","Emberjaw","Iron Maw","the Hell-Captain"});
        if(k=="undead")  return r.pick(std::vector<std::string>{"the Unsleeping","Gravecaller","the Pale","the Bone Marshal"});
        if(k=="dragon")  return r.pick(std::vector<std::string>{"Skyburner","Gloom-Wing","White Doom","the Wing-Lord"});
        if(k=="titan")   return r.pick(std::vector<std::string>{"Quake-Born","Stone-Sire","the Slow","the Earth-Shaker"});
        if(k=="fae")     return r.pick(std::vector<std::string>{"Thorn-Knight","Glamour-Weaver","the Hollow","Master of Hounds"});
        if(k=="swarm")   return r.pick(std::vector<std::string>{"the Gnawer","Egg-Tender","Drone-Lord","the Hollow-Mouth"});
        if(k=="void")    return r.pick(std::vector<std::string>{"Herald of Silence","the Open Eye","the Lattice-Mind"});
        if(k=="sea-beasts")return r.pick(std::vector<std::string>{"Ten-Armed","Tide-Witch","the Drowned","the Reef-Lord"});
        return r.pick(std::vector<std::string>{"the Dread Captain","the Banner-Lord","the War-Chief"});
    }
    // an "effect while alive" line for a general (display flavour of WORLD_THREATS §4.2)
    static std::string darkGeneralPower(RNG& r, const std::string& k){
        if(k=="demon")   return r.pick(std::vector<std::string>{"channelling a tide of fiends from the Abyss","setting every siege ablaze","goading the enslaved hordes forward"});
        if(k=="undead")  return r.pick(std::vector<std::string>{"raising the fallen of both armies to swell the host","keeping the dead from ever breaking","tending the lich's hidden phylactery"});
        if(k=="dragon")  return r.pick(std::vector<std::string>{"striking anywhere on the wing","freezing the alliance's supply lines","burning the trade roads to ash"});
        if(k=="titan")   return r.pick(std::vector<std::string>{"rendering walls and forts useless","birthing fresh giants from the stone","holding up the sky over the march"});
        if(k=="fae")     return r.pick(std::vector<std::string>{"slipping every net the hunters cast","weaving glamours that keep the realms from uniting","leading the hounds through hidden ways"});
        if(k=="swarm")   return r.pick(std::vector<std::string>{"breeding an endless, self-renewing brood","pressing on every front at once","singing the hive-mind into one will"});
        if(k=="void")    return r.pick(std::vector<std::string>{"dampening the world's divine potency","turning the alliance's own dead against it","unmaking the geometry of the battlefield"});
        return r.pick(std::vector<std::string>{"drowning the coastlines","raising the drowned to march","driving the front along every river"});
    }
    static std::string lieutenantTitle(RNG& r, const std::string& k){
        if(k=="undead")  return r.pick(std::vector<std::string>{"the Unsleeping","the Lantern-Bearer","the Jaw"});
        if(k=="demon")   return r.pick(std::vector<std::string>{"the Flayed","the Ember-Tongued","the Slave-Driver"});
        if(k=="dragon")  return r.pick(std::vector<std::string>{"the Young Drake","Queen of Wyverns","the Drake-Father"});
        if(k=="titan")   return r.pick(std::vector<std::string>{"Stone-Fist","Iron-Armed","the Slow"});
        if(k=="fae")     return r.pick(std::vector<std::string>{"Lantern-Eye","the Hazel-Whisper","the Hollow Knight"});
        if(k=="swarm")   return r.pick(std::vector<std::string>{"the Gnawer","the Egg-Warden","the Drone-Lord"});
        if(k=="void")    return r.pick(std::vector<std::string>{"the Whisper","the Hollowed","the Open Eye"});
        if(k=="sea-beasts")return r.pick(std::vector<std::string>{"the Old Serpent","the Lamprey-Mother","the Angler-Lord"});
        return r.pick(std::vector<std::string>{"the Dread Lieutenant","the Banner-Captain"});
    }

    // Состав «тёмного воинства» угрозы: контингенты по виду (с тиром/апексом) +
    // именованные генералы и лейтенанты. Числа/имена — повествовательные (показ).
    void buildDarkHost(GlobalThreat& g, double severity){
        auto& D=self();
        // pure-seeded RNG (NOT forked off D.rng) → the dark-host numbers are pure
        // display and consume none of the engine stream, so threat outcomes and the
        // world balance stay byte-for-byte what they were before this feature.
        RNG hf((uint64_t)(g.id+1)*0x9E3779B97F4A7C15ULL
             ^ (uint64_t)(g.startYear+1)*0x100000001B3ULL
             ^ (uint64_t)(g.originSite+7)*0xD1B54A32D192ED03ULL);
        double scale = 1.0 + severity*2.0 + g.menace*0.05;   // тяжесть → размер орды
        auto addU=[&](const std::string& kind,long lo,long hi,int tier,bool apex){
            ThreatUnit u; u.kind=kind; u.tier=tier; u.apex=apex;
            u.count=(long)(hf.range((int)lo,(int)hi)*(apex?1.0:scale));
            if(u.count>0){ g.host.push_back(u); g.hostInitial+=u.count; } };
        // дикие державы вливаются в орду — усиливают «рабские»/«союзные» контингенты
        int savH=0; for(int id:D.livingCache) if(stateSavage(D.states[id])) savH++;
        long savageBoost = savH*hf.range(800,2500);

        // WORLD_THREATS §5: per-kind composition (много/слабые ↔ мало/сильные),
        // with unit TIERS (1 rabble .. 5 apex) and APEX contingents.
        if(g.kind=="dragon"){                       // мало, но апокалиптично
            addU("dragon-cultists",1500,6000,1,false);
            addU("the dragon-brood",120,500,2,false);
            addU("wyverns and drakes",40,160,3,false);
            addU("great dragons",8,120,5,true);     // апекс
        } else if(g.kind=="demon"){                 // легион
            addU("imps and lesser fiends",6000,16000,1,false);
            addU("hell-hounds",2000,6000,2,false);
            addU("blood-legionaries",3000,8000,3,false);
            addU("pit-brutes",400,1500,4,false);
            ThreatUnit slaves; slaves.kind="enslaved orcs and goblins"; slaves.tier=2;
            slaves.count=(long)(hf.range(2000,7000)*scale)+savageBoost;
            if(slaves.count>0){ g.host.push_back(slaves); g.hostInitial+=slaves.count; }
        } else if(g.kind=="undead"){                // растущий вал
            addU("skeleton legions",14000,40000,1,false);
            addU("shambling dead",8000,24000,1,false);
            addU("ghouls",3000,9000,2,false);
            addU("grave-knights",800,3000,3,false);
            addU("death-knights",200,900,4,false);
        } else if(g.kind=="titan"){                 // каждый — армия
            addU("titan-spawn",30,120,4,false);
            addU("stone giants",120,500,4,false);
            addU("earth-elementals",200,900,3,false);
            addU("living colossi",2,20,5,true);     // апекс
        } else if(g.kind=="fae"){                   // неуловимая асимметрия
            addU("changelings",3000,9000,1,false);
            addU("redcaps",3000,9000,2,false);
            addU("spriggans",2000,6000,2,false);
            addU("riders of the Wild Hunt",2000,6000,3,false);
            addU("dire beasts",600,2000,3,false);
        } else if(g.kind=="swarm"){                 // много/слабые
            addU("the endless brood",200000,900000,1,false);
            addU("chitin-soldiers",14000,60000,2,false);
            addU("spitters",4000,18000,2,false);
            addU("brood-matrons",60,400,3,false);
            addU("broodmothers",3,9,5,true);        // апекс — единственный реальный стоп
        } else if(g.kind=="void"){                  // единицы, ломающие мир
            addU("mind-thralls",2000,9000,1,false);
            addU("star-spawn",300,1200,4,false);
            addU("stalkers",200,800,3,false);
            addU("the core entities",3,15,5,true);  // апекс
        } else if(g.kind=="sea-beasts"){            // редкие колоссы + утопшие
            addU("the drowned",6000,20000,1,false);
            addU("sea-serpents",200,900,3,false);
            addU("kraken-spawn",100,500,3,false);
            addU("deep horrors",80,300,4,false);
            addU("leviathans",3,30,5,true);         // апекс
        } else {
            addU("warriors of ruin",3000,10000,2,false);
            addU("monstrous beasts",500,2000,3,false);
        }
        if(savageBoost>0 && g.kind!="demon"){
            ThreatUnit allies; allies.kind="savage hordes flocking to the banner";
            allies.tier=2; allies.count=savageBoost;
            g.host.push_back(allies); g.hostInitial+=allies.count;
        }
        D.darkHostRaised += g.hostInitial;

        // ── named DARK GENERALS (effect-while-alive) — scaled by pageantry ──
        int nGen = std::min(4, 2 + (g.pageantry>=3?1:0) + (hf.chance(0.5)?1:0));
        for(int i=0;i<nGen;++i){
            int gp = D.peoples.empty()? -1 : (int)hf.below((uint32_t)D.peoples.size());
            Figure fg; fg.id=(int)D.figures.size(); fg.role="general"; fg.peopleId=gp;
            fg.allegianceState=-1; fg.homeSite=g.originSite; fg.legendary=false;
            fg.birthYear=D.year-hf.range(20,120);
            fg.valor=hf.range(55,99); fg.guile=hf.range(20,95);
            fg.wisdom=hf.range(5,80); fg.ambition=hf.range(55,99);
            RNG nf=hf.fork(700+i);
            fg.name = darkSyllableName(nf, g.kind);
            fg.title = darkGeneralEpithet(nf, g.kind);
            fg.deeds.push_back("served "+g.name+" as a dread general, "+darkGeneralPower(nf,g.kind)+
                               ", from year "+std::to_string(D.year));
            D.figures.push_back(std::move(fg));
            int genId=(int)D.figures.size()-1;
            g.generals.push_back(genId);
            g.generalRoster.push_back(genId);
            // ── lieutenants under this general (only when the parade is grand) ──
            if(g.pageantry>=2){
                int nLt = 1 + (g.pageantry>=3?1:0) + (hf.chance(0.5)?1:0);   // 1..3
                for(int j=0;j<nLt;++j){
                    Figure lt; lt.id=(int)D.figures.size(); lt.role="lieutenant"; lt.peopleId=gp;
                    lt.allegianceState=-1; lt.homeSite=g.originSite; lt.legendary=false;
                    lt.birthYear=D.year-hf.range(15,90);
                    lt.valor=hf.range(35,90); lt.guile=hf.range(20,85);
                    lt.wisdom=hf.range(5,60); lt.ambition=hf.range(30,80);
                    RNG lf=hf.fork(4000+i*8+j);
                    lt.name = darkSyllableName(lf, g.kind);
                    lt.title = lieutenantTitle(lf, g.kind);
                    lt.deeds.push_back("marched as a lieutenant of "+g.name+"'s host");
                    D.figures.push_back(std::move(lt));
                    g.lieutenants.push_back((int)D.figures.size()-1);
                }
            }
        }
    }

    void updateGlobalThreats() {
        auto& D=self();
        for (size_t gi=0; gi<D.globalThreats.size(); ++gi){
            GlobalThreat& g=D.globalThreats[gi];
            if (g.defeated) continue;
            ThreatHex& th=D.threatHex[gi];
            double health=worldHealth();
            double fero=threatFerocity(g.kind);
            // дикие державы (орки/гоблины/тролли) вливаются в воинство тьмы —
            // повелитель угрозы делает их своими армиями, и менация растёт.
            int savageHordes=0; for(int id:D.livingCache) if(stateSavage(D.states[id])) savageHordes++;
            // менация растёт быстро, особенно в больном мире; свирепость зависит от вида
            g.menace=std::min(50.0,g.menace+(0.35+D.rng.real()*0.5+(1.0-health)*0.8)*fero
                                            + std::min(1.2, savageHordes*0.08));
            // фронт расползается: со временем нашествие охватывает весь мир
            th.frontier += 1.0 + g.menace*0.08;
            int elapsed0=D.year-g.startYear;
            bool worldwide = elapsed0>20 || g.menace>18;   // переросло в глобальное
            double healthNow=0.5*health+0.5*g.healthAtStrike;
            // смертоносность: в богатом мире слабее, в истощённом — резня
            double lethal=(0.02+g.menace*0.002)*(1.9-healthNow)*fero;
            for (int id : D.livingCache){
                State& s=D.states[id];
                double dist=(th.originHex<0||s.capitalCity<0)?0:
                    hexDist(D.cities[s.capitalCity].hex, th.originHex);
                bool reached = worldwide || dist<=th.frontier;
                if (!reached) continue;
                // ближе к очагу — тяжелее; вдали урон слабее, но есть
                double prox = worldwide ? std::max(0.35, 1.0 - dist/(th.frontier+1)) : 1.0;
                if (!D.rng.chance(0.4)) continue;
#ifdef NO_ABSOLUTE_DAMAGE
                s.power*=(1.0-0.08*prox); s.stability-=9*prox; s.population*=(1.0-0.06*prox);
                s.wealth*=(1.0-0.10*prox); s.industry*=(1.0-0.06*prox); s.prosperity-=10*prox;
                s.prosperity=std::max(0.0,s.prosperity); s.stability=std::max(0.0,s.stability);
#else
                disasterDamage(s, prox, true, g.name);   // K1: единая модель урона
#endif
                if (D.rng.chance(lethal*prox) && D.aliveCount()>5){
                    g.statesDestroyed++; D.killState(s,"devoured by "+g.name);
                }
            }
            // КОАЛИЦИЯ собирается ИЗБИРАТЕЛЬНО (а не «все подряд»): дикие расы
            // никогда не защищают мир (они на стороне тьмы); из цивилизованных
            // вступают прежде всего близкие к очагу и честные/законопослушные, тогда
            // как далёкие или жестокие/корыстные державы могут и наплевать на угрозу.
            for (int id : D.livingCache){
                if (std::find(g.coalition.begin(),g.coalition.end(),id)!=g.coalition.end()) continue;
                State& s=D.states[id];
                if (stateSavage(s)) continue;
                double dist=(th.originHex<0||s.capitalCity<0)?0:
                    hexDist(D.cities[s.capitalCity].hex, th.originHex);
                double nearF = th.frontier>0 ? std::clamp(1.0 - dist/(th.frontier*1.6+1.0),0.0,1.0) : 1.0;
                double honor = 0.7 + (s.ethos.order-50)*0.005 - (s.ethos.cruelty-50)*0.005;
                double joinP = 0.70 * nearF * std::clamp(honor,0.1,1.2);
                if (g.menace>18) joinP += 0.10*nearF;        // когда тьма пожирает соседей — резон вступить
                // приверженцы тёмной веры сочувствуют тьме и почти не встают на защиту мира
                if (s.religionId>=0 && s.religionId<(int)D.religions.size() && D.religions[s.religionId].evil)
                    joinP *= 0.2;
                if (D.rng.chance(joinP)) g.coalition.push_back(id);
            }
            if (!g.coalition.empty() && D.rng.chance(0.2)){
                int lead=-1; double bp=-1;
                for(int id:g.coalition) if(D.states[id].ended<0&&D.states[id].power>bp){bp=D.states[id].power;lead=id;}
                if(lead>=0) D.chron.log(D.year,"epic","THE GREAT ALLIANCE: "+
                    std::to_string((int)g.coalition.size())+" realms unite against "+g.name+
                    ", led by ["+D.states[lead].name+"].");
            }
            if (!g.coalition.empty() && (D.year-g.startYear)>3 && D.rng.chance(0.06)){
                int champ=-1; double bp=-1;
                for(int id:g.coalition) if(D.states[id].ended<0&&D.states[id].power>bp){bp=D.states[id].power;champ=id;}
                if(champ>=0){ int fid=D.spawnFigure("warrior",D.states[champ].dominantPeople,champ,D.states[champ].capitalSite,true);
                    if(fid>=0){ D.figures[fid].title="the Valiant"; D.figures[fid].deathYear=D.year;
                        D.figures[fid].deeds.push_back("fell against "+g.name+" in year "+std::to_string(D.year)); }
                    g.menace=std::max(3.0,g.menace-2.0);
                    D.chron.log(D.year,"epic","A TURNING POINT: a champion of ["+D.states[champ].name+
                        "] falls against "+g.name+", but blunts its advance.");
                }
            }
            // развязка ГРАДУИРОВАННАЯ: шанс одолеть угрозу за год растёт с перевесом
            // коалиции над менацией. Сильный мир давит тьму за годы; средний — за
            // десятилетия (пиррова/катастрофа); слабый бьётся до таймаута и платит
            // долгим тёмным веком. Спектр длительностей даёт спектр исходов — без
            // скрипта, целиком из соотношения сил, которое сложилось в этом мире.
            double coalPower=0; int alive=0;
            for(int id:g.coalition) if(D.states[id].ended<0){coalPower+=D.states[id].power;++alive;}
            double winBar = g.menace*(1.6 + (1.0-healthNow)*3.4);
            double ratio = coalPower / std::max(1.0, winBar);
            int elapsed=D.year-g.startYear;
            // ВОЙНА С ОРДОЙ: коалиция ежегодно прорежает воинство тьмы пропорционально
            // своему перевесу; орда тоже выкашивает союзных смертных. Числа — показ.
            if(!g.host.empty() && alive>0 && g.hostSlain < g.hostInitial){
                // чистый ГСЧ от (угроза, год) — не трогает поток движка (баланс/исход
                // угрозы остаются прежними; меняются лишь отображаемые числа орды).
                RNG af((uint64_t)(g.id+1)*0xBF58476D1CE4E5B9ULL
                     ^ (uint64_t)(D.year+1)*0x94D049BB133111EBULL);
                double press = std::clamp(0.04 + 0.10*ratio, 0.02, 0.30);
                long remaining = g.hostInitial - g.hostSlain;
                long killed = (long)(remaining*press*(0.6+af.real()*0.8));
                killed = std::max(0L, std::min(killed, remaining));
                long toGo=killed;
                for(auto& u: g.host){ if(toGo<=0) break; long room=u.count-u.slain;
                    long k=std::min(room, toGo); u.slain+=k; toGo-=k; }
                g.hostSlain+=killed-toGo; D.darkHostSlain+=killed-toGo;
                long mortFell=(long)(killed*(0.05+0.12*(1.0-std::min(1.0,ratio))));
                g.coalitionFell+=mortFell;
                if(!g.generals.empty() && af.chance(0.05+0.05*ratio)){
                    int gen=g.generals.back(); g.generals.pop_back();
                    g.generalsSlain++; D.darkGeneralsSlain++;
                    if(gen>=0 && gen<(int)D.figures.size()) D.figures[gen].deathYear=D.year;
                    std::string gname=(gen>=0?D.figures[gen].name+" "+D.figures[gen].title:"a dread lieutenant");
                    D.chron.log(D.year,"epic","A GENERAL FALLS: "+gname+", a captain of "+g.name+
                        "'s host, is cut down; the dark army wavers.");
                }
            }
            bool timeout=elapsed>100, forceEnd=elapsed>170;
            // если коалиция СЛАБЕЕ угрозы (ratio<1) — победа почти невозможна, и тьма
            // свирепствует до таймаута, опустошая мир (путь к катастрофе/апокалипсису);
            // если СИЛЬНЕЕ — давят тем быстрее, чем больше перевес.
            double winChance = ratio>=1.0 ? std::clamp(0.10+0.15*(ratio-1.0),0.10,0.6)
                                          : ratio*ratio*0.04;
            bool resolve = (alive>0 && elapsed>4 && D.rng.chance(winChance)) ||
                           (timeout && alive>0 && D.rng.chance(0.05+0.12*healthNow)) || forceEnd;
            if (resolve) resolveThreat(gi, elapsed, alive);
        }
    }

    void resolveThreat(size_t gi, int elapsed, int alive){
        auto& D=self();
        GlobalThreat& g=D.globalThreats[gi];
        g.defeated=true; g.endYear=D.year; D.lastThreatEndYear=D.year; D.lastMajorYear=D.year;
        int lead=-1; double bp=-1;
        for(int id:g.coalition) if(D.states[id].ended<0&&D.states[id].power>bp){bp=D.states[id].power;lead=id;}
        if(lead<0&&!D.livingCache.empty())lead=D.livingCache[0];
        int hp=(lead>=0)?D.states[lead].dominantPeople:(D.peoples.empty()?-1:0);
        int fid=D.spawnFigure("slayer",hp,lead,g.originSite,true);
        if(fid>=0){
            std::string t = g.kind=="undead"?"the Lichbane" : g.kind=="demon"?"the Demonbane"
                : g.kind=="dragon"?"the Dragonslayer" : g.kind=="titan"?"the Titanbane"
                : g.kind=="fae"?"the Hunt-Breaker" : g.kind=="swarm"?"the Swarm-Ender"
                : g.kind=="void"?"the Sealbearer" : g.kind=="sea-beasts"?"the Tide-Breaker"
                : "the World-Saver";
            D.figures[fid].title=t;
            D.figures[fid].deeds.push_back("slew "+g.name+" in year "+std::to_string(D.year)); }
        g.championFigure=fid;
        // realistic coalition army fielded (medieval model). Casualty scaling by
        // outcome is applied below, once the outcome is classified.
        {
            long raised=0;
            for(int id : g.coalition){ if(id<0||id>=(int)D.states.size()) continue;
                raised += D.realmArmy(D.states[id], /*existential=*/true); }
            if(raised < 1) raised = (long)g.hostInitial/3;
            g.coalitionRaised = raised;
        }
        // WORLD_THREATS §10.2 defeatMode + §13.1 returnYear — pure display (sf),
        // never touches D.rng; sets up remnant/return lore without altering balance.
        {
            RNG df((uint64_t)(g.id+5)*0x9E3779B97F4A7C15ULL ^ ((uint64_t)(D.year*40503u)+17));
            auto wpick=[&](std::vector<std::pair<std::string,int>> w)->std::string{
                int tot=0; for(auto&p:w) tot+=p.second; int r=(int)df.below((uint32_t)std::max(1,tot));
                for(auto&p:w){ if(r<p.second) return p.first; r-=p.second; } return w.back().first; };
            const std::string& k=g.kind;
            if(k=="dragon")      g.defeatMode=wpick({{"SLAIN",55},{"SCATTERED",30},{"BANISHED",15}});
            else if(k=="undead") g.defeatMode=wpick({{"UNMADE",60},{"SEALED",25},{"SCATTERED",15}});
            else if(k=="demon")  g.defeatMode=wpick({{"BANISHED",45},{"SEALED",35},{"SLAIN",20}});
            else if(k=="titan")  g.defeatMode=wpick({{"BOUND",45},{"CAST_DOWN",35},{"SLAIN",20}});
            else if(k=="fae")    g.defeatMode=wpick({{"BANISHED",40},{"STARVED",25},{"SCATTERED",25},{"SLAIN",10}});
            else if(k=="swarm")  g.defeatMode=wpick({{"SLAIN",40},{"STARVED",35},{"SCATTERED",25}});
            else if(k=="void")   g.defeatMode=wpick({{"SEALED",70},{"UNMADE",20},{"BANISHED",10}});
            else                 g.defeatMode=wpick({{"CAST_DOWN",60},{"SLAIN",25},{"SCATTERED",15}});
            // return window (years) by defeat mode (§13.1); UNMADE/SLAIN ≈ no return
            auto win=[&](int lo,int hi){ return D.year + (int)df.range(lo,hi); };
            const std::string& dm=g.defeatMode;
            if(dm=="SEALED")        g.returnYear = win(300, (k=="void")?1200:800);
            else if(dm=="BOUND")    g.returnYear = win(500,1500);
            else if(dm=="CAST_DOWN")g.returnYear = win(300,900);
            else if(dm=="BANISHED") g.returnYear = win(250,700);
            else if(dm=="SCATTERED")g.returnYear = win(150,600);
            else if(dm=="STARVED")  g.returnYear = win(200,800);
            else                    g.returnYear = -1;  // UNMADE / SLAIN-for-good
        }
        // C2/C3: правитель державы, возглавившей разгром угрозы, входит в легенды
        if(lead>=0 && D.states[lead].ended<0 && D.states[lead].royalDynastyId>=0){
            D.promoteToFigure(D.currentRuler(D.states[lead]).gid,"sovereign","the Deliverer",
                "led the realm that broke "+g.name);
        }
        double endHealth=worldHealth();    // фактическое состояние мира на момент развязки
        // тяжесть исхода определяется тем, насколько мир ПРОИГРЫВАЛ: сколько держав
        // пожрано и как низко рухнуло здоровье мира. Сама по себе длительность весит
        // мало — угроза, отражённая за 30-40 лет с малыми потерями, это победа, а не
        // тёмный век. Лишь затяжная резня в истощённом мире рождает катастрофу.
        double severity = std::min(g.statesDestroyed,12)*0.18
                        + std::max(0.0, 0.65-endHealth)*3.0
                        + (elapsed>50 ? (elapsed-50)*0.005 : 0.0)
                        + (g.menace>=50 ? 0.3 : 0.0);

        // ДЛИТЕЛЬНОСТЬ ТЁМНОГО ВЕКА — без жёсткого потолка, целиком из условий мира.
        // Стартуем от тяжести, затем модифицируем «готовностью» мира:
        //  - богатый, мирный, давно не знавший бедствий мир восстанавливается за десятилетия;
        //  - истощённый, воюющий, недавно битый катастрофами — на века.
        double readiness = endHealth;                      // 0 истощён .. 1 процветает
        int recentCat = D.recentCataclysmPressure(40);     // катастрофы за 40 лет
        int activeW=0; for(auto&w:D.wars) if(w.active)activeW++;
        double warLoad = (double)activeW/std::max(1,(int)D.livingCache.size());
        // базовая длительность растёт с тяжестью (умеренно)
        double base = std::max(0.0, (severity-0.2)) * 140.0;
        // множитель неготовности с потолком — чтобы худший случай не уходил в вечность
        double unready = 1.0 + (1.0-readiness)*1.0
                             + std::min(0.6, recentCat*0.10)
                             + std::min(0.6, warLoad*0.8);
        unready = std::min(unready, 2.5);
        int darkLen = (int)(base * unready);
        if (darkLen>0) darkLen = std::max(15, (int)(darkLen*(0.85+D.rng.real()*0.3)));
        // даже худшая катастрофа оставляет миру шанс отстроиться (не вечный коллапс)
        darkLen = std::min(darkLen, 2500);

        std::string verdict;
        if (darkLen<=0){ g.outcome="triumphant";
            verdict="The wealthy, well-defended realms threw back the darkness with little lasting harm — no dark age follows."; }
        else if (darkLen<60){ g.outcome="costly";
            verdict="The realms are bloodied but endure; recovery will take a generation, not an age.";
            for(int id:g.coalition) if(D.states[id].ended<0){ D.states[id].stability=std::max(15.0,D.states[id].stability-8); D.states[id].population*=0.92; } }
        else if (darkLen<300){ g.outcome="pyrrhic"; g.pyrrhic=true;
            verdict="The victory was pyrrhic. A DARK AGE descends — the survivors will need "+
                std::to_string(darkLen)+" years to recover."; }
        else if (darkLen<1050){ g.outcome="catastrophic"; g.pyrrhic=true;
            verdict="The world was all but broken. A long, bitter DARK AGE of "+std::to_string(darkLen)+
                " years begins — knowledge, wealth and whole peoples are lost."; }
        else { g.outcome="apocalyptic"; g.pyrrhic=true;
            verdict="THE WORLD IS UNMADE. A DARK AGE of "+std::to_string(darkLen)+
                " years swallows all — empires crumble to scattered tribes, and the very memory of the old world fades into legend."; }
        D.chron.log(D.year,"epic","==== THE WORLD IS SAVED ==== "+
            (fid>=0?D.figures[fid].name+" "+D.figures[fid].title:"a hero")+" slays "+g.name+"! "+
            std::to_string(g.statesDestroyed)+" realms had fallen. Outcome: "+g.outcome+".");
        // realistic alliance casualties: a share of what it fielded, by how badly
        // the war went (triumphant ~8% … apocalyptic ~70%). Display only.
        {
            double lossFrac = (g.outcome=="apocalyptic")?0.70 : (g.outcome=="catastrophic")?0.45
                            : (g.outcome=="pyrrhic")?0.30 : (g.outcome=="costly")?0.16 : 0.08;
            long realisticFell = (long)(g.coalitionRaised*lossFrac);
            if(realisticFell > g.coalitionFell) g.coalitionFell = realisticFell;
        }
        // С ГИБЕЛЬЮ ВЛАДЫКИ ОРДА РАССЕЯНА: союз добивает остатки воинства. Итог — с цифрами.
        if(g.hostInitial>0){
            RNG sf((uint64_t)(g.id+1)*0xC2B2AE3D27D4EB4FULL ^ (uint64_t)(D.year+3)*0x165667B19E3779F9ULL);
            long remnant = std::max(0L, g.hostInitial - g.hostSlain);
            long scattered = (long)(remnant*(0.5+sf.real()*0.45));  // часть перебита, часть бежала
            long finished = std::min(remnant, scattered);
            for(auto& u: g.host){ if(finished<=0) break; long room=u.count-u.slain;
                long k=std::min(room,finished); u.slain+=k; finished-=k; }
            g.hostSlain += scattered; D.darkHostSlain += scattered;
            for(int gen:g.generals){ if(gen>=0 && gen<(int)D.figures.size() && D.figures[gen].deathYear<0)
                D.figures[gen].deathYear=D.year; }
            g.generalsSlain += (int)g.generals.size(); D.darkGeneralsSlain += (int)g.generals.size();
            g.generals.clear();
            D.chron.log(D.year,"epic","With the dark lord fallen, the alliance scatters the leaderless host: "
                "of "+std::to_string(g.hostInitial)+" that marched, "+std::to_string(g.hostSlain)+
                " lay slain and the rest fled into the wilds; the realms lost some "+
                std::to_string(g.coalitionFell)+" of their own in the long war.");
            if(g.originSite>=0)
                D.addRecord(g.originSite,"war","The host of "+g.name+" was broken here: "+
                    std::to_string(g.hostSlain)+" of "+std::to_string(g.hostInitial)+
                    " monsters destroyed, all its captains slain.",g.championFigure,lead);
        }
        if(g.originSite>=0&&fid>=0)
            D.addRecord(g.originSite,"hero",D.figures[fid].name+" "+D.figures[fid].title+
                " destroyed "+g.name+" here in year "+std::to_string(D.year)+", ending the world war.",fid,lead);
        if(darkLen>0){
            bool apoc=(g.outcome=="apocalyptic"), cat=(g.outcome=="catastrophic")||apoc, pyr=g.pyrrhic;
            // МИРОВОЙ тёмный век: весь мир (и будущие племена) отброшен в дикость на
            // всю длину века — города пустеют, знания и государственность теряются.
            D.worldDarkUntil = std::max(D.worldDarkUntil, D.year+darkLen);
            for(int id:D.livingCache){ State&cs=D.states[id];
                cs.darkAgeUntil=std::max(cs.darkAgeUntil, D.year+darkLen);
                cs.stability=std::max(5.0, cs.stability-(apoc?34:cat?26:pyr?18:10));
                cs.population*=(apoc?0.30:cat?0.45:pyr?0.65:0.85);
                cs.wealth*=(apoc?0.25:cat?0.4:pyr?0.6:0.78);
                cs.industry*=(apoc?0.35:cat?0.5:pyr?0.7:0.82);
                cs.prosperity=std::max(4.0, cs.prosperity-(apoc?50:cat?40:pyr?25:12));
                // ОТКАТ РАЗВИТИЯ: утрата знаний и государственности отбрасывает мир назад.
                if(darkLen>=250){ int drop=apoc?4:cat?3:2;
                    cs.devLevel=std::max((int)DEV_TRIBAL, cs.devLevel-drop);
                    cs.devProgress=std::min(cs.devProgress, apoc?0.5:cat?1.5:3.0); }
                else if(darkLen>=60){ cs.devLevel=std::max((int)DEV_TRIBAL, cs.devLevel-1);
                    cs.devProgress=std::min(cs.devProgress, 6.0); }
            }
            // передышка: после крупного бедствия новой мировой угрозе не подняться,
            // пока мир не отдышится (≈ почти весь тёмный век) — иначе вырождение в
            // бесконечный коллапс. Так даже после апокалипсиса наступает восстановление.
            D.lastThreatEndYear = D.year + std::min(darkLen, 2000);
        }
        D.chron.log(D.year,"epic",verdict);
    }


    // ===================================================================
    // УРОВЕНЬ РАЗВИТИЯ (асимметрия: племена vs державы)
    // ===================================================================
    void updateDevLevels() {
        auto& D = self();
        for (auto& s : D.states) {
            if (s.ended>=0) continue;
            bool darkAge = (s.darkAgeUntil>=0 && D.year<s.darkAgeUntil) ||
                           (D.worldDarkUntil>=0 && D.year<D.worldDarkUntil);
            int liveCities=0; for(int cid:s.cityIds) if(!D.cities[cid].razed) liveCities++;
            int age = D.year - s.founded;
            // «очки развития» накапливаются от оседлости: города, население,
            // стабильность, возраст, порядок. Войны/нестабильность тормозят.
            double gain = 0.0;
            gain += liveCities*0.20;
            gain += std::min(3.0, s.population/40.0);
            gain += (s.stability-40)*0.02;
            gain += (s.ethos.order-50)*0.02;
            gain += std::min(2.0, age/120.0);
            if (s.stability<30) gain -= 1.0;
            s.devProgress += std::max(-0.5, gain) * 0.04;
            if (darkAge){
                // тёмный век: знания утекают, государственность не растёт. Мир
                // остаётся отброшенным назад на всю длину века и лишь потом крепнет.
                s.devProgress = std::max(0.0, s.devProgress - 0.06);
                if (s.devLevel>DEV_CHIEFDOM && D.rng.chance(0.02)) s.devLevel--; // одичание
                continue;
            }
            // пороги (накопительно), с инерцией вниз
            int want = s.devProgress>14?DEV_IMPERIAL : s.devProgress>9?DEV_FEUDAL :
                       s.devProgress>5?DEV_SETTLED : s.devProgress>2?DEV_CHIEFDOM : DEV_TRIBAL;
            // ДИКИЕ РАСЫ не строят государств — это орды/племена; максимум вождество.
            if (stateSavage(s)) want=std::min(want,(int)DEV_CHIEFDOM);
            // вверх — сразу, вниз — только при коллапсе devProgress
            if (want>s.devLevel){
                s.devLevel=want;
                if (want>=DEV_FEUDAL && D.rng.chance(0.7))
                    D.chron.log(D.year,"develop","["+s.name+"] matures into a "+
                                std::string(devName(want))+" state with kings and law.");
            } else if (want<s.devLevel-1){
                s.devLevel=want+1; // деградация при сильном упадке (макс на 1 ступень/раз)
            }
        }
    }

    // Племена совершают НАБЕГИ на оседлых соседей (грабёж без удержания).
    // Оседлые поглощают земли племён дёшево (в growFrontiers/войне).
    void maybeRaid() {
        auto& D = self();
        std::vector<int> tribes;
        for (auto& s : D.states)
            if (s.ended<0 && s.devLevel<=DEV_CHIEFDOM && s.ethos.militarism>40)
                tribes.push_back(s.id);
        if (tribes.empty()) return;
        if (!D.rng.chance(0.20)) return;
        int ti = tribes[D.rng.below((uint32_t)tribes.size())];
        State& T = D.states[ti];
        // цель: оседлый сосед побогаче
        int victim=-1; double best=-1;
        for (int nb : neighboringStates(T)){
            State& V=D.states[nb];
            if (V.devLevel<DEV_SETTLED) continue;
            double score = V.wealth + V.prosperity;
            if (score>best){best=score; victim=nb;}
        }
        if (victim<0) return;
        State& V = D.states[victim];
        // найти приграничный город жертвы
        int cityId=-1;
        for (int cid:V.cityIds){ if(D.cities[cid].razed) continue;
            for(int h:T.hexes) for(int nb:D.map->neigh(h))
                if(D.hexOwner[nb]==victim && D.cities[cid].hex==nb){cityId=cid;break;}
            if(cityId>=0)break; }
        double loot = V.treasury*0.25 + (cityId>=0?D.cities[cityId].population*0.5:V.wealth*0.1);
        T.treasury += loot*0.6; T.wealth += loot*0.2;
        V.treasury *= 0.75; V.prosperity -= 5; V.stability -= 3;
        if (cityId>=0){ City& c=D.cities[cityId]; c.population*=0.85;
            c.sacked=true; c.sackedYear=D.year; }
        std::string raider = demonymOf(T.dominantPeople);
        D.chron.log(D.year,"raid","["+T.name+"] — "+raider+" raiders descend on ["+
            V.name+"]"+(cityId>=0?", plundering "+D.cities[cityId].name:"")+
            " and vanish back into the wilds.");
        V.prosperity=std::max(0.0,V.prosperity); V.stability=std::max(0.0,V.stability);
        // набег копит вражду, но племя не удерживает землю
        addEnemy(victim,ti);
    }

    std::vector<int> neighboringStates(State& s){
        auto& D=self(); std::vector<int> out;
        for(int h:s.hexes) for(int nb:D.map->neigh(h)){
            int o=D.hexOwner[nb];
            if(o>=0 && o!=s.id && std::find(out.begin(),out.end(),o)==out.end()) out.push_back(o);
        }
        return out;
    }
    std::string demonymOf(int peopleId){
        if(peopleId<0) return "unknown"; return Derived::demonym(self().peoples[peopleId].name);
    }

    // Естественная убыль: крошечные/нищие/нестабильные государства распадаются
    // сами (голод, безвластие, ассимиляция). Держит число держав в рамках и
    // ограничивает стоимость симуляции. Пол выживания мира — 8 держав.
    void attrition() {
        auto& D = self();
        int n0 = D.aliveCount();
        // когда держав много, давление на распад крошечных/слабых растёт
        double crowd = n0>16 ? 1.0 + (n0-16)*0.25 : 1.0;
        for (size_t idx=0; idx<D.states.size(); ++idx){
            State& s = D.states[idx];
            if (s.ended>=0) continue;
            if (D.aliveCount()<=10) break;       // пол выживания мира
            int n=(int)s.hexes.size();
            double p=0;
            if (n<=1) p+=0.04;
            if (n<=3) p+=0.02;
            if (s.population<3) p+=0.03;
            if (s.stability<15) p+=0.03;
            if (s.prosperity<12) p+=0.02;
            int live=0; for(int cid:s.cityIds) if(!D.cities[cid].razed)live++;
            if (live==0) p+=0.05;
            p*=crowd;
            if (p>0 && D.rng.chance(p)){
                D.killState(s, n<=1?"dwindled away into the wilderness":
                               live==0?"collapsed with no city to hold it":
                               "fell into anarchy and dissolved");
            }
        }
    }


    // откалывается как государство-преемник. Держит мир динамичным и ограничивает
    // безудержный рост (а заодно и стоимость симуляции).
    void maybeFragment() {
        auto& D = self();
        if (D.aliveCount() > 15) return;   // мир и так раздроблён — не плодим ещё
        for (size_t idx=0; idx<D.states.size(); ++idx){
            State& s = D.states[idx];
            if (s.ended>=0) continue;
            int n=(int)s.hexes.size();
            if (n<55) continue;            // раскалываются только действительно крупные
            // вероятность раскола растёт с размером и падает со стабильностью/легитимностью
            double p = (n-40)*0.0006 + (50-s.stability)*0.002 + (60-s.legitimacy)*0.001;
            p = std::max(0.0, std::min(0.08, p));
            if (!D.rng.chance(p)) continue;
            // взять дальнюю от столицы половину/треть хексов как отколовшийся домен
            int capHex = s.capitalCity>=0 ? D.cities[s.capitalCity].hex : s.hexes[0];
            int cx=capHex%D.map->W, cy=capHex/D.map->W;
            std::vector<std::pair<double,int>> byDist;
            for (int h:s.hexes){ double dx=(h%D.map->W)-cx,dy=(h/D.map->W)-cy;
                byDist.push_back({dx*dx+dy*dy,h}); }
            std::sort(byDist.begin(),byDist.end());
            int take = n/3 + D.rng.range(0,n/4);
            if (take<8) continue;
            std::vector<int> breakHexes;
            for (int i=n-take;i<n;++i) breakHexes.push_back(byDist[i].second);

            // создать преемника (snapshot всех полей до push_back)
            std::string motherName=s.name; int motherPeople=s.dominantPeople;
            int motherRel=s.religionId; Ethos motherEthos=s.ethos; std::string motherCore=s.core;
            double motherPow=s.power;
            State b; b.id=(int)D.states.size(); b.govTier=2; b.founded=D.year;
            b.ethos=motherEthos; b.dominantPeople=motherPeople; b.peoples.push_back(motherPeople);
            b.religionId=motherRel; b.devLevel=DEV_FEUDAL;
            b.power=motherPow*0.35; b.population=0; b.wealth=30; b.industry=25; b.prosperity=45;
            b.stability=45; b.legitimacy=55;
            RNG csub=D.rng.fork(70000+b.id);
            b.core=placeCore(csub, motherPeople>=0?D.peoples[motherPeople].styleIndex:0);
            b.name=genStateName(D.rng,b.core,2,b.ethos.theme(), (b.dominantPeople>=0?D.peoples[b.dominantPeople].race:std::string("")));
            b.royalDynastyId=D.newDynasty(motherPeople,true);
            D.states.push_back(b);
            int bid=(int)D.states.size()-1;
            // перенести хексы и города
            for (int h:breakHexes) claimHex(bid,h);
            // города на отколовшихся хексах
            std::vector<int> moveCities;
            for (int cid : D.states[idx].cityIds){ City&c=D.cities[cid];
                if(c.razed)continue;
                if(std::find(breakHexes.begin(),breakHexes.end(),c.hex)!=breakHexes.end())
                    moveCities.push_back(cid); }
            for (int cid:moveCities){ City&c=D.cities[cid]; c.stateId=bid; c.capital=false;
                D.states[bid].cityIds.push_back(cid);
                auto&mc=D.states[idx].cityIds; mc.erase(std::remove(mc.begin(),mc.end(),cid),mc.end());
                D.states[bid].population += c.population; }
            // назначить столицу преемника
            if (!D.states[bid].cityIds.empty()){
                int best=-1; double bp=-1;
                for(int cid:D.states[bid].cityIds){ if(D.cities[cid].razed)continue;
                    if(D.cities[cid].population>bp){bp=D.cities[cid].population;best=cid;} }
                if(best>=0){ D.cities[best].capital=true; D.states[bid].capitalCity=best;
                    D.states[bid].capitalSite=D.cities[best].siteId; }
            }
            D.states[idx].power*=0.7; D.states[idx].stability=std::max(0.0,D.states[idx].stability-15);
            D.states[idx].legitimacy=std::max(0.0,D.states[idx].legitimacy-10);
            addEnemy(idx,bid); // часто враждебны
            D.chron.log(D.year,"fragment","["+motherName+"] fractures — its distant provinces "
                "break away as the ["+D.states[bid].name+"].");
        }
    }

    // ===================================================================
    // ЭКСПЕДИЦИИ И ПУТЕШЕСТВИЯ
    // ===================================================================
    void maybeExpedition() {
        auto& D = self();
        // снаряжают развитые/богатые/любознательные державы
        std::vector<int> able;
        for (auto& s : D.states)
            if (s.ended<0 && s.devLevel>=DEV_SETTLED && s.wealth>40 &&
                (s.ethos.mercantile>55 || s.govTier>=2)) able.push_back(s.id);
        if (able.empty() || !D.rng.chance(0.06)) return;
        int si = able[D.rng.below((uint32_t)able.size())];
        State& s = D.states[si];

        // выбрать тип: морская держава с побережьем → плавание/колония
        bool hasCoast=false; int coastHex=-1;
        for (int h:s.hexes){ for(int nb:D.map->neigh(h)) if(D.map->isOcean(nb)){hasCoast=true;coastHex=h;break;} if(hasCoast)break; }
        Expedition e; e.id=(int)D.expeditions.size(); e.originState=si; e.startYear=D.year;
        // именная фигура-руководитель
        int fid = D.spawnFigure("explorer", s.dominantPeople, si, s.capitalSite, true);
        std::string leaderName;
        if (fid>=0 && fid<(int)D.figures.size()){
            D.figures[fid].role="explorer";
            leaderName = D.figures[fid].name;
        } else {
            RNG sub=D.rng.fork(80000+e.id);
            leaderName=personName(sub, s.dominantPeople>=0?D.peoples[s.dominantPeople].styleIndex:0);
        }
        e.leaderFigure=fid;
        e.name="the Expedition of "+leaderName;

        double seaPref = s.ethos.mercantile>60?0.6:0.3;
        if (hasCoast && D.rng.chance(seaPref)) {
            e.kind = D.rng.chance(0.25)?Expedition::Circumnavigate:
                     D.rng.chance(0.4)?Expedition::Colonize:Expedition::SeaVoyage;
            e.fromHex=coastHex;
            runSeaExpedition(e, s, leaderName);
        } else {
            e.kind = D.rng.chance(0.3)?Expedition::TradeMission:Expedition::LandExplore;
            e.fromHex=s.capitalSite>=0?D.cities[s.capitalCity].hex:(s.hexes.empty()?-1:s.hexes[0]);
            runLandExpedition(e, s, leaderName);
        }
        D.expeditions.push_back(e);
    }

    // Морская экспедиция: ищет далёкую сушу другого «континента»/острова.
    void runSeaExpedition(Expedition& e, State& s, const std::string& leader) {
        auto& D=self(); auto& m=*D.map;
        int originId = s.id;
        // плывём в случайном направлении по океану от берега, ищем неизведанную сушу
        RNG q=D.rng.fork(81000+e.id);
        int steps = q.range(20, std::max(25,m.W/3));
        int cur=e.fromHex; int dir = q.range(0,5);
        int landHit=-1;
        int cx=cur%m.W, cy=cur/m.W;
        // грубый луч по океану
        int dxs[6]={1,1,0,-1,-1,0}, dys[6]={0,1,1,0,-1,-1};
        for (int t=0;t<steps;++t){
            cx += dxs[dir] + (q.chance(0.3)?(q.range(-1,1)):0);
            cy += dys[dir];
            if (m.wrap) cx=(cx%m.W+m.W)%m.W; else if(cx<0||cx>=m.W) break;
            if (cy<0||cy>=m.H) break;
            int hx=m.idx(cx,cy);
            if (m.isLand(hx) && D.hexOwner[hx]<0){ landHit=hx; break; }
        }
        e.endYear=D.year + q.range(1,4);
        if (landHit<0){
            // Земли не нашли — но плавание может нанести на карту НОВОЕ МОРЕ
            // (именованная фича-вода у конечной точки луча): частичный успех.
            int seaF = namedFeatureNear(e.fromHex,"sea");
            if (seaF>=0 && q.chance(0.5)){
                const std::string& nm=D.map->features[seaF].name;
                e.success=true; e.outcome="charted a new sea";
                D.chron.log(D.year,"expedition",e.name+" finds no land, but charts the waters of "+
                    (nm.empty()?"a nameless sea":nm)+" for ["+s.name+"], opening a new sea-road.");
                tagFigureDeed(e,"charted "+(nm.empty()?std::string("an unknown sea"):nm));
                recordExpedition(e, originId); return;
            }
            e.success=false; e.outcome="lost at sea / returned empty";
            D.chron.log(D.year,"expedition",e.name+" sets sail from ["+s.name+
                "] but finds only open ocean and returns.");
            tagFigureDeed(e,"sailed into the unknown but found no new land");
            return; }
        e.success=true; e.reachedHex=landHit;
        // какой фиче карты принадлежит найденная суша?
        int feat = featureAtHex(landHit);
        e.discoveredFeature=feat;
        std::string what = feat>=0 ? D.map->features.empty()?"new land":featTypeName(feat) : "new land";
        std::string featName = feat>=0 && feat<(int)D.map->features.size()?D.map->features[feat].name:"";

        if (e.kind==Expedition::Circumnavigate){
            e.outcome="circumnavigation";
            D.chron.log(D.year,"expedition",e.name+" completes a great voyage around the "+
                what+(featName.empty()?"":" of "+featName)+", charting its coasts for ["+s.name+"].");
            tagFigureDeed(e,"circumnavigated the "+what);
        } else if (e.kind==Expedition::Colonize){
            // снимок имени метрополии ДО foundColony (push_back инвалидирует s)
            std::string motherName = s.name; int motherId = s.id;
            int colony = foundColony(D.states[motherId], landHit, leader);
            e.foundedColony=colony;
            e.outcome="colony founded";
            D.chron.log(D.year,"expedition",e.name+" crosses the sea and plants the colony of ["+
                D.states[colony].name+"] for ["+motherName+"] upon "+what+
                (featName.empty()?"":" "+featName)+".");
            tagFigureDeed(e,"founded a colony across the sea");
        } else {
            e.outcome="land discovered";
            D.chron.log(D.year,"expedition",e.name+" discovers "+what+
                (featName.empty()?"":" — "+featName)+" across the ocean, claiming it for ["+s.name+"].");
            tagFigureDeed(e,"discovered "+what+" across the sea");
            // распространение влияния: пометить как известную (claim 1 хекс плацдарма)
            if (D.hexOwner[landHit]<0){ /* плацдарм без полноценной колонии */ }
        }
        // запись о фигуре у столицы
        recordExpedition(e, originId);
    }

    void runLandExpedition(Expedition& e, State& s, const std::string& leader) {
        auto& D=self();
        int originId = s.id;
        e.endYear=D.year + D.rng.range(1,3);
        if (e.kind==Expedition::TradeMission){
            // Сначала — шанс, что путешественник находит ПЛЕМЯ (модуль карты #2):
            // оно поставляет то, чего державам не добыть (китовый жир, бивни,
            // мамонтовая кость). Это историческое событие; постоянный D.routes не
            // плодим (племя — не держава), но даём имя маршруту и эффект.
            int td; int ti=nearestTribeIdx(s,td);
            bool toTribe = ti>=0 && td<=18 && D.rng.chance(0.45);
            if (toTribe){
                const Tribe& tb=D.map->tribes[ti];
                bool sea = isCoastal(s) && tb.marine;
                int good = !tb.supplies.empty()? tb.supplies[0] : stateMainGood(s);
                std::string rn = tradeRouteName(good, s.name, tb.name, sea);
                e.success=true; e.outcome="tribal trade opened";
                nudge(s.prosperity,+2); s.treasury+=D.rng.range(4,9);
                D.chron.log(D.year,"expedition",e.name+" opens "+rn+", bringing "+
                    tribeGoods(&tb)+" from the folk of "+tb.name+" to ["+s.name+"].");
                tagFigureDeed(e,"opened "+rn+" to the people of "+tb.name);
                recordExpedition(e, originId); return;
            }
            // Иначе — дальний партнёр-держава для торговой линии.
            int partner=findDistantTradePartner(s);
            if (partner>=0){
                bool sea = isCoastal(s) && isCoastal(D.states[partner]);
                int d = hexGridDist(capitalHexOf(s), capitalHexOf(D.states[partner]));
                if (!sea && d>14){   // дальняя сухопутная — невыгодна, караван не идёт
                    e.success=false; e.outcome="route too costly";
                    D.chron.log(D.year,"expedition",e.name+" sets out from ["+s.name+
                        "], but the overland road proves too long and perilous to be worth the journey.");
                } else {
                    e.success=true; e.outcome="trade route opened";
                    int good=stateMainGood(D.states[partner]);
                    std::string rn=tradeRouteName(good,s.name,D.states[partner].name,sea);
                    openTradeRoute(s.id, partner, sea);
                    D.chron.log(D.year,"expedition",e.name+" opens "+rn+".");
                    tagFigureDeed(e,"opened "+rn);
                }
            } else {
                // Нет нового партнёра — но караван может НАЙТИ КОРОЧЕ путь к уже
                // знакомому: морской «шорткат» к существующему сухопутному маршруту.
                // Только если новый объективно оптимальнее (море заменяет сушу).
                int better=-1; bool madeSea=false;
                if (isCoastal(s)) for (int id : s.tradePartners){
                    if (id<0||id>=(int)D.states.size()||D.states[id].ended>=0) continue;
                    int ri=existingRouteTo(s.id,id);
                    if (ri>=0 && !D.routes[ri].maritime && isCoastal(D.states[id])){ better=id; madeSea=true; break; }
                }
                if (better>=0){
                    int ri=existingRouteTo(s.id,better); if(ri>=0) D.routes[ri].active=false; // старый сухопутный → закрыт
                    int good=stateMainGood(D.states[better]);
                    std::string rn=tradeRouteName(good,s.name,D.states[better].name,true);
                    openTradeRoute(s.id, better, true);
                    e.success=true; e.outcome="route shortened by sea";
                    D.chron.log(D.year,"expedition",e.name+" finds a swifter passage and re-opens trade with ["+
                        D.states[better].name+"] as "+rn+", retiring the long land road.");
                    tagFigureDeed(e,"opened a swifter sea-passage, "+rn);
                    (void)madeSea;
                } else {
                    e.success=false; e.outcome="no partner found";
                    D.chron.log(D.year,"expedition",e.name+" sets out from ["+s.name+
                        "] seeking trade, but finds no willing partner.");
                }
            }
        } else {
            // РАЗВЕДКА вглубь: реальная находка с карты — первое восхождение на
            // именованную вершину; «новое море» — РЕДКИЙ исход и только для
            // НЕприморской державы (иначе она бы «открывала» одно и то же
            // ближайшее море снова и снова). Большинство походов — общая
            // картография рубежей (вариативно, без повторяющейся привязки).
            int origin = e.fromHex;
            int peak = D.rng.chance(0.45)? pickPeak(D.rng) : -1;
            int seaF = (peak<0 && !isCoastal(s) && D.rng.chance(0.25))
                       ? namedFeatureNear(origin,"sea") : -1;
            if (peak>=0){
                const MapPeak& pk=D.map->peaks[peak];
                e.success=true; e.outcome="great ascent";
                e.reachedHex=pk.i;
                // без памяти «уже покорённых» вершин не утверждаем «первое»
                // восхождение (иначе при повторе ложь); «одно из великих».
                D.chron.log(D.year,"expedition",e.name+" scales "+pk.name+
                    ", one of the great ascents of the age, some "+std::to_string(pk.m)+" fathoms to the clouds, for ["+s.name+"].");
                tagFigureDeed(e,"scaled "+pk.name);
                if(s.capitalSite>=0) D.addRecord(s.capitalSite,"founding",
                    e.name+" scaled "+pk.name+", a great peak, for ["+s.name+"].",e.leaderFigure,originId);
            } else if (seaF>=0){
                const std::string& nm=D.map->features[seaF].name;
                e.success=true; e.outcome="reached a new sea";
                D.chron.log(D.year,"expedition",e.name+" crosses the wild interior and comes at last upon "+
                    (nm.empty()?"a vast unknown sea":nm)+", a shore no map of ["+s.name+"] had held.");
                tagFigureDeed(e,"reached "+(nm.empty()?std::string("an unknown sea"):nm));
            } else {
                e.success=true; e.outcome="lands charted";
                D.chron.log(D.year,"expedition",e.name+" charts the wild frontiers beyond ["+
                    s.name+"], mapping rivers, ranges and peoples.");
                tagFigureDeed(e,"charted the unknown frontier");
            }
        }
        recordExpedition(e, originId);
    }

    int foundColony(State& mother, int hex, const std::string& leader) {
        auto& D=self();
        int motherId=mother.id;          // снимок ДО push_back (он инвалидирует mother)
        int motherPeople=mother.dominantPeople;
        State c; c.id=(int)D.states.size();
        c.govTier=1; c.founded=D.year; c.ethos=mother.ethos;
        c.dominantPeople=motherPeople; c.peoples.push_back(motherPeople);
        c.religionId=mother.religionId;
        c.power=1.0+D.rng.real(); c.population=4+D.rng.real()*4;
        c.wealth=25; c.industry=20; c.prosperity=50;
        c.isColony=true; c.motherland=motherId; c.colonyFoundedYear=D.year;
        c.overlord=motherId;
        c.devLevel=DEV_SETTLED; // колонисты несут технологии метрополии
        RNG csub=D.rng.fork(c.id*17+5);
        c.core=placeCore(csub, motherPeople>=0?D.peoples[motherPeople].styleIndex:0);
        c.name="Colony of "+c.core;
        c.royalDynastyId=D.newDynasty(motherPeople,true);
        c.homelandHex=hex;
        D.states.push_back(c);
        claimHex(c.id, hex);
        foundCity(c.id, hex, true);
        D.states[motherId].vassals.push_back(c.id);
        return c.id;
    }

    // D2: освободить данника (по восстанию lordId>=0, либо по падению сюзерена).
    void freeVassal(State& v, int lordId, const std::string& passiveReason){
        auto&D=self();
        v.overlord=-1; D.vassalsFreed++;
        // разорвать дань в любом случае
        for(auto& t:D.treaties) if(t.active && t.kind==Treaty::Tribute &&
            ((t.a==v.id)||(t.b==v.id))){ t.active=false; t.broken=true; t.brokenYear=D.year; t.brokenBy=v.id; }
        if(lordId>=0 && lordId<(int)D.states.size()){
            auto& lv=D.states[lordId].vassals;
            lv.erase(std::remove(lv.begin(),lv.end(),v.id),lv.end());
            addEnemy(v.id,lordId); addEnemy(lordId,v.id);
            trustOf(v,lordId)=std::max(0.0,trustOf(v,lordId)-30);
            D.vassalRevolts++;
            D.chron.log(D.year,"diplomacy","["+v.name+"] casts off the yoke of ["+
                D.states[lordId].name+"] and reclaims its independence!");
        } else {
            D.chron.log(D.year,"diplomacy","["+v.name+"] is set free by "+passiveReason+" and stands alone.");
        }
    }
    // Не-колониальные данники: дань давит, и при удобном случае они восстают.
    // Централизованный (order↑) сюзерен удерживает крепче.
    void updateVassals(){
        auto&D=self();
        for(auto& v : D.states){
            if(v.ended>=0 || v.overlord<0 || v.isColony) continue;   // колонии — в updateColonies
            int lordId=v.overlord;
            if(lordId>=(int)D.states.size() || D.states[lordId].ended>=0){
                freeVassal(v, -1, "the fall of its overlord"); continue;
            }
            State& lord=D.states[lordId];
            double tr      = trustOf(v, lordId);                       // 0..100
            double ethosGap= (std::abs(v.ethos.order-lord.ethos.order)
                            + std::abs(v.ethos.cruelty-lord.ethos.cruelty))/200.0;  // 0..~1
            double aff     = pairAffinity(v, lord);                    // -1..+1
            double lordWeak= std::clamp((v.power-lord.power)/std::max(1.0,lord.power),0.0,1.0);
            double revoltP = (1.0-tr/100.0)*0.030          // низкое доверие
                           + ethosGap*0.020                // чуждый этос
                           + (aff<0? -aff:0.0)*0.020       // враждебная раса
                           + lordWeak*0.040                // слабость сюзерена
                           + std::max(0.0,(currentAmbition(v)-50)/50.0)*0.010;
            revoltP *= std::clamp(1.0-(lord.ethos.order-50)/100.0, 0.4, 1.4); // централизация держит
            revoltP  = std::clamp(revoltP, 0.0, 0.15);
            if(D.rng.chance(revoltP)) freeVassal(v, lordId, "");
        }
    }

    // Колония может восстать и стать независимой (по расстоянию/времени/угнетению).
    void updateColonies() {
        auto& D=self();
        for (auto& c : D.states){
            if (c.ended>=0 || !c.isColony || c.motherland<0) continue;
            if (D.states[c.motherland].ended>=0){ // метрополия пала → независимость
                c.isColony=false; c.overlord=-1;
                D.chron.log(D.year,"colony","["+c.name+"] is cut adrift by the fall of its motherland and stands alone.");
                continue;
            }
            int age=D.year-c.colonyFoundedYear;
            // FIX A (этногенез): давно осевшая, населённая колония прорастает в
            // собственный народ (та же раса, новая культура) — даже оставаясь
            // лояльной. Гейт: не во время нашествия и пока народов не слишком много.
            if (age>200 && c.population>20 && !D.activeGlobalThreat()
                && D.livePeopleCount()<11 && D.rng.chance(0.012)){
                D.divergeIntoNewPeople(c, "having dwelt apart for "+std::to_string(age)+
                    " years, grew into a people of their own");
            }
            // зрелая, населённая, далёкая колония тянется к независимости
            double revoltP = 0.0;
            if (age>40) revoltP += 0.01;
            if (c.population>30) revoltP += 0.01;
            if (c.prosperity<35) revoltP += 0.02;       // угнетение/нужда
            if (currentAmbition(c)>70) revoltP += 0.01;
            if (D.rng.chance(revoltP)){
                c.isColony=false; c.overlord=-1;
                auto& mv=D.states[c.motherland].vassals;
                mv.erase(std::remove(mv.begin(),mv.end(),c.id),mv.end());
                std::string newName=genStateName(D.rng,c.core,c.govTier,c.ethos.theme(), (c.dominantPeople>=0?D.peoples[c.dominantPeople].race:std::string("")));
                D.chron.log(D.year,"colony","["+c.name+"] throws off the yoke of ["+
                    D.states[c.motherland].name+"] and declares independence as ["+newName+"]!");
                c.name=newName;
                addEnemy(c.id,c.motherland); // отношения испорчены
                c.motherland=-1;
                // FIX A: обретение независимости часто рождает и новую нацию
                if (!D.activeGlobalThreat() && D.livePeopleCount()<11 && D.rng.chance(0.35))
                    D.divergeIntoNewPeople(c, "won its independence and forged a new identity");
            }
        }
    }

    void tagFigureDeed(Expedition& e, const std::string& deed){
        auto& D=self();
        if (e.leaderFigure>=0 && e.leaderFigure<(int)D.figures.size())
            D.figures[e.leaderFigure].deeds.push_back(deed+" in year "+std::to_string(D.year));
    }
    void recordExpedition(Expedition& e, int stateId){
        auto& D=self(); State& s=D.states[stateId];
        if (s.capitalSite>=0 && e.leaderFigure>=0)
            D.addRecord(s.capitalSite,"hero",e.name+" "+e.outcome+" in year "+
                std::to_string(D.year)+".", e.leaderFigure, stateId);
    }
    int featureAtHex(int hex){
        auto& D=self();
        if (!D.map->landReg.empty() && hex<(int)D.map->landReg.size()){
            int reg=D.map->landReg[hex];
            for (size_t i=0;i<D.map->features.size();++i) if(D.map->features[i].id==reg) return (int)i;
        }
        // fallback: ближайшая фича-суша по координатам
        int cx=hex%D.map->W, cy=hex/D.map->W; int best=-1; double bd=1e18;
        for (size_t i=0;i<D.map->features.size();++i){ auto&f=D.map->features[i];
            if(f.type!="continent"&&f.type!="island"&&f.type!="bigisland"&&f.type!="archipelago")continue;
            double dx=f.cx-cx,dy=f.cy-cy,d=dx*dx+dy*dy; if(d<bd){bd=d;best=(int)i;} }
        return best;
    }
    std::string featTypeName(int featIdx){
        auto& D=self(); if(featIdx<0||featIdx>=(int)D.map->features.size())return "land";
        const std::string& t=D.map->features[featIdx].type;
        if(t=="continent")return "continent"; if(t=="island")return "island";
        if(t=="bigisland")return "great island"; if(t=="archipelago")return "archipelago";
        return "land";
    }

    // --- V4: имена маршрутов и находки экспедиций по реальной карте -----
    // ASCII-капитализация (без <cctype>): для имени маршрута по товару.
    std::string capWord(std::string w){ if(!w.empty()&&w[0]>='a'&&w[0]<='z') w[0]=(char)(w[0]-32); return w; }
    // Детерминированное «логичное» имя торгового маршрута по главному товару и
    // концам. Стабильно регенерируется из (good,A,B), поэтому одинаково зовётся
    // без хранения поля в TradeRoute. Напр.: «the Salt Road», «the Amber Sea-Lane».
    std::string tradeRouteName(int good,const std::string& aName,const std::string& bName,bool sea){
        std::string g=capWord(std::string(goodName(good)));
        std::string lane = g.empty()? (sea?"the Sea-Lane":"the Road")
                                     : "the "+g+(sea?" Sea-Lane":" Road");
        return lane+" linking ["+aName+"] and ["+bName+"]";
    }
    // Ближайшее к державе племя (модуль карты #2): индекс в map->tribes или -1,
    // + дистанция (через out). Для торговли/находок экспедиций.
    int nearestTribeIdx(State& s,int& outDist){
        auto& D=self(); outDist=1<<29; int best=-1;
        if(!D.map) return -1;
        int cap=capitalHexOf(s); if(cap<0) return -1;
        for(int k=0;k<(int)D.map->tribes.size();++k){
            int a=D.map->tribes[k].anchor; if(a<0) continue;
            int d=hexGridDist(cap,a);
            if(d<outDist){ outDist=d; best=k; }
        }
        return best;
    }
    // Уже есть стабильный морской маршрут к этому партнёру? (для «не плоди»)
    int existingRouteTo(int a,int b){
        auto& D=self();
        for(int i=0;i<(int)D.routes.size();++i){ auto&r=D.routes[i]; if(!r.active) continue;
            if((r.stateA==a&&r.stateB==b)||(r.stateA==b&&r.stateB==a)) return i; }
        return -1;
    }
    // Высочайшая вершина для «первого восхождения» (детерминир. выбор по эксп.).
    // «Открытость» в карте не хранится — берём вершину по индексу от соли, чтобы
    // разные экспедиции тяготели к разным пикам (редкие повторы допустимы).
    int pickPeak(RNG& r){
        auto& D=self(); if(!D.map||D.map->peaks.empty()) return -1;
        // склонность к более высоким: два броска, берём более высокий пик
        int a=(int)r.below((uint32_t)D.map->peaks.size());
        int b=(int)r.below((uint32_t)D.map->peaks.size());
        return D.map->peaks[a].m>=D.map->peaks[b].m? a:b;
    }
    // Именованное море/хребет рядом с гексом (features типа sea/range) или -1.
    int namedFeatureNear(int hex,const std::string& wantType){
        auto& D=self(); if(!D.map||hex<0) return -1;
        int cx=hex%D.map->W, cy=hex/D.map->W; int best=-1; double bd=1e18;
        for(size_t i=0;i<D.map->features.size();++i){ auto&f=D.map->features[i];
            if(f.type!=wantType) continue;
            double dx=f.cx-cx,dy=f.cy-cy,d=dx*dx+dy*dy; if(d<bd){bd=d;best=(int)i;} }
        return best;
    }

    // ===================================================================
    // ТОРГОВЫЕ МАРШРУТЫ (суша и море)
    // ===================================================================
    // Главный товар государства = самый ценный/частый среди его хексов.
    int stateMainGoodRaw(State& s) {
        auto& D=self();
        int counts[16]={0};
        for (int h : s.hexes){ int g=hexGood(D.map->masterSeed,*D.map,h);
            if(g>0 && g<16) counts[g]++; }
        double bestW=-1; int best=G_NONE;
        for (int g=1;g<16;++g){ double w=counts[g]*(g>=G_SILVER?2.5:1.0);
            if(w>bestW){bestW=w;best=g;} }
        return best;
    }
    // Кэш на тик: пересчёт дорогой (mineralsAt на каждый хекс), но территория за
    // год меняется мало — кэшируем по id, сбрасываем раз в год.
    int stateMainGood(State& s) {
        auto& D=self();
        if ((int)D.mainGoodCache.size() <= s.id) D.mainGoodCache.resize(s.id+1, -1);
        if (D.mainGoodCache[s.id] < 0) D.mainGoodCache[s.id] = stateMainGoodRaw(s);
        return D.mainGoodCache[s.id];
    }

    // Расовая приязнь между двумя государствами (по доминирующим народам).
    double pairAffinity(State& a, State& b){
        auto& D=self();
        if (a.dominantPeople<0||b.dominantPeople<0) return 0.0;
        return raceAffinity(D.peoples[a.dominantPeople].race, D.peoples[b.dominantPeople].race);
    }
    // Доминирующая раса державы и её «дикость» (зло, вечный враг цивилизации).
    std::string stateRace(State& s){ auto&D=self();
        return (s.dominantPeople>=0&&s.dominantPeople<(int)D.peoples.size())?
               D.peoples[s.dominantPeople].race:std::string(); }
    bool stateSavage(State& s){ return isSavageRace(stateRace(s)); }
    // Состоит ли держава в активной коалиции против ныне действующей мировой угрозы.
    bool inActiveCoalition(int id){ auto&D=self();
        for(auto&g:D.globalThreats){ if(g.defeated) continue;
            if(std::find(g.coalition.begin(),g.coalition.end(),id)!=g.coalition.end()) return true; }
        return false; }
    // Империя вбирает покорённый народ (основа мультиэтничности и будущих восстаний).
    void absorbPeople(State& winner, int pid){
        if(pid<0) return;
        if(std::find(winner.peoples.begin(),winner.peoples.end(),pid)==winner.peoples.end())
            winner.peoples.push_back(pid);
    }

    int findDistantTradePartner(State& s) {
        auto& D=self(); int myGood=stateMainGood(s);
        std::vector<int> living; for(auto&o:D.states) if(o.ended<0&&o.id!=s.id) living.push_back(o.id);
        int best=-1; double bestScore=-1;
        for (int id:living){ State&o=D.states[id];
            if (findWarBetween(s.id,id)>=0) continue;
            bool exists=false; for(auto&r:D.routes) if(r.active&&
                ((r.stateA==s.id&&r.stateB==id)||(r.stateA==id&&r.stateB==s.id))){exists=true;break;}
            if(exists) continue;
            int theirGood=stateMainGood(o);
            double aff = pairAffinity(s,o);             // −1..+1
            if (aff < -0.5) continue;                   // глубоко враждебные расы не торгуют
            double score = (theirGood!=myGood?2.0:0.5) + trustOf(s,id)*0.02 + o.wealth*0.01;
            if (o.ethos.mercantile>55) score+=1.0;
            score += aff*2.0;                            // приязнь сильно влияет
            // T1: дальняя торговля — морская; приморский партнёр предпочтительнее,
            // а сухопутная даль штрафуется (горы и дороги съедают выгоду).
            int d = hexGridDist(capitalHexOf(s), capitalHexOf(o));
            bool sea = isCoastal(s) && isCoastal(o);
            score += sea ? 2.0 : -0.06*d;
            if (score>bestScore){bestScore=score; best=id;}
        }
        return best;
    }

    bool isCoastal(State& s){
        auto&D=self();
        for(int h:s.hexes){ for(int nb:D.map->neigh(h)) if(D.map->isOcean(nb)) return true; }
        return false;
    }
    // T2: детерминированная «линия» гексов между двумя клетками (целочисленный
    // DDA по сетке col/row — согласуется с hexGridDist/Chebyshev). Пути нужны для
    // вычисления держав-транзитёров (пошлины) и для отрисовки маршрута.
    std::vector<int> hexLine(int h1, int h2){
        auto& m=*self().map; std::vector<int> out;
        if (h1<0||h2<0) return out;
        int W=m.W, Hh=m.H;
        int c1=h1%W, r1=h1/W, c2=h2%W, r2=h2/W;
        int dc=c2-c1, dr=r2-r1;
        int steps=std::max(std::abs(dc),std::abs(dr));
        if (steps==0){ out.push_back(h1); return out; }
        // деление с округлением к ближайшему, без плавающей точки (детерминизм)
        auto divr=[](int num,int den){ int q=num/den, rem=num%den;
            if(2*std::abs(rem) >= std::abs(den)) q += ((num<0)^(den<0))? -1:1; return q; };
        for (int i=0;i<=steps;++i){
            int c=c1+divr(dc*i,steps), r=r1+divr(dr*i,steps);
            if (c<0||c>=W||r<0||r>=Hh) continue;
            int h=r*W+c;
            if (out.empty()||out.back()!=h) out.push_back(h);
        }
        return out;
    }
    // ── ЛОГИЧНЫЙ ПОИСК ПУТИ ПО РЕЛЬЕФУ (детерминированный Дейкстра, без RNG) ──
    // mode 0 = суша (океан/высокие пики непроходимы; долины/обжитое дешевле,
    // лёд/пустыня дороже); mode 1 = море (только океан; жмётся к берегам).
    // margin>0 ограничивает поиск рамкой вокруг концов (для коротких дорог — быстро);
    // margin=0 — весь мир (для редких длинных торговых маршрутов). Пустой результат —
    // путь невозможен. Общая основа для торговых маршрутов и дорог.
    std::vector<int> findPath(int from,int to,int mode,int margin){
        auto& m=*self().map; int N=m.N(), W=m.W;
        if(from<0||to<0||from>=N||to>=N) return {};
        if(from==to) return {from};
        int c0=from%W,r0=from/W,c1=to%W,r1=to/W;
        int cmin=std::min(c0,c1)-margin, cmax=std::max(c0,c1)+margin;
        int rmin=std::min(r0,r1)-margin, rmax=std::max(r0,r1)+margin;
        auto inBox=[&](int h){ if(margin<=0) return true; int c=h%W,r=h/W;
            return c>=cmin&&c<=cmax&&r>=rmin&&r<=rmax; };
        auto step=[&](int h)->double{
            bool ocean=m.isOcean(h);
            if(mode==0){ if(ocean) return -1.0; double me=std::max(0.0,m.meters(h));
                if(me>4000.0) return -1.0;            // высокие пики непроходимы
                int b=m.biome[h]; double c=1.0;
                c += std::max(0.0,(me-700.0)/600.0);  // подъём дорожает
                if(b==11||b==34) c+=6.0;              // ледник/выжженная пустошь
                else if(b==12||b==13||b==23) c+=2.0;  // полярн./тундра/жаркая пустыня
                if(m.fertility[h]>0.12) c-=0.3;       // обжитая земля дешевле
                return std::max(0.2,c);
            } else { if(!ocean) return -1.0; double c=1.0;
                for(int nb:m.neigh(h)) if(!m.isOcean(nb)){ c-=0.4; break; } // каботаж
                return std::max(0.3,c); }
        };
        std::unordered_map<int,double> dist; std::unordered_map<int,int> prev;
        using QE=std::pair<double,int>;
        std::priority_queue<QE,std::vector<QE>,std::greater<QE>> pq;
        dist[from]=0.0; pq.push({0.0,from}); int guard=0, GMAX=300000;
        while(!pq.empty()){
            QE pr=pq.top(); pq.pop(); double d=pr.first; int h=pr.second;
            auto it=dist.find(h); if(it==dist.end()||d>it->second) continue;
            if(h==to) break; if(++guard>GMAX) break;
            int nb6[6]; int nn=m.neighInto(h,nb6);
            for(int ki=0;ki<nn;++ki){ int nb=nb6[ki];
                if(nb!=to && !inBox(nb)) continue;
                double sc; if(nb==to) sc=1.0; else { sc=step(nb); if(sc<0) continue; }
                double nd=d+sc; auto jt=dist.find(nb);
                if(jt==dist.end()||nd<jt->second){ dist[nb]=nd; prev[nb]=h; pq.push({nd,nb}); }
            }
        }
        if(dist.find(to)==dist.end()) return {};
        std::vector<int> path; int h=to;
        while(h!=from){ path.push_back(h); auto it=prev.find(h); if(it==prev.end()) return {}; h=it->second; }
        path.push_back(from); std::reverse(path.begin(),path.end()); return path;
    }
    // прибрежный (касающийся океана) сухопутный гекс рядом с hex — гавань для переправы.
    int nearestCoastalLand(int hex,int maxR){
        auto& m=*self().map; if(hex<0) return -1;
        auto coastal=[&](int h){ if(m.isOcean(h))return false; for(int nb:m.neigh(h)) if(m.isOcean(nb))return true; return false; };
        if(coastal(hex)) return hex;
        std::unordered_map<int,int> seen; std::queue<int> q; q.push(hex); seen[hex]=0;
        while(!q.empty()){ int h=q.front(); q.pop(); int d=seen[h]; if(d>=maxR) continue;
            for(int nb:m.neigh(h)){ if(seen.count(nb)||m.isOcean(nb)) continue; if(coastal(nb)) return nb;
                seen[nb]=d+1; q.push(nb); } }
        return -1;
    }
    int oceanNeighbor(int hex){ auto& m=*self().map; if(hex<0) return -1;
        for(int nb:m.neigh(hex)) if(m.isOcean(nb)) return nb; return -1; }

    // ── ДОРОГИ: инфраструктурный слой (display-only, без RNG, без записи в баланс) ──
    // Строят державы выше племенного уровня: сперва сеть внутри страны (MST по
    // городам), затем — к торговым соседям. Путь — по рельефу (findPath); если суши
    // нет (острова/материки) — морская переправа между гаванями. Инкрементально:
    // существующие дороги не пересчитываются; вызывается раз в roadInterval лет.
    void updateRoads(){
        auto& D=self();
        auto key=[](int a,int b){ if(a>b){int t=a;a=b;b=t;} return ((long long)a<<32)|(unsigned int)b; };
        std::set<long long> have;
        for(auto&rd:D.roads) if(rd.cityA>=0&&rd.cityB>=0) have.insert(key(rd.cityA,rd.cityB));
        auto liveHex=[&](int cid){ return (cid>=0&&cid<(int)D.cities.size()&&!D.cities[cid].razed)?D.cities[cid].hex:-1; };
        auto addRoad=[&](int ca,int cb,int sa,int sb,bool internal){
            if(ca<0||cb<0||ca==cb) return; long long k=key(ca,cb); if(have.count(k)) return;
            int ha=liveHex(ca), hb=liveHex(cb); if(ha<0||hb<0) return;
            // ДОРОГИ — ТОЛЬКО ПО СУШЕ (не пролегают по водным гексам). Если сухопутного
            // пути между городами нет (разные материки/острова), дорога НЕ строится —
            // такая связь идёт морским ТОРГОВЫМ МАРШРУТОМ, а не дорогой.
            std::vector<int> p=findPath(ha,hb,0,14);
            if(p.empty()) return;
            Road rd; rd.id=(int)D.roads.size(); rd.cityA=ca; rd.cityB=cb; rd.stateA=sa; rd.stateB=sb;
            rd.internal=internal; rd.established=D.year; rd.sea=false; rd.path=std::move(p);
            D.roads.push_back(rd); have.insert(k);
        };
        // 1) сеть внутри держав (settled+): минимальное остовное дерево (Prim) по городам
        for(int id:D.livingCache){ State& s=D.states[id]; if(s.devLevel<DEV_SETTLED) continue;
            std::vector<int> cs; for(int cid:s.cityIds) if(liveHex(cid)>=0) cs.push_back(cid);
            if(cs.size()<2) continue;
            std::vector<char> in(cs.size(),0); std::vector<double> best(cs.size(),1e18); std::vector<int> par(cs.size(),-1);
            best[0]=0;
            for(size_t it=0; it<cs.size(); ++it){ int u=-1; double bu=1e18;
                for(size_t j=0;j<cs.size();++j) if(!in[j]&&best[j]<bu){bu=best[j];u=(int)j;}
                if(u<0) break; in[u]=1;
                if(par[u]>=0) addRoad(cs[u],cs[par[u]],id,id,true);
                for(size_t v=0;v<cs.size();++v) if(!in[v]){ double d=hexGridDist(liveHex(cs[u]),liveHex(cs[v]));
                    if(d<best[v]){best[v]=d; par[v]=(int)u;} } }
        }
        // 2) дороги к соседям-партнёрам (settled+ ↔ settled+): ближайшая пара городов
        for(int id:D.livingCache){ State& s=D.states[id]; if(s.devLevel<DEV_SETTLED) continue;
            for(int o:s.tradePartners){ if(o<=id||o<0||o>=(int)D.states.size()) continue;
                State& t=D.states[o]; if(t.ended>=0||t.devLevel<DEV_SETTLED) continue;
                int ba=-1,bb=-1; double bd=1e18;
                for(int ca:s.cityIds){ int ha=liveHex(ca); if(ha<0)continue;
                    for(int cb:t.cityIds){ int hb=liveHex(cb); if(hb<0)continue;
                        double d=hexGridDist(ha,hb); if(d<bd){bd=d;ba=ca;bb=cb;} } }
                if(ba>=0 && bd<60.0) addRoad(ba,bb,id,o,false);
            }
        }
        // очистка: убрать дороги, чьи города сожжены
        D.roads.erase(std::remove_if(D.roads.begin(),D.roads.end(),[&](const Road& rd){
            return liveHex(rd.cityA)<0||liveHex(rd.cityB)<0; }), D.roads.end());
    }

    // T2: пересчитать список держав-транзитёров маршрута из текущего владения землёй.
    // Карта разрежена (заселена малая доля суши), поэтому учитываем «коридор»
    // маршрута: гекс пути и его соседи. Так держава, сидящая на пути каравана или
    // у морского пролива/порта вдоль курса, законно облагает проходящую торговлю.
    // Чисто (без RNG); вызывается ежегодно, чтобы транзит следовал за сдвигом границ.
    void recomputeTransit(TradeRoute& r){
        auto& D=self(); auto& m=*D.map;
        r.transit.clear();
        auto consider=[&](int o){
            if (o<0||o==r.stateA||o==r.stateB) return;
            if (D.states[o].ended>=0) return;
            if (std::find(r.transit.begin(),r.transit.end(),o)==r.transit.end())
                r.transit.push_back(o);
        };
        for (int h : r.path){
            consider(D.hexOwner[h]);
            for (int nb : m.neigh(h)) consider(D.hexOwner[nb]);
        }
    }
    // T2: есть ли у державы B прибыльный «торговый узел» — она транзитёр на
    // маршруте, одним из концов которого является A (B обкладывает торговлю A
    // пошлиной). Возвращает спорный гекс пути, принадлежащий B (цель войны), или
    // -1. Экономическая ставка: B должна реально кормиться с транзита (tollIncome).
    int tradeNodeHexAgainst(State& a, State& b){
        auto& D=self(); auto& m=*D.map;
        if (b.tollIncome < 8.0) return -1;          // узел должен быть доходным
        for (auto& r : D.routes){
            if (!r.active) continue;
            if (r.stateA!=a.id && r.stateB!=a.id) continue;
            if (std::find(r.transit.begin(),r.transit.end(),b.id)==r.transit.end()) continue;
            int any=-1, border=-1;
            for (int h : r.path){
                int hb = (D.hexOwner[h]==b.id) ? h : -1;
                if (hb<0) for (int nb : m.neigh(h)) if (D.hexOwner[nb]==b.id){ hb=nb; break; }
                if (hb<0) continue;
                if (any<0) any=hb;
                for (int nb : m.neigh(hb)) if (D.hexOwner[nb]==a.id){ border=hb; break; }
                if (border>=0) break;
            }
            if (border>=0) return border;
            if (any>=0)    return any;
        }
        return -1;
    }
    void openTradeRoute(int a, int b, bool maritime) {
        auto& D=self();
        State&A=D.states[a],&B=D.states[b];
        TradeRoute r; r.id=(int)D.routes.size(); r.stateA=a; r.stateB=b;
        r.maritime=maritime; r.established=D.year;
        r.cityA = A.capitalCity; r.cityB = B.capitalCity;
        r.good = stateMainGood(B);
        double aff = pairAffinity(A,B);                 // −1..+1
        // объём торговли слабее между нелюбящими расами (эльфы↔дворфы и т.п.)
        double affMult = std::max(0.25, 1.0 + aff*0.6); // ~0.4 (враждебны) .. 1.6 (дружны)
        // T1: объём падает с расстоянием столиц; море — пологое затухание и
        // надбавка за эффективность, суша — крутое (горы/дали дорожают путь).
        int d = hexGridDist(capitalHexOf(A), capitalHexOf(B));
        double distF = maritime ? 1.0/(1.0 + d/26.0) : 1.0/(1.0 + d/9.0);
        r.volume = (1.0 + D.rng.real()*2.0) * affMult * distF * (maritime?1.25:1.0);
        r.baseVolume = r.volume;   // [TRADE] якорь для динамики прибыльности
        // ЛОГИЧНЫЙ ПУТЬ: суша обходит горы/океан; море идёт по воде вдоль берегов.
        // Если сухопутного пути нет, а берега достижимы — маршрут становится морским
        // (через гавани). Резерв — прямая линия, чтобы маршрут не остался без пути.
        {
            int ha=capitalHexOf(A), hb=capitalHexOf(B);
            std::vector<int> p;
            if(!maritime){
                p=findPath(ha,hb,0,0);
                if(p.empty()){
                    int pa=nearestCoastalLand(ha,8), pb=nearestCoastalLand(hb,8);
                    int oa=(pa>=0)?oceanNeighbor(pa):-1, ob=(pb>=0)?oceanNeighbor(pb):-1;
                    std::vector<int> sp=(oa>=0&&ob>=0)?findPath(oa,ob,1,0):std::vector<int>{};
                    if(!sp.empty()){ r.maritime=true; maritime=true;
                        p.push_back(pa); for(int h:sp)p.push_back(h); p.push_back(pb); }
                }
            } else {
                int pa=nearestCoastalLand(ha,8), pb=nearestCoastalLand(hb,8);
                int oa=(pa>=0)?oceanNeighbor(pa):-1, ob=(pb>=0)?oceanNeighbor(pb):-1;
                std::vector<int> sp=(oa>=0&&ob>=0)?findPath(oa,ob,1,0):std::vector<int>{};
                if(!sp.empty()){ p.push_back(pa); for(int h:sp)p.push_back(h); p.push_back(pb); }
            }
            if(p.empty()) p=hexLine(ha,hb);   // резерв
            r.path=std::move(p);
        }
        recomputeTransit(r);
        D.routes.push_back(r);
        if (std::find(A.tradePartners.begin(),A.tradePartners.end(),b)==A.tradePartners.end())
            A.tradePartners.push_back(b);
        if (std::find(B.tradePartners.begin(),B.tradePartners.end(),a)==B.tradePartners.end())
            B.tradePartners.push_back(a);
        double trustGain = 8.0 * affMult;               // меньше доверия с нелюбимой расой
        trustOf(A,b)+=trustGain; trustOf(B,a)+=trustGain;
    }

    void updateTrade() {
        auto& D=self();
        // 1) органичное возникновение маршрутов между соседями с разными товарами
        if (D.rng.chance(0.12)){
            std::vector<int> living; for(auto&s:D.states) if(s.ended<0) living.push_back(s.id);
            if (living.size()>=2){
                int a=living[D.rng.below((uint32_t)living.size())];
                State&A=D.states[a];
                // партнёр среди соседей или по морю
                int partner=-1;
                for (int nb : neighboringStates(A)){
                    if (findWarBetween(a,nb)>=0) continue;
                    if (pairAffinity(A,D.states[nb]) < -0.5) continue;  // враждебные расы не торгуют
                    bool exists=false; for(auto&r:D.routes) if(r.active&&
                        ((r.stateA==a&&r.stateB==nb)||(r.stateA==nb&&r.stateB==a))){exists=true;break;}
                    if(exists)continue;
                    if (stateMainGood(D.states[nb])!=stateMainGood(A)){ partner=nb; break; }
                }
                if (partner>=0) {
                    openTradeRoute(a, partner, false);
                    D.chron.log(D.year,"trade","["+A.name+"] and ["+D.states[partner].name+
                        "] establish "+tradeRouteName(stateMainGood(D.states[partner]),A.name,D.states[partner].name,false)+".");
                }
            }
        }
        // 1b) морские торговые пути между прибрежными торговыми державами
        if (D.rng.chance(0.06)){
            std::vector<int> ports;
            for (auto& s : D.states){ if(s.ended>=0||s.ethos.mercantile<55) continue;
                bool coast=false; for(int h:s.hexes){ for(int nb:D.map->neigh(h))
                    if(D.map->isOcean(nb)){coast=true;break;} if(coast)break; }
                if(coast) ports.push_back(s.id); }
            if (ports.size()>=2){
                int a=ports[D.rng.below((uint32_t)ports.size())];
                int b=ports[D.rng.below((uint32_t)ports.size())];
                if (a!=b && findWarBetween(a,b)<0 && pairAffinity(D.states[a],D.states[b])>=-0.5){
                    bool exists=false; for(auto&r:D.routes) if(r.active&&
                        ((r.stateA==a&&r.stateB==b)||(r.stateA==b&&r.stateB==a))){exists=true;break;}
                    if(!exists && stateMainGood(D.states[a])!=stateMainGood(D.states[b])){
                        openTradeRoute(a,b,true);
                        D.chron.log(D.year,"trade","["+D.states[a].name+"] and ["+D.states[b].name+
                            "] open "+tradeRouteName(stateMainGood(D.states[b]),D.states[a].name,D.states[b].name,true)+".");
                    }
                }
            }
        }
        // 2) обслуживание маршрутов: доход, разрыв войной/падением
        for (auto& r : D.routes){
            if (!r.active) continue;
            State&A=D.states[r.stateA],&B=D.states[r.stateB];
            if (A.ended>=0||B.ended>=0||findWarBetween(r.stateA,r.stateB)>=0){
                r.active=false; r.severedYear=D.year;
                // убрать из партнёров
                auto rm=[&](State&S,int x){ S.tradePartners.erase(
                    std::remove(S.tradePartners.begin(),S.tradePartners.end(),x),S.tradePartners.end()); };
                if(A.ended<0) rm(A,r.stateB); if(B.ended<0) rm(B,r.stateA);
                if (A.ended<0&&B.ended<0)
                    D.chron.log(D.year,"trade","War severs the trade route between ["+
                        A.name+"] and ["+B.name+"].");
                continue;
            }
            // доход обеим сторонам, растит благосостояние и доверие
            double gain = r.volume*(0.25 + (r.good>=G_SILVER?0.3:0.0));
            // T2: ПОШЛИНЫ. Путь, идущий через земли третьих держав, кормит их за
            // право транзита. Транзитёр берёт долю с оборота; концы маршрута несут
            // эту издержку (часть прибыли утекает посреднику). Пересчёт транзита
            // ежегодно — границы двигаются, узлы переходят из рук в руки.
            recomputeTransit(r);
            double tollOut=0;
            for (int t : r.transit){
                State& T=D.states[t];
                if (T.ended>=0) continue;
                // ставка пошлины слегка выше у меркантильных/алчных посредников
                double rate=0.10 + 0.0015*(T.ethos.mercantile-50) + 0.0010*(T.ethos.cruelty-50);
                rate=std::clamp(rate,0.05,0.22);
                double toll=gain*rate;
                T.wealth=std::min(200.0, T.wealth+toll);
                T.treasury+=toll*0.5;
                T.tollIncome+=toll;
                tollOut+=toll;
                D.tollsCollected++; D.tollRevenue+=toll;
            }
            double net=std::max(0.0, gain - tollOut*0.5); // концы теряют половину пошлин из своей доли
            A.wealth=std::min(200.0,A.wealth+net); B.wealth=std::min(200.0,B.wealth+net);
            A.treasury+=net*0.3; B.treasury+=net*0.3;
            trustOf(A,r.stateB)=std::min(100.0,trustOf(A,r.stateB)+0.04);
            trustOf(B,r.stateA)=std::min(100.0,trustOf(B,r.stateA)+0.04);
        }
    }

    // ===================================================================
    // ЛЕТОПИСИ (внутримировые своды событий — диегетический срез истории)
    // ===================================================================
    // Какие события года достойны строки в летописи (то, что заметил бы учёный).
    bool annalNotable(const std::string& tag, const std::string& text){
        static const auto has=[](const std::string& s,const char* k){ return s.find(k)!=std::string::npos; };
        if (tag=="epic"||tag=="found"||tag=="fall"||tag=="fragment"||
            tag=="colony"||tag=="cataclysm"||tag=="rise"||tag=="figure"||
            tag=="marriage"||tag=="succession"||tag=="crisis") return true;
        // V4: мировые события (Блок V) — учёный заносит легенды, чудеса, омены,
        // великих святых/героев, бедствия, битвы с чудовищами, великие зимы и т.д.
        if (tag=="wonder"||tag=="prophet"||tag=="hero"||tag=="battle"||tag=="relic"||
            tag=="omen"||tag=="weather"||tag=="discovery"||tag=="disaster"||
            tag=="plague"||tag=="order"||tag=="revolt"||tag=="boom"||tag=="founding"||
            tag=="scholar"||tag=="fair"||tag=="migration"||tag=="court"||tag=="tourney")
            return true;
        if (tag=="economy") return has(text,"merchant prince")||has(text,"runs dry")||
                                   has(text,"run dry")||has(text,"merchant house")||
                                   has(text,"black-market");
        // V4/E: кризисы экономического ядра (модуль 06) — голод, эмбарго, ценовая
        // революция, истощение недр, мировой коллапс — все достойны летописи.
        if (tag=="crisis") return true;
        if (tag=="diplomacy") return has(text,"treacherously")||has(text,"alliance")||has(text,"bends the knee");
        if (tag=="war")       return has(text,"declares war")||has(text,"ends after")||has(text,"to the ground");
        // V4: к экспедициям добавлены первое восхождение/новое море/торговый путь.
        if (tag=="expedition")return has(text,"colony")||has(text,"circumnav")||has(text,"discovers")||
                                     has(text,"ascent")||has(text,"scales")||has(text,"opens")||has(text,"charts")||
                                     has(text,"new sea")||has(text,"comes at last upon");
        return false;
    }

    // --- V4: «голос летописца» — снять дневной штамп, варьировать связки ---
    // Снять «[Месяц dd] » ТОЛЬКО если первый токен — название месяца (иначе это
    // [Имя державы] — не трогаем).
    std::string annalStripStamp(const std::string& t){
        if(t.size()<3||t[0]!='[') return t;
        size_t close=t.find("] "); if(close==std::string::npos||close>22) return t;
        std::string inside=t.substr(1,close-1);
        size_t sp=inside.find(' ');
        std::string mon = sp==std::string::npos? inside : inside.substr(0,sp);
        for(const auto& mn:monthNames()) if(mn==mon) return t.substr(close+2);
        return t;
    }
    // Связка для 2-й/3-й записи года — детерминированный выбор без D.rng.
    std::string annalConnective(int annalId,int year,int nth){
        static const std::vector<std::string> conn={
            "In that same year, ","That year also, ","It is further written that ",
            "And in those days, ","The same year saw how ","No less did men mark how "};
        unsigned h=(unsigned)annalId*2654435761u + (unsigned)year*40503u + (unsigned)nth*97u;
        return conn[h % conn.size()];
    }
    // Понизить регистр первой буквы (после связки), если строка не с «[Держава]».
    std::string annalLowerFirst(std::string s){
        if(!s.empty() && s[0]!='[' && s[0]>='A' && s[0]<='Z') s[0]=(char)(s[0]+32);
        return s;
    }

    // Учёный начинает новый свод (становится исторической фигурой).
    void beginAnnal(){
        auto& D=self();
        std::vector<int> able;
        for (int id : D.livingCache){ State& s=D.states[id];
            if (s.devLevel>=DEV_SETTLED && s.stability>50 && s.wealth>45 && s.capitalSite>=0)
                able.push_back(id); }
        if (able.empty()) return;
        int si=able[D.rng.below((uint32_t)able.size())]; State& s=D.states[si];
        int fid=D.spawnFigure("scholar", s.dominantPeople, si, s.capitalSite, true);
        if (fid<0) return;
        D.figures[fid].role="chronicler";
        Annal a; a.id=(int)D.annals.size(); a.homeState=si; a.homeSite=s.capitalSite; a.startYear=D.year;
        std::string seat = (s.capitalSite>=0 && s.capitalSite<(int)D.sites.size())? D.sites[s.capitalSite].name : s.core;
        RNG q=D.rng.fork(131000+a.id);
        static const std::vector<std::string> kind={"Annals","Chronicle","Histories","Record","Book of Years"};
        static const std::vector<std::string> adj ={"Great","True","Elder","Golden","Long","Silent"};
        a.title = q.chance(0.5) ? "The "+q.pick(kind)+" of "+seat
                                : "The "+q.pick(adj)+" "+q.pick(kind)+" of "+seat;
        a.curAuthorFigure=fid;
        a.curAuthorUntil=D.year + D.rng.range(18,46);
        a.authors.push_back({fid, D.figures[fid].name, D.year, -1});
        D.annals.push_back(a);
        D.figures[fid].deeds.push_back("began "+a.title+" in year "+std::to_string(D.year));
        D.chron.log(D.year,"chronicle","[\""+a.title+"\"] is begun by "+D.figures[fid].name+" "+
                    D.figures[fid].title+" of ["+s.name+"].");
        a.entries.push_back({D.year, D.figures[fid].name+" "+D.figures[fid].title+
            " begins this record in the days of ["+s.name+"].", fid});
    }

    void updateChronicles(){
        auto& D=self();
        int activeAnn=0; for(auto&a:D.annals) if(a.active)activeAnn++;
        if (activeAnn<5 && D.rng.chance(0.012)) beginAnnal();

        for (auto& a : D.annals){
            if (!a.active) continue;
            // запись значимых событий этого года (из новых строк лога за тик)
            int added=0;
            for (size_t i=D.chronYearStart; i<D.chron.entries.size() && added<3; ++i){
                auto& e=D.chron.entries[i];
                if (e.year!=D.year) continue;
                if (!annalNotable(e.tag,e.text)) continue;
                // V4: летописец пишет годом, а не днём — снимаем дневной штамп
                // «[Месяц dd] »; для 2-й/3-й записи года добавляем варьируемую
                // связку, чтобы строки подряд не читались одинаково (детерминир.,
                // без обращения к D.rng — поток симуляции не сдвигается).
                std::string body = annalStripStamp(e.text);
                if (added>0) body = annalConnective(a.id,D.year,added) + annalLowerFirst(body);
                a.entries.push_back({D.year, body, a.curAuthorFigure});
                ++added;
            }
            // уход автора → продолжение преемником или обрыв свода
            if (D.year>=a.curAuthorUntil){
                if (!a.authors.empty()) a.authors.back().toYear=D.year;
                if (a.curAuthorFigure>=0 && a.curAuthorFigure<(int)D.figures.size() &&
                    D.figures[a.curAuthorFigure].deathYear<0)
                    D.figures[a.curAuthorFigure].deathYear=D.year;
                int elapsed=D.year-a.startYear;
                double cont = elapsed>1000?0.0 : elapsed>850?0.2 : elapsed>600?0.5 : 0.84;
                bool homeGone = a.homeState<0 || D.states[a.homeState].ended>=0;
                if (homeGone) cont*=0.6;
                if (D.rng.chance(cont)){
                    int host = homeGone?-1:a.homeState;
                    int pid  = host>=0?D.states[host].dominantPeople:(D.peoples.empty()?-1:0);
                    int site = host>=0?D.states[host].capitalSite:a.homeSite;
                    int nf=D.spawnFigure("scholar",pid,host,site,true);
                    if (nf>=0){ D.figures[nf].role="chronicler";
                        a.curAuthorFigure=nf; a.curAuthorUntil=D.year+D.rng.range(16,44);
                        a.authors.push_back({nf,D.figures[nf].name,D.year,-1});
                        a.entries.push_back({D.year,"The pen passes to "+D.figures[nf].name+" "+
                            D.figures[nf].title+", who takes up the chronicle.",nf});
                    } else { a.active=false; a.endYear=D.year; a.endReason="no successor"; }
                } else {
                    a.active=false; a.endYear=D.year;
                    a.endReason = homeGone?"its keepers were destroyed":"no successor took up the pen";
                    a.entries.push_back({D.year,"...and here the chronicle falls silent.",a.curAuthorFigure});
                    D.chron.log(D.year,"chronicle","[\""+a.title+"\"] falls silent after "+
                        std::to_string(elapsed)+" years and "+std::to_string((int)a.authors.size())+
                        " hands ("+a.endReason+").");
                }
            }
        }
    }

    // ===================================================================
    // БЛОК V — МОДУЛЬ СЛУЧАЙНЫХ СОБЫТИЙ (world events)
    // -------------------------------------------------------------------
    // Локальные / региональные / мировые события, рождающиеся ИЗ СОСТОЯНИЯ мира
    // (V2: триггеры читают world-state), оседающие в Record (V1) и привязанные к
    // Figure/Site (V3 — ссылки subjectFigure/subjectState/homeSite). Это
    // ИСТОРИЧЕСКАЯ ФАКТУРА (легенды, чудеса, омены, святые, знать, бедствия), а
    // НЕ балансовый рычаг: эффекты намеренно малы, нефатальны, в узких пределах
    // двигают legitimacy/stability/treasury/prosperity и НЕ пишут в power/
    // population и НЕ убивают державы — поэтому полоса живых держав (10–16) и
    // спектр исходов угроз не смещаются. A/B-флаг -DNO_WORLD_EVENTS выключает
    // систему целиком (для замера база vs фича).
    // Детерминизм: РОВНО один гейт-бросок D.rng в год; все внутренние броски —
    // на форкнутом ГСЧ (поток движка сдвигается на фиксированную величину).
    // ===================================================================
    void nudge(double& v,double d){ v=std::max(0.0,std::min(100.0,v+d)); }

    void updateWorldEvents(){
#ifndef NO_WORLD_EVENTS
        auto& D=self();
        if (D.year < 2) return;
        auto& living = D.livingCache;
        if (living.empty()) return;
        int n=(int)living.size();
        double h = worldHealth();
        bool darkness = activeGlobalThreat() || D.year < D.worldDarkUntil;
        // Частота: ~несколько событий в столетие; чуть чаще в живом людном мире,
        // вдвое реже в Долгую Ночь (мир занят выживанием, а не легендами).
        double base = 0.020 + 0.0016*std::min(n,16) + 0.010*h;
        if (darkness) base *= 0.5;
        if (!D.rng.chance(base)) return;
        RNG ev = D.rng.fork(57000 + D.year*7 + n);   // все внутренние броски — здесь
        D.worldEventsTotal++;
        int scale = (int)ev.weighted({0.66, 0.26, 0.08}); // local / regional / world
        if      (scale==0){ worldEventLocal(ev,h,darkness);    D.worldEventsLocal++; }
        else if (scale==1){ worldEventRegional(ev,h,darkness); D.worldEventsRegional++; }
        else              { worldEventWorld(ev,h,darkness);    D.worldEventsWorld++; }
#endif
    }

#ifndef NO_WORLD_EVENTS
    // styleOf — фонетический стиль господствующего народа державы (для имён/мест).
    int styleOf(const State& s){
        auto& D=self();
        return (s.dominantPeople>=0 && s.dominantPeople<(int)D.peoples.size())
               ? D.peoples[s.dominantPeople].styleIndex : 0;
    }
    bool capitalXY(State& s,int& x,int& y){
        int h=capitalHexOf(s); if(h<0) return false;
        x=h%self().map->W; y=h/self().map->W; return true;
    }
    // дата события (12 месяцев × 30 дней) — на форкнутом ГСЧ, детерминирована.
    void evDate(RNG& r,int& mo,int& dy){ mo=r.range(1,12); dy=r.range(1,30); }
    // дата в компактном виде для строки хроники: «[Bloomtide 12]».
    std::string evStamp(int mo,int dy){ return "["+monthNames()[mo-1]+" "+std::to_string(dy)+"] "; }
    // ближайший живой сосед по столице (для региональных событий).
    int nearestNeighbor(State& s){
        auto& D=self(); int other=-1,bestd=1<<29;
        for(int id:D.livingCache){ if(id==s.id) continue;
            int d=hexGridDist(capitalHexOf(s),capitalHexOf(D.states[id]));
            if(d<bestd){ bestd=d; other=id; } }
        return other;
    }
    // характер монстра-противника для событийных битв.
    std::string monsterFoe(RNG& r){
        return r.pick(std::vector<std::string>{
            "a warband of goblins","a goblin host out of the hills","an orc raiding-host",
            "a nest of trolls","a pack of gnolls","a kobold swarm from the deep caves",
            "a brood of giant spiders","a flight of harpies","a clan of ogres",
            "a coven of night-things","a fell wyrm and its drakes","a horde of the restless dead",
            "a beast out of the old forest","a marauding cyclops"});
    }

    // ===================================================================
    // V4 — МОСТ К МОДУЛЮ КАРТЫ (логова / события-каталог / климат / племена)
    // -------------------------------------------------------------------
    // Все хелперы НЕинвазивны: если карта старого формата (без слоёв 11..17 и
    // JSON-хвоста), аксессоры WorldMap отдают пусто/nullptr/0, и события молча
    // откатываются к прежнему generic-поведению. Детерминизм соблюдён: ни один
    // хелпер не трогает D.rng — только переданный форкнутый ГСЧ.
    // ===================================================================

    // --- ЛОГОВА: монстр как именованное существо/осколок прошлого нашествия ---
    // Лор-правило: логово СТАНОВИТСЯ «остатком» ТОЛЬКО если в истории реально было
    // разгромленное нашествие ТОГО ЖЕ вида (globalThreats, g.defeated). Возраст
    // берётся из настоящей даты разгрома (g.endYear), герой — из g.championFigure,
    // и lair.remnantOf указывает на РЕАЛЬНОЕ событие (g.id). Если такого нашествия
    // не было — никакой ложной записи об остатке: просто видовой монстр своего
    // логова со случайным возрастом (горный дракон таких-то гор). Атаки таких
    // монстров не зависят от расстояния до места гибели владыки — это рандомный
    // боевой ивент с лором.

    // === ТАКСОНОМИЯ МОНСТРОВ =========================================
    // Разновидность по СРЕДЕ гекса логова (детерминир. из карты): тип дракона и
    // прочих существ зависит от биома/вулкана/температуры/высоты/магии. Один и
    // тот же лог всегда одной разновидности.
    std::string envVariety(int hex){
        auto& m=*self().map;
        if(hex<0) return "grey";
        double mag = self().map->alignmentAt(hex);
        if(hex<(int)m.distVolcano.size() && m.distVolcano[hex]<=2) return "fire";
        int b = hex<(int)m.biome.size()? m.biome[hex] : -1;
        double t = hex<(int)m.tempC.size()? (double)m.tempC[hex] : 14.0;
        double met = m.meters(hex);
        bool coast=false; for(int nb:m.neigh(hex)) if(nb>=0 && m.isOcean(nb)){coast=true;break;}
        if(b==34)            return "ash";       // выжженная пустошь
        if(b==11||b==12||t<-5) return "frost";   // ледник/полярка/холод
        if(met>2200)         return "stone";     // высокогорье
        if(coast)            return "storm";      // у моря
        if(b>=24&&b<=28)     return "venom";      // тропики/джунгли
        if(mag> 0.45)        return "radiant";    // сильный свет
        if(mag<-0.45)        return "shadow";     // сильная порча
        if(b==23||b==18)     return "sand";       // пустыни/степь
        return "grey";
    }
    // базовое существительное вида логова
    std::string kindBaseNoun(const std::string& kind){
        if(kind=="dragon")      return "dragon";
        if(kind=="titan")       return "titan";
        if(kind=="colossus")    return "colossus";
        if(kind=="leviathan")   return "leviathan";
        if(kind=="thunderbird") return "thunderbird";
        if(kind=="worm")        return "great worm";
        return "beast";
    }
    // полное имя зверя «вид+разновидность» по среде, с артиклем:
    // напр. «a fire dragon», «a frost titan», «a storm leviathan».
    std::string lairBeastName(const std::string& kind,int hex){
        std::string v=envVariety(hex), n=kindBaseNoun(kind);
        // несколько видо-специфичных красивых форм
        if(kind=="dragon"){
            if(v=="fire")   return "a fire-drake";
            if(v=="frost")  return "a frost-wyrm";
            if(v=="storm")  return "a storm-dragon";
            if(v=="stone")  return "a stone-drake";
            if(v=="venom")  return "a green venom-dragon";
            if(v=="ash")    return "an ash-wyrm";
            if(v=="radiant")return "a gold radiant dragon";
            if(v=="shadow") return "a shadow-dragon";
            if(v=="sand")   return "a sand-dragon";
            return "a grey dragon";
        }
        return "a "+v+" "+n;
    }
    std::string lairHabitatWord(const std::string& kind){
        if(kind=="dragon"||kind=="colossus") return "the mountains";
        if(kind=="leviathan")  return "the deep sea";
        if(kind=="thunderbird")return "the high crags";
        if(kind=="worm")       return "the underearth";
        if(kind=="titan")      return "the elder wastes";
        return "the wild places";
    }

    // Остатки ДЛЯ ВСЕХ видов нашествий (не только драконов): по kind разгромленной
    // угрозы — характерное существо-осколок. ГСЧ форкнут.
    std::string remnantCreature(const std::string& threatKind,RNG& r){
        auto pick=[&](std::vector<std::string> v){ return r.pick(v); };
        if(threatKind=="dragon")    return pick({"a surviving drake","a young wyrm of the brood","a scion of the dragon-flight"});
        if(threatKind=="titan")     return pick({"a titan-shard given crude life","a stone-son of the fallen titan","a lesser colossus left behind"});
        if(threatKind=="undead")    return pick({"a barrow-wight","a grave-wraith","a bone-drake","a revenant knight"});
        if(threatKind=="fae")       return pick({"a shade of the Wild Hunt","a glamour-beast","a thorn-knight of the old wood"});
        if(threatKind=="void")      return pick({"a void-spawn","an unmade horror","a star-leech that drinks the light"});
        if(threatKind=="demon")     return pick({"a lesser demon","an ash-fiend","a soul-render of the old pact"});
        if(threatKind=="swarm")     return pick({"a brood-remnant","a hive-spawn","a chitin-horror"});
        if(threatKind=="sea-beasts")return pick({"a deep-thing","a drowned leviathan","an abyssal maw"});
        return pick({"a creature of the elder dark","a horror left by the old war"});
    }

    // Реальное прошлое нашествие ТОГО ЖЕ вида (строго) — индекс в globalThreats
    // или -1. Среди разгромленных предпочитаем ближайшее по возрасту к подсказке
    // логова (suggestedAgeYears), чтобы дата примерно совпала.
    int matchPastInvasion(const std::string& lairKind,int suggestedAge){
        auto& D=self(); int best=-1; long long bestErr=1LL<<60;   // 64-бит: на Windows long 32-битный
        for(int i=0;i<(int)D.globalThreats.size();++i){
            auto& g=D.globalThreats[i];
            if(!g.defeated) continue;            // разгромлено героями
            if(g.kind!=lairKind) continue;       // тот же вид → раса совпадает
            int age=D.year-g.endYear; if(age<0) continue;
            long err=std::labs((long)age-(long)(suggestedAge>0?suggestedAge:age));
            if(err<bestErr){ bestErr=err; best=i; }
        }
        return best;
    }
    // Любое разгромленное нашествие ЛЮБОГО вида (для остатков без логова).
    int pickDefeatedInvasion(RNG& r){
        auto& D=self(); std::vector<int> def;
        for(int i=0;i<(int)D.globalThreats.size();++i) if(D.globalThreats[i].defeated) def.push_back(i);
        if(def.empty()) return -1;
        return def[(int)r.below((uint32_t)def.size())];
    }
    // Любое логово (атака не зависит от расстояния). ГСЧ форкнут.
    int pickAnyLair(RNG& r){
        auto& D=self(); if(!D.map||D.map->lairs.empty()) return -1;
        return (int)r.below((uint32_t)D.map->lairs.size());
    }

    struct LairFoe { std::string phrase, lore; bool remnant=false; bool valid=false; };
    // Разрешить «личность» монстра из логова: фраза (вид+разновидность) + лор.
    // Если найдено реальное нашествие того же вида — привязка remnantOf к нему.
    LairFoe resolveLairFoe(int lairIdx,RNG& r){
        auto& D=self(); LairFoe out; out.valid=true;
        auto& lr=D.map->lairs[lairIdx];
        std::string proper = lr.name;
        std::string beast = lairBeastName(lr.kind, lr.i);
        int gi=matchPastInvasion(lr.kind, lr.suggestedAgeYears);
        if(gi>=0){
            auto& g=D.globalThreats[gi];
            int age=D.year-g.endYear;
            std::string hero=(g.championFigure>=0 && g.championFigure<(int)D.figures.size())
                             ? D.figures[g.championFigure].name : std::string("a hero now forgotten");
            out.remnant=true;
            out.phrase = beast+(proper.empty()?"":", "+proper+",");
            out.lore   = " — the last spawn of "+g.name+", the great "+lr.kind+"-invasion that "+
                         hero+" broke "+std::to_string(age)+" years gone";
            if(lr.remnantOf<0){ lr.remnantOf=g.id; lr.boundFaction=g.name; } // карта ← история (id РЕАЛЬНОГО события)
        } else {
            int age=200+(int)r.below(2600);      // честный случайный возраст
            std::string den = proper.empty()? lairHabitatWord(lr.kind) : proper;
            out.phrase = beast+" of "+den;
            out.lore   = ", a beast said to have haunted "+lairHabitatWord(lr.kind)+
                         " for "+std::to_string(age)+" years";
            // remnantOf НЕ трогаем — ложной записи об остатке не будет
        }
        return out;
    }
    // Остаток нашествия БЕЗ логова: характерное существо разгромленной угрозы.
    LairFoe resolveInvasionRemnant(RNG& r){
        auto& D=self(); LairFoe out;
        int gi=pickDefeatedInvasion(r); if(gi<0) return out;  // valid=false
        auto& g=D.globalThreats[gi];
        int age=D.year-g.endYear; if(age<0) age=0;
        std::string hero=(g.championFigure>=0 && g.championFigure<(int)D.figures.size())
                         ? D.figures[g.championFigure].name : std::string("a hero now forgotten");
        out.valid=true; out.remnant=true;
        out.phrase = remnantCreature(g.kind, r);
        out.lore   = " — a remnant of "+g.name+", which "+hero+" broke "+std::to_string(age)+" years gone";
        return out;
    }
    // Единый выбор монстра-противника для боевых событий: сперва логово (с видо-
    // разновидностью), затем остаток любого прошлого нашествия, иначе невалидно
    // (вызвавший откатится к обычной орде). pLair/pRemnant — шансы попытки.
    LairFoe pickBeastFoe(RNG& r,double pLair,double pRemnant){
        if(r.chance(pLair)){ int li=pickAnyLair(r); if(li>=0) return resolveLairFoe(li,r); }
        if(r.chance(pRemnant)){ LairFoe f=resolveInvasionRemnant(r); if(f.valid) return f; }
        return LairFoe{};   // valid=false
    }


    // Каталожное событие гекса (слой 13/14) → англ. фраза для disaster-флавора.
    // id фиксирован спецификацией (WORLD_FORMAT): 0 ураган..15 цветение.
    std::string mapDisasterPhrase(int eventId){
        switch(eventId){
            case 0:  return "a great hurricane";       // Ураган
            case 1:  return "a howling sandstorm";     // Песчаная буря
            case 2:  return "a killing blizzard";      // Снежный буран
            case 3:  return "a volcanic eruption";     // Извержение
            case 4:  return "a great flood";           // Паводок
            case 5:  return "a wildfire";              // Лесной пожар
            case 6:  return "an avalanche";            // Лавина
            case 7:  return "a towering wave";         // Цунами
            case 10: return "an earthquake";           // Землетрясение
            default: return "";                         // 8 засуха/9 поветрие — у plague-ветки
        }
    }
    // Выбрать НЕГАТИВНОЕ событие, реально возможное на этом гексе (с весом по
    // eventChanceAt). Пусто → ветка использует свой generic-список. ГСЧ форкнут.
    std::string groundedDisaster(int hex,RNG& r){
        auto& D=self(); if(!D.map || hex<0) return "";
        auto poss=D.map->eventsPossible(hex);
        std::vector<std::string> opts;
        for(auto* e:poss){ if(e->polarity<0){ std::string p=mapDisasterPhrase(e->id);
            if(!p.empty()) opts.push_back(p); } }
        if(opts.empty()) return "";
        if(D.map->eventChanceAt(hex) < 0.10 && r.chance(0.5)) return ""; // слабый риск — иногда мимо
        return r.pick(opts);
    }

    // Климатическая эпоха по реальному драйверу карты (climateAt). Возвращает
    // true, если год попал в заметное похолодание/потепление; out — фраза.
    bool climateEra(int& sign,std::string& word){
        auto& D=self(); sign=0; word.clear(); if(!D.map) return false;
        auto sh=D.map->climateAt(D.year);
        if(sh.dT <= -1.5){ sign=-1; word = sh.dT<=-5 ? "a great ice age"
            : sh.dT<=-3 ? "a deep and bitter winter of years" : "a long cold spell"; return true; }
        if(sh.dT >= 1.5){ sign=+1; word="a span of warm and generous seasons"; return true; }
        return false;
    }

    // Соседнее племя у столицы (модуль карты #2) — для торговых/миграц. событий.
    // Возвращает указатель на Tribe или nullptr.
    const Tribe* nearbyTribe(State& s){
        auto& D=self(); if(!D.map) return nullptr;
        int cap=capitalHexOf(s); if(cap<0) return nullptr;
        if(const Tribe* t=D.map->tribeOf(cap)) return t;        // столица в зоне
        for(int nb:D.map->neigh(cap)) if(nb>=0){
            if(const Tribe* t=D.map->tribeOf(nb)) return t; }    // или вплотную
        return nullptr;
    }
    // Экзотические товары племени (морской промысел / мамонты) одной строкой.
    std::string tribeGoods(const Tribe* t){
        if(!t) return "";
        if(t->marine && t->mammoth) return "whale-oil, ivory and mammoth-tusk";
        if(t->marine)  return "whale-oil and walrus-ivory";
        if(t->mammoth) return "mammoth-ivory and northern furs";
        return "furs, hides and far-gathered goods";
    }

    // ----- ЛОКАЛЬНЫЕ события (одна держава) ----------------------------
    void worldEventLocal(RNG& ev,double h,bool darkness){
        auto& D=self(); auto& living=D.livingCache;
        State& s = D.states[ living[ev.below((uint32_t)living.size())] ];
        bool settled = s.devLevel>=DEV_SETTLED;
        bool atWar=false; for(auto&w:D.wars) if(w.active&&(w.attacker==s.id||w.defender==s.id)){atWar=true;break;}
        bool coastal = false; { int hx=capitalHexOf(s); if(hx>=0){ auto&m=*D.map;
            if(m.isCoast(hx)) coastal=true;
            else for(int nb:m.neigh(hx)) if(nb>=0 && m.isOcean(nb)){ coastal=true; break; } } }
        // веса типов (V2-триггеры от состояния державы)
        std::vector<double> w = {
            /*0 wonder*/   (settled && s.treasury>40 && !atWar && !darkness) ? 1.0+s.prosperity*0.012 : 0.0,
            /*1 prophet*/  (s.religionId>=0?0.9:0.3) + s.ethos.piety*0.010 + (darkness?0.6:0.0),
            /*2 hero*/     0.7 + (atWar?0.4:0.0) + (darkness?0.5:0.0) + recentCataclysmPressureImpl(20)*0.08,
            /*3 scholar*/  settled ? 0.4 + s.ethos.order*0.008 : 0.05,
            /*4 court*/    s.royalDynastyId>=0 ? 0.6 : 0.0,
            /*5 island*/   coastal ? (0.5 + s.ethos.mercantile*0.006) : 0.08,
            /*6 monster*/  0.9 + (darkness?0.6:0.0) + recentCataclysmPressureImpl(15)*0.10,
            /*7 relic*/    0.45,
            /*8 port/city*/(settled && !atWar) ? 0.5 : 0.1,
            /*9 goldrush*/ 0.4,
            /*10 disaster*/0.55,
            /*11 order*/   (s.religionId>=0?0.5:0.15) + s.ethos.piety*0.006,
            /*12 plague*/  0.4 + (darkness?0.3:0.0),
            /*13 revolt*/  0.35 + (s.ethos.cruelty>62?0.4:0.0) + (s.stability<40?0.4:0.0),
            /*14 tourney*/ (settled && !atWar && !darkness) ? 0.45 : 0.0 };
        size_t pick = ev.weighted(w);
        int style=styleOf(s);
        RNG sub=ev.fork(11+s.id+(int)pick);
        int mo,dy; evDate(sub,mo,dy);
        std::string yr=std::to_string(D.year);

        if (pick==0){ // ВЕЛИКОЕ ТВОРЕНИЕ (чудо света)
            int x,y; if(!capitalXY(s,x,y)) return;
            std::string what=sub.pick(std::vector<std::string>{
                "a Great Library","a Towering Cathedral","a Colossus","a Grand Aqueduct",
                "a Hanging Garden","a Mausoleum of Kings","a Lighthouse","a Sky-Spanning Bridge",
                "a Great Observatory","an Amphitheatre of Marble"});
            int site=D.makeSite("monument",s.dominantPeople,s.id,x,y);
            D.sites[site].name=placeCore(sub,style);
            int fid=D.spawnFigure("builder",s.dominantPeople,s.id,site,sub.chance(0.35));
            if(fid>=0){ D.figures[fid].title="the Master Builder";
                D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") raised "+what+" at "+
                    D.sites[site].name); }
            s.wonders++; D.evWonders++; nudge(s.legitimacy,+3); nudge(s.prosperity,+1);
            s.treasury=std::max(0.0,s.treasury-12);
            D.addRecord(site,"founding","["+s.name+"] raised "+what+", "+D.sites[site].name+".",fid,s.id,mo,dy);
            D.chron.log(D.year,"wonder",evStamp(mo,dy)+"["+s.name+"] raises "+what+", "+
                D.sites[site].name+", a wonder of the age.");
            D.ambientFate(s.id,"saw "+what+" raised in its lands");
        }
        else if (pick==1){ // ПРОРОК / ЕРЕТИК / СВЯТОЙ
            int fid=D.spawnFigure("prophet",s.dominantPeople,s.id,s.capitalSite,sub.chance(0.4));
            if(fid<0) return; D.evProphets++;
            bool dark = darkness && sub.chance(0.5);
            std::string title = dark ? sub.pick(std::vector<std::string>{
                    "the Doom-Speaker","the Black Prophet","the Heresiarch","the Pale Preacher"})
                : sub.pick(std::vector<std::string>{"the Blessed","the Saint","the Visionary","the Voice","the Oracle"});
            D.figures[fid].title=title;
            std::string faith = (s.religionId>=0 && s.religionId<(int)D.religions.size())
                                 ? D.religions[s.religionId].name : "a new revelation";
            std::string deed = dark ? "preached the coming ruin and led many astray in "+s.name
                                    : "preached "+faith+" and worked wonders in "+s.name;
            D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") "+deed);
            if(dark) nudge(s.stability,-3); else { nudge(s.legitimacy,+2); nudge(s.stability,+1); }
            if(s.capitalSite>=0)
                D.addRecord(s.capitalSite,"religion",D.figures[fid].name+" "+title+" arose in ["+
                    s.name+"]; "+deed+".",fid,s.id,mo,dy);
            D.chron.log(D.year,"prophet",evStamp(mo,dy)+D.figures[fid].name+" "+title+
                (dark?" stirs dread in [":" inspires the faithful of [")+s.name+"].");
        }
        else if (pick==2){ // НАРОДНЫЙ ГЕРОЙ
            int fid=D.spawnFigure(sub.chance(0.5)?"slayer":"warrior",s.dominantPeople,s.id,s.capitalSite,sub.chance(0.45));
            if(fid<0) return;
            std::string foe=sub.pick(std::vector<std::string>{
                "a man-eating beast","a fell wyrm of the hills","a haunting of the dead",
                "a giant of the wastes","a monster from the marsh","a demon bound in old ruins"});
            std::string deed="slew "+foe+" that plagued ["+s.name+"]";
            D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") "+deed);
            nudge(s.legitimacy,+2); nudge(s.stability,+1);
            if(s.capitalSite>=0)
                D.addRecord(s.capitalSite,"hero",D.figures[fid].name+" "+D.figures[fid].title+" "+deed+".",fid,s.id,mo,dy);
            D.chron.log(D.year,"hero",evStamp(mo,dy)+D.figures[fid].name+" "+D.figures[fid].title+" "+deed+".");
        }
        else if (pick==3){ // ВЕЛИКИЙ УЧЁНЫЙ / АКАДЕМИЯ
            int x,y; if(!capitalXY(s,x,y)) return;
            int site=D.makeSite("academy",s.dominantPeople,s.id,x,y);
            D.sites[site].name=placeCore(sub,style);
            int fid=D.spawnFigure("scholar",s.dominantPeople,s.id,site,sub.chance(0.3));
            std::string field=sub.pick(std::vector<std::string>{
                "astronomy","medicine","engineering","law","alchemy","cartography","philosophy","mathematics"});
            if(fid>=0){ D.figures[fid].title="the Learned";
                D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") founded a school of "+field+
                    " at "+D.sites[site].name); }
            nudge(s.legitimacy,+1); nudge(s.prosperity,+1);
            D.addRecord(site,"founding","A school of "+field+" was founded at "+D.sites[site].name+
                " in ["+s.name+"].",fid,s.id,mo,dy);
            D.chron.log(D.year,"scholar",evStamp(mo,dy)+"["+s.name+"] founds a renowned school of "+field+
                " at "+D.sites[site].name+".");
        }
        else if (pick==4){ // ДВОРЦОВОЕ СОБЫТИЕ — судьба правителя
            Ruler& r=D.currentRuler(s);
            std::string note;
            if(r.cruelty>72 && sub.chance(0.6)){ note="ruled by terror, and the court whispered of tyranny"; nudge(s.legitimacy,-2); }
            else if(r.cunning>72 && sub.chance(0.5)){ note="rendered a famously wise judgment, long remembered"; nudge(s.legitimacy,+2); }
            else if(r.piety>72){ note="made a great pilgrimage and endowed the temples"; nudge(s.legitimacy,+1); }
            else if(r.ambition>78){ note="held a magnificent court that overawed rival princes"; nudge(s.legitimacy,+1); }
            else note=sub.pick(std::vector<std::string>{
                "weathered a scandal at court","celebrated a royal wedding with great feasts",
                "survived a plot uncovered in time","mourned a beloved heir lost too young",
                "received envoys bearing tribute from afar","took a famous hunt that became legend"});
            D.ambientFate(s.id,note);
            D.chron.log(D.year,"court",evStamp(mo,dy)+"["+s.name+"]: "+r.name+" "+note+".");
        }
        else if (pick==5){ // ОТКРЫТИЕ ОСТРОВА / НОВОЙ ЗЕМЛИ
            int x,y; if(!capitalXY(s,x,y)) return;
            x=(x+sub.range(3,12))%D.map->W; y=(y+sub.range(-6,6)+D.map->H)%D.map->H;
            std::string isleKind=sub.pick(std::vector<std::string>{"island","isle","archipelago","far shore","new land"});
            int site=D.makeSite("island",s.dominantPeople,s.id,x,y);
            D.sites[site].name=placeCore(sub,style);
            int fid=D.spawnFigure("explorer",s.dominantPeople,s.id,site,sub.chance(0.45));
            if(fid>=0){ D.figures[fid].title="the Navigator";
                D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") discovered "+
                    D.sites[site].name+", an uncharted "+isleKind); }
            D.evIslandsFound++; nudge(s.prosperity,+1); s.treasury+=sub.range(3,9);
            D.addRecord(site,"founding","Mariners of ["+s.name+"] discovered "+D.sites[site].name+
                ", an uncharted "+isleKind+", and claimed it for their realm.",fid,s.id,mo,dy);
            D.chron.log(D.year,"discovery",evStamp(mo,dy)+"Mariners of ["+s.name+"] discover "+
                D.sites[site].name+", an uncharted "+isleKind+" across the sea.");
        }
        else if (pick==6){ // БИТВА С ОРДОЙ / РЕЙД ИМЕНОВАННОГО МОНСТРА (с цифрами)
            // По умолчанию — орда. Но с шансом на державу нападает ИМЕНОВАННЫЙ
            // монстр: сперва зверь из логова карты (с видо-разновидностью), иначе
            // остаток любого разгромленного нашествия (своё существо на каждый
            // вид угрозы). Расстояние до логова роли не играет.
            LairFoe lf = pickBeastFoe(sub, 0.35, 0.45);
            bool beast = lf.valid;
            long defenders = sub.range(2,20)*100L;
            bool win = sub.chance(beast?0.6:0.78);
            int fid=-1;
            if(sub.chance(beast?0.7:0.55)){ fid=D.spawnFigure("slayer",s.dominantPeople,s.id,s.capitalSite,win&&sub.chance(beast?0.6:0.4));
                if(fid>=0){ D.figures[fid].title=win?"the Beastbane":"the Stalwart"; } }
            std::string tale;
            if(beast){ // одиночный великий зверь — без рамки «орда N сильна»
                long toll = sub.range(3,30)*100L;             // погубленные за годы налётов
                long losses = (long)(defenders*(win?0.10+sub.real()*0.18:0.25+sub.real()*0.3));
                D.evMonsterBattles++; if(win) D.evMonstersSlain+=1;
                if(fid>=0) D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") "+
                    (win?"slew ":"stood against ")+lf.phrase);
                if(win){ nudge(s.legitimacy,+3); nudge(s.stability,+1); } else { nudge(s.stability,-3); nudge(s.prosperity,-1); }
                tale="["+s.name+"] was harried by "+lf.phrase+lf.lore+"; it had taken near "+
                    std::to_string(toll)+" souls, and "+(win?"was at last slain":"yet prowls the marches still")+
                    ", for the loss of "+std::to_string(losses)+" of the realm's own.";
            } else { // классическая орда (с численностью)
                long horde = sub.range(3,40)*100L;
                long slain = win ? (long)(horde*(0.55+sub.real()*0.4)) : (long)(horde*(0.2+sub.real()*0.3));
                long losses = (long)(defenders*(win?0.08+sub.real()*0.15:0.2+sub.real()*0.3));
                D.evMonsterBattles++; D.evMonstersSlain+=slain;
                std::string foe=monsterFoe(sub);
                if(fid>=0) D.figures[fid].deeds.push_back("("+yr+", "+monthNames()[mo-1]+") "+(win?"led the rout of ":"held the line against ")+foe);
                if(win){ nudge(s.legitimacy,+2); nudge(s.stability,+1); } else { nudge(s.stability,-3); }
                tale="["+s.name+"] "+(win?"met and broke ":"was hard-pressed by ")+foe+
                    " — some "+std::to_string(horde)+" strong; "+std::to_string(slain)+" of the brutes were slain"+
                    (win?"":" though the host was not yet broken")+", at the cost of "+std::to_string(losses)+" of the realm's own.";
            }
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"war",tale,fid,s.id,mo,dy);
            D.chron.log(D.year,"battle",evStamp(mo,dy)+tale);
        }
        else if (pick==7){ // НАЙДЕНА РЕЛИКВИЯ / АРТЕФАКТ
            std::string relic=sub.pick(std::vector<std::string>{
                "an ancient crown","a singing sword","a tome of forgotten lore","a god-forged ring",
                "a shard of a fallen star","a banner of a lost empire","a chalice of the first kings"});
            D.evRelics++;
            bool cursed=darkness && sub.chance(0.35);
            if(cursed) nudge(s.stability,-2); else nudge(s.legitimacy,+2);
            std::string tale="["+s.name+"] unearthed "+relic+(cursed?", but it bore an old curse.":", a treasure of great renown.");
            int fid=D.currentRuler(s).gid; if(fid>=0) D.ambientFate(s.id,(cursed?"was troubled by ":"came into possession of ")+relic);
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"founding",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"relic",evStamp(mo,dy)+tale);
        }
        else if (pick==8){ // ОСНОВАН ВЕЛИКИЙ ПОРТ / ГОРОД
            int x,y; if(!capitalXY(s,x,y)) return;
            x=(x+sub.range(1,5))%D.map->W;
            std::string kind=sub.chance(0.5)?"great port":"new city";
            int site=D.makeSite(kind=="great port"?"port":"city",s.dominantPeople,s.id,x,y);
            D.sites[site].name=placeCore(sub,style);
            nudge(s.prosperity,+2); s.treasury+=sub.range(3,8);
            D.addRecord(site,"founding","["+s.name+"] founded "+D.sites[site].name+", a "+kind+
                " that would grow famous.",-1,s.id,mo,dy);
            D.chron.log(D.year,"founding",evStamp(mo,dy)+"["+s.name+"] founds "+D.sites[site].name+", a thriving "+kind+".");
        }
        else if (pick==9){ // ЗОЛОТАЯ ЛИХОРАДКА / БОГАТАЯ ЖИЛА
            std::string ore=sub.pick(std::vector<std::string>{"gold","silver","gemstones","mithral","rich iron"});
            nudge(s.prosperity,+2); s.treasury+=sub.range(6,16);
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"founding","A great lode of "+ore+
                " was struck in ["+s.name+"], and fortune-seekers flooded in.",-1,s.id,mo,dy);
            D.chron.log(D.year,"boom",evStamp(mo,dy)+"A "+ore+" rush enriches ["+s.name+"] as prospectors swarm the hills.");
        }
        else if (pick==10){ // ПРИРОДНОЕ БЕДСТВИЕ-ЛЕГЕНДА (с цифрами)
            // V4: вид бедствия берём из каталога событий гекса столицы (слой 13),
            // если он есть — тогда пустыня даёт бурю, побережье цунами, у вулкана
            // извержение; иначе прежний generic-список.
            std::string what=groundedDisaster(capitalHexOf(s),sub);
            if(what.empty()) what=sub.pick(std::vector<std::string>{
                "a great fire","an earthquake","a flood","a landslide","a freak storm"});
            long lost=sub.range(2,30)*100L;
            nudge(s.stability,-2); nudge(s.prosperity,-1);
            std::string tale=what+" struck ["+s.name+"]; near "+std::to_string(lost)+" souls were lost and a quarter of a city laid waste.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"cataclysm",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"disaster",evStamp(mo,dy)+tale);
        }
        else if (pick==11){ // ОСНОВАН СВЯТОЙ ОРДЕН / МОНАСТЫРЬ
            int x,y; if(!capitalXY(s,x,y)) return;
            int site=D.makeSite("temple",s.dominantPeople,s.id,x,y);
            D.sites[site].name=placeCore(sub,style);
            std::string order=sub.pick(std::vector<std::string>{
                "an order of warrior-monks","a contemplative monastery","a healing order",
                "an order of inquisitors","a hospitaller brotherhood"});
            nudge(s.legitimacy,+1); nudge(s.stability,+1);
            D.addRecord(site,"religion","["+s.name+"] founded "+order+" at "+D.sites[site].name+".",-1,s.id,mo,dy);
            D.chron.log(D.year,"order",evStamp(mo,dy)+"["+s.name+"] founds "+order+" at "+D.sites[site].name+".");
        }
        else if (pick==12){ // ЭПИДЕМИЯ ПРОХОДИТ (мягко)
            long lost=sub.range(3,40)*100L;
            nudge(s.prosperity,-2); nudge(s.stability,-1);
            std::string tale="A "+std::string(sub.pick(std::vector<std::string>{"plague","fever","sweating sickness","wasting pox"}))+
                " passed through ["+s.name+"]; perhaps "+std::to_string(lost)+" perished before it spent itself.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"cataclysm",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"plague",evStamp(mo,dy)+tale);
        }
        else if (pick==13){ // ВОССТАНИЕ ЧЕРНИ / РАБОВ
            bool slaves=s.ethos.cruelty>60;
            nudge(s.stability,-3); nudge(s.legitimacy,-1);
            std::string tale=(slaves?"A slave revolt":"A peasant uprising")+std::string(" shook ["+s.name+"]")+
                (sub.chance(0.6)?", and was put down only after hard fighting.":", and won grudging reforms from the crown.");
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"war",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"revolt",evStamp(mo,dy)+tale);
        }
        else { // ТУРНИР / БОЛЬШОЕ ПРАЗДНЕСТВО
            int fid=-1; if(sub.chance(0.5)){ fid=D.spawnFigure("warrior",s.dominantPeople,s.id,s.capitalSite,false);
                if(fid>=0) D.figures[fid].title="the Champion"; }
            nudge(s.legitimacy,+1); nudge(s.stability,+1);
            std::string tale="["+s.name+"] held a grand tournament; knights and champions came from many lands.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"founding",tale,fid,s.id,mo,dy);
            D.chron.log(D.year,"tourney",evStamp(mo,dy)+tale);
        }
    }

    // ----- РЕГИОНАЛЬНЫЕ события (держава + сосед) ----------------------
    void worldEventRegional(RNG& ev,double h,bool darkness){
        auto& D=self(); auto& living=D.livingCache;
        State& s = D.states[ living[ev.below((uint32_t)living.size())] ];
        int other=nearestNeighbor(s);
        RNG sub=ev.fork(23+s.id);
        int mo,dy; evDate(sub,mo,dy);
        std::vector<double> w = {
            /*0 fair*/      darkness?0.0:1.0,
            /*1 migration*/ 0.8,
            /*2 omen*/      darkness?1.0:0.5,
            /*3 monsterwar*/0.9 + (darkness?0.5:0.0),
            /*4 marriage*/  (other>=0)?0.6:0.0,
            /*5 flood*/     0.5 };
        size_t pick=sub.weighted(w);
        if (pick==0){ // ВЕЛИКАЯ ЯРМАРКА
            nudge(s.prosperity,+1); s.treasury+=sub.range(4,10);
            int fid=-1; if(sub.chance(0.5)){ fid=D.spawnFigure("merchant",s.dominantPeople,s.id,s.capitalSite,false);
                if(fid>=0) D.figures[fid].title="the Trade-Lord"; }
            if(other>=0){ nudge(D.states[other].prosperity,+1); D.states[other].treasury+=sub.range(2,6); }
            // V4: если у державы под боком племя (модуль карты #2) — ярмарка
            // торгует его эксклюзивом (китовый жир, бивни, мамонтовая кость).
            const Tribe* tr=nearbyTribe(s);
            std::string exotic = tr ? " Caravans bore "+tribeGoods(tr)+" from the folk of "+tr->name+"." : "";
            if(tr) { nudge(s.prosperity,+1); s.treasury+=sub.range(2,6); }
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"trade","A great fair drew merchants from many realms to ["+s.name+"]."+exotic,fid,s.id,mo,dy);
            D.chron.log(D.year,"fair",evStamp(mo,dy)+"A famous fair enriches ["+s.name+"]"+
                (other>=0?" and its neighbour ["+D.states[other].name+"]":"")+(tr?", trading for "+tribeGoods(tr):"")+".");
        }
        else if (pick==1){ // ПЕРЕСЕЛЕНИЕ / БЕЖЕНЦЫ
            // V4: источником миграции может стать соседнее племя.
            const Tribe* tr=nearbyTribe(s);
            std::string from = tr ? "the people of "+tr->name
                               : other>=0 ? "["+D.states[other].name+"]" : "the wild marches";
            nudge(s.stability, sub.chance(0.5)?+1:-2);
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"founding","A great migration came into ["+s.name+"] from "+from+".",-1,s.id,mo,dy);
            D.chron.log(D.year,"migration",evStamp(mo,dy)+"A wave of folk migrates into ["+s.name+"] from "+from+".");
        }
        else if (pick==2){ // ОМЕН В ОБЛАСТИ
            std::string omen=sub.pick(std::vector<std::string>{
                "a comet burning in the night sky","a rain of stars","a sun that rose blood-red",
                "a vision of fire over the mountains","strange lights dancing in the north","a two-headed calf born in the fields"});
            std::string read = darkness ? "and the wise named it an omen of doom" : "and the priests called it a sign of grace";
            for(int id:{s.id,other}) if(id>=0){ State& t=D.states[id]; nudge(t.stability, darkness?-1:+1);
                if(t.capitalSite>=0) D.addRecord(t.capitalSite,"cataclysm","In ["+t.name+"], men beheld "+omen+", "+read+".",-1,id,mo,dy); }
            D.chron.log(D.year,"omen",evStamp(mo,dy)+"Across the region men beheld "+omen+", "+read+".");
        }
        else if (pick==3){ // СОВМЕСТНАЯ ВОЙНА: ОРДА ИЛИ ИМЕНОВАННЫЙ МОНСТР (с цифрами)
            // Распространённее — орда; но соседние державы могут объединиться и
            // против именованного зверя из логова или остатка любого нашествия.
            LairFoe lf = pickBeastFoe(sub, 0.4, 0.5);
            bool beast = lf.valid;
            std::string foe = beast ? lf.phrase : monsterFoe(sub);
            long horde=sub.range(8,60)*100L;
            long slain=(long)(horde*(0.6+sub.real()*0.35));
            long losses=sub.range(3,25)*100L;
            D.evMonsterBattles++; D.evMonstersSlain += beast?1:slain;
            int fid=D.spawnFigure("slayer",s.dominantPeople,s.id,s.capitalSite,sub.chance(0.4));
            if(fid>=0){ D.figures[fid].title="the Hornblower";
                D.figures[fid].deeds.push_back("("+std::to_string(D.year)+", "+monthNames()[mo-1]+") rallied the realms against "+foe); }
            for(int id:{s.id,other}) if(id>=0) nudge(D.states[id].legitimacy,+1);
            std::string allies = other>=0 ? "["+s.name+"] and ["+D.states[other].name+"]" : "["+s.name+"]";
            std::string tale = beast
                ? allies+" joined arms against "+foe+lf.lore+", and for "+std::to_string(losses)+
                  " fallen warriors at last laid the beast low."
                : allies+" joined arms against "+foe+", some "+std::to_string(horde)+
                  " strong out of the wilds; "+std::to_string(slain)+" of the monsters were destroyed for "+
                  std::to_string(losses)+" of the realms' warriors.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"war",tale,fid,s.id,mo,dy);
            D.chron.log(D.year,"battle",evStamp(mo,dy)+tale);
        }
        else if (pick==4){ // КОРОЛЕВСКИЙ БРАК ДВУХ ДЕРЖАВ
            nudge(s.stability,+1); if(other>=0) nudge(D.states[other].stability,+1);
            std::string tale="A royal marriage bound the houses of ["+s.name+"] and ["+(other>=0?D.states[other].name:s.name)+"] in friendship.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"dynasty",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"marriage",evStamp(mo,dy)+tale);
        }
        else { // ВЕЛИКОЕ НАВОДНЕНИЕ В ОБЛАСТИ
            long lost=sub.range(5,40)*100L;
            for(int id:{s.id,other}) if(id>=0){ nudge(D.states[id].prosperity,-1); }
            std::string tale="A great river flood drowned the lowlands of the region; near "+std::to_string(lost)+
                " were lost and many fields ruined.";
            if(s.capitalSite>=0) D.addRecord(s.capitalSite,"cataclysm",tale,-1,s.id,mo,dy);
            D.chron.log(D.year,"disaster",evStamp(mo,dy)+tale);
        }
    }

    // ----- МИРОВЫЕ события (редкие, на весь мир) -----------------------
    void worldEventWorld(RNG& ev,double h,bool darkness){
        auto& D=self(); auto& living=D.livingCache;
        RNG sub=ev.fork(97+D.year);
        int mo,dy; evDate(sub,mo,dy);
        std::vector<double> w = {1.0, 0.7, 0.6, 0.6, 0.5};
        size_t pick=sub.weighted(w);
        if (pick==0){ // НЕБЕСНОЕ ЗНАМЕНИЕ
            std::string sign=sub.pick(std::vector<std::string>{
                "a great eclipse swallowed the sun","a new star blazed for a year and faded",
                "the moon turned the colour of blood","auroras burned over every land","three moons seemed to rise as one"});
            std::string read = (darkness||h<0.4) ? "Prophets cried that the end of days drew near."
                                                 : "Sages took it for a blessing upon the age.";
            for(int id:living){ State& s=D.states[id]; nudge(s.stability,(darkness||h<0.4)?-1:+1);
                if(s.capitalSite>=0 && sub.chance(0.5))
                    D.addRecord(s.capitalSite,"cataclysm",sign+std::string(", seen in every realm."),-1,id,mo,dy); }
            D.chron.log(D.year,"omen",evStamp(mo,dy)+"==== A SIGN IN THE HEAVENS ==== "+sign+
                ", beheld across all the world. "+read);
        }
        else if (pick==1){ // СТРАНСТВУЮЩЕЕ ЧУДО
            std::string ww=sub.pick(std::vector<std::string>{
                "a wandering sage who spoke every tongue","a white beast glimpsed in a dozen lands",
                "a ghost ship seen on every sea","a pilgrim who never aged","a child said to remember past ages"});
            int hp = D.peoples.empty()? -1 : (int)sub.below((uint32_t)D.peoples.size());
            int fid=D.spawnFigure("wanderer",hp,-1,-1,true);
            if(fid>=0){ D.figures[fid].title="the Wanderer";
                D.figures[fid].deeds.push_back("("+std::to_string(D.year)+", "+monthNames()[mo-1]+") was seen across the world as "+ww); }
            D.chron.log(D.year,"wonder",evStamp(mo,dy)+"Across the world there passed "+ww+", a wonder spoken of for generations.");
        }
        else if (pick==2){ // ВЕЛИКАЯ СТУЖА / ЩЕДРОЕ ДЕСЯТИЛЕТИЕ
            // V4: если карта несёт реальное климат-событие на этот год
            // (ice_age/volcanic_winter/grand_winter/…), берём его знак и имя;
            // иначе — прежняя эвристика (darkness/worldHealth/монетка).
            int csign; std::string cword;
            bool real=climateEra(csign,cword);
            bool harsh = real ? csign<0 : (darkness || h<0.45 || sub.chance(0.5));
            for(int id:living){ State& s=D.states[id]; nudge(s.prosperity, harsh?-1:+1); }
            std::string line = real
                ? (harsh ? "==== "+cword+" ==== "+cword+" settles over the whole world; harvests fail and the cold bites deep."
                         : "==== "+cword+" ==== "+cword+" graces the world; granaries fill and the lands grow kind.")
                : (harsh ? "==== A GREAT WINTER ==== Years of bitter cold and failing harvests grip the whole world."
                         : "==== A KIND SEASON ==== A decade of gentle weather and full granaries blesses the world.");
            // в подлинную стужу мир дольше живёт «во тьме легенд»
            if(real && harsh) D.worldDarkUntil=std::max(D.worldDarkUntil,D.year+8);
            D.chron.log(D.year,"weather",evStamp(mo,dy)+line);
        }
        else if (pick==3){ // МИРОВАЯ ЭПИДЕМИЯ (мягко, с цифрами)
            long total=0; for(int id:living){ State& s=D.states[id]; long lost=sub.range(5,50)*100L; total+=lost;
                nudge(s.prosperity,-2); nudge(s.stability,-1);
                if(s.capitalSite>=0 && sub.chance(0.4))
                    D.addRecord(s.capitalSite,"cataclysm","A great pestilence swept the world; near "+std::to_string(lost)+" were lost in this realm.",-1,id,mo,dy); }
            D.chron.log(D.year,"plague",evStamp(mo,dy)+"==== A GREAT PESTILENCE ==== A plague crossed every border; perhaps "+
                std::to_string(total)+" souls perished across the world before it passed.");
        }
        else { // ЛЕГЕНДАРНОЕ ЧУДОВИЩЕ ТЕРРОРИЗИРУЕТ МИР, ПОТОМ СРАЖЕНО (с цифрами)
            // Мировое чудовище — именованный зверь логова (с видо-разновидностью)
            // либо остаток крупного прошлого нашествия любого вида; иначе — древнее
            // безымянное чудище.
            LairFoe lf = pickBeastFoe(sub, 0.85, 0.7);
            bool lairFoe = lf.valid;
            std::string beast = lairFoe ? lf.phrase
                : sub.pick(std::vector<std::string>{
                    "a great wyrm","a roc that blotted the sun","a sea-serpent of monstrous size",
                    "a man-eating chimera","a behemoth out of legend"});
            long toll=sub.range(10,80)*100L;
            int hp = D.peoples.empty()? -1 : (int)sub.below((uint32_t)D.peoples.size());
            int slayer = living.empty()? -1 : living[sub.below((uint32_t)living.size())];
            int fid=D.spawnFigure("slayer",hp,slayer,slayer>=0?D.states[slayer].capitalSite:-1,true);
            if(fid>=0){ D.figures[fid].title="the Beastslayer";
                D.figures[fid].deeds.push_back("("+std::to_string(D.year)+", "+monthNames()[mo-1]+") slew "+beast+" that had terrorized the world"); }
            D.evMonsterBattles++; D.evMonstersSlain+=1;
            if(slayer>=0){ nudge(D.states[slayer].legitimacy,+3);
                if(D.states[slayer].capitalSite>=0)
                    D.addRecord(D.states[slayer].capitalSite,"hero",(fid>=0?D.figures[fid].name:"a hero")+
                        " slew "+beast+lf.lore+" that had slain near "+std::to_string(toll)+" across many lands.",fid,slayer,mo,dy); }
            D.chron.log(D.year,"epic",evStamp(mo,dy)+"For years "+beast+lf.lore+" ravaged the world, taking near "+
                std::to_string(toll)+" lives, until "+(fid>=0?D.figures[fid].name+" "+D.figures[fid].title:"a great hero")+
                (slayer>=0?" of ["+D.states[slayer].name+"]":"")+" slew it.");
        }
    }
#endif

};

} // namespace hist
