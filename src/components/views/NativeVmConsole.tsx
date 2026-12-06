import React, { useEffect, useRef, useState } from 'react';
import { Maximize, Minimize, RefreshCw, Terminal, Clipboard } from 'lucide-react';

type ConsoleClient = EventTarget & {
  disconnect(): void;
  scaleViewport: boolean;
  resizeSession: boolean;
  focus(): void;
  sendCtrlAltDel(): void;
  clipboardPasteFrom(text: string): void;
};
export function NativeVmConsole({ id, running, name }: { id: string; running: boolean; name: string }) {
  const panel = useRef<HTMLDivElement>(null);
  const screen = useRef<HTMLDivElement>(null);
  const client = useRef<ConsoleClient | null>(null);
  const [attempt, setAttempt] = useState(0);
  const [status, setStatus] = useState('Disconnected');
  const [connected, setConnected] = useState(false);
  const [fullscreen, setFullscreen] = useState(false);
  const [notice, setNotice] = useState('');
  const [expanded, setExpanded] = useState(false);

  useEffect(() => {
    const change = () => setFullscreen(document.fullscreenElement === panel.current);
    document.addEventListener('fullscreenchange',change);
    return () => document.removeEventListener('fullscreenchange',change);
  }, []);

  useEffect(() => {
    let disposed = false;
    const abort = new AbortController();
    let rfb: ConsoleClient | null = null;
    setConnected(false);
    setNotice('');
    if (!running) {setStatus('Start the VM to open its console');return;}
    setStatus('Connecting…');
    (async () => {
      try {
        const { default: RFB } = await import('@novnc/novnc');
        if (disposed) return;
        const response = await fetch('/api/native/compute/'+encodeURIComponent(id)+'/console-ticket',{
          method:'POST', credentials:'same-origin', signal:abort.signal
        });
        const result = await response.json();
        if (!response.ok) throw new Error(result.error || 'Console unavailable');
        if (disposed || !screen.current) return;
        const url = new URL('/api/native/console/'+result.ticket,location.href);
        url.protocol = location.protocol === 'https:' ? 'wss:' : 'ws:';
        rfb = new RFB(screen.current,url.toString()) as ConsoleClient;
        client.current=rfb;
        rfb.scaleViewport=true;
        rfb.resizeSession=true;
        rfb.addEventListener('connect',()=>{if(!disposed){setConnected(true);setStatus('Connected');rfb?.focus();}});
        rfb.addEventListener('disconnect',()=>{if(!disposed){setConnected(false);setStatus('Disconnected — reconnect to retry');}});
        rfb.addEventListener('securityfailure',()=>{if(!disposed){setConnected(false);setStatus('Console security negotiation failed');}});
      } catch(e) {if(!disposed){setStatus(e instanceof Error?e.message:'Connection failed');}}
    })();
    return () => {disposed=true;abort.abort();rfb?.disconnect();client.current=null;};
  },[id,running,attempt]);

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
    try {const value=await navigator.clipboard.readText();client.current?.clipboardPasteFrom(value);setNotice('Clipboard sent to guest');}
    catch {setNotice('Clipboard access unavailable in this browser');}
  };
  return (
    <div ref={panel} data-nova-console className={`rounded-xl border border-slate-800 bg-slate-950 text-slate-200 flex flex-col overflow-hidden ${expanded?'fixed inset-0 z-[100] rounded-none':''} ${fullscreen?'h-screen':''}`}>
      <div className="flex flex-wrap items-center justify-between gap-2 p-3 border-b border-slate-800">
        <div className="flex items-center gap-2 text-xs font-semibold">
          <Terminal className="w-4 h-4 text-cyan-400" />
          <span>NovaCloud Console · {name}</span>
          <span className={connected?'text-emerald-400':'text-slate-400'} role="status">{status}</span>
        </div>
        <div className="flex flex-wrap items-center gap-2 text-xs">
          <button disabled={!running} onClick={()=>setAttempt(n=>n+1)} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center disabled:opacity-40"><RefreshCw size={14}/> Reconnect</button>
          <button disabled={!connected} onClick={()=>client.current?.sendCtrlAltDel()} className="px-2 py-1 border border-slate-700 rounded disabled:opacity-40">Ctrl+Alt+Del</button>
          <button disabled={!connected} onClick={paste} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center disabled:opacity-40"><Clipboard size={14}/> Paste</button>
          <button onClick={toggleFull} className="px-2 py-1 border border-slate-700 rounded flex gap-1 items-center">{fullscreen||expanded?<Minimize size={14}/>:<Maximize size={14}/>} {fullscreen||expanded?'Exit fullscreen':'Fullscreen'}</button>
        </div>
      </div>
      <div ref={screen} className={`bg-black w-full min-h-0 overflow-hidden ${fullscreen||expanded?'flex-1':'h-[60vh]'}`} />
      <div className="px-3 py-2 text-[11px] text-slate-400 border-t border-slate-800">
        {notice || 'Automatic guest resize when supported; otherwise the display scales to fit the available screen.'}
      </div>
    </div>
  );
}
