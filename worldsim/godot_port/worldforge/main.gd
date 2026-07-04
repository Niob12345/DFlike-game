extends Control
# =====================================================================
#  Worldforge — демо-игра (Godot 4).
#  Меню настроек мира  ->  Worldforge.generate(map, seed, years, director)
#  ->  мировой вид: карта стран по годам (скраббер) + энциклопедия с
#      кликабельными странами/правителями. Один сид -> один и тот же мир.
#
#  Версия по логике semver: MAJOR.MINOR.PATCH.
#   0.1 порт-движок · 0.2 карта-во-времени · 0.3 дороги/маршруты/этногенез ·
#   0.4 десктоп .exe + история по годам + хук локальной карты (hex_info) ·
#   0.5 локальная гекс-карта высадки (плоскость; задел под раскопки/3D) ·
#   0.6 рельефная глобальная карта (биомы/реки) с зумом и слоями +
#       реалистичные средневековые территории стран ·
#   0.6.1 чёткие гексы при зуме (nearest), поглощение анклавов (без «дыр» в странах) ·
#   0.7 настоящие гексы 1:1 с HTML + выделение, масштаб территорий, ускорение ·
#   0.8 ГЕНЕРАЦИЯ мира из всех HTML-настроек (C++-порт), логичные города (имя/
#       возраст/«Древний»), разреженные дороги (суша) и маршруты, отдельная
#       вкладка «Хроника мира» с навигацией по годам и художественной прозой,
#       компактные территории без «линий».
#   0.9 чистка карты от нитей-усиков и мелких племён (показ), долгоживущие города
#       (мимолётные станы скрыты), климат-события из настроек (ледниковья/засухи),
#       второе окно «лента эпох/катастроф/войн» с датами, генерация: блокировки
#       настроек, две кнопки (заданные/случайные), мин/макс высоты, размер «малый».
#   0.10 полная инфо-панель гекса слева (биом/климат/осадки/почва/магия/недра/
#        регионы/река/город — паритет с HTML), реки видны (классы по перцентилям),
#        тематические слои карты (температура/влажность/плодородие/магия), история
#        года теперь с войнами и летописью, доп. слои генератора (регионы/магия/
#        берега/сезоны/поселения/течения) и их экспорт.
#   0.11 карта 1:1 с HTML: точная палитра 40 биомов, ПОДПИСИ объектов (океаны/
#        материки/хребты/реки), вершины и вулканы значками, тумблер «Названия»;
#        средневековый распад сверхимперий (престолонаследный раздел), летопись
#        года сгруппирована по темам (без «простыни»).
#  Код держим модульным (отдельные _build_*/_render_*/_on_*) для дальнейшего
#  расширения: новые вкладки/панели добавляются как самостоятельные функции.
# =====================================================================
const VERSION := "0.11.0"

const TONES := {
	"creation": Color("6fcaa6"), "gods": Color("d8b24a"), "myth": Color("a98be0"),
	"heroes": Color("d8694e"), "iron": Color("8fa3b8"), "night": Color("5b6fa6"),
	"rebirth": Color("74c98a"), "golden": Color("e3b256"), "neutral": Color("b9ad8e"),
}
const INK := Color("15121f")
const GOLD := Color("cba45a")
const VELLUM := Color("ece3cf")
const CRIMSON := Color("d07a86")
const MUTED := Color("9387ac")

var wf                              # экземпляр расширения Worldforge (или null)
var maps := []                      # [{name, path}]
var data: Dictionary = {}           # последняя сгенерированная история

# меню
var seed_spin: SpinBox
var years_spin: SpinBox
var map_option: OptionButton
var director_check: CheckBox
var status: Label
var menu_root: Control

# генерация нового мира (паритет с HTML-настройками)
var gen_mode_check: CheckBox        # включить генерацию своей карты
var gen_panel: VBoxContainer        # контейнер настроек генерации
var gen_seed: LineEdit              # строковый сид мира (как в HTML)
var gen_size: OptionButton          # размер карты (small/medium/large)
var gen_sliders := {}               # key -> HSlider (все «константы» мира)
var gen_locks := {}                 # key -> CheckBox ( не менять при случайных)
var gen_clim := {}                  # clim_key -> CheckBox (типы климат-событий)
var gen_minalt: HSlider             # мин. глубина океана, м
var gen_maxalt: HSlider             # макс. высота пика, м
var last_world_generated := false   # последний мир создан генератором (для «Сохранить мир»)

# мировой вид
var world_root: Control
var map_tex: TextureRect
var year_slider: HSlider
var year_label: Label
var enc: RichTextLabel          # энциклопедия / описание
var detail: RichTextLabel       # карточка выбранной сущности
var play_btn: Button
var playing := false
var play_accum := 0.0

# декодированная карта
var mw := 0
var mh := 0
var terrain: PackedInt32Array       # 0 океан / 1 суша
var realm_colors := {}              # id(String) -> Color
var frames := []                    # [{y:int, owner:PackedInt32Array}]
var cities := []
var states_by_id := {}              # id -> state Dictionary
var figs_by_id := {}                # id -> legend Dictionary
var cur_frame := -1
var tex_cache := {}                 # frame_index -> ImageTexture
var selected_state := -1
var enc_mode := "overview"          # "overview" | "year" — режим левой панели
var overview_btn: Button
var year_mode_btn: Button

# отдельная вкладка «Хроника мира» (без карты): ползунок + шаговые кнопки + проза
var history_root: Control
var hist_text: RichTextLabel
var hist_events: RichTextLabel      # правое окно: лента протяжённых событий
var hist_year_edit: LineEdit
var hist_slider: HSlider
var hist_year := 0
var hist_literary := true           # художественное оформление (вкл по умолчанию)

# плавающая панель инфо о гексе (слева над картой), как в HTML
var hex_panel: PanelContainer
var hex_rich: RichTextLabel

# локальная карта («высадка»)
const LOCAL_SIZE := 32              # 32×32 ячеек — баланс детализации/производительности
var last_hex := Vector2i(-1, -1)    # последний выбранный гекс (для высадки)
var local_root: Control
var local_canvas                    # LocalCanvas (рисует гекс-плоскость)

# глобальная карта (как в HTML): рельеф/политика + слои + зум/панорама
var map_canvas                      # MapCanvas (зум/панорама/слои)
var map_view := "terrain"           # "terrain" | "political"
var biome: PackedInt32Array         # биом на гекс
var elevb: PackedByteArray          # высота 0..255 на гекс
var lay_temp: PackedByteArray       # слои карты (температура/влажность/плодородие/магия)
var lay_moist: PackedByteArray
var lay_fert: PackedByteArray
var lay_magic: PackedByteArray
var terrain_layer := "biome"        # активный слой рельефной карты
var map_features := []              # именованные объекты (океаны/материки/хребты/реки)
var map_peaks := []                 # именные вершины
var map_volcanoes := []             # вулканы (со статусом)
var rivers: PackedInt32Array        # класс реки 0..3 на гекс
var biome_names := []
var roads := []
var routes := []
var tribes_terr: PackedInt32Array
var tribes_list := []
var terrain_img: Image              # кэш рельефной подложки
var pol_img_cache := {}             # frame_index -> Image (политическая подложка)

# ---------------------------------------------------------------- ready
func _ready() -> void:
	var bg := ColorRect.new(); bg.color = INK; bg.set_anchors_preset(Control.PRESET_FULL_RECT); add_child(bg)
	_build_menu()
	if ClassDB.class_exists("Worldforge"):
		wf = ClassDB.instantiate("Worldforge")
		status.text = "Engine: " + str(wf.engine_version())
	else:
		status.text = "Расширение Worldforge не загружено — соберите его (см. GODOT_BUILD_RU.md)."
	_discover_maps()
	_build_version_badge()

# маленькая версия в правом-нижнем углу (поверх всего)
func _build_version_badge() -> void:
	var v := Label.new()
	v.text = "Worldforge v" + VERSION
	v.add_theme_color_override("font_color", MUTED)
	v.add_theme_font_size_override("font_size", 11)
	v.set_anchors_preset(Control.PRESET_BOTTOM_RIGHT)
	v.grow_horizontal = Control.GROW_DIRECTION_BEGIN
	v.grow_vertical = Control.GROW_DIRECTION_BEGIN
	v.position = Vector2(-148, -22)
	v.mouse_filter = Control.MOUSE_FILTER_IGNORE
	v.z_index = 100
	add_child(v)

func _process(delta: float) -> void:
	if playing and world_root and world_root.visible and frames.size() > 1:
		play_accum += delta
		if play_accum >= 0.6:
			play_accum = 0.0
			var y := int(year_slider.value) + int(max(1, years_total() / 60))
			if y > years_total(): y = 0
			year_slider.value = y

# ---------------------------------------------------------------- МЕНЮ
func _build_menu() -> void:
	menu_root = VBoxContainer.new()
	menu_root.set_anchors_preset(Control.PRESET_FULL_RECT)
	menu_root.add_theme_constant_override("separation", 0)
	add_child(menu_root)

	var pad := MarginContainer.new()
	pad.size_flags_vertical = Control.SIZE_EXPAND_FILL
	for s in ["margin_left","margin_right","margin_top","margin_bottom"]:
		pad.add_theme_constant_override(s, 40)
	menu_root.add_child(pad)

	var scroll := ScrollContainer.new()
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	pad.add_child(scroll)

	var col := VBoxContainer.new()
	col.add_theme_constant_override("separation", 14)
	col.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	scroll.add_child(col)

	var title := Label.new(); title.text = "WORLDFORGE"
	title.add_theme_color_override("font_color", GOLD); title.add_theme_font_size_override("font_size", 40)
	col.add_child(title)
	var sub := Label.new(); sub.text = "Кузница миров — настройте параметры и выкуйте историю"
	sub.add_theme_color_override("font_color", MUTED); col.add_child(sub)

	col.add_child(_sep())

	# карта
	col.add_child(_row_label("Глобальная карта"))
	map_option = OptionButton.new(); col.add_child(map_option)
	map_option.item_selected.connect(func(_i): if gen_mode_check and gen_mode_check.button_pressed: _sync_gen_size())

	# сид + рандом
	var seedrow := HBoxContainer.new(); seedrow.add_theme_constant_override("separation", 10)
	seedrow.add_child(_row_label("Сид мира"))
	seed_spin = SpinBox.new(); seed_spin.min_value = 0; seed_spin.max_value = 999999999; seed_spin.value = 271828
	seedrow.add_child(seed_spin)
	var rnd := Button.new(); rnd.text = "Случайный"; rnd.pressed.connect(func(): seed_spin.value = randi() % 999999999)
	seedrow.add_child(rnd)
	col.add_child(seedrow)

	# годы 0..10000
	col.add_child(_row_label("Лет симуляции (0–10000)"))
	years_spin = SpinBox.new(); years_spin.min_value = 0; years_spin.max_value = 10000; years_spin.step = 100; years_spin.value = 10000
	col.add_child(years_spin)

	# режиссёр
	director_check = CheckBox.new(); director_check.text = "Режиссёр истории (мягкая ритмика эпох)"; director_check.button_pressed = true
	director_check.add_theme_color_override("font_color", VELLUM)
	col.add_child(director_check)

	col.add_child(_sep())

	# ── ГЕНЕРАЦИЯ НОВОГО МИРА: все «константы» из HTML ──────────────────
	gen_mode_check = CheckBox.new()
	gen_mode_check.text = "Создать НОВЫЙ мир (свои параметры рельефа)"
	gen_mode_check.add_theme_color_override("font_color", GOLD)
	# при включении генерации переносим выбранный в списке размер карты в настройки,
	# чтобы «Большая» из привычного списка не превращалась в среднюю при генерации.
	gen_mode_check.toggled.connect(func(on): gen_panel.visible = on; map_option.disabled = on; if on: _sync_gen_size())
	col.add_child(gen_mode_check)

	gen_panel = VBoxContainer.new()
	gen_panel.add_theme_constant_override("separation", 7)
	gen_panel.visible = false
	col.add_child(gen_panel)

	gen_panel.add_child(_row_label("Сид мира (любой текст)"))
	var sr := HBoxContainer.new(); sr.add_theme_constant_override("separation", 8)
	gen_seed = LineEdit.new(); gen_seed.text = "aurora-7"; gen_seed.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	sr.add_child(gen_seed)
	var rs := Button.new(); rs.text = "новый"; rs.tooltip_text = "Случайный сид"
	rs.pressed.connect(func(): gen_seed.text = _rand_seed())
	sr.add_child(rs); gen_panel.add_child(sr)

	gen_panel.add_child(_row_label("Размер карты"))
	gen_size = OptionButton.new()
	gen_size.add_item("Малая (160×96)"); gen_size.add_item("Средняя (280×168)"); gen_size.add_item("Большая (500×300)")
	gen_size.selected = 1
	gen_panel.add_child(gen_size)

	# группы ползунков (label, key, min, max, default, step)
	_gen_group("Суша и океан", [
		["Уровень моря", "seaLevel", 0, 100, 50, 1],
		["Число материков", "continents", 1, 8, 4, 1],
		["Изрезанность берегов", "coastline", 0, 100, 55, 1],
		["Перепады глубин океана", "oceanDepth", 0, 100, 50, 1],
	])
	# мин. глубина / макс. высота в метрах (как в HTML — числовые «константы»)
	_gen_slider("Мин. глубина океана, м", "minAlt", -15000, -3000, -11000, 100)
	gen_minalt = gen_sliders["minAlt"]
	_gen_slider("Макс. высота пика, м", "maxAlt", 3000, 12000, 8849, 50)
	gen_maxalt = gen_sliders["maxAlt"]
	_gen_group("Тектоника и горы", [
		["Тектоническая активность", "tectonics", 0, 100, 50, 1],
		["Горность", "mountains", 0, 100, 60, 1],
		["Вулканизм (горячие точки)", "volcanism", 0, 100, 40, 1],
		["Эрозия (возраст рельефа)", "erosion", 0, 100, 45, 1],
		["Именных вершин", "peaks", 0, 40, 10, 1],
		["Вулканы (число)", "volcanoes", 0, 100, 35, 1],
	])
	_gen_group("Острова", [
		["Океанические острова", "islands", 0, 100, 45, 1],
		["Архипелаги", "archipelago", 0, 100, 50, 1],
		["Прибрежные островки", "coastIslets", 0, 100, 45, 1],
	])
	_gen_group("Климат и воды", [
		["Средняя T мира, °C", "temperature", -50, 50, 0, 1],
		["Влажность / осадки", "humidity", 0, 100, 50, 1],
		["Плотность рек", "rivers", 0, 100, 50, 1],
		["Плотность озёр", "lakes", 0, 100, 50, 1],
	])
	_gen_group("Магия и мораль", [
		["Магический фон", "magic", 0, 100, 35, 1],
		["Доброе / Злое равновесие", "alignment", 0, 100, 50, 1],
	])
	# климат-события (как в HTML): какие катастрофы МОГУТ случиться в истории
	var ch := Label.new(); ch.text = "· Климат-события (что может случиться)"
	ch.add_theme_color_override("font_color", CRIMSON); ch.add_theme_font_size_override("font_size", 12)
	gen_panel.add_child(ch)
	var climrows := [["Ледниковый период","clim_ice_age"],["Великое потепление","clim_warming"],
		["Импактная зима","clim_impact_winter"],["Вулканическая зима","clim_volcanic_winter"],
		["Великая засуха","clim_megadrought"],["Плювиал (дожди)","clim_pluvial"],
		["Всплеск маны","clim_mana_surge"],["Великая зима","clim_grand_winter"]]
	var climgrid := GridContainer.new(); climgrid.columns = 2; gen_panel.add_child(climgrid)
	for cr in climrows:
		var cb := CheckBox.new(); cb.text = cr[0]; cb.button_pressed = true
		cb.add_theme_color_override("font_color", VELLUM); cb.add_theme_font_size_override("font_size", 11)
		climgrid.add_child(cb); gen_clim[cr[1]] = cb

	# ДВЕ кнопки генерации: с заданными настройками и со случайными
	gen_panel.add_child(_sep())
	var genbar := HBoxContainer.new(); genbar.add_theme_constant_override("separation", 8)
	var gen_given := Button.new(); gen_given.text = "Сгенерировать (заданные)"
	gen_given.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gen_given.tooltip_text = "Создать мир с текущими настройками"
	gen_given.pressed.connect(_on_generate)
	var gen_rand := Button.new(); gen_rand.text = "Случайный мир"
	gen_rand.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gen_rand.tooltip_text = "Случайные настройки (кроме ), затем генерация"
	gen_rand.pressed.connect(func(): _randomize_gen(); _on_generate())
	genbar.add_child(gen_given); genbar.add_child(gen_rand)
	gen_panel.add_child(genbar)
	# рандомизация настроек БЕЗ создания мира (только меняет ползунки)
	var gen_roll := Button.new(); gen_roll.text = "Случайные настройки (без генерации)"
	gen_roll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	gen_roll.tooltip_text = "Перемешать параметры мира (кроме ), мир НЕ создаётся"
	gen_roll.pressed.connect(func(): _randomize_gen(); status.text = "Настройки случайны. Нажмите «Сгенерировать», когда готовы.")
	gen_panel.add_child(gen_roll)

	col.add_child(_sep())

	# Кнопка для режима ГОТОВОЙ карты (когда генерация выключена)
	var gen := Button.new(); gen.text = "Сгенерировать мир"
	gen.add_theme_font_size_override("font_size", 20); gen.pressed.connect(_on_generate)
	col.add_child(gen)

	status = Label.new(); status.add_theme_color_override("font_color", MUTED)
	col.add_child(status)

func _sep() -> Control:
	var s := ColorRect.new(); s.color = Color("332b48"); s.custom_minimum_size = Vector2(0, 1); return s

func _row_label(t: String) -> Label:
	var l := Label.new(); l.text = t; l.add_theme_color_override("font_color", MUTED); return l

# группа ползунков генерации в gen_panel
func _gen_group(title: String, rows: Array) -> void:
	var h := Label.new(); h.text = "· " + title
	h.add_theme_color_override("font_color", CRIMSON); h.add_theme_font_size_override("font_size", 12)
	gen_panel.add_child(h)
	for r in rows:
		_gen_slider(r[0], r[1], r[2], r[3], r[4], r[5])

# один именованный ползунок; значение показывается рядом и обновляется на лету
func _gen_slider(label: String, key: String, lo: float, hi: float, val: float, step: float) -> void:
	var row := HBoxContainer.new(); row.add_theme_constant_override("separation", 8)
	row.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	var lbl := Label.new(); lbl.text = label; lbl.custom_minimum_size = Vector2(200, 0)
	lbl.add_theme_color_override("font_color", VELLUM); lbl.add_theme_font_size_override("font_size", 12)
	row.add_child(lbl)
	var sld := HSlider.new(); sld.min_value = lo; sld.max_value = hi; sld.step = step; sld.value = val
	sld.size_flags_horizontal = Control.SIZE_EXPAND_FILL; sld.custom_minimum_size = Vector2(150, 0)
	row.add_child(sld)
	var vl := Label.new(); vl.text = str(int(val)); vl.custom_minimum_size = Vector2(40, 0)
	vl.add_theme_color_override("font_color", GOLD)
	sld.value_changed.connect(func(v): vl.text = str(int(v)))
	row.add_child(vl)
	var lock := CheckBox.new(); lock.text = ""; lock.tooltip_text = "Не менять при «Случайном мире»"
	row.add_child(lock)
	gen_panel.add_child(row)
	gen_sliders[key] = sld
	gen_locks[key] = lock

# перенести размер выбранной готовой карты в выпадающий размер генерации
func _sync_gen_size() -> void:
	if gen_size == null or maps.is_empty(): return
	var nm := str(maps[map_option.selected].name).to_lower()
	if nm.contains("large"): gen_size.selected = 2
	elif nm.contains("small"): gen_size.selected = 0
	elif nm.contains("medium"): gen_size.selected = 1

func _rand_seed() -> String:
	var syl := ["aur","kor","vel","tha","mor","aer","dra","sol","bryn","cael","tor","ish","zan","mei","rho","xan","nor","fjor","sten","vald"]
	return syl[randi() % syl.size()] + syl[randi() % syl.size()] + "-" + str(randi() % 100)

func _randomize_gen() -> void:
	# случайные настройки, КРОМЕ заблокированных ()
	if not (gen_locks.has("__seed") and gen_locks["__seed"].button_pressed):
		gen_seed.text = _rand_seed()
	gen_size.selected = randi() % 3
	for key in gen_sliders:
		var lk = gen_locks.get(key, null)
		if lk != null and lk.button_pressed: continue   # заблокировано — не трогаем
		var s: HSlider = gen_sliders[key]
		s.value = randf_range(s.min_value, s.max_value)

# ---------------------------------------------------- карты
func _discover_maps() -> void:
	maps.clear(); map_option.clear()
	var dir := DirAccess.open("res://map")
	if dir:
		dir.list_dir_begin()
		var fn := dir.get_next()
		while fn != "":
			if fn.ends_with(".world"):
				maps.append({"name": fn, "path": _ensure_on_disk("res://map/" + fn)})
				map_option.add_item(_map_label(fn))
			fn = dir.get_next()
	if maps.is_empty():
		status.text = "Не найдены карты res://map/*.world (скопируйте их из map/)."

func _map_label(fn: String) -> String:
	if fn.contains("large"): return "Большая (500×300) — " + fn
	if fn.contains("medium"): return "Средняя (280×168) — " + fn
	if fn.contains("modular"): return "Модульная — " + fn
	return fn

func _ensure_on_disk(res_path: String) -> String:
	var dst := "user://" + res_path.get_file()
	if not FileAccess.file_exists(dst):
		var bytes := FileAccess.get_file_as_bytes(res_path)
		if bytes.size() > 0:
			var f := FileAccess.open(dst, FileAccess.WRITE)
			if f: f.store_buffer(bytes); f.close()
	return ProjectSettings.globalize_path(dst)

# ---------------------------------------------------- ГЕНЕРАЦИЯ
func _on_generate() -> void:
	if wf == null: status.text = "Расширение не загружено."; return
	var years := int(years_spin.value)
	var use_dir := director_check.button_pressed
	var t0 := Time.get_ticks_msec()
	if gen_mode_check.button_pressed:
		# СОБСТВЕННЫЙ мир: построить рельеф по параметрам, затем симулировать историю
		var settings := {}
		settings["seed"] = gen_seed.text if gen_seed.text.strip_edges() != "" else "aurora-7"
		settings["size"] = ["small", "medium", "large"][gen_size.selected]
		for key in gen_sliders:
			settings[key] = (gen_sliders[key] as HSlider).value
		for ckey in gen_clim:
			settings[ckey] = (gen_clim[ckey] as CheckBox).button_pressed
		settings["years"] = years
		settings["director"] = use_dir
		status.text = "Генерация рельефа + симуляция %d лет…" % years
		await get_tree().process_frame
		data = wf.generate_world(settings)
		last_world_generated = true
	else:
		if maps.is_empty(): status.text = "Нет карты."; return
		var map_path: String = maps[map_option.selected].path
		var seed := int(seed_spin.value)
		status.text = "Симуляция %d лет…" % years
		await get_tree().process_frame
		data = wf.generate(map_path, seed, years, use_dir)
		last_world_generated = false
	var dt := Time.get_ticks_msec() - t0
	if data == null or (data is Dictionary and data.has("error")):
		status.text = str(data["error"]) if (data is Dictionary and data.has("error")) else "Ошибка генерации."
		return
	status.text = "Готово за %d мс." % dt
	_decode_map()
	_build_world()
	menu_root.visible = false

func years_total() -> int:
	return int((data.get("meta", {}) as Dictionary).get("years", 1))

# ---------------------------------------------------- ДЕКОД КАРТЫ
func _decode_rle(arr) -> PackedInt32Array:
	var out := PackedInt32Array()
	var a: Array = arr
	var i := 0
	while i < a.size() - 1:
		var v := int(a[i]); var c := int(a[i + 1])
		for j in c: out.append(v)
		i += 2
	return out

func _decode_map() -> void:
	tex_cache.clear(); frames.clear(); realm_colors.clear(); states_by_id.clear(); figs_by_id.clear()
	pol_img_cache.clear(); terrain_img = null
	var m: Dictionary = data.get("map", {})
	mw = int(m.get("w", 0)); mh = int(m.get("h", 0))
	terrain = _decode_rle(m.get("terrain", []))
	biome = _decode_rle(m.get("biome", []))
	rivers = _decode_rle(m.get("rivers", []))
	elevb = m.get("elev", PackedByteArray())
	lay_temp = m.get("temp", PackedByteArray())
	lay_moist = m.get("moist", PackedByteArray())
	lay_fert = m.get("fert", PackedByteArray())
	lay_magic = m.get("magic", PackedByteArray())
	map_features = m.get("features", [])
	map_peaks = m.get("peaks", [])
	map_volcanoes = m.get("volcanoes", [])
	biome_names = m.get("biomeNames", [])
	roads = m.get("roads", [])
	routes = m.get("routes", [])
	tribes_list = (m.get("tribes", {}) as Dictionary).get("list", [])
	var terr_rle = (m.get("tribes", {}) as Dictionary).get("territory", [])
	tribes_terr = _decode_rle(terr_rle) if terr_rle else PackedInt32Array()
	for k in (m.get("realmColors", {}) as Dictionary).keys():
		realm_colors[str(k)] = Color.html(str((m["realmColors"] as Dictionary)[k]))
	for fr in (m.get("frames", []) as Array):
		frames.append({"y": int(fr["y"]), "owner": _decode_rle(fr["rle"])})
	cities = m.get("cities", [])
	for s in (data.get("states", []) as Array):
		states_by_id[int(s["id"])] = s
	for f in (data.get("legends", []) as Array):
		figs_by_id[int(f["id"])] = f
	cur_frame = -1

# палитра биомов по id (стабильна для формата .world)
# ТОЧНАЯ палитра биомов из HTML-генератора (BIOME[].c, все 40 записей 1:1)
const BIOME_COLS := [
	Color("d6e1e6"), Color("34b8a4"), Color("1d6f68"), Color("2f86a0"), Color("236c8c"),
	Color("184a6a"), Color("123a55"), Color("0d2a42"), Color("081d30"), Color("2f6f8f"),
	Color("5d7d56"), Color("f1f5f7"), Color("cbc9c0"), Color("aab9ad"), Color("93a78f"),
	Color("8aa06f"), Color("8b8478"), Color("355d44"), Color("b8b08a"), Color("bcbd6a"),
	Color("4e8a44"), Color("2c6a45"), Color("9aa64f"), Color("ddca7d"), Color("c6a63f"),
	Color("b6bf57"), Color("6fa238"), Color("4a9a36"), Color("1f7a32"), Color("3f7048"),
	Color("dcd6bf"), Color("eed286"), Color("bd9c6e"), Color("46ad60"), Color("a8693f"),
	Color("7e9b80"), Color("a6ba5c"), Color("43997a"), Color("75814e"), Color("99a06a"),
]
func _biome_color(bid: int) -> Color:
	return BIOME_COLS[bid] if bid >= 0 and bid < BIOME_COLS.size() else Color(0.4, 0.4, 0.4)

# цвет одного гекса для векторной отрисовки (рельеф/политика) — как в подложках
func map_hex_color(i: int, pol: bool, owner) -> Color:
	var ocean := i < terrain.size() and terrain[i] == 0
	if not pol:
		var bid := int(biome[i]) if i < biome.size() else 0
		var col := _biome_color(bid)
		if not ocean:
			var e := (float(elevb[i]) / 255.0) if i < elevb.size() else 0.5
			var t := (e - 0.57) * 1.4
			col = col.lightened(clampf(t, 0.0, 0.4)) if t > 0.0 else col.darkened(clampf(-t, 0.0, 0.3))
			if i < rivers.size() and rivers[i] >= 1: col = col.lerp(Color("2f6aa6"), (0.3 if int(rivers[i])==1 else (0.55 if int(rivers[i])==2 else 0.8)))
		return col
	if ocean: return Color(0.06, 0.08, 0.11)
	var e2 := (float(elevb[i]) / 255.0) if i < elevb.size() else 0.5
	var g := 0.22 + clampf((e2 - 0.57) * 0.9, -0.1, 0.4)
	var col2 := Color(g, g, g * 0.96)
	if owner != null and i < owner.size() and owner[i] >= 0:
		var rc = realm_colors.get(str(owner[i]), null)
		if rc != null: col2 = col2.lerp(rc, 0.72)
	return col2

# цвет ячейки для тематического слоя (температура/влажность/плодородие/магия)
func _layer_color(lay: PackedByteArray, i: int, kind: String) -> Color:
	var v := (float(lay[i]) / 255.0) if i < lay.size() else 0.0
	match kind:
		"temp":   # синий(холод) → красный(жар)
			return Color(0.15, 0.3, 0.8).lerp(Color(0.85, 0.2, 0.15), v)
		"moist":  # песочный(сухо) → сине-зелёный(влажно)
			return Color(0.78, 0.72, 0.45).lerp(Color(0.15, 0.45, 0.6), v)
		"fert":   # бледный → насыщенно-зелёный
			return Color(0.55, 0.52, 0.4).lerp(Color(0.2, 0.65, 0.25), v)
		"magic":  # 0..0.5 зло(красный) · 0.5 нейтр(серый) · 1 добро(бирюза)
			if v < 0.5: return Color(0.45, 0.45, 0.45).lerp(Color(0.85, 0.25, 0.4), (0.5 - v) * 2)
			return Color(0.45, 0.45, 0.45).lerp(Color(0.3, 0.82, 0.66), (v - 0.5) * 2)
	return Color(0.3, 0.3, 0.3)

# рельефная подложка: биом + тень по высоте + ocean по биому; реки синим.
# Либо тематический слой (температура/влажность/плодородие/магия).
func _build_terrain_image() -> Image:
	if terrain_img != null: return terrain_img
	var img := Image.create_empty(mw, mh, false, Image.FORMAT_RGB8)
	var lay := terrain_layer
	for i in (mw * mh):
		var is_ocean := i < terrain.size() and terrain[i] == 0
		var col: Color
		if lay != "biome" and not is_ocean:
			var src: PackedByteArray = lay_temp if lay == "temp" else (lay_moist if lay == "moist" else (lay_fert if lay == "fert" else lay_magic))
			col = _layer_color(src, i, lay)
		else:
			var bid := int(biome[i]) if i < biome.size() else 0
			col = _biome_color(bid)
			if not is_ocean:
				var e := (float(elevb[i]) / 255.0) if i < elevb.size() else 0.5
				var t := (e - 0.57) * 1.4
				col = col.lightened(clampf(t, 0.0, 0.4)) if t > 0 else col.darkened(clampf(-t, 0.0, 0.3))
				if i < rivers.size() and rivers[i] >= 1:
					var rc := int(rivers[i])
					var amt := 0.35 if rc == 1 else (0.6 if rc == 2 else 0.85)
					col = col.lerp(Color("2f6aa6"), amt)
		img.set_pixel(i % mw, i / mw, col)
	terrain_img = img
	return img

# политическая подложка для кадра: серый рельеф + цвет державы
func _build_political_image(fi: int) -> Image:
	if pol_img_cache.has(fi): return pol_img_cache[fi]
	var owner: PackedInt32Array = frames[fi]["owner"]
	var img := Image.create_empty(mw, mh, false, Image.FORMAT_RGB8)
	for i in (mw * mh):
		var col: Color
		if i < terrain.size() and terrain[i] == 0:
			col = Color(0.06, 0.08, 0.11)
		else:
			var e := (float(elevb[i]) / 255.0) if i < elevb.size() else 0.5
			var g := 0.22 + clampf((e - 0.57) * 0.9, -0.1, 0.4)
			col = Color(g, g, g * 0.96)
			if i < owner.size() and owner[i] >= 0:
				var rc = realm_colors.get(str(owner[i]), null)
				if rc != null: col = (col as Color).lerp(rc, 0.72)
		img.set_pixel(i % mw, i / mw, col)
	pol_img_cache[fi] = img
	return img

func _frame_index_for_year(year: int) -> int:
	var idx := 0
	for i in frames.size():
		if int(frames[i]["y"]) <= year: idx = i
		else: break
	return idx

# ---------------------------------------------------- МИРОВОЙ ВИД
func _build_world() -> void:
	if world_root: world_root.queue_free()
	world_root = VBoxContainer.new()
	world_root.set_anchors_preset(Control.PRESET_FULL_RECT)
	world_root.add_theme_constant_override("separation", 0)
	add_child(world_root)

	# верхняя панель управления
	var bar := PanelContainer.new()
	var bs := StyleBoxFlat.new(); bs.bg_color = Color("1c1830")
	bs.content_margin_left = 14; bs.content_margin_right = 14; bs.content_margin_top = 8; bs.content_margin_bottom = 8
	bar.add_theme_stylebox_override("panel", bs); world_root.add_child(bar)
	var hb := HBoxContainer.new(); hb.add_theme_constant_override("separation", 12); bar.add_child(hb)

	var back := Button.new(); back.text = "← Меню"; back.pressed.connect(func(): world_root.visible = false; menu_root.visible = true; if hex_panel: hex_panel.visible = false); hb.add_child(back)
	var _meta: Dictionary = data.get("meta", {})
	var ttl := Label.new(); ttl.text = "Хроника сида %s · карта %d×%d" % [str(_meta.get("seed", 0)), int(_meta.get("width", mw)), int(_meta.get("height", mh))]
	ttl.add_theme_color_override("font_color", GOLD); ttl.add_theme_font_size_override("font_size", 18); hb.add_child(ttl)

	hb.add_child(_row_label("Год"))
	year_label = Label.new(); year_label.add_theme_color_override("font_color", VELLUM); year_label.custom_minimum_size = Vector2(64, 0); hb.add_child(year_label)
	year_slider = HSlider.new(); year_slider.min_value = 0; year_slider.max_value = years_total(); year_slider.step = 1
	year_slider.value = years_total(); year_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL; year_slider.custom_minimum_size = Vector2(240, 0)
	year_slider.value_changed.connect(func(_v): _on_year_changed()); hb.add_child(year_slider)
	play_btn = Button.new(); play_btn.text = ">"; play_btn.pressed.connect(_toggle_play); hb.add_child(play_btn)

	var hist_btn := Button.new(); hist_btn.text = "Хроника мира"; hist_btn.tooltip_text = "Отдельная вкладка истории (без карты)"; hist_btn.pressed.connect(_open_history); hb.add_child(hist_btn)
	var save_btn := Button.new(); save_btn.text = "Сохранить историю"; save_btn.pressed.connect(_on_save); hb.add_child(save_btn)
	var saveworld_btn := Button.new(); saveworld_btn.text = "Сохранить мир"; saveworld_btn.tooltip_text = "Сохранить карту (.world) и историю в папку worlds/"; saveworld_btn.pressed.connect(_on_save_world); hb.add_child(saveworld_btn)

	# тело: карта | энциклопедия
	var split := HSplitContainer.new(); split.size_flags_vertical = Control.SIZE_EXPAND_FILL; split.split_offset = 640
	world_root.add_child(split)

	# левая часть: панель слоёв + холст карты (зум/панорама)
	var mapcol := VBoxContainer.new(); mapcol.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	mapcol.add_theme_constant_override("separation", 0); split.add_child(mapcol)

	var mapwrap := PanelContainer.new()
	var ms := StyleBoxFlat.new(); ms.bg_color = Color("0c0a14"); mapwrap.add_theme_stylebox_override("panel", ms)
	mapwrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL; mapwrap.size_flags_vertical = Control.SIZE_EXPAND_FILL
	map_canvas = MapCanvas.new()
	map_canvas.owner_main = self; map_canvas.clip_contents = true
	# ЧЁТКИЕ ГЕКСЫ при зуме (как в HTML): nearest-neighbor вместо размывающей линейной
	map_canvas.texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	map_canvas.size_flags_horizontal = Control.SIZE_EXPAND_FILL; map_canvas.size_flags_vertical = Control.SIZE_EXPAND_FILL

	var layerbar := HBoxContainer.new(); layerbar.add_theme_constant_override("separation", 6)
	var t_terr := Button.new(); t_terr.text = "Рельеф"; t_terr.toggle_mode = true; t_terr.button_pressed = true
	var t_pol := Button.new(); t_pol.text = "Политическая"; t_pol.toggle_mode = true
	t_terr.pressed.connect(func(): _set_map_view("terrain", t_terr, t_pol))
	t_pol.pressed.connect(func(): _set_map_view("political", t_terr, t_pol))
	layerbar.add_child(t_terr); layerbar.add_child(t_pol)
	# выбор ТЕМАТИЧЕСКОГО слоя рельефной карты (как в HTML)
	var lay_opt := OptionButton.new()
	lay_opt.add_item("Биомы"); lay_opt.add_item("Температура"); lay_opt.add_item("Влажность"); lay_opt.add_item("Плодородие"); lay_opt.add_item("Магия")
	lay_opt.tooltip_text = "Тематический слой рельефной карты"
	var laykeys := ["biome", "temp", "moist", "fert", "magic"]
	lay_opt.item_selected.connect(func(idx):
		terrain_layer = laykeys[idx]
		if map_view != "terrain": _set_map_view("terrain", t_terr, t_pol)
		else: terrain_img = null; _refresh_map_base())
	layerbar.add_child(lay_opt); layerbar.add_child(VSeparator.new())
	var mk_tog := func(txt: String, key: String, on: bool) -> void:
		var b := Button.new(); b.text = txt; b.toggle_mode = true; b.button_pressed = on
		b.toggled.connect(func(v): map_canvas.set(key, v); map_canvas.queue_redraw())
		layerbar.add_child(b)
	mk_tog.call("Названия", "show_labels", true)
	mk_tog.call("Границы", "show_borders", true)
	mk_tog.call("Маршруты", "show_routes", false)
	mk_tog.call("Дороги", "show_roads", false)
	mk_tog.call("Племёна", "show_tribes", false)
	layerbar.add_child(VSeparator.new())
	# настройка: чёткие гексы (база) ↔ сглаживание (вариант)
	var b_smooth := Button.new(); b_smooth.text = "Сглаживание"; b_smooth.toggle_mode = true; b_smooth.button_pressed = false
	b_smooth.tooltip_text = "Выкл — чёткие гексы (как в HTML); вкл — сглаженная карта"
	b_smooth.toggled.connect(func(on): map_canvas.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR if on else CanvasItem.TEXTURE_FILTER_NEAREST; map_canvas.queue_redraw())
	layerbar.add_child(b_smooth)
	var hint := Label.new(); hint.text = "  колесо — зум · ЛКМ-тяни — сдвиг · клик — гекс"
	hint.add_theme_color_override("font_color", MUTED); hint.add_theme_font_size_override("font_size", 11)
	layerbar.add_child(hint)
	mapcol.add_child(_margin(layerbar))
	mapwrap.add_child(map_canvas); mapcol.add_child(mapwrap)

	var right := VBoxContainer.new(); right.add_theme_constant_override("separation", 4); right.custom_minimum_size = Vector2(420, 0)
	split.add_child(right)
	# переключатель режима левой панели: Обзор всей истории / Хроника выбранного года
	var modebar := HBoxContainer.new(); modebar.add_theme_constant_override("separation", 6)
	overview_btn = Button.new(); overview_btn.text = "Обзор истории"; overview_btn.toggle_mode = true; overview_btn.button_pressed = true
	overview_btn.pressed.connect(func(): _set_enc_mode("overview"))
	year_mode_btn = Button.new(); year_mode_btn.text = "Хроника года"; year_mode_btn.toggle_mode = true
	year_mode_btn.pressed.connect(func(): _set_enc_mode("year"))
	modebar.add_child(overview_btn); modebar.add_child(year_mode_btn)
	right.add_child(_margin(modebar))
	enc = _make_rich(); enc.size_flags_vertical = Control.SIZE_EXPAND_FILL; enc.meta_clicked.connect(_on_meta)
	var encm := _margin(enc); encm.size_flags_vertical = Control.SIZE_EXPAND_FILL; right.add_child(encm)
	detail = _make_rich(); detail.custom_minimum_size = Vector2(0, 220); detail.meta_clicked.connect(_on_meta)
	var ds := StyleBoxFlat.new(); ds.bg_color = Color("141020"); ds.content_margin_left = 12; ds.content_margin_right = 12; ds.content_margin_top = 10; ds.content_margin_bottom = 10
	var dp := PanelContainer.new(); dp.add_theme_stylebox_override("panel", ds); dp.add_child(detail); right.add_child(dp)

	_render_overview()
	detail.text = "[i][color=#9387ac]Кликните гекс на карте — инфо и высадка; кликните страну/имя в тексте — её история.[/color][/i]"
	_build_hex_panel()
	_refresh_map_base()
	_on_year_changed()

# плавающая панель слева для подробной информации о гексе (как в HTML)
func _build_hex_panel() -> void:
	if hex_panel and is_instance_valid(hex_panel): hex_panel.queue_free()
	hex_panel = PanelContainer.new()
	var ps := StyleBoxFlat.new(); ps.bg_color = Color(0.055, 0.067, 0.043, 0.96)
	ps.border_color = Color("3a3550"); ps.set_border_width_all(1); ps.set_corner_radius_all(8)
	ps.content_margin_left = 14; ps.content_margin_right = 14; ps.content_margin_top = 12; ps.content_margin_bottom = 12
	hex_panel.add_theme_stylebox_override("panel", ps)
	# заякорим снизу-слева, поверх карты; высота фиксирована (скролл внутри)
	hex_panel.set_anchors_preset(Control.PRESET_BOTTOM_LEFT)
	hex_panel.grow_vertical = Control.GROW_DIRECTION_BEGIN
	hex_panel.position = Vector2(16, -16)
	hex_panel.custom_minimum_size = Vector2(360, 0)
	hex_panel.z_index = 50
	hex_panel.visible = false
	add_child(hex_panel)
	var vb := VBoxContainer.new(); vb.add_theme_constant_override("separation", 4); hex_panel.add_child(vb)
	var hdr := HBoxContainer.new(); vb.add_child(hdr)
	var hl := Label.new(); hl.text = "Информация о гексе"
	hl.add_theme_color_override("font_color", MUTED); hl.add_theme_font_size_override("font_size", 11)
	hdr.add_child(hl)
	var sp := Control.new(); sp.size_flags_horizontal = Control.SIZE_EXPAND_FILL; hdr.add_child(sp)
	var xb := Button.new(); xb.text = "X"; xb.flat = true
	xb.pressed.connect(func(): hex_panel.visible = false)
	hdr.add_child(xb)
	# скролл фиксированной высоты — панель не разрастается на весь экран
	var scr := ScrollContainer.new()
	scr.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	scr.custom_minimum_size = Vector2(340, 440)
	vb.add_child(scr)
	hex_rich = _make_rich(); hex_rich.fit_content = true; hex_rich.scroll_active = false
	hex_rich.custom_minimum_size = Vector2(324, 0)
	hex_rich.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	hex_rich.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	hex_rich.meta_clicked.connect(_on_meta)
	scr.add_child(hex_rich)

# безопасный текст для BBCode: убираем угловые скобки разметки
func _esc(s) -> String:
	return str(s).replace("[", "(").replace("]", ")")

func _make_rich() -> RichTextLabel:
	var r := RichTextLabel.new(); r.bbcode_enabled = true; r.scroll_active = true; r.selection_enabled = true
	r.add_theme_color_override("default_color", VELLUM); r.add_theme_constant_override("line_separation", 3)
	return r

func _margin(c: Control) -> MarginContainer:
	var m := MarginContainer.new()
	for s in ["margin_left","margin_right","margin_top","margin_bottom"]:
		m.add_theme_constant_override(s, 14)
	m.add_child(c); return m

# ---------------------------------------------------- РЕНДЕР КАРТЫ
func _on_year_changed() -> void:
	var year := int(year_slider.value)
	year_label.text = str(year)
	var fi := _frame_index_for_year(year)
	var changed := fi != cur_frame
	cur_frame = fi
	if map_view == "political" and changed:
		_refresh_map_base()
	elif map_canvas:
		map_canvas.queue_redraw()   # годовые города/границы
	if enc_mode == "year":
		_render_year(year)

func _set_map_view(v: String, t_terr: Button, t_pol: Button) -> void:
	map_view = v
	if t_terr: t_terr.button_pressed = (v == "terrain")
	if t_pol: t_pol.button_pressed = (v == "political")
	_refresh_map_base()

# обновить подложку холста под текущий вид/год
func _refresh_map_base() -> void:
	if map_canvas == null or mw == 0: return
	if map_view == "terrain":
		map_canvas.set_base(_build_terrain_image())
	else:
		map_canvas.set_base(_build_political_image(cur_frame if cur_frame >= 0 else frames.size() - 1))

func _set_enc_mode(m: String) -> void:
	enc_mode = m
	if overview_btn: overview_btn.button_pressed = (m == "overview")
	if year_mode_btn: year_mode_btn.button_pressed = (m == "year")
	if m == "overview": _render_overview()
	else: _render_year(int(year_slider.value))

# клик по гексу на холсте карты
func _on_hex_click(x: int, y: int) -> void:
	if x < 0 or y < 0 or x >= mw or y >= mh: return
	_show_hex(x, y)

# Инфо гекса (хук будущего генератора ЛОКАЛЬНОЙ карты — «высадка»).
func _show_hex(x: int, y: int) -> void:
	if wf == null: return
	last_hex = Vector2i(x, y)
	if hex_panel == null or not is_instance_valid(hex_panel): _build_hex_panel()
	var h: Dictionary = wf.hex_info(x, y)
	if h.has("error"):
		hex_rich.text = "[color=#9387ac]%s[/color]" % _esc(h["error"]); hex_panel.visible = true; return
	var ocean: bool = bool(h.get("ocean", false))
	# заголовок: пик/вулкан/биом
	var title := _esc(h.get("biomeName", ""))
	if h.has("peakName"): title = _esc(h["peakName"])
	if h.has("volcanoName"): title = _esc(h["volcanoName"])
	var b := "[font_size=20][color=%s]%s[/color][/font_size]\n" % [_hx(GOLD), title]
	b += "[color=#9387ac]гекс %d, %d · широта %d°[/color]\n" % [x, y, int(h.get("lat", 0))]
	# вспомогательная функция строки «ключ: значение»
	var rows := ""
	var add := func(k: String, v: String) -> void:
		rows += "[color=#8c8470]%s[/color]  [color=#ece3cf]%s[/color]\n" % [k, v]
	if h.has("volcanoName"):
		var st := str(h.get("volcanoStatus", ""))
		var sc := "#e2502f" if st == "active" else ("#e0993a" if st == "dormant" else "#9a948a")
		var sru: String = {"active": "активный", "dormant": "спящий", "extinct": "потухший"}.get(st, st)
		add.call("Объект", "вулкан")
		rows += "[color=#8c8470]Состояние[/color]  [color=%s]%s[/color]\n" % [sc, sru]
	add.call("Биом", _esc(h.get("biomeName", "")))
	add.call("Тип", _esc(h.get("kind", "")))
	if h.has("coastType"):
		var cn: Array = ["", "утёс", "пляж", "дельта", "фьорд"]
		add.call("Берег", str(cn[clampi(int(h["coastType"]), 0, 4)]))
	add.call("Высота", "%+d м" % int(h.get("elevation_m", 0)))
	add.call("Темп. (средн.)", "%+d °C" % int(round(float(h.get("tempC", 0)))))
	if h.has("tempMax") and h.has("tempMin"):
		add.call("Лето / зима", "%+d° / %+d°C" % [int(round(float(h["tempMax"]))), int(round(float(h["tempMin"])))])
	add.call("Влажность", "%d %%" % int(round(float(h.get("moisture", 0)) * 100)))
	if h.has("precip"):
		var p: Dictionary = h["precip"]
		var ps := "%d мм/год · %d дн." % [int(p.get("annual", 0)), int(p.get("days", 0))]
		if int(p.get("rain", 0)) > 20: ps += "\n   дождь %d мм" % int(p["rain"])
		if int(p.get("snow", 0)) > 20: ps += "\n   снег %d мм" % int(p["snow"])
		add.call("Осадки", ps)
	if not ocean:
		var fv := float(h.get("fertility", 0))
		var fl := "чернозём" if fv > 0.75 else ("высокая" if fv > 0.55 else ("средняя" if fv > 0.32 else ("низкая" if fv > 0.12 else "бедная")))
		add.call("Плодородие", "%d %% · %s" % [int(round(fv * 100)), fl])
		if h.has("settle"):
			var ss := float(h["settle"])
			var sl := "отличное" if ss > 0.7 else ("хорошее" if ss > 0.5 else ("среднее" if ss > 0.3 else "плохое"))
			add.call("Для поселений", "%d %% · %s" % [int(round(ss * 100)), sl])
	var mg := float(h.get("magic", 0))
	if abs(mg) > 0.05:
		var al := "добрая" if mg > 0 else "злая"
		var mcol := "#5ad2aa" if mg > 0 else "#e0506a"
		rows += "[color=#8c8470]Магия[/color]  [color=%s]%s, %d %%[/color]\n" % [mcol, al, int(round(abs(mg) * 100))]
	if ocean and h.has("current"):
		var cr := float(h["current"])
		add.call("Течение", "тёплое" if cr > 0.3 else ("холодное" if cr < -0.3 else "нейтральное"))
	if h.has("plate"):
		add.call("Литоплита", "#%d %s" % [int(h["plate"]), _esc(h.get("plateEdge", ""))])
	if h.has("landName"): add.call("Суша", _esc(h["landName"]))
	if h.has("waterName"): add.call("Акватория", _esc(h["waterName"]))
	if h.has("rangeName"): add.call("Горы", _esc(h["rangeName"]))
	if h.has("riverName"):
		var ro := int(h.get("riverOrder", 0))
		add.call("Река", "%s%s" % [_esc(h["riverName"]), (" (%d-й порядок)" % ro) if ro > 0 else ""])
	# владелец / племя
	var owner := int(h.get("owner", -1))
	if owner >= 0: rows += "[color=#8c8470]Держава[/color]  %s\n" % _state_link(owner)
	if h.has("tribe"): add.call("Племя", _esc(h["tribe"]))
	# фауна
	var fa: Dictionary = h.get("fauna", {})
	var tags := []
	if bool(fa.get("bigGame", false)): tags.append("крупная дичь")
	if bool(fa.get("rareMagical", false)): tags.append("редкая/магич. фауна")
	if bool(fa.get("marineHarvest", false)): tags.append("морской промысел")
	if tags.size() > 0: add.call("Фауна", ", ".join(tags))
	b += rows
	# минералы (недра)
	var mins: Array = h.get("minerals", [])
	if mins.size() > 0:
		b += "\n[color=%s]Недра:[/color] " % _hx(GOLD)
		var mp := []
		for mm in mins: mp.append(_esc(mm.get("n", "")))
		b += "[color=#cba45a]%s[/color]\n" % ", ".join(mp)
	# город
	if h.has("city"):
		var c: Dictionary = h["city"]
		var kind := "Столица" if bool(c.get("capital", false)) else ("Город-центр области" if bool(c.get("province", false)) else "Город")
		b += "\n[font_size=15][color=%s]%s: %s[/color][/font_size]\n" % [_hx(GOLD), kind, _esc(c.get("name", ""))]
		var founded := int(c.get("founded", 0)); var age := int(c.get("age", 0)); var razed := int(c.get("razed", -1))
		b += "[color=#bcae93]Основан в %d г. · возраст %d лет" % [founded, age]
		if bool(c.get("ancient", false)): b += " · [color=%s]ДРЕВНИЙ[/color]" % _hx(GOLD)
		b += "[/color]\n"
		if razed >= 0: b += "[color=%s]Разрушен в %d г. — ныне руины.[/color]\n" % [_hx(CRIMSON), razed]
	b += "\n[url=land:%d,%d][color=%s]» Высадиться (локальная карта)[/color][/url]" % [x, y, _hx(GOLD)]
	hex_rich.text = b
	hex_panel.visible = true

# ---------------------------------------------------- ТЕКСТ / ЭНЦИКЛОПЕДИЯ
func _hx(c: Color) -> String: return "#" + c.to_html(false)
func _tone(t: String) -> Color: return TONES.get(t, TONES["neutral"])
func _strip(s: String) -> String: return str(s).replace("[", "").replace("]", "")
func _state_link(id: int) -> String:
	var s = states_by_id.get(id, null)
	if s == null: return "держава #%d" % id
	return "[url=state:%d][color=%s]%s[/color][/url]" % [id, _hx(Color.html(str(s["color"]))), _strip(str(s["name"]))]
func _fig_link(id: int) -> String:
	var f = figs_by_id.get(id, null)
	if f == null: return ""
	return "[url=fig:%d][color=%s]%s[/color][/url]" % [id, _hx(GOLD), _strip(str(f["name"]))]

func _render_overview() -> void:
	var meta: Dictionary = data.get("meta", {})
	var b := "[font_size=26][color=%s]История мира[/color][/font_size]\n" % _hx(GOLD)
	b += "[color=#9387ac]сид %s · %s лет · режиссёр: %s · %s держав · %s легенд[/color]\n\n" % [
		str(meta.get("seed", 0)), str(meta.get("years", 0)), str(meta.get("directorStyle", "?")),
		str(meta.get("states", 0)), str((data.get("legends", []) as Array).size())]

	# эпохи + легенды эпохи
	var eras: Array = data.get("eras", [])
	var legends: Array = data.get("legends", [])
	var threats: Array = data.get("threats", [])
	for i in eras.size():
		var e: Dictionary = eras[i]
		var tc := _tone(str(e.get("tone", "neutral")))
		b += "[color=%s]━━━  ЭПОХА %d · %s–%s  ━━━[/color]\n" % [_hx(tc), i + 1, str(e.get("start", 0)), str(e.get("end", 0))]
		b += "[font_size=20][color=%s]%s[/color][/font_size]\n" % [_hx(VELLUM), _strip(str(e.get("name", "")))]
		b += "[i][color=#bcae93]“%s”[/color][/i]\n" % _strip(str(e.get("trigger", "")))
		for t in threats:
			if int(t.get("start", -1)) >= int(e.get("start", 0)) and int(t.get("start", -1)) <= int(e.get("end", 0)):
				b += "  [color=%s]• %s[/color] [color=#9387ac](%s)[/color]\n" % [_hx(CRIMSON), _strip(str(t.get("name", ""))), str(t.get("outcome", ""))]
		var here := []
		for f in legends:
			var by := int(f.get("birth", 0)); var dy := int(f.get("death", 0))
			if (by >= int(e.get("start", 0)) and by <= int(e.get("end", 0))) or (dy >= int(e.get("start", 0)) and dy <= int(e.get("end", 0))):
				here.append(f)
		if here.size() > 0:
			b += "  [color=%s]Легенды эпохи:[/color] " % _hx(tc)
			var parts := []
			for f in here.slice(0, min(10, here.size())):
				parts.append(_fig_link(int(f["id"])))
			b += ", ".join(parts) + "\n"
		b += "\n"

	# действующие державы
	b += "[color=%s]━━━  ДЕРЖАВЫ  ━━━[/color]\n[color=#9387ac]Кликните, чтобы открыть историю:[/color]\n" % _hx(GOLD)
	var alive := []
	var fell := []
	for s in (data.get("states", []) as Array):
		if int(s.get("ended", -1)) < 0: alive.append(s)
		else: fell.append(s)
	for s in alive:
		b += "  • %s [color=#9387ac](с %s)[/color]\n" % [_state_link(int(s["id"])), str(s["founded"])]
	if fell.size() > 0:
		b += "\n[color=#9387ac]Павшие державы:[/color]\n"
		for s in fell.slice(0, min(40, fell.size())):
			b += "  • %s [color=#9387ac](%s–%s)[/color]\n" % [_state_link(int(s["id"])), str(s["founded"]), str(s["ended"])]
	enc.text = b
	enc.scroll_to_line(0)

# ---- ХРОНИКА ГОДА: что происходит в мире в выбранный год + глобальные события ----
func _render_year(year: int) -> void:
	var b := "[font_size=24][color=%s]Хроника года %d[/color][/font_size]\n" % [_hx(GOLD), year]
	# эпоха года
	for e in (data.get("eras", []) as Array):
		if year >= int(e.get("start", 0)) and year <= int(e.get("end", 0)):
			var tc := _tone(str(e.get("tone", "neutral")))
			b += "[color=%s]Эпоха: %s[/color]  [i][color=#bcae93]%s[/color][/i]\n" % [_hx(tc), _strip(str(e.get("name", ""))), _strip(str(e.get("trigger", "")))]
			break
	# мировые угрозы, активные в этот год
	var act := []
	for t in (data.get("threats", []) as Array):
		var st := int(t.get("start", -1)); var en := int(t.get("end", st))
		if st >= 0 and st <= year and year <= max(en, st): act.append(t)
	if act.size() > 0:
		b += "\n[color=%s]• Мировые угрозы:[/color]\n" % _hx(CRIMSON)
		for t in act:
			b += "  • [color=%s]%s[/color] [color=#9387ac](%s–%s, %s)[/color]\n" % [_hx(CRIMSON), _strip(str(t.get("name", ""))), str(t.get("start", "")), str(t.get("end", "")), str(t.get("outcome", ""))]
	# державы в этот год + правитель
	var alive := []; var founded := []; var fell := []
	for s in (data.get("states", []) as Array):
		var f := int(s.get("founded", 0)); var en := int(s.get("ended", -1))
		if f <= year and (en < 0 or en >= year):
			alive.append(s)
			if f == year: founded.append(s)
		if en == year: fell.append(s)
	b += "\n[color=%s]━━━ Державы в %d году ━━━[/color] [color=#9387ac](%d живых)[/color]\n" % [_hx(GOLD), year, alive.size()]
	for s in alive.slice(0, min(30, alive.size())):
		var ruler = _ruler_at(s, year)
		var rs := ""
		if ruler != null: rs = " — [color=#ece3cf]%s[/color] [color=#9387ac](%s)[/color]" % [_strip(str(ruler.get("name", ""))), str(ruler.get("archetype", ""))]
		b += "  • %s%s\n" % [_state_link(int(s["id"])), rs]
	if founded.size() > 0:
		var fp := []
		for s in founded: fp.append(_state_link(int(s["id"])))
		b += "\n[color=#74c98a]Основаны в этот год:[/color] " + ", ".join(fp) + "\n"
	if fell.size() > 0:
		var dp := []
		for s in fell: dp.append(_state_link(int(s["id"])))
		b += "[color=%s]Пали в этот год:[/color] " % _hx(CRIMSON) + ", ".join(dp) + "\n"
	# легенды года
	var born := []; var died := []
	for fg in (data.get("legends", []) as Array):
		if int(fg.get("birth", 0)) == year: born.append(fg)
		if int(fg.get("death", -1)) == year: died.append(fg)
	if born.size() > 0 or died.size() > 0:
		b += "\n[color=%s]━━━ Легенды ━━━[/color]\n" % _hx(GOLD)
		if born.size() > 0:
			var bp := []
			for fg in born.slice(0, min(12, born.size())): bp.append(_fig_link(int(fg["id"])))
			b += "[color=#74c98a]Родились:[/color] " + ", ".join(bp) + "\n"
		if died.size() > 0:
			var dpp := []
			for fg in died.slice(0, min(12, died.size())): dpp.append(_fig_link(int(fg["id"])))
			b += "[color=%s]Умерли:[/color] " % _hx(CRIMSON) + ", ".join(dpp) + "\n"
	enc.text = b
	enc.scroll_to_line(0)

# ============================================================ ВКЛАДКА «ХРОНИКА МИРА»
# Отдельная страница истории (без карты): крупная проза + год-навигатор
# (−100 −10 −1 [ввод года] +1 +10 +100) и ползунок. Художественное оформление.
func _open_history() -> void:
	if data.is_empty(): return
	if history_root == null: _build_history_root()
	hist_year = int(year_slider.value) if year_slider else years_total()
	history_root.visible = true
	if world_root: world_root.visible = false
	if hex_panel: hex_panel.visible = false
	_hist_apply_year()

func _build_history_root() -> void:
	history_root = VBoxContainer.new()
	history_root.set_anchors_preset(Control.PRESET_FULL_RECT)
	history_root.add_theme_constant_override("separation", 0)
	add_child(history_root)

	# верхняя панель
	var bar := PanelContainer.new()
	var bs := StyleBoxFlat.new(); bs.bg_color = Color("1c1830")
	bs.content_margin_left = 14; bs.content_margin_right = 14; bs.content_margin_top = 8; bs.content_margin_bottom = 8
	bar.add_theme_stylebox_override("panel", bs); history_root.add_child(bar)
	var hb := HBoxContainer.new(); hb.add_theme_constant_override("separation", 10); bar.add_child(hb)
	var back := Button.new(); back.text = "← Карта"
	back.pressed.connect(func(): history_root.visible = false; if world_root: world_root.visible = true)
	hb.add_child(back)
	var ttl := Label.new(); ttl.text = "Хроника мира"
	ttl.add_theme_color_override("font_color", GOLD); ttl.add_theme_font_size_override("font_size", 18); hb.add_child(ttl)
	var lit := CheckBox.new(); lit.text = "Художественно"; lit.button_pressed = hist_literary
	lit.add_theme_color_override("font_color", VELLUM)
	lit.toggled.connect(func(on): hist_literary = on; _render_history(hist_year))
	hb.add_child(lit)

	# навигатор года: −100 −10 −1 [поле] +1 +10 +100
	var nav := PanelContainer.new()
	var ns := StyleBoxFlat.new(); ns.bg_color = Color("141020")
	ns.content_margin_left = 14; ns.content_margin_right = 14; ns.content_margin_top = 6; ns.content_margin_bottom = 6
	nav.add_theme_stylebox_override("panel", ns); history_root.add_child(nav)
	var nb := HBoxContainer.new(); nb.add_theme_constant_override("separation", 6); nav.add_child(nb)
	var mk := func(txt: String, delta: int) -> void:
		var btn := Button.new(); btn.text = txt; btn.custom_minimum_size = Vector2(52, 0)
		btn.pressed.connect(func(): _hist_step(delta)); nb.add_child(btn)
	mk.call("−100", -100); mk.call("−10", -10); mk.call("−1", -1)
	hist_year_edit = LineEdit.new(); hist_year_edit.custom_minimum_size = Vector2(90, 0)
	hist_year_edit.alignment = HORIZONTAL_ALIGNMENT_CENTER
	hist_year_edit.tooltip_text = "Введите год и нажмите Enter"
	hist_year_edit.text_submitted.connect(func(t): _hist_set_year(int(t)))
	nb.add_child(hist_year_edit)
	mk.call("+1", 1); mk.call("+10", 10); mk.call("+100", 100)
	nb.add_child(VSeparator.new())
	hist_slider = HSlider.new(); hist_slider.min_value = 0; hist_slider.max_value = years_total(); hist_slider.step = 1
	hist_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL; hist_slider.custom_minimum_size = Vector2(200, 0)
	hist_slider.value_changed.connect(func(v): _hist_set_year(int(v), false))
	nb.add_child(hist_slider)

	# тело — ДВА окна: слева живые державы (проза), справа лента долгих событий
	var body := HSplitContainer.new()
	body.size_flags_vertical = Control.SIZE_EXPAND_FILL; body.split_offset = 560
	history_root.add_child(body)

	var wrap := PanelContainer.new()
	var ws := StyleBoxFlat.new(); ws.bg_color = Color("0f0c1a")
	ws.content_margin_left = 26; ws.content_margin_right = 26; ws.content_margin_top = 18; ws.content_margin_bottom = 18
	wrap.add_theme_stylebox_override("panel", ws)
	wrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL; wrap.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_child(wrap)
	hist_text = _make_rich(); hist_text.meta_clicked.connect(_on_meta)
	hist_text.add_theme_constant_override("line_separation", 6)
	wrap.add_child(hist_text)

	# ПРАВОЕ окно: протяжённые события (катастрофы, климат, войны, эпохи) с датами
	var wrap2 := PanelContainer.new()
	var ws2 := StyleBoxFlat.new(); ws2.bg_color = Color("12101e")
	ws2.content_margin_left = 18; ws2.content_margin_right = 18; ws2.content_margin_top = 18; ws2.content_margin_bottom = 18
	wrap2.add_theme_stylebox_override("panel", ws2)
	wrap2.custom_minimum_size = Vector2(360, 0); wrap2.size_flags_vertical = Control.SIZE_EXPAND_FILL
	body.add_child(wrap2)
	hist_events = _make_rich(); hist_events.meta_clicked.connect(_on_meta)
	hist_events.add_theme_constant_override("line_separation", 5)
	wrap2.add_child(hist_events)

func _hist_step(delta: int) -> void:
	_hist_set_year(hist_year + delta)

func _hist_set_year(y: int, sync_slider := true) -> void:
	hist_year = clampi(y, 0, years_total())
	if sync_slider and hist_slider: hist_slider.set_value_no_signal(hist_year)
	_hist_apply_year()

func _hist_apply_year() -> void:
	if hist_year_edit: hist_year_edit.text = str(hist_year)
	if hist_slider: hist_slider.set_value_no_signal(hist_year)
	_render_history(hist_year)
	_render_events(hist_year)

# ПРАВОЕ окно: лента протяжённых событий с датами (активные в выбранный год —
# подсвечены). Эпохи · мировые угрозы/катастрофы · климат · крупные войны.
func _render_events(year: int) -> void:
	if hist_events == null: return
	var b := "[font_size=20][color=%s]Лента эпох и событий[/color][/font_size]\n" % _hx(GOLD)
	b += "[color=#6f6786]Активное в %d году — подсвечено.[/color]\n\n" % year
	var active := func(s: int, e: int) -> bool: return s <= year and year <= e

	# эпохи
	b += "[font_size=15][color=%s]Эпохи[/color][/font_size]\n" % _hx(CRIMSON)
	for e in (data.get("eras", []) as Array):
		var s := int(e.get("start", 0)); var en := int(e.get("end", 0))
		var on: bool = active.call(s, en)
		var col := _hx(_tone(str(e.get("tone", "neutral"))))
		b += "%s[color=%s]%s–%s[/color] %s%s\n" % [
			("» " if on else "   "), col, str(s), str(en),
			("[b]" if on else ""), _strip(str(e.get("name", "")))]
		if on: b += "[/b]"
	# климат
	var clim: Array = data.get("climate", [])
	if clim.size() > 0:
		b += "\n[font_size=15][color=%s]Климат и катаклизмы природы[/color][/font_size]\n" % _hx(CRIMSON)
		clim.sort_custom(func(x, y): return int(x.get("start", 0)) < int(y.get("start", 0)))
		for c in clim:
			var s := int(c.get("start", 0)); var en := int(c.get("end", 0))
			var on: bool = active.call(s, en)
			b += "%s[color=#7fb0e6]%s–%s[/color] %s%s%s\n" % [
				("• " if on else "   "), str(s), str(en),
				("[b]" if on else ""), _strip(str(c.get("name", ""))), ("[/b]" if on else "")]
	# мировые угрозы (катастрофы)
	var threats: Array = data.get("threats", [])
	if threats.size() > 0:
		b += "\n[font_size=15][color=%s]Мировые угрозы[/color][/font_size]\n" % _hx(CRIMSON)
		for t in threats:
			var s := int(t.get("start", 0)); var en := int(t.get("end", s))
			var on: bool = active.call(s, en)
			b += "%s[color=%s]%s–%s[/color] %s%s%s [color=#9387ac](%s)[/color]\n" % [
				("• " if on else "   "), _hx(CRIMSON), str(s), str(en),
				("[b]" if on else ""), _strip(str(t.get("name", ""))), ("[/b]" if on else ""),
				str(t.get("outcome", ""))]
	# крупные войны
	var wars: Array = data.get("wars", [])
	if wars.size() > 0:
		b += "\n[font_size=15][color=%s]Крупные войны[/color][/font_size]\n" % _hx(CRIMSON)
		wars.sort_custom(func(x, y): return int(x.get("start", 0)) < int(y.get("start", 0)))
		var shown := 0
		for w in wars:
			var s := int(w.get("start", 0)); var en := int(w.get("end", s))
			var on: bool = active.call(s, en)
			if not on and shown >= 40: continue
			shown += 1
			b += "%s[color=#d8a24a]%s–%s[/color] %s• %s — %s%s\n" % [
				("• " if on else "   "), str(s), str(en),
				("[b]" if on else ""), _strip(str(w.get("a", "?"))), _strip(str(w.get("b", "?"))),
				("[/b]" if on else "")]
	hist_events.text = b
	hist_events.scroll_to_line(0)

# мелкий детерминированный выбор из массива по «соли» (стабилен для года)
func _pick(arr: Array, salt: int) -> String:
	if arr.is_empty(): return ""
	return str(arr[abs(salt) % arr.size()])

# ХУДОЖЕСТВЕННАЯ хроника мира в выбранный год
func _render_history(year: int) -> void:
	if hist_text == null: return
	if not hist_literary:
		# простой фактический режим — переиспользуем сжатую сводку года
		_render_year_into(hist_text, year); return
	var meta: Dictionary = data.get("meta", {})
	# эпоха
	var era := {}
	for e in (data.get("eras", []) as Array):
		if year >= int(e.get("start", 0)) and year <= int(e.get("end", 0)): era = e; break
	var tone := str(era.get("tone", "neutral"))
	var tc := _tone(tone)
	# действующие державы + основанные/павшие в этот год
	var alive := []; var founded := []; var fell := []
	for s in (data.get("states", []) as Array):
		var f := int(s.get("founded", 0)); var en := int(s.get("ended", -1))
		if f <= year and (en < 0 or en >= year):
			alive.append(s)
			if f == year: founded.append(s)
		if en == year: fell.append(s)
	# активные угрозы
	var threats := []
	for t in (data.get("threats", []) as Array):
		var st := int(t.get("start", -1)); var en := int(t.get("end", st))
		if st >= 0 and st <= year and year <= max(en, st): threats.append(t)

	var openers := ["Шёл", "Настал", "Минул", "Тянулся"]
	var b := "[font_size=30][color=%s]Год %d от сотворения мира[/color][/font_size]\n\n" % [_hx(GOLD), year]
	# зачин
	b += "[font_size=16][color=%s]%s %d год. " % [_hx(VELLUM), _pick(openers, year), year]
	if not era.is_empty():
		b += "Мир пребывал в эпоху [color=%s]%s[/color]. [i][color=#bcae93]%s[/color][/i] " % [
			_hx(tc), _strip(str(era.get("name", ""))), _strip(str(era.get("trigger", "")))]
	b += "[/color][/font_size]\n\n"

	# угрозы — драматично
	if threats.size() > 0:
		b += "[font_size=18][color=%s]Тень над миром[/color][/font_size]\n" % _hx(CRIMSON)
		for t in threats:
			b += "[color=%s]Над землями нависла [b]%s[/b][/color] [color=#9387ac](с %s года)[/color]. " % [
				_hx(CRIMSON), _strip(str(t.get("name", ""))), str(t.get("start", ""))]
			var outc := str(t.get("outcome", ""))
			if outc != "": b += "[color=#9387ac]Сказано об исходе: %s.[/color]" % outc
			b += "\n"
		b += "\n"

	# великие державы
	b += "[font_size=18][color=%s]Великие державы[/color][/font_size]\n" % _hx(GOLD)
	if alive.is_empty():
		b += "[i][color=#9387ac]В этот год ни одна держава не простирала своей власти над миром — лишь разрозненные племена и пустоши.[/color][/i]\n"
	else:
		b += "[color=#9387ac]В этот год мир знал %d держав.[/color]\n" % alive.size()
		# отсортируем по древности (раньше основаны — выше)
		alive.sort_custom(func(a, c): return int(a.get("founded", 0)) < int(c.get("founded", 0)))
		for s in alive.slice(0, min(14, alive.size())):
			var age := year - int(s.get("founded", 0))
			var epithet := "юная" if age < 200 else ("зрелая" if age < 800 else "древняя")
			var ruler = _ruler_at(s, year)
			b += "  • %s [color=#9387ac]— %s держава, основана в %s[/color]" % [
				_state_link(int(s["id"])), epithet, str(s.get("founded", 0))]
			if ruler != null:
				b += ".\n     [color=#ece3cf]Правит %s[/color] [color=#9387ac](%s)[/color]" % [
					_strip(str(ruler.get("name", ""))), str(ruler.get("archetype", ""))]
			b += ".\n"
	b += "\n"

	# события года
	if founded.size() > 0 or fell.size() > 0:
		b += "[font_size=18][color=%s]События года[/color][/font_size]\n" % _hx(GOLD)
		for s in founded:
			b += "[color=#74c98a]• Рождение державы.[/color] %s обрела своё начало в этот самый год.\n" % _state_link(int(s["id"]))
		for s in fell:
			b += "[color=%s]• Падение державы.[/color] %s угасла, оставив по себе руины и предания" % [_hx(CRIMSON), _state_link(int(s["id"]))]
			var cause := str(s.get("endCause", ""))
			if cause != "": b += " [color=#9387ac](%s)[/color]" % cause
			b += ".\n"
		b += "\n"

	# легенды года — с деяниями
	var born := []; var died := []
	for fg in (data.get("legends", []) as Array):
		if int(fg.get("birth", 0)) == year: born.append(fg)
		if int(fg.get("death", -1)) == year: died.append(fg)
	if born.size() > 0 or died.size() > 0:
		b += "[font_size=18][color=%s]Герои и легенды[/color][/font_size]\n" % _hx(GOLD)
		for fg in born.slice(0, min(8, born.size())):
			b += "[color=#74c98a]Родился(ась)[/color] %s.\n" % _fig_link(int(fg["id"]))
		for fg in died.slice(0, min(8, died.size())):
			b += "[color=%s]Ушёл(а) из жизни[/color] %s" % [_hx(CRIMSON), _fig_link(int(fg["id"]))]
			var deeds: Array = fg.get("deeds", [])
			if deeds.size() > 0: b += " [color=#bcae93]— %s[/color]" % _strip(str(deeds[deeds.size() - 1]))
			b += ".\n"
		b += "\n"

	# войны, идущие в этот год
	var warsNow := []
	for w in (data.get("wars", []) as Array):
		if int(w.get("start", 0)) <= year and year <= int(w.get("end", year)): warsNow.append(w)
	if warsNow.size() > 0:
		b += "[font_size=18][color=%s]Войны года[/color][/font_size]\n" % _hx(CRIMSON)
		for w in warsNow.slice(0, min(12, warsNow.size())):
			b += "[color=#d8a24a]•[/color] %s [color=#9387ac]против[/color] %s [color=#9387ac](с %s г.)[/color]\n" % [
				_esc(w.get("a", "?")), _esc(w.get("b", "?")), str(w.get("start", 0))]
		b += "\n"

	# ЛЕТОПИСЬ этого года — сгруппирована по темам, без «простыни» (важное — первым)
	var chron: Array = data.get("chronicle", [])
	if chron.size() > 0:
		var groups := {}   # tag -> [entries]
		for en in chron:
			if int(en.get("y", -1)) != year: continue
			var tg := str(en.get("tag", ""))
			if not groups.has(tg): groups[tg] = []
			(groups[tg] as Array).append(en)
		if groups.size() > 0:
			b += "[font_size=18][color=%s]Летопись %d года[/color][/font_size]\n" % [_hx(GOLD), year]
			# порядок важности тем + русские заголовки
			var order := [["fall", "Падения"], ["war", "Война"], ["threat", "Угрозы"], ["disaster", "Бедствия"],
				["found", "Основания"], ["city", "Города"], ["conquest", "Завоевания"], ["treaty", "Договоры"],
				["trade", "Торговля"], ["faith", "Вера"], ["expedition", "Экспедиции"], ["develop", "Развитие"]]
			var shown := 0; var total := 0
			for g in groups: total += (groups[g] as Array).size()
			var used := {}
			var emit := func(tag: String, title: String) -> void:
				if shown >= 14 or not groups.has(tag): return
				used[tag] = true
				var lines: Array = groups[tag]
				b += "[color=#8c8470]— %s —[/color]\n" % title
				for en in lines.slice(0, min(4, lines.size())):
					if shown >= 14: break
					b += "[color=#bcae93]·[/color] %s\n" % _esc(en.get("text", ""))
					shown += 1
				if lines.size() > 4: b += "[color=#6f6786]  …и ещё %d[/color]\n" % (lines.size() - 4)
			for o in order: emit.call(o[0], o[1])
			# прочие темы одним блоком
			for g in groups:
				if used.has(g) or shown >= 14: continue
				for en in (groups[g] as Array).slice(0, 2):
					if shown >= 14: break
					b += "[color=#bcae93]·[/color] %s\n" % _esc(en.get("text", ""))
					shown += 1
			if total > shown: b += "[color=#6f6786]Всего записей за год: %d[/color]\n" % total
			b += "\n"

	b += "[i][color=#6f6786]Перелистывайте годы кнопками −100…+100 или ползунком. Имена держав и героев — кликабельны.[/color][/i]"
	hist_text.text = b
	hist_text.scroll_to_line(0)

# фактический (не художественный) режим — компактная сводка в заданный RichText
func _render_year_into(target: RichTextLabel, year: int) -> void:
	var save_enc := enc
	enc = target
	_render_year(year)
	enc = save_enc

# правитель державы в заданный год (правители идут по возрастанию reignStart)
func _ruler_at(s: Dictionary, year: int):
	var cur = null
	for r in (s.get("rulers", []) as Array):
		if int(r.get("reignStart", 1 << 30)) <= year: cur = r
		else: break
	return cur

func _show_state(id: int) -> void:
	selected_state = id
	var s = states_by_id.get(id, null)
	if s == null: detail.text = "Нет данных о державе #%d." % id; return
	var col := Color.html(str(s["color"]))
	var b := "[font_size=22][color=%s]%s[/color][/font_size]\n" % [_hx(col), _strip(str(s["name"]))]
	var span := "%s — %s" % [str(s["founded"]), ("ныне" if int(s.get("ended", -1)) < 0 else str(s["ended"]))]
	b += "[color=#9387ac]%s[/color]\n" % span
	if s.has("people"): b += "[color=#bcae93]Народ:[/color] %s\n" % str(s["people"])
	if s.has("religion"): b += "[color=#bcae93]Вера:[/color] %s\n" % str(s["religion"])
	if s.has("dynasty"): b += "[color=#bcae93]Династия:[/color] %s\n" % str(s["dynasty"])
	if s.has("capitalName"): b += "[color=#bcae93]Столица:[/color] %s\n" % str(s["capitalName"])
	if int(s.get("ended", -1)) >= 0 and str(s.get("endCause", "")) != "":
		b += "[color=%s]Конец:[/color] %s\n" % [_hx(CRIMSON), _strip(str(s["endCause"]))]
	var rulers: Array = s.get("rulers", [])
	if rulers.size() > 0:
		b += "\n[color=%s]Правители:[/color]\n" % _hx(GOLD)
		for r in rulers.slice(0, min(24, rulers.size())):
			var reign := str(r.get("reignStart", "?"))
			b += "  • [color=%s]%s[/color] [color=#9387ac](правл. с %s, %s)[/color]\n" % [
				_hx(VELLUM), _strip(str(r.get("name", ""))), reign, str(r.get("archetype", ""))]
	# легенды, служившие этой державе
	var served := []
	for f in (data.get("legends", []) as Array):
		if int(f.get("state", -1)) == id: served.append(f)
	if served.size() > 0:
		b += "\n[color=%s]Знаменитые подданные:[/color] " % _hx(GOLD)
		var parts := []
		for f in served.slice(0, min(12, served.size())): parts.append(_fig_link(int(f["id"])))
		b += ", ".join(parts) + "\n"
	detail.text = b
	detail.scroll_to_line(0)

func _show_fig(id: int) -> void:
	var f = figs_by_id.get(id, null)
	if f == null: detail.text = "Нет данных о фигуре #%d." % id; return
	var b := "[font_size=22][color=%s]%s[/color][/font_size]\n" % [_hx(GOLD), _strip(str(f["name"]))]
	b += "[i][color=#bcae93]%s[/color][/i]  [color=#9387ac](%s)[/color]\n" % [_strip(str(f.get("title", ""))), str(f.get("role", ""))]
	b += "[color=#9387ac]%s–%s · %s[/color]\n" % [str(f.get("birth", "?")), str(f.get("death", "?")), str(f.get("people", ""))]
	if int(f.get("state", -1)) >= 0:
		b += "[color=#bcae93]Служил(а):[/color] %s\n" % _state_link(int(f["state"]))
	var deeds: Array = f.get("deeds", [])
	if deeds.size() > 0:
		b += "\n[color=%s]Деяния:[/color]\n" % _hx(GOLD)
		for d in deeds: b += "  • [color=#ece3cf]%s[/color]\n" % _strip(str(d))
	detail.text = b
	detail.scroll_to_line(0)

func _on_meta(meta) -> void:
	var m := str(meta)
	if m.begins_with("state:"): _show_state(int(m.substr(6)))
	elif m.begins_with("fig:"): _show_fig(int(m.substr(4)))
	elif m.begins_with("land:"):
		var parts := m.substr(5).split(",")
		if parts.size() == 2: _open_local(int(parts[0]), int(parts[1]))

# ---------------------------------------------------- ЛОКАЛЬНАЯ КАРТА (ВЫСАДКА)
func _open_local(gx: int, gy: int) -> void:
	if wf == null: return
	var d: Dictionary = wf.local_map(gx, gy, LOCAL_SIZE)
	if d.has("error"): detail.text = "[color=#9387ac]%s[/color]" % str(d["error"]); return
	if local_root: local_root.queue_free()
	local_root = VBoxContainer.new(); local_root.set_anchors_preset(Control.PRESET_FULL_RECT)
	local_root.add_theme_constant_override("separation", 0); add_child(local_root)

	var bar := PanelContainer.new()
	var bs := StyleBoxFlat.new(); bs.bg_color = Color("1c1830")
	bs.content_margin_left = 14; bs.content_margin_right = 14; bs.content_margin_top = 8; bs.content_margin_bottom = 8
	bar.add_theme_stylebox_override("panel", bs); local_root.add_child(bar)
	var hb := HBoxContainer.new(); hb.add_theme_constant_override("separation", 12); bar.add_child(hb)
	var back := Button.new(); back.text = "← Мир"
	back.pressed.connect(func():
		if local_root: local_root.visible = false
		if world_root: world_root.visible = true)
	hb.add_child(back)
	var ttl := Label.new(); ttl.text = "Высадка — гекс (%d, %d) · %s" % [gx, gy, str(d.get("biomeName", ""))]
	ttl.add_theme_color_override("font_color", GOLD); ttl.add_theme_font_size_override("font_size", 16); hb.add_child(ttl)
	var leg := Label.new()
	leg.text = "  трава/степь · вода · песок · камень · лес · снег · топь · ◍ руда   (ярче = выше; задел под раскопки)"
	leg.add_theme_color_override("font_color", MUTED); leg.add_theme_font_size_override("font_size", 11); hb.add_child(leg)

	var wrap := PanelContainer.new()
	var ms := StyleBoxFlat.new(); ms.bg_color = Color("0c0a14"); wrap.add_theme_stylebox_override("panel", ms)
	wrap.size_flags_vertical = Control.SIZE_EXPAND_FILL; local_root.add_child(wrap)
	local_canvas = LocalCanvas.new()
	local_canvas.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	local_canvas.size_flags_vertical = Control.SIZE_EXPAND_FILL
	wrap.add_child(local_canvas)
	local_canvas.set_data(d)
	if world_root: world_root.visible = false

# ---------------------------------------------------- ПРОЧЕЕ
func _toggle_play() -> void:
	playing = not playing
	play_btn.text = "II" if playing else ">"

func _on_save() -> void:
	if data.is_empty(): return
	var seed_val := int((data.get("meta", {}) as Dictionary).get("seed", 0))
	var dst := "user://chronicle_seed_%d.json" % seed_val
	var f := FileAccess.open(dst, FileAccess.WRITE)
	if f == null: status.text = "Не удалось записать файл."; return
	f.store_string(JSON.stringify(data, "\t")); f.close()
	var abs_path := ProjectSettings.globalize_path(dst)
	detail.text = "[color=#9387ac]История сохранена:[/color]\n[color=#cba45a]%s[/color]\n\n[color=#9387ac]Файл с секцией map можно открыть во вкладке «Страны» HTML-вьюера.[/color]" % abs_path

# Сохранить ПОНРАВИВШИЙСЯ мир: копию карты (.world) + историю (JSON) в папку worlds/.
func _on_save_world() -> void:
	if data.is_empty(): detail.text = "[color=#9387ac]Сначала сгенерируйте мир.[/color]"; return
	var meta: Dictionary = data.get("meta", {})
	var base := "world_%d_%dy" % [int(meta.get("seed", 0)), int(meta.get("years", 0))]
	# рядом с .exe (worlds/), при неудаче — в user://worlds/
	var dir := OS.get_executable_path().get_base_dir() + "/worlds"
	if not _ensure_dir(dir):
		dir = ProjectSettings.globalize_path("user://worlds"); DirAccess.make_dir_recursive_absolute(dir)
	var okj := _write_text(dir + "/" + base + ".chronicle.json", JSON.stringify(data, "\t"))
	var okm := false
	if last_world_generated and wf != null and wf.has_method("world_bytes"):
		# сгенерированный мир: сериализуем карту из движка (.world)
		var wb: PackedByteArray = wf.world_bytes()
		if wb.size() > 0:
			okm = _write_bytes(dir + "/" + base + ".world", wb)
	elif maps.size() > 0:
		var src: String = maps[map_option.selected].path
		if src != "" and FileAccess.file_exists(src):
			okm = _write_bytes(dir + "/" + base + ".world", FileAccess.get_file_as_bytes(src))
	detail.text = "[color=#9387ac]Мир сохранён в папку:[/color]\n[color=#cba45a]%s[/color]\n\n[color=#bcae93]история: %s · карта: %s[/color]" % [
		dir, ("✓" if okj else "✗"), ("✓" if okm else "✗")]

func _ensure_dir(path: String) -> bool:
	if DirAccess.dir_exists_absolute(path): return true
	return DirAccess.make_dir_recursive_absolute(path) == OK
func _write_text(path: String, s: String) -> bool:
	var f := FileAccess.open(path, FileAccess.WRITE)
	if f == null: return false
	f.store_string(s); f.close(); return true
func _write_bytes(path: String, b: PackedByteArray) -> bool:
	var f := FileAccess.open(path, FileAccess.WRITE)
	if f == null: return false
	f.store_buffer(b); f.close(); return true

# ---------------------------------------------------- ХОЛСТ ЛОКАЛЬНОЙ КАРТЫ
# Рисует плоскую гексагональную сетку локали (pointy-top). Высота ячейки (z)
# даёт тень (намёк на будущий 3D-рельеф/раскопки). Только плоскость.
class LocalCanvas extends Control:
	var w := 0
	var h := 0
	var mat := PackedByteArray()
	var zz := PackedByteArray()
	var res := PackedByteArray()
	const COLS := [
		Color("6b7b3a"),  # 0 почва/трава
		Color("2f5d86"),  # 1 вода
		Color("c9b787"),  # 2 песок
		Color("6e6a63"),  # 3 камень
		Color("32502f"),  # 4 лес
		Color("dfe7ee"),  # 5 снег/лёд
		Color("46513f"),  # 6 топь
		Color("b5893a"),  # 7 руда
		Color("8a8f50"),  # 8 степь
	]
	func set_data(d: Dictionary) -> void:
		w = int(d.get("w", 0)); h = int(d.get("h", 0))
		mat = d.get("mat", PackedByteArray())
		zz = d.get("z", PackedByteArray())
		res = d.get("res", PackedByteArray())
		queue_redraw()
	func _notification(what: int) -> void:
		if what == NOTIFICATION_RESIZED: queue_redraw()
	func _draw() -> void:
		if w == 0 or h == 0 or mat.size() < w * h: return
		var sz := size
		var r: float = minf(sz.x / ((w + 0.5) * sqrt(3.0)), sz.y / (h * 1.5 + 0.5))
		if r <= 0.0: return
		var hw: float = sqrt(3.0) * r
		var ox: float = (sz.x - (w + 0.5) * hw) * 0.5 + hw * 0.5
		var oy: float = (sz.y - (h * 1.5 + 0.5) * r) * 0.5 + r
		var outline := Color(0, 0, 0, 0.16)
		for ly in h:
			for lx in w:
				var k := ly * w + lx
				var cx: float = ox + lx * hw + (hw * 0.5 if (ly & 1) else 0.0)
				var cy: float = oy + ly * 1.5 * r
				var mi := int(mat[k])
				var base: Color = COLS[mi] if mi < COLS.size() else COLS[0]
				var t: float = (float(zz[k]) / 255.0 - 0.5) * 0.5
				var col: Color = base.lightened(t) if t > 0.0 else base.darkened(-t)
				var poly := PackedVector2Array()
				for a in 6:
					var ang: float = PI / 180.0 * (60.0 * a - 90.0)
					poly.append(Vector2(cx + r * cos(ang), cy + r * sin(ang)))
				draw_colored_polygon(poly, col)
				poly.append(poly[0])
				draw_polyline(poly, outline, 1.0)
				if res.size() > k and res[k] == 1:
					draw_circle(Vector2(cx, cy), r * 0.28, Color("ffd86b"))

# ---------------------------------------------------- ХОЛСТ ГЛОБАЛЬНОЙ КАРТЫ
# Подложка (рельеф/политика) + слои (границы/маршруты/дороги/племёна) с зумом и
# панорамой (как в HTML-вьюере). Данные берёт из owner_main (главный скрипт).
# ---------------------------------------------------- ХОЛСТ ГЛОБАЛЬНОЙ КАРТЫ
# Рендер 1:1 с HTML-вьюером: настоящие ГЕКСЫ (pointy-top) при зуме, прямоугольная
# растр-подложка при отдалении; чёткие границы стран, выделение гекса по клику;
# слои маршрутов/дорог/племён; зум колесом, панорама ЛКМ.
class MapCanvas extends Control:
	const HEXW := 1.7320508          # sqrt(3) — как в HTML
	const HEXV := 1.5
	const NB_EVEN := [Vector2i(1,0),Vector2i(0,-1),Vector2i(-1,-1),Vector2i(-1,0),Vector2i(-1,1),Vector2i(0,1)]
	const NB_ODD := [Vector2i(1,0),Vector2i(1,-1),Vector2i(0,-1),Vector2i(-1,0),Vector2i(0,1),Vector2i(1,1)]
	var owner_main
	var base_tex: ImageTexture
	var cam := Vector2.ZERO           # центр обзора в world-координатах (hex-единицы)
	var zoom := 0.0                   # px на hex-единицу (как cam.zoom в HTML)
	var selected := -1
	var show_borders := true
	var show_routes := false
	var show_roads := false
	var show_tribes := false
	var show_labels := true          # подписи объектов + вершины/вулканы (как в HTML)
	var _dragging := false
	var _moved := false
	var _press := Vector2.ZERO

	func set_base(img: Image) -> void:
		base_tex = ImageTexture.create_from_image(img); queue_redraw()
	func _notification(what: int) -> void:
		if what == NOTIFICATION_RESIZED: queue_redraw()
	func _wcx(c: int, r: int) -> float: return (c + (0.5 if (r & 1) else 0.0)) * HEXW + HEXW * 0.5
	func _wcy(r: int) -> float: return r * HEXV + 1.0
	func _s(wx: float, wy: float) -> Vector2: return (Vector2(wx, wy) - cam) * zoom + size * 0.5
	func _s2w(p: Vector2) -> Vector2: return (p - size * 0.5) / zoom + cam
	func _worldW(M) -> float: return M.mw * HEXW + HEXW
	func _worldH(M) -> float: return (M.mh - 1) * HEXV + 2.0
	func _fit() -> void:
		var M = owner_main
		if M == null or M.mw == 0: return
		if zoom <= 0.0:
			zoom = minf(size.x / _worldW(M), size.y / _worldH(M)) * 0.97
			if zoom <= 0.0: zoom = 1.0
			cam = Vector2(_worldW(M) * 0.5, _worldH(M) * 0.5)
	func _hexpoly(center: Vector2, s: float) -> PackedVector2Array:
		var p := PackedVector2Array()
		for k in 6:
			var a := PI / 180.0 * (60.0 * k + 30.0)
			p.append(center + Vector2(cos(a), sin(a)) * s)
		return p

	func _draw() -> void:
		var M = owner_main
		if M == null or M.mw == 0: return
		_fit()
		var mwi: int = M.mw
		var mhi: int = M.mh
		var pol: bool = (M.map_view == "political")
		var owner := PackedInt32Array()
		if pol and M.cur_frame >= 0 and M.cur_frame < M.frames.size():
			owner = M.frames[M.cur_frame]["owner"]
		var tl := _s2w(Vector2.ZERO)
		var br := _s2w(size)
		var cMin: int = maxi(0, int(floor(tl.x / HEXW)) - 1)
		var cMax: int = mini(mwi - 1, int(ceil(br.x / HEXW)) + 1)
		var rMin: int = maxi(0, int(floor((tl.y - 1.0) / HEXV)) - 1)
		var rMax: int = mini(mhi - 1, int(ceil((br.y - 1.0) / HEXV)) + 1)
		var vis: int = (cMax - cMin + 1) * (rMax - rMin + 1)

		if zoom < 2.4 or vis > 22000:
			# обзор: растровая подложка (быстро, nearest → чётко)
			if base_tex:
				var p0 := _s(0.0, 0.0)
				var p1 := _s(_worldW(M), _worldH(M))
				draw_texture_rect(base_tex, Rect2(p0, p1 - p0), false)
		else:
			# ГЕКСЫ (как в HTML): заливка тесселированных шестиугольников
			for r in range(rMin, rMax + 1):
				for c in range(cMin, cMax + 1):
					var i := r * mwi + c
					var ctr := _s(_wcx(c, r), _wcy(r))
					draw_colored_polygon(_hexpoly(ctr, zoom), M.map_hex_color(i, pol, owner))
			# чёткие границы стран: обводим приграничные гексы
			if pol and show_borders and owner.size() >= mwi * mhi:
				var bcol := Color(0.04, 0.04, 0.03, 0.9)
				var blw: float = maxf(1.0, zoom * 0.16)
				for r in range(rMin, rMax + 1):
					for c in range(cMin, cMax + 1):
						var o := owner[r * mwi + c]
						if o < 0: continue
						var nbs = NB_ODD if (r & 1) else NB_EVEN
						var edge := false
						for d in nbs:
							var nc: int = c + d.x; var nr: int = r + d.y
							if nc < 0 or nr < 0 or nc >= mwi or nr >= mhi: continue
							if owner[nr * mwi + nc] != o: edge = true; break
						if edge:
							var poly := _hexpoly(_s(_wcx(c, r), _wcy(r)), zoom)
							poly.append(poly[0])
							draw_polyline(poly, bcol, blw)
		# слои поверх (в любом режиме)
		_draw_paths(M.roads if show_roads else [], true)
		_draw_paths(M.routes if show_routes else [], false)
		if show_tribes: _draw_tribes(M, cMin, cMax, rMin, rMax)
		_draw_cities(M, cMin, cMax, rMin, rMax)
		# подписи и вершины/вулканы (1:1 с HTML drawLabels/drawPeaksVolc)
		if show_labels and not pol:
			_draw_peaks_volc(M)
			_draw_labels(M)
		# выделение гекса
		if selected >= 0 and selected < mwi * mhi:
			var sc := selected % mwi; var sr := selected / mwi
			var ctr := _s(_wcx(sc, sr), _wcy(sr))
			draw_polyline(_close(_hexpoly(ctr, zoom * 1.18)), Color(1, 1, 1, 0.95), maxf(1.4, zoom * 0.3))
			draw_polyline(_close(_hexpoly(ctr, zoom * 1.18)), Color(0.83, 0.33, 0.25), maxf(0.7, zoom * 0.16))

	func _close(p: PackedVector2Array) -> PackedVector2Array:
		var q := p.duplicate(); q.append(p[0]); return q

	# ── ПОДПИСИ ОБЪЕКТОВ (порт HTML drawLabels: размеры/цвета/масштаб 1:1) ──
	const LAB_SIZES := {"ocean": 20, "sea": 14, "bay": 10, "inlandsea": 13, "lake": 10,
		"continent": 17, "bigisland": 12, "island": 9, "archipelago": 12, "range": 11, "river": 8}
	const FEAT_RU := {"ocean": "океан", "sea": "море", "bay": "залив", "lake": "озеро",
		"inlandsea": "внутреннее море", "continent": "континент", "island": "остров",
		"bigisland": "большой остров", "archipelago": "архипелаг", "range": "хребет", "river": "река"}
	func _draw_labels(M) -> void:
		var font := ThemeDB.fallback_font
		for f in M.map_features:
			var t := str(f.get("type", ""))
			if not LAB_SIZES.has(t): continue
			var p := _s(float(f["cx"]) * HEXW + HEXW * 0.5, float(f["cy"]) * HEXV + 1.0)
			if p.x < -80 or p.x > size.x + 80 or p.y < -30 or p.y > size.y + 30: continue
			var fs := int(clampf(float(LAB_SIZES[t]) * maxf(0.5, zoom * 0.34), 8.0, 36.0))
			var water := (t == "ocean" or t == "sea" or t == "bay" or t == "inlandsea" or t == "lake")
			var ru: String = FEAT_RU[t]
			var label := ru.capitalize().substr(0, 1) + ru.substr(1) + " " + str(f.get("name", ""))
			var fill := Color(0.77, 0.855, 0.91, 0.93) if water else Color(0.96, 0.933, 0.86, 0.95)
			var stroke := Color(0.02, 0.06, 0.10, 0.85) if water else Color(0.03, 0.04, 0.02, 0.8)
			var pos := Vector2(p.x - 600.0, p.y + fs * 0.35)
			draw_string_outline(font, pos, label, HORIZONTAL_ALIGNMENT_CENTER, 1200.0, fs, maxi(2, int(fs * 0.18)), stroke)
			draw_string(font, pos, label, HORIZONTAL_ALIGNMENT_CENTER, 1200.0, fs, fill)

	# ── ВЕРШИНЫ/ВУЛКАНЫ (порт HTML drawPeaksVolc: треугольники + статус-цвет) ──
	func _tri(px: float, py: float, s: float, fill: Color, stroke: Color) -> void:
		var pts := PackedVector2Array([Vector2(px, py - s * 1.3), Vector2(px - s, py + s * 0.85), Vector2(px + s, py + s * 0.85)])
		draw_colored_polygon(pts, fill)
		draw_polyline(_close(pts), stroke, maxf(0.5, s * 0.22))
	func _draw_peaks_volc(M) -> void:
		var mwi: int = M.mw
		var s := clampf(zoom * 1.7, 3.0, 10.0)
		for p in M.map_peaks:
			var i := int(p["i"]); var c := i % mwi; var r := i / mwi
			var q := _s(_wcx(c, r), _wcy(r))
			if q.x < -20 or q.x > size.x + 20 or q.y < -20 or q.y > size.y + 20: continue
			_tri(q.x, q.y, s, Color(0.078, 0.063, 0.04, 0.82), Color("f0b964"))
		for v in M.map_volcanoes:
			var i := int(v["i"]); var c := i % mwi; var r := i / mwi
			var q := _s(_wcx(c, r), _wcy(r))
			if q.x < -20 or q.x > size.x + 20 or q.y < -20 or q.y > size.y + 20: continue
			var st := str(v.get("status", ""))
			var fc := Color("e2502f") if st == "active" else (Color("e0993a") if st == "dormant" else Color("9a948a"))
			_tri(q.x, q.y, s * 1.12, fc, Color(0.1, 0.078, 0.063))
			if st == "active" and zoom > 3.0:
				draw_circle(Vector2(q.x, q.y - s * 0.15), maxf(1.0, s * 0.24), Color("ffd9a0"))
	func _path_pts(path) -> PackedVector2Array:
		var pts := PackedVector2Array()
		for k in range(0, path.size() - 1, 2):
			pts.append(_s(_wcx(int(path[k]), int(path[k + 1])), _wcy(int(path[k + 1]))))
		return pts
	func _draw_paths(arr, road: bool) -> void:
		for e in arr:
			var pts := _path_pts(e.get("path", []))
			if pts.size() < 2: continue
			var sea := int(e.get("sea", 0)) == 1
			var col: Color
			if road: col = Color(0.47, 0.59, 0.69, 0.7) if sea else Color(0.63, 0.49, 0.27, 0.85)
			else: col = Color(0.43, 0.67, 0.9, 0.85) if sea else Color(0.86, 0.63, 0.31, 0.85)
			draw_polyline(pts, col, maxf(1.0, zoom * (0.16 if road else 0.18)))
	func _draw_tribes(M, cMin: int, cMax: int, rMin: int, rMax: int) -> void:
		if M.tribes_terr.size() < M.mw * M.mh or zoom < 2.0: return
		for r in range(rMin, rMax + 1):
			for c in range(cMin, cMax + 1):
				var t: int = M.tribes_terr[r * M.mw + c]
				if t < 0: continue
				draw_colored_polygon(_hexpoly(_s(_wcx(c, r), _wcy(r)), zoom),
					Color.from_hsv(fmod(t * 0.137, 1.0), 0.5, 0.95, 0.30))
	func _draw_cities(M, cMin: int, cMax: int, rMin: int, rMax: int) -> void:
		var year: int = int(M.year_slider.value) if M.year_slider else (1 << 30)
		for ct in M.cities:
			var x := int(ct["x"]); var y := int(ct["y"])
			if x < cMin or x > cMax or y < rMin or y > rMax: continue
			if int(ct["f"]) > year: continue
			if int(ct["r"]) >= 0 and int(ct["r"]) <= year: continue
			var p := _s(_wcx(x, y), _wcy(y))
			if int(ct["cap"]) == 1:
				draw_circle(p, maxf(2.0, zoom * 0.5), Color(0.96, 0.91, 0.78))
				draw_arc(p, maxf(2.0, zoom * 0.5), 0, TAU, 10, Color(0.1, 0.1, 0.1, 0.7), 1.0)
			elif zoom >= 2.0:
				draw_circle(p, maxf(1.0, zoom * 0.28), Color(0.82, 0.8, 0.72, 0.9))

	func _cell_at(p: Vector2) -> int:
		var M = owner_main
		if M == null or zoom <= 0.0: return -1
		var w := _s2w(p)
		var r := int(round((w.y - 1.0) / HEXV)); r = clampi(r, 0, M.mh - 1)
		var c := int(round((w.x - HEXW * 0.5 - (0.5 if (r & 1) else 0.0) * HEXW) / HEXW)); c = clampi(c, 0, M.mw - 1)
		return r * M.mw + c
	func _gui_input(ev: InputEvent) -> void:
		if ev is InputEventMouseButton:
			if ev.button_index == MOUSE_BUTTON_WHEEL_UP and ev.pressed: _zoom_at(ev.position, 1.2)
			elif ev.button_index == MOUSE_BUTTON_WHEEL_DOWN and ev.pressed: _zoom_at(ev.position, 1.0 / 1.2)
			elif ev.button_index == MOUSE_BUTTON_LEFT:
				if ev.pressed: _dragging = true; _moved = false; _press = ev.position
				else:
					_dragging = false
					if not _moved:
						var i := _cell_at(ev.position)
						if i >= 0: selected = i; queue_redraw(); owner_main._on_hex_click(i % owner_main.mw, i / owner_main.mw)
		elif ev is InputEventMouseMotion and _dragging:
			if ev.position.distance_to(_press) > 3.0: _moved = true
			if zoom > 0.0: cam -= ev.relative / zoom; queue_redraw()
	func _zoom_at(p: Vector2, f: float) -> void:
		if zoom <= 0.0: _fit()
		var before := _s2w(p)
		zoom = clampf(zoom * f, 0.3, 60.0)
		var after := _s2w(p)
		cam += before - after; queue_redraw()
