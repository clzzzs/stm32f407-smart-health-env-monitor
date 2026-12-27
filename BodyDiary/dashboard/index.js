'use strict';
const heroImage=document.querySelector('.hero-img');
function usePaper(){document.body.classList.add('plain');}
if (query.get('cover')==='plain'||(heroImage.complete&&!heroImage.naturalWidth))usePaper();
heroImage.addEventListener('error',usePaper);
const tinyPlot=makePlot($('littlePlot'));
let selected='hr',current,axisMode='auto';
const skyDay=`<svg viewBox="0 0 82 62" fill="none" aria-hidden="true">
  <g stroke="#c98138" stroke-width="2.1" stroke-linecap="round" stroke-linejoin="round">
    <path fill="#f4ba63" fill-opacity=".46" d="M20 39c0-11 8-18 18-18s17 8 17 17c-9 1-22-1-35 1Z"/>
    <path d="M8 39q26-2 60-1M19 46q19-2 38-1m-29 7 17-1M6 29l6 2m1-13 6 5m5-14 4 7M37 5l1 9m13-6-4 8m14 1-6 6m14 4-7 3"/>
  </g>
</svg>`;
const skyNight=`<svg viewBox="0 0 76 64" fill="none" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
  <path d="M31 9C19 11 9 20 10 34c1 14 13 23 26 21 10-1 17-7 20-16-10 4-19 0-24-8-5-7-6-14-1-22Z" fill="#f1b253" fill-opacity=".42" stroke="#b67935" stroke-width="2.1"/>
  <path d="M52 6c1 8 3 10 9 11-7 2-8 4-9 11-2-7-4-10-10-11 7-2 8-3 10-11Zm12 20c1 4 2 6 5 6-3 1-4 2-5 6-1-4-2-5-5-6 3 0 4-2 5-6Z" fill="#bf803a"/>
</svg>`;
function greet() {
  const t=Date.now()/1000,d=dateAt(t),h=d.getHours();
  text('dateToday',localDate(t,true));
  $('dateToday').dateTime=dateKey(t);
  text('weekday','星期'+'日一二三四五六'[d.getDay()]);
  text('greeting',h>=18||h<5?'晚上好':h<9?'早上好':h<12?'上午好':h<14?'中午好':'下午好');
  $('sky').innerHTML=h>=18||h<5?skyNight:skyDay;
}
function plotHome() {
  if(!current)return;
  const def=METRICS[selected];
  const {rows,focused}=axisMode==='timeline'?{rows:metricSeries(current,selected,metricTimeline(current,selected)),focused:false}:measurementWindow(current,selected);
  const first=rows.find(r=>r.kind==='actual'),last=rows.findLast(r=>r.kind==='actual');
  const interval=first?(first.ts===last.ts?stamp(first.ts):stamp(first.ts)+' – '+(dateKey(first.ts)===dateKey(last.ts)?clock(last.ts):stamp(last.ts))):'';
  text('curveTitle',def.label+'变化');
  $('homeLegend').style.setProperty('--legend-ink',def.color);
  text('homeRange',!first?'暂无有效实测':(focused?'最近一次有效测量 · ':axisMode==='timeline'?'采样时间轴 · ':'最近实测 · ')+interval+' · '+def.unit);
  $('homeAxis').setAttribute('aria-pressed',String(axisMode==='timeline'));
  text('homeAxis',axisMode==='timeline'?'使用自适应窗口':'查看真实时间轴');
  tinyPlot(rows,selected,{hold:current.holdAfter??10,gap:current.gapAfter??6,axis:axisMode});
  $('homeLegend').hidden=!first;
  for (const button of $$('[data-curve]'))button.setAttribute('aria-pressed',button.dataset.curve===selected);
}
for (const btn of $$('[data-curve]'))btn.addEventListener('click',()=>{
  selected=btn.dataset.curve;
  plotHome();
});
$('homeAxis').addEventListener('click',()=>{
  axisMode=axisMode==='timeline'?'auto':'timeline';
  plotHome();
});
function readingLabel(m) {
  const label=metricStateLabel(m.state);
  const time=num(m.ts)?stamp(m.ts):'';
  const kind=m.reason==='finger_absent'?'未放置手指':
    ['signal_invalid','invalid'].includes(m.reason)?'信号无效':'';
  if(m.state==='realtime')return label;
  if(m.held)return label+(kind?' · '+kind:'')+(time?' · 实测于 '+time:'');
  if(['offline','expired','interface_error'].includes(m.state))return label+(time?' · 实测于 '+time:'');
  if(m.state==='unmeasured'&&kind==='未放置手指')return '未测量 · 请放置手指';
  return label+(m.state==='measuring'&&kind?' · '+kind:'');
}
function renderVital(key,m) {
  const reading=$(key+'Val').closest('.reading');
  const hasValue=num(m.value),stale=['expired','offline','interface_error'].includes(m.state);
  const outlier=m.state==='realtime'&&m.alarmEligible===true&&hasValue&&
    (key==='hr'?(m.value<60||m.value>100):m.value<95);
  const warning=key==='hr'?(m.value<60?'心率偏低':'心率偏高'):'血氧偏低';
  text(key+'Val',fmt(m.value,key));
  text(key+'Hint',outlier?readingLabel(m)+' · '+warning:readingLabel(m));
  reading.dataset.state=m.state;
  reading.classList.toggle('is-empty',!hasValue);
  reading.classList.toggle('is-stale',stale||m.held);
  reading.classList.toggle('is-nofinger',m.state==='unmeasured'&&m.reason==='finger_absent');
  reading.classList.toggle('is-measuring',m.state==='measuring');
  reading.classList.toggle('is-alert',outlier);
}
function renderEnvironment(readings,r) {
  for(const key of ['temp','humi','light']) {
    const m=readings[key];
    const group=$(key+'Val').closest('.env-metric');
    group.dataset.state=m.state;
    text(key+'Val',fmt(m.value,key));
    text(key+'Hint',readingLabel(m));
  }
  const live=['temp','humi','light'].map(key=>readings[key]).filter(m=>m.state==='realtime'&&num(m.ts));
  const latest=live.length?Math.max(...live.map(m=>m.ts)):null;
  text('envDate',latest?'最近环境实测 · '+stamp(latest):'温度、湿度和光照单独判断');
  const validLight=readings.light.state==='realtime'&&num(readings.light.value);
  text('dayState',validLight&&r.night!=null?daylight(r)+'光照':'光照');
  $('ambientIcon').innerHTML=icon(validLight&&r.night?'moon':'sun');
  document.body.classList.toggle('nightroom',validLight&&r.night===true);
  const notice=$('crcNotice');
  notice.hidden=r.crc!==false;
  if(r.crc===false)text('crcNotice','本次温湿度校验失败，未用于实时显示或统计。');
}
function setControlCard(cardId, valueId, metaId, value, meta, state) {
  const card=$(cardId);
  if(card)card.dataset.state=state;
  text(valueId,value);
  text(metaId,meta);
}
function renderControl(f) {
  const c=normalizeControl(f?.control);
  const stampOf=m=>num(m.ts)?when(m.ts):'';
  const pending=(cardId,valueId,metaId,label,missing)=>{
    missing.push(label);
    setControlCard(cardId,valueId,metaId,'等待上报','','pending');
  };
  const missing=[];
  if(c.is_night.value!==null)
    setControlCard('ctrlNightCard','ctrlNightVal','ctrlNightMeta',c.is_night.value?'夜间':'白天',stampOf(c.is_night),c.is_night.value?'night':'day');
  else pending('ctrlNightCard','ctrlNightVal','ctrlNightMeta','昼夜状态',missing);
  if(c.scene_id.value!==null)
    setControlCard('ctrlSceneCard','ctrlSceneVal','ctrlSceneMeta',SCENE_NAMES[c.scene_id.value],'编号 '+c.scene_id.value+' · '+stampOf(c.scene_id),'ok');
  else pending('ctrlSceneCard','ctrlSceneVal','ctrlSceneMeta','运行场景',missing);
  if(c.alarm_level.value!==null) {
    const lv=c.alarm_level.value;
    setControlCard('ctrlAlarmCard','ctrlAlarmVal','ctrlAlarmMeta',ALARM_NAMES[lv],'等级 '+lv+' · '+stampOf(c.alarm_level),lv===0?'ok':lv===1?'warn':'crit');
  } else pending('ctrlAlarmCard','ctrlAlarmVal','ctrlAlarmMeta','报警等级',missing);
  if(c.target_temp.value!==null)
    setControlCard('ctrlTargetCard','ctrlTargetVal','ctrlTargetMeta',c.target_temp.value.toFixed(1),stampOf(c.target_temp),'ok');
  else pending('ctrlTargetCard','ctrlTargetVal','ctrlTargetMeta','目标温度',missing);
  const status=f.status;
  const msg=status?.state==='offline'
    ? status.name+(missing.length<4?' · 最近上报':'')
    : missing.length===4?'等待上报':missing.length?'部分已上报':'最近上报';
  text('controlLead',msg);
}
function homeRender(f) {
  current=f;
  const r=f.latest||{};
  const readings=Object.fromEntries(Object.keys(METRICS).map(k=>[k,metricDisplay(f,k)]));
  document.body.classList.toggle('wide-digits',readings.hr.value>=100||readings.spo2.value>=100);
  renderVital('hr',readings.hr);
  renderVital('spo2',readings.spo2);
  renderEnvironment(readings,r);
  renderControl(f);
  const dates=Object.values(readings).filter(m=>m.state==='realtime'&&num(m.ts)).map(m=>m.ts);
  const past=Object.values(readings).filter(m=>num(m.ts)).map(m=>m.ts);
  const displayTs=dates.length?Math.max(...dates):past.length?Math.max(...past):null;
  text('stampLabel',!displayTs?'暂无有效采样':dates.length?'最近实测':'最近有效测量');
  text('stampTime',displayTs?when(displayTs):'等待更新');
  $('stampTime').toggleAttribute('data-old',!!displayTs&&dateKey(displayTs)!==dateKey(Date.now()/1000));
  if(displayTs)$('stampTime').dateTime=dateAt(displayTs).toISOString();
  else $('stampTime').removeAttribute('datetime');
  text('actionLabel','查看趋势');
  $('coverAction').href=route('trends');
  plotHome();
  renderRecent();
}

// Keep the selected record and keyboard focus stable while the readings refresh.
function renderRecent() {
  if(!current || $('recent').contains(document.activeElement))return;
  $('recent').innerHTML=current.history.slice(-3).reverse().map(item=>`
    <a class="brief" href="${route('records','at='+item.ts)}">
      <time datetime="${dateAt(item.ts).toISOString()}">${when(item.ts)}</time>
      <span>心率 <b>${shown(item.hr,'hr')}</b></span>
      <span>血氧 <b>${shown(item.spo2,'spo2')}</b></span>
      <span class="extra">${item.dhtValid===false?'温湿度无效':item.crc===false?'温湿度校验失败':`室温 <b>${shown(item.temp,'temp')}</b>`}</span>
      ${icon('next')}
    </a>`).join('')||'<p class="blank">还没有记录</p>';
}
$('recent').addEventListener('focusout',()=>setTimeout(renderRecent,0));
greet();
setInterval(greet,30000);
listen(homeRender);
