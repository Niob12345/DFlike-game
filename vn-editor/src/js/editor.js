/* VN Editor — логика интерфейса редактора. */
(function () {
  'use strict';

  var project = null;
  var currentSceneId = null;
  var selectedCmd = -1;
  var selectedChar = null, selectedAsset = null, selectedMg = null;
  var previewPlayer = null, themePlayer = null;
  var desktop = window.vnDesktop || null; // мост Electron (preload.js), null в браузере
  var currentFilePath = null;

  var $ = function (sel) { return document.querySelector(sel); };
  var $$ = function (sel) { return Array.prototype.slice.call(document.querySelectorAll(sel)); };

  function esc(s) { return String(s == null ? '' : s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;').replace(/"/g, '&quot;'); }
  function toast(msg) {
    var t = $('#toast');
    t.textContent = msg; t.style.display = 'block';
    clearTimeout(toast._t);
    toast._t = setTimeout(function () { t.style.display = 'none'; }, 2600);
  }
  function uid(prefix, list) {
    var i = 1;
    while (list.some(function (x) { return x.id === prefix + i; })) i++;
    return prefix + i;
  }
  function scene() { return project.scenes.find(function (s) { return s.id === currentSceneId; }); }

  /* ================= Автосохранение ================= */
  function persist() {
    try { localStorage.setItem('vned_autosave', JSON.stringify(project)); } catch (e) { /* квота: игнорируем */ }
  }
  function markDirty() { persist(); renderTitle(); }

  /* ================= Модальные окна ================= */
  function modal(html, onOpen) {
    $('#modal').innerHTML = html;
    $('#modal-back').classList.add('open');
    if (onOpen) onOpen($('#modal'));
  }
  function closeModal() { $('#modal-back').classList.remove('open'); $('#modal').innerHTML = ''; }
  $('#modal-back').addEventListener('click', function (e) { if (e.target === this) closeModal(); });

  function prompt2(title, value, cb) {
    modal('<h3>' + esc(title) + '</h3><input id="m-input" style="width:100%" value="' + esc(value || '') + '">' +
      '<div class="row" style="margin-top:14px;justify-content:flex-end"><button class="fixed" id="m-cancel">Отмена</button><button class="fixed primary" id="m-ok">ОК</button></div>',
      function (m) {
        var inp = m.querySelector('#m-input');
        inp.focus(); inp.select();
        var ok = function () { closeModal(); cb(inp.value); };
        m.querySelector('#m-ok').onclick = ok;
        inp.onkeydown = function (e) { if (e.key === 'Enter') ok(); };
        m.querySelector('#m-cancel').onclick = closeModal;
      });
  }
  function confirm2(text, cb) {
    modal('<p>' + esc(text) + '</p><div class="row" style="justify-content:flex-end"><button class="fixed" id="m-cancel">Отмена</button><button class="fixed danger" id="m-ok">Удалить</button></div>',
      function (m) {
        m.querySelector('#m-ok').onclick = function () { closeModal(); cb(); };
        m.querySelector('#m-cancel').onclick = closeModal;
      });
  }

  /* ================= Вкладки ================= */
  $$('#tabs .tab').forEach(function (t) {
    t.onclick = function () {
      $$('#tabs .tab').forEach(function (x) { x.classList.remove('active'); });
      $$('.panel').forEach(function (x) { x.classList.remove('active'); });
      t.classList.add('active');
      document.querySelector('[data-panel="' + t.dataset.tab + '"]').classList.add('active');
      if (t.dataset.tab === 'theme') renderTheme();
      if (t.dataset.tab === 'preview') renderPreviewToolbar();
      else stopPreview();
      renderAll();
    };
  });

  /* ================= Верхняя панель ================= */
  function renderTitle() {
    $('#project-title').textContent = (project.meta.title || 'без названия') + (currentFilePath ? ' — ' + currentFilePath : '');
  }

  $('#btn-new').onclick = function () {
    confirm2('Создать новый проект? Несохранённые изменения будут потеряны.', function () {
      loadProject(VNEngine.emptyProject());
      currentFilePath = null;
      toast('Создан новый проект');
    });
  };
  $('#btn-demo').onclick = function () {
    confirm2('Загрузить демо-проект? Текущий проект будет заменён.', function () {
      loadProject(VNDemoProject());
      currentFilePath = null;
      toast('Демо-проект загружен');
    });
  };

  $('#btn-save').onclick = function () {
    var json = JSON.stringify(project, null, 2);
    if (desktop) {
      desktop.saveProject(json, currentFilePath).then(function (path) {
        if (path) { currentFilePath = path; renderTitle(); toast('Сохранено: ' + path); }
      });
    } else {
      var blob = new Blob([json], { type: 'application/json' });
      var a = document.createElement('a');
      a.href = URL.createObjectURL(blob);
      a.download = (project.meta.title || 'project').replace(/[^\wа-яА-ЯёЁ -]/g, '_') + '.vnproj.json';
      a.click();
      toast('Проект скачан как файл');
    }
  };

  $('#btn-open').onclick = function () {
    if (desktop) {
      desktop.openProject().then(function (res) {
        if (!res) return;
        tryLoadJson(res.content, res.path);
      });
    } else {
      var inp = document.createElement('input');
      inp.type = 'file'; inp.accept = '.json,.vnproj';
      inp.onchange = function () {
        var f = inp.files[0]; if (!f) return;
        var r = new FileReader();
        r.onload = function () { tryLoadJson(r.result, f.name); };
        r.readAsText(f);
      };
      inp.click();
    }
  };
  function tryLoadJson(text, path) {
    try {
      var p = JSON.parse(text);
      if (!p.scenes || !p.meta) throw new Error('Это не проект VN Editor');
      loadProject(p);
      currentFilePath = path || null;
      toast('Проект открыт');
    } catch (e) { toast('Ошибка открытия: ' + e.message); }
  }

  $('#btn-validate').onclick = function () {
    var problems = VNEngine.validateProject(project);
    modal('<h3>Проверка проекта</h3>' + (problems.length
      ? '<div class="problems">' + problems.map(esc).join('\n') + '</div>'
      : '<p style="color:var(--ok)">✔ Проблем не найдено</p>') +
      '<div class="row" style="justify-content:flex-end;margin-top:12px"><button class="fixed" onclick="document.querySelector(\'#modal-back\').classList.remove(\'open\')">Закрыть</button></div>');
  };

  /* ---- экспорт ---- */
  function fetchSource(file) {
    if (desktop) return desktop.readAppFile(file);
    return fetch(file).then(function (r) { return r.text(); });
  }
  $('#btn-export').onclick = function () {
    var problems = VNEngine.validateProject(project);
    if (problems.length) { toast('Сначала исправьте ошибки (кнопка «Проверить»)'); return; }
    Promise.all([fetchSource('js/engine.js'), fetchSource('js/player.js')]).then(function (srcs) {
      var html = VNExporter.buildStandaloneHtml(project, srcs[0], srcs[1]);
      var fname = (project.meta.title || 'game').replace(/[^\wа-яА-ЯёЁ -]/g, '_') + '.html';
      if (desktop) {
        desktop.exportGame(html, fname).then(function (path) { if (path) toast('Игра экспортирована: ' + path); });
      } else {
        var a = document.createElement('a');
        a.href = URL.createObjectURL(new Blob([html], { type: 'text/html' }));
        a.download = fname;
        a.click();
        toast('Игра скачана одним HTML-файлом');
      }
    }).catch(function (e) { toast('Ошибка экспорта: ' + e.message); });
  };

  /* ================= Сцены ================= */
  var CMD_META = {
    say:        { icon: '💬', name: 'Реплика' },
    background: { icon: '🖼️', name: 'Фон' },
    show:       { icon: '🧍', name: 'Показать персонажа' },
    hide:       { icon: '🚪', name: 'Убрать персонажа' },
    choice:     { icon: '🔀', name: 'Выбор' },
    set:        { icon: '🔢', name: 'Переменная' },
    if:         { icon: '❓', name: 'Условие' },
    jump:       { icon: '➡️', name: 'Переход' },
    music:      { icon: '🎵', name: 'Музыка' },
    sound:      { icon: '🔊', name: 'Звук' },
    wait:       { icon: '⏱️', name: 'Пауза' },
    minigame:   { icon: '🎮', name: 'Мини-игра' },
    comment:    { icon: '📝', name: 'Комментарий' },
    end:        { icon: '🏁', name: 'Конец' }
  };

  function renderScenes() {
    var list = $('#scene-list');
    list.innerHTML = '';
    project.scenes.forEach(function (s) {
      var d = document.createElement('div');
      d.className = 'scene-item' + (s.id === currentSceneId ? ' active' : '');
      d.innerHTML = '<span>' + (s.id === project.meta.startScene ? '<span class="start-mark" title="стартовая">★</span> ' : '') + esc(s.name || s.id) + '</span><span class="sid">' + esc(s.id) + '</span>';
      d.onclick = function () { currentSceneId = s.id; selectedCmd = -1; renderScenes(); renderCmds(); };
      list.appendChild(d);
    });
    var sc = scene();
    $('#scene-head-name').innerHTML = sc ? '<b>' + esc(sc.name || sc.id) + '</b> <span class="sid">(' + esc(sc.id) + ')</span>' : '';
  }

  $('#btn-add-scene').onclick = function () {
    prompt2('Название новой сцены', 'Новая сцена', function (name) {
      if (!name) return;
      var id = uid('scene', project.scenes);
      project.scenes.push({ id: id, name: name, commands: [] });
      currentSceneId = id; selectedCmd = -1;
      markDirty(); renderScenes(); renderCmds();
    });
  };
  $('#btn-scene-rename').onclick = function () {
    var sc = scene(); if (!sc) return;
    prompt2('Новое название сцены', sc.name, function (name) { if (name) { sc.name = name; markDirty(); renderScenes(); } });
  };
  $('#btn-scene-start').onclick = function () {
    if (!scene()) return;
    project.meta.startScene = currentSceneId;
    markDirty(); renderScenes(); toast('Стартовая сцена: ' + scene().name);
  };
  $('#btn-scene-del').onclick = function () {
    var sc = scene(); if (!sc) return;
    if (project.scenes.length <= 1) { toast('Нельзя удалить последнюю сцену'); return; }
    confirm2('Удалить сцену «' + (sc.name || sc.id) + '»?', function () {
      project.scenes = project.scenes.filter(function (s) { return s.id !== sc.id; });
      currentSceneId = project.scenes[0].id; selectedCmd = -1;
      markDirty(); renderScenes(); renderCmds();
    });
  };

  /* ---- список команд ---- */
  function cmdSummary(cmd) {
    var ch = project.characters.find(function (c) { return c.id === cmd.character; });
    var asset = project.assets.find(function (a) { return a.id === cmd.asset; });
    switch (cmd.type) {
      case 'say': return (ch ? '<span class="cmd-say-name" style="color:' + esc(ch.color || '#ffd166') + '">' + esc(ch.name) + ':</span> ' : '<i>рассказчик:</i> ') + esc(cmd.text || '');
      case 'background': return esc(asset ? asset.name : cmd.asset || '—');
      case 'show': return esc(ch ? ch.name : cmd.character) + ' (' + esc(cmd.emotion || 'normal') + ', ' + esc(cmd.position || 'center') + ')';
      case 'hide': return esc(ch ? ch.name : cmd.character);
      case 'choice': return (cmd.options || []).map(function (o) { return esc(o.text); }).join(' / ') || '— пусто —';
      case 'set': return esc(cmd.variable) + ' ' + esc(cmd.op || '=') + ' ' + esc(cmd.value);
      case 'if': return esc(cmd.condition) + ' → ' + esc(cmd.jumpTrue || '…') + (cmd.jumpFalse ? ' / ' + esc(cmd.jumpFalse) : '');
      case 'jump': return '→ ' + esc(cmd.scene);
      case 'music': return esc(cmd.asset === 'stop' ? '⏹ стоп' : (asset ? asset.name : cmd.asset || '—'));
      case 'sound': return esc(asset ? asset.name : cmd.asset || '—');
      case 'wait': return (cmd.ms || 1000) + ' мс';
      case 'minigame': { var mg = project.minigames.find(function (m) { return m.id === cmd.id; }); return esc(mg ? mg.name : cmd.id) + (cmd.resultVar ? ' → ' + esc(cmd.resultVar) : ''); }
      case 'comment': return '<i>' + esc(cmd.text || '') + '</i>';
      case 'end': return 'конец игры';
      default: return '';
    }
  }

  function renderCmds() {
    var sc = scene();
    var list = $('#cmd-list');
    list.innerHTML = '';
    if (!sc) return;
    if (!sc.commands.length) list.innerHTML = '<div class="empty-note">Сцена пуста — добавьте команды кнопками внизу</div>';
    sc.commands.forEach(function (cmd, i) {
      var meta = CMD_META[cmd.type] || { icon: '?', name: cmd.type };
      var d = document.createElement('div');
      d.className = 'cmd-item' + (i === selectedCmd ? ' selected' : '');
      d.innerHTML = '<div class="cmd-icon">' + meta.icon + '</div>' +
        '<div class="cmd-body"><div class="cmd-type">' + (i + 1) + '. ' + meta.name + '</div><div class="cmd-text">' + cmdSummary(cmd) + '</div></div>' +
        '<div class="cmd-actions">' +
        '<button class="small" data-act="up" title="вверх">↑</button>' +
        '<button class="small" data-act="down" title="вниз">↓</button>' +
        '<button class="small" data-act="dup" title="дублировать">⧉</button>' +
        '<button class="small danger" data-act="del" title="удалить">✕</button></div>';
      d.onclick = function (e) {
        var act = e.target.dataset && e.target.dataset.act;
        if (act) {
          e.stopPropagation();
          if (act === 'up' && i > 0) { sc.commands.splice(i - 1, 0, sc.commands.splice(i, 1)[0]); selectedCmd = i - 1; }
          if (act === 'down' && i < sc.commands.length - 1) { sc.commands.splice(i + 1, 0, sc.commands.splice(i, 1)[0]); selectedCmd = i + 1; }
          if (act === 'dup') { sc.commands.splice(i + 1, 0, JSON.parse(JSON.stringify(cmd))); selectedCmd = i + 1; }
          if (act === 'del') { sc.commands.splice(i, 1); selectedCmd = -1; }
          markDirty(); renderCmds(); renderInspector();
          return;
        }
        selectedCmd = i;
        renderCmds(); renderInspector();
      };
      list.appendChild(d);
    });
    var sel = list.querySelector('.cmd-item.selected');
    if (sel) sel.scrollIntoView({ block: 'nearest' });
  }

  /* ---- панель добавления команд ---- */
  function renderAddBar() {
    var bar = $('#add-cmd-bar');
    bar.innerHTML = '';
    Object.keys(CMD_META).forEach(function (type) {
      var b = document.createElement('button');
      b.className = 'small';
      b.textContent = CMD_META[type].icon + ' ' + CMD_META[type].name;
      b.onclick = function () { addCmd(type); };
      bar.appendChild(b);
    });
  }
  function addCmd(type) {
    var sc = scene(); if (!sc) return;
    var defaults = {
      say: { type: 'say', character: null, text: '' },
      background: { type: 'background', asset: (project.assets.find(function (a) { return a.type === 'image'; }) || {}).id || '' },
      show: { type: 'show', character: (project.characters[0] || {}).id || '', emotion: 'normal', position: 'center' },
      hide: { type: 'hide', character: (project.characters[0] || {}).id || '' },
      choice: { type: 'choice', options: [{ text: 'Вариант 1', jump: '' }] },
      set: { type: 'set', variable: (project.variables[0] || {}).name || 'var1', op: '=', value: '1' },
      if: { type: 'if', condition: '', jumpTrue: '', jumpFalse: '' },
      jump: { type: 'jump', scene: (project.scenes[0] || {}).id || '' },
      music: { type: 'music', asset: '', loop: true },
      sound: { type: 'sound', asset: '' },
      wait: { type: 'wait', ms: 1000 },
      minigame: { type: 'minigame', id: (project.minigames[0] || {}).id || '', resultVar: '' },
      comment: { type: 'comment', text: '' },
      end: { type: 'end' }
    };
    var pos = selectedCmd >= 0 ? selectedCmd + 1 : sc.commands.length;
    sc.commands.splice(pos, 0, defaults[type]);
    selectedCmd = pos;
    markDirty(); renderCmds(); renderInspector();
  }

  /* ---- инспектор команды ---- */
  function field(label, inner) { return '<label>' + esc(label) + '</label>' + inner; }
  function selCharacter(value, allowNarrator) {
    var opts = (allowNarrator ? '<option value="">— рассказчик —</option>' : '');
    project.characters.forEach(function (c) { opts += '<option value="' + esc(c.id) + '"' + (c.id === value ? ' selected' : '') + '>' + esc(c.name) + '</option>'; });
    return '<select data-k="character">' + opts + '</select>';
  }
  function selScene(key, value, allowEmpty) {
    var opts = allowEmpty ? '<option value="">— дальше по сцене —</option>' : '<option value="">—</option>';
    project.scenes.forEach(function (s) { opts += '<option value="' + esc(s.id) + '"' + (s.id === value ? ' selected' : '') + '>' + esc(s.name || s.id) + '</option>'; });
    return '<select data-k="' + key + '">' + opts + '</select>';
  }
  function selAsset(value, type, allowStop) {
    var opts = '<option value="">—</option>' + (allowStop ? '<option value="stop"' + (value === 'stop' ? ' selected' : '') + '>⏹ остановить</option>' : '');
    project.assets.filter(function (a) { return !type || a.type === type; }).forEach(function (a) {
      opts += '<option value="' + esc(a.id) + '"' + (a.id === value ? ' selected' : '') + '>' + esc(a.name) + '</option>';
    });
    return '<select data-k="asset">' + opts + '</select>';
  }
  function selEmotion(cmd) {
    var ch = project.characters.find(function (c) { return c.id === cmd.character; });
    var emotions = ch && ch.sprites ? Object.keys(ch.sprites) : [];
    if (!emotions.length) emotions = ['normal'];
    return '<select data-k="emotion">' + emotions.map(function (e) {
      return '<option value="' + esc(e) + '"' + (e === (cmd.emotion || 'normal') ? ' selected' : '') + '>' + esc(e) + '</option>';
    }).join('') + '</select>';
  }

  function renderInspector() {
    var box = $('#cmd-inspector');
    var sc = scene();
    if (!sc || selectedCmd < 0 || !sc.commands[selectedCmd]) {
      box.innerHTML = '<div class="empty-note">Выберите команду или добавьте новую</div>';
      return;
    }
    var cmd = sc.commands[selectedCmd];
    var meta = CMD_META[cmd.type];
    var h = '<h3>' + meta.icon + ' ' + meta.name + '</h3>';

    switch (cmd.type) {
      case 'say':
        h += field('Говорит', selCharacter(cmd.character, true));
        if (cmd.character) h += field('Эмоция (сменить спрайт)', selEmotion(cmd));
        h += field('Текст', '<textarea data-k="text" rows="5">' + esc(cmd.text) + '</textarea>');
        h += '<p class="hint">В тексте работают подстановки: {имя_переменной}</p>';
        break;
      case 'background':
        h += field('Фон', selAsset(cmd.asset, 'image'));
        break;
      case 'show':
        h += field('Персонаж', selCharacter(cmd.character, false));
        h += field('Эмоция', selEmotion(cmd));
        h += field('Позиция', '<select data-k="position">' + ['left', 'center', 'right'].map(function (p) {
          return '<option value="' + p + '"' + (p === (cmd.position || 'center') ? ' selected' : '') + '>' + { left: 'слева', center: 'по центру', right: 'справа' }[p] + '</option>';
        }).join('') + '</select>');
        break;
      case 'hide':
        h += field('Персонаж', selCharacter(cmd.character, false));
        break;
      case 'choice':
        (cmd.options || []).forEach(function (opt, i) {
          h += '<hr class="sep"><div class="row"><b class="fixed">Вариант ' + (i + 1) + '</b><span></span><button class="small danger fixed" data-optdel="' + i + '">✕</button></div>';
          h += field('Текст', '<input data-opt="' + i + '" data-ok="text" value="' + esc(opt.text) + '">');
          h += field('Переход', selScene('__opt', opt.jump, true).replace('data-k="__opt"', 'data-opt="' + i + '" data-ok="jump"'));
          h += field('Условие показа (пусто = всегда)', '<input class="mono" data-opt="' + i + '" data-ok="condition" value="' + esc(opt.condition || '') + '" placeholder="напр. affection >= 2">');
        });
        h += '<hr class="sep"><button id="opt-add" class="small">+ добавить вариант</button>';
        break;
      case 'set':
        h += field('Переменная', '<input data-k="variable" value="' + esc(cmd.variable) + '" list="var-names"><datalist id="var-names">' +
          project.variables.map(function (v) { return '<option value="' + esc(v.name) + '">'; }).join('') + '</datalist>');
        h += field('Операция', '<select data-k="op">' + ['=', '+', '-'].map(function (o) { return '<option' + (o === (cmd.op || '=') ? ' selected' : '') + '>' + o + '</option>'; }).join('') + '</select>');
        h += field('Значение / выражение', '<input class="mono" data-k="value" value="' + esc(cmd.value) + '" placeholder=\'число, "строка" или выражение\'>');
        break;
      case 'if':
        h += field('Условие', '<input class="mono" data-k="condition" value="' + esc(cmd.condition || '') + '" placeholder="напр. stars >= 8 && flag">');
        h += field('Если истинно → сцена', selScene('jumpTrue', cmd.jumpTrue, true));
        h += field('Если ложно → сцена', selScene('jumpFalse', cmd.jumpFalse, true));
        break;
      case 'jump':
        h += field('Сцена', selScene('scene', cmd.scene, false));
        break;
      case 'music':
        h += field('Трек', selAsset(cmd.asset, 'audio', true));
        h += field('Повтор', '<select data-k="loop"><option value="true"' + (cmd.loop !== false ? ' selected' : '') + '>да</option><option value="false"' + (cmd.loop === false ? ' selected' : '') + '>нет</option></select>');
        break;
      case 'sound':
        h += field('Звук', selAsset(cmd.asset, 'audio'));
        break;
      case 'wait':
        h += field('Длительность, мс', '<input type="number" data-k="ms" value="' + (cmd.ms || 1000) + '">');
        break;
      case 'minigame':
        h += field('Мини-игра', '<select data-k="id">' + project.minigames.map(function (m) {
          return '<option value="' + esc(m.id) + '"' + (m.id === cmd.id ? ' selected' : '') + '>' + esc(m.name) + '</option>';
        }).join('') + '</select>');
        h += field('Результат → переменная', '<input data-k="resultVar" value="' + esc(cmd.resultVar || '') + '">');
        h += '<p class="hint">Мини-игры создаются на вкладке «Мини-игры». Результат из api.finish(x) попадёт в указанную переменную.</p>';
        break;
      case 'comment':
        h += field('Заметка (не видна игроку)', '<textarea data-k="text" rows="3">' + esc(cmd.text || '') + '</textarea>');
        break;
      case 'end':
        h += '<p class="hint">Игра завершится на этой команде.</p>';
        break;
    }
    box.innerHTML = h;

    /* привязка изменений */
    $$('#cmd-inspector [data-k]').forEach(function (inp) {
      inp.addEventListener('input', function () {
        var k = inp.dataset.k, v = inp.value;
        if (inp.type === 'number') v = Number(v);
        if (k === 'loop') v = v === 'true';
        if (k === 'character' && v === '') v = null;
        cmd[k] = v;
        markDirty(); renderCmds();
        if (k === 'character') renderInspector(); // обновить список эмоций
      });
    });
    $$('#cmd-inspector [data-opt]').forEach(function (inp) {
      inp.addEventListener('input', function () {
        cmd.options[Number(inp.dataset.opt)][inp.dataset.ok] = inp.value;
        markDirty(); renderCmds();
      });
    });
    $$('#cmd-inspector [data-optdel]').forEach(function (b) {
      b.onclick = function () { cmd.options.splice(Number(b.dataset.optdel), 1); markDirty(); renderCmds(); renderInspector(); };
    });
    var optAdd = $('#opt-add');
    if (optAdd) optAdd.onclick = function () { cmd.options.push({ text: 'Вариант ' + (cmd.options.length + 1), jump: '' }); markDirty(); renderCmds(); renderInspector(); };
  }

  /* ================= Персонажи ================= */
  function renderChars() {
    var box = $('#char-cards');
    box.innerHTML = '';
    if (!project.characters.length) box.innerHTML = '<div class="empty-note">Персонажей пока нет</div>';
    project.characters.forEach(function (c) {
      var firstSprite = c.sprites && Object.keys(c.sprites).length ? assetUrl(c.sprites[Object.keys(c.sprites)[0]]) : '';
      var d = document.createElement('div');
      d.className = 'card';
      d.innerHTML = '<div class="thumb" style="' + (firstSprite ? 'background-image:url(' + JSON.stringify(firstSprite) + ')' : '') + '">' + (firstSprite ? '' : '🧍') + '</div>' +
        '<div class="name" style="color:' + esc(c.color || '#fff') + '">' + esc(c.name) + '</div><div class="sub">' + esc(c.id) + ' · эмоций: ' + (c.sprites ? Object.keys(c.sprites).length : 0) + '</div>';
      d.onclick = function () { selectedChar = c.id; renderChars(); renderCharForm(); };
      if (c.id === selectedChar) d.style.borderColor = 'var(--accent)';
      box.appendChild(d);
    });
  }
  $('#btn-add-char').onclick = function () {
    var id = uid('char', project.characters);
    project.characters.push({ id: id, name: 'Новый персонаж', color: '#ffd166', sprites: {} });
    selectedChar = id;
    markDirty(); renderChars(); renderCharForm();
  };
  function renderCharForm() {
    var box = $('#char-form');
    var c = project.characters.find(function (x) { return x.id === selectedChar; });
    if (!c) { box.innerHTML = '<div class="empty-note">Выберите персонажа</div>'; return; }
    var h = '<h3 style="color:var(--accent2)">Персонаж</h3>';
    h += field('ID (для сценария)', '<input id="cf-id" value="' + esc(c.id) + '">');
    h += field('Имя (видит игрок)', '<input id="cf-name" value="' + esc(c.name) + '">');
    h += field('Цвет имени', '<input type="color" id="cf-color" value="' + esc(c.color || '#ffd166') + '">');
    h += '<hr class="sep"><b>Спрайты по эмоциям</b><p class="hint">Эмоция выбирается в командах «Показать персонажа» и «Реплика».</p>';
    Object.keys(c.sprites || {}).forEach(function (emo) {
      h += '<div class="row" style="margin-top:6px"><input value="' + esc(emo) + '" data-emo-name="' + esc(emo) + '">' +
        selAsset(c.sprites[emo], 'image').replace('data-k="asset"', 'data-emo-asset="' + esc(emo) + '"') +
        '<button class="small danger fixed" data-emo-del="' + esc(emo) + '">✕</button></div>';
    });
    h += '<div style="margin-top:8px"><button class="small" id="cf-add-emo">+ эмоция</button></div>';
    h += '<hr class="sep"><button class="danger" id="cf-del">Удалить персонажа</button>';
    box.innerHTML = h;

    $('#cf-id').onchange = function () {
      var nv = this.value.trim();
      if (!nv || project.characters.some(function (x) { return x !== c && x.id === nv; })) { toast('ID пуст или занят'); this.value = c.id; return; }
      /* обновить ссылки в сценах */
      project.scenes.forEach(function (s) { s.commands.forEach(function (cmd) { if (cmd.character === c.id) cmd.character = nv; }); });
      c.id = nv; selectedChar = nv;
      markDirty(); renderChars();
    };
    $('#cf-name').oninput = function () { c.name = this.value; markDirty(); renderChars(); };
    $('#cf-color').oninput = function () { c.color = this.value; markDirty(); renderChars(); };
    $('#cf-add-emo').onclick = function () {
      var name = 'emotion' + (Object.keys(c.sprites).length + 1);
      if (!c.sprites.normal && !Object.keys(c.sprites).length) name = 'normal';
      c.sprites[name] = '';
      markDirty(); renderCharForm();
    };
    $$('#char-form [data-emo-name]').forEach(function (inp) {
      inp.onchange = function () {
        var oldName = inp.dataset.emoName, nv = inp.value.trim();
        if (!nv || (nv !== oldName && c.sprites[nv] !== undefined)) { toast('Имя эмоции пусто или занято'); inp.value = oldName; return; }
        c.sprites[nv] = c.sprites[oldName]; delete c.sprites[oldName];
        markDirty(); renderCharForm();
      };
    });
    $$('#char-form [data-emo-asset]').forEach(function (sel) {
      sel.onchange = function () { c.sprites[sel.dataset.emoAsset] = sel.value; markDirty(); renderChars(); };
    });
    $$('#char-form [data-emo-del]').forEach(function (b) {
      b.onclick = function () { delete c.sprites[b.dataset.emoDel]; markDirty(); renderCharForm(); };
    });
    $('#cf-del').onclick = function () {
      confirm2('Удалить персонажа «' + c.name + '»?', function () {
        project.characters = project.characters.filter(function (x) { return x.id !== c.id; });
        selectedChar = null;
        markDirty(); renderChars(); renderCharForm();
      });
    };
  }

  /* ================= Ресурсы ================= */
  function assetUrl(id) {
    var a = project.assets.find(function (x) { return x.id === id; });
    return a ? (a.data || a.path || '') : '';
  }
  function renderAssets() {
    var box = $('#asset-cards');
    box.innerHTML = '';
    if (!project.assets.length) box.innerHTML = '<div class="empty-note">Импортируйте изображения (фоны, спрайты) и аудио</div>';
    project.assets.forEach(function (a) {
      var d = document.createElement('div');
      d.className = 'card';
      var thumb = a.type === 'image' && (a.data || a.path)
        ? '<div class="thumb" style="background-image:url(' + JSON.stringify(a.data || a.path) + ')"></div>'
        : '<div class="thumb">' + (a.type === 'audio' ? '🎵' : '📄') + '</div>';
      d.innerHTML = thumb + '<div class="name">' + esc(a.name) + '</div><div class="sub">' + esc(a.id) + ' · ' + esc(a.type) + (a.data ? ' · ' + Math.round(a.data.length / 1024) + ' КБ' : '') + '</div>';
      d.onclick = function () { selectedAsset = a.id; renderAssets(); renderAssetForm(); };
      if (a.id === selectedAsset) d.style.borderColor = 'var(--accent)';
      box.appendChild(d);
    });
  }
  $('#btn-import-asset').onclick = function () { $('#asset-file-input').click(); };
  $('#asset-file-input').addEventListener('change', function () {
    var files = Array.prototype.slice.call(this.files);
    this.value = '';
    var pending = files.length;
    if (!pending) return;
    files.forEach(function (f) {
      var r = new FileReader();
      r.onload = function () {
        var type = f.type.indexOf('audio') === 0 ? 'audio' : 'image';
        project.assets.push({ id: uid(type === 'audio' ? 'snd' : 'img', project.assets), name: f.name, type: type, data: r.result });
        if (--pending === 0) { markDirty(); renderAssets(); toast('Импортировано файлов: ' + files.length); }
      };
      r.readAsDataURL(f);
    });
  });
  function renderAssetForm() {
    var box = $('#asset-form');
    var a = project.assets.find(function (x) { return x.id === selectedAsset; });
    if (!a) { box.innerHTML = '<div class="empty-note">Выберите ресурс</div>'; return; }
    var h = '<h3 style="color:var(--accent2)">Ресурс</h3>';
    if (a.type === 'image') h += '<div style="text-align:center;background:#000;border-radius:8px;padding:8px"><img src="' + esc(a.data || a.path) + '" style="max-width:100%;max-height:220px"></div>';
    if (a.type === 'audio') h += '<audio controls src="' + esc(a.data || a.path) + '" style="width:100%"></audio>';
    h += field('ID', '<input id="af-id" value="' + esc(a.id) + '">');
    h += field('Название', '<input id="af-name" value="' + esc(a.name) + '">');
    h += field('Тип', '<select id="af-type"><option value="image"' + (a.type === 'image' ? ' selected' : '') + '>изображение</option><option value="audio"' + (a.type === 'audio' ? ' selected' : '') + '>аудио</option></select>');
    h += '<hr class="sep"><button class="danger" id="af-del">Удалить ресурс</button>';
    box.innerHTML = h;
    $('#af-id').onchange = function () {
      var nv = this.value.trim();
      if (!nv || project.assets.some(function (x) { return x !== a && x.id === nv; })) { toast('ID пуст или занят'); this.value = a.id; return; }
      project.scenes.forEach(function (s) { s.commands.forEach(function (cmd) { if (cmd.asset === a.id) cmd.asset = nv; }); });
      project.characters.forEach(function (c) { Object.keys(c.sprites || {}).forEach(function (e) { if (c.sprites[e] === a.id) c.sprites[e] = nv; }); });
      a.id = nv; selectedAsset = nv;
      markDirty(); renderAssets();
    };
    $('#af-name').oninput = function () { a.name = this.value; markDirty(); renderAssets(); };
    $('#af-type').onchange = function () { a.type = this.value; markDirty(); renderAssets(); renderAssetForm(); };
    $('#af-del').onclick = function () {
      confirm2('Удалить ресурс «' + a.name + '»?', function () {
        project.assets = project.assets.filter(function (x) { return x.id !== a.id; });
        selectedAsset = null;
        markDirty(); renderAssets(); renderAssetForm();
      });
    };
  }

  /* ================= Переменные ================= */
  function renderVars() {
    var tb = $('#var-table tbody');
    tb.innerHTML = '';
    project.variables.forEach(function (v, i) {
      var tr = document.createElement('tr');
      tr.innerHTML = '<td><input value="' + esc(v.name) + '" data-vk="name"></td>' +
        '<td><input value="' + esc(v.value) + '" data-vk="value"></td>' +
        '<td><button class="small danger">✕</button></td>';
      tr.querySelectorAll('input').forEach(function (inp) {
        inp.oninput = function () {
          if (inp.dataset.vk === 'name') v.name = inp.value; else v.value = inp.value;
          markDirty();
        };
      });
      tr.querySelector('button').onclick = function () { project.variables.splice(i, 1); markDirty(); renderVars(); };
      tb.appendChild(tr);
    });
  }
  $('#btn-add-var').onclick = function () {
    project.variables.push({ name: 'var' + (project.variables.length + 1), value: 0 });
    markDirty(); renderVars();
  };

  /* ================= Мини-игры ================= */
  function renderMgs() {
    var box = $('#mg-cards');
    box.innerHTML = '';
    if (!project.minigames.length) box.innerHTML = '<div class="empty-note">Мини-игры — это JS-плагины, которые вызываются из сцен командой «Мини-игра». Создайте первую!</div>';
    project.minigames.forEach(function (m) {
      var d = document.createElement('div');
      d.className = 'card';
      d.innerHTML = '<div class="thumb">🎮</div><div class="name">' + esc(m.name) + '</div><div class="sub">' + esc(m.id) + ' · ' + (m.code || '').split('\n').length + ' строк</div>';
      d.onclick = function () { selectedMg = m.id; renderMgs(); renderMgForm(); };
      if (m.id === selectedMg) d.style.borderColor = 'var(--accent)';
      box.appendChild(d);
    });
  }
  $('#btn-add-mg').onclick = function () {
    var id = uid('minigame', project.minigames);
    project.minigames.push({
      id: id, name: 'Новая мини-игра',
      code: "// container — DOM-элемент, api.finish(result) — завершить,\n// api.vars — переменные новеллы, api.assetUrl(id) — URL ресурса\ncontainer.innerHTML = '<button style=\"margin:40px;padding:20px;font-size:20px\">Победить!</button>';\ncontainer.querySelector('button').onclick = function(){ api.finish(1); };"
    });
    selectedMg = id;
    markDirty(); renderMgs(); renderMgForm();
  };
  function renderMgForm() {
    var box = $('#mg-form');
    var m = project.minigames.find(function (x) { return x.id === selectedMg; });
    if (!m) { box.innerHTML = '<div class="empty-note">Выберите мини-игру</div>'; return; }
    var h = '<h3 style="color:var(--accent2)">Мини-игра</h3>';
    h += '<div class="row">' + field('ID', '<input id="mf-id" value="' + esc(m.id) + '">') + field('Название', '<input id="mf-name" value="' + esc(m.name) + '">') + '</div>';
    h += field('Код (JavaScript)', '<textarea id="mf-code" class="mono" rows="18" spellcheck="false">' + esc(m.code || '') + '</textarea>');
    h += '<div class="row" style="margin-top:10px"><button class="primary" id="mf-test">▶ Тест-запуск</button><button class="danger fixed" id="mf-del">Удалить</button></div>';
    box.innerHTML = h;
    $('#mf-id').onchange = function () {
      var nv = this.value.trim();
      if (!nv || project.minigames.some(function (x) { return x !== m && x.id === nv; })) { toast('ID пуст или занят'); this.value = m.id; return; }
      project.scenes.forEach(function (s) { s.commands.forEach(function (cmd) { if (cmd.type === 'minigame' && cmd.id === m.id) cmd.id = nv; }); });
      m.id = nv; selectedMg = nv;
      markDirty(); renderMgs();
    };
    $('#mf-name').oninput = function () { m.name = this.value; markDirty(); renderMgs(); };
    $('#mf-code').oninput = function () { m.code = this.value; markDirty(); };
    $('#mf-del').onclick = function () {
      confirm2('Удалить мини-игру «' + m.name + '»?', function () {
        project.minigames = project.minigames.filter(function (x) { return x.id !== m.id; });
        selectedMg = null;
        markDirty(); renderMgs(); renderMgForm();
      });
    };
    $('#mf-test').onclick = function () {
      modal('<h3>Тест: ' + esc(m.name) + '</h3><div id="mg-test-box" style="position:relative;height:420px;background:#111;border-radius:8px;overflow:hidden"></div>' +
        '<div class="hint" id="mg-test-result" style="margin-top:8px">Ожидание api.finish()…</div>' +
        '<div class="row" style="justify-content:flex-end;margin-top:8px"><button class="fixed" id="mg-test-close">Закрыть</button></div>',
        function (mm) {
          mm.querySelector('#mg-test-close').onclick = closeModal;
          var boxEl = mm.querySelector('#mg-test-box');
          var vars = {};
          project.variables.forEach(function (v) { vars[v.name] = v.value; });
          try {
            var fn = new Function('container', 'api', m.code || '');
            fn(boxEl, {
              vars: vars,
              assetUrl: assetUrl,
              finish: function (res) { mm.querySelector('#mg-test-result').textContent = '✔ api.finish(' + JSON.stringify(res) + ')'; }
            });
          } catch (e) { boxEl.innerHTML = '<div style="color:#f66;padding:16px">Ошибка: ' + esc(e.message) + '</div>'; }
        });
    };
  }

  /* ================= Оформление ================= */
  var THEME_FIELDS = [
    ['font', 'Шрифт (CSS font-family)', 'text'],
    ['fontSize', 'Размер текста, px', 'number'],
    ['textSpeed', 'Скорость печати, симв/с (0 = мгновенно)', 'number'],
    ['textColor', 'Цвет текста', 'color'],
    ['nameColor', 'Цвет имени', 'color'],
    ['boxColor', 'Цвет диалогового окна', 'color'],
    ['boxOpacity', 'Прозрачность окна (0–1)', 'range'],
    ['boxRadius', 'Скругление окна, px', 'number'],
    ['accentColor', 'Акцентный цвет (рамки, кнопки)', 'color'],
    ['choiceColor', 'Цвет кнопок выбора', 'color'],
    ['choiceTextColor', 'Цвет текста кнопок', 'color'],
    ['uiBackground', 'Фон меню/сцены', 'color']
  ];
  function renderTheme() {
    var box = $('#theme-form');
    var t = project.theme;
    var h = '<h3 style="color:var(--accent2)">Оформление игры</h3>';
    h += field('Название игры', '<input id="tf-title" value="' + esc(project.meta.title) + '">');
    h += field('Автор', '<input id="tf-author" value="' + esc(project.meta.author || '') + '">');
    h += '<hr class="sep">';
    THEME_FIELDS.forEach(function (f) {
      var k = f[0], label = f[1], type = f[2];
      var v = t[k] == null ? '' : t[k];
      if (type === 'range') h += field(label, '<input type="range" min="0" max="1" step="0.05" data-tk="' + k + '" value="' + v + '">');
      else h += field(label, '<input type="' + type + '" data-tk="' + k + '" value="' + esc(v) + '">');
    });
    box.innerHTML = h;
    $('#tf-title').oninput = function () { project.meta.title = this.value; markDirty(); };
    $('#tf-author').oninput = function () { project.meta.author = this.value; markDirty(); };
    $$('#theme-form [data-tk]').forEach(function (inp) {
      inp.addEventListener('input', function () {
        var v = inp.type === 'number' || inp.type === 'range' ? Number(inp.value) : inp.value;
        project.theme[inp.dataset.tk] = v;
        markDirty(); renderThemePreview();
      });
    });
    renderThemePreview();
  }
  function renderThemePreview() {
    var stage = $('#theme-preview');
    stage.innerHTML = '';
    if (themePlayer) { themePlayer.stop(); themePlayer = null; }
    /* мини-сценка для живого предпросмотра темы */
    var demo = JSON.parse(JSON.stringify(project));
    demo.theme = project.theme;
    demo.meta = JSON.parse(JSON.stringify(project.meta));
    demo.meta.startScene = '__theme_demo';
    demo.theme = JSON.parse(JSON.stringify(project.theme));
    demo.theme.textSpeed = 0;
    demo.scenes = demo.scenes.concat([{
      id: '__theme_demo', name: 'demo', commands: [
        { type: 'say', character: (demo.characters[0] || {}).id || null, text: 'Так выглядит диалоговое окно вашей новеллы.' },
        { type: 'choice', options: [{ text: 'Вариант ответа', jump: '__theme_demo' }, { text: 'Другой вариант', jump: '__theme_demo' }] }
      ]
    }]);
    themePlayer = VNPlayer.createPlayer(stage, demo, {});
    themePlayer.start('__theme_demo');
  }

  /* ================= Предпросмотр ================= */
  function renderPreviewToolbar() {
    var sel = $('#preview-scene-select');
    sel.innerHTML = project.scenes.map(function (s) {
      return '<option value="' + esc(s.id) + '"' + (s.id === currentSceneId ? ' selected' : '') + '>' + esc(s.name || s.id) + '</option>';
    }).join('');
  }
  function stopPreview() {
    if (previewPlayer) { previewPlayer.stop(); previewPlayer = null; }
  }
  function startPreview(sceneId) {
    stopPreview();
    var stage = $('#preview-stage');
    stage.innerHTML = '';
    var wrap = $('#preview-stage-wrap');
    var res = project.meta.resolution || { w: 1280, h: 720 };
    var scale = Math.min((wrap.clientWidth - 20) / res.w, (wrap.clientHeight - 20) / res.h, 1);
    stage.style.width = Math.round(res.w * scale) + 'px';
    stage.style.height = Math.round(res.h * scale) + 'px';
    previewPlayer = VNPlayer.createPlayer(stage, project, {
      onSceneChange: function (id) { $('#preview-status').textContent = 'сцена: ' + id; },
      onError: function (msg) { toast(msg); }
    });
    previewPlayer.start(sceneId);
  }
  $('#btn-play').onclick = function () { startPreview(null); };
  $('#btn-play-scene').onclick = function () { startPreview($('#preview-scene-select').value); };

  /* ================= Инициализация ================= */
  function renderAll() {
    renderTitle();
    renderScenes(); renderCmds(); renderAddBar(); renderInspector();
    renderChars(); renderCharForm();
    renderAssets(); renderAssetForm();
    renderVars();
    renderMgs(); renderMgForm();
    renderPreviewToolbar();
  }
  function loadProject(p) {
    project = p;
    /* мягкая миграция недостающих полей */
    var empty = VNEngine.emptyProject();
    ['meta', 'theme'].forEach(function (k) {
      project[k] = project[k] || {};
      Object.keys(empty[k]).forEach(function (f) { if (project[k][f] === undefined) project[k][f] = empty[k][f]; });
    });
    ['characters', 'assets', 'variables', 'minigames', 'scenes'].forEach(function (k) { project[k] = project[k] || []; });
    if (!project.scenes.length) project.scenes.push({ id: 'start', name: 'Начало', commands: [] });
    currentSceneId = project.scenes.some(function (s) { return s.id === project.meta.startScene; }) ? project.meta.startScene : project.scenes[0].id;
    selectedCmd = -1; selectedChar = null; selectedAsset = null; selectedMg = null;
    stopPreview();
    persist();
    renderAll();
    if (document.querySelector('[data-panel="theme"].active')) renderTheme();
  }

  /* горячие клавиши */
  document.addEventListener('keydown', function (e) {
    if ((e.ctrlKey || e.metaKey) && e.key === 's') { e.preventDefault(); $('#btn-save').click(); }
  });

  var saved = null;
  try { saved = JSON.parse(localStorage.getItem('vned_autosave')); } catch (e) {}
  loadProject(saved && saved.scenes ? saved : VNDemoProject());
})();
