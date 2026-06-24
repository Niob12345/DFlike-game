#!/usr/bin/env python3
# make_report_pdf.py — render the standard-test report.json into a styled PDF.
#   python3 tests/make_report_pdf.py report.json STANDARD_TEST_REPORT.pdf <seed>
import sys, json
from reportlab.lib.pagesizes import A4
from reportlab.lib.units import mm
from reportlab.lib import colors
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.platypus import (SimpleDocTemplate, Paragraph, Spacer, Table, TableStyle,
                                PageBreak, HRFlowable)
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont

FONT_DIR = "/usr/share/fonts/truetype/dejavu"
pdfmetrics.registerFont(TTFont("DJ",  f"{FONT_DIR}/DejaVuSans.ttf"))
pdfmetrics.registerFont(TTFont("DJB", f"{FONT_DIR}/DejaVuSans-Bold.ttf"))
pdfmetrics.registerFont(TTFont("DJI", f"{FONT_DIR}/DejaVuSans-Oblique.ttf"))
pdfmetrics.registerFont(TTFont("DJS", f"{FONT_DIR}/DejaVuSerif.ttf"))
pdfmetrics.registerFont(TTFont("DJSB",f"{FONT_DIR}/DejaVuSerif-Bold.ttf"))

INK   = colors.HexColor("#1c1a17")
GOLD  = colors.HexColor("#8a6a2f")
WINE  = colors.HexColor("#6b2230")
SLATE = colors.HexColor("#3a4654")
PAPER = colors.HexColor("#faf7f0")
LINE  = colors.HexColor("#d8cdb6")
HEADBG= colors.HexColor("#2b2723")

RACE = {"Humans":"Люди","Elves":"Эльфы","Dwarves":"Гномы","Halflings":"Полурослики",
        "Orcs":"Орки","Trollkin":"Троллины","Kobolds":"Кобольды","Gnomes":"Карлики",
        "Goblins":"Гоблины","Lizardfolk":"Ящеролюды","?":"—"}
GOOD = {"gold":"золото","salt":"соль","timber":"древесина","grain":"зерно","iron":"железо",
        "furs":"пушнина","spices":"пряности","fish":"рыба","gems":"самоцветы","silver":"серебро",
        "copper":"медь","stone":"камень","livestock":"скот","rare metals":"редкие металлы",
        "mixed wares":"разные товары","wares":"товары"}
ARCH = {"the Pragmatist":"Прагматик","the Cruel":"Жестокий","the Builder":"Строитель",
        "the Reformer":"Реформатор","the Ambitious":"Честолюбивый","the Devout":"Набожный",
        "the Godless":"Безбожный","the Lawgiver":"Законодатель","the Defender of the Faith":"Защитник веры",
        "the Conqueror":"Завоеватель","the Wise":"Мудрый","the Mad":"Безумный","the Just":"Справедливый"}
GOVT = {"empire":"империя","kingdom":"королевство","city-state":"город-государство",
        "chiefdom":"вождество","tribe":"племя","colony":"колония"}
KIND = {"continent":"материк","great island":"большой остров","island":"остров",
        "archipelago":"архипелаг","land":"земля"}
DIRSTYLE = {"the Historian":"Летописец (лёгкая рука)","the Gardener":"Садовник",
            "the Conqueror":"Завоеватель","the Tide":"Прилив","the Dramatist":"Драматург"}

def rr(r): return RACE.get(r, r)
def gg(g): return GOOD.get(g, g)
def gv(g): return GOVT.get(g, g)

styles = getSampleStyleSheet()
def S(name, **kw):
    base = kw.pop("parent", styles["Normal"])
    return ParagraphStyle(name, parent=base, **kw)
body   = S("body", fontName="DJ", fontSize=10, leading=15, textColor=INK, spaceAfter=6)
bodyJ  = S("bodyJ", parent=body, alignment=4)
h1     = S("h1", fontName="DJSB", fontSize=19, leading=23, textColor=WINE, spaceBefore=4, spaceAfter=10)
h2     = S("h2", fontName="DJSB", fontSize=14, leading=18, textColor=SLATE, spaceBefore=14, spaceAfter=6)
h3     = S("h3", fontName="DJB", fontSize=11, leading=15, textColor=GOLD, spaceBefore=8, spaceAfter=3)
small  = S("small", fontName="DJ", fontSize=8.2, leading=11, textColor=colors.HexColor("#5a534a"))
cell   = S("cell", fontName="DJ", fontSize=8.3, leading=11, textColor=INK)
cellB  = S("cellB", fontName="DJB", fontSize=8.3, leading=11, textColor=INK)
cellH  = S("cellH", fontName="DJB", fontSize=8.3, leading=11, textColor=colors.white)
quote  = S("quote", parent=body, fontName="DJI", textColor=SLATE, leftIndent=10, rightIndent=10)

def hdr(txts):  return [Paragraph(t, cellH) for t in txts]
def row(txts, bold0=False):
    return [Paragraph(t, cellB if (i==0 and bold0) else cell) for i,t in enumerate(txts)]

def styled_table(data, widths, align=None):
    t = Table(data, colWidths=widths, repeatRows=1)
    cmds = [
        ("BACKGROUND",(0,0),(-1,0),HEADBG),
        ("LINEBELOW",(0,0),(-1,0),0.8,GOLD),
        ("ROWBACKGROUNDS",(0,1),(-1,-1),[PAPER, colors.white]),
        ("GRID",(0,0),(-1,-1),0.25,LINE),
        ("VALIGN",(0,0),(-1,-1),"MIDDLE"),
        ("LEFTPADDING",(0,0),(-1,-1),5),("RIGHTPADDING",(0,0),(-1,-1),5),
        ("TOPPADDING",(0,0),(-1,-1),3),("BOTTOMPADDING",(0,0),(-1,-1),3),
    ]
    if align:
        for col,a in align.items(): cmds.append(("ALIGN",(col,1),(col,-1),a))
    t.setStyle(TableStyle(cmds)); return t

def rule(c=GOLD, w=1):
    return HRFlowable(width="100%", thickness=w, color=c, spaceBefore=4, spaceAfter=8)

# ---------- narrative helpers ----------
def mood_phrase(s):
    a=s["realmsAlive"]; w=s["activeWars"]; ratio=w/max(1,a)
    if w==0: return "над миром лежит хрупкое затишье"
    if ratio>0.5: return "мир охвачен повсеместной войной"
    if ratio>0.25: return "война тлеет на нескольких рубежах"
    return "державы по большей части в мире, лишь редкие стычки"

def dom_race(s):
    rc=s["racialComposition"]
    if not rc: return "—"
    top=rc[0]
    return f"{rr(top['race'])} ({top['hexShare']*100:.0f}% земель, {top['realms']} держав)"

def snapshot_story(s):
    era=s["era"]; bt=s["byTier"]
    top = s["dominant"][0] if s["dominant"] else None
    lead = (f"На {s['year']}-й год, в эпоху «{era}», в мире стоит "
            f"<b>{s['realmsAlive']} держав</b> "
            f"({bt['empire']} имперских, {bt['feudal']} феодальных, {bt['settled']} оседлых, "
            f"{bt['tribal']} племенных" + (f", {bt['colony']} колоний" if bt['colony'] else "") + "). ")
    lead += f"Преобладают {dom_race(s)}; {mood_phrase(s)}. "
    if top:
        lead += (f"Первенствует <b>{top['name']}</b> — {gv(top['gov'])} народа {rr(top['race'])}, "
                 f"под рукой правителя {top['ruler']} «{ARCH.get(top['archetype'],top['archetype'])}» "
                 f"из дома {top['dynasty']} (правит {top['reign']} л.). ")
    econ=s["economy"]
    infl = ("цены взлетают" if econ['avgInflation']>1.3 else "цены ползут вверх"
            if econ['avgInflation']>1.1 else "цены упали" if econ['avgInflation']<0.9 else "монета держит цену")
    lead += (f"Живых вер — {s['livingFaiths']}; {econ['merchants']} купеческих домов на дорогах; "
             f"{infl}. ")
    if s["activeThreats"]>0:
        lead += "Над миром нависла мировая угроза — тёмный владыка ходит по земле. "
    routes=s["activeRoutes"]
    if routes==0:
        lead += "Торговые пути меж державами оборвались — коммерция заглохла."
    else:
        goods=", ".join(gg(g['good']) for g in s["goodsTraded"][:4])
        lead += f"Действует торговых путей: {routes} (везут: {goods})."
    return lead

# ---------- load ----------
report = sys.argv[1] if len(sys.argv)>1 else "report.json"
outpdf = sys.argv[2] if len(sys.argv)>2 else "STANDARD_TEST_REPORT.pdf"
seed   = sys.argv[3] if len(sys.argv)>3 else "?"
D = json.load(open(report))
meta=D["meta"]; H=D["history"]

doc = SimpleDocTemplate(outpdf, pagesize=A4,
    leftMargin=18*mm, rightMargin=18*mm, topMargin=16*mm, bottomMargin=16*mm,
    title="Хроника мира — стандартный тест", author="worldsim")
story=[]

# ===== TITLE =====
story += [Spacer(1,30*mm)]
story += [Paragraph("ХРОНИКА ОДНОГО МИРА", S("t1", fontName="DJSB", fontSize=30, leading=34,
            textColor=WINE, alignment=1))]
story += [Spacer(1,4*mm)]
story += [Paragraph("Стандартный тест движка истории · 10 000 лет", S("t2", fontName="DJS",
            fontSize=13, leading=17, textColor=SLATE, alignment=1))]
story += [Spacer(1,8*mm), rule(GOLD,1.2)]
meta_tbl = [
    ["Карта", f"{meta['map']}  ({meta['width']}×{meta['height']} = {meta['width']*meta['height']:,} гексов)"],
    ["Случайный сид", str(seed)],
    ["Длительность", f"{meta['years']:,} лет"],
    ["Режиссёр истории", DIRSTYLE.get(meta["director"], meta["director"])],
    ["Эпох пройдено", str(len(H["eras"]))],
    ["Держав поднялось / пало", f"{H['realmsEver']} / {H['realmsFell']} (к финалу стоят {H['realmsStanding']})"],
]
mt = Table([[Paragraph(k,cellB), Paragraph(v,cell)] for k,v in meta_tbl], colWidths=[45*mm, 120*mm])
mt.setStyle(TableStyle([("LINEBELOW",(0,0),(-1,-1),0.25,LINE),
    ("TOPPADDING",(0,0),(-1,-1),4),("BOTTOMPADDING",(0,0),(-1,-1),4),
    ("VALIGN",(0,0),(-1,-1),"MIDDLE")]))
story += [Spacer(1,6*mm), mt, Spacer(1,6*mm), rule(GOLD,1.2)]
story += [Paragraph("Мир, рождённый из случайного зерна и прожитый движком без вмешательства. "
    "Ниже — срез по пяти датам и история всех ста веков: эпохи, державы и расы, тёмные владыки "
    "и герои, что их сразили, торговля и открытые земли.", quote)]
story += [PageBreak()]

# ===== PART 1: AUDIT =====
story += [Paragraph("Часть 1. Аудит кода: что работает и что спит", h1), rule()]
story += [Paragraph("Проект собирается начисто (C++17), проходит roundtrip-тест формата "
    "<i>.world</i> и детерминирован. Прогон под ASAN/UBSAN чист. На запуске реально "
    "срабатывают все ядровые системы:", body)]
ok = [
 ("Режиссёр (Director)","активен — стиль «Летописец», 339 передышек и 339 вето катаклизмов за прогон"),
 ("Экономика","активна целиком — голод, инфляция, эмбарго, истощение копей, коллапсы, купцы-князья"),
 ("Экспедиции / колонии","активны — 538 экспедиций, 23 колонии, 9 кругосветок, открытие материков"),
 ("Мировые угрозы","активны — 7 тёмных владык за 10 000 лет, тёмные века после великих из них"),
]
story += [styled_table([hdr(["Подсистема","Состояние на прогоне"])]+
    [row([a,b]) for a,b in ok], [50*mm,115*mm])]
story += [Paragraph("Мёртвый код — 14 функций, все безобидные:", h3)]
dead = [
 ("Дремлющий per-hex слой (10 функций)","faunaAt, richness, aquiferAt, biomeAtYear, lairAt, riverClass, "
   "isSalineLake, isWaterfall, surroundingsName, alignedBiomeName — ресурсы/фауна гекса загружаются "
   "из карты, но движок их не читает (массивы resRichness/faunaFlags/aquifer — write-only)."),
 ("Уточнение","слой магии НЕ мёртв: alignmentAt() читается в hexsim (выбор разновидности монстра). "
   "Спят только его «именующие» помощники."),
 ("Дубликаты экономики (3)","gate → заменён gateRoute; seasonOpen → seasonOpenPair; invalidateRep — "
   "осиротевший хелпер кэша."),
 ("Остаток генератора (1)","genWord — вытеснен генератором имён в names.hpp."),
]
story += [styled_table([hdr(["Категория","Детали"])]+[row([a,b]) for a,b in dead], [50*mm,115*mm])]
story += [Paragraph("Незакрытых правлений и проблем памяти не найдено. Вывод: «нерабочих» фич нет — "
    "есть один намеренно дремлющий add-on (ресурсы/фауна гекса), задел под будущую интеграцию.", body)]
story += [PageBreak()]

# ===== PART 2: FIVE DATES =====
story += [Paragraph("Часть 2. Пять дат — состояние мира", h1), rule()]
for s in D["snapshots"]:
    # dual dating: year from Creation + macro era (year of era) + sub-period
    yfc = s.get("yearFromCreation", s["year"])
    macro = s.get("macroEra", s.get("era","—"))
    yoe = s.get("yearOfEra")
    sub = s.get("subPeriod")
    yos = s.get("yearOfSubPeriod")
    head = f"{yfc} год от Сотворения — «{macro}»"
    if yoe is not None: head += f" (год {yoe})"
    story += [Paragraph(head, h2)]
    if sub and yoe is not None:
        story += [Paragraph(f"<i>Подпериод: «{sub}», год {yos}.</i>", S('dd', fontName='DJS',
                    fontSize=9, leading=12, textColor=INK, spaceAfter=3))]
    story += [Paragraph(snapshot_story(s), bodyJ)]
    # dominant powers
    story += [Paragraph("Доминирующие державы и кто ими правит", h3)]
    drows=[hdr(["Держава","Правление","Раса","Правитель (дом)","Земли","Города","Население","Заметки"])]
    for p in s["dominant"][:6]:
        notes=[]
        if p["foremost"]: notes.append("первая держава")
        if p["atWar"] and p["foe"]: notes.append("война: "+p["foe"])
        if p["faith"]: notes.append(("тёмная вера: " if p["faithDark"] else "вера: ")+p["faith"])
        if p["isColony"] and p["motherland"]: notes.append("колония "+p["motherland"])
        drows.append(row([p["name"], gv(p["gov"]), rr(p["race"])+(" (дик.)" if p["savage"] else ""),
            f"{p['ruler']} «{ARCH.get(p['archetype'],p['archetype'])}» ({p['dynasty']})",
            str(p["hexes"]), str(p["cities"]), f"{p['population']:,}".replace(',',' '),
            "; ".join(notes)]))
    story += [styled_table(drows, [30*mm,20*mm,18*mm,42*mm,11*mm,12*mm,18*mm,33*mm],
              align={4:"CENTER",5:"CENTER",6:"RIGHT"})]
    # racial composition
    story += [Paragraph("Расовый состав держав", h3)]
    rrows=[hdr(["Раса","Держав","Доля земель","Население","Дикая?"])]
    for r in s["racialComposition"]:
        rrows.append(row([rr(r["race"]), str(r["realms"]), f"{r['hexShare']*100:.1f}%",
            f"{r['population']:,}".replace(',',' '), "да" if r["savage"] else "—"]))
    story += [styled_table(rrows, [40*mm,22*mm,28*mm,40*mm,20*mm],
              align={1:"CENTER",2:"RIGHT",3:"RIGHT",4:"CENTER"})]
    # discovered lands
    story += [Paragraph("Открытые континенты и острова", h3)]
    lrows=[hdr(["Земля","Тип","Площадь","Держав на ней","Как открыта"])]
    for L in s["discoveredLands"]:
        how = "родина" if L["discoveredByExpeditionYear"]<0 else f"экспедиция, {L['discoveredByExpeditionYear']} г."
        if L["discoveredByExpeditionYear"]>=0 and L["realmsPresent"]>0:
            how = f"заселена; контакт экспедицией {L['discoveredByExpeditionYear']} г."
        lrows.append(row([L["name"], KIND.get(L["kind"],L["kind"]), f"{L['area']:,}".replace(',',' '),
            str(L["realmsPresent"]) if L["realmsPresent"]>0 else "пусто", how]))
    story += [styled_table(lrows, [34*mm,26*mm,24*mm,30*mm,51*mm],
              align={2:"RIGHT",3:"CENTER"})]
    # trade routes
    story += [Paragraph("Протяжённые торговые пути и чем торгуют", h3)]
    if s["tradeRoutes"]:
        trows=[hdr(["Путь","Товар","От","До","Длина","Транзит"])]
        for r in s["tradeRoutes"][:8]:
            trows.append(row(["морской" if r["maritime"] else "сухопутный", gg(r["good"]),
                r["from"], r["to"], str(r["length"]), str(r["transitRealms"])]))
        story += [styled_table(trows, [26*mm,22*mm,38*mm,38*mm,16*mm,18*mm],
                  align={4:"CENTER",5:"CENTER"})]
        gl=", ".join(f"{gg(g['good'])} ({g['routes']})" for g in s["goodsTraded"])
        story += [Paragraph(f"Всего активных путей: {s['activeRoutes']} · протяжённых: "
            f"{s['tradeRoutesExtendedTotal']} · номенклатура: {gl}.", small)]
    else:
        story += [Paragraph("Протяжённых торговых путей нет — в эту годину коммерция меж "
            "державами заглохла.", body)]
    story += [Spacer(1,4*mm), rule(LINE,0.5)]
story += [PageBreak()]

# ===== PART 3: FULL HISTORY =====
story += [Paragraph("Часть 3. История мира за 10 000 лет", h1), rule()]
# data-driven director prose (style + behaviour tallies vary per seed)
_dir = H["director"]
_dstyle = _dir.get("style", D["meta"].get("director","—"))
_DST = {
    "the Historian": "режиссёр лёгкой руки — он почти не вмешивается, давая истории течь, как она сама хочет",
    "the Tide": "режиссёр-прилив — он насылает бури потрясений, а затем дарует долгие затишья для исцеления",
    "the Tragedian": "режиссёр-трагик — он ведёт мир от расцвета к падению, нагнетая драму на изломах",
    "the Optimist": "режиссёр светлой руки — он чаще щадит мир, чем карает",
    "the Warbringer": "режиссёр войны — он раздувает тлеющие распри в большие пожары",
}
_ddesc = _DST.get(_dstyle, "режиссёр со своим почерком")
story += [Paragraph(
    f"Этот мир вёл «{_dstyle}» — {_ddesc}. За все века он "
    f"{_dir.get('reliefs',0)} раз даровал передышку после потрясений, "
    f"{_dir.get('vetoes',0)} раз отвёл катаклизм, "
    f"{_dir.get('tensionNudges',0)} раз подтолкнул дремлющие распри и "
    f"{_dir.get('restraints',0)} раз осадил разбушевавшиеся войны.", bodyJ)]
story += [Paragraph(
    f"За сто веков поднялось <b>{H['realmsEver']} держав</b>, и <b>{H['realmsFell']}</b> из них пали; "
    f"к финальному году стоят {H['realmsStanding']}. Отгремело <b>{H['wars']} войн</b> "
    f"({H['longWars']} тянулись дольше 40 лет, самая долгая — {H['longestWar']} лет). "
    f"Разорено {H['citiesSacked']} городов и {H['citiesRazed']} сравнено с землёй. "
    f"Мореходы снарядили {H['expeditions']} экспедиций — основали {H['colonies']} колоний и "
    f"{H['circumnavigations']} раз обошли вокруг света; проложено {H['tradeRoutesEver']} торговых "
    f"путей. В катастрофах погибло около {H['disasterDeaths']:,} душ".replace(',',' ') +
    f", и {H['refugeesMoved']:,} беженцев снялись с мест.".replace(',',' '), bodyJ)]

story += [Paragraph("Эпохи, как их считали хронисты", h2)]
story += [Paragraph("Пять макро-эпох идут строго в порядке (Сотворение → Боги → Мифы → Герои → Железо), "
    "каждая 1000–3500 лет; под каждой — её подпериоды (Золотой/Тёмный век и т.п.).",
    S('en', fontName='DJS', fontSize=9, leading=12, textColor=INK, spaceAfter=4))]
erows=[hdr(["Годы","Эпоха / подпериоды","Чем отмечена"])]
subs = H.get("subPeriods", [])
for ei,e in enumerate(H["eras"]):
    erows.append(row([f"{e['start']}–{e['end']}", f"<b>{e['name']}</b>", e["trigger"]], bold0=False))
    # sub-periods whose macroEra matches this era name
    mine = [sp for sp in subs if sp.get("macroEra")==e["name"]]
    if mine:
        chips = " · ".join(f"{sp['name']} ({sp['start']}–{sp['end']})" for sp in mine)
        erows.append(row(["", f"<i>{chips}</i>", ""]))
story += [styled_table(erows, [26*mm,72*mm,67*mm])]

story += [Paragraph("Тёмные владыки и мировые угрозы", h2)]
OUT={"catastrophic":"катастрофа","triumphant":"победа над ним","costly":"дорогая победа",
     "pyrrhic":"пиррова победа","apocalyptic":"апокалипсис"}
KN={"fae":"фейри","dragon":"дракон","undead":"нежить","demon":"демон","sea-beasts":"морские твари",
    "swarm":"рой","horde":"орда"}
thr=[hdr(["Годы","Владыка","Природа","Исход","Держав погубил"])]
for t in H["threats"]:
    thr.append(row([f"{t['start']}–{t['end']}", t["name"], KN.get(t["kind"],t["kind"]),
        OUT.get(t["outcome"],t["outcome"]), str(t["realmsDestroyed"])]))
story += [styled_table(thr, [24*mm,52*mm,24*mm,34*mm,28*mm], align={4:"CENTER"})]
# data-driven threats narrative (works for any seed)
KNn0 = {"fae":"фейри","dragon":"дракон","undead":"нежить","demon":"демон",
        "sea-beasts":"морские твари","swarm":"рой","void":"бездна","titan":"титан"}
OUTn0 = {"catastrophic":"катастрофой","triumphant":"победой мира","costly":"дорогой победой",
         "pyrrhic":"пирровой победой","apocalyptic":"апокалипсисом"}
_thr = H.get("threats", [])
if _thr:
    first = _thr[0]
    worst0 = max(_thr, key=lambda t: (t.get("outcomeRank",0), t["realmsDestroyed"],
                                      t.get("coalitionFell",0), t["warYears"]))
    last = _thr[-1]
    txt = (f"За сто веков мир пережил <b>{len(_thr)}</b> мировых угроз. "
           f"Первой поднялась <b>{first['name']}</b> ({KNn0.get(first['kind'],first['kind'])}, "
           f"{first['start']}–{first['end']}). ")
    txt += (f"Самой страшной стала <b>{worst0['name']}</b> "
            f"({KNn0.get(worst0['kind'],worst0['kind'])}, {worst0['start']}–{worst0['end']}): "
            f"война обернулась {OUTn0.get(worst0['outcome'],worst0['outcome'])}, "
            f"и тьма поглотила {worst0['realmsDestroyed']} держав. ")
    if last is not worst0 and last is not first:
        txt += (f"Последней была <b>{last['name']}</b> "
                f"({KNn0.get(last['kind'],last['kind'])}, {last['start']}–{last['end']}). ")
    story += [Paragraph(txt, bodyJ)]

# --- worst threat highlight ---
wt = H.get("worstThreat")
if wt:
    story += [Paragraph("Худшая угроза сида — война с тягчайшими последствиями", h3)]
    OUTn = {"catastrophic":"катастрофа","triumphant":"победа","costly":"дорогая победа",
            "pyrrhic":"пиррова победа","apocalyptic":"апокалипсис"}
    KNn = {"fae":"фейри","dragon":"дракон","undead":"нежить","demon":"демон",
           "sea-beasts":"морские твари","swarm":"рой","void":"бездна","titan":"титан"}
    TEMP = {"reckless":"безрассудный","patient":"терпеливый","proud":"гордец",
            "cruel":"жестокий","cunning":"коварный","wrathful":"яростный"}
    DEF = {"SLAIN":"сражён","SEALED":"запечатан","BANISHED":"изгнан","BOUND":"скован",
           "UNMADE":"развоплощён","CAST_DOWN":"низвергнут","SCATTERED":"рассеян","STARVED":"уморён"}
    # dual-dated attack year: find which macro era it falls in
    def _era_of(yr):
        for e in H.get("eras",[]):
            if e["start"]<=yr<=e["end"]: return e["name"], yr-e["start"]+1
        return None, None
    em, ey = _era_of(wt["attackYear"])
    atk = str(wt["attackYear"]) + (f" от Сотворения (= год {ey} эпохи «{em}»)" if em else "")
    gens = "; ".join(g["name"] for g in wt.get("generals",[])) or "—"
    wrows = [
        ["Тёмный владыка", f"{wt['name']} ({KNn.get(wt['kind'],wt['kind'])})"],
        ["Год атаки на мир", atk],
        ["Длительность войны", f"{wt['warYears']} лет ({wt['attackYear']}–{wt['endYear']})"],
        ["Победитель (герой)", f"{wt['champion']}" + (f" — {rr(wt['championRace'])}" if wt.get('championRace') else "")],
        ["Исход", OUTn.get(wt["outcome"], wt["outcome"])],
        ["Держав погублено", str(wt["realmsDestroyed"])],
        ["Темперамент · манера гибели", f"{TEMP.get(wt.get('temperament',''),wt.get('temperament','—'))} · {DEF.get(wt.get('defeatMode',''),wt.get('defeatMode','—'))}"
            + (f"; может вернуться к {wt['returnYear']} г." if wt.get('returnYear',-1)>=0 else "")],
        ["Генералы тьмы", f"{gens} (+{wt.get('lieutenants',0)} лейтенантов)"],
        ["Коалиция", f"{wt['coalitionSize']} держав, потеряли ≈{wt['coalitionFell']:,} воинов".replace(',',' ')],
        ["Тёмное воинство", f"вышло {wt['hostInitial']:,}, перебито {wt['hostSlain']:,}, генералов сражено {wt['generalsSlain']}".replace(',',' ')],
        ["Готовность мира на момент удара", f"{wt['healthAtStrike']:.2f} (0 истощён … 1 процветает)"],
    ]
    wt_tbl = Table([[Paragraph(k, cellB), Paragraph(v, cell)] for k,v in wrows],
                   colWidths=[55*mm, 110*mm])
    wt_tbl.setStyle(TableStyle([
        ("BACKGROUND",(0,0),(0,-1),colors.HexColor("#f1e7d8")),
        ("GRID",(0,0),(-1,-1),0.25,LINE),
        ("LINEAFTER",(0,0),(0,-1),0.8,WINE),
        ("VALIGN",(0,0),(-1,-1),"MIDDLE"),
        ("TOPPADDING",(0,0),(-1,-1),4),("BOTTOMPADDING",(0,0),(-1,-1),4),
        ("LEFTPADDING",(0,0),(-1,-1),6),("RIGHTPADDING",(0,0),(-1,-1),6),
    ]))
    story += [wt_tbl]
    story += [Paragraph(
        f"Эта война стала самой тяжёлой за всю историю мира: {OUTn.get(wt['outcome'],wt['outcome'])} "
        f"ценой {wt['realmsDestroyed']} погубленных держав. Удар пришёлся в {wt['attackYear']} году, "
        f"война тянулась {wt['warYears']} лет, и оборвал её герой <b>{wt['champion']}</b>"
        + (f" из народа {rr(wt['championRace'])}." if wt.get('championRace') else "."), bodyJ)]

story += [Paragraph("Величайшие державы всех времён (по пиковой территории)", h2)]
gr=[hdr(["Держава","Раса","Пик (гексов)","Годы","Судьба"])]
for g in H["greatestRealms"][:8]:
    gr.append(row([g["name"], rr(g["race"]), str(g["peakHexes"]),
        f"{g['founded']}–{g['ended'] if g['ended']>=0 else 'ныне'}",
        "стоит" if g["alive"] else "пала"]))
story += [styled_table(gr, [54*mm,22*mm,26*mm,32*mm,28*mm], align={2:"CENTER",4:"CENTER"})]

story += [Paragraph("Вера и легенды", h2)]
story += [Paragraph(
    f"За века родилось {H['faithsEver']} вер ({H['darkFaiths']} из них тёмных); к финалу выжила "
    f"лишь {H['livingFaiths']} — мир пришёл к единому исповеданию. Хроника помнит десятки "
    "героев; вот те, чьи деяния записаны чаще прочих:", body)]
for fg in H["legends"][:6]:
    deeds = "; ".join(fg["deeds"][:2])
    story += [Paragraph(f"<b>{fg['name']} {fg['title']}</b> "
        f"({rr(fg['race']) if fg['race'] else '—'}{', р. '+str(fg['birth']) if fg['birth']>0 else ''}): {deeds}.", small)]

story += [Spacer(1,4*mm), rule(GOLD,1.0)]
# data-driven closing arc
_gr = H.get("greatestRealms", [])
_big = _gr[0] if _gr else None
_eras_names = [e["name"] for e in H["eras"]]
_darks = sum(1 for e in H["eras"] if "Long Night" in e["name"])
arc = "Большая дуга. "
if _eras_names:
    arc += f"Мир прошёл путь от «{_eras_names[0]}» до «{_eras_names[-1]}»"
    if _darks>0:
        arc += f", пережив {_darks} " + ("Долгий Мрак" if _darks==1 else "Долгих Мрака" if _darks<5 else "Долгих Мраков")
    arc += ". "
if _big:
    arc += (f"Величайшей державой всех времён стал <b>{_big['name']}</b> "
            f"(раса {rr(_big['race'])}, пик {_big['peakHexes']} гексов, "
            f"{_big['founded']}–{_big['ended'] if _big['ended']>=0 else 'ныне'}). ")
arc += (f"К {H['finalYear']}-му году живых вер осталось: {H['livingFaiths']}, "
        f"и стоят {H['realmsStanding']} держав — итог ста веков подъёмов, войн и тёмных времён.")
story += [Paragraph(arc, bodyJ)]

def footer(canvas, d):
    canvas.saveState()
    canvas.setFont("DJ", 7.5); canvas.setFillColor(colors.HexColor("#8a8276"))
    canvas.drawString(18*mm, 9*mm, f"Хроника мира · сид {seed}")
    canvas.drawRightString(A4[0]-18*mm, 9*mm, f"стр. {d.page}")
    canvas.setStrokeColor(LINE); canvas.setLineWidth(0.4)
    canvas.line(18*mm, 12*mm, A4[0]-18*mm, 12*mm)
    canvas.restoreState()

doc.build(story, onFirstPage=footer, onLaterPages=footer)
print("wrote", outpdf)
