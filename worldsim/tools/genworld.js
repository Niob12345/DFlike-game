// genworld.js — headless driver for the EXISTING Tectonic Worldforge generator
// (extracted verbatim from viewer/worldforge_mod.html).
/* ===== worldgen-core (verbatim 307-981) ===== */
const WORLDGEN_SRC = function(){

function xmur3(s){let h=1779033703^s.length;for(let i=0;i<s.length;i++){h=Math.imul(h^s.charCodeAt(i),3432918353);h=h<<13|h>>>19;}return()=>{h=Math.imul(h^h>>>16,2246822507);h=Math.imul(h^h>>>13,3266489909);return(h^=h>>>16)>>>0;};}
function mulberry32(a){return()=>{a|=0;a=a+0x6D2B79F5|0;let t=Math.imul(a^a>>>15,1|a);t=t+Math.imul(t^t>>>7,61|t)^t;return((t^t>>>14)>>>0)/4294967296;};}
function rngFrom(s){const f=xmur3(String(s));return mulberry32(f());}

function makeNoise(rng){
  const perm=new Uint8Array(512),p=new Uint8Array(256);
  for(let i=0;i<256;i++)p[i]=i;
  for(let i=255;i>0;i--){const j=(rng()*(i+1))|0,t=p[i];p[i]=p[j];p[j]=t;}
  for(let i=0;i<512;i++)perm[i]=p[i&255];
  const g=[[1,1,0],[-1,1,0],[1,-1,0],[-1,-1,0],[1,0,1],[-1,0,1],[1,0,-1],[-1,0,-1],[0,1,1],[0,-1,1],[0,1,-1],[0,-1,-1]];
  const fade=t=>t*t*t*(t*(t*6-15)+10),lerp=(a,b,t)=>a+t*(b-a),dot=(q,x,y,z)=>q[0]*x+q[1]*y+q[2]*z;
  return(x,y,z)=>{const X=Math.floor(x)&255,Y=Math.floor(y)&255,Z=Math.floor(z)&255;
    x-=Math.floor(x);y-=Math.floor(y);z-=Math.floor(z);
    const u=fade(x),v=fade(y),w=fade(z),A=perm[X]+Y,AA=perm[A]+Z,AB=perm[A+1]+Z,B=perm[X+1]+Y,BA=perm[B]+Z,BB=perm[B+1]+Z;
    return lerp(lerp(lerp(dot(g[perm[AA]%12],x,y,z),dot(g[perm[BA]%12],x-1,y,z),u),lerp(dot(g[perm[AB]%12],x,y-1,z),dot(g[perm[BB]%12],x-1,y-1,z),u),v),
      lerp(lerp(dot(g[perm[AA+1]%12],x,y,z-1),dot(g[perm[BA+1]%12],x-1,y,z-1),u),lerp(dot(g[perm[AB+1]%12],x,y-1,z-1),dot(g[perm[BB+1]%12],x-1,y-1,z-1),u),v),w);};
}

const ODDR=[[[+1,0],[0,-1],[-1,-1],[-1,0],[-1,+1],[0,+1]],[[+1,0],[+1,-1],[0,-1],[-1,0],[0,+1],[+1,+1]]];
const SIZES={small:{W:160,H:96},medium:{W:280,H:168},large:{W:500,H:300}};

function makeNamer(rng){
  const palettes=[
    {o:['Kor','Vael','Thal','Mor','Aer','Dra','Sol','Bryn','Cael','Tor','Vyr','Os'],m:['a','o','e','an','or','el','ad','ir','os'],e:['ia','eth','os','an','ar','or','un','ys','en','al']},
    {o:['Ish','Zan','Mei','Tao','Rho','Xan','Qel','Vish','Nor','Suo','Kai'],m:['a','i','u','en','ai','ou','an'],e:['ara','un','eth','io','aan','esh','ur','ai']},
    {o:['Brann','Fjor','Sten','Vald','Holm','Grun','Skar','Eld','Norn','Hael'],m:['a','o','e','u'],e:['gard','heim','vik','fell','dal','stad','mark','ness']},
  ];
  const pick=a=>a[(rng()*a.length)|0];
  return function(styleHint){
    const p=palettes[(styleHint!=null?styleHint:(rng()*palettes.length|0))%palettes.length];
    let n=pick(p.o)+(rng()<0.55?pick(p.m):'')+pick(p.e);
    return n[0].toUpperCase()+n.slice(1);
  };
}

function generateWorld(cfg){
  const t0=(typeof performance!=='undefined'?performance.now():Date.now());
  const {W,H}=SIZES[cfg.size],N=W*H,wrap=cfg.wrap;
  const rng=rngFrom(cfg.seed),noise=makeNoise(rng),warpNoise=makeNoise(rng);
  const k=cfg.k, idx=(c,r)=>r*W+c;
  const targetOcean=0.34+(k.seaLevel/100)*0.56;
  const nPlates=Math.round(6+(k.tectonics/100)*34);
  const mtnAmt=(k.mountains/100)*1.5;
  const stressScale=0.5+(k.tectonics/100)*1.1;
  const warpAmt=0.805; // зафиксирован (бывш. дефолт coastline=55): ползунки берега больше не влияют на климат/биомы
  const coastRough=(k.coastline!=null?k.coastline:55)/100;      // зубчатость/изрезанность кромки материков
  const isletAmt=(k.coastIslets!=null?k.coastIslets:45)/100;    // россыпь прибрежных островков на мелководье
  const oceanDepthVar=(k.oceanDepth!=null?k.oceanDepth:50)/100; // амплитуда перепадов глубин океанского дна
  const erosion=k.erosion/100;
  const riverD=k.rivers/100, lakeD=k.lakes/100;
  const globalT=k.temperature;
  const rainfall=0.55+(k.humidity/100)*0.9;
  const islandAmt=k.islands/100, archi=k.archipelago/100, volc=k.volcanism/100;
  const magicAmt=k.magic/100, alignBias=(k.alignment-50)/50; // -1 evil .. +1 good
  const minAlt=cfg.minAlt, maxAlt=cfg.maxAlt;

  function fbm(x,y,f,oct){let a=1,s=0,nrm=0;for(let o=0;o<oct;o++){
    let v; if(wrap){const ang=(x/W)*2*Math.PI,R=W/(2*Math.PI);v=noise(Math.cos(ang)*R*f*0.0628,y*f*0.02,Math.sin(ang)*R*f*0.0628);}
    else v=noise(x*f*0.02,y*f*0.02,13.37);
    s+=v*a;nrm+=a;a*=0.5;f*=2;}return s/nrm;}
  function warpedSample(c,r,f,oct){
    const wx=warpAmt*fbm(c+131,r+57,f*0.5,2)*6, wy=warpAmt*fbm(c+311,r+929,f*0.5,2)*6;
    return fbm(c+wx,r+wy,f,oct);
  }
  function wdx(a,b){let d=a-b;if(wrap){if(d>W/2)d-=W;if(d<-W/2)d+=W;}return d;}
  function ridged(c,r,freq,oct){let sum=0,amp=0.5,f=freq,w=1,norm=0;
    for(let o=0;o<oct;o++){let n=fbm(c+o*37.3,r+o*13.1,f,1);n=1-Math.abs(n);n*=n;n*=w;w=Math.max(0,Math.min(1,n*2.2));
      sum+=n*amp;norm+=amp;amp*=0.5;f*=2;}return sum/norm;}

  /* 1. CONTINENTAL CORES — эллиптические, повёрнутые (НЕ круги) */
  const cores=[];
  for(let i=0;i<cfg.continents;i++)cores.push({
    x:rng()*W, y:0.14*H+rng()*0.72*H, rad:(0.13+rng()*0.13)*H,
    ax:0.65+rng()*0.8, ay:0.65+rng()*0.8, rot:rng()*6.283   // разный масштаб по осям + поворот
  });
  /* Поле континентов: к расстоянию до ядра добавляем (а) КРУПНОЕ доменное искажение,
     которое гнёт круги в органические очертания, и (б) многооктавный континентальный
     шум, дающий изрезанные берега, заливы, полуострова и перешейки. Так материки
     перестают быть кругами. Доля суши не страдает: уровень моря — это перцентиль. */
  const BIGWARP=H*0.17;
  const cont=new Float32Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){
    const wx=warpedSample(c+417,r+913,0.55,4)*BIGWARP;
    const wy=warpedSample(c+1231,r+77,0.55,4)*BIGWARP;
    const sc=c+wx, sr=r+wy;
    let best=-2;
    for(const co of cores){
      const dx=wdx(sc,co.x), dy=sr-co.y, ca=Math.cos(co.rot), sa=Math.sin(co.rot);
      const rx=(dx*ca+dy*sa)/co.ax, ry=(-dx*sa+dy*ca)/co.ay;
      const v=1-Math.sqrt(rx*rx+ry*ry)/co.rad; if(v>best)best=v;
    }
    const cn=fbm(c+700,r+1300,0.9,5)*(0.30+coastRough*0.30) + fbm(c+2200,r+640,2.1,4)*(0.05+coastRough*0.42);
    cont[idx(c,r)]=Math.max(-1, best+cn);
  }

  /* 2. PLATES (warped Voronoi) */
  const seeds=[];
  for(let i=0;i<nPlates;i++){const a=rng()*6.283,sp=0.4+rng()*0.9;
    seeds.push({x:rng()*W,y:rng()*H,vx:Math.cos(a)*sp,vy:Math.sin(a)*sp});}
  const plateOf=new Int16Array(N),stress=new Float32Array(N);
  const PW=W*0.045;
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){
    const i=idx(c,r);
    const ox=PW*(warpNoise(c*0.05,r*0.05,1.3)+0.5*warpNoise(c*0.11,r*0.11,4.1));
    const oy=PW*(warpNoise(c*0.05+50,r*0.05+50,7.7)+0.5*warpNoise(c*0.11+9,r*0.11+9,2.2));
    const sc=c+ox, sr=r+oy;
    let b1=-1,b2=-1,d1=1e9,d2=1e9;
    for(let s=0;s<seeds.length;s++){const dx=wdx(sc,seeds[s].x),dy=sr-seeds[s].y,d=dx*dx+dy*dy;
      if(d<d1){d2=d1;b2=b1;d1=d;b1=s;}else if(d<d2){d2=d;b2=s;}}
    plateOf[i]=b1;
    if(b2>=0){const A=seeds[b1],B=seeds[b2];let nx=wdx(B.x,A.x),ny=B.y-A.y;const nl=Math.hypot(nx,ny)||1;nx/=nl;ny/=nl;
      const rel=(A.vx-B.vx)*nx+(A.vy-B.vy)*ny;
      const edge=1-Math.min(1,(Math.sqrt(d2)-Math.sqrt(d1))/7);
      stress[i]=rel*Math.max(0,edge)*stressScale;}
  }

  /* 3. ELEVATION + ISLANDS */
  const elev=new Float32Array(N);
  function contAt(x,y){let best=-2;for(const co of cores){const dx=wdx(x,co.x),dy=y-co.y;const v=1-Math.sqrt(dx*dx+dy*dy)/co.rad;if(v>best)best=v;}return Math.max(-1,best);}
  const hotspots=[];
  const nHot=Math.round(volc*10);
  for(let i=0;i<nHot;i++){
    let x,y,tries=0; do{x=rng()*W;y=0.12*H+rng()*0.76*H;tries++;}while(tries<20 && contAt(x,y)>-0.15);
    const ang=rng()*6.283,len=4+rng()*10,n=2+(rng()*5|0);
    hotspots.push({x,y,ang,len,n,h:0.4+rng()*0.5});
  }
  const bigIslands=[];
  const nBig=Math.round((islandAmt*0.5+archi*0.5)*5);
  for(let i=0;i<nBig;i++){let x,y,tries=0;do{x=rng()*W;y=0.14*H+rng()*0.72*H;tries++;}while(tries<25 && contAt(x,y)>-0.2);
    bigIslands.push({x,y,rad:(0.03+rng()*0.06)*H,h:0.25+rng()*0.4});}

  for(let r=0;r<H;r++)for(let c=0;c<W;c++){
    const i=idx(c,r);
    const detail=warpedSample(c,r,3,5), med=warpedSample(c+90,r+40,7,4);
    const lat=r/(H-1), polar=Math.sin(lat*Math.PI);
    /* CONTINENTAL SHELF (вместо радиального конуса): берег быстро поднимается до
       НИЗКОГО плато, после чего глубина континента почти не влияет на высоту.
       Высоту даёт не «расстояние до центра», а тектоника (ниже) + низкочастотный
       рельеф — так в глубине материка появляются равнины, низины и впадины. */
    const cv=cont[i];
    let e;
    if(cv<=-0.2){ e=cv*0.9 + (detail*0.3 + med*0.12)*(oceanDepthVar*2); }      // океан: фактура дна (амплитуда — ползунок «Перепады глубин океана»)
    else {
      // ВЫСОТА интерьера НИЗКАЯ и плоская, НЕ зависит от величины континентального
      // шума (он задаёт только очертания берега). Берег→плато на коротком участке.
      const coast=Math.min(1,(cv+0.2)/0.30);                // 0 у берега → 1 чуть вглубь
      let base=0.04 + coast*0.30;                           // низкое плато ≈0.34
      base += warpedSample(c+260,r+730,1.0,3)*0.16;         // впадины/пологие вздутия
      e = base + detail*0.14 + med*0.09;
    }
    if(e<0.04){
      const aLarge=warpedSample(c+500,r+300,5,3);
      const aSmall=warpedSample(c+800,r+650,12,3);
      const aField=aLarge*0.6+aSmall*0.5;
      const gate=0.93-isletAmt*0.75;                          // порог россыпи — ползунок «Прибрежные островки» (плавный отклик, дефолт≈0.59)
      if(aField>gate) e+=(aField-gate)*(1.0+isletAmt*2.0);
      for(const b of bigIslands){const dx=wdx(c,b.x),dy=r-b.y;const d=Math.sqrt(dx*dx+dy*dy)/b.rad;if(d<1.4)e+=Math.max(0,(1-d))*b.h*1.3;}
      for(const hs of hotspots){for(let s=0;s<hs.n;s++){const px=hs.x+Math.cos(hs.ang)*hs.len*s,py=hs.y+Math.sin(hs.ang)*hs.len*s;
        const dx=wdx(c,px),dy=r-py;const d=Math.hypot(dx,dy);if(d<2.6)e+=Math.max(0,(2.6-d)/2.6)*hs.h*(1-s/(hs.n+1));}}
    }
    e*=(0.5+0.5*polar);
    elev[i]=e;
  }
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);const s=stress[i],land=cont[i]>-0.2;
    if(land){
      // ГОРЫ — ПОЯСАМИ вдоль границ плит (стресс), а не куполом в центре материка
      if(s>0)elev[i]+=s*mtnAmt*1.28; else elev[i]+=s*0.3;
      const mask=Math.max(0,fbm(c+1200,r+800,2.2,3));
      elev[i]+=ridged(c+15,r+99,4.5,4)*mask*mtnAmt*0.82;
      // лишь самые высокие плато слегка приподнимаем — без сплошного купола
      const plat=fbm(c+640,r+410,1.5,2);
      if(plat>0.64)elev[i]+=(plat-0.64)*mtnAmt*0.5;
    }else{
      if(s>0)elev[i]+=s*mtnAmt*0.5;
      if(s<0)elev[i]+=-s*mtnAmt*0.7;
      const sm=ridged(c+900,r+250,6,3);
      elev[i]+=sm*0.16 + Math.max(0,sm-0.84)*1.5*islandAmt;
    }}
  const REF_LO=-1.25,RSPAN=2.7-REF_LO;
  for(let i=0;i<N;i++)elev[i]=Math.max(0,Math.min(1,(elev[i]-REF_LO)/RSPAN));

  /* 4. HYDRAULIC EROSION */
  if(erosion>0){
    const drops=Math.floor(N*0.5*erosion),er=0.3*erosion,inertia=0.05,cap=4,evap=0.02;
    for(let d=0;d<drops;d++){let px=rng()*(W-1),py=1+rng()*(H-3),dx=0,dy=0,vel=1,water=1,sed=0;
      for(let st=0;st<26;st++){const x0=Math.floor(px),y0=Math.floor(py);if(y0<1||y0>=H-1)break;
        const fx=px-x0,fy=py-y0,x1=wrap?(x0+1)%W:Math.min(x0+1,W-1);
        const h00=elev[y0*W+x0],h10=elev[y0*W+x1],h01=elev[(y0+1)*W+x0],h11=elev[(y0+1)*W+x1];
        const gx=(h10-h00)*(1-fy)+(h11-h01)*fy,gy=(h01-h00)*(1-fx)+(h11-h10)*fx;
        dx=dx*inertia-gx*(1-inertia);dy=dy*inertia-gy*(1-inertia);const L=Math.hypot(dx,dy)||1;dx/=L;dy/=L;
        const hOld=h00*(1-fx)*(1-fy)+h10*fx*(1-fy)+h01*(1-fx)*fy+h11*fx*fy;
        px+=dx;py+=dy;if(py<1||py>=H-1)break;if(wrap)px=(px+W)%W;else if(px<0||px>=W-1)break;
        const nx0=Math.floor(px),ny0=Math.floor(py),nfx=px-nx0,nfy=py-ny0,nx1=wrap?(nx0+1)%W:Math.min(nx0+1,W-1);
        const n00=elev[ny0*W+nx0],n10=elev[ny0*W+nx1],n01=elev[(ny0+1)*W+nx0],n11=elev[(ny0+1)*W+nx1];
        const hNew=n00*(1-nfx)*(1-nfy)+n10*nfx*(1-nfy)+n01*(1-nfx)*nfy+n11*nfx*nfy,dh=hNew-hOld;
        const capac=Math.max(-dh,0.0005)*vel*water*cap;
        if(sed>capac||dh>0){const drop=dh>0?Math.min(dh,sed):(sed-capac)*0.25;sed-=drop;
          elev[y0*W+x0]+=drop*(1-fx)*(1-fy);elev[y0*W+x1]+=drop*fx*(1-fy);elev[(y0+1)*W+x0]+=drop*(1-fx)*fy;elev[(y0+1)*W+x1]+=drop*fx*fy;}
        else{const e2=Math.min((capac-sed)*er,-dh);sed+=e2;
          elev[y0*W+x0]-=e2*(1-fx)*(1-fy);elev[y0*W+x1]-=e2*fx*(1-fy);elev[(y0+1)*W+x0]-=e2*(1-fx)*fy;elev[(y0+1)*W+x1]-=e2*fx*fy;}
        vel=Math.sqrt(Math.max(0,vel*vel+dh*-0.49));water*=(1-evap);if(water<0.01)break;}}
    for(let i=0;i<N;i++)elev[i]=Math.max(0,Math.min(1,elev[i]));
  }

  /* LONE STRATOVOLCANOES: isolated steep cones rising abruptly from plains */
  const coneSites=[];
  {const nC=Math.round((cfg.k.volcanoes/100)*7);
   for(let v=0;v<nC;v++){let x=0,y=0,ok=false;
     for(let tries=0;tries<60&&!ok;tries++){
       x=(rng()*W)|0;y=((0.12+rng()*0.74)*H)|0;
       const i0=idx(x,y);
       if(cont[i0]<0)continue;                     // on a continental mass
       if(elev[i0]<0.40||elev[i0]>0.58)continue;   // lowlands and plains only
       let flat=true;
       for(const[dc,dr]of[[1,0],[-1,0],[0,1],[0,-1],[2,0],[-2,0]]){
         let cc=x+dc;if(cc<0||cc>=W){if(wrap)cc=(cc+W)%W;else continue;}
         const rr=y+dr;if(rr<1||rr>=H-1)continue;
         if(Math.abs(elev[idx(cc,rr)]-elev[i0])>0.03){flat=false;break;}}
       if(flat)ok=true;}
     if(!ok)continue;
     const hgt=0.17+rng()*0.13, rad=1.5+rng()*1.5;  // ≈2500–5000 m of relief over 2–3 hexes
     for(let dr=-6;dr<=6;dr++){const rr=y+dr;if(rr<1||rr>=H-1)continue;
       for(let dc=-6;dc<=6;dc++){let cc=x+dc;if(cc<0||cc>=W){if(wrap)cc=(cc+W)%W;else continue;}
         const d=Math.hypot(dc,dr)/rad;if(d>2.4)continue;
         const j=idx(cc,rr);elev[j]=Math.min(1,elev[j]+hgt*Math.exp(-d*d*1.35));}}
     coneSites.push(idx(x,y));}}

  const sorted=Float32Array.from(elev).sort();
  const SEA=sorted[Math.min(N-1,Math.max(0,Math.floor(targetOcean*N)))];
  const isOcean=new Uint8Array(N);for(let i=0;i<N;i++)isOcean[i]=elev[i]<SEA?1:0;
  const neigh=(c,r)=>{const t=ODDR[r&1],o=[];for(let kk=0;kk<6;kk++){let nc=c+t[kk][0],nr=r+t[kk][1];if(nr<0||nr>=H)continue;if(nc<0||nc>=W){if(wrap)nc=(nc+W)%W;else continue;}o.push(idx(nc,nr));}return o;};
  const elevToM=e=> e>=SEA ? (e-SEA)/(1-SEA)*maxAlt : -(SEA-e)/SEA*(-minAlt);

  /* OCEAN CURRENTS: warm (toward poles on west sides) / cold (toward equator).
     We build an anomaly field, then derive a flow direction per ocean cell. */
  const curAnom=new Float32Array(N), curVX=new Float32Array(N), curVY=new Float32Array(N);
  for(let i=0;i<N;i++)if(isOcean[i]){const c=i%W,r=(i/W)|0;
    const lat=(r/(H-1))*2-1;
    // gyre-like vector field: zonal + meridional swirl, warped per ocean basin
    const swirl=warpedSample(c+1500,r+1500,1.2,3);
    curVX[i]=Math.cos(lat*Math.PI)*0.8 + swirl*0.6;
    curVY[i]=-Math.sin(lat*Math.PI*1.0)*0.5 + warpedSample(c+220,r+990,1.0,3)*0.5;
    // warm if moving poleward (|vy| toward higher |lat|), cold if equatorward
    const polewardness = (lat>0? curVY[i] : -curVY[i]); // +y is toward south(=higher r)
    curAnom[i]=(swirl*4.5) + polewardness*-3.5*Math.sign(lat||1);
  }

  const distO=new Float32Array(N);distO.fill(1e9);const originA=new Float32Array(N);const cq=[];let cqh=0;
  for(let i=0;i<N;i++)if(isOcean[i]){distO[i]=0;originA[i]=curAnom[i];cq.push(i);}
  while(cqh<cq.length){const i=cq[cqh++],c=i%W,r=(i/W)|0,nd=distO[i]+1;
    for(const nb of neigh(c,r))if(nd<distO[nb]){distO[nb]=nd;originA[nb]=originA[i];cq.push(nb);}}
  const contScale=Math.max(6,W*0.055),continental=new Float32Array(N);
  for(let i=0;i<N;i++)continental[i]=isOcean[i]?0:1-Math.exp(-distO[i]/contScale);

  /* 5. CLIMATE — temperature */
  const tempC=new Float32Array(N),moist=new Float32Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);
    const latE=((r/(H-1))*2-1)+warpedSample(c+777,r+333,1.1,3)*0.42+warpedSample(c+55,r+912,3.0,2)*0.12;
    const lat=Math.min(1,Math.abs(latE));
    const m=Math.max(0,elevToM(elev[i]));
    let t=30 - lat*lat*44;
    t -= m/1000*6.5;
    // softened continental effect at higher lat (variant C) — avoids frozen-core continents
    const contEffect = lat<0.4 ? (0.42-lat) : (0.42-lat)*0.55;
    t += continental[i]*contEffect*17;
    t += isOcean[i]?curAnom[i]:originA[i]*(1-continental[i])*0.65;
    t += globalT;
    t += warpedSample(c+11,r+11,7,3)*4.2;
    t += warpedSample(c+311,r+711,17,2)*2.5;
    tempC[i]=t;}

  /* humidity — per-cell warped wind (no stripes) */
  for(let i=0;i<N;i++) moist[i] = isOcean[i] ? 1.0 : 0.0;
  for(let pass=0;pass<5;pass++){
    const po=pass*379.3;
    /* two sweeps per pass (→ then ←): so moisture propagates the full width of a
       continent for BOTH westerly and easterly wind bands within one pass.
       (the old single → sweep let easterly bands — tropics & polar — advance only
       1 cell per pass, leaving continent cores bone-dry) */
    for(let sweep=0;sweep<2;sweep++)
    for(let r=1;r<H-1;r++){const latA=Math.abs((r/(H-1))*2-1);
      for(let c0=0;c0<W;c0++){const c=sweep?W-1-c0:c0;const i=idx(c,r);if(isOcean[i]){moist[i]=1;continue;}
        const wLat=latA+warpedSample(c+po+401,r+po+99,1.4,3)*0.38+warpedSample(c+po+88,r+po+55,4.5,2)*0.14;
        const dir=wLat<0.28?-1:wLat<0.62?1:-1;
        const sc=wrap?((c-dir+W)%W):Math.max(0,Math.min(W-1,c-dir));
        const meridOff=warpedSample(c+po+701,r+po+303,2.2,2)>0?1:-1, rM=Math.max(0,Math.min(H-1,r+meridOff));
        const upW=(moist[idx(sc,r)]+moist[idx(c,rM)]*0.38)/1.38;
        const rise=Math.max(0,elev[i]-Math.max(elev[idx(sc,r)],elev[idx(c,rM)]));
        const conv=Math.max(0,warpedSample(c+po+150,r+po+777,6,3))*(0.18+Math.max(0,Math.min(28,tempC[i]))*0.004);
        let mm=(upW*0.952-rise*1.55+conv)*rainfall;mm=Math.max(0,Math.min(1,mm));
        if(mm>moist[i])moist[i]=mm;}}}
  const humBias=(k.humidity-50)/50;
  for(let i=0;i<N;i++)if(!isOcean[i]){const c=i%W,r=(i/W)|0;
    const province=warpedSample(c+970,r+1330,0.9,4)*0.85+warpedSample(c+213,r+876,4.0,3)*0.26+warpedSample(c+512,r+221,11.0,2)*0.15;
    let mm=moist[i]*(1-0.52*continental[i]); // softened interior drying (variant A)
    mm=mm*(0.76+0.46*(province*0.5+0.5));
    /* zonal precipitation belts: equatorial ITCZ stays wet, subtropics get a dry
       bias — keeps structure even when the global humidity slider is extreme */
    const latZ=Math.abs(((r/(H-1))*2-1)+warpedSample(c+777,r+333,1.1,3)*0.3);
    mm+=Math.exp(-Math.pow(latZ/0.13,2))*0.15;          // ITCZ rains
    mm-=Math.exp(-Math.pow((latZ-0.35)/0.14,2))*0.18;   // horse latitudes
    mm+=humBias*0.18;
    /* OROGRAPHIC RELIEF: highlands wring moisture even in dry climates — high
       ground stays a little wetter (snowmelt, fog, condensation), giving arid
       continents internal texture (mountain meadows, foothill belts) instead of
       one flat desert slab. Scaled down so it never re-wets whole lowlands. */
    const mtr=Math.max(0,elevToM(elev[i]));
    if(mtr>900)mm+=Math.min(0.22,(mtr-900)/4200)*(0.5+0.5*Math.max(0,province));
    mm+=Math.max(0,ridged(c+311,r+177,3.5,3)-0.55)*0.5; // scattered orographic catches
    const tt=tempC[i];
    if(tt<0){const capw=tt<=-22?0.08:0.08+(tt+22)/22*0.30;mm=Math.min(mm,capw);}
    moist[i]=Math.max(0,Math.min(1,mm));}
  {const tmp=moist.slice(),tt=tempC.slice();
    for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i])continue;
      let sm=tmp[i],stC=tt[i],n=1;for(const nb of neigh(c,r)){sm+=tmp[nb];stC+=tt[nb];n++;}
      moist[i]=sm/n;tempC[i]=stC/n;}}

  /* SEASONS: summer/winter amplitude */
  const tempMin=new Float32Array(N),tempMax=new Float32Array(N);
  for(let i=0;i<N;i++){const r=(i/W)|0;const lat=Math.abs((r/(H-1))*2-1);const meters=Math.max(0,elevToM(elev[i]));
    const amp=lat*lat*28*(0.5+continental[i]*0.85)+meters/520;
    tempMax[i]=tempC[i]+amp/2;tempMin[i]=tempC[i]-amp/2;}

  /* blurred humidity field used ONLY for biome decision (variant B) */
  const moistB=moist.slice();
  for(let pass=0;pass<3;pass++){const tmp=moistB.slice();
    for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i])continue;
      let sm=tmp[i]*2,n=2;for(const nb of neigh(c,r)){sm+=tmp[nb];n++;}moistB[i]=sm/n;}}

  /* 6. LAKES + RIVERS (continuous, Strahler order) */
  const filled=new Float32Array(N),vis=new Uint8Array(N),hv=[],hi=[];
  const hpush=(v,i)=>{hv.push(v);hi.push(i);let n=hv.length-1;while(n>0){const p=(n-1)>>1;if(hv[p]<=hv[n])break;[hv[p],hv[n]]=[hv[n],hv[p]];[hi[p],hi[n]]=[hi[n],hi[p]];n=p;}};
  const hpop=()=>{const v=hv[0],i=hi[0],l=hv.length-1;hv[0]=hv[l];hi[0]=hi[l];hv.pop();hi.pop();let n=0,L=hv.length;
    while(1){let s=n,a=2*n+1,b=2*n+2;if(a<L&&hv[a]<hv[s])s=a;if(b<L&&hv[b]<hv[s])s=b;if(s===n)break;[hv[s],hv[n]]=[hv[n],hv[s]];[hi[s],hi[n]]=[hi[n],hi[s]];n=s;}return[v,i];};
  const drainTo=new Int32Array(N).fill(-1);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i]||r===0||r===H-1){filled[i]=elev[i];vis[i]=1;hpush(elev[i],i);}}
  while(hv.length){const[e,i]=hpop();const c=i%W,r=(i/W)|0;for(const nb of neigh(c,r)){if(vis[nb])continue;
    const ne=Math.max(elev[nb],e);filled[nb]=ne;vis[nb]=1;drainTo[nb]=i;hpush(ne,nb);}}
  const isLake=new Uint8Array(N),lt=0.012*(1.4-lakeD);
  for(let i=0;i<N;i++)if(!isOcean[i]&&filled[i]-elev[i]>lt)isLake[i]=1;

  const flowto=new Int32Array(N).fill(-1);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i])continue;
    let best=-1,be=filled[i];for(const nb of neigh(c,r)){if(filled[nb]<be){be=filled[nb];best=nb;}}
    if(best<0)best=drainTo[i];flowto[i]=best;}

  const order=Array.from({length:N},(_,i)=>i).sort((a,b)=>filled[b]-filled[a]);
  const accum=new Float32Array(N);
  for(let i=0;i<N;i++)accum[i]=isOcean[i]?0:(0.15+moist[i]*1.1);
  for(const i of order){const t=flowto[i];if(t>=0&&!isOcean[t])accum[t]+=accum[i];}
  let maxA=1;for(let i=0;i<N;i++)if(accum[i]>maxA)maxA=accum[i];

  const isRiver=new Uint8Array(N),rt=maxA*(0.17-riverD*0.155)+6;
  for(let i=0;i<N;i++)if(!isOcean[i]&&!isLake[i]&&accum[i]>rt)isRiver[i]=1;
  for(let i=0;i<N;i++){if(!isRiver[i])continue;let j=flowto[i],guard=0;
    while(j>=0&&!isOcean[j]&&!isLake[j]&&guard++<8000){isRiver[j]=1;j=flowto[j];}}

  // Strahler stream order (descending pass over `order`, high→low)
  const riverOrder=new Uint8Array(N);
  for(const i of order){if(!isRiver[i])continue;
    if(riverOrder[i]===0)riverOrder[i]=1;
    const t=flowto[i];
    if(t>=0&&isRiver[t]){const o=riverOrder[i];
      if(riverOrder[t]===0)riverOrder[t]=o;
      else if(riverOrder[t]===o)riverOrder[t]=Math.min(7,o+1);
      else riverOrder[t]=Math.max(riverOrder[t],o);}}

  /* RIVER DELTAS: big rivers fork into distributaries near the mouth.
     Frequency and branching scale with the river-density constant. */
  const deltaForks=[];
  {const mouths=[];
   for(let i=0;i<N;i++)if(isRiver[i]&&flowto[i]>=0&&isOcean[flowto[i]]&&(riverOrder[i]>=2||accum[i]>maxA*0.08))mouths.push(i);
   mouths.sort((a,b)=>accum[b]-accum[a]);
   const want=Math.round(1+riverD*9), takenPts=[];let made=0;
   for(const m of mouths){
     if(made>=want)break;
     const mc=m%W,mr=(m/W)|0;let near=false;
     for(const p of takenPts){const dx=wdx(mc,p[0]),dy=mr-p[1];if(dx*dx+dy*dy<110){near=true;break;}}
     if(near)continue;
     if(rng()>0.30+riverD*0.65)continue;
     // walk a few cells upstream to find the fork point
     let f=m;const back=2+(rng()*3|0);
     for(let s=0;s<back;s++){let best=-1,ba=-1;const fc=f%W,fr=(f/W)|0;
       for(const nb of neigh(fc,fr))if(isRiver[nb]&&flowto[nb]===f&&accum[nb]>ba){ba=accum[nb];best=nb;}
       if(best<0)break;f=best;}
     const nCh=1+Math.min(2,(rng()*(0.8+riverD*2.4))|0);
     const ord=Math.max(2,riverOrder[m]);let carved=false;
     for(let ch=0;ch<nCh;ch++){
       const path=[];let cur=f,guard=0,reached=false;
       while(guard++<9){
         const cc=cur%W,cr=(cur/W)|0;let best=-1,bs=1e9,sea=-1;
         for(const nb of neigh(cc,cr)){
           if(isOcean[nb]){sea=nb;continue;}
           if(isRiver[nb]||isLake[nb]||path.indexOf(nb)>=0)continue;
           if(elev[nb]>elev[f]+0.012)continue;
           const sc2=elev[nb]+rng()*0.006;
           if(sc2<bs){bs=sc2;best=nb;}}
         if(sea>=0&&(best<0||(path.length>=2&&rng()<0.6))){path.push(sea);reached=true;break;}
         if(best<0)break;
         path.push(best);cur=best;}
       if(!reached||path.length<2)continue;
       deltaForks.push([f,path[0]]);
       for(let s=0;s<path.length-1;s++){const a=path[s];if(isOcean[a])break;
         isRiver[a]=1;riverOrder[a]=Math.max(riverOrder[a],ord);flowto[a]=path[s+1];}
       carved=true;}
     if(carved){made++;takenPts.push([mc,mr]);}
   }}

  /* 7. BIOMES (softened cold-desert thresholds, uses blurred moistB) */
  const biome=new Uint8Array(N);
  function oceanBiome(e,t){const d=-elevToM(e);
    if(t<-1.7)return 0;
    if(d<70){if(t>=21&&t<33)return 1;if(t<=12)return 2;return 3;}
    if(d<200)return 4; if(d<1000)return 5; if(d<3000)return 6; if(d<6000)return 7; return 8;}
  function landBiome(t,m,el,lat){
    const meters=Math.max(0,elevToM(el));let P=Math.pow(m,1.15)*3000+40;
    /* tropical wet/dry seasonality (ITCZ migration): in the 10–40° band vegetation
       sees a dry season — effective P drops, carving a proper savanna belt */
    if(t>=19){const sez=Math.exp(-Math.pow((Math.abs(lat)-0.27)/0.16,2));P*=1-0.38*sez;}
    /* evapotranspiration: above ~27°C plants need progressively more rain;
       past ~48°C mean annual nothing survives — scorched waste */
    P=Math.max(0,P-Math.max(0,t-27)*34);
    if(t>44)return 34;
    const snow=4900-Math.abs(lat)*3600;
    if(meters>snow&&t<3)return 11;
    if(meters>snow-650&&t<6)return 16;
    if(meters>2900&&t>0&&t<8)return 15;
    if(meters>1500&&meters<2900&&t>=12&&t<22&&P>1700)return 37; // tropical cloud forest
    if(t<-13)return P>230?11:P<100?12:13;   // ice sheets only where it snows enough
    if(t<-7)return P<110?12:13;
    if(t<0) return P<110?18:(t>-2.5&&P>340?35:14);              // forest-tundra strip
    if(t<7) return P<110?18:P<380?19:(t<1.5?35:17);
    if(t<15)return P<115?18:P<380?19:P<560?36:P<1100?20:21;     // forest-steppe band
    if(t<22)return P<150?23:P<420?22:P<1050?20:21;
    if(P<150)return 23; if(P<700)return 24; if(P<1000)return 25; if(P<1500)return 26; if(P<2300)return 27; return 28;
  }
  for(let i=0;i<N;i++){
    if(isOcean[i]){biome[i]=oceanBiome(elev[i],tempC[i]);continue;}
    if(isLake[i]){const lc=i%W,lr=(i/W)|0;biome[i]=(moistB[i]<0.17&&tempC[i]>6&&warpedSample(lc+1444,lr+888,5,3)>-0.2)?30:9;continue;}
    const c=i%W,r=(i/W)|0,lat=(r/(H-1))*2-1;
    let b=landBiome(tempC[i],moistB[i],elev[i],lat);
    const meters=elevToM(elev[i]),t=tempC[i];
    const nbs=neigh(c,r);
    let sl=0,lakeN=false,rivN=false,oceanN=false;
    for(const nb of nbs){sl+=Math.abs(elev[nb]-elev[i]);if(isLake[nb])lakeN=true;if(isRiver[nb])rivN=true;if(isOcean[nb])oceanN=true;}
    sl/=nbs.length;
    const dep=filled[i]-elev[i];                    // depth below spill level
    const bog=warpedSample(c+1444,r+888,5,3);       // patchiness mask
    /* WETLANDS: driven by poor drainage (depressions, flat floodplains), not by
       raw humidity — and gated by noise so they form patches, never solid rings
       around every shoreline. Cold-climate wetlands become peat bogs. */
    if(t>-1&&meters<420&&b!==11&&b!==16&&b!==15&&b!==34){
      const wet=moistB[i];
      if((dep>0.0010&&wet>0.34&&bog>-0.08)                                  // waterlogged basins
       ||(sl<0.011&&wet>0.47&&accum[i]>rt*0.20&&bog>0.16)                   // floodplain marshes
       ||((lakeN||rivN)&&sl<0.009&&wet>0.52&&bog>0.40)) b=(t<8.5?38:10);    // peat / marsh
    }
    /* SALT FLATS: undrained basins in arid climates */
    if(t>0&&moistB[i]<0.30&&b!==38&&b!==10){
      if((dep>0.0008&&bog>0.05)||(lakeN&&moistB[i]<0.22&&bog>0.25)) b=30;
    }
    if(((b>=24&&b<=29)||b===10)&&t>22&&meters<60&&oceanN)b=29; // mangroves
    /* HOT DESERT TEXTURE: dune seas (ergs) vs rocky plateaus (hamada) */
    if(b===23){const dune=warpedSample(c+2222,r+331,2.6,3);
      if(sl<0.012&&dune>0.34)b=31; else if(meters>1150||sl>0.05||dune<-0.55)b=32;}
    /* OASES: desert shores of lakes */
    if((b===23||b===31||b===32||b===30||b===18)&&lakeN&&t>4&&bog>0.05)b=33;
    /* RIVER CORRIDORS: rivers carve green ribbons through deserts (Nile-style),
       so an arid continent is never a single featureless desert slab. Any river
       turns the immediate cell to floodplain; large rivers green their banks too. */
    if(b===23||b===18||b===31||b===32){
      let onRiv=isRiver[i],bigNb=isRiver[i]&&riverOrder[i]>=2;
      if(!bigNb)for(const nb of nbs)if(isRiver[nb]&&riverOrder[nb]>=2){bigNb=true;break;}
      if(onRiv||bigNb)b=(b===18)?19:(t>22?24:22);
      else for(const nb of nbs)if(isRiver[nb]){b=(b===18)?19:23===b||b===31||b===32?33:b;break;} // small river → oasis strip
    }
    /* HEATHLANDS: cool, windswept oceanic margins on poor soils */
    if((b===20||b===17||b===36)&&t>=4&&t<13&&continental[i]<0.25&&moistB[i]>0.18&&moistB[i]<0.42&&bog<-0.18)b=39;
    biome[i]=b;
  }

  /* 8. REGIONS + NAMING */
  const namer=makeNamer(rng);
  const landReg=new Int32Array(N).fill(-1), waterReg=new Int32Array(N).fill(-1), rangeReg=new Int32Array(N).fill(-1), riverReg=new Int32Array(N).fill(-1);
  const features=[];
  function flood(pred){
    const seen=new Uint8Array(N),comps=[];
    for(let s=0;s<N;s++){if(seen[s]||!pred(s))continue;
      const st=[s];seen[s]=1;const cells=[];let sx=0,sy=0;
      while(st.length){const i=st.pop();cells.push(i);const c=i%W,r=(i/W)|0;sx+=c+(r&1?0.5:0);sy+=r;
        for(const nb of neigh(c,r))if(!seen[nb]&&pred(nb)){seen[nb]=1;st.push(nb);}}
      comps.push({cells,cx:sx/cells.length,cy:sy/cells.length,area:cells.length});}
    return comps;
  }
  const oceanComps=flood(s=>isOcean[s]===1).sort((a,b)=>b.area-a.area);
  oceanComps.forEach((cp,ci)=>{let type;
    if(cp.area>N*0.07)type='ocean'; else if(cp.area>N*0.008)type='sea'; else if(cp.area>N*0.0025)type='bay'; else return;
    const id=features.length;features.push({type,name:namer(ci%3),cx:cp.cx,cy:cp.cy,area:cp.area,id});
    for(const i of cp.cells)waterReg[i]=id;});
  flood(s=>isLake[s]===1).forEach(cp=>{if(cp.area<6)return;const type=cp.area>N*0.004?'inlandsea':'lake';
    const id=features.length;features.push({type,name:namer(),cx:cp.cx,cy:cp.cy,area:cp.area,id});for(const i of cp.cells)waterReg[i]=id;});
  const landComps=flood(s=>isOcean[s]===0&&isLake[s]===0).sort((a,b)=>b.area-a.area);
  const smallIslands=[];
  landComps.forEach((cp,ci)=>{let type;
    if(cp.area>N*0.04)type='continent'; else if(cp.area>N*0.004)type='bigisland'; else if(cp.area>N*0.0007)type='island';
    else { smallIslands.push(cp); return; }
    const id=features.length;features.push({type,name:namer(ci%3),cx:cp.cx,cy:cp.cy,area:cp.area,id});for(const i of cp.cells)landReg[i]=id;});
  const used=new Uint8Array(smallIslands.length);
  for(let a=0;a<smallIslands.length;a++){if(used[a])continue;const cluster=[a];used[a]=1;
    for(let b=a+1;b<smallIslands.length;b++){if(used[b])continue;
      let near=false;for(const m of cluster){const dx=wdx(smallIslands[m].cx,smallIslands[b].cx),dy=smallIslands[m].cy-smallIslands[b].cy;if(dx*dx+dy*dy<(W*0.09)**2){near=true;break;}}
      if(near){cluster.push(b);used[b]=1;}}
    if(cluster.length>=3){let sx=0,sy=0,ar=0;const id=features.length;
      for(const m of cluster){sx+=smallIslands[m].cx;sy+=smallIslands[m].cy;ar+=smallIslands[m].area;for(const i of smallIslands[m].cells)landReg[i]=id;}
      features.push({type:'archipelago',name:namer(),cx:sx/cluster.length,cy:sy/cluster.length,area:ar,id});}
  }
  flood(s=>!isOcean[s]&&elevToM(elev[s])>2200).filter(cp=>cp.area>Math.max(8,N*0.0009)).sort((a,b)=>b.area-a.area).slice(0,12).forEach(cp=>{
    const id=features.length;features.push({type:'range',name:namer(),cx:cp.cx,cy:cp.cy,area:cp.area,id});for(const i of cp.cells)rangeReg[i]=id;});
  const sources=[];for(let i=0;i<N;i++)if(isRiver[i])sources.push(i);
  sources.sort((a,b)=>accum[b]-accum[a]);
  let named=0;const visR=new Uint8Array(N);const riverLabelPts=[];const rmd=Math.max(8,W*0.07);
  for(const s of sources){if(named>=Math.min(16,Math.round(7+riverD*12)))break;if(visR[s])continue;
    let i=s,cells=[],guard=0;while(i>=0&&!isOcean[i]&&isRiver[i]&&!visR[i]&&guard++<4000){visR[i]=1;cells.push(i);i=flowto[i];}
    if(cells.length<Math.max(4,W*0.022))continue; // lower min length
    const mid=cells[(cells.length/2)|0],mc=mid%W,mr=(mid/W)|0;
    let clash=false;for(const p of riverLabelPts){const dx=wdx(mc,p.x),dy=mr-p.y;if(dx*dx+dy*dy<rmd*rmd){clash=true;break;}}
    const id=features.length;
    if(!clash){riverLabelPts.push({x:mc,y:mr});features.push({type:'river',name:namer(),cx:mc,cy:mr,area:cells.length,id});named++;}
    else features.push({type:'river',name:namer(),cx:mc,cy:mr,area:cells.length,id,nolabel:1});
    for(const cc of cells)riverReg[cc]=id;}

  const peaks=[];
  if(cfg.k.peaks>0){const cand=[];
    for(let r=1;r<H-1;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i])continue;let mx=true;for(const nb of neigh(c,r))if(elev[nb]>elev[i]){mx=false;break;}if(mx)cand.push(i);}
    cand.sort((a,b)=>elev[b]-elev[a]);const md=Math.max(6,W*0.04);const pn=makeNamer(rng);
    for(const i of cand){if(peaks.length>=cfg.k.peaks)break;const c=i%W,r=(i/W)|0;let ok=true;
      for(const p of peaks){const dx=wdx(c,p.i%W),dy=r-((p.i/W)|0);if(dx*dx+dy*dy<md*md){ok=false;break;}}
      if(ok)peaks.push({i,name:'г. '+pn(),m:Math.round(elevToM(elev[i]))});}}

  const volcanoes=[];
  const volcN=Math.round((cfg.k.volcanoes/100)*32);
  if(volcN>0){const cand=[];
    for(let r=1;r<H-1;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i])continue;
      const m=elevToM(elev[i]);if(m<700)continue;let loc=true;for(const nb of neigh(c,r))if(elev[nb]>elev[i]){loc=false;break;}
      const conv=stress[i];const score=(loc?2:0)+(conv>0.4?2.4:0)+(m/maxAlt)*2;if(score>1.3)cand.push({i,score,conv});}
    cand.sort((a,b)=>b.score-a.score);
    const md=Math.max(4,W*0.022),vn=makeNamer(rng),act=cfg.k.volcanoes/100;
    for(const ci of coneSites){if(volcanoes.length>=volcN)break;
      const c=ci%W,r=(ci/W)|0;let ok=true;
      for(const v of volcanoes){const dx=wdx(c,v.i%W),dy=r-((v.i/W)|0);if(dx*dx+dy*dy<md*md){ok=false;break;}}
      if(!ok)continue;const roll=rng();
      const status=roll<0.45+act*0.35?'активный':roll<0.78?'спящий':'потухший';
      volcanoes.push({i:ci,name:'влк. '+vn(),status,m:Math.round(elevToM(elev[ci])),lone:1});}
    for(const cc of cand){if(volcanoes.length>=volcN)break;const c=cc.i%W,r=(cc.i/W)|0;let ok=true;
      for(const v of volcanoes){const dx=wdx(c,v.i%W),dy=r-((v.i/W)|0);if(dx*dx+dy*dy<md*md){ok=false;break;}}
      if(!ok)continue;const roll=rng();let status;
      if(cc.conv>0.55 && roll<0.45+act*0.4)status='активный';else if(roll<0.4+act*0.25)status='спящий';else status='потухший';
      volcanoes.push({i:cc.i,name:'влк. '+vn(),status,m:Math.round(elevToM(elev[cc.i]))});}}

  const distV=new Float32Array(N);distV.fill(99);const volcStatusAt=new Int8Array(N).fill(-1);
  if(volcanoes.length){const vq=[];let vqh=0;for(const v of volcanoes){distV[v.i]=0;vq.push(v.i);volcStatusAt[v.i]=v.status==='активный'?2:v.status==='спящий'?1:0;}
    while(vqh<vq.length){const i=vq[vqh++],c=i%W,r=(i/W)|0,nd=distV[i]+1;if(nd>13)continue;
      for(const nb of neigh(c,r))if(nd<distV[nb]){distV[nb]=nd;volcStatusAt[nb]=volcStatusAt[i];vq.push(nb);}}}

  /* SOIL FERTILITY (reworked, agronomic) */
  const FERTB={10:0.72,11:0.01,12:0.04,13:0.06,14:0.12,15:0.18,16:0.02,17:0.22,18:0.07,19:0.95,20:0.72,21:0.58,22:0.48,23:0.04,24:0.52,25:0.58,26:0.62,27:0.55,28:0.42,29:0.58,30:0.03,31:0.01,32:0.02,33:0.95,34:0.0,35:0.30,36:0.92,37:0.50,38:0.30,39:0.35};
  const fertility=new Float32Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);
    if(isOcean[i]||isLake[i]){fertility[i]=0;continue;}
    const b=biome[i];let f=FERTB[b]!=null?FERTB[b]:0.0;
    const t=tempC[i],m=moist[i],meters=Math.max(0,elevToM(elev[i]));
    const isTropical=(b>=24&&b<=29)||b===33;
    if(!isTropical)f*=0.45+0.55*Math.exp(-Math.pow((t-14)/14,2));
    const mOpt=(b===19||b===20||b===36)?0.55:(b===23||b===18||(b>=30&&b<=33))?0.15:0.62;
    f*=0.5+0.5*Math.exp(-Math.pow((m-mOpt)/0.34,2));
    let sl=0;for(const nb of neigh(c,r))sl+=Math.abs(elev[nb]-elev[i]);sl/=6;
    f*=Math.max(0.3,1-sl*14);
    f*=Math.max(0.25,1-meters/5000);
    if(sl<0.015)for(const nb of neigh(c,r))if(isRiver[nb]){f=Math.min(1,f+0.20);break;}
    if(distV[i]<11)f=Math.min(1,f+(1-distV[i]/11)*0.40);
    fertility[i]=Math.max(0,Math.min(1,f));}

  /* GROUNDWATER: high where land is low, moist, and near rivers/lakes */
  const groundwater=new Float32Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i]){groundwater[i]=1;continue;}
    const meters=Math.max(0,elevToM(elev[i]));
    let g=moist[i]*0.5+(1-Math.min(1,meters/2500))*0.3;
    for(const nb of neigh(c,r)){if(isRiver[nb]||isLake[nb])g+=0.25;}
    if(filled[i]-elev[i]>0)g+=0.2;
    groundwater[i]=Math.max(0,Math.min(1,g));}

  /* COAST TYPE: 0 none,1 cliff,2 beach,3 delta,4 fjord */
  const coastType=new Uint8Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);if(isOcean[i]||isLake[i])continue;
    let oceanNb=false,shallow=false;for(const nb of neigh(c,r)){if(isOcean[nb]){oceanNb=true;if(-elevToM(elev[nb])<200)shallow=true;}}
    if(!oceanNb)continue;
    const meters=elevToM(elev[i]);let sl=0;for(const nb of neigh(c,r))sl+=Math.abs(elev[nb]-elev[i]);sl/=6;
    let riverMouth=false;for(const nb of neigh(c,r))if(isRiver[nb])riverMouth=true;
    if(isRiver[i]||riverMouth)coastType[i]=3;          // delta
    else if(meters>600&&sl>0.05)coastType[i]=4;        // fjord (steep mountainous coast)
    else if(sl>0.045)coastType[i]=1;                   // cliff
    else coastType[i]=2;}                              // beach

  /* MAGIC FIELD: seeded nodes, each good or evil; field = sum of falloffs.
     mag in [-1..+1] signed (sign = alignment), magAbs = |concentration|. */
  const magic=new Float32Array(N);   // -1 evil .. 0 .. +1 good (signed concentration)
  const magNodes=[];
  if(magicAmt>0){
    const nNodes=Math.round(3+magicAmt*22);
    for(let n=0;n<nNodes;n++){
      const x=rng()*W,y=rng()*H,rad=(0.04+rng()*0.12)*H*(0.6+magicAmt*0.8);
      // alignment: biased by global slider, plus per-node randomness
      const a=alignBias*0.6 + (rng()*2-1)*0.8;
      const sign=a>=0?1:-1, strength=(0.4+rng()*0.6);
      magNodes.push({x,y,rad,sign,strength});
    }
    for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);let v=0;
      for(const nd of magNodes){const dx=wdx(c,nd.x),dy=r-nd.y;const d=Math.sqrt(dx*dx+dy*dy)/nd.rad;
        if(d<1.6)v+=nd.sign*nd.strength*Math.exp(-d*d*1.4);}
      // baseline ambient field scaled by magicAmt + a little noise (ослаблено:
      // большая часть карты должна быть нейтральной, экстремумы — редкость)
      v += (warpedSample(c+333,r+1212,2.0,3))*magicAmt*0.20;
      v += alignBias*magicAmt*0.12;
      // нелинейное сжатие к нулю: высокие |magic| остаются только в ядрах узлов,
      // максимумы/минимумы (Божественный/Адский) становятся редкостью
      let mv=v*magicAmt;
      mv=Math.sign(mv)*Math.pow(Math.min(1,Math.abs(mv)),1.9);
      magic[i]=Math.max(-1,Math.min(1,mv));}
  }

  /* SETTLEMENT SUITABILITY (yellow map): fertility, water, coast, terrain, climate */
  const settle=new Float32Array(N);
  for(let r=0;r<H;r++)for(let c=0;c<W;c++){const i=idx(c,r);
    if(isOcean[i]||isLake[i]){settle[i]=0;continue;}
    const meters=Math.max(0,elevToM(elev[i])),t=tempC[i];
    let s=fertility[i]*0.40;
    let sl=0;for(const nb of neigh(c,r))sl+=Math.abs(elev[nb]-elev[i]);sl/=6;
    s+=Math.max(0,1-sl*16)*0.12;                        // flat ground
    let river=false,lakeN=false,oceanN=false;for(const nb of neigh(c,r)){if(isRiver[nb])river=true;if(isLake[nb])lakeN=true;if(isOcean[nb])oceanN=true;}
    if(river)s+=0.18; if(lakeN)s+=0.06; if(oceanN)s+=0.14; // fresh water & harbours
    s+=groundwater[i]*0.08;
    s*=0.45+0.55*Math.exp(-Math.pow((t-16)/16,2));       // temperate optimum
    s*=Math.max(0.25,1-meters/4000);                     // altitude
    if(distV[i]<3&&volcStatusAt[i]===2)s*=0.6;           // active volcano nearby = risky
    s*=(1-0.25*Math.max(0,-magic[i]));                   // evil magic deters settlement
    s+=Math.max(0,magic[i])*0.05;                        // good magic mild bonus
    settle[i]=Math.max(0,Math.min(1,s));}

  let land=0;for(let i=0;i<N;i++)if(!isOcean[i])land++;
  return {W,H,wrap,SEA,elev,filled,tempC,tempMin,tempMax,moist,biome,plateOf,isOcean,isLake,isRiver,riverOrder,accum,flowto,stress,
    peaks,volcanoes,features,landReg,waterReg,rangeReg,riverReg,fertility,distV,volcStatusAt,continental,
    curAnom,curVX,curVY,groundwater,coastType,magic,settle,magNodes,deltaForks,
    ms:Math.round((typeof performance!=='undefined'?performance.now():Date.now())-t0),landFrac:land/N,cfg,seeds};
}

if(typeof self!=='undefined' && typeof window==='undefined'){
  self.onmessage=function(ev){ self.postMessage(generateWorld(ev.data)); };
}
return generateWorld;
};

const generateWorld = WORLDGEN_SRC();
let worker=null;
try{const blob=new Blob(['('+WORLDGEN_SRC.toString()+')();'],{type:'application/javascript'});worker=new Worker(URL.createObjectURL(blob));}catch(e){worker=null;}

const ODDR_R=[[[+1,0],[0,-1],[-1,-1],[-1,0],[-1,+1],[0,+1]],[[+1,0],[+1,-1],[0,-1],[-1,0],[0,+1],[+1,+1]]];
function rehydrate(w){
  const W=w.W,H=w.H,wrap=w.wrap,SEA=w.SEA,minAlt=w.cfg.minAlt,maxAlt=w.cfg.maxAlt;
  w.idx=(c,r)=>r*W+c;
  w.elevToM=e=> e>=SEA ? (e-SEA)/(1-SEA)*maxAlt : -(SEA-e)/SEA*(-minAlt);
  w.neigh=(c,r)=>{const t=ODDR_R[r&1],o=[];for(let kk=0;kk<6;kk++){let nc=c+t[kk][0],nr=r+t[kk][1];if(nr<0||nr>=H)continue;if(nc<0||nc>=W){if(wrap)nc=(nc+W)%W;else continue;}o.push(nr*W+nc);}return o;};
  return w;
}
/* ===== BIOME catalog (verbatim 1025-1041) ===== */
const BIOME=[
 {n:'Морской лёд',c:'#d6e1e6',g:'Океан'},{n:'Коралловый риф',c:'#34b8a4',g:'Океан'},{n:'Ламинариевый лес',c:'#1d6f68',g:'Океан'},
 {n:'Прибрежное мелководье',c:'#2f86a0',g:'Океан'},{n:'Континентальный шельф',c:'#236c8c',g:'Океан'},{n:'Сумеречная зона',c:'#184a6a',g:'Океан'},
 {n:'Батиаль',c:'#123a55',g:'Океан'},{n:'Абиссаль',c:'#0d2a42',g:'Океан'},{n:'Ультраабиссаль',c:'#081d30',g:'Океан'},
 {n:'Озеро',c:'#2f6f8f',g:'Воды суши'},{n:'Болото и марши',c:'#5d7d56',g:'Воды суши'},
 {n:'Ледник и снега',c:'#f1f5f7',g:'Холодные'},{n:'Полярная пустыня',c:'#cbc9c0',g:'Холодные'},{n:'Арктическая тундра',c:'#aab9ad',g:'Холодные'},
 {n:'Тундра',c:'#93a78f',g:'Холодные'},{n:'Альпийские луга',c:'#8aa06f',g:'Горные'},{n:'Голые скалы',c:'#8b8478',g:'Горные'},
 {n:'Тайга',c:'#355d44',g:'Бореальные'},{n:'Холодная пустыня',c:'#b8b08a',g:'Засушливые'},{n:'Степь',c:'#bcbd6a',g:'Травяные'},
 {n:'Широколиственный лес',c:'#4e8a44',g:'Умеренные'},{n:'Умеренный дождевой лес',c:'#2c6a45',g:'Умеренные'},{n:'Маквис (средиземном.)',c:'#9aa64f',g:'Умеренные'},
 {n:'Жаркая пустыня',c:'#ddca7d',g:'Засушливые'},{n:'Саванна',c:'#c6a63f',g:'Тропические'},{n:'Тропические луга',c:'#b6bf57',g:'Травяные'},
 {n:'Муссонный лес',c:'#6fa238',g:'Тропические'},{n:'Тропический сезонный лес',c:'#4a9a36',g:'Тропические'},{n:'Тропический дождевой лес',c:'#1f7a32',g:'Тропические'},
 {n:'Мангры',c:'#3f7048',g:'Тропические'},
 {n:'Солончак',c:'#dcd6bf',g:'Засушливые'},{n:'Дюнный эрг',c:'#eed286',g:'Засушливые'},{n:'Каменистая хамада',c:'#bd9c6e',g:'Засушливые'},
 {n:'Оазис',c:'#46ad60',g:'Засушливые'},{n:'Выжженная пустошь',c:'#a8693f',g:'Засушливые'},
 {n:'Лесотундра',c:'#7e9b80',g:'Холодные'},{n:'Лесостепь',c:'#a6ba5c',g:'Травяные'},
 {n:'Облачный лес',c:'#43997a',g:'Горные'},{n:'Торфяник',c:'#75814e',g:'Воды суши'},{n:'Верещатник',c:'#99a06a',g:'Умеренные'}
];
/* ===== .world exporter (verbatim 1552-1604) ===== */
const WDT_U8=0,WDT_I16=1,WDT_I32=2,WDT_F32=3;
const VOLC_STATUS_EN={'активный':'active','спящий':'dormant','потухший':'extinct'};
function seedToU64(seedStr){let s=String(seedStr),h=1779033703^s.length;
  for(let i=0;i<s.length;i++){h=Math.imul(h^s.charCodeAt(i),3432918353);h=(h<<13)|(h>>>19);}
  const step=()=>{h=Math.imul(h^h>>>16,2246822507);h=Math.imul(h^h>>>13,3266489909);return(h^=h>>>16)>>>0;};
  const lo=step(),hi=step();return (BigInt(hi)<<32n)|BigInt(lo);}
function wDtypeSize(dt){return dt===WDT_U8?1:dt===WDT_I16?2:4;}
function wLayerToBytes(dt,arr){const N=arr.length,sz=wDtypeSize(dt),buf=new ArrayBuffer(N*sz),dv=new DataView(buf);
  for(let i=0;i<N;i++){if(dt===WDT_U8)dv.setUint8(i,arr[i]&0xff);
    else if(dt===WDT_I16)dv.setInt16(i*2,arr[i]|0,true);
    else if(dt===WDT_I32)dv.setInt32(i*4,arr[i]|0,true);
    else dv.setFloat32(i*4,arr[i],true);}return new Uint8Array(buf);}
function wDenseLayers(w){const N=w.W*w.H,flags=new Uint8Array(N);
  for(let r=0;r<w.H;r++)for(let c=0;c<w.W;c++){const i=w.idx(c,r);let f=0;
    if(w.isOcean[i])f|=1;if(w.isLake[i])f|=2;if(w.isRiver[i])f|=4;
    if(!w.isOcean[i])for(const nb of w.neigh(c,r))if(w.isOcean[nb]){f|=8;break;}
    flags[i]=f;}
  const distV=new Uint8Array(N);for(let i=0;i<N;i++)distV[i]=Math.min(99,Math.round(w.distV[i]));
  const plate=new Int16Array(N);for(let i=0;i<N;i++)plate[i]=w.plateOf[i];
  return [[0,WDT_F32,w.elev],[1,WDT_F32,w.tempC],[2,WDT_F32,w.moist],[3,WDT_U8,w.biome],
    [4,WDT_U8,flags],[5,WDT_F32,w.fertility],[6,WDT_I16,plate],[7,WDT_F32,w.stress],
    [8,WDT_U8,distV],[9,WDT_I32,w.flowto],[10,WDT_F32,w.accum]];}
function wBuildJsonTail(w,opts){const tail={
    seeds:{master:String(w.cfg.seed)},
    biomeNames:BIOME.map(b=>b.n),
    features:(w.features||[]).map(f=>({id:f.id,type:f.type,name:f.name,cx:Math.round(f.cx),cy:Math.round(f.cy),area:f.area})),
    peaks:(w.peaks||[]).map(p=>({i:p.i,name:p.name,m:(p.m!=null?p.m:Math.round(w.elevToM(w.elev[p.i])))})),
    volcanoes:(w.volcanoes||[]).map(v=>({i:v.i,name:v.name,status:VOLC_STATUS_EN[v.status]||v.status,m:(v.m!=null?v.m:Math.round(w.elevToM(w.elev[v.i])))})),
    minerals:{}};
  if(opts&&opts.exportMinerals&&typeof mineralsAt==='function'){
    for(let i=0;i<w.W*w.H;i++){if(w.isOcean[i])continue;
      const m=mineralsAt(w,i).filter(x=>x.n!=='Обычные породы и грунт'&&x.lv);
      if(m.length)tail.minerals[i]=m.map(x=>[x.n,x.lv]);}}
  return tail;}
function exportWorldBin(w,opts){opts=opts||{};
  const layers=wDenseLayers(w);
  if(opts.exportRegions)layers.push([20,WDT_I32,w.landReg],[21,WDT_I32,w.waterReg],[22,WDT_I32,w.rangeReg],[23,WDT_I32,w.riverReg]);
  const layerBytes=layers.map(L=>({id:L[0],dt:L[1],bytes:wLayerToBytes(L[1],L[2])}));
  const jsonBytes=new TextEncoder().encode(JSON.stringify(wBuildJsonTail(w,opts)));
  const HEADER=64;let layersSize=0;for(const L of layerBytes)layersSize+=8+L.bytes.length;
  const total=HEADER+layersSize+jsonBytes.length,jsonOffset=HEADER+layersSize;
  const out=new Uint8Array(total),dv=new DataView(out.buffer);
  dv.setUint8(0,0x57);dv.setUint8(1,0x52);dv.setUint8(2,0x4C);dv.setUint8(3,0x44); // "WRLD"
  dv.setUint16(4,1,true);dv.setUint16(6,w.wrap?1:0,true);
  dv.setUint32(8,w.W,true);dv.setUint32(12,w.H,true);
  dv.setBigUint64(16,seedToU64(w.cfg.seed),true);
  dv.setUint32(24,layerBytes.length,true);
  dv.setFloat32(28,w.SEA,true);dv.setFloat32(32,w.cfg.minAlt,true);dv.setFloat32(36,w.cfg.maxAlt,true);
  dv.setUint32(40,jsonOffset,true);dv.setUint32(44,jsonBytes.length,true);
  let off=HEADER;
  for(const L of layerBytes){dv.setUint8(off,L.id);dv.setUint8(off+1,L.dt);dv.setUint8(off+2,0);dv.setUint8(off+3,0);
    dv.setUint32(off+4,L.bytes.length,true);off+=8;out.set(L.bytes,off);off+=L.bytes.length;}
  out.set(jsonBytes,jsonOffset);return out;}
/* ===== headless main ===== */
const fs = require('fs');
const a = process.argv.slice(2);
const seed = a[0] || 'aurora-7';
const size = a[1] || 'large';
const out  = a[2] || ('world_' + seed + '.world');
const cfg = { seed:String(seed), size, wrap:true, continents:4, minAlt:-11000, maxAlt:8849, worldAge:0,
  k:{seaLevel:50,coastline:55,oceanDepth:50,tectonics:50,mountains:60,volcanism:40,erosion:45,
     peaks:10,volcanoes:35,islands:45,archipelago:50,coastIslets:45,temperature:0,humidity:50,
     rivers:50,lakes:50,magic:35,alignment:50} };
let w = generateWorld(cfg); w = rehydrate(w);
const bytes = exportWorldBin(w, {});
fs.writeFileSync(out, Buffer.from(bytes.buffer, bytes.byteOffset, bytes.byteLength));
console.error('genworld: wrote ' + out + '  ' + w.W + 'x' + w.H +
  '  land ' + (w.landFrac*100).toFixed(0) + '%  features ' + w.features.length +
  '  volcanoes ' + w.volcanoes.length);
