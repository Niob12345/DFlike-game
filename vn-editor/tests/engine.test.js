/* Тесты ядра движка: node vn-editor/tests/engine.test.js */
'use strict';
const assert = require('assert');
const VN = require('../src/js/engine.js');

let passed = 0, failed = 0;
function test(name, fn) {
  try { fn(); passed++; console.log('  ok  ' + name); }
  catch (e) { failed++; console.error('FAIL  ' + name + '\n      ' + e.message); }
}

/* ---- evalExpr ---- */
test('evalExpr: арифметика и сравнения', () => {
  assert.strictEqual(VN.evalExpr('2 + 2 * 2', {}), 6);
  assert.strictEqual(VN.evalExpr('(2 + 2) * 2', {}), 8);
  assert.strictEqual(VN.evalExpr('affection >= 3', { affection: 5 }), true);
  assert.strictEqual(VN.evalExpr('affection >= 3', { affection: 2 }), false);
});
test('evalExpr: логика, строки, отсутствующие переменные', () => {
  assert.strictEqual(VN.evalExpr('a > 1 && b == "да"', { a: 2, b: 'да' }), true);
  assert.strictEqual(VN.evalExpr('a > 1 || b == 1', { a: 0, b: 1 }), true);
  assert.strictEqual(VN.evalExpr('!flag', { flag: false }), true);
  assert.strictEqual(VN.evalExpr('missing == 0', {}), true); // неизвестная переменная = 0
  assert.strictEqual(VN.evalExpr('', {}), true); // пустое условие всегда истинно
});
test('evalExpr: не выполняет произвольный код', () => {
  assert.throws(() => VN.evalExpr('process.exit(1)', {}), /Unexpected|Bad token|Expected/);
});

/* ---- interpolate ---- */
test('interpolate подставляет переменные', () => {
  assert.strictEqual(VN.interpolate('Очки: {score}!', { score: 7 }), 'Очки: 7!');
  assert.strictEqual(VN.interpolate('{нет}', {}), '{нет}');
});

/* ---- прогон сценария ---- */
function makeProject() {
  const p = VN.emptyProject('Тест');
  p.characters = [{ id: 'alice', name: 'Алиса', color: '#f06', sprites: {} }];
  p.variables = [{ name: 'score', value: 0 }];
  p.scenes = [
    {
      id: 'start', name: 'Начало', commands: [
        { type: 'say', character: 'alice', text: 'Привет!' },
        { type: 'set', variable: 'score', op: '+', value: 2 },
        { type: 'choice', options: [
          { text: 'В хорошую (нужно 2 очка)', condition: 'score >= 2', jump: 'good' },
          { text: 'В плохую', jump: 'bad' },
          { text: 'Скрытый вариант', condition: 'score >= 100', jump: 'bad' }
        ] }
      ]
    },
    { id: 'good', name: 'Хорошая', commands: [
      { type: 'if', condition: 'score >= 999', jumpTrue: 'bad' },
      { type: 'say', character: null, text: 'Счёт: {score}' },
      { type: 'end' }
    ] },
    { id: 'bad', name: 'Плохая', commands: [{ type: 'say', character: null, text: 'Конец.' }] }
  ];
  return p;
}

function headlessRun(project, pickIndex) {
  const log = { lines: [], choices: null, ended: false, scenes: [] };
  const renderer = {
    say: (e, done) => { log.lines.push((e.name ? e.name + ': ' : '') + e.text); done(); },
    choice: (opts, pick) => { log.choices = opts.map(o => o.text); pick(pickIndex(opts)); },
    onEnd: () => { log.ended = true; },
    onSceneChange: id => log.scenes.push(id),
    onError: msg => { throw new Error(msg); }
  };
  const eng = new VN.Engine(project, renderer);
  eng.start();
  return { log, eng };
}

test('сценарий: реплики, set, условный выбор, if, интерполяция', () => {
  const { log, eng } = headlessRun(makeProject(), opts => opts[0].index);
  assert.deepStrictEqual(log.scenes, ['start', 'good']);
  assert.strictEqual(log.lines[0], 'Алиса: Привет!');
  assert.strictEqual(log.lines[1], 'Счёт: 2');
  assert.strictEqual(log.choices.length, 2, 'вариант с невыполненным условием скрыт');
  assert.strictEqual(log.ended, true);
  assert.strictEqual(eng.vars.score, 2);
});

test('сценарий: второй вариант ведёт в bad, конец сцены = конец игры', () => {
  const { log } = headlessRun(makeProject(), opts => opts[1].index);
  assert.deepStrictEqual(log.scenes, ['start', 'bad']);
  assert.strictEqual(log.ended, true);
});

test('мини-игра: результат записывается в переменную', () => {
  const p = makeProject();
  p.minigames = [{ id: 'mg1', name: 'Тест', code: '' }];
  p.scenes[0].commands = [
    { type: 'minigame', id: 'mg1', resultVar: 'score', testResult: 42 },
    { type: 'if', condition: 'score == 42', jumpTrue: 'good', jumpFalse: 'bad' }
  ];
  const renderer = {
    say: (e, done) => done(),
    runMinigame: (mg, api) => api.finish(42),
    onSceneChange: () => {}, onError: msg => { throw new Error(msg); }
  };
  const eng = new VN.Engine(p, renderer);
  eng.start();
  assert.strictEqual(eng.vars.score, 42);
  assert.strictEqual(eng.sceneId, 'good');
});

test('сохранение/загрузка состояния', () => {
  const p = makeProject();
  let stops = 0, saved = null;
  const eng = new VN.Engine(p, {
    say: (e, done) => { if (++stops === 1) { saved = null; } done(); },
    choice: (opts, pick) => { saved = null; /* остановились на выборе */ },
    onError: msg => { throw new Error(msg); }
  });
  eng.start();
  const snap = eng.getState();
  const eng2 = new VN.Engine(p, { say: (e, d) => d(), choice: () => {}, onError: m => { throw new Error(m); } });
  eng2.setState(snap);
  assert.strictEqual(eng2.sceneId, snap.sceneId);
  assert.deepStrictEqual(eng2.vars, snap.vars);
});

test('set: выражения и строки', () => {
  const p = VN.emptyProject();
  p.variables = [{ name: 'a', value: 3 }, { name: 'name', value: '' }];
  p.scenes = [{ id: 'start', name: 's', commands: [
    { type: 'set', variable: 'a', op: '=', value: 'a * 2 + 1' },
    { type: 'set', variable: 'name', op: '=', value: '"Гость"' },
    { type: 'set', variable: 'flag', op: '=', value: 'true' }
  ] }];
  const eng = new VN.Engine(p, { onError: m => { throw new Error(m); } });
  eng.start();
  assert.strictEqual(eng.vars.a, 7);
  assert.strictEqual(eng.vars.name, 'Гость');
  assert.strictEqual(eng.vars.flag, true);
});

/* ---- валидация ---- */
test('validateProject находит битые ссылки', () => {
  const p = VN.emptyProject();
  p.meta.startScene = 'nope';
  p.scenes[0].commands = [
    { type: 'jump', scene: 'ghost' },
    { type: 'say', character: 'who', text: 'x' },
    { type: 'background', asset: 'no_bg' }
  ];
  const problems = VN.validateProject(p);
  assert.strictEqual(problems.length, 4, problems.join('; '));
});
test('validateProject молчит на корректном проекте', () => {
  assert.deepStrictEqual(VN.validateProject(makeProject()), []);
});

console.log(`\n${passed} passed, ${failed} failed`);
process.exit(failed ? 1 : 0);
