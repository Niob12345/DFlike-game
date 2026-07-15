/* Electron main process: окно редактора + нативные файловые диалоги. */
'use strict';
const { app, BrowserWindow, ipcMain, dialog } = require('electron');
const path = require('path');
const fs = require('fs');

function createWindow() {
  const win = new BrowserWindow({
    width: 1440,
    height: 900,
    minWidth: 1100,
    minHeight: 650,
    title: 'VN Editor',
    backgroundColor: '#16161f',
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false
    }
  });
  win.removeMenu();
  win.loadFile(path.join(__dirname, 'src', 'index.html'));
}

app.whenReady().then(() => {
  createWindow();
  app.on('activate', () => { if (BrowserWindow.getAllWindows().length === 0) createWindow(); });
});
app.on('window-all-closed', () => { if (process.platform !== 'darwin') app.quit(); });

/* ---- IPC: файловые операции ---- */
ipcMain.handle('vn:openProject', async (e) => {
  const win = BrowserWindow.fromWebContents(e.sender);
  const res = await dialog.showOpenDialog(win, {
    title: 'Открыть проект',
    filters: [{ name: 'Проект VN Editor', extensions: ['json', 'vnproj'] }],
    properties: ['openFile']
  });
  if (res.canceled || !res.filePaths[0]) return null;
  return { path: res.filePaths[0], content: fs.readFileSync(res.filePaths[0], 'utf8') };
});

ipcMain.handle('vn:saveProject', async (e, json, existingPath) => {
  const win = BrowserWindow.fromWebContents(e.sender);
  let target = existingPath;
  if (!target) {
    const res = await dialog.showSaveDialog(win, {
      title: 'Сохранить проект',
      defaultPath: 'project.vnproj.json',
      filters: [{ name: 'Проект VN Editor', extensions: ['json'] }]
    });
    if (res.canceled || !res.filePath) return null;
    target = res.filePath;
  }
  fs.writeFileSync(target, json, 'utf8');
  return target;
});

ipcMain.handle('vn:exportGame', async (e, html, suggestedName) => {
  const win = BrowserWindow.fromWebContents(e.sender);
  const res = await dialog.showSaveDialog(win, {
    title: 'Экспорт игры',
    defaultPath: suggestedName || 'game.html',
    filters: [{ name: 'HTML-игра', extensions: ['html'] }]
  });
  if (res.canceled || !res.filePath) return null;
  fs.writeFileSync(res.filePath, html, 'utf8');
  return res.filePath;
});

/* исходники движка нужны экспортёру; отдаём только файлы из src/js */
ipcMain.handle('vn:readAppFile', (e, rel) => {
  const base = path.join(__dirname, 'src');
  const target = path.normalize(path.join(base, rel));
  if (!target.startsWith(base + path.sep)) throw new Error('Недопустимый путь: ' + rel);
  return fs.readFileSync(target, 'utf8');
});
