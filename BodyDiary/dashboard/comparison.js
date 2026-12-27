'use strict';
// Store tenths-of-a-percent integers so equal readings give exactly zero.
const LIMIT=20,KEY='body-journal:comparison:v1';
let rows=Array(LIMIT).fill(null),editing=null,expanded=false,restoring=null;
let blocked=false;
const fields=[$('unitReading'),$('refReading'),$('comment')];
const validVal=n=>Number.isInteger(n)&&n>=1&&n<=1000;
const cleanRow=r=>r===null||(r&&validVal(r.u)&&validVal(r.ref)&&typeof r.memo==='string'&&r.memo.length<=80);
const parseVal=s=>{
  const str=s.trim();
  if(!/^\d{1,3}(?:\.\d)?$/.test(str))return null;
  const n=Math.round(10*Number(str));
  return validVal(n)?n:null;
};
const pct=n=>Number((n/10).toFixed(1));
const diff=r=>r.u-r.ref;
const count=()=>rows.filter(Boolean).length;
function say(msg,fail=false) {
  text('saveState',msg);
  $('saveState').classList.toggle('warn',fail);
}
function save(msg) {
  try {
    if(blocked)throw Error('storage conflict');
    localStorage.setItem(KEY,JSON.stringify(rows));
    say(msg+' 已存入本浏览器，请及时导出备份。');
  } catch {
    say('当前仅保留在本页。离开前请导出 CSV。',true);
  }
}
function readSaved() {
  try {
    const prior=localStorage.getItem(KEY);
    if(prior!=null){
      const list=JSON.parse(prior);
      if(!Array.isArray(list)||list.length!==LIMIT||!list.every(cleanRow))throw Error('bad format');
      rows=list;
    }
    say('仅保存在本浏览器，建议定期导出。');
  } catch {
    blocked=true;
    say('无法读取本地草稿，请在离开前导出。',true);
  }
}
window.addEventListener('storage',e=>{
  if(e.key!==KEY)return;
  blocked=true;
  say('其他窗口更改了对照记录。请先导出本页，再刷新查看。',true);
});
function ask(title,detail,action,cb) {
  const modal=$('ask');
  text('askTitle',title);text('askText',detail);text('yes',action);
  modal.returnValue='cancel';
  modal.onclose=()=>{if(modal.returnValue==='yes')cb();};
  modal.showModal();
}
function reset() {
  fields.forEach(el=>{el.value='';el.removeAttribute('aria-invalid');});
  text('pairError','');
  editing=null;
}
function heading() {
  const idx=editing??rows.indexOf(null);
  const full=idx<0;
  text('entryHeading',full?'已完成 20 组':`${rows[idx]?'编辑':'录入'}第 ${idx+1} 组`);
  $('discardEdit').hidden=editing==null;
  for (const f of fields)f.disabled=full;
  $('commit').disabled=full;
  $('commit').innerHTML=(full?'已完成':rows[idx]?'保存修改':'保存这一组')+icon('check');
}
function edit(i) {
  const action=()=>{
    reset();
    editing=i;
    const r=rows[i];
    if(r) {
      fields[0].value=pct(r.u);
      fields[1].value=pct(r.ref);
      fields[2].value=r.memo;
    }
    heading();
    $('pairForm').scrollIntoView({block:'center'});
    fields[0].focus({preventScroll:true});
  };
  if(fields.some(f=>f.value.trim()!==''))ask('切换组别？','尚未保存的表单内容会被替换。','切换',action);
  else action();
}
function drop(i) {
  ask(`移除第 ${i+1} 组？`,'这组记录将从本浏览器移除，其他组号保持不变。','移除',()=>{
    rows[i]=null;
    if(editing===i)reset();
    save(`已移除第 ${i+1} 组。`);
    render();
  });
}
function table(){
  const tbody=$('pairRows');
  tbody.replaceChildren();
  rows.forEach((r,i)=>{
    if(!r&&!expanded)return;
    const tr=tbody.insertRow();
    const th=document.createElement('th');
    th.scope='row';
    th.textContent=pad(i+1);
    tr.append(th);
    const cells=r?[pct(r.u)+'%',pct(r.ref)+'%',(diff(r)>0?'+':'')+pct(diff(r)),pct(Math.abs(diff(r)))]:['—','—','—','—'];
    cells.forEach(c=>{tr.insertCell().textContent=c;});
    const tools=tr.insertCell();
    tools.className='row-actions';
    const btn=document.createElement('button');
    btn.textContent=r?'编辑':'录入';btn.setAttribute('aria-label',btn.textContent+'第 '+(i+1)+' 组');
    btn.onclick=()=>edit(i);tools.append(btn);
    if(r){
      const del=document.createElement('button');
      del.setAttribute('aria-label',`移除第 ${i+1} 组`);
      del.innerHTML=icon('close');
      del.onclick=()=>drop(i);tools.append(del);
      if(r.memo) {
        const note=tbody.insertRow();
        note.className='pair-memo';
        const td=note.insertCell();
        td.colSpan=6;
        td.textContent='备注　'+r.memo;
      }
    }
  });
  const visible=count()>0||expanded;
  $('tableWrap').hidden=!visible;$('noPairs').hidden=visible;
  text('allRows',expanded?'收起空行':'查看全部 20 组');
  $('allRows').hidden=count()===LIMIT;
}
function scatter(){
  const vals=rows.filter(Boolean).map(r=>pct(diff(r)));
  if(!vals.length)return;
  const w=$('scatter').clientWidth,h=207;
  if(w<=0)return;
  const x=i=>43+(w-58)*i/19;
  const ceiling=Math.max(1,Math.ceil(Math.max(...vals.map(Math.abs))));
  const y=v=>18+((ceiling-v)/(2*ceiling))*(h-58);
  let svg=`<svg viewBox="0 0 ${w} ${h}" width="${w}" height="${h}" aria-hidden="true">`;
  for(const tick of [ceiling,0,-ceiling]) {
    svg+=`<path d="M40 ${y(tick)}H${w-10}" class="gridline" style="stroke:${tick?'#d4dbce':'#73867d'}"/><text x="31" y="${y(tick)+4}" text-anchor="end">${tick>0?'+':''}${tick}</text>`;
  }
  rows.forEach((r,i)=>{
    if(i===0||(i+1)%5===0||(w>620))svg+=`<text x="${x(i)}" y="${h-10}" text-anchor="middle">${i+1}</text>`;
    if(r){
      const v=pct(diff(r));
      svg+=`<path d="M${x(i)} ${y(0)}V${y(v)}" stroke="#b0bdb0"/><circle cx="${x(i)}" cy="${y(v)}" r="4.5" fill="${v>0?'#ac5238':v<0?'#346d83':'#337359'}"><title>第 ${i+1} 组，差 ${v} 个百分点</title></circle>`;
    }
  });
  $('scatter').innerHTML=svg+'</svg>';
}
function results(){
  const a=rows.filter(Boolean).map(r=>Math.abs(diff(r)));
  $('resultArea').hidden=!a.length;
  if(!a.length)return;
  const mean=a.reduce((s,v)=>s+v,0)/(10*a.length);
  const peak=pct(Math.max(...a));
  text('resultTitle',a.length===LIMIT?'20 组统计':`阶段统计（${a.length} 组）`);
  $('resultStats').innerHTML=`<span>平均绝对误差<b id="mae">${mean.toFixed(2)}</b></span><span>最大绝对误差<b id="peak">${peak.toFixed(1)}</b></span>`;
  $('scatter').setAttribute('aria-label',`横轴为组号，纵轴为差值，单位为百分点。已有 ${a.length} 组，具体数值见下方明细。`);
  scatter();
}
function render(){
  const n=count();
  text('completed',n);
  $('progressMarks').innerHTML=rows.map(r=>`<i class="${r?'done':''}"></i>`).join('');
  text('pairState',n===LIMIT?'已录完 20 组，可导出误差表。':n?`剩余 ${LIMIT-n} 组。统计仅包含已录入的配对。`:'开始前，请准备好本机和参考血氧仪。');
  text('exportCompareLabel',n?'导出误差表':'下载空表');
  heading();results();table();
}
$('pairForm').addEventListener('submit',e=>{
  e.preventDefault();
  const i=editing??rows.indexOf(null);
  if(i<0)return;
  const [u,ref]=fields.slice(0,2).map(f=>parseVal(f.value));
  fields.slice(0,2).forEach((el,j)=>el.setAttribute('aria-invalid',[u,ref][j]==null));
  if(u==null||ref==null) {
    text('pairError','请填写大于 0 且不超过 100 的两项百分数，最多保留一位小数。');
    fields[u==null?0:1].focus();
    return;
  }
  rows[i]={u,ref,memo:fields[2].value.trim().slice(0,80)};
  save(`第 ${i+1} 组已保存。`);reset();render();
  if(count()<LIMIT)fields[0].focus({preventScroll:true});
  else $('resultArea').scrollIntoView({block:'nearest'});
});
$('discardEdit').onclick=()=>{reset();heading();};
$('allRows').onclick=()=>{expanded=!expanded;table();};
const columns=['组别','本机血氧(%)','参考血氧(%)','差值(百分点)','绝对误差(百分点)','备注'];
$('exportCompare').onclick=()=>{
  const values=rows.filter(Boolean).map(r=>Math.abs(diff(r)));
  const items=rows.map((r,i)=>r?[i+1,pct(r.u),pct(r.ref),pct(diff(r)),pct(Math.abs(diff(r))),r.memo]:[i+1,null,null,null,null,null]);
  if(values.length)items.push(['已录组数',values.length],['平均绝对误差(百分点)',(values.reduce((s,v)=>s+v,0)/(values.length*10)).toFixed(2)],['最大绝对误差(百分点)',pct(Math.max(...values))]);
  csvDownload('血氧仪对照-'+count()+'组',[columns,...items]);
};
function parseCSV(raw) {
  const all=[];
  let row=[],s='',quoted=false;
  const content=raw.replace(/^\uFEFF/,'').replace(/\r\n?/g,'\n');
  for(let n=0;n<content.length;n++){
    const ch=content[n];
    if(quoted && ch==='"' && content[n+1]==='"'){s+='"';n++;}
    else if(ch==='"')quoted=!quoted;
    else if(!quoted&&ch===','){row.push(s);s='';}
    else if(!quoted&&ch==='\n'){row.push(s);all.push(row);row=[];s='';}
    else s+=ch;
  }
  if(quoted)throw Error('文件引号不完整。');
  if(s||row.length)all.push([...row,s]);
  if(!columns.every((c,i)=>all[0]?.[i]===c)||all.length<21)throw Error('请选择本页导出的完整 20 行 CSV。');
  const recovered=Array(LIMIT).fill(null),used=new Set();
  for(const record of all.slice(1,21)){
    const [id,a,b,,,memo]=record,i=Number(id)-1;
    if(record.length!==6||!Number.isInteger(i)||i<0||i>=LIMIT||used.has(i))throw Error('请检查组号和列数。');
    used.add(i);
    if(!a&&!b&&!memo)continue;
    const r={u:parseVal(a),ref:parseVal(b),memo:memo.replace(/^'(?=[\t ]*[=+@-])/,'')};
    if(!cleanRow(r)||/[\r\n]/.test(memo))throw Error(`第 ${i+1} 组的读数或备注无效。`);
    recovered[i]=r;
  }
  if(!recovered.some(Boolean))throw Error('空白模板不会覆盖已有数据。');
  return recovered;
}
$('chooseFile').onclick=()=>$('restoreFile').click();
$('restoreFile').onchange=async e=>{
  const file=e.target.files[0];
  if(!file)return;
  try{
    if(file.size>128000)throw Error('文件过大，请选择本页导出的 CSV。');
    restoring=parseCSV(await file.text());
    text('restoreMsg','');
    ask('恢复对照记录？',`文件含 ${restoring.filter(Boolean).length} 组。确认后将替换当前 ${count()} 组和未保存的输入。`,'恢复',()=>{
      rows=restoring;
      reset();render();save('已恢复对照记录。');
      text('restoreMsg','已恢复 '+count()+' 组。');
    });
  } catch(err){text('restoreMsg',err.message);}
  e.target.value='';
};
new ResizeObserver(scatter).observe($('scatter'));
readSaved();
render();
listen(()=>{});
