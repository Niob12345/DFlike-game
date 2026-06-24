/* ===========================================================================
 *  overlay_states.js — ВКЛАДКА «СТРАНЫ» + оверлеи «Маршруты»/«Племена».
 *  Неинвазивный оверлей в стиле patch v3.5 (climate/resources): чужой код не
 *  правится, только оборачиваются глобальные render()/colorFor() и добавляются
 *  кнопки в #views.
 *
 *  ЧТО ДАЁТ
 *   • Вид «Страны»: чёрно-белая база (рельеф в сером) + заливка каждой державы
 *     своим цветом, политические границы, области (центры провинций), города и
 *     столицы. Динамика по векам — лента кадров `frames` с кнопками эпох ◀ ⏯ ▶.
 *   • Тумблер «Маршруты» (как ~Реки): торговые пути (сухопутные/морские).
 *   • Тумблер «Племена»: территории и стоянки племён.
 *
 *  ОТКУДА ДАННЫЕ
 *   Политические державы во времени — это ВЫХОД ДВИЖКА. Загрузите `chronicle.json`
 *   (кнопка «⤓ Хроника» или перетаскиванием на карту). Секция `map` даёт
 *   terrain/realmColors/cities/frames(+routes/tribes) — см. exportMapSection в
 *   chronicle.cpp. Размер карты хроники должен совпадать с текущим миром (W×H);
 *   workflow: сгенерировать мир → ⤓ .world → ./chronicle … --export-json →
 *   загрузить полученный chronicle.json сюда.
 *   Без хроники вид «Страны» показывает НАТИВНЫЕ территории племён продьюсера
 *   (WF_TRIBES) как прото-державы — чтобы было что смотреть сразу.
 * =========================================================================== */
(function(){
'use strict';
if(typeof window.WORLD==='undefined' && typeof WORLD==='undefined'){ /* грузимся всё равно: хуки поставим */ }

const S = {
  chronicle:null,           // загруженный chronicle.json
  w:0, h:0,                 // размеры карты хроники
  realmColors:{},           // id -> "#rrggbb"
  frames:[],                // [{y, owner:Int16Array}]
  cities:[],                // [{x,y,f,r,cap,pc,s,n}]
  routes:[],                // [{a,b,sea,est,sev,path:[x,y,...]}]
  tribesList:[],            // [{id,x,y,name,marine,mammoth,supplies}]
  tribesTerr:null,          // Int16Array hex->tribe (-1)
  frameIdx:0,
  playing:false, timer:null,
  matched:false             // размер хроники совпал с миром
};
window.WF_STATES = S;

/* ---------- утилиты ---------- */
function decodeRLE(arr){
  let n=0; for(let i=1;i<arr.length;i+=2) n+=arr[i];
  const out=new Int16Array(n); let k=0;
  for(let i=0;i<arr.length;i+=2){ const v=arr[i]|0, c=arr[i+1]|0; for(let j=0;j<c;j++) out[k++]=v; }
  return out;
}
// детерминированный цвет державы (порт realmColorHex из chronicle.cpp)
function realmRGB(id){
  let hue=(((id*137.508)%360)+360)%360;
  const s=0.56, l=0.56+(((id*73)%7)-3)*0.016, h=hue/360;
  const hue2=(p,q,t)=>{ if(t<0)t+=1; if(t>1)t-=1;
    if(t<1/6)return p+(q-p)*6*t; if(t<1/2)return q; if(t<2/3)return p+(q-p)*(2/3-t)*6; return p; };
  const q=(l<0.5)?l*(1+s):l+s-l*s, p=2*l-q;
  return [Math.round(hue2(p,q,h+1/3)*255), Math.round(hue2(p,q,h)*255), Math.round(hue2(p,q,h-1/3)*255)];
}
function parseHex(hx){ const m=hx&&hx.match(/[0-9a-f]{2}/gi); return m?[parseInt(m[0],16),parseInt(m[1],16),parseInt(m[2],16)]:null; }
function ownerRGB(id){ const hx=S.realmColors[id]; return parseHex(hx)||realmRGB(id); }

// серый рельеф для базы вида «Страны»
function grayBase(w,i){
  if(w.isOcean&&w.isOcean[i]) return [20,24,28];
  if(w.isLake&&w.isLake[i])   return [30,36,40];
  const e=w.elev[i], a=Math.max(0,Math.min(1,(e-(w.SEA||0.5))/(1-(w.SEA||0.5))));
  const g=Math.round(40+a*150); return [g,g,Math.round(g*0.96)];
}

/* ---------- текущий слой владельцев (кадр эпохи или фолбэк-племена) ---------- */
function currentOwner(w){
  if(S.matched && S.frames.length){
    return S.frames[Math.max(0,Math.min(S.frames.length-1,S.frameIdx))].owner;
  }
  // фолбэк: нативные территории племён продьюсера как прото-державы
  if(window.WF_TRIBES && WF_TRIBES.ownerArr){ try{ return WF_TRIBES.ownerArr(w); }catch(e){} }
  return null;
}
function colorIsStates(){ return (typeof curView!=='undefined') && curView==='states'; }

/* ---------- обёртка colorFor (заливка вида «Страны») ---------- */
if(typeof colorFor==='function'){
  const _colorFor = colorFor;
  colorFor = function(w,i){
    if(!colorIsStates()) return _colorFor(w,i);
    const base=grayBase(w,i);
    if(w.isOcean&&w.isOcean[i]) return `rgb(${base[0]},${base[1]},${base[2]})`;
    const own=currentOwner(w);
    const o = own? own[i] : -1;
    if(o==null||o<0) return `rgb(${base[0]},${base[1]},${base[2]})`;
    const c=ownerRGB(o), t=0.62;
    return `rgb(${(base[0]+(c[0]-base[0])*t)|0},${(base[1]+(c[1]-base[1])*t)|0},${(base[2]+(c[2]-base[2])*t)|0})`;
  };
  try{ window.colorFor=colorFor; }catch(e){}
}

/* ---------- экранные преобразования (зеркало внутренних в render) ---------- */
function screenFns(){
  const z=cam.zoom;
  return { z, sx:X=>(X-cam.x)*z+CW/2, sy:Y=>(Y-cam.y)*z+CH/2 };
}

/* ---------- отрисовка поверх (границы/города/области/маршруты/племена) ---------- */
function statesDraw(w){
  if(!w) return;
  const states = colorIsStates();
  const showRoutes = (typeof window.ovRoutes!=='undefined') && window.ovRoutes;
  const showTribes = (typeof window.ovTribes!=='undefined') && window.ovTribes;
  if(!states && !showRoutes && !showTribes) return;
  if(typeof ctx==='undefined') return;
  const {z,sx,sy}=screenFns();

  // территории племён (тумблер «Племена»): мягкая штриховка + стоянки
  if(showTribes){
    const terr = (S.matched && S.tribesTerr) ? S.tribesTerr
               : (window.WF_TRIBES&&WF_TRIBES.ownerArr? (function(){try{return WF_TRIBES.ownerArr(w);}catch(e){return null;}})():null);
    if(terr){
      ctx.globalAlpha=0.30;
      const tl=[-CW/2/z+cam.x,-CH/2/z+cam.y], br=[CW/2/z+cam.x,CH/2/z+cam.y];
      let cMin=Math.max(0,Math.floor(tl[0]/HEXW)-1),cMax=Math.min(w.W-1,Math.ceil(br[0]/HEXW)+1);
      let rMin=Math.max(0,Math.floor((tl[1]-1)/HEXV)-1),rMax=Math.min(w.H-1,Math.ceil((br[1]-1)/HEXV)+1);
      for(let r=rMin;r<=rMax;r++)for(let c=cMin;c<=cMax;c++){ const i=r*w.W+c; const t=terr[i]; if(t==null||t<0)continue;
        const col=realmRGB(t*911+37); ctx.fillStyle=`rgb(${col[0]},${col[1]},${col[2]})`;
        const px=sx((c+(r&1?0.5:0))*HEXW+HEXW/2), py=sy(r*HEXV+1), hw=HEXW*z/2, vh=z*0.9;
        ctx.fillRect(px-hw,py-vh,hw*2+0.7,vh*2+0.7); }
      ctx.globalAlpha=1;
    }
    // стоянки племён + подписи
    const list = (S.matched&&S.tribesList.length)? S.tribesList
               : (window.WF_TRIBES&&WF_TRIBES.tribesOf? (function(){try{return WF_TRIBES.tribesOf(w).map(t=>({x:t.anchor%w.W,y:(t.anchor/w.W)|0,name:t.name,marine:t.marine,mammoth:t.mammoth}));}catch(e){return [];}})():[]);
    ctx.font=`${Math.max(9,Math.min(13,z*0.9))}px ui-monospace,monospace`; ctx.textAlign='center';
    for(const t of list){ const px=sx((t.x+((t.y&1)?0.5:0))*HEXW+HEXW/2), py=sy(t.y*HEXV+1);
      ctx.fillStyle= t.marine? '#7fb0e6' : (t.mammoth? '#d6b48a':'#caa15a');
      ctx.beginPath(); ctx.arc(px,py,Math.max(2.5,z*0.7),0,7); ctx.fill();
      ctx.strokeStyle='rgba(0,0,0,.6)'; ctx.lineWidth=1; ctx.stroke();
      if(z>4){ ctx.fillStyle='rgba(235,225,205,.92)'; ctx.fillText(t.name, px, py-z*0.9); } }
  }

  // торговые маршруты (тумблер «Маршруты»)
  if(showRoutes && S.matched && S.routes.length){
    ctx.lineCap='round'; ctx.lineJoin='round';
    for(const r of S.routes){ const p=r.path; if(!p||p.length<4)continue;
      ctx.strokeStyle = r.sea? 'rgba(110,170,230,.85)' : 'rgba(220,160,80,.85)';
      ctx.setLineDash(r.sea?[4,4]:[]); ctx.lineWidth=Math.max(0.8,z*0.32);
      ctx.beginPath();
      for(let k=0;k<p.length;k+=2){ const X=sx((p[k]+((p[k+1]&1)?0.5:0))*HEXW+HEXW/2), Y=sy(p[k+1]*HEXV+1); k?ctx.lineTo(X,Y):ctx.moveTo(X,Y); }
      ctx.stroke(); }
    ctx.setLineDash([]);
  }

  if(!states) return;

  // политические границы: ребро между гексами с разными владельцами
  const own=currentOwner(w); if(!own) return;
  const tl=[-CW/2/z+cam.x,-CH/2/z+cam.y], br=[CW/2/z+cam.x,CH/2/z+cam.y];
  let cMin=Math.max(0,Math.floor(tl[0]/HEXW)-1),cMax=Math.min(w.W-1,Math.ceil(br[0]/HEXW)+1);
  let rMin=Math.max(0,Math.floor((tl[1]-1)/HEXV)-1),rMax=Math.min(w.H-1,Math.ceil((br[1]-1)/HEXV)+1);
  ctx.strokeStyle='rgba(15,15,12,.85)'; ctx.lineWidth=Math.max(0.6,z*0.16);
  for(let r=rMin;r<=rMax;r++)for(let c=cMin;c<=cMax;c++){ const i=r*w.W+c; const o=own[i]; if(o<0)continue;
    const nbs = w.neigh ? w.neigh(c,r) : [];
    const px=sx((c+(r&1?0.5:0))*HEXW+HEXW/2), py=sy(r*HEXV+1);
    for(const nb of nbs){ if(own[nb]===o)continue;
      const nc=nb%w.W, nr=(nb/w.W)|0; if(w.wrap&&Math.abs(nc-c)>w.W/2)continue;
      const qx=sx((nc+(nr&1?0.5:0))*HEXW+HEXW/2), qy=sy(nr*HEXV+1);
      // ребро = серединный перпендикуляр между центрами (приближённо)
      const mx=(px+qx)/2,my=(py+qy)/2, dx=qx-px,dy=qy-py, L=Math.hypot(dx,dy)||1, ex=-dy/L,ey=dx/L, hl=z*0.62;
      ctx.beginPath(); ctx.moveTo(mx-ex*hl,my-ey*hl); ctx.lineTo(mx+ex*hl,my+ey*hl); ctx.stroke(); }
  }

  // города, столицы, центры областей (из хроники)
  if(S.matched && S.cities.length){
    const yr = S.frames.length? S.frames[S.frameIdx].y : 1e9;
    for(const ct of S.cities){ if(ct.f>yr) continue; if(ct.r>=0 && ct.r<=yr) continue; // ещё не основан / уже сожжён
      const px=sx((ct.x+((ct.y&1)?0.5:0))*HEXW+HEXW/2), py=sy(ct.y*HEXV+1);
      const col=ownerRGB(ct.s>=0?ct.s:0);
      if(ct.cap){ // столица — звезда в кольце цвета державы
        ctx.fillStyle='#f3e9c8'; ctx.strokeStyle=`rgb(${col[0]},${col[1]},${col[2]})`; ctx.lineWidth=Math.max(1.2,z*0.3);
        star(px,py,Math.max(3,z*1.1),5); ctx.fill(); ctx.stroke();
      } else if(ct.pc){ // центр области/провинции — кольцо
        ctx.strokeStyle='rgba(243,233,200,.9)'; ctx.lineWidth=Math.max(1,z*0.22);
        ctx.beginPath(); ctx.arc(px,py,Math.max(2.2,z*0.7),0,7); ctx.stroke();
      } else { // обычный город — точка
        ctx.fillStyle='rgba(243,233,200,.85)'; ctx.beginPath(); ctx.arc(px,py,Math.max(1.4,z*0.42),0,7); ctx.fill();
      }
      if(z>5 && (ct.cap||ct.pc)){ ctx.fillStyle='rgba(243,233,200,.92)'; ctx.font=`${Math.max(9,z*0.85)}px ui-monospace,monospace`;
        ctx.textAlign='center'; ctx.fillText(ct.n||'', px, py-z*1.3); }
    }
  }
}
function star(cx,cy,rad,pts){ ctx.beginPath(); for(let k=0;k<pts*2;k++){ const a=Math.PI/pts*k-Math.PI/2, rr=k&1?rad*0.45:rad; const x=cx+Math.cos(a)*rr,y=cy+Math.sin(a)*rr; k?ctx.lineTo(x,y):ctx.moveTo(x,y);} ctx.closePath(); }

/* ---------- обёртка render: всегда дорисовываем поверх базового ---------- */
(function wrapRender(){
  const prev = window.render || (typeof render!=='undefined'?render:null);
  if(!prev) return;
  const wrapped=function(w){ const out=prev.apply(this,arguments); try{ statesDraw(w||window.WORLD); }catch(e){ console.warn('states draw:',e); } return out; };
  window.render=wrapped; try{ render=wrapped; }catch(e){}
})();

/* ---------- кнопки в тулбаре ---------- */
function injectButtons(){
  const views=document.getElementById('views'); if(!views) return;
  if(document.querySelector('[data-view="states"]')) return;
  const sep=document.createElement('span'); sep.style.cssText='width:1px;background:var(--line);margin:0 4px';
  const bV=document.createElement('button'); bV.className='vbtn'; bV.dataset.view='states'; bV.textContent='Страны';
  const bR=document.createElement('button'); bR.className='vbtn'; bR.dataset.ov='routes'; bR.textContent='Маршруты';
  const bT=document.createElement('button'); bT.className='vbtn'; bT.dataset.ov='tribes'; bT.textContent='Племена';
  views.appendChild(sep); views.appendChild(bV); views.appendChild(bR); views.appendChild(bT);
  // вид «Страны» — взаимоисключающий с прочими data-view
  bV.onclick=()=>{ document.querySelectorAll('#views [data-view]').forEach(x=>x.classList.remove('on'));
    bV.classList.add('on'); curView='states'; updateBar(); try{render(WORLD);}catch(e){} };
  // тумблеры-оверлеи (как ~Реки/Течения)
  window.ovRoutes=false; window.ovTribes=false;
  bR.onclick=function(){ window.ovRoutes=!window.ovRoutes; this.classList.toggle('on',window.ovRoutes); try{render(WORLD);}catch(e){} };
  bT.onclick=function(){ window.ovTribes=!window.ovTribes; this.classList.toggle('on',window.ovTribes); try{render(WORLD);}catch(e){} };
}

/* ---------- лента эпох + загрузчик хроники ---------- */
function buildBar(){
  if(document.getElementById('statesbar')) return;
  const bar=document.createElement('div'); bar.id='statesbar';
  bar.style.cssText='position:fixed;left:50%;bottom:44px;transform:translateX(-50%);z-index:23;display:none;'
    +'align-items:center;gap:10px;background:rgba(14,17,11,.95);border:1px solid var(--line);border-radius:11px;'
    +'padding:8px 12px;font-family:var(--mono);font-size:11px;color:var(--bone,#e8e4d8);box-shadow:0 8px 24px rgba(0,0,0,.45);backdrop-filter:blur(8px)';
  bar.innerHTML=
     '<button id="st_load" class="vbtn" title="Загрузить chronicle.json">⤓ Хроника</button>'
    +'<span style="width:1px;height:18px;background:var(--line)"></span>'
    +'<button id="st_prev" class="vbtn">◀</button>'
    +'<button id="st_play" class="vbtn">▶</button>'
    +'<button id="st_next" class="vbtn">▶|</button>'
    +'<input id="st_slider" type="range" min="0" max="0" value="0" style="width:200px;accent-color:var(--amber,#d99a4e)">'
    +'<span id="st_label" style="min-width:160px">— загрузите хронику —</span>';
  document.body.appendChild(bar);
  const fin=document.createElement('input'); fin.type='file'; fin.accept='.json,application/json'; fin.style.display='none';
  fin.id='st_file'; document.body.appendChild(fin);

  bar.querySelector('#st_load').onclick=()=>fin.click();
  fin.onchange=e=>{ const f=e.target.files[0]; if(f) readChronicleFile(f); };
  bar.querySelector('#st_prev').onclick=()=>stepFrame(-1);
  bar.querySelector('#st_next').onclick=()=>stepFrame(+1);
  bar.querySelector('#st_play').onclick=togglePlay;
  bar.querySelector('#st_slider').oninput=e=>{ S.frameIdx=+e.target.value|0; updateBar(); try{render(WORLD);}catch(_){} };

  // drag-drop хроники на сцену
  const stage=document.getElementById('stage')||document.body;
  stage.addEventListener('dragover',e=>{e.preventDefault();});
  stage.addEventListener('drop',e=>{ e.preventDefault(); const f=e.dataTransfer.files[0]; if(f&&/json$/i.test(f.name))readChronicleFile(f); });
}
function updateBar(){
  const bar=document.getElementById('statesbar'); if(!bar) return;
  bar.style.display = colorIsStates()? 'flex':'none';
  const sl=bar.querySelector('#st_slider'), lab=bar.querySelector('#st_label');
  if(S.matched && S.frames.length){
    sl.max=S.frames.length-1; sl.value=S.frameIdx;
    const fr=S.frames[S.frameIdx];
    lab.textContent='год '+fr.y+' · эпоха '+(S.frameIdx+1)+'/'+S.frames.length;
  } else if(S.chronicle && !S.matched){
    lab.textContent='размер хроники '+S.w+'×'+S.h+' ≠ мир '+(window.WORLD?WORLD.W+'×'+WORLD.H:'?');
  } else {
    lab.textContent='— нативные племёна (загрузите хронику для держав) —';
  }
}
function stepFrame(d){ if(!S.frames.length)return; S.frameIdx=Math.max(0,Math.min(S.frames.length-1,S.frameIdx+d)); updateBar(); try{render(WORLD);}catch(e){} }
function togglePlay(){ const b=document.querySelector('#st_play'); if(!S.frames.length)return;
  S.playing=!S.playing; b.textContent=S.playing?'⏸':'▶';
  if(S.playing){ S.timer=setInterval(()=>{ S.frameIdx=(S.frameIdx+1)%S.frames.length; updateBar(); try{render(WORLD);}catch(e){} },900); }
  else { clearInterval(S.timer); S.timer=null; } }

/* ---------- разбор chronicle.json ---------- */
function readChronicleFile(file){ const fr=new FileReader();
  fr.onload=()=>{ try{ ingestChronicle(JSON.parse(fr.result)); }catch(e){ alert('Не удалось прочитать chronicle.json: '+e.message); } };
  fr.readAsText(file); }
function ingestChronicle(j){
  const m=j&&j.map; if(!m){ alert('В файле нет секции "map" (нужен экспорт chronicle.cpp).'); return; }
  S.chronicle=j; S.w=m.w|0; S.h=m.h|0; S.realmColors=m.realmColors||{};
  S.cities=m.cities||[]; S.routes=m.routes||[];
  S.frames=(m.frames||[]).map(fr=>({y:fr.y, owner:decodeRLE(fr.rle)}));
  if(m.tribes){ S.tribesList=m.tribes.list||[]; S.tribesTerr=m.tribes.territory?decodeRLE(m.tribes.territory):null; }
  S.frameIdx=S.frames.length-1;
  S.matched = (window.WORLD && S.w===WORLD.W && S.h===WORLD.H);
  if(!S.matched){ console.warn('chronicle dims',S.w,S.h,'≠ world',window.WORLD?[WORLD.W,WORLD.H]:'-'); }
  // включить вид «Страны», если ещё не активен
  const bV=document.querySelector('[data-view="states"]'); if(bV && curView!=='states') bV.onclick();
  updateBar(); try{render(WORLD);}catch(e){}
}

/* ---------- легенда вида «Страны» (краткая) ---------- */
const _bl = window.buildLegend;
if(typeof buildLegend==='function'){
  const _orig=buildLegend;
  try{ buildLegend=function(w){ if(!colorIsStates())return _orig(w);
    const L=document.getElementById('legend'); if(!L)return; L.style.display='block';
    const n = S.matched? Object.keys(S.realmColors).length : ((window.WF_TRIBES&&WF_TRIBES.tribesOf)?(function(){try{return WF_TRIBES.tribesOf(w).length;}catch(e){return 0;}})():0);
    L.innerHTML='<div class="lg">Страны</div>'
      + '<div class="li">'+(S.matched?('держав: '+n):'нативные племёна')+'</div>'
      + (S.matched?'<div class="li">★ столица · ◦ центр области</div>':'<div class="li">загрузите chronicle.json</div>');
  }; window.buildLegend=buildLegend; }catch(e){}
}

/* ---------- старт ---------- */
function boot(){ injectButtons(); buildBar(); updateBar();
  console.log('%c✔ Worldforge: вкладка «Страны» + маршруты/племёна готовы (загрузите chronicle.json для истории держав)','color:#b0883a'); }
if(document.readyState==='loading') document.addEventListener('DOMContentLoaded',boot); else boot();

})();
