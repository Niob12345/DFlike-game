#pragma once
#include "hexsim.hpp"
#include "economy.hpp"          // ★ модуль экономики и торговли (средний масштаб)
#include "eras.hpp"             // ★ state-driven named ages (Creation→Gods→Myth→Heroes→Iron→dynamic)
#include "director.hpp"         // ★ R: режиссёр-рассказчик (мягкая ритмика истории)
#include <cstdio>
#include <iostream>
#include <map>
#include <set>

using namespace hist;

// Минимальный Chronicle (в реальной сборке он в main.cpp).
struct Chronicle {
    struct Entry { int year; std::string text; std::string tag; };
    std::vector<Entry> entries;
    void log(int year,const std::string& tag,const std::string& text){
        entries.push_back({year,text,tag});
    }
};

// Минимальный движок-хост: только то, что нужно HexSystems.
struct HexEngine : HexSystems<HexEngine> {
    RNG rng;
    int year = 0;
    int yearSnapshot = 0;          // для длительности правления на момент снимка
    int lastThreatEndYear = -100;  // кулдаун между мировыми угрозами
    // R: режиссёр-рассказчик. curDirective по умолчанию нейтрален (всё ×1.0, без вето),
    // поэтому при -DNO_DIRECTOR (когда decide() не вызывается) поток движка не меняется.
    Director  director;
    Directive curDirective;
    bool      directorEnabled = true;  // R: рантайм-переключатель режиссёра (галочка в демо-меню).
                                       // false => директива нейтральна (как -DNO_DIRECTOR).
    int lastMajorYear = -1000;     // год последнего «крупного события» (угроза/катастрофа)
    WorldMap* map = nullptr;
    Chronicle chron;

    std::vector<People> peoples;
    std::vector<State> states;
    std::vector<Site> sites;
    std::vector<Figure> figures;
    std::vector<Dynasty> dynasties;
    std::vector<City> cities;
    std::vector<War> wars;
    std::vector<Treaty> treaties;
    std::vector<Expedition> expeditions;
    std::vector<TradeRoute> routes;
    std::vector<Road> roads;         // инфраструктурный слой дорог (display-only)
    std::vector<Noble> nobles;       // ARIST: аристократические дома всех держав
    std::vector<Cataclysm> cataclysms;
    std::vector<CataclysmHex> cataclysmHex;
    std::vector<GlobalThreat> globalThreats;
    std::vector<ThreatHex> threatHex;
    std::vector<Kin>    kin;         // плоская таблица родства (генеалогия)
    std::vector<Annal>  annals;      // внутримировые летописи
    std::vector<Record> records;     // C1: слоистая история мест (носитель «истлевает»)
    EconomyModule<HexEngine> economy; // ★ экономика: производство/цены/потоки/кризисы
    size_t chronYearStart = 0;       // индекс лога на начало тика (для летописей)
    int worldDarkUntil = -1;         // мировой тёмный век: весь мир отброшен в дикость до этого года
    std::vector<int> hexOwner;
    std::set<uint64_t> borderAdj;   // кэш приграничных пар, строится 1 раз/тик
    std::vector<int> livingCache;   // кэш id живых государств, обновляется 1 раз/тик
    std::vector<int> mainGoodCache; // кэш главного товара по id (сброс раз/тик)
    std::vector<Phonetics> styles = cultureStyles();

    // --- religion (now live: faiths are founded, spread, fight, and die) ---
    std::vector<Religion> religions;
    // --- world eras: STATE-DRIVEN named ages (eras.hpp) ---
    // Long, Tolkien-scale ages of a divine→mortal descent, each turning gated by
    // measurable world state + a signature event. `tone` feeds the History tab.
    struct EraRec { int startYear; std::string name; std::string trigger; std::string tone; };
    std::vector<EraRec> eras;       // MACRO timeline: the strict 5 (Creation→Iron)
    // Sub-period timeline (3..5 per macro-era; Golden/Silver/Dark/Blood/…).
    struct SubEraRec { int startYear; std::string name; std::string tone; int macroIndex; };
    std::vector<SubEraRec> subEras;
    // --- M1: dynamic map over time (Block M) ---
    // One ownership frame per era boundary: a compact copy of `hexOwner` taken the
    // moment an age turns. Pure OUTPUT — it makes no RNG calls and writes nothing to
    // stdout, so stdout/JSON stay byte-identical for a given seed. int16_t is safe:
    // a state id never approaches 32767 even over a 10000-year large-map run.
    struct OwnerSnapshot { int year; bool key=false; std::vector<int16_t> owner; };
    std::vector<OwnerSnapshot> ownerSnapshots;   // era keyframes + optional regular ticks
    // M3: regular-interval political snapshots for a smooth border animation.
    // 0 = off (only era keyframes, the original behaviour). Set by the host
    // (chronicle.cpp `--map-interval`). Pure OUTPUT — capture makes no RNG calls.
    int mapSnapInterval = 0;
    EraResolver eraResolver;     // pure state machine — deterministic, no RNG
    double divinePotency = 1.0;  // descent-clock 1→0; carries the LENGTH of the primary ages
    int eraPhase = 0;            // (legacy, unused by the new resolver)
    int eraMinUntil = 0;         // (legacy, unused by the new resolver)

    HexEngine(uint64_t seed, WorldMap* m): rng(seed), director(seed), map(m) {
        hexOwner.assign(m->N(), -1);
        worldSeed = seed;
        eraResolver.setSeed(seed);
    }
    uint64_t worldSeed = 0;

    int aliveCount(){ int n=0; for(auto&s:states) if(s.ended<0)++n; return n; }
    int recentCataclysmPressure(int years){ return recentCataclysmPressureImpl(years); }

    People& peopleById(int id){ return peoples[id]; }
    Dynasty& dynById(int id){ for(auto&d:dynasties) if(d.id==id) return d; return dynasties[0]; }
    Ruler& currentRuler(State& s){ return dynById(s.royalDynastyId).members.back(); }

    int makeSite(const std::string& kind,int peopleId,int stateId,int x,int y){
        Site st; st.id=(int)sites.size(); st.kind=kind; st.x=x; st.y=y;
        st.founded=year; st.foundingPeople=peopleId;
        RNG sub=rng.fork(2000+st.id);
        int style=peopleId>=0?peoples[peopleId].styleIndex:0;
        st.name=placeCore(sub,style);
        if(stateId>=0) st.ownerHistory.push_back(stateId);
        sites.push_back(st); return st.id;
    }
    // C1: «носитель» записи (детерминированно, без RNG — для будущей механики
    // неполного знания: камень переживает века, устная память истлевает быстро).
    static const char* recordMedium(const std::string& cat,int yr){
        if(cat=="founding"||cat=="dynasty") return (yr&1)?"monument":"engraving";
        if(cat=="war")       return (yr&1)?"engraving":"stone tablet";
        if(cat=="cataclysm") return (yr&1)?"fresco":"oral lament";
        if(cat=="hero")      return (yr%3==0)?"carved bone":(yr%3==1)?"oral saga":"monument";
        if(cat=="religion")  return (yr&1)?"fresco":"sacred tablet";
        return (yr&1)?"parchment":"oral account";
    }
    // C1: оживлённый addRecord — пишет слоистую историю места (год, носитель,
    // категория, привязка к фигуре/державе). Прежние вызовы D.addRecord(...) теперь
    // действительно накапливают летопись руин/городов/полей сражений.
    void addRecord(int siteId,const std::string& category,const std::string& text,
                   int subjectFigure=-1,int subjectState=-1,int mo=-1,int dy=-1){
        Record r; r.siteId=siteId; r.year=year; r.category=category; r.text=text;
        r.subjectFigure=subjectFigure; r.subjectState=subjectState;
        r.medium=recordMedium(category,year);
        if(mo>=1 && mo<=12){ r.month=mo; r.day=(dy>=1&&dy<=30)?dy:0; }
        else {
            // calendar stamp — pure hash of the event's identity (no RNG → zero
            // effect on the simulation stream; same world byte-for-byte).
            uint64_t h = (uint64_t)year*0x9E3779B97F4A7C15ULL
                       ^ ((uint64_t)(siteId+1)<<21)
                       ^ ((uint64_t)records.size()*0x100000001B3ULL)
                       ^ (uint64_t)(text.size()*131 + (category.empty()?0:category[0]));
            dateFromHash(h, r.month, r.day);
        }
        records.push_back(std::move(r));
    }
    // «что здесь происходило» — слоистая история места, в хронологическом порядке.
    std::vector<const Record*> recordsAt(int siteId) const {
        std::vector<const Record*> out;
        if(siteId<0) return out;
        for(auto& r: records) if(r.siteId==siteId) out.push_back(&r);
        std::stable_sort(out.begin(),out.end(),
            [](const Record* a,const Record* b){ return a->year<b->year; });
        return out;
    }

    std::map<int,int> gidToFigure;   // C2: gid правителя → id его легендарной фигуры (дедуп)
    // C2: возвести правителя (узел генеалогии gid) в ранг легендарной Фигуры за
    // великое деяние. Фигура связана с Kin.gid → у героя есть семья/потомки.
    int promoteToFigure(int gid,const std::string& role,const std::string& title,const std::string& deed){
        if(gid<0||gid>=(int)kin.size()) return -1;
        int fid;
        auto it=gidToFigure.find(gid);
        if(it!=gidToFigure.end()) fid=it->second;
        else {
            Figure f; f.id=(int)figures.size(); f.gid=gid; f.name=kin[gid].name;
            f.peopleId=kin[gid].peopleId; f.birthYear=kin[gid].birthYear;
            f.deathYear=kin[gid].deathYear; f.role=role; f.title=title; f.legendary=true;
            f.allegianceState=kin[gid].reignState;
            f.valor=std::clamp((kin[gid].ambition+kin[gid].cruelty)/2,0,100);
            f.guile=kin[gid].cunning; f.wisdom=kin[gid].piety; f.ambition=kin[gid].ambition;
            figures.push_back(f); fid=f.id; gidToFigure[gid]=fid;
        }
        if(!title.empty() && figures[fid].title.empty()) figures[fid].title=title;
        figures[fid].deeds.push_back("("+std::to_string(year)+") "+deed);
        kin[gid].deeds.push_back("("+std::to_string(year)+") "+deed);
        return fid;
    }
    // C3: ambient-фиксация судьбы — крупное событие державы пишется в биографию
    // её текущего правителя (и в его Фигуру, если он уже легендарен).
    void ambientFate(int stateId,const std::string& note){
        if(stateId<0||stateId>=(int)states.size()) return;
        State& s=states[stateId]; if(s.royalDynastyId<0) return;
        int gid=currentRuler(s).gid;
        if(gid<0||gid>=(int)kin.size()) return;
        kin[gid].deeds.push_back("("+std::to_string(year)+") "+note);
        auto it=gidToFigure.find(gid);
        if(it!=gidToFigure.end()) figures[it->second].deeds.push_back("("+std::to_string(year)+") "+note);
    }
    int spawnFigure(const std::string& role,int peopleId,int stateId,int homeSite,bool legendary){
        Figure f; f.id=(int)figures.size(); f.role=role; f.peopleId=peopleId;
        f.allegianceState=stateId; f.homeSite=homeSite; f.legendary=legendary;
        f.birthYear=year-rng.range(18,40);
        f.valor=rng.range(20,99); f.guile=rng.range(5,95);
        f.wisdom=rng.range(5,95); f.ambition=rng.range(20,99);
        RNG sub=rng.fork(3000+f.id);
        int style=peopleId>=0?peoples[peopleId].styleIndex:0;
        f.name=personName(sub,style);
        f.title=figureTitle(sub,role,legendary);
        figures.push_back(f); return f.id;
    }

    // ★ Хук экономики: возвести разбогатевшего купца в историческую фигуру
    // («торговый князь»). Вызывается из EconomyModule через утиную типизацию.
    void spawnMerchantPrince(State& s, int good, double fortune){
        int fid = spawnFigure("merchant", s.dominantPeople, s.id, s.capitalSite, fortune>4500);
        if (fid<0) return;
        figures[fid].title = "the Merchant Prince";
        figures[fid].deeds.push_back("amassed a fortune in the "+
            std::string(goodName(good))+" trade, in year "+std::to_string(year));
    }

    void killState(State& s,const std::string& cause){
        if (aliveCount()<=6){ s.stability=std::max(s.stability,25.0); return; }
        closeReign(s,true);                  // последний монарх павшей державы: правление закрыто
        s.ended=year; s.endCause=cause;
        if(s.depressed || (s.peakPop>3 && s.population<0.5*s.peakPop)){
            // добили вскоре после спада (война/угроза) ≠ «не смогла восстановиться»
            if(s.slumpYear>=0 && year - s.slumpYear < 50) popFinishedOff++;
            else popCollapses++;
        }
        for(int h:s.hexes) hexOwner[h]=-1;  // земли освобождаются
        s.hexes.clear(); s.territory=0;
        s.sumFert=0.0; s.sumMineral=0.0; s.sumProd=0;   // сброс кэша сумм владения
        // города павшей державы обращаются в руины (а не висят «живыми» без хозяина).
        // Так на карте остаются только города живых держав + исторические руины.
        for(int cid:s.cityIds){ if(cid<0||cid>=(int)cities.size())continue; auto& c=cities[cid];
            if(c.razed) continue; c.razed=true; c.razedYear=year; c.population=0.1;
            if(c.siteId>=0 && c.siteId<(int)sites.size()) sites[c.siteId].kind="ruin"; }
        chron.log(year,"fall","["+s.name+"] falls. Cause: "+cause+".");
        for(auto&o:states){ if(o.ended>=0)continue;
            o.allies.erase(std::remove(o.allies.begin(),o.allies.end(),s.id),o.allies.end());
            o.enemies.erase(std::remove(o.enemies.begin(),o.enemies.end(),s.id),o.enemies.end()); }
    }

    int newDynasty(int peopleId,bool royal){
        Dynasty d; d.id=(int)dynasties.size(); d.royal=royal; d.founded=year; d.peopleId=peopleId;
        RNG sub=rng.fork(d.id*13+1); d.name="House "+clanName(sub,peoples[peopleId].styleIndex,peoples[peopleId].race);
        Ruler r; r.dynastyId=d.id; r.birthYear=year-rng.range(20,40);
        r.ambition=rng.range(5,95); r.cruelty=rng.range(5,95);
        r.piety=rng.range(5,95); r.cunning=rng.range(5,95);
        r.orthodoxy=rng.range(5,95); r.innovation=rng.range(5,95);
        r.name=personName(sub,peoples[peopleId].styleIndex); r.archetype=rulerArchetype(r);
        r.reignStart=year;
        // основатель — корневой узел генеалогии (без родителей)
        int sex=rng.chance(0.5)?0:1;
        int g=makeKin(r.name, d.id, peopleId, sex, r.birthYear, -1, -1, false);
        kin[g].ambition=r.ambition; kin[g].cruelty=r.cruelty;
        kin[g].piety=r.piety; kin[g].cunning=r.cunning;
        kin[g].orthodoxy=r.orthodoxy; kin[g].innovation=r.innovation;
        kin[g].reigned=true; kin[g].reignStart=year;
        r.gid=g;
        d.members.push_back(r);
        dynasties.push_back(d); return d.id;
    }

    // --- генеалогия: создание узлов, браки, деторождение, наследование ----
    int makeKin(const std::string& name,int dynastyId,int peopleId,int sex,int birthY,
                int father,int mother,bool consort){
        Kin k; k.gid=(int)kin.size(); k.name=name; k.dynastyId=dynastyId; k.peopleId=peopleId;
        k.sex=sex; k.birthYear=birthY; k.fatherGid=father; k.motherGid=mother; k.consort=consort;
        if(father>=0 && father<(int)kin.size()) kin[father].childGids.push_back(k.gid);
        if(mother>=0 && mother<(int)kin.size()) kin[mother].childGids.push_back(k.gid);
        kin.push_back(k); return k.gid;
    }

    // Брак монарха. С шансом — династический союз с другим домом (связь домов).
    void maybeMarry(State& s,int rulerGid){
        if(rulerGid<0||rulerGid>=(int)kin.size()) return;
        if(kin[rulerGid].spouseGid>=0) return;
        if(!rng.chance(0.85)) return;
        int spouseSex = kin[rulerGid].sex?0:1;
        bool diplomatic = rng.chance(0.5);
        int partnerDyn=-1, partnerPeople=s.dominantPeople, partnerState=-1;
        if(diplomatic){
            int pick=-1;
            for(int id:s.allies) if(id>=0&&id<(int)states.size()&&states[id].ended<0&&states[id].royalDynastyId>=0){pick=id;break;}
            if(pick<0) for(int id:s.tradePartners) if(id>=0&&id<(int)states.size()&&states[id].ended<0&&states[id].royalDynastyId>=0){pick=id;break;}
            if(pick<0){ std::vector<int> pool;
                for(int id:livingCache){ if(id==s.id)continue; if(states[id].royalDynastyId>=0) pool.push_back(id); }
                if(!pool.empty()) pick=pool[rng.below((uint32_t)pool.size())]; }
            if(pick>=0){ partnerState=pick; partnerDyn=states[pick].royalDynastyId;
                if(states[pick].dominantPeople>=0)partnerPeople=states[pick].dominantPeople; }
            else diplomatic=false;
        }
        RNG sub=rng.fork(122000+rulerGid);
        std::string sname=personName(sub,peoples[partnerPeople>=0?partnerPeople:0].styleIndex);
        int sg=makeKin(sname, diplomatic?partnerDyn:-1, partnerPeople, spouseSex, year-rng.range(16,30), -1,-1,true);
        // C4: супруг(а) приносит «свежую кровь» — черты дома-партнёра при
        // династическом браке (так чужой дом окрашивает потомство и унию корон),
        // иначе черты местной знати случайны. Нужно, чтобы у ребёнка было ДВА
        // характерных родителя, а не один.
        if(diplomatic && partnerDyn>=0 && !dynById(partnerDyn).members.empty()){
            Ruler& pr=dynById(partnerDyn).members.back();
            auto jit=[&](int v){ return std::max(5,std::min(95,v+(rng.range(0,16)-8))); };
            kin[sg].ambition=jit(pr.ambition); kin[sg].cruelty=jit(pr.cruelty);
            kin[sg].piety=jit(pr.piety);       kin[sg].cunning=jit(pr.cunning);
            kin[sg].orthodoxy=jit(pr.orthodoxy); kin[sg].innovation=jit(pr.innovation);
        } else {
            kin[sg].ambition=rng.range(5,95); kin[sg].cruelty=rng.range(5,95);
            kin[sg].piety=rng.range(5,95);    kin[sg].cunning=rng.range(5,95);
            kin[sg].orthodoxy=rng.range(5,95); kin[sg].innovation=rng.range(5,95);
        }
        kin[rulerGid].spouseGid=sg; kin[sg].spouseGid=rulerGid;
        if(diplomatic && partnerState>=0){
            std::string hb = partnerDyn>=0?dynById(partnerDyn).name:"a noble house";
            chron.log(year,"marriage","["+s.name+"] and ["+states[partnerState].name+
                "] are joined by the marriage of "+kin[rulerGid].name+" to "+sname+" of "+hb+".");
            // D5: брак скрепляет связь и порождает ВЗАИМНЫЕ наследственные претензии.
            auto addClaim=[&](State& on,int by){
                if(by!=on.id && std::find(on.marriageClaims.begin(),on.marriageClaims.end(),by)==on.marriageClaims.end())
                    on.marriageClaims.push_back(by); };
            addClaim(s,partnerState); addClaim(states[partnerState],s.id);
            trustOf(s,partnerState)=std::min(100.0,trustOf(s,partnerState)+12.0);
            trustOf(states[partnerState],s.id)=std::min(100.0,trustOf(states[partnerState],s.id)+12.0);
            bool already=std::find(s.allies.begin(),s.allies.end(),partnerState)!=s.allies.end();
            bool warm = already || trustOf(s,partnerState)>=60.0;
            if(warm && !already){               // тёплые отношения → брак скрепляет СОЮЗ (заметное событие)
                addAlly(s.id,partnerState); addAlly(partnerState,s.id);
                chron.log(year,"diplomacy","The marriage binds ["+s.name+"] and ["+
                    states[partnerState].name+"] in alliance.");
                marriageAlliances++;
            } else if(!already){                // прохладные → тихий пакт о ненападении (без спама в хронике)
                Treaty t; t.id=(int)treaties.size(); t.kind=Treaty::NonAggression;
                t.a=s.id; t.b=partnerState; t.signedYear=year; t.expiresYear=year+rng.range(20,60);
                treaties.push_back(t);
            }
        }
    }

    // Рождение наследника у женатого монарха.
    void begetChild(State& s,int parentGid){
        int spouse=kin[parentGid].spouseGid; if(spouse<0) return;
        int sex=rng.chance(0.5)?0:1;
        int father = kin[parentGid].sex==0?parentGid:spouse;
        int mother = kin[parentGid].sex==1?parentGid:spouse;
        int pid = s.dominantPeople;
        RNG sub=rng.fork(123000+parentGid*7+(int)kin.size());
        std::string nm=personName(sub,peoples[pid>=0?pid:0].styleIndex);
        int g=makeKin(nm, s.royalDynastyId, pid, sex, year, father, mother, false);
        // C4: ребёнок наследует УМЕРЕННУЮ смесь черт родителей — намёк на семейный
        // нрав, не клон (корреляция родитель↔ребёнок ~0.35): половина к среднему
        // родителей, половина к 50, плюс заметный шум. Так появляются «характерные
        // дома», но без жёсткой предопределённости.
        auto blend=[&](int va,int vb)->int{
            double mean=(va+vb)/2.0;
            double v=0.50*mean + 0.50*50.0 + (double)(rng.range(0,36)-18);
            return std::max(5,std::min(95,(int)std::lround(v)));
        };
        int amb=blend(kin[father].ambition,kin[mother].ambition);
        int cru=blend(kin[father].cruelty, kin[mother].cruelty);
        int pie=blend(kin[father].piety,   kin[mother].piety);
        int cun=blend(kin[father].cunning, kin[mother].cunning);
        int ort=blend(kin[father].orthodoxy,kin[mother].orthodoxy);
        int inv=blend(kin[father].innovation,kin[mother].innovation);
        // ПОКОЛЕНЧЕСКАЯ РЕАКЦИЯ: дитя крайнего по жестокости родителя иногда
        // отшатывается в противоположность — сын тирана, насмотревшись жестокостей,
        // вырастает справедливым (и наоборот, изнеженный двор рождает деспота).
        // Нечасто (~17%), но реалистично; заодно ещё надёжнее размыкает «петлю тирании».
        double pmCru=(kin[father].cruelty+kin[mother].cruelty)/2.0;
        if((pmCru>62||pmCru<38) && rng.chance(0.17)){
            cru=std::max(5,std::min(95,(int)std::lround(100.0-cru+(rng.range(0,20)-10))));
        }
        kin[g].ambition=amb; kin[g].cruelty=cru; kin[g].piety=pie; kin[g].cunning=cun;
        kin[g].orthodoxy=ort; kin[g].innovation=inv;
    }

    // Выбор наследника: прямой (старший живой ребёнок), затем боковая ветвь дома.
    int pickHeir(State& s,int deadGid){
        int dyn=s.royalDynastyId;
        auto adultLive=[&](int g){ return g>=0 && g<(int)kin.size() && kin[g].deathYear<0 &&
            !kin[g].reigned && !kin[g].consort && (year-kin[g].birthYear)>=14; };
        int best=-1, bb=2147483647;
        if(deadGid>=0) for(int c:kin[deadGid].childGids)
            if(adultLive(c) && kin[c].birthYear<bb){bb=kin[c].birthYear;best=c;}
        if(best>=0) return best;
        for(auto& m: dynById(dyn).members){ if(m.gid<0)continue;
            for(int c:kin[m.gid].childGids) if(adultLive(c)) return c; }
        return -1;
    }

    // Закрыть правление действующего монарха державы s (выставляет reignEnd текущему
    // году). Вызывать ПЕРЕД сменой royalDynastyId/смертью, чтобы в генеалогии и
    // летописи длина правления считалась корректно (иначе свергнутый король вечно
    // «правит now»). dies=true также проставляет deathYear (гибель державы/казнь).
    // Идемпотентно: повторный вызов в тот же год безвреден.
    void closeReign(State& s, bool dies=false){
        if(s.royalDynastyId<0) return;
        Dynasty& d=dynById(s.royalDynastyId);
        if(d.members.empty()) return;
        int g=d.members.back().gid;
        if(g<0||g>=(int)kin.size()) return;
        if(kin[g].reignEnd<0) kin[g].reignEnd=year;
        if(dies && kin[g].deathYear<0) kin[g].deathYear=year;
    }

    void enthrone(State& s,int heirGid){
        int dyn=s.royalDynastyId;
        Ruler h; h.dynastyId=dyn; h.gid=heirGid;
        h.name=kin[heirGid].name; h.birthYear=kin[heirGid].birthYear;
        h.ambition=kin[heirGid].ambition; h.cruelty=kin[heirGid].cruelty;
        h.piety=kin[heirGid].piety; h.cunning=kin[heirGid].cunning;
        h.orthodoxy=kin[heirGid].orthodoxy; h.innovation=kin[heirGid].innovation;
        h.archetype=rulerArchetype(h); h.reignStart=year;
        h.children=(int)kin[heirGid].childGids.size();
        kin[heirGid].reigned=true; kin[heirGid].reignState=s.id; kin[heirGid].reignStart=year;
        dynById(dyn).members.push_back(h);
        maybeMarry(s,heirGid);
        // D4: новая династия — «новый отсчёт»: старые обиды резко слабеют.
        for(int e : s.enemies) if(e>=0 && e<(int)states.size() && states[e].ended<0)
            trustOf(s,e)=std::min(100.0, trustOf(s,e)+15.0);
    }

    // ── Realistic (medieval-calibrated) population & army model ──────────────
    // One source of truth, used by the chronicle display AND the dark-host wars.
    // Grounded on medieval figures: a hex ≈ a province; a feudal kingdom of ~40
    // provinces ≈ a few million souls (cf. England ~1300 ≈ 4–5M), a world-spanning
    // empire ≈ tens of millions (cf. Tang China ~50–80M). Display only — never
    // written back into balance state, so it cannot change the simulation.
    double realmSouls(const State& s) const {
        // souls per hex by development stage (tribal..imperial)
        static const double densDev[5] = {1800, 9000, 38000, 110000, 300000};
        int d = s.devLevel<0?0:(s.devLevel>4?4:s.devLevel);
        double density = densDev[d] + s.govTier*30000.0;   // higher rank concentrates people
        double byLand  = (double)s.hexes.size() * density;
        double byAbstract = s.population * 1000.0;          // s.population tracked in thousands
        double pf = 0.6 + 0.4*std::min(1.5, s.prosperity/55.0);
        return std::max(byAbstract, byLand) * pf;
    }
    // Field army a realm can sustain. Medieval levy ≈ 1% in peace; an existential
    // war (a dark lord at the gates) drives total mobilization toward ~4–5%.
    long realmArmy(const State& s, bool existential) const {
        double frac = 0.008 + 0.004*s.govTier + (existential?0.030:0.0)
                    + std::min(0.015, std::max(0.0,(s.ethos.militarism-40)/100.0)*0.03);
        frac = std::max(0.005, std::min(existential?0.055:0.03, frac));
        return (long)(realmSouls(s)*frac);
    }

    void seedPeoples(){
        auto civ=civilizedRaces(); auto sav=savageRaces();
        int civCount=rng.range(5,8);     // цивилизованные народы — основатели держав
        int savCount=rng.range(2,3);     // дикие народы — вечные враги/набеги
        // FIX C: расы выбираются БЕЗ ПОВТОРОВ (пока хватает пула), чтобы мир
        // стартовал расово разнообразным, а не с 3-4 дублирующимися расами.
        // Если народов больше, чем рас в пуле, остаток берётся с повторами.
        auto drawDistinct=[&](std::vector<std::string> pool, int n){
            std::vector<std::string> out;
            for(int i=0;i<n;++i){
                if(pool.empty()) pool = (n==civCount)? civilizedRaces() : savageRaces();
                int k=(int)rng.below((uint32_t)pool.size());
                out.push_back(pool[k]); pool.erase(pool.begin()+k);
            }
            return out;
        };
        auto civPick=drawDistinct(civ, civCount);
        auto savPick=drawDistinct(sav, savCount);
        for(int i=0;i<civCount;++i){ People p; p.id=(int)peoples.size();
            p.race=civPick[i]; p.styleIndex=styleForRace(p.race);
            RNG sub=rng.fork(100+i); p.name=placeCore(sub,p.styleIndex); p.birthYear=0;
            peoples.push_back(p); }
        for(int i=0;i<savCount;++i){ People p; p.id=(int)peoples.size();
            p.race=savPick[i]; p.styleIndex=styleForRace(p.race);
            RNG sub=rng.fork(170+i); p.name=placeCore(sub,p.styleIndex); p.birthYear=0;
            peoples.push_back(p); }
    }

    // id диких народов (кэш строится лениво) — для смещения фронтирных племён.
    bool peopleSavage(int pid){ return pid>=0 && pid<(int)peoples.size() && isSavageRace(peoples[pid].race); }

    // FIX A (этногенез): ветвь существующего народа становится НОВЫМ народом —
    // та же раса, новая культура/имя. Применяется, когда колония/диаспора долго
    // живёт врозь от метрополии. Новый народ рождается в `year` (защита «<60 лет»
    // от вымирания действует), что и даёт замену естественной убыли народов.
    int divergeIntoNewPeople(State& s, const std::string& reason){
        if(s.dominantPeople<0 || s.dominantPeople>=(int)peoples.size()) return -1;
        std::string race  = peoples[s.dominantPeople].race;
        int         style = peoples[s.dominantPeople].styleIndex;
        std::string parentDem = demonym(peoples[s.dominantPeople].name);
        People np; np.id=(int)peoples.size(); np.race=race; np.styleIndex=style;
        RNG sub=rng.fork(990000u + (uint32_t)s.id*131u + (uint32_t)year);
        np.name=placeCore(sub, style); np.birthYear=year;
        peoples.push_back(np);            // ← может реаллоцировать; ссылки на peoples выше не используем
        int npid=np.id;
        s.dominantPeople=npid;
        if(std::find(s.peoples.begin(),s.peoples.end(),npid)==s.peoples.end()) s.peoples.push_back(npid);
        chron.log(year,"epic","==== A NEW PEOPLE EMERGES ==== The "+demonym(np.name)+" ("+race+
            "), once "+parentDem+", "+reason+".");
        return npid;
    }
    // Текущее число живых народов (для гейтинга этногенеза — пополнять, не плодить).
    int livePeopleCount() const { int n=0; for(auto&p:peoples) if(!p.extinct) ++n; return n; }

    // выбрать народ заданного выравнивания (с откатом на любой). Вымершие народы
    // (extinct) исключаются — их кровь не возрождается.
    int pickPeople(bool savage){
        std::vector<int> pool;
        for(int i=0;i<(int)peoples.size();++i)
            if(!peoples[i].extinct && peopleSavage(i)==savage) pool.push_back(i);
        if(pool.empty()){
            std::vector<int> any;
            for(int i=0;i<(int)peoples.size();++i) if(!peoples[i].extinct) any.push_back(i);
            if(any.empty()) return -1;
            return any[rng.below((uint32_t)any.size())];
        }
        return pool[rng.below((uint32_t)pool.size())];
    }

    int foundTribe(int peopleId){
        int home=findHomeland(9000+states.size());
        if(home<0) return -1;
        return placeTribe(peopleId, home, false);
    }

    // Племя на дикой периферии: ищет свободный хекс в горах/степи/тундре,
    // подальше от существующих столиц — источник вечных набегов.
    int foundFrontierTribe(int peopleId){
        int best=-1; double bestScore=-1;
        RNG q=rng.fork(55000+states.size());
        for(int t=0;t<60;++t){
            int i=q.below((uint32_t)map->N());
            if(map->isOcean(i)||hexOwner[i]>=0) continue;
            double meters=std::max(0.0,map->meters(i));
            int b=map->biome[i];
            bool wild = meters>900 || map->fertility[i]<0.3 ||
                        (b>=11&&b<=14) || b==19 || b==25
                        || b==35 || b==39; // горы/бедные/тундра/степь (+лесотундра 35, верещатник 39; v5.2)
            if(!wild) continue;
            // подальше от чужих столиц
            double mind=1e9;
            for(auto&s:states){ if(s.ended>=0||s.capitalCity<0)continue;
                int ch=cities[s.capitalCity].hex; double dx=(ch%map->W)-(i%map->W),dy=(ch/map->W)-(i/map->W);
                mind=std::min(mind,dx*dx+dy*dy); }
            double score=std::min(40.0,std::sqrt(mind))+q.real()*3;
            if(score>bestScore){bestScore=score;best=i;}
        }
        if(best<0) return -1;
        return placeTribe(peopleId, best, true);
    }

    int placeTribe(int peopleId, int home, bool frontier){
        State s; s.id=(int)states.size(); s.govTier=0; s.founded=year;
        s.ethos=Ethos::random(rng); s.dominantPeople=peopleId; s.peoples.push_back(peopleId);
        s.power=1.0+rng.real()*1.5; s.population=3+rng.real()*5;
        s.wealth=30; s.industry=20; s.prosperity=50;
        s.devLevel=DEV_TRIBAL;
        if(frontier){ s.ethos.militarism=std::min(100,s.ethos.militarism+20); }
        RNG csub=rng.fork(s.id*17); s.core=placeCore(csub,peoples[peopleId].styleIndex);
        s.name=genStateName(rng,s.core,0,s.ethos.theme(), peoples[peopleId].race);
        s.royalDynastyId=newDynasty(peopleId,true);
        s.homelandHex=home;
        states.push_back(s);
        int fg=dynById(states.back().royalDynastyId).members.back().gid;
        if(fg>=0) kin[fg].reignState=states.back().id;
        claimHex(s.id,home);
        foundCity(s.id,home,true);
        maybeMarry(states.back(), fg);
        chron.log(year,"found","["+states.back().name+"] arises as a "+
                  std::string(frontier?"wild tribe":"tribe")+" of "+
                  demonym(peoples[peopleId].name)+" ("+peoples[peopleId].race+").");
        return s.id;
    }

    static std::string demonym(const std::string& core){
        if(core.empty())return core; char l=(char)std::tolower((unsigned char)core.back());
        if(l=='a'||l=='e'||l=='i'||l=='o'||l=='u')return core+"n"; return core+"i";
    }

    // Преемственность с генеалогией: монархи женятся, рождают наследников,
    // умирают; трон переходит прямому наследнику, затем боковой ветви дома, и
    // лишь при угасании линии — новой династии.
    void succession(){
        for(auto&s:states){ if(s.ended>=0)continue;
            Dynasty&d=dynById(s.royalDynastyId);
            Ruler&r=d.members.back();
            int rg=r.gid, birthY=r.birthYear; std::string deadName=r.name;
            int dyn=s.royalDynastyId;
            // C3: каждые ~30 лет долгого правления летопись отмечает состояние державы
            if(rg>=0 && r.reignStart>=0){ int rl=year-r.reignStart;
                if(rl>0 && rl%20==0){
                    std::string cond = s.prosperity>62? "the realm flourished in peace and plenty"
                        : s.prosperity<32? "the realm endured famine and want"
                        : (s.darkAgeUntil>=0&&year<s.darkAgeUntil)? "the realm lay under a shadow"
                        : "the realm held its course";
                    ambientFate(s.id, "by the "+std::to_string(rl)+"th year of their reign, "+cond);
                } }
            // брак и деторождение
            if(rg>=0 && kin[rg].spouseGid<0 && rng.chance(0.05)) maybeMarry(s,rg);
            if(rg>=0 && kin[rg].spouseGid>=0 && (int)kin[rg].childGids.size()<6 && rng.chance(0.06))
                begetChild(s,rg);
            int age=year-birthY;
            double deathP = age>70?0.12 : age>55?0.05 : age>40?0.02 : 0.008;
            if(s.stability<25) deathP+=0.02;
            if(!rng.chance(deathP)) continue;
            // монарх умирает
            if(rg>=0){ kin[rg].deathYear=year; } closeReign(s,true);
            // УЗУРПАЦИЯ: слабый, нелегитимный престол могут перехватить — даже при
            // наличии наследников. Стабильные легитимные державы хранят свой дом.
            double usurpP=0;
            if(s.legitimacy<45) usurpP+=0.02;
            if(s.stability<35)  usurpP+=0.03;
            if(s.prosperity<30) usurpP+=0.01;
            if(rg>=0 && kin[rg].cruelty>65) usurpP+=0.03;        // тирана свергают охотнее
            // ARIST: нелояльная знать ждёт смерти короля — на престолонаследии
            // запуганные при жизне тирана магнаты конвертируют обиду в переворот.
            if(s.nobleLoyaltyAvg<40) usurpP += (40.0-s.nobleLoyaltyAvg)/40.0 * 0.07;
            usurpP *= (1.0 - (rg>=0?kin[rg].cunning:50)/250.0);  // хитрый дом держится
            usurpP = std::min(0.12, usurpP);
            if(usurpP>0 && rng.chance(usurpP)){
                int dyn0=s.royalDynastyId;
                int nd=newDynasty(s.dominantPeople>=0?s.dominantPeople:0,true);
                int fg=dynById(nd).members.back().gid; if(fg>=0) kin[fg].reignState=s.id;
                std::string oldHouse=dynById(dyn0).name, newHouse=dynById(nd).name;
                s.royalDynastyId=nd; s.legitimacy=std::max(0.0,s.legitimacy-20);
                s.stability=std::max(0.0,s.stability-12);
                maybeMarry(s,fg);
                chron.log(year,"succession","["+s.name+"]: amid weakness, "+newHouse+
                    " usurps the throne from "+oldHouse+" upon the death of "+deadName+".");
                continue;
            }
            int heir=pickHeir(s,rg);
            if(heir>=0){
                bool direct = rg>=0 && std::find(kin[rg].childGids.begin(),kin[rg].childGids.end(),heir)
                                       !=kin[rg].childGids.end();
                std::string rel = rg>=0?kinRelation(kin,heir,rg):"";
                std::string house=dynById(dyn).name;
                enthrone(s,heir);
                if(direct){
                    chron.log(year,"succ","["+s.name+"]: "+deadName+" dies; the crown passes to "+
                        kin[heir].name+", "+(rel.empty()?"heir":rel)+" of "+house+".");
                } else {
                    s.legitimacy=std::max(0.0,s.legitimacy-10); s.stability=std::max(0.0,s.stability-6);
                    chron.log(year,"succession","["+s.name+"]: with "+deadName+" dead without direct heir, "+
                        "the throne passes to "+kin[heir].name+", "+(rel.empty()?"kin":rel)+
                        " of the late king, keeping "+house+" on the throne.");
                }
            } else {
                // D5: иностранный дом с брачной претензией может наследовать угасший трон.
                // Редкое, заметное событие: лишь у существенной державы (hexes>=4),
                // престол наследует СИЛЬНЕЙШИЙ из претендентов и только иногда.
                int claimant=-1;
                if(s.hexes.size()>=4 && rng.chance(0.10)){
                    double bestP=15.0;                         // порог веса претендента
                    for(int c : s.marriageClaims){
                        if(c<0||c>=(int)states.size()||states[c].ended>=0||c==(int)s.id) continue;
                        if(states[c].royalDynastyId<0) continue;
                        if(states[c].power>bestP){ bestP=states[c].power; claimant=c; }
                    }
                }
                std::string oldHouse=dynById(dyn).name;
                if(claimant>=0){
                    State& cl=states[claimant];
                    bool peaceful = std::find(s.allies.begin(),s.allies.end(),claimant)!=s.allies.end()
                                    || trustOf(s,claimant)>=55.0;
                    if(peaceful){
                        // СОЮЗ КОРОН: дом претендента (из его народа) восходит на трон s
                        int np = cl.dominantPeople>=0?cl.dominantPeople:(s.dominantPeople>=0?s.dominantPeople:0);
                        int nd=newDynasty(np,true);
                        int fg=dynById(nd).members.back().gid; if(fg>=0) kin[fg].reignState=s.id;
                        s.royalDynastyId=nd; s.legitimacy=std::max(0.0,s.legitimacy-8);
                        if(np>=0 && std::find(s.peoples.begin(),s.peoples.end(),np)==s.peoples.end()) s.peoples.push_back(np);
                        if(std::find(s.allies.begin(),s.allies.end(),claimant)==s.allies.end()) signTreaty(s.id,claimant,Treaty::Alliance);
                        trustOf(s,claimant)=std::min(100.0,trustOf(s,claimant)+25);
                        trustOf(cl,s.id)=std::min(100.0,trustOf(cl,s.id)+25);
                        maybeMarry(s,fg); successionUnions++;
                        chron.log(year,"succession","The line of "+oldHouse+" ends with "+deadName+
                            "; by marriage-right the crown of ["+s.name+"] passes to the house of ["+cl.name+
                            "] — a union of crowns.");
                    } else {
                        // ВОЙНА ЗА НАСЛЕДСТВО: местный дом захватывает трон, претендент прессует претензию
                        int nd=newDynasty(s.dominantPeople>=0?s.dominantPeople:0,true);
                        int fg=dynById(nd).members.back().gid; if(fg>=0) kin[fg].reignState=s.id;
                        s.royalDynastyId=nd; s.legitimacy=std::max(0.0,s.legitimacy-25); s.stability=std::max(0.0,s.stability-15);
                        maybeMarry(s,fg);
                        chron.log(year,"succession","The line of "+oldHouse+" ends with "+deadName+
                            "; a local house seizes ["+s.name+"], but ["+cl.name+"] presses a marriage-claim to the throne.");
                        if(findWarBetween(claimant,(int)s.id)<0){ declareWar(claimant,(int)s.id,"reclaim",-1); successionWars++; }
                    }
                } else {
                    int nd=newDynasty(s.dominantPeople>=0?s.dominantPeople:0,true);
                    int fg=dynById(nd).members.back().gid;
                    if(fg>=0){ kin[fg].reignState=s.id; }
                    std::string newHouse=dynById(nd).name;
                    s.royalDynastyId=nd; s.legitimacy=std::max(0.0,s.legitimacy-25);
                    s.stability=std::max(0.0,s.stability-15);
                    maybeMarry(s,fg);
                    chron.log(year,"succession","The line of "+oldHouse+" ends with "+deadName+
                        "; "+newHouse+" seizes the throne of ["+s.name+"].");
                }
            }
        }
    }

    // экономика — упрощённо, но читает террейн (плодородие+минералы владеемых хексов)
    // Статичная экономическая ценность хекса (плодородие + минералы) —
    // террейн не меняется, поэтому считаем ОДИН раз и кэшируем.
    std::vector<float> hexEconCache;   // mineral value по hex idx
    std::vector<int8_t> hexGoodCache;  // hexGood() по hex idx (чистая ф-я террейна → кэш)
    // аудит освоения суровых земель за всю историю (мирная экспансия)
    long harshClaimsDev=0, harshClaimsTribe=0, harshRichN=0; double harshRichClaims=0;
    // устойчивость держав: восстановления после спада (война/голод) и гибель в упадке
    long popRecoveries=0, popCollapses=0, popFinishedOff=0;
    long tributePaid=0, vassalLevies=0, vassalRevolts=0, vassalsFreed=0; // D2 diagnostics
    long grudgesHealed=0;  // D4 diagnostic: enmities that cooled to reconciliation
    long marriageAlliances=0, successionUnions=0, successionWars=0; // D5 diagnostics
    double warDeaths=0;    // E2 diagnostic: cumulative battle casualties (population lost)
    long slumpByBlood=0, slumpByLand=0; // E3: slumps caused by losing people vs losing land
    long tollsCollected=0;   // T2: number of (route×transit-state) toll payments made
    double tollRevenue=0;    // T2: cumulative wealth skimmed by transit states
    long tradeNodeWars=0;    // T2: wars declared over control of a toll-rich trade node
    long nobleRevolts=0;     // ARIST: дворянские мятежи/перевороты
    long nobleHousesEver=0;  // ARIST: всего возникших дворянских домов
    // Z3 (зоны влияния): мировые угрозы рождаются только там, где есть цивилизация.
    long threatsSuppressedNoCiv=0; // эскалаций в мировую угрозу, отменённых из-за безлюдной глуши
    long threatsEscalated=0;       // эскалаций, реально состоявшихся (для A/B-замера доли)
    // Армии мировых угроз (тёмное воинство): суммарные числа за историю (показ).
    long darkHostRaised=0;     // всего тварей/солдат поднято под знамёна тьмы
    long darkHostSlain=0;      // всего перебито коалициями
    long darkGeneralsSlain=0;  // именованных лейтенантов угроз сражено
    // Блок K — модель урона/последствий/восстановления катастроф (показ/диагностика).
    long disasterDeaths=0;     // людей погибло в катастрофах/угрозах (абс., чел.)
    long refugeesMoved=0;      // беженцев переселилось к соседям (чел.)
    long landsScorched=0;      // случаев выжигания земель (падение ёмкости)
    long citiesScorched=0;     // городов обращено в руины катастрофой
    long ruinsResettled=0;     // руин заново заселено при восстановлении
    long tribalResourceClaims=0;   // Z1: захваты ценных суровых гексов племенами (промыслы/жилы)
    // Z2 (зоны влияния): стратегические гексы торговых путей.
    std::vector<float> tradeCorridorCache; // суммарный объём торговли через гекс (коридор)
    long strategicCorridorClaims=0;        // суровые гексы, взятые ради контроля над путём
    // Блок V — модуль случайных событий (диагностика по масштабу).
    long worldEventsLocal=0, worldEventsRegional=0, worldEventsWorld=0;
    long worldEventsTotal=0;               // всего сработавших событий за историю
    // Блок V — расширенные категории (диагностика/итоговая сводка).
    long evIslandsFound=0;                 // открытия островов/новых земель
    long evMonsterBattles=0;               // битвы с гоблинами/чудовищами в событиях
    long evMonstersSlain=0;                // чудовищ перебито в событиях (показ)
    long evProphets=0, evWonders=0, evRelics=0; // пророки/чудеса света/реликвии
    void buildTradeCorridorCache(){
        if((int)tradeCorridorCache.size()!=map->N()) tradeCorridorCache.assign(map->N(),0.f);
        else std::fill(tradeCorridorCache.begin(),tradeCorridorCache.end(),0.f);
        for(auto&r:routes){ if(!r.active) continue;
            for(int h:r.path){ if(h>=0&&h<map->N()) tradeCorridorCache[h]+=(float)r.volume; } }
    }
    int landCount=-1;                  // суша всего (для масштаба целей экспансии)
    void buildHexEconCache(){
        hexEconCache.assign(map->N(), 0.f);
        hexGoodCache.assign(map->N(), (int8_t)0);
        int lc=0;
        for(int i=0;i<map->N();++i){
            hexGoodCache[i]=(int8_t)hexGood(map->masterSeed,*map,i);
            if(map->isOcean(i))continue;
            ++lc;
            hexEconCache[i]=(float)mineralsAtHex(map->masterSeed,*map,i).value; }
        landCount=lc;
    }
    // hexGood с кэшем (чистая функция террейна; строит кэш при первом обращении)
    int hexGoodCached(int i){
        if(hexGoodCache.empty()) buildHexEconCache();
        return (i>=0 && i<(int)hexGoodCache.size()) ? (int)hexGoodCache[i] : 0;
    }
    void economyTick(){
        if(hexEconCache.empty()) buildHexEconCache();
        for(auto&s:states){ if(s.ended>=0)continue;
            // суммы владения берутся из инкрементального кэша (без прохода по площади)
            if(hexEconCache.empty()) buildHexEconCache();
            double fert=s.sumFert, mineral=s.sumMineral; int prodHex=s.sumProd;
            // ЁМКОСТЬ — только с пригодных земель. Суровые гексы (лёд/пустыня/пики)
            // входят в державу как территория, но людей не кормят (как Сибирь/Сахара).
            // K2: выжженные/заражённые земли временно срезают ёмкость; K3: земля
            // залечивается за десятилетия (чисто, без RNG → база с -DNO_ABSOLUTE_DAMAGE
            // не задета, т.к. landScorched там всегда 0).
            double cap = (8.0*fert + 3.0*prodHex) * (1.0 - std::min(0.8, s.landScorched));
            if (s.landScorched>0.0){ s.landScorched *= 0.975; if(s.landScorched<0.01) s.landScorched=0.0; }
            bool darkAge = (s.darkAgeUntil>=0 && year<s.darkAgeUntil) ||
                           (worldDarkUntil>=0 && year<worldDarkUntil);
            // E3(a): доиндустриальный рост — потолок ~1%/год (раньше до 2%).
            double growth = s.prosperity>55?0.011:s.prosperity<30?0.003:0.007;
            if (darkAge) growth*=0.3;   // тёмный век: рост подавлен
            else if (s.depressed) growth*=1.9;  // послевоенный отскок: пустует земля — отстраиваются быстрее
            growth *= curDirective.recovery;     // R: режиссёрский relief-beat (×1.0 по умолчанию)
            s.population += s.population*growth*(1.0 - s.population/std::max(1.0,cap));
            if(s.population<1)s.population=1;
            // УСТОЙЧИВОСТЬ: пик населения, провал (<50% пика) и восстановление (>80% пика)
            if(s.population>s.peakPop){ s.peakPop=s.population; s.warCasAtPeak=s.warCas; }
            if((int)s.hexes.size()>s.peakTerritory) s.peakTerritory=(int)s.hexes.size();
            if(s.peakPop>3){
                if(!s.depressed && s.population < 0.5*s.peakPop){ s.depressed=true; s.slumpYear=year;
                    // E3(c): чем вызван провал — выбитым населением или потерянной землёй?
                    double bled = (s.warCas - s.warCasAtPeak)/std::max(1.0,s.peakPop);
                    double land = 1.0 - (double)s.hexes.size()/std::max(1,s.peakTerritory);
                    if(bled>=land) slumpByBlood++; else slumpByLand++;
                    ambientFate(s.id, bled>=land ? "ruled as the realm was bled white by war"
                                                 : "ruled as the realm was stripped of its lands"); }
                else if(s.depressed && s.population > 0.8*s.peakPop){ s.depressed=false; s.slumpYear=-1; popRecoveries++;
                    ambientFate(s.id,"presided over the realm's recovery and resurgence"); }
            }
            s.wealth += 0.1*mineral + 0.02*fert*10 - (s.stability<35?0.8:0);
            s.wealth=std::max(0.0,std::min(200.0,s.wealth));
            s.industry += (20+s.ethos.order*0.3 - s.industry)*0.03;
            s.prosperity += ((30+std::min(45.0,s.wealth/std::max(1.0,s.population)*8))-s.prosperity)*0.08;
            s.prosperity=std::max(0.0,std::min(100.0,s.prosperity));
            // ЛИЧНОСТЬ ПРАВИТЕЛЯ влияет на судьбу державы (как в реальной истории:
            // тиран/бездарь оставляет упадок и смуту; мудрый и умелый — восстанавливает).
            // Канал широкий: задаёт дрейф stability/legitimacy/prosperity, а уже через
            // них — восстания (maybeRebellion), узурпации и падения. Так плохой король
            // готовит смуту, а талантливый (часто из НОВОГО дома) её прекращает.
            double rStab=0, rLegit=0, rPros=0;
            if(s.royalDynastyId>=0){ Ruler& rl=currentRuler(s);
                double admin   = (rl.cunning-50)/50.0;            // управленческая хватка -1..1
                double tyranny = std::max(0,rl.cruelty-55)/45.0;  // жестокость сверх меры 0..1
                double zeal    = (rl.piety-50)/50.0;              // благочестие -1..1
                double overreach=std::max(0,rl.ambition-75)/25.0; // чрезмерные амбиции 0..1
                rStab  = admin*0.30 - tyranny*0.90 - overreach*0.25;
                rLegit = -tyranny*1.10 + std::max(0.0,zeal)*0.08 + admin*0.10; // тиран теряет легитимность (база +0.4)
                rPros  = admin*0.15 - tyranny*0.45;
            }
            s.stability += (s.ethos.order-50)*0.04 + (s.prosperity-50)*0.03 + rStab;
            s.stability=std::max(0.0,std::min(100.0,s.stability));
            s.legitimacy=std::max(0.0,std::min(100.0,s.legitimacy+0.4+rLegit));
            s.prosperity=std::max(0.0,std::min(100.0,s.prosperity+rPros));
            double eco=s.population*0.6+s.industry*0.5 + prodHex*1.2 + s.hexes.size()*0.3;
            s.power += (eco*0.12 - s.power)*0.05; if(s.power<0.5)s.power=0.5;
            s.territory=(int)s.hexes.size();
            // D2: данник платит дань сюзерену (доля богатства); централизованный
            // сюзерен берёт больше. Дань давит процветание/стабильность данника.
            if (s.overlord>=0 && s.overlord<(int)states.size() && states[s.overlord].ended<0){
                State& lord=states[s.overlord];
                double k = 0.05 + 0.05*(lord.ethos.order/100.0);   // 0.05..0.10
                double tribute = k * s.wealth;
                s.wealth = std::max(0.0, s.wealth - tribute);
                lord.wealth = std::min(200.0, lord.wealth + tribute*0.8);
                s.prosperity = std::max(0.0, s.prosperity - 0.15);
                s.stability  = std::max(0.0, s.stability  - 0.05);
                tributePaid++;
            }
        }
    }

    // Восстание: в большой нестабильной мультиэтничной державе угнетённый народ
    // может сбросить правящую расу. Доминирующая раса империи меняется (ящеролюдов
    // могут сменить люди — или орочье восстание обратит державу во зло).
    void maybeRebellion(){
        for(auto&s:states){ if(s.ended>=0)continue;
            // личность правителя: жестокий/бездарный провоцирует мятежи даже в менее
            // расшатанной державе и чаще; справедливый и умелый — реже.
            double thresh=38, mult=1.0;
            if(s.royalDynastyId>=0){ Ruler& rl=currentRuler(s);
                if(rl.cruelty>65){ thresh+=10; mult+=1.2; }       // тиран: бунтуют и при stability~48
                if(rl.cunning<35){ thresh+=5;  mult+=0.6; }       // бездарь: смута расползается
                if(rl.cruelty<40 && rl.cunning>60){ thresh-=6; mult*=0.6; } // мудрый держит крепче
            }
            if(s.peoples.size()<2 || s.stability>thresh || s.hexes.size()<10) continue;
            if(!rng.chance(0.012*mult)) continue;
            std::vector<int> others;
            for(int p:s.peoples) if(p!=s.dominantPeople && p>=0 && p<(int)peoples.size()) others.push_back(p);
            if(others.empty()) continue;
            int np=others[rng.below((uint32_t)others.size())];
            std::string oldR=peoples[s.dominantPeople].race, newR=peoples[np].race;
            s.dominantPeople=np;
            s.stability=std::max(15.0,s.stability-5);
            s.legitimacy=std::max(0.0,s.legitimacy-15);
            closeReign(s);                       // свергнутый дом: правление закрыто
            s.royalDynastyId=newDynasty(np,true);
            int fg=dynById(s.royalDynastyId).members.back().gid; if(fg>=0) kin[fg].reignState=s.id;
            maybeMarry(s,fg);
            std::string note = (oldR==newR)? "a palace coup topples the old dynasty"
                : "a "+newR+" uprising overthrows the "+oldR+" ruling class; it becomes a "+newR+"-led realm";
            chron.log(year,"succession","[\""+s.name+"\"]: "+note+".");
        }
    }

    // ===================================================================
    // ARIST: АРИСТОКРАТИЯ И СОСЛОВНОСТЬ
    // Осёдлая держава порождает дворянские дома, держащие уделы. Их верность
    // дышит вместе с державой: справедливый удачливый правитель растит преданную
    // знать; тиран с дурным управлением и войнами — запуганную, но нелояльную,
    // что ждёт смерти короля, чтобы низвергнуть трон. Не отдельные государства —
    // рычаг внутренней смуты: слабо давит на стабильность и питает узурпации.
    // ===================================================================
    void spawnNobles(State& s){
        int want = std::max(2, std::min(6, (int)s.hexes.size()/14));
        int have = (int)s.nobleIds.size();
        int pid = s.dominantPeople>=0?s.dominantPeople:0;
        if(pid<0||pid>=(int)peoples.size()) return;
        while(have<want){
            Noble n; n.id=(int)nobles.size(); n.stateId=s.id; n.peopleId=pid;
            RNG sub=rng.fork(77000+n.id);
            n.house="House "+clanName(sub,peoples[pid].styleIndex,peoples[pid].race);
            n.seatHex = s.hexes.empty()? -1 : s.hexes[rng.below((uint32_t)s.hexes.size())];
            n.loyalty = 45 + rng.range(0,30);
            n.fear    = 20 + rng.range(0,25);
            n.clout   = 0.7 + rng.real()*0.6;
            n.foundedYear=year;
            nobles.push_back(n); s.nobleIds.push_back(n.id);
            nobleHousesEver++; have++;
        }
    }
    void updateAristocracy(){
        for(int sid : livingCache){
            State& s=states[sid];
            if(s.devLevel<DEV_SETTLED || s.hexes.size()<10){ s.nobleUnrest=0; s.nobleLoyaltyAvg=60; continue; }
            spawnNobles(s);
            if(s.nobleIds.empty()){ s.nobleUnrest=0; continue; }
            double cruelty=50,cunning=50,ambition=50;
            if(s.royalDynastyId>=0){ Ruler& rl=currentRuler(s);
                cruelty=rl.cruelty; cunning=rl.cunning; ambition=rl.ambition; }
            double tyranny  = std::max(0.0,cruelty-55)/45.0;   // 0..1
            double admin    = (cunning-50)/50.0;               // -1..1
            double overreach= std::max(0.0,ambition-75)/25.0;  // 0..1
            int warN=0; for(auto&w:wars) if(w.active && (w.attacker==(int)s.id||w.defender==(int)s.id)) warN++;
            double warStrain=std::min(1.0,warN*0.5);
            double loySum=0, fearSum=0, n=0;
            for(int nid : s.nobleIds){ Noble& nb=nobles[nid];
                double dLoy=0;
                dLoy += (s.prosperity-50)*0.012;
                dLoy += (s.legitimacy-50)*0.010;
                dLoy += admin*0.18;
                dLoy -= tyranny*0.40;
                dLoy -= warStrain*0.15;
                dLoy -= overreach*0.10;
                dLoy += (s.ethos.order-50)*0.004;
                dLoy += (rng.real()-0.5)*0.10;
                nb.loyalty=std::max(0.0,std::min(100.0, nb.loyalty+dLoy));
                nb.fear   =std::max(0.0,std::min(100.0, nb.fear + tyranny*0.45 - 0.12 - admin*0.05));
                loySum+=nb.loyalty; fearSum+=nb.fear; n++;
            }
            double avgLoy = n? loySum/n : 60;
            double avgFear= n? fearSum/n : 30;
            s.nobleLoyaltyAvg=avgLoy;
            double disloyal=std::max(0.0,(60.0-avgLoy)/60.0);   // 0..1
            double unsup   =std::max(0.0,1.0-avgFear/70.0);     // страх держит → меньше открытого бунта
            s.nobleUnrest  =std::min(1.0,disloyal*unsup);
            // слабое влияние на стабильность (баланс не ломаем)
            s.stability=std::max(0.0, s.stability - s.nobleUnrest*0.06);
            // ОТКРЫТЫЙ МЯТЕЖ: только когда верность на дне И страх уже не держит.
            // Использует существующую механику смены дома (новый дом со случайными
            // чертами — без отдельной фрагментации территории).
            if(avgLoy<22 && avgFear<45 && s.hexes.size()>=12 && rng.chance(0.010+s.nobleUnrest*0.02)){
                std::string oldHouse = s.royalDynastyId>=0?dynById(s.royalDynastyId).name:"the old house";
                closeReign(s);                   // низвергнутый дом: правление закрыто
                int nd=newDynasty(s.dominantPeople>=0?s.dominantPeople:0,true);
                int fg=dynById(nd).members.back().gid; if(fg>=0) kin[fg].reignState=s.id;
                std::string newHouse=dynById(nd).name;
                s.royalDynastyId=nd;
                s.legitimacy=std::max(0.0,s.legitimacy-18);
                s.stability =std::max(0.0,s.stability-15);
                for(int nid:s.nobleIds){ nobles[nid].loyalty=std::min(100.0,nobles[nid].loyalty+35);
                                         nobles[nid].fear=std::max(0.0,nobles[nid].fear-10); }
                maybeMarry(s,fg); nobleRevolts++;
                chron.log(year,"succession","[\""+s.name+"\"]: the great magnates rise in revolt; "+
                    newHouse+" casts down "+oldHouse+" and seizes the throne.");
            }
        }
    }

    std::string godsBlurb(const Religion& r){
        std::string s;
        for(size_t i=0;i<r.pantheon.size() && i<3;++i){ if(i) s+=i+1==r.pantheon.size()?" and ":", ";
            s+=r.pantheon[i].name; if(!r.pantheon[i].domains.empty()) s+=" ("+r.pantheon[i].domains[0]+")"; }
        return s;
    }
    int foundReligion(State& s){
        int pid = s.dominantPeople>=0?s.dominantPeople:0;
        int style = peoples[pid].styleIndex;
        RNG sub = rng.fork(444000 + (uint64_t)s.id*131 + year);
        Religion r; r.id=(int)religions.size(); r.birthYear=year;
        r.monotheist = sub.chance(0.35);
        int gods = r.monotheist?1:sub.range(2,5), darkCount=0;
        for(int i=0;i<gods;++i){ God g=genGod(sub, style, peoples[pid].race);
            for(auto&d:g.domains) if(isDarkDomain(d)) ++darkCount;
            r.pantheon.push_back(g); }
        r.name = r.monotheist ? ("the Church of "+r.pantheon[0].name)
                              : ("the Faith of "+godName(sub,style));
        r.zeal = std::clamp(s.ethos.piety + sub.range(-15,25), 0, 100);
        r.evil = (darkCount >= (r.monotheist?1:(gods+1)/2)) || (s.ethos.cruelty>78 && sub.chance(0.5));
        s.religionId = r.id;
        religions.push_back(r);
        chron.log(year,"religion","[\""+s.name+"\"] gives rise to "+r.name+
            (r.evil?" — a dark and zealous creed":"")+", worshipping "+godsBlurb(r)+".");
        return r.id;
    }
    void updateReligion(){
        // 1) ОСНОВАНИЕ: благочестивая, оседлая, устойчивая держава может явить новую веру.
        for(auto&s:states){ if(s.ended>=0||s.religionId>=0) continue;
            if(s.devLevel<DEV_SETTLED || s.ethos.piety<55 || s.stability<35) continue;
            double p = 0.004 + (s.ethos.piety-55)*0.0003 + (s.ethos.piety>80?0.010:0);
            if(rng.chance(p)) foundReligion(s);
        }
        // 1b) РАСКОЛ (схизма): крупная, фанатичная, но нестабильная держава может
        //    отколоться в новую ересь/секту — так рождаются соперничающие веры рядом,
        //    и на их стыке вспыхивают войны веры даже в прежде единоверном мире.
        for(auto&s:states){ if(s.ended>=0||s.religionId<0) continue;
            if(s.hexes.size()<15 || s.stability>50) continue;
            bool zeal = s.ethos.piety>58 ||
                (s.religionId<(int)religions.size() && religions[s.religionId].zeal>60);
            if(!zeal) continue;
            if(rng.chance(0.0015)){
                std::string parent = religions[s.religionId].name;
                foundReligion(s);   // s.religionId переустанавливается на новую веру
                religions.back().zeal = std::min(100, religions.back().zeal+15); // секты ревностнее
                chron.log(year,"religion","A schism! [\""+s.name+"\"] breaks from "+parent+
                    ", proclaiming "+religions.back().name+" — a rival creed is born.");
            }
        }
        //    тем легче, чем выше рвение, при союзе/торговле/общем народе. Но укоренённую
        //    чужую веру и ксенофобов обратить трудно — так на карте держатся отдельные
        //    религиозные блоки, и на их стыках вспыхивают войны веры.
        if(rng.chance(0.5)){
            for(uint64_t key: borderAdj){
                int a=(int)(key>>32), b=(int)(key&0xffffffff);
                if(a>=(int)states.size()||b>=(int)states.size())continue;
                if(states[a].ended>=0||states[b].ended>=0)continue;
                for(int pass=0;pass<2;++pass){
                    State&src=pass==0?states[a]:states[b];
                    State&dst=pass==0?states[b]:states[a];
                    if(src.religionId<0 || dst.religionId==src.religionId) continue;
                    if(stateSavage(src)!=stateSavage(dst)) continue; // добро и зло не делятся верой мирно
                    Religion&rel=religions[src.religionId];
                    double base=0.008 + rel.zeal*0.0008;
                    if(dst.religionId>=0) base*=0.12;                // укоренённую веру сменить очень трудно
                    base*=(0.5+dst.ethos.piety*0.01);
                    base*=std::clamp(1.0-(dst.ethos.xenophobia-50)*0.01,0.2,1.5); // ксенофобы не принимают чужого бога
                    if(std::find(src.allies.begin(),src.allies.end(),dst.id)!=src.allies.end()) base*=1.8;
                    if(std::find(src.tradePartners.begin(),src.tradePartners.end(),dst.id)!=src.tradePartners.end()) base*=1.4;
                    if(rng.chance(std::min(0.12,base))){
                        int old=dst.religionId; dst.religionId=src.religionId;
                        bool viaAlly=std::find(src.allies.begin(),src.allies.end(),dst.id)!=src.allies.end();
                        if(old<0) chron.log(year,"religion","[\""+dst.name+"\"] embraces "+rel.name+
                            ", carried by "+std::string(viaAlly?"alliance":"its neighbours")+".");
                        else chron.log(year,"religion","[\""+dst.name+"\"] forsakes "+religions[old].name+
                            " for "+rel.name+".");
                    }
                }
            }
        }
        // 3) ПЕРЕСЧЁТ ПОСЛЕДОВАТЕЛЕЙ + ЗАБЫТЫЕ ВЕРЫ
        for(auto&r:religions) r.followerStates=0;
        for(auto&s:states) if(s.ended<0 && s.religionId>=0 && s.religionId<(int)religions.size())
            religions[s.religionId].followerStates++;
        for(auto&r:religions){ if(r.deathYear>=0) continue;
            if(r.followerStates==0){
                if(r.forgottenYear<0) r.forgottenYear=year;
                else if(year-r.forgottenYear>120){ r.deathYear=year;
                    chron.log(year,"religion",r.name+" fades from the world — its last faithful gone, a forgotten creed."); }
            } else r.forgottenYear=-1;
        }
    }

    // ===================================================================
    // ВЫМИРАНИЕ НАРОДОВ — раса может исчезнуть целиком, если мир достаточно жесток
    // (мировой тёмный век / активная мировая угроза / надломленный мир).
    // FIX B: пол по числу различных живых цивилизованных рас — мир не скатывается
    // к моно-расовости (раньше к середине истории оставалась 1 цив-раса).
    // ===================================================================
    static constexpr int CIV_RACE_FLOOR = 4;
    void updatePeoples(){
        if(year<80) return;   // народам нужно время осесть — не вымираем в колыбели мира
        bool darkOrThreat = (worldDarkUntil>=0 && year<worldDarkUntil) || activeGlobalThreat();
        // голый worldHealth низок и на заре мира (мало городов) — поэтому он засчитывается
        // как «година» лишь в уже зрелом мире, чтобы не плодить ложных вымираний.
        bool dire = darkOrThreat || (worldHealth()<0.30 && year>300);
        if(!dire) return;
        std::vector<int> presence(peoples.size(),0);
        for(auto&s:states){ if(s.ended>=0)continue;
            if(s.dominantPeople>=0&&s.dominantPeople<(int)peoples.size()) presence[s.dominantPeople]+=2;
            for(int p:s.peoples) if(p>=0&&p<(int)peoples.size()) presence[p]+=1; }
        int livePeoples=0; for(auto&p:peoples) if(!p.extinct) ++livePeoples;
        bool apoc=false; for(auto&g:globalThreats) if(!g.defeated && g.menace>30) apoc=true;
        // FIX B: число различных ЖИВЫХ цивилизованных рас (для пола разнообразия).
        auto civRaceCount=[&](){ std::set<std::string> r;
            for(auto&q:peoples) if(!q.extinct && !isSavageRace(q.race)) r.insert(q.race);
            return (int)r.size(); };
        for(auto&p:peoples){ if(p.extinct) continue;
            if(presence[p.id]>0) continue;            // ещё есть держава/община этой крови
            if((year-p.birthYear)<60) continue;       // молодой народ ещё не успел осесть
            if(livePeoples<=3) break;                 // мир никогда не пустеет полностью
            // FIX B: не стирать ПОСЛЕДНИЙ народ цивилизованной расы, пока живых
            // цив-рас мало — иначе мир скатывается к 1-2 расам. Дикие расы и расы,
            // у которых есть другой живой народ той же крови, вымирать могут.
            if(!isSavageRace(p.race)){
                bool lastOfRace=true;
                for(auto&q:peoples) if(!q.extinct && q.id!=p.id && q.race==p.race){ lastOfRace=false; break; }
                if(lastOfRace && civRaceCount()<=CIV_RACE_FLOOR) continue;   // пощадить — хранитель расы
            }
            double sev = activeGlobalThreat()?0.012:0.004;
            if(worldHealth()<0.2) sev*=2.0;
            if(apoc) sev*=1.6;
            if(rng.chance(std::min(0.05,sev))){
                p.extinct=true; p.extinctYear=year; --livePeoples;
                chron.log(year,"epic","==== A PEOPLE IS LOST ==== The "+p.race+" of "+
                    demonym(p.name)+" are wiped from the world; none of their blood remain.");
            }
        }
    }

    // ===================================================================
    // ЭПОХИ МИРА — именованные века (state-driven, eras.hpp).
    // Долгая дуга нисхождения от божественного к смертному — Сотворение → Боги →
    // Мифы → Герои → Железо, далее динамические эпохи (Золотой век / Долгая ночь /
    // Возрождение). Каждый перелом гейтится ИЗМЕРИМЫМ состоянием мира + знаковым
    // событием, а длину долгих первичных эпох несёт «часы нисхождения»
    // divinePotency (см. ниже). Чистая функция ⇒ детерминизм без RNG.
    // ===================================================================
    void pushEra(const std::string& name,const std::string& trigger,const std::string& tone){
        eras.push_back({year,name,trigger,tone});
        chron.log(year,"era","════════ "+name+" begins — "+trigger+" ════════");
    }
    // a sub-period turn; map frames are aligned with sub-periods (finer than macro).
    void pushSubEra(const std::string& name,const std::string& tone){
        subEras.push_back({year,name,tone,(int)eras.size()-1});
        captureOwnerSnapshot(true); // M1: one map frame per sub-period boundary (keyframe)
        chron.log(year,"era","──── "+name+" ────");
    }
    // M1: snapshot current hex ownership. Pure read of `hexOwner` — no RNG, no log.
    void captureOwnerSnapshot(bool keyframe=false){
        OwnerSnapshot s; s.year=year; s.key=keyframe;
        s.owner.resize(hexOwner.size());
        for(size_t i=0;i<hexOwner.size();++i) s.owner[i]=(int16_t)hexOwner[i];
        ownerSnapshots.push_back(std::move(s));
    }
    // M3: regular-interval frame, deduped against an era keyframe taken the same year.
    void captureOwnerSnapshotPeriodic(){
        if(mapSnapInterval<=0 || (year % mapSnapInterval)!=0) return;
        if(!ownerSnapshots.empty() && ownerSnapshots.back().year==year) return;
        captureOwnerSnapshot(false);
    }
    // Найти доминирующего гегемона (для украшения имён динамических эпох) — без RNG.
    int dominantHegemon(){
        int best=-1; double bp=-1,second=-1;
        for(int id:livingCache){ double p=states[id].power;
            if(p>bp){second=bp;bp=p;best=id;} else if(p>second)second=p; }
        if(best>=0 && bp>second*1.6 && bp>30 && states[best].devLevel>=DEV_IMPERIAL) return best;
        return -1;
    }
    // Самая грозная активная (или только что поднявшаяся) мировая угроза — без RNG.
    int reigningThreat(){
        int best=-1; double bm=-1;
        for(size_t i=0;i<globalThreats.size();++i){ auto&g=globalThreats[i];
            if(!g.defeated && g.menace>bm){ bm=g.menace; best=(int)i; } }
        return best;
    }
    // «Часы нисхождения»: божественная сила медленно угасает (тем быстрее, чем
    // пышнее расцвёл смертный мир) и подскакивает при явлении новой веры — отчего
    // в набожных мирах Век Богов длится дольше. Детерминированно, без RNG.
    void updateDivinePotency(){
        double dev=0; int n=0;
        for(int id:livingCache){ dev+=states[id].devLevel; ++n; }
        double meanDev = n? (dev/n)/(double)DEV_IMPERIAL : 0.0;     // 0..1
        // базовый темп подобран так, чтобы первичная дуга растянулась на тысячелетия;
        // расцвет смертных (devLevel, число держав) ускоряет уход богов.
        double rate = 0.00052 * (0.45 + 0.55*meanDev) * (0.8 + 0.03*std::min(20,n));
        divinePotency = std::max(0.0, divinePotency - rate);
        // явление новой веры в этом году — боги вновь утверждают себя
        for(auto&r:religions) if(r.birthYear==year){ divinePotency=std::min(1.0,divinePotency+0.045); break; }
    }
    void updateEras(){
        updateDivinePotency();
        bool firstTime = eras.empty();
        if(firstTime){
            pushEra("The Age of Creation","the world is shaped and the first peoples stir","creation");
            // seed the resolver's macro at Creation; first sub-period pushed below
        }

        // Cheap aggregates (all already tracked by the engine).
        EraState st; st.year=year; st.divinePotency=divinePotency;
        st.mortalRealms=(int)livingCache.size();
        int liveThr=0,slain=0; for(auto&g:globalThreats){ if(g.defeated) ++slain; else ++liveThr; }
        st.mythicLiving=liveThr; st.mythicSlain=slain;
        double dev=0,pros=0; int n=0;
        for(int id:livingCache){ dev+=states[id].devLevel; pros+=states[id].prosperity; ++n; }
        st.devLevel    = n? (dev/n)/(double)DEV_IMPERIAL : 0.0;
        st.prosperity  = n? (pros/n)/100.0 : 0.0;
        st.worldHealth = worldHealth();
        { int aw=0; for(auto&w:wars) if(w.active) ++aw;
          st.warLoad = n? (double)aw/(double)n : 0.0; }
        st.inDarkAge   = (worldDarkUntil>=0 && year<worldDarkUntil);

        Age before = eraResolver.age();
        auto r = eraResolver.update(st);

        // ── MACRO-era turn: a significant global event opens the next age ──
        if(r.macroChanged){
            std::string name = r.macroName, trigger, tone = r.macroTone;
            if(r.macroForced){
                // age overstayed 3500y without its signature deed → invented world-event
                trigger = EraResolver::inventedEnder(before, curYearSeed());
            } else {
                switch(r.macro){
                case Age::Gods:
                    trigger = "the gods enter the young world"; break;
                case Age::Myth:
                    trigger = "the gods withdraw behind the veil; monsters and legends walk the world"; break;
                case Age::Heroes: {
                    int t=-1; for(auto&g:globalThreats) if(g.defeated && g.endYear==year){ t=g.id; break; }
                    trigger = (t>=0) ? "the great beast "+globalThreats[t].name+" is slain by a champion"
                                     : "heroes rise to hunt the great beasts of myth";
                    break; }
                case Age::Iron:
                    trigger = "the great beasts are spent; an age of iron, trade and mortal kingdoms dawns";
                    break;
                default: trigger="the age turns"; break;
                }
            }
            pushEra(name,trigger,tone);
            for(int id : livingCache)
                ambientFate(id, "their reign saw the dawn of "+name);
        }

        // ── SUB-period turn (always pushed at a macro dawn, else on mood change) ──
        if(firstTime || r.subChanged){
            std::string sname = r.subName, stone = r.subTone;
            // enrich the mood with the world's protagonist where it reads well
            if(r.sub==SubAge::Golden){
                int h=dominantHegemon();
                if(h>=0){ sname += " of "+states[h].core;
                    if(states[h].royalDynastyId>=0)
                        promoteToFigure(currentRuler(states[h]).gid,"sovereign","the Magnificent",
                            "reigned as the world entered "+r.subName); }
            } else if(r.sub==SubAge::Dark){
                int t=reigningThreat();
                if(t>=0) sname += " under "+globalThreats[t].name;
            }
            pushSubEra(sname,stone);
        }
    }
    // a pure per-year seed for deterministic invented-ender text (no RNG stream)
    int curYearSeed() const { return year*2654435761u ^ 0x9E3779B9u; }

    // ── dual-dating accessors (year-from-Creation is just `year`) ──
    const char* macroEraName() const { return EraResolver::macroName(eraResolver.age()); }
    int  macroEraStart()  const { return eraResolver.eraStart(); }
    int  yearOfEra()      const { return eraResolver.yearOfEra(year); }      // 1-based within macro
    std::string subEraName() const { return subEras.empty()? std::string("—") : subEras.back().name; }
    int  subEraStart()    const { return subEras.empty()? 0 : subEras.back().startYear; }
    int  yearOfSub()      const { return subEras.empty()? year+1 : year - subEras.back().startYear + 1; }

    void tick(){
        chronYearStart = chron.entries.size();   // граница лога для летописей
        refreshLiving();           // кэш живых id (1 проход)
        rebuildBorderCache();      // кэш приграничных пар (1 проход по hexOwner)
        buildTradeCorridorCache(); // Z2: ценность торговых коридоров по гексам (для экспансии)
        int alive = (int)livingCache.size();
#ifndef NO_DIRECTOR
        // R: собрать «пульс» мира и спросить режиссёра о ритме года. decide() не
        // использует RNG — детерминирован от seed (стиль) и состояния мира.
        {
            int activeW=0; for(auto&w:wars) if(w.active) ++activeW;
            WorldPulse pulse;
            pulse.year            = year;
            pulse.worldHealth     = worldHealth();
            pulse.warLoad         = (double)activeW / std::max(1, alive);
            pulse.yearsSinceMajor = year - lastMajorYear;
            pulse.threatActive    = activeGlobalThreat();
            pulse.aliveRealms     = alive;
            pulse.inGoldenAge     = (!eras.empty() && eras.back().tone=="golden");
            for(int id:livingCache) if(states[id].inGoldenAge){ pulse.inGoldenAge=true; break; }
            if(directorEnabled) curDirective = director.decide(pulse);
            else                curDirective = Directive{};   // нейтрально
        }
#endif
        // эмердженция племён, пока их мало (ранняя заселённость).
        // Во время мирового нашествия новых царств не возникает — мир сражается за
        // выживание, а не основывает королевства (и тьме нечего без конца «фармить»).
        bool darknessAbroad = activeGlobalThreat();
        double pressure = 1.0 - (double)alive/12.0;
        if (!darknessAbroad && pressure>0 && rng.chance(0.25*pressure) && !peoples.empty()){
            int pid=pickPeople(rng.chance(0.2));   // ядро — в основном цивилизованные
            foundTribe(pid);
        }
        // ПОСТОЯННЫЕ фронтирные племена: примерно поровну дикие/цивилизованные —
        // дикие дают очаги набегов, но не заполоняют мир.
        if (!darknessAbroad && alive<14 && rng.chance(0.035) && !peoples.empty()){
            int pid=pickPeople(rng.chance(0.5));
            foundFrontierTribe(pid);
        }
        economyTick();
        updateDevLevels();
        updateAristocracy();       // ARIST: верность знати (перед престолонаследием)
        succession();
        maybeRebellion();          // смена господствующей расы при бунте
        growFrontiers();           // меняет территорию
        if((year%20)==0) absorbEnclaves();  // заполнить внутренние «дыры» (территория без пустот)
        updateCities();
        maybeRaid();
        updateWars();              // меняет территорию/смерти
        maybeDeclareWar();
        maybeFragment();           // добавляет государства
        attrition();               // удаляет государства
        // территория и состав изменились — обновить кэши перед дипломатией/торговлей
        refreshLiving();
        rebuildBorderCache();
        maybeExpedition();
        updateColonies();
        updateVassals();           // D2: дань/призыв/восстания не-колониальных данников
        updateTrade();
        economy.tick(*this);       // ★ экономика: производство/цены/потоки/кризисы
        updateDiplomacy2();
        updateReligion();          // веры рождаются/распространяются/гибнут
        maybeSpawnCataclysm();
        applyCataclysms();
        updateGlobalThreats();
        updatePeoples();           // вымирание народов при тяжёлой године
        updateEras();              // смена мировых эпох
        captureOwnerSnapshotPeriodic(); // M3: регулярный кадр границ (display-only)
        // ДОРОГИ: инфраструктурный слой (display-only, без RNG) — строим лишь когда
        // готовим экспорт для вьюера (mapSnapInterval>0), раз в 50 лет.
        if(mapSnapInterval>0 && (year%50)==0) updateRoads();
        updateWorldEvents();       // V: случайные события (легенды/чудеса/омены/двор)
        updateChronicles();        // внутримировые летописи (после всех событий года)
        year++;
    }

    void refreshLiving(){
        livingCache.clear();
        for (auto& s : states) if(s.ended<0) livingCache.push_back(s.id);
        std::fill(mainGoodCache.begin(), mainGoodCache.end(), -1); // сброс кэша товаров
    }
};

