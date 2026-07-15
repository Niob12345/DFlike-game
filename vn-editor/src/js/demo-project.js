/* Демо-проект: короткая новелла с ветвлением, переменными и мини-игрой.
 * Служит и обучающим примером, и тестовыми данными для редактора. */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.VNDemoProject = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  /* Фоны генерируются как SVG data-URI, чтобы демо работало без внешних файлов */
  function svgBg(from, to, label) {
    var svg = '<svg xmlns="http://www.w3.org/2000/svg" width="1280" height="720">' +
      '<defs><linearGradient id="g" x1="0" y1="0" x2="0" y2="1">' +
      '<stop offset="0" stop-color="' + from + '"/><stop offset="1" stop-color="' + to + '"/></linearGradient></defs>' +
      '<rect width="1280" height="720" fill="url(#g)"/>' +
      '<text x="640" y="680" font-size="28" fill="rgba(255,255,255,.35)" text-anchor="middle" font-family="sans-serif">' + label + '</text></svg>';
    return 'data:image/svg+xml;utf8,' + encodeURIComponent(svg);
  }
  function svgSprite(color, mood) {
    var mouth = mood === 'happy' ? 'M 150 260 Q 190 300 230 260' : mood === 'sad' ? 'M 150 285 Q 190 250 230 285' : 'M 150 275 L 230 275';
    var svg = '<svg xmlns="http://www.w3.org/2000/svg" width="380" height="640">' +
      '<ellipse cx="190" cy="500" rx="120" ry="180" fill="' + color + '"/>' +
      '<circle cx="190" cy="210" r="110" fill="#f5d5b8"/>' +
      '<path d="M 80 190 Q 190 40 300 190 L 300 150 Q 190 20 80 150 Z" fill="' + color + '"/>' +
      '<circle cx="150" cy="200" r="12" fill="#333"/><circle cx="230" cy="200" r="12" fill="#333"/>' +
      '<path d="' + mouth + '" stroke="#a04040" stroke-width="8" fill="none" stroke-linecap="round"/></svg>';
    return 'data:image/svg+xml;utf8,' + encodeURIComponent(svg);
  }

  var MINIGAME_CODE = [
    "// Мини-игра «Поймай звёзды»: клики по звёздам за 10 секунд.",
    "// container — DOM-элемент игры; api.finish(result) завершает игру,",
    "// api.vars — переменные новеллы, api.assetUrl(id) — URL ресурса.",
    "container.style.background = '#101025';",
    "container.innerHTML = '<div id=\"hud\" style=\"color:#fff;font:bold 20px sans-serif;padding:12px;\">Лови звёзды! Очки: 0, осталось: 10 c</div>';",
    "var hud = container.querySelector('#hud');",
    "var score = 0, left = 10;",
    "var timer = setInterval(function(){",
    "  left--; hud.textContent = 'Лови звёзды! Очки: ' + score + ', осталось: ' + left + ' c';",
    "  if (left <= 0) { clearInterval(timer); clearInterval(spawner); api.finish(score); }",
    "}, 1000);",
    "var spawner = setInterval(function(){",
    "  var s = document.createElement('div');",
    "  s.textContent = '⭐';",
    "  s.style.cssText = 'position:absolute;font-size:40px;cursor:pointer;left:' + (5 + Math.random()*85) + '%;top:' + (12 + Math.random()*75) + '%;';",
    "  s.onclick = function(){ score++; s.remove(); hud.textContent = 'Лови звёзды! Очки: ' + score + ', осталось: ' + left + ' c'; };",
    "  container.appendChild(s);",
    "  setTimeout(function(){ s.remove(); }, 1600);",
    "}, 450);"
  ].join('\n');

  return function demoProject() {
    return {
      formatVersion: 1,
      meta: { title: 'Демо: Звёздная ночь', author: 'VN Editor', version: '1.0', startScene: 'start', resolution: { w: 1280, h: 720 } },
      theme: {
        font: 'Georgia, serif', fontSize: 22, textColor: '#ffffff',
        boxColor: '#1a1a2e', boxOpacity: 0.85, boxRadius: 12,
        nameColor: '#ffd166', accentColor: '#e63946',
        choiceColor: '#16213e', choiceTextColor: '#ffffff',
        textSpeed: 40, uiBackground: '#0f0f1a'
      },
      characters: [
        { id: 'mira', name: 'Мира', color: '#ff8fa3', sprites: { normal: 'spr_mira_normal', happy: 'spr_mira_happy', sad: 'spr_mira_sad' } },
        { id: 'hero', name: 'Ты', color: '#8fd3ff', sprites: {} }
      ],
      assets: [
        { id: 'bg_park', name: 'Парк, вечер', type: 'image', data: svgBg('#2b2d55', '#0e0f24', 'парк — вечер') },
        { id: 'bg_hill', name: 'Холм, ночь', type: 'image', data: svgBg('#0b1030', '#000010', 'холм — звёздная ночь') },
        { id: 'spr_mira_normal', name: 'Мира (обычная)', type: 'image', data: svgSprite('#7048a8', 'normal') },
        { id: 'spr_mira_happy', name: 'Мира (радость)', type: 'image', data: svgSprite('#7048a8', 'happy') },
        { id: 'spr_mira_sad', name: 'Мира (грусть)', type: 'image', data: svgSprite('#7048a8', 'sad') }
      ],
      variables: [
        { name: 'affection', value: 0 },
        { name: 'stars', value: 0 }
      ],
      minigames: [
        { id: 'catch_stars', name: 'Поймай звёзды', code: MINIGAME_CODE }
      ],
      scenes: [
        {
          id: 'start', name: 'Встреча в парке', commands: [
            { type: 'background', asset: 'bg_park' },
            { type: 'say', character: null, text: 'Вечерний парк. Фонари только зажигаются.' },
            { type: 'show', character: 'mira', emotion: 'normal', position: 'center' },
            { type: 'say', character: 'mira', text: 'О, привет! Не ожидала тебя здесь встретить.' },
            { type: 'say', character: 'mira', emotion: 'happy', text: 'Сегодня обещали звездопад. Пойдёшь со мной на холм смотреть?' },
            { type: 'choice', options: [
              { text: 'Конечно, пойдём!', jump: 'hill', set: { variable: 'affection', op: '+', value: 1 } },
              { text: 'Извини, я занят...', jump: 'refuse' }
            ] }
          ]
        },
        {
          id: 'refuse', name: 'Отказ', commands: [
            { type: 'show', character: 'mira', emotion: 'sad', position: 'center' },
            { type: 'say', character: 'mira', emotion: 'sad', text: 'Жаль... Ну, может в другой раз.' },
            { type: 'say', character: null, text: 'Мира уходит. Ты остаёшься один в темнеющем парке.' },
            { type: 'say', character: null, text: 'КОНЕЦ: «Упущенный звездопад»' },
            { type: 'end' }
          ]
        },
        {
          id: 'hill', name: 'На холме', commands: [
            { type: 'background', asset: 'bg_hill' },
            { type: 'hide', character: 'mira' },
            { type: 'say', character: null, text: 'Вы поднимаетесь на холм. Небо усыпано звёздами.' },
            { type: 'show', character: 'mira', emotion: 'happy', position: 'left' },
            { type: 'say', character: 'mira', text: 'Смотри! Началось! Загадывай желание на каждую падающую звезду!' },
            { type: 'say', character: 'hero', text: 'Попробую поймать их все — хотя бы взглядом.' },
            { type: 'minigame', id: 'catch_stars', resultVar: 'stars' },
            { type: 'say', character: 'mira', text: 'Ух ты, ты насчитал {stars}! ' },
            { type: 'if', condition: 'stars >= 8', jumpTrue: 'good_end', jumpFalse: 'normal_end' }
          ]
        },
        {
          id: 'good_end', name: 'Хорошая концовка', commands: [
            { type: 'show', character: 'mira', emotion: 'happy', position: 'center' },
            { type: 'say', character: 'mira', emotion: 'happy', text: 'Ты просто мастер звездопадов! Приходи завтра — обещают ещё.' },
            { type: 'set', variable: 'affection', op: '+', value: 1 },
            { type: 'say', character: null, text: 'КОНЕЦ: «Мастер звездопадов» (симпатия: {affection})' },
            { type: 'end' }
          ]
        },
        {
          id: 'normal_end', name: 'Обычная концовка', commands: [
            { type: 'say', character: 'mira', text: 'Неплохо для первого раза. Главное — мы их видели вместе.' },
            { type: 'say', character: null, text: 'КОНЕЦ: «Тихая ночь» (симпатия: {affection})' },
            { type: 'end' }
          ]
        }
      ]
    };
  };
});
