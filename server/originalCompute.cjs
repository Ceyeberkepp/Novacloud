// NovaCloud-owned real-mode VM process controller. No hypervisor or VNC relay.
const fs = require('node:fs');
const path = require('node:path');
const { spawn, execFile } = require('node:child_process');
const { randomUUID, createHash } = require('node:crypto');
const IMAGE = /^[A-Za-z0-9][A-Za-z0-9._-]{0,120}\.(?:img|bin|raw)$/i;
const MAX = 16 * 1024 * 1024;
const ID=/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
const NAME=/^[A-Za-z0-9][A-Za-z0-9._-]{0,62}$/;
const SNAPSHOT_LIMIT=8;
function syncDir(dir){const fd=fs.openSync(dir,fs.constants.O_RDONLY|fs.constants.O_DIRECTORY);try{fs.fsyncSync(fd);}finally{fs.closeSync(fd);}}
function privateEntry(file,isDir){
  const st=fs.lstatSync(file);
  if((isDir?!st.isDirectory():!st.isFile())||st.uid!==process.getuid()||(st.mode&0o077))throw new Error('Native VM state must be private to service user');
  return st;
}
function readPrivateDisk(file,size){
  if(!Number.isInteger(size)||size<512||size>MAX||size%512)throw new Error('Invalid disk size');
  const fd=fs.openSync(file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
  try{
    const st=fs.fstatSync(fd);
    if(!st.isFile()||st.uid!==process.getuid()||(st.mode&0o077)||st.nlink!==1||st.size!==size)throw new Error('Invalid private disk');
    const data=Buffer.alloc(size);
    for(let off=0;off<size;){
      const n=fs.readSync(fd,data,off,size-off,off);
      if(!n)throw new Error('Disk truncated');
      off+=n;
    }
    const after=fs.fstatSync(fd);
    if(after.size!==size||after.mtimeMs!==st.mtimeMs||after.ctimeMs!==st.ctimeMs||after.nlink!==1)throw new Error('Disk changed during read');
    return data;
  }finally{fs.closeSync(fd);}
}
function readPrivateMetadata(file){
  const fd=fs.openSync(file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
  try{
    const st=fs.fstatSync(fd);
    if(!st.isFile()||st.uid!==process.getuid()||(st.mode&0o077)||st.nlink!==1||st.size<1||st.size>4096)throw new Error('Invalid native metadata');
    const bytes=Buffer.alloc(st.size);
    for(let off=0;off<bytes.length;){
      const n=fs.readSync(fd,bytes,off,bytes.length-off,off);
      if(!n)throw new Error('Metadata truncated');
      off+=n;
    }
    const after=fs.fstatSync(fd);
    if(after.size!==st.size||after.mtimeMs!==st.mtimeMs||after.ctimeMs!==st.ctimeMs||after.nlink!==1)throw new Error('Metadata changed during read');
    const value=JSON.parse(bytes.toString('utf8'));
    if(!value||typeof value!=='object'||Array.isArray(value))throw new Error('Invalid native metadata');
    return value;
  }finally{fs.closeSync(fd);}
}
function writePrivate(file,bytes){
  const fd=fs.openSync(file,'wx',0o600);try{fs.writeFileSync(fd,bytes);fs.fsyncSync(fd);}finally{fs.closeSync(fd);}
}
class NativeWorker {
  constructor(bin, image, persistent=false) {
    this.pending = null; this.buffer = ''; this.dead = false; this.queue = 0; this.closed = false;
    this.chain = Promise.resolve();
    this.child = spawn(bin, [persistent?'--console-persistent':'--console', image], {stdio:['pipe','pipe','ignore'],env:{PATH:'/usr/bin:/bin',LANG:'C'}});
    this.exited=new Promise(resolve=>this.child.once('close',code=>{this.closed=true;resolve(code);}));
    this.child.stdout.setEncoding('ascii');
    this.child.stdout.on('data', chunk => {
      this.buffer += chunk;
      if (this.buffer.length > 132000) return this.close(new Error('Worker frame exceeds limit'));
      let nl;
      while ((nl=this.buffer.indexOf('\n'))>=0) {
        const line=this.buffer.slice(0,nl); this.buffer=this.buffer.slice(nl+1);
        if (!this.pending) return this.close(new Error('Unexpected worker response'));
        const p=this.pending;this.pending=null;clearTimeout(p.timer);p.resolve(line);
      }
    });
    this.child.on('error', err=>this.close(err));
    this.child.on('close', ()=>this.close(new Error('VM worker exited')));
    this.child.stdin.on('error', err=>this.close(err));
    this.ready=this.wait().then(line=>{if(line!=='NOVA-CONSOLE 1')throw new Error('Invalid worker protocol');});
  }
  wait() {
    if(this.dead || this.pending) return Promise.reject(new Error('Worker unavailable'));
    return new Promise((resolve,reject)=>{
      const timer=setTimeout(()=>this.close(new Error('Worker timed out')),3000);
      this.pending={resolve,reject,timer};
    });
  }
  command(line) {
    if(this.dead || this.queue>=16)return Promise.reject(new Error('Worker busy'));
    this.queue++;
    const job=this.chain.then(async()=>{
      if(this.dead)throw new Error('Worker unavailable');
      const response=this.wait();this.child.stdin.write(line+'\n');return response;
    });
    this.chain=job.catch(()=>{}).finally(()=>this.queue--);return job;
  }
  close(err=new Error('VM stopped')) {
    if(this.dead)return;this.dead=true;
    if(this.pending){clearTimeout(this.pending.timer);this.pending.reject(err);this.pending=null;}
    this.child.kill('SIGKILL');
  }
}
class OriginalCompute {
  constructor() {this.instances=new Map();this.stateRoot=undefined;this.probeBusy=false;}
  configured(){return Boolean(process.env.NOVA_NATIVE_IMAGE_DIR);}
  config(){
    if(!this.configured())throw new Error('Set NOVA_NATIVE_IMAGE_DIR and build native-vmm first');
    if(typeof process.getuid==='function'&&process.getuid()===0)throw new Error('Run the native VM service as a non-root user');
    const root=fs.realpathSync(process.env.NOVA_NATIVE_IMAGE_DIR);
    const bin=fs.realpathSync(process.env.NOVA_NATIVE_VMM || path.join(process.cwd(),'native-vmm','nova-vmm'));
    if(!fs.statSync(root).isDirectory()||!fs.statSync(bin).isFile())throw new Error('Invalid native VM configuration');
    fs.accessSync(bin,fs.constants.X_OK);
    return {root,bin};
  }
  state(){
    const configured=process.env.NOVA_NATIVE_STATE_DIR;
    if(!configured){
      if(this.stateRoot)throw new Error('Native state configuration changed; restart required');
      return null;
    }
    this.config();
    privateEntry(configured,true);
    const root=fs.realpathSync(configured);
    if(this.stateRoot){
      if(root!==this.stateRoot)throw new Error('Native state configuration changed; restart required');
      return root;
    }
    if(this.instances.size)throw new Error('Restart service before enabling native persistence');
    const restored=new Map();
    for(const id of fs.readdirSync(root)){
      if(!ID.test(id))continue;
      if(restored.size>=8)throw new Error('Native VM state limit exceeded');
      const dir=path.join(root,id);privateEntry(dir,true);
      const v=readPrivateMetadata(path.join(dir,'meta.json'));
      const disk=path.join(dir,'disk.raw'),diskStat=privateEntry(disk,false);
      if(v.id!==id||typeof v.name!=='string'||!NAME.test(v.name)||typeof v.image!=='string'||!IMAGE.test(v.image)||
          !Number.isInteger(v.size)||v.size<512||v.size>MAX||v.size%512||diskStat.size!==v.size||diskStat.nlink!==1||
          typeof v.created!=='string'||!Number.isFinite(Date.parse(v.created)))throw new Error('Invalid native VM metadata');
      restored.set(id,this.instance(v,disk));
    }
    this.instances=restored;this.stateRoot=root;return root;
  }
  instance(meta,disk=null){
    return {id:meta.id,name:meta.name,image:meta.image,size:meta.size,created:meta.created,disk,worker:null,retiring:null,timer:null,frame:null,state:'Stopped',busy:false,generation:0,actionBusy:false};
  }
  provision(root,meta,image){
    const staging=fs.mkdtempSync(path.join(root,'.creating-'));
    try{
      const fd=fs.openSync(image.file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
      let data;
      try{
        const st=fs.fstatSync(fd);
        if(!st.isFile()||st.size!==meta.size||st.dev!==image.dev||st.ino!==image.ino||st.mtimeMs!==image.mtimeMs||st.ctimeMs!==image.ctimeMs)throw new Error('Boot image changed');
        data=Buffer.alloc(meta.size);
        let off=0;
        while(off<data.length){const n=fs.readSync(fd,data,off,data.length-off,off);if(!n)throw new Error('Boot image truncated');off+=n;}
        const after=fs.fstatSync(fd);
        if(after.size!==st.size||after.mtimeMs!==st.mtimeMs||after.ctimeMs!==st.ctimeMs)throw new Error('Boot image changed during provisioning');
        if(data[510]!==0x55||data[511]!==0xaa)throw new Error('Boot image changed');
      }finally{fs.closeSync(fd);}
      writePrivate(path.join(staging,'disk.raw'),data);
      writePrivate(path.join(staging,'meta.json'),JSON.stringify(meta)+'\n');
      syncDir(staging);
      const target=path.join(root,meta.id);
      fs.renameSync(staging,target);syncDir(root);
      return path.join(target,'disk.raw');
    }catch(e){fs.rmSync(staging,{recursive:true,force:true});throw e;}
  }
  image(name){
    if(typeof name!=='string'||!IMAGE.test(name))throw new Error('Select a raw boot image');
    const {root,bin}=this.config();const file=path.join(root,name);
    const stat=fs.lstatSync(file);
    if(!stat.isFile()||stat.size<512||stat.size>MAX||stat.size%512)throw new Error('Invalid raw disk image');
    // Administrator-managed image directory; not a tenant-writable upload location.
    const fd=fs.openSync(file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
    try {
      const opened=fs.fstatSync(fd);
      if(!opened.isFile()||opened.dev!==stat.dev||opened.ino!==stat.ino||opened.size!==stat.size)throw new Error('Boot image changed during validation');
      const sig=Buffer.alloc(2);
      if(fs.readSync(fd,sig,0,2,510)!==2||sig[0]!==0x55||sig[1]!==0xaa)throw new Error('Missing boot signature');
    }finally{fs.closeSync(fd);}
    return {file,bin,size:stat.size,dev:stat.dev,ino:stat.ino,mtimeMs:stat.mtimeMs,ctimeMs:stat.ctimeMs};
  }
  list(){
    const {root}=this.config();const persistentStorage=Boolean(this.state());
    const images=fs.readdirSync(root).filter(name=>{try{this.image(name);return true;}catch{return false;}});
    return {host:{acceleration:'nova-interpreter',persistentStorage},images,instances:Array.from(this.instances.values(),v=>this.view(v))};
  }
  view(v){
    return {id:v.id,name:v.name,status:v.state,os:v.image,
      vcpu:1,memoryGb:1/1024,storageGb:v.size/1073741824,privateIp:'Unavailable',publicIp:'Unavailable',ip:'Unavailable',
      type:'NovaCloud native interpreter',zone:'Local',region:'local',environment:'Testing',
      vpc:'Isolated (no networking)',subnet:'Unavailable',securityPolicy:'Administrator-only prototype',hostname:v.name,
      created:v.created,uptime:v.worker&&!v.worker.dead&&v.startedAt?Math.floor((Date.now()-v.startedAt)/1000)+'s':'Unavailable',executedInstructions:v.executedInstructions??null,cpuUsagePct:0,memUsagePct:0,diskIops:0,networkInMb:0,networkOutMb:0,
      tags:{provider:'nova-native',acceleration:'nova-interpreter'},attachedDisks:[{name:'root',sizeGb:v.size/1073741824,type:v.disk?'raw persistent':'raw read-only',mount:'Guest-managed'}],snapshots:v.disk?this.snapshotList(v):[]};
  }
  get(id){this.state();const v=this.instances.get(id);if(!v)throw new Error('VM not found');return v;}
  create(body){
    this.config();const root=this.state();
    if(this.instances.size>=8)throw new Error('Native VM limit reached');
    if(typeof body?.name!=='string'||!NAME.test(body.name))throw new Error('Invalid VM name');
    if(body.vcpu!==1||body.memoryMb!==1)throw new Error('This native prototype supports 1 vCPU and 1 MiB RAM');
    const image=this.image(body.iso);
    const meta={id:randomUUID(),name:body.name,image:body.iso,size:image.size,created:new Date().toISOString()};
    const vm=this.instance(meta,root?this.provision(root,meta,image):null);
    this.instances.set(vm.id,vm);return this.view(vm);
  }
  stop(v){
    v.generation++;clearInterval(v.timer);v.timer=null;const worker=v.worker;worker?.close();v.worker=null;
    if(worker&&!worker.closed){v.retiring=worker;worker.exited.then(()=>{if(v.retiring===worker)v.retiring=null;});}
    v.state='Stopped';v.frame=null;v.busy=false;
  }
  async gracefulStop(v){
    const worker=v.worker;
    const priorState=v.state;
    let failed=false;
    v.generation++;clearInterval(v.timer);v.timer=null;v.state='Stopping';
    try{
      if(v.disk&&worker?.dead)throw new Error('Native VM worker exited before storage flush');
      if(worker&&!worker.dead){
        await worker.chain;
        if(worker.dead&&v.disk)throw new Error('Native VM worker exited before storage flush');
        if(!worker.dead){
          if(await worker.command('quit')!=='OK quit')throw new Error('Native VM disk flush failed');
          const timer=setTimeout(()=>worker.close(),3000);
          try{if(await worker.exited!==0)throw new Error('Native VM worker did not exit cleanly');}finally{clearTimeout(timer);}
        }
      }
    }catch(e){failed=true;throw e;}
    finally{
      this.stop(v);
      if(failed||(!worker&&priorState==='Worker failed'))v.state='Worker failed';
      // Do not permit a new worker or offline snapshot until the old process has closed.
      if(worker)await worker.exited;
      if(v.retiring)await v.retiring.exited;
    }
  }
  async start(v){
    if(v.worker&&!v.worker.dead)return;
    this.stop(v);
    if(v.retiring)await v.retiring.exited;
    let file,bin;
    if(v.disk){bin=this.config().bin;const st=privateEntry(v.disk,false);if(st.nlink!==1||st.size!==v.size)throw new Error('Invalid persistent VM disk');file=v.disk;}
    else ({file,bin}=this.image(v.image));
    const worker=new NativeWorker(bin,file,Boolean(v.disk)), generation=v.generation;
    v.worker=worker;v.state='Booting';v.startedAt=Date.now();v.executedInstructions=0;
    try{
      await worker.ready;
      const first=await worker.command('screen');
      if(v.generation!==generation)return;
      this.setFrame(v,first);
      const bootUntil=Date.now()+1200;
      v.timer=setInterval(async()=>{
        if(v.generation!==generation||v.busy)return;
        if(worker.dead){this.stop(v);v.state='Worker failed';return;}
        if(Date.now()<bootUntil||['Halted','Unsupported instruction','I/O fault','Waiting for input'].includes(v.state))return;
        v.busy=true;
        try{
          const line=await worker.command('run 4000');
          if(v.generation!==generation)return;
          const match=/^STATE ([0-5]) (\d+) [0-9a-f]{4}:[0-9a-f]{4} [0-9a-f]{2}$/.exec(line);
          if(!match||!Number.isSafeInteger(Number(match[2])))throw new Error('Invalid VM state');
          v.executedInstructions=Number(match[2]);
          const states=['Halted','Running','Unsupported instruction','I/O fault','Output full','Waiting for input'];
          const frame=await worker.command('screen');
          if(Number(match[1])===4)await worker.command('drain');
          if(v.generation!==generation)return;
          this.setFrame(v,frame);v.state=Number(match[1])===4?'Running':states[Number(match[1])];
        }catch{if(v.generation===generation){this.stop(v);v.state='Worker failed';}}
        finally{if(v.generation===generation)v.busy=false;}
      },100);
      v.timer.unref();
    }catch(e){if(v.generation===generation)this.stop(v);throw e;}
  }
  setFrame(v,line){
    const graphics=/^GRAPHICS 320 200 ([0-9a-f]{1536}) ([0-9a-f]{128000})$/.exec(line);
    if(graphics){
      v.frame={mode:'graphics',width:320,height:200,palette:graphics[1],pixels:graphics[2]};return;
    }
    const m=/^SCREEN (\d{1,2}) (\d{1,2}) ([0-9a-f]{8000})$/.exec(line);
    if(!m||Number(m[1])>=25||Number(m[2])>=80)throw new Error('Invalid VM screen');
    v.frame={mode:'text',row:Number(m[1]),col:Number(m[2]),cells:m[3]};
  }
  snapshotRoot(v,create=false){
    if(!v.disk)throw new Error('Snapshots require persistent native storage');
    const dir=path.join(path.dirname(v.disk),'snapshots');
    if(create){try{fs.mkdirSync(dir,{mode:0o700});syncDir(path.dirname(dir));}catch(e){if(e.code!=='EEXIST')throw e;}}
    try{privateEntry(dir,true);}catch(e){if(!create&&e.code==='ENOENT')return null;throw e;}
    return dir;
  }
  snapshotRecord(v,root,id){
    if(!ID.test(id))throw new Error('Invalid snapshot ID');
    const dir=path.join(root,id);privateEntry(dir,true);
    const file=path.join(dir,'meta.json');
    const meta=readPrivateMetadata(file);
    const disk=path.join(dir,'disk.raw');
    if(meta.id!==id||meta.vm!==v.id||typeof meta.name!=='string'||!NAME.test(meta.name)||
       meta.size!==v.size||privateEntry(disk,false).size!==v.size||
       typeof meta.created!=='string'||!Number.isFinite(Date.parse(meta.created))||
       typeof meta.sha256!=='string'||!(/^[a-f0-9]{64}$/).test(meta.sha256))throw new Error('Invalid snapshot metadata');
    return {meta,disk,dir};
  }
  snapshotList(v){
    const root=this.snapshotRoot(v);
    if(!root)return [];
    const result=[];
    for(const id of fs.readdirSync(root)){
      if(!ID.test(id))continue;
      if(result.length>=SNAPSHOT_LIMIT)throw new Error('Snapshot limit exceeded');
      const {meta}=this.snapshotRecord(v,root,id);
      result.push({id:meta.id,name:meta.name,sizeGb:meta.size/1073741824,created:meta.created});
    }
    return result.sort((a,b)=>b.created.localeCompare(a.created));
  }
  snapshot(id,action,body={}){
    const v=this.get(id);
    if(!v.disk)throw new Error('Snapshots require persistent native storage');
    if(action==='list')return this.snapshotList(v);
    if(v.actionBusy||v.worker||v.retiring||!['Stopped','Worker failed'].includes(v.state))throw new Error('Stop the VM before changing disk snapshots');
    v.actionBusy=true;
    try{
      const root=this.snapshotRoot(v,action==='create');
      if(action==='create'){
        if(v.state==='Worker failed')throw new Error('Cannot snapshot a failed VM disk; restore a verified snapshot or restart first');
        if(typeof body.name!=='string'||!NAME.test(body.name))throw new Error('Invalid snapshot name');
        if(this.snapshotList(v).length>=SNAPSHOT_LIMIT)throw new Error('Snapshot limit reached');
        if(privateEntry(v.disk,false).size!==v.size)throw new Error('Unexpected disk size');
        const data=readPrivateDisk(v.disk,v.size);
        if(data.length!==v.size)throw new Error('Disk size changed');
        const meta={id:randomUUID(),vm:v.id,name:body.name,size:v.size,created:new Date().toISOString(),sha256:createHash('sha256').update(data).digest('hex')};
        const stage=fs.mkdtempSync(path.join(root,'.creating-'));
        try{
          writePrivate(path.join(stage,'disk.raw'),data);
          writePrivate(path.join(stage,'meta.json'),JSON.stringify(meta)+'\n');
          syncDir(stage);fs.renameSync(stage,path.join(root,meta.id));syncDir(root);
        }catch(e){fs.rmSync(stage,{recursive:true,force:true});throw e;}
      }else if(action==='restore'||action==='delete'){
        if(!root||typeof body.snapshotId!=='string')throw new Error('Snapshot not found');
        const rec=this.snapshotRecord(v,root,body.snapshotId);
        if(body.confirmName!==rec.meta.name)throw new Error('Confirm snapshot name');
        if(action==='restore'){
          const data=readPrivateDisk(rec.disk,v.size);
          if(data.length!==v.size||createHash('sha256').update(data).digest('hex')!==rec.meta.sha256)throw new Error('Snapshot checksum mismatch');
          const current=privateEntry(v.disk,false);
          if(current.nlink!==1||current.size!==v.size)throw new Error('Invalid restore target disk');
          const temp=path.join(path.dirname(v.disk),'.restore-'+randomUUID());
          try{writePrivate(temp,data);fs.renameSync(temp,v.disk);syncDir(path.dirname(v.disk));}
          finally{fs.rmSync(temp,{force:true});}
        }else{
          const tombstone=path.join(root,'.deleted-'+rec.meta.id);
          fs.renameSync(rec.dir,tombstone);syncDir(root);fs.rmSync(tombstone,{recursive:true,force:true});syncDir(root);
        }
      }else throw new Error('Invalid snapshot action');
      return this.snapshotList(v);
    }finally{v.actionBusy=false;}
  }
  async bootProbe(id,budget=100000){
    if(!Number.isInteger(budget)||budget<1||budget>10000000)throw new Error('Invalid instruction budget');
    const v=this.get(id);
    if(this.probeBusy||v.actionBusy||v.worker||v.retiring||v.state!=='Stopped')throw new Error('Boot probe requires a stopped VM and idle probe worker');
    this.probeBusy=true;v.actionBusy=true;
    try{
      let file,bin;
      if(v.disk){bin=this.config().bin;const st=privateEntry(v.disk,false);if(st.nlink!==1||st.size!==v.size)throw new Error('Invalid persistent VM disk');file=v.disk;}
      else ({file,bin}=this.image(v.image));
      const lines=await new Promise((resolve,reject)=>{
        const child=execFile(bin,['--console',file],{timeout:5000,killSignal:'SIGKILL',maxBuffer:16384,encoding:'ascii',env:{PATH:'/usr/bin:/bin',LANG:'C'}},(err,stdout)=>{
          if(err)reject(new Error('Native diagnostic failed'));else resolve(stdout.split('\n'));
        });
        child.stdin.on('error',()=>{}); // callback reports child failure, including early input rejection
        child.stdin.end('run '+budget+'\ndrain\nquit\n');
      });
      const state=/^STATE ([0-5]) (0|[1-9][0-9]{0,7}) ([0-9a-f]{4}):([0-9a-f]{4}) ([0-9a-f]{2})$/.exec(lines[1]||'');
      const output=/^OUTPUT (0|[1-9][0-9]{0,3}) ([0-9a-f]*)$/.exec(lines[2]||'');
      if(lines.length!==5||lines[0]!=='NOVA-CONSOLE 1'||lines[3]!=='OK quit'||lines[4]!==''||!state||!output||Number(state[2])>budget||Number(output[1])>4096||output[2].length!==2*Number(output[1]))throw new Error('Invalid native diagnostic report');
      return {diagnostic:true,readOnly:true,result:['halted','budget','unsupported','io_fault','output_full','wait_input'][Number(state[1])],instructions:Number(state[2]),cs:state[3],ip:state[4],faultOpcode:state[5],outputBytes:Number(output[1])};
    }finally{v.actionBusy=false;this.probeBusy=false;}
  }
  async action(id,action,confirmName){
    const v=this.get(id);
    if(v.actionBusy)throw new Error('VM lifecycle operation in progress');
    v.actionBusy=true;
    try{
      if(action==='delete'){
        if(v.name!==confirmName)throw new Error('Confirm VM name');
        await this.gracefulStop(v);
        if(v.disk){
          const root=this.state(),dir=path.join(root,id),tombstone=path.join(root,'.deleted-'+id);
          fs.renameSync(dir,tombstone);syncDir(root);
          this.instances.delete(id);
          fs.rmSync(tombstone,{recursive:true,force:true});syncDir(root);
        }else this.instances.delete(id);
        return {deleted:true};
      }
      if(action==='stop')await this.gracefulStop(v);
      else if(action==='start')await this.start(v);
      else if(action==='restart'){await this.gracefulStop(v);await this.start(v);}
      else throw new Error('Invalid action');
      return this.view(v);
    }finally{v.actionBusy=false;}
  }
  frame(id){const v=this.get(id);if(!v.worker||v.worker.dead)throw new Error('VM is stopped');return {state:v.state,frame:v.frame};}
  async key(id,key){
    const v=this.get(id);
    if(!Number.isInteger(key)||key<1||key>65535||!v.worker||v.worker.dead||['Booting','Stopping'].includes(v.state))throw new Error('VM keyboard unavailable');
    const worker=v.worker,generation=v.generation;
    if(await worker.command('key '+key)!=='OK key')throw new Error('VM keyboard queue full');
    if(v.generation===generation&&v.state==='Waiting for input')v.state='Running';
  }
  async pointer(id,x,y,buttons){
    const v=this.get(id);
    if(![x,y,buttons].every(Number.isInteger)||x<0||x>65535||y<0||y>65535||buttons<0||buttons>7||
       !v.worker||v.worker.dead||['Booting','Stopping'].includes(v.state))throw new Error('VM pointer unavailable');
    if(await v.worker.command('pointer '+x+' '+y+' '+buttons)!=='OK pointer')throw new Error('VM pointer rejected');
  }
  close(){for(const v of this.instances.values())this.stop(v);}
}
module.exports={OriginalCompute};
