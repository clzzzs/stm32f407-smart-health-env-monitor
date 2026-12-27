'use strict';
const catalog={
  max30102:{
    title:'指尖的脉搏',
    copy:'MAX30102 用红光和红外光观察指尖血容量的变化。固件从脉搏波的间隔估算心率，再结合两个通道估算血氧。',
    heading:'从原始信号到读数',
    principle:[
      '两路信号各自做 4 点滑动平均。固件每次用输入与上一基线之差的 1/32 更新基线，减去基线得到交流分量。',
      '交流分量依次通过一阶高通和一阶低通。高通系数为 0.888，低通系数为 0.501。图中各点直接取自存档，页面未重新计算或平滑。',
      '心率使用 200 点红外带通信号进行周期估计，采样率为 25 Hz。固件要求前后两次估计都有效且相差不超过 8 bpm。24 点存档小于完整的心率计算窗口。',
      '血氧使用 100 点窗口。先分别计算红光与红外光的交流均方根和直流均值之比，再用两者的比值做经验拟合。准确度需另行实测。'
    ],
    bus:'I²C1 使用 PB6 和 PB7，7 位器件地址为 0x57。PB5 是项目预留的中断线。固件按 FIFO 读写指针轮询，USART1 通过 PA9、PA10 向电脑输出。'
  },
  dht20:{
    title:'房间的温湿度',
    copy:'DHT20 同时测量空气温度与相对湿度。两个读数来自同一帧，校验不通过时，这一对读数都不用于趋势统计。',
    heading:'温湿度如何校验',
    principle:[
      '固件从传感器读取 7 个字节，以 0xFF 为初值，对前 6 个字节计算 CRC8，多项式为 0x31，再与第 7 字节比较。',
      '校验状态来自设备上报的 CRC8 结果。'
    ],
    bus:'I²C2 使用 PB10 和 PB11，7 位器件地址为 0x38。固件分阶段触发转换并读取，减少对脉搏波采样的阻塞。'
  },
  bh1750:{
    title:'光线的变化',
    copy:'BH1750 用照度描述落在传感器上的光，与 DHT20 共用 I²C2（PB10/PB11）。固件读取后通过 OneNET 上报 illuminance 与 lux_valid；无效时页面隐藏光照与昼夜。',
    heading:'光照与昼夜的关系',
    principle:[
      '照度为 0 lx 时照常记录。光照低于 15 lx 表示环境较暗，可用于推断昼夜。',
      '灯光变化或遮住传感器都可能让读数变暗，光照推断只能反映传感器所在位置的明暗。'
    ],
    bus:'与 DHT20 共用 I²C2 的 PB10（SCL）和 PB11（SDA），7 位地址 0x23（写地址 0x46）。驱动移植自同学 B 的 bh1750.c，I2C2 只在 i2c.c 初始化一次。'
  }
};
const archiveRows=window.PULSE_ARCHIVE;
let channel='ir',sub='temp',data;
let key=Object.hasOwn(catalog,query.get('sensor'))?query.get('sensor'):'max30102';
$('envLink').href=route('trends','metric=temp');
const envPlot=makePlot($('envPlot'));
const plots=[
  {name:'原始信号',red:1,ir:2,color:'#aa712d'},
  {name:'去基线',red:3,ir:4,color:'#407496'},
  {name:'带通输出',red:5,ir:6,color:'#2e7361'}
];
for(const [i,s] of plots.entries()){
  $('archiveGraphs').insertAdjacentHTML('beforeend',`<figure class="wave"><figcaption><h3>${s.name}</h3><p id="waveRange${i}" class="note"></p></figcaption><div id="wave${i}" class="plot"></div></figure>`);
  s.draw=makePlot($('wave'+i));
}
const waves=$$('.wave .plot');
for (const wave of waves)wave.addEventListener('point-sync',e=>{
  for (const other of waves)if(other!==wave)other.dispatchEvent(new CustomEvent('point-replay',{detail:e.detail}));
});
const sec=t=>t.toFixed(2)+' s';
function showArchive() {
  $$('[data-channel]').forEach(b=>b.setAttribute('aria-pressed',b.dataset.channel===channel));
  plots.forEach((p,i)=>{
    const vals=archiveRows.map(row=>row[p[channel]]);
    const rows=archiveRows.map((row,j)=>({ts:row[0],signal:vals[j]}));
    const high=Math.max(...vals),low=Math.min(...vals);
    p.draw(rows,'signal',{label:p.name,unit:'counts',color:p.color,precision:i===2?1:0,displayTime:sec,inset:63,dots:true,fill:false,width:1.8});
    text('waveRange'+i,`${low} 至 ${high} counts`);
  });
}
function sensorMetricTime(m){return num(m.ts)?when(m.ts)+(m.sampleTs!==m.ts?' · 属性时间':''):'—';}
function updateNow(){
  if(!data)return;
  const r=data.latest||{};
  let stampText=(data.status.state==='offline'?'最后记录　':'')+originName(data)+(r.ts?'　'+when(r.ts):'　暂无采样');
  if(key==='max30102'&&data.kind==='onenet'){
    stampText+='　'+['hr','spo2'].map(k=>METRICS[k].label+' '+metricCaption(metricDisplay(data,k))).join(' · ');
  }
  if(key==='bh1750'&&data.kind==='onenet'){
    stampText+='　'+metricCaption(metricDisplay(data,'light'));
  }
  text('sensorStamp',stampText);
  const readings=key==='max30102'?['hr','spo2']:key==='dht20'?['temp','humi']:['light'];
  $('sensorReading').innerHTML=readings.map(k=>{const m=metricDisplay(data,k);return `<span>${fmt(m.value,k)}<small>${METRICS[k].unit} · ${metricCaption(m)}</small></span>`;}).join('');
  $('checksum').hidden=key==='max30102';
  if(key==='max30102')return;
  const temp=key==='dht20';
  if(data.sim) text('checksum','模拟数据，未校验');
  else if(data.kind==='onenet') text('checksum','最近同步 '+(data.lastSuccess?when(data.lastSuccess):'—')+' · 数据年龄 '+(num(data.dataAge)?Math.round(data.dataAge)+' 秒':'—')+' · 接口异常 '+data.errorCount+' 次');
  else if(temp&&r.dhtValid===false) text('checksum','温湿度有效性　无效');
  else if(temp&&r.crc===false) text('checksum','CRC8　校验失败');
  else if(temp&&r.dhtValid===true) text('checksum','温湿度有效性　有效　·　CRC8 '+(r.crc==null?'未提供':crcName(r)));
  else if(!temp&&r.lightValid===false) text('checksum','光照有效性　无效');
  else if(!temp&&r.lightValid===true) text('checksum','光照有效性　有效　·　'+daylight(r));
  else text('checksum',temp?'CRC8　'+crcName(r):'昼夜标志　'+daylight(r));
  $('checksum').classList.toggle('warn',temp?(r.crc===false||r.dhtValid===false):r.lightValid===false);
  const k=temp?sub:'light';
  $('envSwitch').hidden=!temp;
  $$('[data-env]').forEach(b=>b.setAttribute('aria-pressed',b.dataset.env===sub));
  text('envHeading',METRICS[k].label+'变化');
  const chartRows=key==='max30102'?(data.latestMeasurements?.[k]||[]):data.history.slice(-120);
  text('envRange',(chartRows.length?periodText(chartRows):'暂无有效测量')+'　'+METRICS[k].unit);
  envPlot(metricSeries(data,k,chartRows),k,{gap:data.gapAfter,hold:data.holdAfter,axis:'auto'});
  $('envLink').href=route('trends','metric='+k);
}
function choose(){
  const m=catalog[key];
  $$('[data-sensor]').forEach(b=>b.setAttribute('aria-pressed',b.dataset.sensor===key));
  text('sensorName',m.title);
  text('sensorCopy',m.copy);
  text('principle',m.heading);
  $('formula').innerHTML=m.principle.map(line=>`<p>${line}</p>`).join('');
  text('bus',m.bus);
  $('science').open=$('wiring').open=false;
  $('archiveSection').hidden=key!=='max30102';
  $('envSection').hidden=key==='max30102';
  if(key==='max30102')showArchive();
  updateNow();
}
$$('[data-sensor]').forEach(b=>b.onclick=()=>{key=b.dataset.sensor;replaceParams({sensor:key});choose();});
$$('[data-channel]').forEach(b=>b.onclick=()=>{channel=b.dataset.channel;showArchive();});
$$('[data-env]').forEach(b=>b.onclick=()=>{sub=b.dataset.env;updateNow();});
$('waveExport').onclick=()=>csvDownload('MAX30102-2026-12-23-实测24点',[
  ['相对时间(s)','RED原始','IR原始','red_ac','ir_ac','red_bp','ir_bp','HR(bpm)','VALID','SpO2(%)','SVALID'],
  ...archiveRows
]);
choose();
listen(f=>{data=f;updateNow();});
