/* ===========================================================================
 *  overlay_states.js — ВКЛАДКА «СТРАНЫ» + оверлеи «Маршруты»/«Племена».
 *  Неинвазивный оверлей в стиле patch v3.5 (climate/resources): чужой код не
 *  правится, только оборачиваются глобальные render()/colorFor() и добавляются
 *  кнопки в #views.
 *
 *  ЧТО ДАЁТ
 *   • Вид «Страны»: чёрно-белая база (рельеф в сером) + заливка каждой державы
 *     своим цветом, политические границы, области (центры провинций), города и
 *     столицы.
 *   • ПОЛИТИЧЕСКАЯ КАРТА ВО ВРЕМЕНИ: воспроизведение по ГОДАМ (а не по кадрам) с
 *     плавным КРОСС-ФЕЙДОМ границ между кадрами — державы возникают, растут,
 *     делят и теряют земли «на глазах». Слайдер — это год; ⏯ играет историю;
 *     |◀ ▶| прыгают по ключевым кадрам эпох; регулируемая скорость (лет/с).
 *   • Легенда — крупнейшие державы текущего года (цвет + имя по столице + доля).
 *   • Тумблер «Маршруты» (как ~Реки): торговые пути (сухопутные/морские).
 *   • Тумблер «Племена»: территории и стоянки племён.
 *
 *  ОТКУДА ДАННЫЕ
 *   Политические державы во времени — это ВЫХОД ДВИЖКА. Загрузите `chronicle.json`
 *   (кнопка «⤓ Хроника» или перетаскиванием на карту). Секция `map` даёт
 *   terrain/realmColors/cities/frames(+routes/tribes) — см. exportMapSection в
 *   chronicle.cpp. Кадры границ берутся регулярно (по умолчанию каждые 50 лет,
 *   `--map-interval N`) + ключевые кадры на границах эпох (`key:1`). Размер карты
 *   хроники должен совпадать с текущим миром (W×H); workflow: сгенерировать мир →
 *   ⤓ .world → ./chronicle … --export-json → загрузить chronicle.json сюда.
 *   Без хроники вид «Страны» показывает НАТИВНЫЕ территории племён (WF_TRIBES).
 * =========================================================================== */
(function(){
'use strict';
if(typeof window.WORLD==='undefined' && typeof WORLD==='undefined'){ /* грузимся всё равно: хуки поставим */ }

const SPEEDS=[100,300,800,2000];   // лет/с для воспроизведения
const S = {
  chronicle:null,           // загруженный chronicle.json
  w:0, h:0,                 // размеры карты хроники
  realmColors:{},           // id -> "#rrggbb"
  realmName:{},             // id -> имя державы (по столице)
  frames:[],                // [{y, key, owner:Int16Array}]
  cities:[],                // [{x,y,f,r,cap,pc,s,n}]
  routes:[],                // [{a,b,sea,est,sev,name,goods,path:[x,y,...]}]
  roads:[],                 // [{sea,int,est,path:[x,y,...],pA,pB}]
  tribesList:[],            // [{id,x,y,name,marine,mammoth,supplies}]
  tribesTerr:null,          // Int16Array hex->tribe (-1)
  year:0, minY:0, maxY:0,   // временная шкала (годы)
  frameIdx:0,               // floor-кадр для текущего года (границы/города/легенда)
  pair:null,                // {a:Int16Array, b:Int16Array, t:0..1} — для кросс-фейда заливки
  speedIdx:1,               // индекс в SPEEDS
  playing:false, raf:null, last:0,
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
function clamp(v,a,b){ return v<a?a:(v>b?b:v); }
function lerp3(a,b,t){ return [a[0]+(b[0]-a[0])*t, a[1]+(b[1]-a[1])*t, a[2]+(b[2]-a[2])*t]; }

// серый рельеф для базы вида «Страны»
function grayBase(w,i){
  if(w.isOcean&&w.isOcean[i]) return [20,24,28];
  if(w.isLake&&w.isLake[i])   return [30,36,40];
  const e=w.elev[i], a=Math.max(0,Math.min(1,(e-(w.SEA||0.5))/(1-(w.SEA||0.5))));
  const g=Math.round(40+a*150); return [g,g,Math.round(g*0.96)];
}
// цвет гекса для одного владельца (поверх серой базы)
function ownerFill(o, base){
  if(o==null||o<0) return base;
  const c=ownerRGB(o), t=0.62;
  return [base[0]+(c[0]-base[0])*t, base[1]+(c[1]-base[1])*t, base[2]+(c[2]-base[2])*t];
}

/* ---------- временная модель: кадр(ы) для текущего года ---------- */
function frameIndexAtYear(y){
  const fr=S.frames; if(!fr.length) return 0;
  let lo=0, hi=fr.length-1, ans=0;
  while(lo<=hi){ const m=(lo+hi)>>1; if(fr[m].y<=y){ ans=m; lo=m+1; } else hi=m-1; }
  return ans;
}
// пересчитать пару кадров (floor + next) и долю интерполяции t для кросс-фейда
function computePair(){
  if(!(S.matched && S.frames.length)){ S.pair=null; return; }
  const i=frameIndexAtYear(S.year); S.frameIdx=i;
  const a=S.frames[i];
  if(i+1<S.frames.length){
    const b=S.frames[i+1], span=b.y-a.y;
    const t = span>0 ? clamp((S.year-a.y)/span,0,1) : 0;
    S.pair={a:a.owner, b:b.owner, t};
  } else {
    S.pair={a:a.owner, b:a.owner, t:0};
  }
}
/* ---------- текущий слой владельцев (floor-кадр или фолбэк-племена) ---------- */
function currentOwner(w){
  if(S.matched && S.frames.length){
    return S.frames[Math.max(0,Math.min(S.frames.length-1,S.frameIdx))].owner;
  }
  if(window.WF_TRIBES && WF_TRIBES.ownerArr){ try{ return WF_TRIBES.ownerArr(w); }catch(e){} }
  return null;
}
function colorIsStates(){ return (typeof curView!=='undefined') && curView==='states'; }

/* ---------- обёртка colorFor (заливка вида «Страны», с кросс-фейдом) ---------- */
if(typeof colorFor==='function'){
  const _colorFor = colorFor;
  colorFor = function(w,i){
    if(!colorIsStates()) return _colorFor(w,i);
    const base=grayBase(w,i);
    if(w.isOcean&&w.isOcean[i]) return `rgb(${base[0]},${base[1]},${base[2]})`;
    const pr=S.pair;
    if(pr){
      // кросс-фейд между floor-кадром и следующим: граница «перетекает», а
      // не прыгает; стабильные гексы (oA==oB) не мерцают.
      const oA=pr.a[i], oB=pr.b?pr.b[i]:oA;
      const colA=ownerFill(oA, base);
      const c = (oB===oA) ? colA : lerp3(colA, ownerFill(oB, base), pr.t);
      return `rgb(${c[0]|0},${c[1]|0},${c[2]|0})`;
    }
    // фолбэк (нет хроники): нативные племёна, один слой
    const own=currentOwner(w); const o=own?own[i]:-1;
    const c=ownerFill(o, base);
    return `rgb(${c[0]|0},${c[1]|0},${c[2]|0})`;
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
  const showRoads  = (typeof window.ovRoads!=='undefined') && window.ovRoads;
  const showTribes = (typeof window.ovTribes!=='undefined') && window.ovTribes;
  if(!states && !showRoutes && !showRoads && !showTribes) return;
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

  // ДОРОГИ (тумблер «Дороги», как реки): сухопутные — сплошные песочные; межгос.
  // чуть ярче/толще; морские переправы — пунктир с гаванями-портами.
  if(showRoads && S.matched && S.roads.length){
    ctx.lineCap='round'; ctx.lineJoin='round';
    for(const rd of S.roads){ const p=rd.path; if(!p||p.length<4)continue;
      if(rd.sea){ ctx.strokeStyle='rgba(120,150,175,.7)'; ctx.setLineDash([3,4]); ctx.lineWidth=Math.max(0.6,z*0.20); }
      else { ctx.strokeStyle = rd.int? 'rgba(190,160,110,.8)':'rgba(160,125,70,.92)'; ctx.setLineDash([]); ctx.lineWidth=Math.max(0.7,z*(rd.int?0.24:0.32)); }
      ctx.beginPath();
      for(let k=0;k<p.length;k+=2){ const X=sx((p[k]+((p[k+1]&1)?0.5:0))*HEXW+HEXW/2), Y=sy(p[k+1]*HEXV+1); k?ctx.lineTo(X,Y):ctx.moveTo(X,Y); }
      ctx.stroke();
      if(rd.sea){ ctx.setLineDash([]); for(const pt of [rd.pA,rd.pB]){ if(!pt)continue;
        const X=sx((pt[0]+((pt[1]&1)?0.5:0))*HEXW+HEXW/2), Y=sy(pt[1]*HEXV+1);
        ctx.fillStyle='#d8c79a'; ctx.fillRect(X-Math.max(1.2,z*0.4),Y-Math.max(1.2,z*0.4),Math.max(2.4,z*0.8),Math.max(2.4,z*0.8)); } }
    }
    ctx.setLineDash([]);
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
    // имена богатых маршрутов
    if(z>3){ ctx.fillStyle='rgba(245,225,170,.9)'; ctx.font=`${Math.max(9,z*0.8)}px ui-monospace,monospace`; ctx.textAlign='center';
      for(const r of S.routes){ const p=r.path; if(!r.name||!p||p.length<4)continue;
        const mi=Math.floor(p.length/4)*2; const X=sx((p[mi]+((p[mi+1]&1)?0.5:0))*HEXW+HEXW/2), Y=sy(p[mi+1]*HEXV+1);
        ctx.fillText(r.name, X, Y-z*0.6); } }
  }

  if(!states) return;

  // политические границы: ребро между гексами с разными владельцами (floor-кадр)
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

  // города, столицы, центры областей (из хроники), отображаемые по текущему ГОДУ
  if(S.matched && S.cities.length){
    const yr = S.matched ? S.year : 1e9;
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

/* ---------- обёртка render: пересчитать пару кадров → база → дорисовка ---------- */
(function wrapRender(){
  const prev = window.render || (typeof render!=='undefined'?render:null);
  if(!prev) return;
  const wrapped=function(w){ try{ computePair(); }catch(e){}
    const out=prev.apply(this,arguments);
    try{ statesDraw(w||window.WORLD); }catch(e){ console.warn('states draw:',e); } return out; };
  window.render=wrapped; try{ render=wrapped; }catch(e){}
})();

/* ---------- кнопки в тулбаре ---------- */
function injectButtons(){
  const views=document.getElementById('views'); if(!views) return;
  if(document.querySelector('[data-view="states"]')) return;
  const sep=document.createElement('span'); sep.style.cssText='width:1px;background:var(--line);margin:0 4px';
  const bV=document.createElement('button'); bV.className='vbtn'; bV.dataset.view='states'; bV.textContent='Страны';
  const bR=document.createElement('button'); bR.className='vbtn'; bR.dataset.ov='routes'; bR.textContent='Маршруты';
  const bD=document.createElement('button'); bD.className='vbtn'; bD.dataset.ov='roads'; bD.textContent='Дороги';
  const bT=document.createElement('button'); bT.className='vbtn'; bT.dataset.ov='tribes'; bT.textContent='Племена';
  views.appendChild(sep); views.appendChild(bV); views.appendChild(bR); views.appendChild(bD); views.appendChild(bT);
  // вид «Страны» — взаимоисключающий с прочими data-view
  bV.onclick=()=>{ document.querySelectorAll('#views [data-view]').forEach(x=>x.classList.remove('on'));
    bV.classList.add('on'); curView='states'; updateBar(); try{render(WORLD);}catch(e){} };
  // тумблеры-оверлеи (как ~Реки/Течения)
  window.ovRoutes=false; window.ovRoads=false; window.ovTribes=false;
  bR.onclick=function(){ window.ovRoutes=!window.ovRoutes; this.classList.toggle('on',window.ovRoutes); try{render(WORLD);}catch(e){} };
  bD.onclick=function(){ window.ovRoads=!window.ovRoads; this.classList.toggle('on',window.ovRoads); try{render(WORLD);}catch(e){} };
  bT.onclick=function(){ window.ovTribes=!window.ovTribes; this.classList.toggle('on',window.ovTribes); try{render(WORLD);}catch(e){} };
}

/* ---------- лента времени + загрузчик хроники ---------- */
function buildBar(){
  if(document.getElementById('statesbar')) return;
  const bar=document.createElement('div'); bar.id='statesbar';
  bar.style.cssText='position:fixed;left:50%;bottom:44px;transform:translateX(-50%);z-index:23;display:none;'
    +'align-items:center;gap:8px;background:rgba(14,17,11,.95);border:1px solid var(--line);border-radius:11px;'
    +'padding:8px 12px;font-family:var(--mono);font-size:11px;color:var(--bone,#e8e4d8);box-shadow:0 8px 24px rgba(0,0,0,.45);backdrop-filter:blur(8px)';
  bar.innerHTML=
     '<button id="st_load" class="vbtn" title="Загрузить chronicle.json">⤓ Хроника</button>'
    +'<span style="width:1px;height:18px;background:var(--line)"></span>'
    +'<button id="st_pkey" class="vbtn" title="Предыдущая эпоха">|◀</button>'
    +'<button id="st_prev" class="vbtn" title="Кадр назад">◀</button>'
    +'<button id="st_play" class="vbtn" title="Играть историю">▶</button>'
    +'<button id="st_next" class="vbtn" title="Кадр вперёд">▶</button>'
    +'<button id="st_nkey" class="vbtn" title="Следующая эпоха">▶|</button>'
    +'<input id="st_slider" type="range" min="0" max="0" value="0" style="width:240px;accent-color:var(--amber,#d99a4e)">'
    +'<button id="st_speed" class="vbtn" title="Скорость воспроизведения">300 лет/с</button>'
    +'<span id="st_label" style="min-width:150px">— загрузите хронику —</span>';
  document.body.appendChild(bar);
  const fin=document.createElement('input'); fin.type='file'; fin.accept='.json,application/json'; fin.style.display='none';
  fin.id='st_file'; document.body.appendChild(fin);

  bar.querySelector('#st_load').onclick=()=>fin.click();
  fin.onchange=e=>{ const f=e.target.files[0]; if(f) readChronicleFile(f); };
  bar.querySelector('#st_pkey').onclick=()=>jumpKey(-1);
  bar.querySelector('#st_nkey').onclick=()=>jumpKey(+1);
  bar.querySelector('#st_prev').onclick=()=>stepFrame(-1);
  bar.querySelector('#st_next').onclick=()=>stepFrame(+1);
  bar.querySelector('#st_play').onclick=togglePlay;
  bar.querySelector('#st_speed').onclick=cycleSpeed;
  bar.querySelector('#st_slider').oninput=e=>{ setYear(+e.target.value); };

  // drag-drop хроники на сцену
  const stage=document.getElementById('stage')||document.body;
  stage.addEventListener('dragover',e=>{e.preventDefault();});
  stage.addEventListener('drop',e=>{ e.preventDefault(); const f=e.dataTransfer.files[0]; if(f&&/json$/i.test(f.name))readChronicleFile(f); });
}
function updateBar(){
  const bar=document.getElementById('statesbar'); if(!bar) return;
  bar.style.display = colorIsStates()? 'flex':'none';
  const sl=bar.querySelector('#st_slider'), lab=bar.querySelector('#st_label'), sp=bar.querySelector('#st_speed');
  if(sp) sp.textContent=SPEEDS[S.speedIdx]+' лет/с';
  if(S.matched && S.frames.length){
    sl.min=S.minY; sl.max=S.maxY; sl.step=Math.max(1,Math.round((S.maxY-S.minY)/1000)); sl.value=Math.round(S.year);
    const fr=S.frames[S.frameIdx], isKey=fr&&fr.key;
    lab.textContent='год '+Math.round(S.year)+' · кадр '+(S.frameIdx+1)+'/'+S.frames.length+(isKey?' ◆ эпоха':'');
  } else if(S.chronicle && !S.matched){
    lab.textContent='размер хроники '+S.w+'×'+S.h+' ≠ мир '+(window.WORLD?WORLD.W+'×'+WORLD.H:'?');
  } else {
    lab.textContent='— нативные племёна (загрузите хронику для держав) —';
  }
}
function setYear(y){ S.year=clamp(y, S.minY, S.maxY); updateBar(); try{render(WORLD);}catch(e){} }
function stepFrame(d){ if(!S.frames.length)return; const i=clamp(S.frameIdx+d,0,S.frames.length-1); setYear(S.frames[i].y); }
function jumpKey(d){ if(!S.frames.length)return;
  let i=S.frameIdx;
  if(d>0){ for(let k=S.frameIdx+1;k<S.frames.length;k++) if(S.frames[k].key){ i=k; break; } }
  else   { for(let k=S.frameIdx-1;k>=0;k--)            if(S.frames[k].key){ i=k; break; } }
  setYear(S.frames[i].y);
}
function cycleSpeed(){ S.speedIdx=(S.speedIdx+1)%SPEEDS.length; updateBar(); }
function togglePlay(){ const b=document.querySelector('#st_play'); if(!S.frames.length)return;
  S.playing=!S.playing; if(b) b.textContent=S.playing?'⏸':'▶';
  if(S.playing){ S.last=0; if(S.year>=S.maxY) S.year=S.minY; S.raf=requestAnimationFrame(animate); }
  else if(S.raf){ cancelAnimationFrame(S.raf); S.raf=null; } }
function animate(ts){
  if(!S.playing){ S.raf=null; return; }
  if(!S.last) S.last=ts;
  const dt=Math.min(0.1,(ts-S.last)/1000); S.last=ts;
  S.year += SPEEDS[S.speedIdx]*dt;
  if(S.year>=S.maxY){ S.year=S.minY; }   // зациклить просмотр истории
  updateBar(); try{render(WORLD);}catch(e){}
  S.raf=requestAnimationFrame(animate);
}

/* ---------- разбор chronicle.json ---------- */
function readChronicleFile(file){ const fr=new FileReader();
  fr.onload=()=>{ try{ ingestChronicle(JSON.parse(fr.result)); }catch(e){ alert('Не удалось прочитать chronicle.json: '+e.message); } };
  fr.readAsText(file); }
function ingestChronicle(j){
  const m=j&&j.map; if(!m){ alert('В файле нет секции "map" (нужен экспорт chronicle.cpp).'); return; }
  S.chronicle=j; S.w=m.w|0; S.h=m.h|0; S.realmColors=m.realmColors||{};
  S.cities=m.cities||[]; S.routes=m.routes||[]; S.roads=m.roads||[];
  S.frames=(m.frames||[]).map(fr=>({y:fr.y|0, key:!!fr.key, owner:decodeRLE(fr.rle)}));
  if(m.tribes){ S.tribesList=m.tribes.list||[]; S.tribesTerr=m.tribes.territory?decodeRLE(m.tribes.territory):null; }
  // имя державы по её первой столице (для легенды/подписей)
  S.realmName={}; for(const c of S.cities){ if(c.cap && c.s>=0 && S.realmName[c.s]==null) S.realmName[c.s]=c.n||('держава '+c.s); }
  if(S.frames.length){ S.minY=S.frames[0].y; S.maxY=S.frames[S.frames.length-1].y; S.year=S.maxY; }
  S.frameIdx=S.frames.length-1; S.playing=false; if(S.raf){ cancelAnimationFrame(S.raf); S.raf=null; }
  const pb=document.querySelector('#st_play'); if(pb) pb.textContent='▶';
  S.matched = (window.WORLD && S.w===WORLD.W && S.h===WORLD.H);
  if(!S.matched){ console.warn('chronicle dims',S.w,S.h,'≠ world',window.WORLD?[WORLD.W,WORLD.H]:'-'); }
  // включить вид «Страны», если ещё не активен
  const bV=document.querySelector('[data-view="states"]'); if(bV && curView!=='states') bV.onclick();
  updateBar(); try{render(WORLD);}catch(e){}
}

/* ---------- легенда вида «Страны»: крупнейшие державы текущего года ---------- */
function topRealmsNow(maxN){
  if(!(S.matched && S.frames.length)) return [];
  const own=S.frames[Math.max(0,Math.min(S.frames.length-1,S.frameIdx))].owner;
  const area={}; let land=0;
  for(let i=0;i<own.length;i++){ const o=own[i]; if(o<0)continue; area[o]=(area[o]||0)+1; land++; }
  const arr=Object.keys(area).map(k=>({id:+k, n:area[k]})).sort((a,b)=>b.n-a.n).slice(0,maxN);
  return arr.map(r=>({ id:r.id, name:S.realmName[r.id]||('держава '+r.id),
                       pct: land? Math.round(100*r.n/land):0,
                       col: ownerRGB(r.id) }));
}
if(typeof buildLegend==='function'){
  const _orig=buildLegend;
  try{ buildLegend=function(w){ if(!colorIsStates())return _orig(w);
    const L=document.getElementById('legend'); if(!L)return; L.style.display='block';
    if(S.matched && S.frames.length){
      const top=topRealmsNow(8);
      let html='<div class="lg">Державы · год '+Math.round(S.year)+'</div>';
      for(const r of top){
        html+='<div class="li" style="display:flex;align-items:center;gap:6px">'
            +'<span style="width:11px;height:11px;border-radius:2px;background:rgb('+r.col[0]+','+r.col[1]+','+r.col[2]+');border:1px solid rgba(0,0,0,.5)"></span>'
            +'<span style="flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap">'+r.name+'</span>'
            +'<span style="opacity:.7">'+r.pct+'%</span></div>';
      }
      html+='<div class="li" style="opacity:.7;margin-top:3px">★ столица · ◦ центр области</div>';
      L.innerHTML=html;
    } else {
      const n=(window.WF_TRIBES&&WF_TRIBES.tribesOf)?(function(){try{return WF_TRIBES.tribesOf(w).length;}catch(e){return 0;}})():0;
      L.innerHTML='<div class="lg">Страны</div><div class="li">нативные племёна: '+n+'</div>'
        +'<div class="li">загрузите chronicle.json для держав</div>';
    }
  }; window.buildLegend=buildLegend; }catch(e){}
}

/* ---------- автозагрузка хроники по URL (?chronicle=out/chronicle.json) ---------- */
function autoLoadFromURL(){
  try{ const f=new URLSearchParams(location.search).get('chronicle'); if(!f) return;
    fetch(f).then(r=>{ if(!r.ok) throw new Error(r.status); return r.json(); })
            .then(j=>ingestChronicle(j))
            .catch(e=>console.warn('autoload chronicle failed (нужен локальный сервер):',e.message)); }
  catch(e){}
}

/* ---------- старт ---------- */
function boot(){ injectButtons(); buildBar(); updateBar(); autoLoadFromURL();
  console.log('%c✔ Worldforge: вкладка «Страны» — политическая карта во времени (загрузите chronicle.json)','color:#b0883a'); }
if(document.readyState==='loading') document.addEventListener('DOMContentLoaded',boot); else boot();

})();
