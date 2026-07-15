/* Мост между рендерером и main-процессом (contextIsolation). */
'use strict';
const { contextBridge, ipcRenderer } = require('electron');

contextBridge.exposeInMainWorld('vnDesktop', {
  openProject: () => ipcRenderer.invoke('vn:openProject'),
  saveProject: (json, existingPath) => ipcRenderer.invoke('vn:saveProject', json, existingPath),
  exportGame: (html, suggestedName) => ipcRenderer.invoke('vn:exportGame', html, suggestedName),
  readAppFile: (rel) => ipcRenderer.invoke('vn:readAppFile', rel)
});
