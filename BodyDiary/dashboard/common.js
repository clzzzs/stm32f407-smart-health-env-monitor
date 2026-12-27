'use strict';
const $ = id => document.getElementById(id);
const $$ = (query, node=document) => Array.from(node.querySelectorAll(query));
const view = document.body.dataset.view;
const query = new URLSearchParams(location.search);
const fileOnly = location.protocol === 'file:';
const isDemo = query.get('demo') === '1' || (fileOnly && query.get('demo') !== '0');
const lab = ['sensors','comparison','device'].includes(view);
function route(page, params='', demo=isDemo) {
  const q = new URLSearchParams(params);
  if (demo) q.set('demo','1');
  else if (fileOnly) q.set('demo','0');
  return page+'.html'+(q.size ? '?'+q : '');
}
function replaceParams(obj) {
  const url=new URL(location.href);
  for (const [key,v] of Object.entries(obj)) {
    if (v == null || v==='') url.searchParams.delete(key);
    else url.searchParams.set(key,v);
  }
  try { history.replaceState(null,'',url); } catch {}
}
function text(id, value) {
  const node=$(id);
  const str=String(value ?? '—');
  if (node && node.textContent!==str) node.textContent=str;
}
const shapes = {
  arrow:'<path d="M3 12h17m-7-7 7 7-7 7"/>',
  diagonal:'<path d="M5 19 19 5M6 5h13v13"/>',
  chevron:'<path d="m5 9 7 7 7-7"/>',
  next:'<path d="m9 5 7 7-7 7"/>',
  prev:'<path d="m15 5-7 7 7 7"/>',
  heart:'<path stroke="none" fill="currentColor" d="M12 21C9 19.2 1 13.4 1 7.9 1 2.1 8.6.2 12 5.7 15.4.2 23 2.1 23 7.9 23 13.4 15 19.2 12 21Z"/>',
  drop:'<path stroke="none" fill="currentColor" fill-rule="evenodd" d="M12 1C8.5 6 3.6 10.4 3.6 14.6a8.4 8.4 0 1 0 16.8 0C20.4 10.4 15.5 6 12 1ZM8.1 13.8c-.6.1-.8.6-.7 1.2.4 2.1 1.6 3.4 3.6 3.9 1.1.3 1.5-1.3.5-1.6A3.5 3.5 0 0 1 9.1 14.5c-.1-.5-.5-.8-1-.7Z"/>',
  thermo:'<path d="M9 13.4V5a3 3 0 0 1 6 0v8.4a5 5 0 1 1-6 0Z M12 8v9m5-11h3m-3 4h2"/><circle cx="12" cy="17.3" r="1.4" fill="currentColor"/>',
  humid:'<path d="M12 2C9 6.5 5 10.6 5 14.4c0 9.8 14 9.8 14 0C19 11 15.3 6.7 12 2ZM8.8 14.6a3.3 3.3 0 0 0 3 3.3"/>',
  sun:'<circle cx="12" cy="12" r="4.4"/><path d="M12 1v3m0 16v3M1 12h3m16 0h3M4.2 4.2l2.1 2.1m11.4 11.4 2.1 2.1m0-15.6-2.1 2.1M6.3 17.7l-2.1 2.1"/>',
  moon:'<path d="M20.7 15A9.3 9.3 0 0 1 9 3.3 9.5 9.5 0 1 0 20.7 15ZM17 2v6m-3-3h6"/>',
  download:'<path d="M12 2v13m-5-5 5 5 5-5M3 15v5h18v-5"/>',
  pause:'<path d="M7.5 5v14m9-14v14" stroke-width="3"/>',
  play:'<path d="M6 3.5 20 12 6 20.5Z"/>',
  check:'<path d="m4 12 5 5L20 6"/>',
  save:'<path d="M4 3h13l4 4v14H3V3h1Zm3 0v6h9V3M7 21v-7h10v7"/>',
  close:'<path d="m5 5 14 14M19 5 5 19"/>',
  calendar:'<rect x="3" y="5" width="18" height="16" rx="3"/><path d="M3 10h18M8 3v4m8-4v4"/>',
  plus:'<path d="M3 12h18M12 3v18"/>',
  signal:'<path d="M2 9a15 15 0 0 1 20 0M5.5 13a10 10 0 0 1 13 0M9 17a5 5 0 0 1 6 0"/><circle cx="12" cy="20" r=".9"/>',
  refresh:'<path d="M4 11a8 8 0 0 1 14.8-3L21 11M21 5v6h-6M20 14a8 8 0 0 1-14.7 2.4L3 14m0 6v-6h6"/>',
  info:'<circle cx="12" cy="12" r="9"/><path d="M12 11v5m0-9v.2"/>',
  clock:'<circle cx="12" cy="12" r="9"/><path d="M12 6v6l4 2"/>'
};
function icon(name) {
  return `<svg class="icon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-linecap="round" stroke-linejoin="round" stroke-width="1.7" aria-hidden="true">${shapes[name]||''}</svg>`;
}
function link(slug,label,cls='') {
  return `<a href="${route(slug)}" class="${cls}" ${view===slug?'aria-current="page"':''}>${label}</a>`;
}
const lablinks=link('sensors','传感器')+link('comparison','血氧仪对照')+link('device','设备与数据');
const primary=link('index','今日')+link('trends','趋势')+link('records','记录');
$('mast').innerHTML=`<div class="wrap mast-inner">
  <a class="brand" href="${route('index')}"><img src="assets/mark.svg" width="39" height="36" alt="">身体日记</a>
  <nav class="main-links" aria-label="主要导航">
    ${primary}
    <details class="pop lab ${lab?'on':''}"><summary>实验室${icon('chevron')}</summary>
      <div class="popover">${lablinks}</div>
    </details>
  </nav>
  <details class="pop source"><summary><span class="source-dot"></span><span id="sourceName">${isDemo?'本地预览':'读取中'}</span>${icon('chevron')}</summary>
    <div class="popover">
      <p id="sourceDetail"></p>
      ${fileOnly ? '<p>本地预览可直接查看页面效果。查看 OneNET 真实数据请运行项目中的“启动真实看板.bat”。</p>' : `<a href="${route(view,'',!isDemo)}">${isDemo?'读取真实数据':'切换到本地预览'}${icon('arrow')}</a>`}
      ${link('device','查看设备与数据')}
    </div>
  </details>
</div>`;
if (lab) {
  $('mast').insertAdjacentHTML('afterend',`<nav class="subnav wrap" aria-label="实验室">${lablinks}</nav>`);
}
$('foot').innerHTML=`<a href="${route('index')}">身体日记</a><nav aria-label="相关页面">${lablinks}</nav>`;
$$('[data-icon]').forEach(node=>node.innerHTML=icon(node.dataset.icon));
$$('[data-route]').forEach(node=>node.href=route(node.dataset.route,node.dataset.params));
function closeMenus(except) {
  $$('.pop[open]').forEach(menu=>{if(!menu.contains(except)) menu.open=false;});
}
document.addEventListener('click',e=>closeMenus(e.target));
document.addEventListener('focusin',e=>closeMenus(e.target));
document.addEventListener('keydown',e=>{
  if(e.key==='Escape') for (const pop of $$('.pop[open]')) {
    pop.open=false;
    pop.querySelector('summary').focus();
  }
});
function setSource(status) {
  text('sourceName',status.name);
  text('sourceDetail',status.detail);
  document.querySelector('.source').dataset.state=status.state;
}
function csvDownload(name,rows) {
  const safe=(v)=>{
    if(v==null)return '';
    let s=String(v);
    if(typeof v==='string' && /^[\t\r\n ]*[=+@-]/.test(s)) s="'"+s;
    return '"'+s.replace(/"/g,'""')+'"';
  };
  const csv='\uFEFF'+rows.map(row=>row.map(safe).join(',')).join('\r\n');
  const a=document.createElement('a');
  const url=URL.createObjectURL(new Blob([csv],{type:'text/csv;charset=utf-8;'}));
  a.href=url;
  a.download=name+'.csv';
  document.body.append(a);
  a.click();
  a.remove();
  setTimeout(()=>URL.revokeObjectURL(url),5000);
}
