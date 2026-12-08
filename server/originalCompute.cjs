// NovaCloud-owned real-mode VM process controller. No hypervisor or VNC relay.
const fs = require('node:fs');
const path = require('node:path');
const { spawn } = require('node:child_process');
const { randomUUID } = require('node:crypto');
const IMAGE = /^[A-Za-z0-9][A-Za-z0-9._-]{0,120}\.(?:img|bin|raw)$/i;
const MAX = 16 * 1024 * 1024;
class NativeWorker {
  constructor(bin, image) {
    this.pending = null; this.buffer = ''; this.dead = false; this.queue = 0;
    this.chain = Promise.resolve();
    this.child = spawn(bin, ['--console', image], {stdio:['pipe','pipe','ignore'],env:{PATH:'/usr/bin:/bin',LANG:'C'}});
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
    this.child.on('exit', ()=>this.close(new Error('VM worker exited')));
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
  constructor() {this.instances=new Map();}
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
  image(name){
    if(typeof name!=='string'||!IMAGE.test(name))throw new Error('Select a raw boot image');
    const {root,bin}=this.config();const file=path.join(root,name);
    const stat=fs.lstatSync(file);
    if(!stat.isFile()||stat.size<512||stat.size>MAX||stat.size%512)throw new Error('Invalid raw disk image');
    // Administrator-managed image directory; not a tenant-writable upload location.
    const fd=fs.openSync(file,fs.constants.O_RDONLY|fs.constants.O_NOFOLLOW|fs.constants.O_NONBLOCK);
    try {
      const sig=Buffer.alloc(2);
      if(fs.readSync(fd,sig,0,2,510)!==2||sig[0]!==0x55||sig[1]!==0xaa)throw new Error('Missing boot signature');
    }finally{fs.closeSync(fd);}
    return {file,bin,size:stat.size};
  }
  list(){
    const {root}=this.config();
    const images=fs.readdirSync(root).filter(name=>{try{this.image(name);return true;}catch{return false;}});
    return {host:{acceleration:'nova-interpreter'},images,instances:Array.from(this.instances.values(),v=>this.view(v))};
  }
  view(v){
    return {id:v.id,name:v.name,status:v.worker&&!v.worker.dead?'Running':'Stopped',os:v.image,
      vcpu:1,memoryGb:1/1024,storageGb:v.size/1073741824,privateIp:'Unavailable',publicIp:'Unavailable',ip:'Unavailable',
      type:'NovaCloud native interpreter',zone:'Local',region:'local',environment:'Testing',
      vpc:'Isolated (no networking)',subnet:'Unavailable',securityPolicy:'Administrator-only prototype',hostname:v.name,
      created:v.created,uptime:'Unavailable',cpuUsagePct:0,memUsagePct:0,diskIops:0,networkInMb:0,networkOutMb:0,
      tags:{provider:'nova-native',acceleration:'nova-interpreter'},attachedDisks:[{name:'root',sizeGb:v.size/1073741824,type:'raw read-only',mount:'Guest-managed'}],snapshots:[]};
  }
  get(id){const v=this.instances.get(id);if(!v)throw new Error('VM not found');return v;}
  create(body){
    this.config();
    if(this.instances.size>=8)throw new Error('Native VM limit reached');
    if(typeof body?.name!=='string'||!(/^[A-Za-z0-9][A-Za-z0-9._-]{0,62}$/).test(body.name))throw new Error('Invalid VM name');
    if(body.vcpu!==1||body.memoryMb!==1)throw new Error('This native prototype supports 1 vCPU and 1 MiB RAM');
    const image=this.image(body.iso);
    const vm={id:randomUUID(),name:body.name,image:body.iso,size:image.size,created:new Date().toISOString(),worker:null,timer:null,frame:null,state:'Stopped',busy:false,generation:0};
    this.instances.set(vm.id,vm);return this.view(vm);
  }
  stop(v){
    v.generation++;clearInterval(v.timer);v.timer=null;v.worker?.close();v.worker=null;v.state='Stopped';v.frame=null;v.busy=false;
  }
  async start(v){
    if(v.worker&&!v.worker.dead)return;
    this.stop(v);
    const {file,bin}=this.image(v.image);
    const worker=new NativeWorker(bin,file), generation=v.generation;
    v.worker=worker;v.state='Booting';
    try{
      await worker.ready;
      const first=await worker.command('screen');
      if(v.generation!==generation)return;
      this.setFrame(v,first);
      const bootUntil=Date.now()+1200;
      v.timer=setInterval(async()=>{
        if(v.generation!==generation||v.busy)return;
        if(worker.dead){this.stop(v);return;}
        if(Date.now()<bootUntil||['Halted','Unsupported instruction','I/O fault','Waiting for input'].includes(v.state))return;
        v.busy=true;
        try{
          const line=await worker.command('run 4000');
          const match=/^STATE ([0-5]) \d+ [0-9a-f]{4}:[0-9a-f]{4} [0-9a-f]{2}$/.exec(line);
          if(!match)throw new Error('Invalid VM state');
          const states=['Halted','Running','Unsupported instruction','I/O fault','Output full','Waiting for input'];
          const frame=await worker.command('screen');
          if(Number(match[1])===4)await worker.command('drain');
          if(v.generation!==generation)return;
          this.setFrame(v,frame);v.state=Number(match[1])===4?'Running':states[Number(match[1])];
        }catch{if(v.generation===generation)this.stop(v);}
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
  async action(id,action,confirmName){
    const v=this.get(id);
    if(action==='delete'){if(v.name!==confirmName)throw new Error('Confirm VM name');this.stop(v);this.instances.delete(id);return {deleted:true};}
    if(action==='stop')this.stop(v);
    else if(action==='start')await this.start(v);
    else if(action==='restart'){this.stop(v);await this.start(v);}
    else throw new Error('Invalid action');
    return this.view(v);
  }
  frame(id){const v=this.get(id);if(!v.worker||v.worker.dead)throw new Error('VM is stopped');return {state:v.state,frame:v.frame};}
  async key(id,key){
    const v=this.get(id);
    if(!Number.isInteger(key)||key<1||key>65535||!v.worker||v.worker.dead||v.state==='Booting')throw new Error('VM keyboard unavailable');
    const worker=v.worker,generation=v.generation;
    if(await worker.command('key '+key)!=='OK key')throw new Error('VM keyboard queue full');
    if(v.generation===generation&&v.state==='Waiting for input')v.state='Running';
  }
  async pointer(id,x,y,buttons){
    const v=this.get(id);
    if(![x,y,buttons].every(Number.isInteger)||x<0||x>65535||y<0||y>65535||buttons<0||buttons>7||
       !v.worker||v.worker.dead||v.state==='Booting')throw new Error('VM pointer unavailable');
    if(await v.worker.command('pointer '+x+' '+y+' '+buttons)!=='OK pointer')throw new Error('VM pointer rejected');
  }
  close(){for(const v of this.instances.values())this.stop(v);}
}
module.exports={OriginalCompute};
