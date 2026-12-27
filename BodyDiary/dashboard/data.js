'use strict';
// Keep a zero illuminance, temperature or humidity separate from a missing reading.
const METRICS = {
  hr:   {label:'心率', unit:'bpm', color:'#cc5944', precision:0, span:16, min:0},
  spo2: {label:'血氧', unit:'%', color:'#37728d', precision:0, span:6, min:0, max:100},
  temp: {label:'温度', unit:'°C', color:'#ae632e', precision:1, span:2},
  humi: {label:'湿度', unit:'%', color:'#317969', precision:1, span:8, min:0, max:100},
  light:{label:'光照', unit:'lx', color:'#997123', precision:0, span:50, min:0}
};
const num=v=>typeof v==='number' && Number.isFinite(v);
function value(v) {
  if(num(v)) return v;
  if(typeof v==='string' && /^-?\d+(\.\d+)?$/.test(v.trim()) && num(+v)) return +v;
  return null;
}
const flag=v=>v===true||v===1||v==='1'||v==='true' ? true :
  v===false||v===0||v==='0'||v==='false' ? false : null;
/* 控制决策（同学 B control.c 输出）：仅展示设备真实上报值；缺失时保持空，绝不补造默认值。 */
const SCENE_NAMES={1:'日间正常',2:'夜间关灯',3:'闷热心率偏快',4:'体征危急',5:'手指未放置',6:'手动接管'};
const ALARM_NAMES={0:'正常',1:'预警',2:'危急'};
function normalizeControl(raw) {
  const src=raw&&typeof raw==='object'?raw:{};
  const pick=(key,valid)=>{
    const e=src[key];
    if(!e||typeof e!=='object')return {value:null,ts:null};
    const v=e.value;
    if(!valid(v))return {value:null,ts:null};
    let t=value(e.ts);
    if(t>1e11)t/=1000;
    if(!(t>0&&t<=253402300799))return {value:null,ts:null};
    return {value:v,ts:t};
  };
  return {
    is_night:pick('is_night',v=>v===true||v===false),
    alarm_level:pick('alarm_level',v=>Number.isInteger(v)&&Object.hasOwn(ALARM_NAMES,v)),
    scene_id:pick('scene_id',v=>Number.isInteger(v)&&Object.hasOwn(SCENE_NAMES,v)),
    target_temp:pick('target_temp',v=>num(v)&&v>=0&&v<=50)
  };
}
function controlSummary(f) {
  const c=normalizeControl(f?.control);
  const got=[];
  if(c.is_night.value!==null)got.push('昼夜 '+(c.is_night.value?'夜间':'白天'));
  if(c.scene_id.value!==null)got.push('场景 '+SCENE_NAMES[c.scene_id.value]);
  if(c.alarm_level.value!==null)got.push('报警 '+ALARM_NAMES[c.alarm_level.value]);
  if(c.target_temp.value!==null)got.push('目标温度 '+c.target_temp.value.toFixed(1)+' ℃');
  if(!got.length)return '等待上报';
  const missing=['is_night','scene_id','alarm_level','target_temp'].filter(k=>c[k].value===null).length;
  return got.join(' · ')+(missing?' · 其余 '+missing+' 项等待上报':'');
}
const pad=n=>String(n).padStart(2,'0');
const dateAt=t=>new Date(t*1000);
const clock=t=>{
  if(!num(t))return '—';
  const d=dateAt(t);
  return [d.getHours(),d.getMinutes(),d.getSeconds()].map(pad).join(':');
};
function dateKey(t) {
  if(!num(t)) return '';
  const d=dateAt(t);
  return `${d.getFullYear()}-${pad(d.getMonth()+1)}-${pad(d.getDate())}`;
}
function localDate(t,year=false) {
  if(!num(t))return '—';
  const d=dateAt(t);
  return (year?d.getFullYear()+'年':'')+(d.getMonth()+1)+'月'+d.getDate()+'日';
}
const stamp=t=>num(t)?dateKey(t)+' '+clock(t):'—';
const when=t=>!num(t)?'—':(dateKey(t)===dateKey(Date.now()/1000)?'':localDate(t,dateAt(t).getFullYear()!==new Date().getFullYear())+' ')+clock(t);
const blankFor=k=>(k==='hr'||k==='spo2')?'--':'—';
const fmt=(v,k)=>num(v)?v.toFixed(METRICS[k].precision):blankFor(k);
const shown=(v,k)=>num(v)?`${fmt(v,k)}${['hr','light'].includes(k)?' ':''}${METRICS[k].unit}`:blankFor(k);
const daylight=r=>r?.night===true?'夜间':r?.night===false?'白天':'未标注';
const crcName=r=>r?.crc===false?'校验失败':r?.unverified?'文件标为通过，来源未核实':r?.crc===true?'校验通过':'未提供';
const isVital=k=>k==='hr'||k==='spo2';
function sample(input, simulated=false, real=false) {
  if(!input || typeof input!=='object') return null;
  const s=Array.isArray(input)?Object.fromEntries(['ts','hr','spo2','temp','humi','light','is_night','dht_crc_ok'].map((k,i)=>[k,input[i]])):input;
  let ts=value(s.ts);
  if(ts>1e11)ts/=1000;
  if(!num(ts)||ts<=0||ts>253402300799)return null;
  const crc=simulated?null:flag(s.dht_crc_ok);
  const finger=flag(s.finger_present);
  const hrValid=flag(s.hr_valid);
  const spo2Valid=flag(s.spo2_valid);
  const dhtValid=flag(s.dht_valid);
  const lightValid=flag(s.lux_valid??s.light_valid);
  const r={ts,crc,night:lightValid===false?null:flag(s.is_night),finger,hrValid,spo2Valid,dhtValid,lightValid,breakBefore:s.break_before===true,
    legacyTime:s.legacy_time??(real&&!s.times)};
  const times={};
  for(const k of Object.keys(METRICS)) {
    let t=value(s.times?.[k] ?? s[k+'_ts'] ?? (real&&s.times?null:s.ts));
    if(t>1e11)t/=1000;
    times[k]=t>0&&t<=253402300799?t:null;
  }
  for(const k in METRICS) {
    let x=value(s[k]);
    if(k==='hr'||k==='spo2') {
      const valid=k==='hr'?hrValid:spo2Valid;
      /* 未放手指或有效标志为 false 时隐藏旧值，避免把平台保留的陈旧数值当成当前测量 */
      if(x==null||x<=0||(real?(valid!==true||finger!==true):(valid===false||finger===false))) x=null;
    }
    if(k==='temp'||k==='humi') {
      if(crc===false||(real?dhtValid!==true:dhtValid===false)) x=null;
    }
    if(k==='light') {
      /* BH1750：lux_valid=false 时隐藏旧照度，昼夜一并隐藏 */
      if(real?lightValid!==true:lightValid===false) x=null;
    }
    if(x==null||x<METRICS[k].min||x>METRICS[k].max)x=null;
    r[k]=real&&times[k]===null?null:x;
  }
  r.times=times;
  if(r.light===null)r.night=null;
  return r;
}
function parseFeed(d) {
  if(!d||typeof d!=='object'||Array.isArray(d)) throw Error('invalid feed');
  const kind=['simulator','device','demo','onenet'].includes(d.source)?d.source:'file';
  const sim=kind==='simulator'||kind==='demo';
  const real=kind==='onenet';
  const rows=new Map();
  for (const rec of (Array.isArray(d.history)?d.history:[])) {
    const r=sample(rec,sim,real);
    if(r) rows.set(r.ts,r);
  }
  const top=sample(d,sim,real);
  const hasTop=Object.keys(METRICS).some(k=>Object.hasOwn(d,k));
  if (!real && top && (hasTop || rows.has(top.ts))) {
    const prior=rows.get(top.ts);
    if (prior) {
      for (const k in METRICS) {
        if(!Object.hasOwn(d,k)&&flag(d[k+'_valid'])!==false&&!(top.crc===false&&(k==='temp'||k==='humi'))) top[k]=prior[k];
      }
      if(!Object.hasOwn(d,'is_night'))top.night=prior.night;
      if(!Object.hasOwn(d,'dht_crc_ok'))top.crc=prior.crc;
      if(top.crc===false)top.humi=top.temp=null;
    }
    rows.set(top.ts,top);
  }
  const history=[...rows.values()].sort((a,b)=>a.ts-b.ts);
  if(kind==='file')for(const r of history)if(r.crc===true)r.unverified=true;
  const metrics=d.metrics&&typeof d.metrics==='object'?d.metrics:{};
  const latestMeasurements=Object.fromEntries(Object.keys(METRICS).map(k=>[k,
    (Array.isArray(d.latest_measurements?.[k])?d.latest_measurements[k]:[]).map(row=>sample(row,sim,real)).filter(Boolean)
  ]));
  return {history,latest:top&&top.ts>=(history.at(-1)?.ts??0)?top:history.at(-1)||null,kind,sim,metrics,latestMeasurements,
    control:normalizeControl(d.control),
    online:flag(d.online),
    device:typeof d.device==='string'?d.device:'',
    product:typeof d.product==='string'?d.product:'',
    apiOk:d.api_ok===undefined?null:!!d.api_ok,
    apiError:typeof d.api_error==='string'?d.api_error:'',
    dataAge:num(d.data_age)?d.data_age:null,
    staleAfter:num(d.stale_after)?d.stale_after:6,
    offlineAfter:num(d.offline_after)?d.offline_after:10,
    lastSuccess:num(d.last_success)?d.last_success:null,
    serverTime:num(d.server_time)?d.server_time:null,
    errorCount:num(d.error_count)?d.error_count:0,
    historyTotal:num(d.history_total)?d.history_total:history.length,
    holdAfter:num(d.hold_after)?d.hold_after:10,
    gapAfter:num(d.gap_after)?d.gap_after:6,
    linkEvents:Array.isArray(d.link_events)?d.link_events:[]};
}
const metricStateLabel=s=>({realtime:'实时',held:'保持',unmeasured:'未测量',measuring:'正在测量',expired:'数据过期',offline:'设备离线',interface_error:'接口异常'})[s]||'未测量';
function metricDisplay(f,k) {
  const state=f.metrics?.[k];
  const r=f.latest;
  const fallbackReason=isVital(k)&&r?.finger===false?'finger_absent':r&&
    (isVital(k)?r.finger===true:k==='light'?r.lightValid===false:r.dhtValid===false)?'signal_invalid':'no_data';
  if(f.kind==='onenet') {
    const global=f.error||f.apiOk===false&&f.apiError?'interface_error':
      r&&f.online===false&&f.apiOk===true?'offline':
      r&&((f.serverTime??Date.now()/1000)-r.ts>=(f.staleAfter??6) || r.ts-(f.serverTime??Date.now()/1000)>5)?'expired':null;
    const mode=global||state?.state||(fallbackReason==='signal_invalid'?'measuring':'unmeasured');
    const realTime=mode==='realtime'&&f.apiOk===true&&f.online===true;
    const held=mode==='held'&&!global;
    const canShow=realTime||held;
    const v=canShow?value(state?.value):value(state?.last_value??(state?.state==='realtime'?state?.value:null));
    const ts=canShow?value(state?.value_ts):value(state?.last_valid_at??state?.value_ts);
    return {value:mode==='measuring'||mode==='unmeasured'?null:v,ts:mode==='measuring'||mode==='unmeasured'?null:ts,
      state:mode,held,reason:state?.reason||fallbackReason,
      sampleTs:value(held?state?.last_sample_ts:state?.sample_ts),
      alarmEligible:realTime&&num(v)&&num(ts)&&state?.alarm_eligible===true,
      lastValue:value(state?.last_value),lastTs:value(state?.last_valid_at)};
  }
  const stale=f.status?.state==='offline';
  return {value:r?.[k]??null,ts:num(r?.[k])?r?.times?.[k]??r.ts:null,
    state:stale?'expired':num(r?.[k])?'realtime':fallbackReason==='signal_invalid'?'measuring':'unmeasured',
    held:false,reason:fallbackReason,alarmEligible:false,lastValue:r?.[k]??null,lastTs:r?.ts??null};
}
function missingReason(r,k) {
  if(isVital(k)&&r.finger===false)return '未放置手指';
  if(isVital(k)&&r.finger===true||k==='light'&&r.lightValid===false||
    !isVital(k)&&k!=='light'&&(r.dhtValid===false||r.crc===false))return '信号无效';
  return '未提供有效读数';
}
function metricSeries(f,k,rows=f.history) {
  const points=[],seen=new Set();
  let prev=null, lastActual=null, breakPending=false, lastReason='';
  for(const r of rows) {
    const linkBreak=r.breakBefore||(prev&&r.ts-prev.ts>(f.gapAfter??6));
    const boundary=!!linkBreak||(isVital(k)&&prev&&prev.finger!==r.finger);
    if(boundary){breakPending=true;lastReason='';}
    if(linkBreak&&prev&&r.ts>prev.ts) {
      const at=(r.ts+prev.ts)/2;
      points.push({ts:at,kind:'gap',v:null,reason:'通信中断',reasonCode:'communication',holdAllowed:false,breakBefore:true});
    }
    const t=r.times?.[k]??r.ts;
    if(num(r[k])&&!seen.has(t)&&(!lastActual||t>lastActual.ts)) {
      const point={ts:t,v:r[k],kind:'actual',reason:'',breakBefore:breakPending,sourceTs:r.ts};
      points.push(point);
      lastActual=point;
      seen.add(t);
      breakPending=false;
      lastReason='';
    } else if(!num(r[k])) {
      const reason=missingReason(r,k);
      const suppressHold=!!linkBreak||lastReason==='通信中断';
      points.push({ts:r.ts,kind:'gap',v:null,reason,holdAllowed:!suppressHold&&reason!=='未提供有效读数',
        reasonCode:reason==='未放置手指'?'finger_absent':reason==='信号无效'?'signal_invalid':'no_data',breakBefore:suppressHold});
      breakPending=true;
      lastReason=suppressHold?'通信中断':reason;
    }
    prev=r;
  }
  return points.sort((a,b)=>a.ts-b.ts);
}
function seriesStats(points,gapAfter=6) {
  let count=0,mean=0,min=null,max=null,duration=0,runs=0,prev=null;
  const valid=[];
  for(const p of points) {
    if(p.kind!=='actual'){prev=null;continue;}
    if(prev&&!p.breakBefore&&p.ts-prev.ts<=gapAfter)duration+=p.ts-prev.ts;
    else runs++;
    prev=p;
    valid.push(p);
    mean+=(p.v-mean)/++count;
    min=min===null?p.v:Math.min(min,p.v);
    max=max===null?p.v:Math.max(max,p.v);
  }
  return {count,mean:count?mean:null,min,max,duration,runs,valid};
}
function metricWindow(f,k,limit=60) {
  const rows=f.history.slice(-limit);
  const recent=f.latestMeasurements?.[k]||[];
  return isVital(k)&&recent.length?recent:rows;
}
function metricTimeline(f,k) {
  const saved=isVital(k)?f.latestMeasurements?.[k]||[]:[];
  if(!saved.length)return f.history;
  const rows=new Map();
  for(const row of [...saved,...f.history])rows.set(row.ts,row);
  return [...rows.values()].sort((a,b)=>a.ts-b.ts);
}
function metricCaption(m) {
  const reason=m.reason==='finger_absent'?' · 未放置手指':'';
  return metricStateLabel(m.state)+reason+(num(m.ts)?' · '+when(m.ts):'');
}
const durationLabel=s=>s>=60?Math.floor(s/60)+' 分 '+Math.floor(s%60)+' 秒':Math.floor(s)+' 秒';
function vitalSummary(f,rows) {
  const gap=f.gapAfter??6;
  const valid=r=>num(r.hr)||num(r.spo2);
  const seen={hr:new Set(),spo2:new Set()};
  let count=0,cycles=0,duration=0,absent=0,invalid=0,interruptions=0,active=false,prev=null,recent=null;
  for(const r of rows) {
    if(r.breakBefore||(prev&&r.ts-prev.ts>gap)) {interruptions++;active=false;recent=null;}
    let fresh=false;
    for(const k of ['hr','spo2'])if(num(r[k])) {
      const t=r.times?.[k]??r.ts;
      if(!seen[k].has(t)){fresh=true;seen[k].add(t);}
    }
    if(fresh){
      if(!active){cycles++;active=true;}
      if(recent)duration+=Math.max(...['hr','spo2'].map(k=>{
        if(!num(recent[k])||!num(r[k]))return 0;
        const delta=(r.times?.[k]??r.ts)-(recent.times?.[k]??recent.ts);
        return delta>0&&delta<=gap?delta:0;
      }));
      count++;
      recent=r;
    } else if(!valid(r))recent=null;
    if(r.finger===false){active=false;absent++;}
    else if(r.finger===true&&(!num(r.hr)||!num(r.spo2)))invalid++;
    else if(f.kind==='onenet'&&r.finger!==true)active=false;
    prev=r;
  }
  return {count,cycles,duration,absent,invalid,interruptions};
}
// Repeatable 2 s preview at every route. No network, device or OneNET writes.
function demoFeed(t) {
  const history=[];
  for(let i=89;i>=0;i--) {
    const ts=t-i*2, u=ts/2, hour=dateAt(ts).getHours(), night=hour>=22||hour<7;
    const hr=Math.round(73+3.2*Math.sin(u*.31)+2*Math.sin(u*.57+1)+1.4*Math.sin(u*.91)+.7*Math.cos(u*1.53));
    const spo2=Math.round(97.8+.88*Math.sin(u*.19)+.42*Math.sin(u*.66));
    const temp=+(25.2+.65*Math.sin(u*.08)+.08*Math.sin(u*.42)).toFixed(1);
    const humi=+(56.5+2.4*Math.cos(u*.085)+.5*Math.sin(u*.36)).toFixed(1);
    const light=Math.round(night?6+4*Math.sin(u*.4):335+63*Math.cos(u*.11)+15*Math.sin(u*.37));
    history.push({ts,hr,spo2,temp,humi,light,night,crc:null,finger:true,hrValid:true,spo2Valid:true,dhtValid:true});
  }
  return {history,latest:history.at(-1),kind:'demo',sim:true,online:null,device:'',product:'',
    apiOk:null,apiError:'',dataAge:0,staleAfter:6,offlineAfter:10,lastSuccess:null,historyTotal:history.length};
}
const originName=f=>({demo:'本地预览',simulator:'电脑模拟器（模拟数据）',file:'本地文件（来源未标注）',device:'设备上报',onenet:'OneNET 真实设备'})[f.kind];
function sourceState(f) {
  if (f.kind==='demo') return {name:'本地预览',state:'demo',detail:'页面数据在本机生成，用于预览各项读数与图表。'};
  if (f.error) return {
    name:'接口异常',state:'offline',
    detail:f.latest
      ? '本地服务暂时无法响应，已保留上一次读数，正在重试。'
      : '无法读取本地服务（api/state）。请确认已双击“启动真实看板.bat”，且服务窗口仍在运行。'};
  if (f.kind==='onenet') {
    if (f.apiOk===false && f.apiError) return {
      name:'接口异常',state:'offline',
      detail:'OneNET 接口调用失败'+(f.apiError?'：'+f.apiError:'')+'。'+(f.latest?'当前显示 '+stamp(f.latest.ts)+' 的最后记录。':'正在重试。')};
    if (!f.latest) return {name:'等待数据',state:'waiting',detail:'后端已启动，正在等待 OneNET 返回设备属性。'};
    if(f.apiOk!==true)return {name:'等待数据',state:'waiting',detail:'正在读取 OneNET 数据。'};
    const age=(f.serverTime??Date.now()/1000)-f.latest.ts;
    if (age < -5) return {name:'时间待核对',state:'offline',detail:'采样时间晚于本机时间，请检查电脑时钟。'};
    if (f.online===false) return {
      name:'设备离线',state:'offline',
      detail:`OneNET 可以访问，但设备超过 ${Math.round(f.offlineAfter||10)} 秒没有更新。当前显示 ${stamp(f.latest.ts)} 的最后记录。`};
    if (age >= (f.staleAfter||6)) return {
      name:'数据过期',state:'offline',
      detail:`已 ${Math.round(age)} 秒没有收到新采样，正在等待设备下一次上报（最后 ${stamp(f.latest.ts)}）。`};
    return {name:'实时数据',state:'updating',detail:`正在显示设备 ${f.device||''} 的 OneNET 属性：每 2 秒上报，页面每秒刷新。`};
  }
  if(!f.latest)return {name:'等待数据',state:'waiting',detail:'本地文件暂时没有带时间戳的采样。'};
  const age=Date.now()/1000-f.latest.ts;
  if (age < -3) return {name:'时间待核对',state:'offline',detail:'采样时间晚于本机时间，请检查时钟。'};
  if (f.online===false || age>=8) return {
    name:f.sim?'模拟已暂停':f.kind==='device'?'设备离线':'历史快照',state:'offline',
    detail:`${originName(f)}${f.online===false?'已断开':'超过 8 秒未更新'}。当前显示 ${stamp(f.latest.ts)} 的记录。`};
  return {name:f.sim?'模拟数据':'本地数据',state:'updating',detail:originName(f)+'正在更新。网页读取本地文件，无法据此判断云端回执。'};
}
const feedUrl='api/state';
function listen(render) {
  let lastData=null,paused=false,revision='',timer,controller,generation=0;
  const tick=async(force=false)=>{
    if(paused)return;
    let f;
    const idAtStart=++generation;
    try {
      if(isDemo) {
        const t=2*Math.floor(Date.now()/2000);
        f=demoFeed(t);
      } else {
        controller=new AbortController();
        const request=controller;
        const limit=setTimeout(()=>request.abort(),4000);
        try {
          const response=await fetch(feedUrl,{cache:'no-store',signal:controller.signal});
          if(!response.ok)throw Error('unavailable');
          const raw=await response.text();
          f=parseFeed(JSON.parse(raw));
        } finally {clearTimeout(limit);}
      }
      if(idAtStart===generation)lastData=f;
    } catch {
      /* 真实模式下读取失败只显示“数据过期/接口异常”，绝不自动切换到模拟数据 */
      const base=lastData||parseFeed({source:'onenet'});
      f={...base,error:true};
    }
    if(paused||idAtStart!==generation)return;
    f.status=sourceState(f);
    const readings=Object.keys(METRICS).map(k=>metricDisplay(f,k));
    const id=JSON.stringify([f.status.name,f.status.detail,f.latest,f.history?.length,f.historyTotal,f.errorCount,
      readings,f.error||false,f.control||null]);
    if(force||id!==revision) {
      revision=id;
      setSource(f.status);
      render(f);
    }
    timer=setTimeout(tick,isDemo?2050-Date.now()%2000:1000);
  };
  const refresh=()=>{clearTimeout(timer);controller?.abort();tick(true);};
  window.addEventListener('pageshow',e=>{if(e.persisted)refresh();});
  tick();
  return {refresh,pause(){generation++;paused=true;clearTimeout(timer);controller?.abort();},resume(){paused=false;refresh();}};
}
function periodText(rows) {
  if(!rows.length) return '等待采样';
  if(rows.length===1) return when(rows[0].ts)+'  ·  1 条采样';
  const a=rows[0].ts,b=rows.at(-1).ts;
  return `${when(a)} – ${dateKey(a)!==dateKey(b)?localDate(b)+' ':''}${clock(b)}　${rows.length} 条采样`;
}
