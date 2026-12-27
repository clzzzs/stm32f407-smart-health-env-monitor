'use strict';
const pageSize=7;
let selected=query.get('date'),target=value(query.get('at'));
let order=query.get('order')==='asc'?'asc':'desc';
let page=1,days=[],activeRows=[],snapshot,latest,miss=false;
const tri=(v,yes,no)=>v===true?yes:v===false?no:'未提供';
function validityText(item){
  return Object.keys(METRICS).map(k=>METRICS[k].label+' '+(num(item[k])?
    '有效'+(item.legacyTime?'（旧记录时间）':' '+clock(item.times?.[k]??item.ts)):missingReason(item,k))).join(' · ');
}
function syncAddress(){
  replaceParams({date:selected,order,at:null});
}
function showEntries(){
  const ordered=order==='asc'?[...activeRows]:[...activeRows].reverse();
  const max=Math.max(1,Math.ceil(ordered.length/pageSize));
  page=Math.max(1,Math.min(max,page));
  const rows=ordered.slice((page-1)*pageSize,page*pageSize);
  $('entries').innerHTML=rows.map(item=>`
    <details class="entry"${target===item.ts?' open':''}>
      <summary>
        <time datetime="${dateAt(item.ts).toISOString()}">${clock(item.ts)}</time>
        <span><span class="pulse-icon">${icon('heart')}</span><span class="sr">心率</span> ${shown(item.hr,'hr')}</span>
        <span><span class="oxy-icon">${icon('drop')}</span><span class="sr">血氧</span> ${shown(item.spo2,'spo2')}</span>
        ${icon('chevron')}
      </summary>
      <dl class="measurements">
        <div><dt>手指检测</dt><dd>${item.finger===true?'已放置':item.finger===false?'未放置':'未提供'}</dd></div>
        <div><dt>测量有效性</dt><dd>${validityText(item)}</dd></div>
        <div><dt>室温</dt><dd>${shown(item.temp,'temp')}</dd></div>
        <div><dt>相对湿度</dt><dd>${shown(item.humi,'humi')}</dd></div>
        <div><dt>光照</dt><dd>${shown(item.light,'light')}</dd></div>
        <div><dt>昼夜</dt><dd>${daylight(item)}</dd></div>
        <div><dt>温湿度 CRC8</dt><dd>${snapshot.sim?'模拟未校验':crcName(item)}</dd></div>
      </dl>
    </details>`).join('')||'<p class="blank">暂无记录</p>';
  $('pages').hidden=max<2;
  $('prevPage').disabled=page<=1;
  $('nextPage').disabled=page>=max;
  text('pageCount',`${page} / ${max}`);
  $$('[data-order]').forEach(b=>b.setAttribute('aria-pressed',b.dataset.order===order));
}
function showDay(){
  activeRows=snapshot.history.filter(r=>dateKey(r.ts)===selected);
  const t=activeRows[0]?.ts;
  const d=t?dateAt(t):null;
  text('month',d?d.getFullYear()+' 年 '+(d.getMonth()+1)+' 月':'暂无日期');
  text('day',d?pad(d.getDate()):'—');
  text('weekday',d?'星期'+'日一二三四五六'[d.getDay()]:'');
  const summary=vitalSummary(snapshot,activeRows);
  text('count',summary.cycles+' 次指尖测量 · 有效 '+durationLabel(summary.duration)+' · '+summary.count+' 条有效采样');
  text('recordSource',originName(snapshot));
  $('olderDate').disabled=days.indexOf(selected)<=0;
  $('newerDate').disabled=days.indexOf(selected)>=days.length-1;
  $('export').disabled=!activeRows.length;
  const idx=activeRows.findIndex(r=>r.ts===target);
  if(idx!==-1)page=Math.floor((order==='asc'?idx:activeRows.length-idx-1)/pageSize)+1;
  else page=1;
  text('snapNote',miss?'所选记录已不在当前采样窗口，显示最近记录。':activeRows.length?
    '当前窗口 · 未放置 '+summary.absent+' 条 · 至少一项体征信号无效 '+summary.invalid+' 条 · 通信中断或上报间隔过长 '+summary.interruptions+' 处。':'暂无历史数据。');
  showEntries();
}
function takeSnapshot(f){
  snapshot=f;
  days=[...new Set(snapshot.history.map(r=>dateKey(r.ts)))];
  if(target) {
    miss=!snapshot.history.some(r=>r.ts===target);
    selected=dateKey(target);
  }
  if(!days.includes(selected))selected=days.at(-1)||'';
  showDay();
}
function goDay(step){
  target=null;miss=false;
  selected=days[days.indexOf(selected)+step];
  syncAddress();
  showDay();
}
$('olderDate').onclick=()=>goDay(-1);
$('newerDate').onclick=()=>goDay(1);
$$('[data-order]').forEach(b=>b.onclick=()=>{
  order=b.dataset.order;target=null;page=1;
  syncAddress();showEntries();
});
function turn(dir){
  page+=dir;
  target=null;
  syncAddress();
  showEntries();
  $('timelineTitle').scrollIntoView({block:'nearest'});
}
$('prevPage').onclick=()=>turn(-1);
$('nextPage').onclick=()=>turn(1);
$('refresh').onclick=()=>{
  target=null;miss=false;selected=null;
  takeSnapshot(latest);
  syncAddress();
  text('snapNote',latest.error?'读取中断，已保留最近记录。':activeRows.length?'列表已更新，最新记录为 '+clock(activeRows.at(-1).ts)+'。':'暂无新增记录。');
};
$('export').onclick=()=>{
  if(!activeRows.length)return;
  const caption=originName(snapshot);
  csvDownload(`${caption}-采样记录-${selected}`,[
    ['本地时间','时间戳(s)','心率(bpm)','血氧(%)','室温(°C)','湿度(%RH)','光照(lx)','昼夜','温湿度CRC8','手指','心率有效','血氧有效','温湿度有效','光照有效','来源'],
    ...activeRows.map(r=>[stamp(r.ts),r.ts,r.hr,r.spo2,r.temp,r.humi,r.light,daylight(r),snapshot.sim?'模拟未校验':crcName(r),tri(r.finger,'1','0'),tri(r.hrValid,'1','0'),tri(r.spo2Valid,'1','0'),tri(r.dhtValid,'1','0'),tri(r.lightValid,'1','0'),caption])
  ]);
};
for(const id of ['refresh','export','olderDate','newerDate','nextPage','prevPage']) $(id).disabled=true;
$('pages').hidden=true;
listen(f=>{
  latest=f;
  text('recordLive',f.status.name+' · '+['hr','spo2'].map(k=>METRICS[k].label+' '+metricCaption(metricDisplay(f,k))).join('　')+
    '。下方仅列历史采样。');
  $('refresh').disabled=false;
  if(!snapshot||!snapshot.history.length||f.kind!==snapshot.kind||f.device!==snapshot.device)takeSnapshot(f);
});
