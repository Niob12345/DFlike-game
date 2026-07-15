/* Смоук-тест интерфейса редактора в headless Chromium.
 * Запуск: node vn-editor/tests/ui.smoke.js (нужен глобальный playwright).
 * Проверяет: загрузку редактора, вкладки, добавление сцены/команды,
 * предпросмотр (движок реально играет сцену) и экспорт HTML. */
'use strict';
const path = require('path');
const { chromium } = require(require('path').join(require('child_process').execSync('npm root -g').toString().trim(), 'playwright'));

(async () => {
  const srcDir = path.join(__dirname, '..', 'src');
  const http = require('http');
  const fs = require('fs');
  const server = http.createServer((req, res) => {
    const file = path.join(srcDir, decodeURIComponent(req.url.split('?')[0]).replace(/^\/+/, '') || 'index.html');
    fs.readFile(file, (err, data) => {
      if (err) { res.writeHead(404); res.end('nf'); return; }
      const ext = path.extname(file);
      res.writeHead(200, { 'Content-Type': { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css' }[ext] || 'application/octet-stream' });
      res.end(data);
    });
  }).listen(0);
  const port = server.address().port;

  const browser = await chromium.launch();
  const page = await browser.newPage({ viewport: { width: 1440, height: 900 } });
  const errors = [];
  page.on('pageerror', e => errors.push('pageerror: ' + e.message));
  page.on('console', m => { if (m.type() === 'error') errors.push('console: ' + m.text()); });

  let failed = 0;
  const check = (name, cond) => {
    if (cond) console.log('  ok  ' + name);
    else { failed++; console.error('FAIL  ' + name); }
  };

  await page.goto(`http://127.0.0.1:${port}/index.html`);
  await page.waitForSelector('#scene-list .scene-item');

  check('редактор загрузился, демо-проект показан', (await page.textContent('#project-title')).includes('Звёздная ночь'));
  check('список сцен демо-проекта отрисован', (await page.$$('#scene-list .scene-item')).length === 5);
  check('команды первой сцены отрисованы', (await page.$$('#cmd-list .cmd-item')).length === 6);

  // добавить сцену
  await page.click('#btn-add-scene');
  await page.fill('#m-input', 'Тестовая сцена');
  await page.click('#m-ok');
  check('сцена добавляется', (await page.$$('#scene-list .scene-item')).length === 6);

  // добавить реплику и отредактировать в инспекторе
  await page.click('#add-cmd-bar button:first-child'); // say
  await page.waitForSelector('#cmd-inspector textarea[data-k="text"]');
  await page.fill('#cmd-inspector textarea[data-k="text"]', 'Привет из теста!');
  check('команда «Реплика» добавлена и редактируется', (await page.textContent('#cmd-list')).includes('Привет из теста!'));

  // вкладки
  for (const tab of ['characters', 'assets', 'variables', 'minigames', 'theme']) {
    await page.click(`#tabs [data-tab="${tab}"]`);
    check('вкладка открывается: ' + tab, await page.isVisible(`[data-panel="${tab}"]`));
  }
  check('персонажи демо отображены', (await page.$$('#char-cards .card')).length === 2);
  check('ресурсы демо отображены', (await page.$$('#asset-cards .card')).length === 5);
  check('живой предпросмотр темы работает', await page.isVisible('#theme-preview .vnp-textbox'));

  // предпросмотр: движок реально играет
  await page.click('#tabs [data-tab="preview"]');
  await page.click('#btn-play');
  await page.waitForSelector('#preview-stage .vnp-textbox', { state: 'visible' });
  await page.waitForFunction(() => {
    const t = document.querySelector('#preview-stage .vnp-text');
    return t && t.textContent.length > 3;
  });
  await page.click('#preview-stage .vnp-textbox'); // дописать до конца (эффект печати)
  const line1 = await page.textContent('#preview-stage .vnp-text');
  check('предпросмотр играет первую реплику', line1.includes('Вечерний парк'));
  await page.click('#preview-stage .vnp-textbox'); // дальше
  await page.waitForFunction(() => {
    const s = document.querySelector('#preview-stage .vnp-sprites img');
    return s && s.getAttribute('src');
  });
  check('спрайт персонажа показан', true);

  // дойти до выбора и кликнуть
  for (let i = 0; i < 8; i++) {
    if (await page.isVisible('#preview-stage .vnp-choice')) break;
    await page.click('#preview-stage .vnp-textbox');
    await page.waitForTimeout(250);
  }
  check('меню выбора показано', await page.isVisible('#preview-stage .vnp-choice'));
  await page.click('#preview-stage .vnp-choice'); // «Конечно, пойдём!»
  await page.waitForFunction(() => document.querySelector('#preview-status').textContent.includes('hill'));
  check('выбор переводит на сцену hill', true);

  // экспорт: собираем HTML в памяти и играем его
  const exportedHtml = await page.evaluate(async () => {
    const [eng, pl] = await Promise.all([fetch('js/engine.js').then(r => r.text()), fetch('js/player.js').then(r => r.text())]);
    const proj = JSON.parse(localStorage.getItem('vned_autosave'));
    return VNExporter.buildStandaloneHtml(proj, eng, pl);
  });
  check('экспорт собирает цельный HTML (движок + плеер + проект)',
    exportedHtml.length > 20000 && exportedHtml.includes('VNPlayer.createPlayer') && exportedHtml.includes('vn-project'));
  const page2 = await browser.newPage();
  page2.on('pageerror', e => errors.push('export pageerror: ' + e.message));
  await page2.setContent(exportedHtml, { waitUntil: 'load' });
  await page2.waitForSelector('.vnp-mainmenu', { state: 'visible' });
  check('экспортированная игра показывает главное меню', (await page2.textContent('.vnp-mainmenu')).includes('Звёздная ночь'));
  await page2.click('.vnp-mainmenu button'); // Новая игра
  await page2.waitForSelector('.vnp-textbox', { state: 'visible' });
  check('экспортированная игра запускается', true);

  await page.screenshot({ path: path.join(__dirname, '..', '..', 'docs', 'screenshot-editor.png') }).catch(() => {});
  check('нет JS-ошибок на странице', errors.length === 0);
  if (errors.length) console.error(errors.join('\n'));

  await browser.close();
  server.close();
  console.log(failed ? `\n${failed} FAILED` : '\nUI smoke: all passed');
  process.exit(failed ? 1 : 0);
})().catch(e => { console.error(e); process.exit(1); });
