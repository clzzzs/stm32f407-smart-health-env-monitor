'use strict';
let metric=Object.hasOwn(METRICS,query.get('metric'))?query.get('metric'):'hr';
let span=['0','60','120'].includes(query.get('range'))?query.get('range'):'auto';
let data,paused=false;
const sensors={hr:'MAX30102',spo2:'MAX30102',temp:'DHT20',humi:'DHT20',light:'BH1750'};
const bios={
  hr:'每个点代表一次心率读数。横轴按采样时间排列，长时间没有上报时曲线断开。',
  spo2:'血氧饱和度用百分数表示。无效或缺失的读数留空。',
  temp:'这里记录室内空气温度。温湿度校验失败时，两个读数都留空。',
  humi:'相对湿度随温度和水汽含量变化。温湿度校验失败时，两个读数都留空。',
  light:'照度以勒克斯（lx）表示。零照度可以记录，昼夜标志按数据来源显示。'
};
const chart=makePlot($('mainPlot'));
$('metricTabs').innerHTML=Object.entries(METRICS).map(([k,d])=>`<button data-metric="${k}">${icon({hr:'heart',spo2:'drop',temp:'thermo',humi:'humid',light:'sun'}[k])}${d.label}</button>`).join('');
function update() {
  if(!data)return;
  const d=METRICS[metric],latest=data.latest;
  let rows=metricTimeline(data,metric);
  if(span==='auto')rows=metricWindow(data,metric,120);
  else if(span!=='0')rows=rows.filter(r=>latest&&latest.ts-r.ts<=Number(span));
  const points=metricSeries(data,metric,rows);
  const stats=seriesStats(points,data.gapAfter);
  const {valid,count,min:vmin,max:vmax,mean}=stats;
  const vs=valid.map(p=>p.v);
  const display=metricDisplay(data,metric),last=display.value;
  for(const btn of $$('[data-metric]')) btn.setAttribute('aria-pressed',btn.dataset.metric===metric);
  for(const btn of $$('[data-span]')) btn.setAttribute('aria-pressed',btn.dataset.span===span);
  document.querySelector('.trends').style.setProperty('--curve',d.color);
  document.querySelector('.overview').classList.toggle('long-metric',vs.some(v=>String(Math.round(Math.abs(v))).length>=4));
  text('dataHeading',d.label);
  $('big').innerHTML=`${fmt(last,metric)}<small>${d.unit}</small>`;
  $('stats').innerHTML=[['平均',mean],['最低',vmin],['最高',vmax]].map(([k,v],i)=>`<span>${k}<b>${i===0&&vs.length?mean.toFixed(1):fmt(v,metric)}</b></span>`).join('');
  chart(points,metric,{hold:data.holdAfter,gap:data.gapAfter,axis:span==='auto'?'auto':'timeline'});
  text('coverage',count?when(valid[0].ts)+' – '+when(valid.at(-1).ts):'选定时段暂无有效采样');
  text('quality','有效采样 '+count+' 条 · 有效时长 '+durationLabel(stats.duration));
  text('trendState',(paused?'已暂停 · ':'')+metricCaption(display)+(display.held?' · 保持值不计入统计':''));
  let detail='选定时段内还没有可用读数。';
  if(vs.length===1)detail=`${when(valid[0].ts)} 记录到 ${shown(vs[0],metric)}。只有一个有效点，暂时无法比较变化。`;
  if(vs.length>=2) {
    const first=valid[0],end=valid.at(-1);
    const delta=+(end.v-first.v).toFixed(d.precision);
    const start=dateKey(first.ts)===dateKey(end.ts)?clock(first.ts):localDate(first.ts)+' '+clock(first.ts);
    detail=`${start} 至 ${clock(end.ts)}，${d.label}从 ${shown(first.v,metric)} ${delta>0?'升至':'降至'} ${shown(end.v,metric)}。`;
    if(delta===0)detail=`最初和最后的${d.label}均为 ${shown(vs[0],metric)}，期间最低 ${shown(vmin,metric)}，最高 ${shown(vmax,metric)}。`;
    if(vmin===vmax) detail=`这段时间的 ${vs.length} 个有效读数均为 ${shown(vmin,metric)}。`;
  }
  if(metric==='light'&&display.state==='realtime'&&latest?.night!=null)detail+=' 当前光照推断为'+daylight(latest)+'，室内灯光和遮挡都会影响判断。';
  text('insight',detail.replace(/(\d) (bpm|lx)/g,'$1\u00a0$2'));
  text('sourceTitle',originName(data));
  text('interpret',bios[metric]);
  $('sensorLink').href=route('sensors','sensor='+sensors[metric].toLowerCase());
}
function choose(){
  replaceParams({metric,range:String(span)});
  update();
}
for(const b of $$('[data-metric]')) b.addEventListener('click',()=>{metric=b.dataset.metric;choose();});
for(const b of $$('[data-span]')) b.addEventListener('click',()=>{span=b.dataset.span;choose();});
const stream=listen(f=>{data=f;update();});
$('freeze').addEventListener('click',()=>{
  paused=!paused;
  $('freeze').innerHTML=paused?`${icon('play')}恢复刷新`:`${icon('pause')}暂停刷新`;
  if(paused)stream.pause();
  else stream.resume();
  update();
});
