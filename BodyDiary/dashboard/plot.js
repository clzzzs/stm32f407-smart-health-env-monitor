'use strict';
// Scale along elapsed seconds, preserving holes and each original sample.
function extent(values,def) {
  const low=Math.min(...values),high=Math.max(...values);
  const span=Math.max(def.span||1,(high-low)*1.15);
  const rough=span/3;
  const magnitude=Math.pow(10,Math.floor(Math.log10(rough)));
  let step=[1,1.5,2,2.5,3,4,5,6,8,10].map(s=>s*magnitude).find(s=>s>=rough)||magnitude*10;
  if(def.precision===0)step=Math.ceil(step);
  const whole=step*3;
  let min=Math.floor(((high+low-whole)/2)/step)*step;
  if(min+whole<high) min+=step;
  if(min>low)min=low;
  let max=Math.max(min+whole,high);
  if(max>def.max){max=def.max;min=Math.min(max-whole,low);}
  if(min<def.min){min=def.min;max=Math.max(min+whole,high);}
  if(num(def.max))max=Math.min(max,def.max);
  return [min,max];
}
function plotData(rows,k,holdLimit=10,solidGap=6) {
  const points=rows.map(r=>r.kind==='actual'||r.kind==='gap'?{...r}:{
    ts:num(r[k])?(r.times?.[k]??r.ts):r.ts,
    v:r[k],kind:num(r[k])?'actual':'gap',
    reason:['hr','spo2'].includes(k)&&r.finger===false?'no_finger':'signal_invalid'
  }).filter(r=>num(r.ts)).sort((a,b)=>a.ts-b.ts);
  const paths=[],holds=[];
  let line=[],lastActual=null,previous=null,holding=false;
  const finish=()=>{if(line.length)paths.push(line);line=[];};
  const hard=r=>r.hardBoundary||r.holdAllowed===false||
    (r.holdAllowed!==true&&/offline|communication|interface|expired|stale|disconnect|absent|finger|unmeasured/i.test(r.reasonCode||r.reason||''));
  function extend(r) {
    if(!lastActual || hard(r))return;
    const end=Math.min(r.ts,lastActual.ts+holdLimit);
    if(end<=lastActual.ts)return;
    const tail=holds.at(-1);
    if(tail?.source===lastActual)tail.end=end;
    else holds.push({source:lastActual,end});
  }
  for (const row of points) {
    const actual=row.kind==='actual'&&num(row.v);
    const exceedsGap=lastActual&&row.ts-lastActual.ts>(actual?solidGap:holdLimit);
    const broken=row.breakBefore||hard(row);
    if(actual) {
      if(holding&&!hard(row)&&previous?.reasonCode!=='finger_absent'&&row.ts-previous.ts<=solidGap)extend(row);
      if(broken || exceedsGap || previous?.kind==='gap')finish();
      line.push(row);
      lastActual=row;
      holding=false;
    } else {
      finish();
      if (broken || exceedsGap) {
        if(holding&&!broken&&row.ts-previous.ts<=solidGap)extend(row);
        lastActual=null;holding=false;
      }
      else if(lastActual) {holding=true;extend(row);}
    }
    previous=row;
  }
  finish();
  return {points,paths,holds};
}
// Smooth each pair monotonically with Hermite tangents. At a local extremum
// the tangent is zero, and flat pairs stay flat.
function monotonePath(points,x,y) {
  const p=points.map(r=>[x(r.ts),y(r.v)]);
  const at=n=>n.toFixed(2);
  if(!p.length)return '';
  let d='M'+at(p[0][0])+' '+at(p[0][1]);
  if(p.length===1)return d;
  const slopes=p.slice(1).map(([x1,y1],i)=>{
    const [x0,y0]=p[i];
    return (y1-y0)/(x1-x0||1);
  });
  const tangents=p.map((_,i)=>{
    if(i===0)return slopes[0];
    if(i===p.length-1)return slopes.at(-1);
    const a=slopes[i-1],b=slopes[i];
    return a*b>0?2*a*b/(a+b):0;
  });
  p.slice(1).forEach(([b,v],i)=>{
    const [a,u]=p[i],dx=(b-a)/3,s=slopes[i];
    let m0=tangents[i],m1=tangents[i+1];
    if(s===0){m0=0;m1=0;}
    else {
      const len=Math.hypot(m0/s,m1/s);
      if(len>3){m0*=3/len;m1*=3/len;}
    }
    d+='C'+at(a+dx)+' '+at(u+m0*dx)+' '+at(b-dx)+' '+at(v-m1*dx)+' '+at(b)+' '+at(v);
  });
  return d;
}
function measurementWindow(f,k) {
  const rows=metricSeries(f,k);
  const last=rows.findLastIndex(r=>r.kind==='actual');
  const saved=f.latestMeasurements?.[k];
  const savedRows=saved?.length?metricSeries(f,k,saved):[];
  const savedEnd=savedRows.findLast(r=>r.kind==='actual')?.ts;
  if(last<0)return savedRows.some(r=>r.kind==='actual')?{rows:savedRows,focused:true}:{rows,focused:false};
  const end=rows[last].ts;
  const tail=rows.at(-1).ts-end;
  const state=metricDisplay(f,k).state;
  const inactive=['expired','offline','interface_error'].includes(state);
  const limit=f.holdAfter??10;
  const age=(f.serverTime??rows.at(-1).ts)-end;
  const shortHold=state==='held'&&tail<=limit;
  const focused=!shortHold&&(inactive||tail>limit||age>limit||rows.length>4*rows.filter(r=>r.kind==='actual').length);
  if(!focused) {
    const from=end-120;
    return {rows:rows.filter(r=>r.ts>=from),focused:false};
  }
  if(num(savedEnd)&&savedEnd>=end)return {rows:savedRows,focused:true};
  let first=last;
  while(first>0) {
    const row=rows[first],previous=rows[first-1];
    if(row.hardBoundary||row.holdAllowed===false||(row.kind==='actual'&&row.breakBefore&&previous.kind==='actual')||
       row.ts-previous.ts>(f.holdAfter??10)||
       /offline|communication|interface|expired|stale|disconnect|absent|finger|unmeasured/i.test(previous.reasonCode||previous.reason||''))break;
    first--;
  }
  return {rows:rows.slice(first,last+1),focused:true};
}
function makePlot(root) {
  let model, cursor=null, redraw, lastW=-1,lastH=-1, lastSignature='';
  const tip=document.createElement('output');
  tip.className='tip';
  tip.hidden=true;
  const drawing=document.createElement('div');
  drawing.className='drawing';
  root.replaceChildren(drawing,tip);
  tip.id='tip-'+root.id;
  root.setAttribute('aria-describedby',tip.id);
  const gapLabel=reason=>({
    offline:'设备离线',communication:'通信中断',communication_gap:'通信中断',
    interface_error:'接口异常',expired:'数据过期',no_finger:'未放置手指',finger_absent:'未放置手指',
    unmeasured:'未测量',signal_invalid:'信号无效',invalid:'信号无效',measuring:'正在测量',duplicate:'无新采样',no_data:'未提供有效读数'
  })[reason]||'无有效读数';
  function description(r,def,displayTime) {
    if(r.kind==='held') {
      return displayTime(r.ts)+'　保持 '+r.v.toFixed(def.precision)+' '+def.unit+'　实测于 '+(def.sampleTime||stamp)(r.origin);
    }
    if(r.kind==='actual') {
      return displayTime(r.ts)+'　'+(def.archive?'':'实测 ')+r.v.toFixed(def.precision)+' '+def.unit;
    }
    return displayTime(r.ts)+'　'+(r.reason && !r.reasonCode && /[一-龥]/.test(r.reason)?r.reason:gapLabel(r.reasonCode||r.reason));
  }
  function indicate(r,i) {
    const marker=drawing.querySelector('.crosshair');
    if(!marker)return;
    const {def,x,y,w,h,displayTime,entries}=model;
    if(!r) {
      const end=entries.at(-1);
      root.setAttribute('aria-valuenow',String(entries.length));
      if(end)root.setAttribute('aria-valuetext',description(end,def,displayTime));
      tip.hidden=true;
      marker.setAttribute('visibility','hidden');
      return;
    }
    tip.textContent=description(r,def,displayTime);
    root.setAttribute('aria-valuenow',String(i+1));
    root.setAttribute('aria-valuetext',tip.textContent);
    marker.setAttribute('visibility','visible');
    marker.setAttribute('transform','translate('+x(r.ts)+' 0)');
    const dot=marker.querySelector('circle');
    dot.setAttribute('cy',num(r.v)?y(r.v):-20);
    dot.setAttribute('opacity',r.kind==='held'?'.47':'1');
    tip.hidden=false;
    const left=Math.max(0,Math.min(x(r.ts)-tip.offsetWidth/2,w-tip.offsetWidth));
    const top=Math.min(h-tip.offsetHeight-8,Math.max(-24,(num(r.v)?y(r.v):h*.5)-tip.offsetHeight-12));
    tip.style.left=left+'px';
    tip.style.top=top+'px';
  }
  function select(i) {
    cursor=i;
    indicate(i===null?null:model?.entries?.[i],i);
  }
  function draw() {
    if(!model)return;
    const w=root.clientWidth,h=root.clientHeight;
    if(w<=0||h<=0)return;
    if(lastW===w&&lastH===h&&lastSignature===model.signature)return;
    lastW=w;lastH=h;lastSignature=model.signature;
    const {def,displayTime,points,paths,holds}=model;
    const actual=paths.flat();
    Object.assign(model,{w,h,actual});
    if(!actual.length) {
      cursor=null;
      drawing.innerHTML='<p class="blank">'+(points.length?'此时段没有有效实测':'暂无采样')+'</p>';
      tip.hidden=true;
      for(const attr of ['tabindex','role','aria-valuemin','aria-valuemax','aria-valuenow','aria-valuetext','aria-label'])root.removeAttribute(attr);
      return;
    }
    const [min,max]=def.range||extent(actual.map(r=>r.v),def);
    const focus=def.axis!=='timeline'&&points.length>actual.length*3;
    const t0=(focus?actual:points)[0].ts;
    const t1=Math.max((focus?actual:points).at(-1).ts,holds.at(-1)?.end??0);
    const entries=points.filter(r=>r.ts>=t0&&r.ts<=t1).map(r=>{
      if(r.kind==='actual')return r;
      const hold=holds.find(q=>r.ts>q.source.ts&&r.ts<=q.end);
      return hold?{...r,v:hold.source.v,origin:hold.source.ts,kind:'held'}:r;
    });
    const parts=(Math.abs((max-min)/3-Math.round((max-min)/3))>1e-7&&(max-min)>=6&&Number.isInteger((max-min)/4))?4:3;
    const ticks=Array.from({length:parts+1},(_,i)=>{
      const v=max-(max-min)*i/parts;
      return v.toFixed(Math.abs(v-Math.round(v))<1e-7?0:1);
    });
    const left=def.inset??(15+Math.max(...ticks.map(s=>s.length))*7.8),right=w-10,top=14,bottom=h-32;
    const x=t=>t1===t0?(left+right)/2:left+(t-t0)/(t1-t0)*(right-left);
    const y=v=>bottom-(v-min)/(max-min||1)*(bottom-top);
    Object.assign(model,{x,y,t0,t1,entries});
    const grid=ticks.map((label,i)=>{
      const gy=top+i/parts*(bottom-top);
      return '<text x="'+(left-11)+'" y="'+(gy+4)+'" text-anchor="end">'+label+'</text><path d="M'+left+' '+gy+'H'+right+'" class="gridline"/>';
    }).join('');
    const n=t1===t0?1:Math.min(Math.max(2,entries.length),w<328?3:w<600?4:6);
    const labels=Array.from({length:n},(_,i)=>{
      const t=n===1?t0:t0+(t1-t0)*i/(n-1);
      const labelTime=def.archive?t:Math.round(t);
      const anchor=n===1?'middle':i===0?'start':i===n-1?'end':'middle';
      return '<text x="'+x(t)+'" y="'+(h-5)+'" text-anchor="'+anchor+'">'+displayTime(labelTime)+'</text>';
    }).join('');
    const fillId='area-'+root.id;
    const lines=paths.map(path=>{
      const d=def.archive?path.map((r,i)=>(i?'L':'M')+x(r.ts).toFixed(2)+' '+y(r.v).toFixed(2)).join(''):monotonePath(path,x,y);
      const shade=def.fill===false||path.length<2?'':'<path d="'+d+'V'+bottom+'H'+x(path[0].ts)+'Z" fill="url(#'+fillId+')"/>';
      const last=path.at(-1);
      const dots=path.length<=10||def.dots?path.map(r=>'<circle cx="'+x(r.ts)+'" cy="'+y(r.v)+'" r="2.8" fill="'+def.color+'"/>').join(''):'';
      const end=!def.dots&&last===actual.at(-1)?'<circle cx="'+x(last.ts)+'" cy="'+y(last.v)+'" r="7" fill="'+def.color+'" opacity=".14"/><circle cx="'+x(last.ts)+'" cy="'+y(last.v)+'" r="4.25" fill="'+def.color+'" stroke="#fff" stroke-width="1.5"/>':'';
      return shade+'<path class="actual-line" d="'+d+'" fill="none" stroke="'+def.color+'" stroke-width="'+(def.width||2.25)+'" stroke-linejoin="round" stroke-linecap="round"/>'+dots+end;
    }).join('');
    const dashed=holds.map(q=>'<path class="held-line" d="M'+x(q.source.ts)+' '+y(q.source.v)+'H'+x(q.end)+'" fill="none" stroke="'+def.color+'" stroke-width="2" stroke-dasharray="4 4" opacity=".40"/>').join('');
    drawing.innerHTML='<svg viewBox="0 0 '+w+' '+h+'" width="'+w+'" height="'+h+'" aria-hidden="true">'+
      '<defs><linearGradient id="'+fillId+'" x1="0" x2="0" y1="'+top+'" y2="'+bottom+'" gradientUnits="userSpaceOnUse"><stop stop-color="'+def.color+'" stop-opacity=".19"/><stop offset="1" stop-color="'+def.color+'" stop-opacity="0"/></linearGradient></defs>'+
      grid+labels+lines+dashed+'<g class="crosshair" visibility="hidden"><path d="M0 '+top+'V'+bottom+'" stroke="'+def.color+'" stroke-dasharray="3 3" opacity=".65"/><circle cx="0" cy="0" r="5" fill="'+def.color+'" stroke="white" stroke-width="2"/></g></svg>';
    root.tabIndex=0;
    root.setAttribute('role','slider');
    root.setAttribute('aria-valuemin',1);
    root.setAttribute('aria-valuemax',entries.length);
    root.setAttribute('aria-label',def.label+'，'+def.unit+'，用左右方向键查看各点');
    select(cursor===null?null:Math.min(cursor,entries.length-1));
  }
  root.addEventListener('keydown',e=>{
    if(!model?.actual?.length)return;
    const last=model.entries.length-1,i=cursor??last;
    const choices={ArrowLeft:i-1,ArrowRight:i+1,ArrowUp:i+1,ArrowDown:i-1,Home:0,End:last,Escape:null};
    if(!Object.hasOwn(choices,e.key))return;
    e.preventDefault();
    select(choices[e.key]===null?null:Math.min(Math.max(0,choices[e.key]),last));
    root.dispatchEvent(new CustomEvent('point-sync',{detail:cursor}));
  });
  const move=e=>{
    if(!model?.actual?.length)return;
    const pos=e.clientX-root.getBoundingClientRect().left;
    let nearest=0,best=Infinity;
    model.entries.forEach((r,i)=>{
      const dx=Math.abs(model.x(r.ts)-pos);
      if(dx<best){best=dx;nearest=i;}
    });
    const near=model.entries[nearest];
    const hold=model.holds.find(q=>pos>model.x(q.source.ts)&&pos<=model.x(q.end));
    if(hold&&(!near||near.kind!=='actual'||best>5)) {
      const {x,t0,t1}=model;
      const ts=t0+(t1-t0)*(pos-x(t0))/(x(t1)-x(t0)||1);
      cursor=nearest;
      indicate({ts,v:hold.source.v,origin:hold.source.ts,kind:'held'},nearest);
    } else select(nearest);
    root.dispatchEvent(new CustomEvent('point-sync',{detail:nearest}));
  };
  root.addEventListener('pointermove',move);
  root.addEventListener('point-replay',e=>select(e.detail));
  root.addEventListener('pointerdown',move);
  root.addEventListener('pointerleave',e=>{if(e.pointerType==='mouse'){select(null);root.dispatchEvent(new CustomEvent('point-sync',{detail:null}));}});
  root.addEventListener('focus',()=>{if(cursor==null&&model?.actual?.length)select(model.entries.length-1);});
  root.addEventListener('blur',()=>{select(null);root.dispatchEvent(new CustomEvent('point-sync',{detail:null}));});
  new ResizeObserver(()=>{
    if(root.clientWidth!==lastW||root.clientHeight!==lastH){
      cancelAnimationFrame(redraw);redraw=requestAnimationFrame(draw);
    }
  }).observe(root);
  return function plot(rows,k,options={}) {
    const archive=k==='signal';
    const def={...METRICS[k],...options,archive};
    const series=plotData(rows,k,def.hold??10,def.gap??6);
    const signature=JSON.stringify([k,series.points,def.axis,def.hold,def.gap,def.color,def.range,def.dots]);
    if(model?.signature===signature){draw();return;}
    if(model?.key!==k||model?.def.color!==def.color)cursor=null;
    model={...series,key:k,def,displayTime:options.displayTime||clock,signature};
    draw();
  };
}

