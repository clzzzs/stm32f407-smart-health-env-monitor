'use strict';
function deviceValidity(r) {
  if(!r)return '—';
  const tri=(v,yes,no)=>v===true?yes:v===false?no:'未提供';
  if(r.finger===false)return '未放置手指';
  return `心率 ${tri(r.hrValid,'有效','无效')} · 血氧 ${tri(r.spo2Valid,'有效','无效')} · 温湿度 ${tri(r.dhtValid,'有效','无效')}`;
}
function details(f) {
  const r=f.latest;
  const real=f.kind==='onenet';
  const mode=f.kind==='file'?'本地文件':originName(f);
  text('deviceMode',mode);
  let copy;
  if(f.kind==='demo') {
    copy='当前为本地预览，页面数据在浏览器中生成。';
  } else if(f.kind==='simulator') {
    copy='读数由电脑模拟器生成（模拟数据），最近一次采样写入本地文件；模拟数据不会写入真实历史数据库。';
  } else if(real) {
    if(f.apiOk===false) copy='OneNET 接口调用失败'+(f.apiError?'：'+f.apiError:'')+'。后端正在自动重试，页面保留最后一次成功读数并停止报警。';
    else if(f.online===false) copy='OneNET 接口可以访问，但设备超过 '+Math.round(f.offlineAfter||10)+' 秒没有更新属性，设备可能已断电或离线。';
    else copy='后端每约 2 秒调用 OneNET 物模型接口读取设备 '+f.device+'（产品 '+f.product+'）的真实属性，并写入本地 SQLite 历史；页面每秒刷新。';
  } else {
    copy='本地文件没有标注采样来源，不能确认是开发板实测。';
  }
  text('deviceSummary',f.error?'暂时读不到本地服务（api/state），服务可能已关闭，正在重试。':copy);
  const chain=f.kind==='demo'?['本地预览','身体日记']:
    f.kind==='simulator'?['电脑模拟器（模拟数据）','本地文件','身体日记']:
    real?['开发板传感器','MQTT 上报','OneNET 物模型','onenet_server.py','身体日记']:
    ['本地文件','身体日记'];
  $('flow').innerHTML=chain.map(x=>`<span>${x}</span>`).join(icon('arrow'));
  const age=real&&r&&num(r.ts)?Math.round(Math.max(0,(f.serverTime??Date.now()/1000)-r.ts))+' 秒':'—';
  const rows=[
    ['数据状态',f.status.name],
    ['最近属性时间',stamp(r?.ts)],
    ['最近接口同步',stamp(f.lastSuccess)],
    ['数据年龄',age],
    ['采样窗口',`${f.history.length} 条`+(real&&f.historyTotal>f.history.length?`（累计 ${f.historyTotal} 条）`:'')],
    ['设备名称',f.device||'—'],
    ['产品 ID',f.product||'—'],
    ['手指状态',r?(r.finger===true?'已放置':r.finger===false?'未放置':'未提供'):'—'],
    ['测量有效性',deviceValidity(r)],
    ['OneNET 接口',real?(f.apiOk===false?'异常'+(f.apiError?'：'+f.apiError:''):f.apiOk===true?'正常':'未知'):(f.kind==='demo'?'本地预览':'本地文件未提供')],
    ['设备在线',real?(f.online===true?'在线':f.online===false?'离线':'未知'):(f.kind==='demo'?'本地预览':'—')],
    ['温湿度 CRC8',f.sim?'模拟数据，未校验':crcName(r)],
    ...Object.entries(METRICS).map(([k,def])=>{
      const m=metricDisplay(f,k);
      return [def.label,metricCaption(m)+(num(m.value)?' · '+shown(m.value,k):'')+
        (!num(m.ts)&&num(m.lastTs)?' · 最后有效 '+stamp(m.lastTs):'')];
    }),
    ['控制决策',controlSummary(f)],
    ['历史存储',real?'本机 SQLite（按属性时间戳去重）':'未使用 SQLite']
  ];
  const fragment=document.createDocumentFragment();
  for(const [k,v] of rows) {
    const dt=document.createElement('dt'),dd=document.createElement('dd');
    dt.textContent=k;dd.textContent=v;
    fragment.append(dt,dd);
  }
  $('feedProps').replaceChildren(fragment);
}
if (fileOnly) {
  $('modeSwitch').href=route('index','',true);
  text('modeSwitch','进入本地预览');
} else {
  $('modeSwitch').href=route('device','',!isDemo);
  text('modeSwitch',isDemo?'读取真实数据':'进入本地预览');
}
listen(details);
