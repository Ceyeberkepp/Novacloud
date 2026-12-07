import React, { useEffect, useRef, useState } from 'react';
import { Maximize, Minimize, RefreshCw, Clipboard } from 'lucide-react';

const palette=['#000000','#0000aa','#00aa00','#00aaaa','#aa0000','#aa00aa','#aa5500','#aaaaaa','#555555','#5555ff','#55ff55','#55ffff','#ff5555','#ff55ff','#ffff55','#ffffff'];
type Frame=
  | {mode:'text';row:number;col:number;cells:string}
  | {mode:'graphics';width:320;height:200;palette:string;pixels:string};
function draw(canvas:HTMLCanvasElement,frame:Frame){
  if(frame.mode==='graphics'){
    if(frame.width!==320||frame.height!==200||!(/^[0-9a-f]{1536}$/).test(frame.palette)||!(/^[0-9a-f]{128000}$/).test(frame.pixels))return;
    const ctx=canvas.getContext('2d');if(!ctx)return;
    const image=ctx.createImageData(320,200);
    const colors=new Uint8Array(768);
    for(let i=0;i<768;i++)colors[i]=parseInt(frame.palette.slice(i*2,i*2+2),16);
    for(let i=0;i<64000;i++){
      const c=parseInt(frame.pixels.slice(i*2,i*2+2),16)*3;
      image.data[i*4]=colors[c];image.data[i*4+1]=colors[c+1];image.data[i*4+2]=colors[c+2];image.data[i*4+3]=255;
    }
    ctx.putImageData(image,0,0);return;
  }
  if(!/^[0-9a-f]{8000}$/.test(frame.cells))return;
  const ctx=canvas.getContext('2d');if(!ctx)return;
  ctx.font='16px monospace';ctx.textBaseline='top';
  for(let i=0;i<2000;i++){
    const ch=parseInt(frame.cells.slice(i*4,i*4+2),16),attr=parseInt(frame.cells.slice(i*4+2,i*4+4),16);
    const x=(i%80)*10,y=Math.floor(i/80)*20;
    ctx.fillStyle=palette[(attr>>4)&7];ctx.fillRect(x,y,10,20);
    ctx.fillStyle=palette[attr&15];
    if(ch>=32&&ch<=126)ctx.fillText(String.fromCharCode(ch),x,y);
    else if(ch>126)ctx.fillText('·',x,y);
  }
  ctx.fillStyle='#aaaaaa';ctx.fillRect(frame.col*10,frame.row*20+18,10,2);
}
function biosKey(key:string){
  const scan:Record<string,number>={Enter:0x1c0d,Backspace:0x0e08,Tab:0x0f09,Escape:0x011b,ArrowUp:0x4800,ArrowDown:0x5000,ArrowLeft:0x4b00,ArrowRight:0x4d00,Delete:0x5300};
  return scan[key]??(key.length===1&&key.charCodeAt(0)>=32&&key.charCodeAt(0)<=126?key.charCodeAt(0):0);
}
export function NativeVmConsole({ id, running, name }: { id: string; running: boolean; name: string }) {
  const panel = useRef<HTMLDivElement>(null);
  const screen = useRef<HTMLCanvasElement>(null);
  const sending = useRef(false);
  const pointerQueue=useRef<{id:string;x:number;y:number;buttons:number}[]>([]);
  const pointerSending=useRef(false);
  const [attempt, setAttempt] = useState(0);
  const [status, setStatus] = useState('Disconnected');
  const [connected, setConnected] = useState(false);
  const [booting,setBooting]=useState(false);
  const [frame,setFrame]=useState<Frame|null>(null);
  const [fullscreen, setFullscreen] = useState(false);
  const [notice, setNotice] = useState('');
  const [expanded, setExpanded] = useState(false);

  useEffect(() => {
    const change = () => setFullscreen(document.fullscreenElement === panel.current);
    document.addEventListener('fullscreenchange',change);
    return () => document.removeEventListener('fullscreenchange',change);
  }, []);

  useEffect(()=>{
    let disposed=false;let timer:ReturnType<typeof setTimeout>|undefined;
    const abort=new AbortController();setConnected(false);setFrame(null);setBooting(running);setNotice('');
    if(!running){setStatus('Start the VM to open its console');return;}
    setStatus('Connecting…');
    const tick=async()=>{
      try{
        const response=await fetch('/api/native/compute/'+encodeURIComponent(id)+'/frame',{credentials:'same-origin',cache:'no-store',signal:abort.signal});
        const result=await response.json();
        if(!response.ok)throw new Error(result.error||'Console unavailable');
        if(disposed)return;
        setStatus(result.state);setConnected(true);setBooting(result.state==='Booting');setFrame(result.frame);
      }catch(e){if(!disposed){setConnected(false);setBooting(false);setStatus(e instanceof Error?e.message:'Connection failed');}}
      finally{if(!disposed)timer=setTimeout(tick,250);}
    };void tick();
    return()=>{disposed=true;abort.abort();clearTimeout(timer);};
  },[id,running,attempt]);
  useEffect(()=>{if(frame&&screen.current)draw(screen.current,frame);},[frame,booting]);
  const sendKey=async(key:number)=>{
    const response=await fetch('/api/native/compute/'+encodeURIComponent(id)+'/key',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/json'},body:JSON.stringify({key})});
    if(!response.ok)throw new Error('Keyboard unavailable or queue full');
  };
  const keyboard=async(e:React.KeyboardEvent)=>{
    if(!connected||booting||e.ctrlKey||e.altKey||e.metaKey)return;
    const key=biosKey(e.key);if(!key)return;e.preventDefault();
    if(sending.current)return;sending.current=true;
    try{await sendKey(key);}catch(e){setNotice(e instanceof Error?e.message:'Keyboard unavailable');}finally{sending.current=false;}
  };
  useEffect(()=>()=>{pointerQueue.current=[];},[id]);
  const pointer=async(e:React.PointerEvent<HTMLCanvasElement>,release=false)=>{
    if(!connected||booting||frame?.mode!=='graphics')return;
    const canvas=e.currentTarget,r=canvas.getBoundingClientRect();
    const scale=Math.min(r.width/canvas.width,r.height/canvas.height);
    if(scale<=0)return;
    const w=canvas.width*scale,h=canvas.height*scale;
    const normalized=(p:number,start:number,size:number)=>Math.round(Math.max(0,Math.min(1,(p-start)/size))*65535);
    const item={id,x:normalized(e.clientX,r.left+(r.width-w)/2,w),y:normalized(e.clientY,r.top+(r.height-h)/2,h),buttons:release?0:e.buttons&7};
    const queue=pointerQueue.current,last=queue[queue.length-1];
    if(last&&last.id===id&&last.buttons===item.buttons)queue[queue.length-1]=item;
    else{if(queue.length>=32)queue.shift();queue.push(item);}
    if(pointerSending.current)return;
    pointerSending.current=true;
    try{
      while(pointerQueue.current.length){
        const p=pointerQueue.current.shift()!;
        const res=await fetch('/api/native/compute/'+encodeURIComponent(p.id)+'/pointer',{method:'POST',credentials:'same-origin',headers:{'Content-Type':'application/json'},body:JSON.stringify({x:p.x,y:p.y,buttons:p.buttons})});
        if(!res.ok)throw new Error('Guest mouse unavailable');
        await new Promise(resolve=>setTimeout(resolve,40));
      }
    }catch{pointerQueue.current=[];setNotice('Guest mouse unavailable');}
    finally{pointerSending.current=false;}
  };
  const toggleFull = async () => {
    setNotice('');
    if(document.fullscreenElement === panel.current) {await document.exitFullscreen().catch(()=>setNotice('Unable to exit fullscreen'));return;}
    if(expanded){setExpanded(false);return;}
    try {
      if(!panel.current?.requestFullscreen) throw new Error('Unsupported');
      await panel.current.requestFullscreen();
    } catch {setExpanded(true);}
  };
  const paste = async () => {
    if(sending.current)return;sending.current=true;
    try {const value=await navigator.clipboard.readText();const keys=Array.from(value.slice(0,32)).map(c=>biosKey(c==='\n'?'Enter':c)).filter(Boolean);for(const key of keys)await sendKey(key);setNotice('Sent up to 32 supported characters to guest');}
    catch {setNotice('Clipboard or guest keyboard unavailable');} finally {sending.current=false;}
  };
  return (
    <div ref={panel} data-nova-console className={`rounded-xl border border-slate-800 bg-slate-950 text-slate-200 flex flex-col overflow-hidden ${expanded?'fixed inset-0 z-[100] rounded-none':''} ${fullscreen?'h-screen':''}`}>
      <div className="flex flex-wrap items-center justify-between gap-2 p-3 border-b border-slate-800">
        <div className="flex items-center gap-2 text-xs font-semibold">
          <img src="/novacloud-console-logo.svg" alt="NovaCloud" className="w-16 h-6 object-contain" />
          <span>NovaCloud Console · {name}</span>
          <span className={connected?'text-emerald-400':'text-slate-400'} role="status">{status}</span>
        </div>
        <div className="flex flex-wrap items-center gap-2 text-xs">
          <button disabled={!running} onClick={()=>setAttempt(n=>n+1)} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center disabled:opacity-40"><RefreshCw size={14}/> Reconnect</button>
          <button disabled title="Not supported by the current native keyboard device" className="px-2 py-1 border border-slate-700 rounded disabled:opacity-40">Ctrl+Alt+Del</button>
          <button disabled={!connected||booting} onClick={paste} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center disabled:opacity-40"><Clipboard size={14}/> Paste</button>
          <button onClick={toggleFull} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center">{fullscreen||expanded?<Minimize size={14}/>:<Maximize size={14}/>} {fullscreen||expanded?'Exit fullscreen':'Fullscreen'}</button>
        </div>
      </div>
      <div tabIndex={0} onKeyDown={keyboard} aria-label="NovaCloud guest console" className={`relative bg-black w-full min-h-0 overflow-hidden flex items-center justify-center ${fullscreen||expanded?'flex-1':'h-[60vh]'}`}>
        {(booting||!frame)?<div className="flex flex-col items-center gap-4"><img src="/novacloud-console-logo.svg" alt="NovaCloud" className="w-64 max-w-[80%]"/><span className="text-slate-400 text-xs">{booting?'Starting virtual machine…':status}</span></div>:<canvas ref={screen} width={frame.mode==='graphics'?320:800} height={frame.mode==='graphics'?200:500} className="w-full h-full object-contain" style={{imageRendering:frame.mode==='graphics'?'pixelated':'auto',touchAction:frame.mode==='graphics'?'none':'auto'}} onPointerMove={e=>void pointer(e)} onPointerDown={e=>{if(frame.mode==='graphics'){e.currentTarget.setPointerCapture(e.pointerId);e.currentTarget.parentElement?.focus();void pointer(e);}}} onPointerUp={e=>void pointer(e)} onPointerCancel={e=>void pointer(e,true)} onLostPointerCapture={e=>void pointer(e,true)} onContextMenu={e=>{if(frame.mode==='graphics')e.preventDefault();}} />}
      </div>
      <div className="px-3 py-2 text-[11px] text-slate-400 border-t border-slate-800">
        {notice || 'Native text and VGA graphics scale to fit the available screen. High-resolution guest modes are not yet supported.'}
      </div>
    </div>
  );
}
