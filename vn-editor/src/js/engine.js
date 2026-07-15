/*
 * VN Engine — ядро исполнения визуальной новеллы.
 *
 * Движок не знает про DOM: всё отображение делегируется объекту renderer
 * (интерфейс описан ниже), поэтому один и тот же код работает в предпросмотре
 * редактора, в экспортированной игре и в headless-тестах под Node.
 *
 * Интерфейс renderer (все методы необязательны):
 *   setBackground(assetUrl, transition)
 *   showSprite(slot, {characterId, url, position, transition})
 *   hideSprite(characterId, transition)
 *   say({characterId, name, color, text}, done)   — done() зовётся, когда игрок кликнул дальше
 *   choice([{index, text}], pick)                 — pick(index) с выбором игрока
 *   playMusic(url, loop) / stopMusic() / playSound(url)
 *   wait(ms, done)
 *   runMinigame(minigame, api)                    — api.finish(result) по завершении
 *   onEnd()
 *   onSceneChange(sceneId)
 */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.VNEngine = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  /* ---------------- Безопасный вычислитель условий ----------------
   * Поддерживает: числа, строки в кавычках, true/false, имена переменных,
   * операторы + - * / == != >= <= > < && || ! и скобки.
   * Никакого eval — только собственный парсер (рекурсивный спуск).
   */
  function tokenize(src) {
    var tokens = [], i = 0, re = /\s*(>=|<=|==|!=|&&|\|\||[-+*/()!<>]|"[^"]*"|'[^']*'|[A-Za-z_][A-Za-z0-9_.]*|\d+(?:\.\d+)?)/g, m;
    while ((m = re.exec(src)) !== null) {
      if (m.index !== i) throw new Error('Bad token in expression: ' + src.slice(i));
      tokens.push(m[1]); i = re.lastIndex;
    }
    if (i !== src.length && src.slice(i).trim() !== '') throw new Error('Bad token in expression: ' + src.slice(i));
    return tokens;
  }

  function evalExpr(src, vars) {
    if (src === undefined || src === null || String(src).trim() === '') return true;
    var tokens = tokenize(String(src)), pos = 0;
    function peek() { return tokens[pos]; }
    function next() { return tokens[pos++]; }
    function primary() {
      var t = next();
      if (t === undefined) throw new Error('Unexpected end of expression');
      if (t === '(') { var v = orExpr(); if (next() !== ')') throw new Error('Expected )'); return v; }
      if (t === '!') return !truthy(primary());
      if (t === '-') return -Number(primary());
      if (/^\d/.test(t)) return parseFloat(t);
      if (t[0] === '"' || t[0] === "'") return t.slice(1, -1);
      if (t === 'true') return true;
      if (t === 'false') return false;
      return vars.hasOwnProperty(t) ? vars[t] : 0;
    }
    function mulExpr() {
      var v = primary();
      while (peek() === '*' || peek() === '/') { var op = next(), r = primary(); v = op === '*' ? Number(v) * Number(r) : Number(v) / Number(r); }
      return v;
    }
    function addExpr() {
      var v = mulExpr();
      while (peek() === '+' || peek() === '-') {
        var op = next(), r = mulExpr();
        v = op === '+' ? (typeof v === 'string' || typeof r === 'string' ? String(v) + String(r) : v + r) : Number(v) - Number(r);
      }
      return v;
    }
    function cmpExpr() {
      var v = addExpr();
      while (['>', '<', '>=', '<=', '==', '!='].indexOf(peek()) !== -1) {
        var op = next(), r = addExpr();
        if (op === '>') v = v > r; else if (op === '<') v = v < r;
        else if (op === '>=') v = v >= r; else if (op === '<=') v = v <= r;
        else if (op === '==') v = v == r; else v = v != r; // eslint-disable-line eqeqeq
      }
      return v;
    }
    function andExpr() { var v = cmpExpr(); while (peek() === '&&') { next(); var r = cmpExpr(); v = truthy(v) && truthy(r); } return v; }
    function orExpr() { var v = andExpr(); while (peek() === '||') { next(); var r = andExpr(); v = truthy(v) || truthy(r); } return v; }
    function truthy(v) { return !!v && v !== 0 && v !== ''; }
    var result = orExpr();
    if (pos !== tokens.length) throw new Error('Unexpected token: ' + tokens[pos]);
    return result;
  }

  /* Подстановка {переменных} в текст реплик */
  function interpolate(text, vars) {
    return String(text == null ? '' : text).replace(/\{([A-Za-z_][A-Za-z0-9_.]*)\}/g, function (_, name) {
      return vars.hasOwnProperty(name) ? String(vars[name]) : '{' + name + '}';
    });
  }

  /* ---------------- Движок ---------------- */
  function Engine(project, renderer, options) {
    this.project = project;
    this.renderer = renderer || {};
    this.options = options || {};
    this.vars = {};
    this.sceneId = null;
    this.index = 0;
    this.running = false;
    this.backlog = [];
    this._charById = {};
    this._assetById = {};
    this._sceneById = {};
    this._minigameById = {};
    var self = this;
    (project.characters || []).forEach(function (c) { self._charById[c.id] = c; });
    (project.assets || []).forEach(function (a) { self._assetById[a.id] = a; });
    (project.scenes || []).forEach(function (s) { self._sceneById[s.id] = s; });
    (project.minigames || []).forEach(function (m) { self._minigameById[m.id] = m; });
  }

  Engine.prototype.assetUrl = function (id) {
    var a = this._assetById[id];
    return a ? (a.data || a.path || '') : '';
  };

  Engine.prototype.start = function (sceneId) {
    this.vars = {};
    var self = this;
    (this.project.variables || []).forEach(function (v) {
      var val = v.value;
      if (typeof val === 'string' && val !== '' && !isNaN(Number(val))) val = Number(val);
      self.vars[v.name] = val;
    });
    this.backlog = [];
    this.running = true;
    this.gotoScene(sceneId || (this.project.meta && this.project.meta.startScene) || (this.project.scenes[0] && this.project.scenes[0].id));
  };

  Engine.prototype.gotoScene = function (sceneId) {
    var scene = this._sceneById[sceneId];
    if (!scene) { this._error('Scene not found: ' + sceneId); return; }
    this.sceneId = sceneId;
    this.index = 0;
    if (this.renderer.onSceneChange) this.renderer.onSceneChange(sceneId);
    this.step();
  };

  Engine.prototype._error = function (msg) {
    if (this.renderer.onError) this.renderer.onError(msg);
    else throw new Error(msg);
    this.running = false;
  };

  Engine.prototype.step = function () {
    if (!this.running) return;
    var scene = this._sceneById[this.sceneId];
    if (!scene) return;
    if (this.index >= (scene.commands || []).length) { this._end(); return; }
    var cmd = scene.commands[this.index++];
    try { this._exec(cmd); }
    catch (e) { this._error('Ошибка в сцене "' + this.sceneId + '", команда #' + this.index + ': ' + e.message); }
  };

  Engine.prototype._end = function () {
    this.running = false;
    if (this.renderer.onEnd) this.renderer.onEnd();
  };

  Engine.prototype._exec = function (cmd) {
    var self = this, r = this.renderer;
    switch (cmd.type) {
      case 'background':
        if (r.setBackground) r.setBackground(this.assetUrl(cmd.asset), cmd.transition || 'fade');
        this.step(); break;

      case 'show': {
        var ch = this._charById[cmd.character] || {};
        var spriteAsset = ch.sprites ? ch.sprites[cmd.emotion || 'normal'] : null;
        if (r.showSprite) r.showSprite(cmd.position || 'center', {
          characterId: cmd.character, url: this.assetUrl(spriteAsset),
          position: cmd.position || 'center', transition: cmd.transition || 'fade'
        });
        this.step(); break;
      }

      case 'hide':
        if (r.hideSprite) r.hideSprite(cmd.character, cmd.transition || 'fade');
        this.step(); break;

      case 'say': {
        var char2 = cmd.character ? this._charById[cmd.character] : null;
        var text = interpolate(cmd.text, this.vars);
        var entry = { characterId: cmd.character || null, name: char2 ? char2.name : null, color: char2 ? char2.color : null, text: text, emotion: cmd.emotion || null };
        this.backlog.push(entry);
        if (r.say) r.say(entry, function () { self.step(); });
        else this.step();
        break;
      }

      case 'choice': {
        var visible = [];
        (cmd.options || []).forEach(function (opt, i) {
          if (evalExpr(opt.condition, self.vars)) visible.push({ index: i, text: interpolate(opt.text, self.vars) });
        });
        if (visible.length === 0) { this.step(); break; }
        var pick = function (i) {
          var opt = cmd.options[i];
          if (opt.set) self._applySet(opt.set);
          if (opt.jump) self.gotoScene(opt.jump); else self.step();
        };
        if (r.choice) r.choice(visible, pick); else pick(visible[0].index);
        break;
      }

      case 'set':
        this._applySet(cmd);
        this.step(); break;

      case 'if': {
        var ok = evalExpr(cmd.condition, this.vars);
        var target = ok ? cmd.jumpTrue : cmd.jumpFalse;
        if (target) this.gotoScene(target); else this.step();
        break;
      }

      case 'jump':
        this.gotoScene(cmd.scene); break;

      case 'music':
        if (cmd.asset === 'stop' || !cmd.asset) { if (r.stopMusic) r.stopMusic(); }
        else if (r.playMusic) r.playMusic(this.assetUrl(cmd.asset), cmd.loop !== false);
        this.step(); break;

      case 'sound':
        if (r.playSound) r.playSound(this.assetUrl(cmd.asset));
        this.step(); break;

      case 'wait':
        if (r.wait) r.wait(cmd.ms || 1000, function () { self.step(); });
        else this.step();
        break;

      case 'minigame': {
        var mg = this._minigameById[cmd.id];
        if (!mg) { this._error('Minigame not found: ' + cmd.id); break; }
        var api = {
          vars: this.vars,
          assetUrl: function (id) { return self.assetUrl(id); },
          finish: function (result) {
            if (cmd.resultVar) self.vars[cmd.resultVar] = result;
            self.step();
          }
        };
        if (r.runMinigame) r.runMinigame(mg, api);
        else api.finish(cmd.testResult !== undefined ? cmd.testResult : 0);
        break;
      }

      case 'end':
        this._end(); break;

      case 'comment':
        this.step(); break;

      default:
        this._error('Unknown command type: ' + cmd.type);
    }
  };

  Engine.prototype._applySet = function (s) {
    var name = s.variable, op = s.op || '=';
    var value = s.value;
    if (typeof value === 'string') {
      var trimmed = value.trim();
      if (trimmed !== '' && !isNaN(Number(trimmed))) value = Number(trimmed);
      else if (trimmed === 'true') value = true;
      else if (trimmed === 'false') value = false;
      else if (/^".*"$|^'.*'$/.test(trimmed)) value = trimmed.slice(1, -1);
      else if (s.expr || /[+\-*/<>=&|!()]/.test(trimmed)) value = evalExpr(trimmed, this.vars);
    }
    var cur = this.vars[name];
    if (op === '=') this.vars[name] = value;
    else if (op === '+') this.vars[name] = (typeof cur === 'string' || typeof value === 'string') ? String(cur == null ? '' : cur) + String(value) : (Number(cur) || 0) + Number(value);
    else if (op === '-') this.vars[name] = (Number(cur) || 0) - Number(value);
  };

  /* Снимок состояния для сохранений */
  Engine.prototype.getState = function () {
    return { sceneId: this.sceneId, index: this.index, vars: JSON.parse(JSON.stringify(this.vars)), backlog: this.backlog.slice(-100) };
  };
  Engine.prototype.setState = function (state) {
    this.sceneId = state.sceneId; this.index = state.index;
    this.vars = JSON.parse(JSON.stringify(state.vars || {}));
    this.backlog = (state.backlog || []).slice();
    this.running = true;
  };

  /* Пустой проект — единая точка правды о формате для редактора и тестов */
  function emptyProject(title) {
    return {
      formatVersion: 1,
      meta: { title: title || 'Новая новелла', author: '', version: '0.1', startScene: 'start', resolution: { w: 1280, h: 720 } },
      theme: {
        font: 'Georgia, serif', fontSize: 22, textColor: '#ffffff',
        boxColor: '#1a1a2e', boxOpacity: 0.85, boxRadius: 12,
        nameColor: '#ffd166', accentColor: '#e63946',
        choiceColor: '#16213e', choiceTextColor: '#ffffff',
        textSpeed: 30, uiBackground: '#0f0f1a'
      },
      characters: [],
      assets: [],
      variables: [],
      minigames: [],
      scenes: [{ id: 'start', name: 'Начало', commands: [] }]
    };
  }

  /* Валидация проекта: возвращает список строк-проблем */
  function validateProject(p) {
    var problems = [];
    var sceneIds = {}, assetIds = {}, charIds = {}, mgIds = {};
    (p.scenes || []).forEach(function (s) { sceneIds[s.id] = true; });
    (p.assets || []).forEach(function (a) { assetIds[a.id] = true; });
    (p.characters || []).forEach(function (c) { charIds[c.id] = true; });
    (p.minigames || []).forEach(function (m) { mgIds[m.id] = true; });
    if (!sceneIds[(p.meta || {}).startScene]) problems.push('Стартовая сцена "' + (p.meta || {}).startScene + '" не существует');
    function checkJump(target, where) { if (target && !sceneIds[target]) problems.push(where + ': переход на несуществующую сцену "' + target + '"'); }
    (p.scenes || []).forEach(function (s) {
      (s.commands || []).forEach(function (cmd, i) {
        var where = 'Сцена "' + (s.name || s.id) + '", команда #' + (i + 1);
        if (cmd.type === 'jump') checkJump(cmd.scene, where);
        if (cmd.type === 'if') { checkJump(cmd.jumpTrue, where); checkJump(cmd.jumpFalse, where); }
        if (cmd.type === 'choice') (cmd.options || []).forEach(function (o) { checkJump(o.jump, where); });
        if ((cmd.type === 'show' || cmd.type === 'hide' || cmd.type === 'say') && cmd.character && !charIds[cmd.character])
          problems.push(where + ': неизвестный персонаж "' + cmd.character + '"');
        if ((cmd.type === 'background' || cmd.type === 'music' || cmd.type === 'sound') && cmd.asset && cmd.asset !== 'stop' && !assetIds[cmd.asset])
          problems.push(where + ': неизвестный ресурс "' + cmd.asset + '"');
        if (cmd.type === 'minigame' && !mgIds[cmd.id]) problems.push(where + ': неизвестная мини-игра "' + cmd.id + '"');
      });
    });
    return problems;
  }

  return { Engine: Engine, evalExpr: evalExpr, interpolate: interpolate, emptyProject: emptyProject, validateProject: validateProject };
});
