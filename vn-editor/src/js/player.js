/*
 * VN Player — DOM-рендерер поверх VNEngine.
 * Используется и в предпросмотре редактора, и в экспортированной игре.
 * createPlayer(container, project, opts) -> { start, stop, engine }
 *   opts.standalone — включает главное меню, сохранения (localStorage), настройки.
 */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory(require('./engine.js'));
  else root.VNPlayer = factory(root.VNEngine);
})(typeof self !== 'undefined' ? self : this, function (VN) {
  'use strict';

  function el(tag, cls, parent) {
    var e = document.createElement(tag);
    if (cls) e.className = cls;
    if (parent) parent.appendChild(e);
    return e;
  }

  function createPlayer(container, project, opts) {
    opts = opts || {};
    var theme = project.theme || {};
    var root = el('div', 'vnp-root', container);
    root.style.cssText = 'position:relative;width:100%;height:100%;overflow:hidden;background:' + (theme.uiBackground || '#000') +
      ';font-family:' + (theme.font || 'Georgia, serif') + ';user-select:none;';

    var bgLayer = el('div', 'vnp-bg', root);
    bgLayer.style.cssText = 'position:absolute;inset:0;background-size:cover;background-position:center;transition:opacity .4s;';
    var spriteLayer = el('div', 'vnp-sprites', root);
    spriteLayer.style.cssText = 'position:absolute;inset:0;';
    var mgLayer = el('div', 'vnp-minigame', root);
    mgLayer.style.cssText = 'position:absolute;inset:0;display:none;z-index:30;background:rgba(0,0,0,.5);';

    var ui = el('div', 'vnp-ui', root);
    ui.style.cssText = 'position:absolute;inset:0;z-index:10;display:flex;flex-direction:column;justify-content:flex-end;';

    var choicesBox = el('div', 'vnp-choices', ui);
    choicesBox.style.cssText = 'display:none;flex-direction:column;gap:10px;align-items:center;margin-bottom:20px;z-index:12;';

    var textbox = el('div', 'vnp-textbox', ui);
    var alpha = theme.boxOpacity == null ? 0.85 : theme.boxOpacity;
    textbox.style.cssText = 'margin:0 5% 3% 5%;padding:14px 22px 20px;border-radius:' + (theme.boxRadius == null ? 12 : theme.boxRadius) + 'px;' +
      'background:' + hexA(theme.boxColor || '#1a1a2e', alpha) + ';min-height:110px;cursor:pointer;display:none;box-shadow:0 4px 24px rgba(0,0,0,.4);';
    var nameEl = el('div', 'vnp-name', textbox);
    nameEl.style.cssText = 'font-weight:bold;font-size:' + ((theme.fontSize || 22) * 0.85) + 'px;margin-bottom:6px;color:' + (theme.nameColor || '#ffd166') + ';';
    var textEl = el('div', 'vnp-text', textbox);
    textEl.style.cssText = 'font-size:' + (theme.fontSize || 22) + 'px;line-height:1.45;color:' + (theme.textColor || '#fff') + ';min-height:2.9em;';

    var menuBar = el('div', 'vnp-menubar', root);
    menuBar.style.cssText = 'position:absolute;top:8px;right:10px;z-index:20;display:flex;gap:6px;opacity:.75;';

    var overlay = el('div', 'vnp-overlay', root); // backlog / сохранения / меню
    overlay.style.cssText = 'position:absolute;inset:0;z-index:40;display:none;background:rgba(10,10,20,.92);color:#eee;overflow:auto;padding:24px;font-size:16px;';

    var sprites = {}; // characterId -> img element
    var typing = null, typingFull = '', typingDone = null;
    var autoMode = false, autoTimer = null, skipMode = false;
    var audio = { music: null };
    var textSpeed = (theme.textSpeed == null ? 30 : theme.textSpeed);
    var engine = null;

    function hexA(hex, a) {
      var m = /^#?([\da-f]{2})([\da-f]{2})([\da-f]{2})$/i.exec(hex || '');
      if (!m) return hex;
      return 'rgba(' + parseInt(m[1], 16) + ',' + parseInt(m[2], 16) + ',' + parseInt(m[3], 16) + ',' + a + ')';
    }

    function posX(position) {
      return { left: '18%', center: '50%', right: '82%' }[position] || '50%';
    }

    var renderer = {
      setBackground: function (url) {
        bgLayer.style.backgroundImage = url ? 'url("' + url + '")' : 'none';
      },
      showSprite: function (slot, info) {
        var img = sprites[info.characterId];
        if (!img) {
          img = el('img', 'vnp-sprite', spriteLayer);
          img.style.cssText = 'position:absolute;bottom:0;max-height:92%;max-width:45%;transform:translateX(-50%);transition:left .35s,opacity .35s;opacity:0;';
          sprites[info.characterId] = img;
        }
        if (info.url) img.src = info.url; else img.removeAttribute('src');
        img.style.left = posX(info.position);
        requestAnimationFrame(function () { img.style.opacity = info.url ? '1' : '0'; });
      },
      hideSprite: function (characterId) {
        var img = sprites[characterId];
        if (img) { img.style.opacity = '0'; setTimeout(function () { if (img.parentNode) img.parentNode.removeChild(img); }, 400); delete sprites[characterId]; }
      },
      say: function (entry, done) {
        textbox.style.display = 'block';
        choicesBox.style.display = 'none';
        nameEl.textContent = entry.name || '';
        nameEl.style.display = entry.name ? 'block' : 'none';
        if (entry.color) nameEl.style.color = entry.color;
        typingFull = entry.text;
        typingDone = done;
        startTyping(entry.text);
      },
      choice: function (options, pick) {
        finishTyping(false);
        choicesBox.innerHTML = '';
        choicesBox.style.display = 'flex';
        options.forEach(function (opt) {
          var b = el('button', 'vnp-choice', choicesBox);
          b.textContent = opt.text;
          b.style.cssText = 'padding:10px 28px;min-width:40%;font-size:' + ((theme.fontSize || 22) * 0.85) + 'px;font-family:inherit;' +
            'background:' + hexA(theme.choiceColor || '#16213e', 0.92) + ';color:' + (theme.choiceTextColor || '#fff') +
            ';border:1px solid ' + (theme.accentColor || '#e63946') + ';border-radius:8px;cursor:pointer;';
          b.onmouseenter = function () { b.style.background = theme.accentColor || '#e63946'; };
          b.onmouseleave = function () { b.style.background = hexA(theme.choiceColor || '#16213e', 0.92); };
          b.onclick = function (ev) { ev.stopPropagation(); choicesBox.style.display = 'none'; pick(opt.index); };
        });
      },
      playMusic: function (url, loop) {
        renderer.stopMusic();
        if (!url) return;
        try { audio.music = new Audio(url); audio.music.loop = loop; audio.music.volume = 0.7; audio.music.play().catch(function () {}); } catch (e) {}
      },
      stopMusic: function () { if (audio.music) { try { audio.music.pause(); } catch (e) {} audio.music = null; } },
      playSound: function (url) { if (url) try { new Audio(url).play().catch(function () {}); } catch (e) {} },
      wait: function (ms, done) { setTimeout(done, skipMode ? 30 : ms); },
      runMinigame: function (mg, api) {
        mgLayer.style.display = 'block';
        mgLayer.innerHTML = '';
        var frame = el('div', 'vnp-mg-frame', mgLayer);
        frame.style.cssText = 'position:absolute;inset:5%;background:#111;border:2px solid ' + (theme.accentColor || '#e63946') + ';border-radius:12px;overflow:hidden;';
        var wrappedApi = {
          vars: api.vars,
          assetUrl: api.assetUrl,
          container: frame,
          finish: function (result) { mgLayer.style.display = 'none'; mgLayer.innerHTML = ''; api.finish(result); }
        };
        try {
          /* Код мини-игры — часть проекта (доверенный контент автора).
             Сигнатура: function(container, api) */
          var fn = new Function('container', 'api', mg.code || 'api.finish(0);');
          fn(frame, wrappedApi);
        } catch (e) {
          frame.innerHTML = '<div style="color:#f66;padding:20px;">Ошибка мини-игры: ' + String(e.message).replace(/</g, '&lt;') + '</div>';
          var btn = el('button', '', frame);
          btn.textContent = 'Продолжить';
          btn.style.cssText = 'margin:20px;padding:8px 20px;';
          btn.onclick = function () { wrappedApi.finish(0); };
        }
      },
      onEnd: function () {
        finishTyping(false);
        textbox.style.display = 'block';
        nameEl.style.display = 'none';
        textEl.textContent = '— КОНЕЦ —';
        typingDone = null;
        if (opts.standalone) setTimeout(showMainMenu, 1400);
        if (opts.onEnd) opts.onEnd();
      },
      onSceneChange: function (id) { if (opts.onSceneChange) opts.onSceneChange(id); },
      onError: function (msg) {
        textbox.style.display = 'block';
        nameEl.style.display = 'none';
        textEl.textContent = '⚠ ' + msg;
        if (opts.onError) opts.onError(msg);
      }
    };

    function startTyping(text) {
      stopTypingTimer();
      if (skipMode || textSpeed <= 0) { textEl.textContent = text; scheduleAdvance(); return; }
      textEl.textContent = '';
      var i = 0;
      typing = setInterval(function () {
        i++;
        textEl.textContent = text.slice(0, i);
        if (i >= text.length) { stopTypingTimer(); scheduleAdvance(); }
      }, Math.max(5, 1000 / textSpeed));
    }
    function stopTypingTimer() { if (typing) { clearInterval(typing); typing = null; } }
    function finishTyping(advance) {
      if (typing) { stopTypingTimer(); textEl.textContent = typingFull; scheduleAdvance(); return; }
      if (advance && typingDone) { var d = typingDone; typingDone = null; d(); }
    }
    function scheduleAdvance() {
      if (autoTimer) clearTimeout(autoTimer);
      if (skipMode) { autoTimer = setTimeout(function () { finishTyping(true); }, 40); }
      else if (autoMode) { autoTimer = setTimeout(function () { finishTyping(true); }, 1200 + typingFull.length * 25); }
    }

    textbox.onclick = function () { finishTyping(true); };
    root.tabIndex = 0;
    root.addEventListener('keydown', function (e) {
      if (e.code === 'Space' || e.code === 'Enter') { e.preventDefault(); finishTyping(true); }
      if (e.code === 'Escape') toggleOverlay(null);
    });

    /* ---- панель управления ---- */
    function menuBtn(label, title, onclick) {
      var b = el('button', 'vnp-menubtn', menuBar);
      b.textContent = label; b.title = title;
      b.style.cssText = 'background:rgba(0,0,0,.5);color:#fff;border:1px solid rgba(255,255,255,.3);border-radius:6px;padding:4px 10px;cursor:pointer;font-size:13px;';
      b.onclick = function (ev) { ev.stopPropagation(); onclick(b); };
      return b;
    }
    menuBtn('⏩', 'Пропуск (skip)', function (b) { skipMode = !skipMode; autoMode = false; b.style.background = skipMode ? (theme.accentColor || '#e63946') : 'rgba(0,0,0,.5)'; if (skipMode) finishTyping(true); });
    menuBtn('▶ авто', 'Автопрокрутка', function (b) { autoMode = !autoMode; skipMode = false; b.style.background = autoMode ? (theme.accentColor || '#e63946') : 'rgba(0,0,0,.5)'; if (autoMode) scheduleAdvance(); });
    menuBtn('☰ лог', 'История реплик', function () { showBacklog(); });
    if (opts.standalone) {
      menuBtn('💾', 'Сохранить', function () { showSaves('save'); });
      menuBtn('📂', 'Загрузить', function () { showSaves('load'); });
      menuBtn('⌂', 'Главное меню', function () { showMainMenu(); });
    }

    /* ---- оверлеи ---- */
    function toggleOverlay(html) {
      if (html == null) { overlay.style.display = 'none'; overlay.innerHTML = ''; return; }
      overlay.innerHTML = '';
      overlay.style.display = 'block';
    }
    function overlayHeader(title) {
      var h = el('div', '', overlay);
      h.style.cssText = 'display:flex;justify-content:space-between;align-items:center;margin-bottom:16px;';
      var t = el('div', '', h); t.textContent = title; t.style.cssText = 'font-size:22px;font-weight:bold;';
      var x = el('button', '', h); x.textContent = '✕';
      x.style.cssText = 'background:none;border:1px solid #666;color:#eee;border-radius:6px;padding:4px 12px;cursor:pointer;';
      x.onclick = function () { toggleOverlay(null); };
    }
    function showBacklog() {
      toggleOverlay('');
      overlayHeader('История');
      (engine ? engine.backlog : []).slice(-80).forEach(function (e) {
        var d = el('div', '', overlay);
        d.style.cssText = 'margin-bottom:10px;line-height:1.4;';
        d.innerHTML = (e.name ? '<b style="color:' + (e.color || '#ffd166') + '">' + esc(e.name) + ':</b> ' : '') + esc(e.text);
      });
      overlay.scrollTop = overlay.scrollHeight;
    }

    var saveKey = 'vnsave_' + ((project.meta && project.meta.title) || 'untitled');
    function readSaves() { try { return JSON.parse(localStorage.getItem(saveKey) || '{}'); } catch (e) { return {}; } }
    function showSaves(mode) {
      toggleOverlay('');
      overlayHeader(mode === 'save' ? 'Сохранение' : 'Загрузка');
      var saves = readSaves();
      for (var i = 1; i <= 6; i++) (function (slot) {
        var s = saves[slot];
        var d = el('div', '', overlay);
        d.style.cssText = 'padding:12px;border:1px solid #444;border-radius:8px;margin-bottom:8px;cursor:pointer;display:flex;justify-content:space-between;';
        d.innerHTML = '<span>Слот ' + slot + '</span><span style="color:#999">' + (s ? esc(s.label) : '— пусто —') + '</span>';
        d.onclick = function () {
          if (mode === 'save' && engine) {
            saves[slot] = { state: engine.getState(), label: new Date().toLocaleString() };
            try { localStorage.setItem(saveKey, JSON.stringify(saves)); } catch (e) {}
            toggleOverlay(null);
          } else if (mode === 'load' && s) {
            toggleOverlay(null);
            hideMainMenu();
            if (!engine) initEngine();
            engine.setState(s.state);
            engine.step();
          }
        };
      })(i);
    }

    /* ---- главное меню (standalone) ---- */
    var mainMenu = null;
    function showMainMenu() {
      renderer.stopMusic();
      if (mainMenu) { mainMenu.style.display = 'flex'; return; }
      mainMenu = el('div', 'vnp-mainmenu', root);
      mainMenu.style.cssText = 'position:absolute;inset:0;z-index:50;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:14px;' +
        'background:linear-gradient(160deg,' + (theme.uiBackground || '#0f0f1a') + ',#000);color:#fff;';
      var t = el('div', '', mainMenu);
      t.textContent = (project.meta && project.meta.title) || 'Визуальная новелла';
      t.style.cssText = 'font-size:42px;margin-bottom:30px;color:' + (theme.nameColor || '#ffd166') + ';text-shadow:0 2px 12px rgba(0,0,0,.6);';
      [['Новая игра', function () { hideMainMenu(); startGame(); }],
       ['Загрузить', function () { showSaves('load'); }]].forEach(function (item) {
        var b = el('button', '', mainMenu);
        b.textContent = item[0];
        b.style.cssText = 'width:260px;padding:12px;font-size:19px;font-family:inherit;background:' + hexA(theme.choiceColor || '#16213e', 0.9) +
          ';color:#fff;border:1px solid ' + (theme.accentColor || '#e63946') + ';border-radius:8px;cursor:pointer;';
        b.onclick = item[1];
      });
      var author = (project.meta && project.meta.author) || '';
      if (author) { var a = el('div', '', mainMenu); a.textContent = 'Автор: ' + author; a.style.cssText = 'margin-top:26px;color:#888;font-size:14px;'; }
    }
    function hideMainMenu() { if (mainMenu) mainMenu.style.display = 'none'; }

    function esc(s) { return String(s == null ? '' : s).replace(/&/g, '&amp;').replace(/</g, '&lt;'); }

    function initEngine() { engine = new VN.Engine(project, renderer, {}); api.engine = engine; }
    function startGame(sceneId) {
      initEngine();
      Object.keys(sprites).forEach(function (k) { renderer.hideSprite(k); });
      renderer.setBackground('');
      engine.start(sceneId);
      root.focus();
    }

    var api = {
      start: function (sceneId) { hideMainMenu(); startGame(sceneId); },
      showMenu: showMainMenu,
      stop: function () { renderer.stopMusic(); if (engine) engine.running = false; stopTypingTimer(); if (autoTimer) clearTimeout(autoTimer); },
      destroy: function () { api.stop(); if (root.parentNode) root.parentNode.removeChild(root); },
      engine: null
    };
    if (opts.standalone) showMainMenu();
    return api;
  }

  return { createPlayer: createPlayer };
});
