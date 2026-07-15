/*
 * Экспорт проекта в самостоятельную HTML-игру: движок, плеер и проект
 * (включая ресурсы data-URI) склеиваются в один файл, который открывается
 * в любом браузере двойным кликом — без сервера и зависимостей.
 */
(function (root, factory) {
  if (typeof module === 'object' && module.exports) module.exports = factory();
  else root.VNExporter = factory();
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  function buildStandaloneHtml(project, engineSource, playerSource) {
    var title = (project.meta && project.meta.title) || 'Визуальная новелла';
    var json = JSON.stringify(project).replace(/<\/script/gi, '<\\/script');
    return [
      '<!DOCTYPE html>',
      '<html lang="ru">',
      '<head>',
      '<meta charset="utf-8">',
      '<meta name="viewport" content="width=device-width,initial-scale=1">',
      '<title>' + escapeHtml(title) + '</title>',
      '<style>',
      'html,body{margin:0;padding:0;width:100%;height:100%;background:#000;overflow:hidden}',
      '#game{position:absolute;inset:0}',
      '</style>',
      '</head>',
      '<body>',
      '<div id="game"></div>',
      '<script>' + engineSource + '<\/script>',
      '<script>' + playerSource + '<\/script>',
      '<script id="vn-project" type="application/json">' + json + '<\/script>',
      '<script>',
      'var project = JSON.parse(document.getElementById("vn-project").textContent);',
      'VNPlayer.createPlayer(document.getElementById("game"), project, { standalone: true });',
      '<\/script>',
      '</body>',
      '</html>'
    ].join('\n');
  }

  function escapeHtml(s) {
    return String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
  }

  return { buildStandaloneHtml: buildStandaloneHtml };
});
