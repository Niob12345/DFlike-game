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
#   0.5 локальная гекс-карта высадки (плоскость; задел под раскопки/3D).
#  Код держим модульным (отдельные _build_*/_render_*/_on_*) для дальнейшего
#  расширения: новые вкладки/панели добавляются как самостоятельные функции.
# =====================================================================
const VERSION := "0.5.0"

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

# локальная карта («высадка»)
const LOCAL_SIZE := 32              # 32×32 ячеек — баланс детализации/производительности
var last_hex := Vector2i(-1, -1)    # последний выбранный гекс (для высадки)
var local_root: Control
var local_canvas                    # LocalCanvas (рисует гекс-плоскость)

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

	var col := VBoxContainer.new()
	col.add_theme_constant_override("separation", 16)
	pad.add_child(col)

	var title := Label.new(); title.text = "WORLDFORGE"
	title.add_theme_color_override("font_color", GOLD); title.add_theme_font_size_override("font_size", 40)
	col.add_child(title)
	var sub := Label.new(); sub.text = "Кузница миров — настройте параметры и выкуйте историю"
	sub.add_theme_color_override("font_color", MUTED); col.add_child(sub)

	col.add_child(_sep())

	# карта
	col.add_child(_row_label("Глобальная карта"))
	map_option = OptionButton.new(); col.add_child(map_option)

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

	var gen := Button.new(); gen.text = "⬡  Сгенерировать мир"
	gen.add_theme_font_size_override("font_size", 20); gen.pressed.connect(_on_generate)
	col.add_child(gen)

	status = Label.new(); status.add_theme_color_override("font_color", MUTED)
	col.add_child(status)

func _sep() -> Control:
	var s := ColorRect.new(); s.color = Color("332b48"); s.custom_minimum_size = Vector2(0, 1); return s

func _row_label(t: String) -> Label:
	var l := Label.new(); l.text = t; l.add_theme_color_override("font_color", MUTED); return l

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
	if maps.is_empty(): status.text = "Нет карты."; return
	var map_path: String = maps[map_option.selected].path
	var seed := int(seed_spin.value)
	var years := int(years_spin.value)
	var use_dir := director_check.button_pressed
	status.text = "Симуляция %d лет…" % years
	await get_tree().process_frame
	var t0 := Time.get_ticks_msec()
	data = wf.generate(map_path, seed, years, use_dir)
	var dt := Time.get_ticks_msec() - t0
	if data.has("error"): status.text = str(data["error"]); return
	status.text = "Готово: сид %d, %d лет за %d мс." % [seed, years, dt]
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
	var m: Dictionary = data.get("map", {})
	mw = int(m.get("w", 0)); mh = int(m.get("h", 0))
	terrain = _decode_rle(m.get("terrain", []))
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

	var back := Button.new(); back.text = "← Меню"; back.pressed.connect(func(): world_root.visible = false; menu_root.visible = true); hb.add_child(back)
	var ttl := Label.new(); ttl.text = "Хроника сида %d" % int((data.get("meta", {}) as Dictionary).get("seed", 0))
	ttl.add_theme_color_override("font_color", GOLD); ttl.add_theme_font_size_override("font_size", 18); hb.add_child(ttl)

	hb.add_child(_row_label("Год"))
	year_label = Label.new(); year_label.add_theme_color_override("font_color", VELLUM); year_label.custom_minimum_size = Vector2(64, 0); hb.add_child(year_label)
	year_slider = HSlider.new(); year_slider.min_value = 0; year_slider.max_value = years_total(); year_slider.step = 1
	year_slider.value = years_total(); year_slider.size_flags_horizontal = Control.SIZE_EXPAND_FILL; year_slider.custom_minimum_size = Vector2(240, 0)
	year_slider.value_changed.connect(func(_v): _on_year_changed()); hb.add_child(year_slider)
	play_btn = Button.new(); play_btn.text = "▶"; play_btn.pressed.connect(_toggle_play); hb.add_child(play_btn)

	var save_btn := Button.new(); save_btn.text = "💾 Сохранить историю"; save_btn.pressed.connect(_on_save); hb.add_child(save_btn)
	var saveworld_btn := Button.new(); saveworld_btn.text = "🗺 Сохранить мир"; saveworld_btn.tooltip_text = "Сохранить карту (.world) и историю в папку worlds/"; saveworld_btn.pressed.connect(_on_save_world); hb.add_child(saveworld_btn)

	# тело: карта | энциклопедия
	var split := HSplitContainer.new(); split.size_flags_vertical = Control.SIZE_EXPAND_FILL; split.split_offset = 640
	world_root.add_child(split)

	var mapwrap := PanelContainer.new()
	var ms := StyleBoxFlat.new(); ms.bg_color = Color("0c0a14"); mapwrap.add_theme_stylebox_override("panel", ms)
	mapwrap.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	map_tex = TextureRect.new()
	map_tex.expand_mode = TextureRect.EXPAND_IGNORE_SIZE
	map_tex.stretch_mode = TextureRect.STRETCH_KEEP_ASPECT_CENTERED
	map_tex.size_flags_horizontal = Control.SIZE_EXPAND_FILL; map_tex.size_flags_vertical = Control.SIZE_EXPAND_FILL
	map_tex.mouse_filter = Control.MOUSE_FILTER_STOP
	map_tex.gui_input.connect(_on_map_input)
	mapwrap.add_child(map_tex); split.add_child(mapwrap)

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
	detail.text = "[i][color=#9387ac]Кликните страну на карте или активное название в тексте — здесь появится её история.[/color][/i]"
	_on_year_changed()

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
	if fi != cur_frame:
		cur_frame = fi
		map_tex.texture = _frame_texture(fi)
	if enc_mode == "year":
		_render_year(year)

func _set_enc_mode(m: String) -> void:
	enc_mode = m
	if overview_btn: overview_btn.button_pressed = (m == "overview")
	if year_mode_btn: year_mode_btn.button_pressed = (m == "year")
	if m == "overview": _render_overview()
	else: _render_year(int(year_slider.value))

func _frame_texture(fi: int) -> ImageTexture:
	if tex_cache.has(fi): return tex_cache[fi]
	var owner: PackedInt32Array = frames[fi]["owner"]
	var img := Image.create_empty(mw, mh, false, Image.FORMAT_RGB8)
	for i in (mw * mh):
		var col: Color
		if i < terrain.size() and terrain[i] == 0:
			col = Color(0.08, 0.10, 0.13)                 # океан
		else:
			col = Color(0.32, 0.32, 0.30)                 # суша (серая база)
			if i < owner.size() and owner[i] >= 0:
				var rc = realm_colors.get(str(owner[i]), null)
				if rc != null: col = (col as Color).lerp(rc, 0.7)
		img.set_pixel(i % mw, i / mw, col)
	# города/столицы текущего года
	var year := int(year_slider.value)
	for c in cities:
		if int(c["f"]) > year: continue
		if int(c["r"]) >= 0 and int(c["r"]) <= year: continue
		var x := int(c["x"]); var y := int(c["y"])
		if x >= 0 and x < mw and y >= 0 and y < mh:
			img.set_pixel(x, y, Color(0.95, 0.91, 0.78) if int(c["cap"]) == 1 else Color(0.8, 0.78, 0.7))
	var tex := ImageTexture.create_from_image(img)
	tex_cache[fi] = tex
	return tex

func _on_map_input(ev: InputEvent) -> void:
	if ev is InputEventMouseButton and ev.pressed and ev.button_index == MOUSE_BUTTON_LEFT:
		var tw := map_tex.size
		if mw == 0 or mh == 0: return
		# учёт KEEP_ASPECT_CENTERED
		var sc: float = min(tw.x / float(mw), tw.y / float(mh))
		var dw := mw * sc; var dh := mh * sc
		var ox := (tw.x - dw) * 0.5; var oy := (tw.y - dh) * 0.5
		var lx: float = (ev.position.x - ox) / sc
		var ly: float = (ev.position.y - oy) / sc
		if lx < 0 or ly < 0 or lx >= mw or ly >= mh: return
		_show_hex(int(lx), int(ly))

# Инфо гекса (хук будущего генератора ЛОКАЛЬНОЙ карты — «высадка»).
func _show_hex(x: int, y: int) -> void:
	if wf == null: return
	last_hex = Vector2i(x, y)
	var h: Dictionary = wf.hex_info(x, y)
	if h.has("error"):
		detail.text = "[color=#9387ac]%s[/color]" % str(h["error"]); return
	var b := "[font_size=20][color=%s]Гекс (%d, %d)[/color][/font_size]\n" % [_hx(GOLD), x, y]
	b += "[color=#bcae93]%s[/color]" % _strip(str(h.get("biomeName", "")))
	if not bool(h.get("ocean", false)):
		b += "  [color=#9387ac]· %.0f м · %.1f°C · влажн. %.2f · плодор. %.2f[/color]" % [
			float(h.get("elevation_m", 0)), float(h.get("tempC", 0)), float(h.get("moisture", 0)), float(h.get("fertility", 0))]
	b += "\n"
	var rc := int(h.get("riverClass", 0))
	if rc > 0:
		var rn: String = ["", "ручей", "река", "большая река"][clampi(rc, 0, 3)]
		if bool(h.get("waterfall", false)): rn += " · водопад"
		if bool(h.get("salineLake", false)): rn += " · солёное озеро"
		b += "[color=#7fb0e6]%s[/color]\n" % rn
	var rich := int(h.get("resourceRichness", 0))
	if rich > 0: b += "[color=#cba45a]Богатство недр/ресурсов: %d[/color]\n" % rich
	var fa: Dictionary = h.get("fauna", {})
	var tags := []
	if bool(fa.get("bigGame", false)): tags.append("крупная дичь")
	if bool(fa.get("rareMagical", false)): tags.append("редкая/магическая фауна")
	if bool(fa.get("marineHarvest", false)): tags.append("морской промысел")
	if tags.size() > 0: b += "[color=#bcae93]Фауна:[/color] %s\n" % ", ".join(tags)
	var owner := int(h.get("owner", -1))
	if owner >= 0: b += "[color=#bcae93]Владелец:[/color] %s\n" % _state_link(owner)
	else: b += "[color=#9387ac]Ничейные земли.[/color]\n"
	if h.has("tribe"): b += "[color=#bcae93]Племя:[/color] %s\n" % _strip(str(h["tribe"]))
	b += "\n[url=land:%d,%d][font_size=16][color=%s]▶ Высадиться (локальная карта)[/color][/font_size][/url]" % [x, y, _hx(GOLD)]
	detail.text = b
	detail.scroll_to_line(0)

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
				b += "  [color=%s]☠ %s[/color] [color=#9387ac](%s)[/color]\n" % [_hx(CRIMSON), _strip(str(t.get("name", ""))), str(t.get("outcome", ""))]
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
		b += "\n[color=%s]☠ Мировые угрозы:[/color]\n" % _hx(CRIMSON)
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
	play_btn.text = "⏸" if playing else "▶"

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
	if maps.size() > 0:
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
