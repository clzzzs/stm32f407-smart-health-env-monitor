(() => {
 const bar=document.createElement('div');
 bar.style.cssText='font:500 13px/1.6 system-ui;color:#245549;background:#e4f3ed;padding:7px 4vw;text-align:center;letter-spacing:.02em;';
 const main=document.querySelector('main');
 if(main)main.before(bar);else document.body.prepend(bar);
 const update=async()=>{
  try{
   const r=await (await fetch('/api/board',{cache:'no-store'})).json();
   const source=r.fresh?'实板串口在线':'等待实板数据';
   const net=!r.fresh?'':r.mqtt?'MQTT 已连接':r.wifi?'Wi-Fi 已连接':r.join_error===3?'未找到指定热点':'Wi-Fi 连接中';
   const ack=r.accepted?'OneNET 已确认 '+r.accepted+' 次':r.reply?'OneNET 回执 '+r.reply:'尚无 OneNET 成功回执';
   bar.textContent=[r.port+' · '+source,net,r.fresh?ack:'',r.backlog!=null?'待传 '+r.backlog+' 条':'','自动红外关闭'].filter(Boolean).join('　|　');
  }catch{bar.textContent='本地采集服务已断开';}
 };
 update();setInterval(update,1800);
})();
