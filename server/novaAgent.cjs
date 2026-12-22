'use strict';
// Legacy, operator-only QEMU lab backend. NOT the original NovaCloud engine. No raw block devices or host network changes.
const http = require('node:http');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');
const net = require('node:net');
const os = require('node:os');
const { spawnSync } = require('node:child_process');
const root = '/var/lib/novacloud-agent';
const token = process.env.NOVA_AGENT_TOKEN || '';
if (token.length < 32) throw new Error('Agent requires a strong token');
const state = path.join(root, 'instances');
const images = path.join(root, 'images');
const disks = path.join(root, 'disks');
const runtime = '/run/novacloud-agent';
for (const d of [state, images, disks, runtime]) fs.mkdirSync(d, { recursive: true, mode: 0o700 });
const uuid = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/;
function run(cmd, args) {
  const r = spawnSync(cmd, args, { encoding: 'utf8', timeout: 30000 });
  if (r.error || r.status !== 0) throw new Error((r.stderr || r.error?.message || cmd + ' failed').trim());
  return r.stdout;
}
function file(id) { if (!uuid.test(id)) throw new Error('Invalid VM ID'); return path.join(state,id+'.json'); }
function read(id) { return JSON.parse(fs.readFileSync(file(id),'utf8')); }
function save(vm) {
  const dest = file(vm.id), tmp = dest + '.tmp';
  fs.writeFileSync(tmp,JSON.stringify(vm), {mode:0o600}); fs.renameSync(tmp,dest);
}
function matchesProcess(p,vm) {
  try {
    if (!Number.isInteger(p) || p <= 1) return false;
    const args=fs.readFileSync('/proc/'+p+'/cmdline','utf8').split('\0');
    if (!args[0].includes('qemu-system-x86_64') || !args.includes('nova-'+vm.id)) return false;
    process.kill(p,0); return true;
  } catch { return false; }
}
function pidFromFile(vm) {
  try {
    const p = Number(fs.readFileSync(path.join(runtime, vm.id+'.pid'),'utf8'));
    return matchesProcess(p,vm)?p:null;
  } catch { return null; }
}
function pid(vm) {
  const recorded=pidFromFile(vm);
  if(recorded) return recorded;
  // Recover lost/stale PID records; a live managed VM must not be archived or started twice.
  for(const dir of fs.readdirSync('/proc')) {
    if(/^\d+$/.test(dir)&&matchesProcess(Number(dir),vm))return Number(dir);
  }
  return null;
}
function facts(vm) { return {...vm,status:pid(vm)?'Running':'Stopped'}; }
function records() { return fs.readdirSync(state).filter(x=>uuid.test(x.replace(/\.json$/,''))&&x.endsWith('.json')).map(x=>read(x.slice(0,-5))); }
function all() { return records().filter(vm=>!vm.archivedAt).map(facts); }
function capabilities() {
  let kvm=false; try { fs.accessSync('/dev/kvm',fs.constants.R_OK|fs.constants.W_OK); kvm=true; } catch {}
  return { kvm, acceleration:kvm?'kvm':'tcg', mode:'single-host-lab', hostname:os.hostname(), cpuCount:os.availableParallelism(), memoryBytes:os.totalmem() };
}
function isoList() { return fs.readdirSync(images,{withFileTypes:true}).filter(x=>x.isFile()&&/^[a-zA-Z0-9._-]+\.iso$/i.test(x.name)).map(x=>x.name); }
function diskPath(vm){return path.join(disks,vm.id+'.qcow2');}
function start(vm) {
  if (vm.archivedAt) throw new Error('VM is archived');
  if (pid(vm)) return facts(vm);
  const caps=capabilities();
  if(!caps.kvm && process.env.NOVA_ALLOW_TCG!=='true') throw new Error('KVM unavailable; TCG requires explicit lab opt-in');
  if (vm.vcpu > caps.cpuCount || vm.memoryMb * 1048576 > os.freemem()) throw new Error('Insufficient host CPU or available RAM');
  const disk=diskPath(vm);
  if(!fs.lstatSync(disk).isFile()) throw new Error('Managed disk missing or invalid');
  const args=['-daemonize','-name','nova-'+vm.id,'-uuid',vm.id,'-pidfile',path.join(runtime,vm.id+'.pid'),'-qmp','unix:'+path.join(runtime,vm.id+'.qmp')+',server=on,wait=off','-machine','q35,accel='+caps.acceleration,'-cpu',caps.kvm?'host':'max','-smp',String(vm.vcpu),'-m',String(vm.memoryMb),'-drive','file='+disk+',format=qcow2,if=virtio','-display','none','-vnc','unix:'+path.join(runtime,vm.id+'.vnc'),'-nic','user,restrict=on,model=virtio-net-pci','-serial','none'];
  if(vm.iso) {
    if(!isoList().includes(vm.iso)) throw new Error('Selected ISO is not staged');
    args.push('-drive','file='+path.join(images,vm.iso)+',media=cdrom,readonly=on','-boot',vm.isoBooted?'order=c':'order=c,once=d');
  }
  run('qemu-system-x86_64',args);
  if(!pid(vm)) throw new Error('QEMU did not remain running');
  vm.acceleration=caps.acceleration; if(vm.iso)vm.isoBooted=true; save(vm); return facts(vm);
}
function qmpPowerdown(vm) {
  return new Promise((resolve,reject)=>{
    const sock=net.createConnection(path.join(runtime,vm.id+'.qmp'));
    let buf='', stage=0, done=false;
    function finish(error){if(done)return;done=true;sock.destroy();error?reject(error):resolve();}
    sock.setTimeout(5000,()=>finish(new Error('QMP timeout')));
    sock.on('error',finish); sock.on('close',()=>finish(new Error('QMP disconnected')));
    sock.on('data',chunk=>{buf+=chunk;let i;while((i=buf.indexOf('\n'))>=0){let line=buf.slice(0,i);buf=buf.slice(i+1);
      try { const m=JSON.parse(line); if(m.error)return finish(new Error('QMP command refused'));
      if(m.QMP&&stage===0){stage=1;sock.write(JSON.stringify({execute:'qmp_capabilities'})+'\n');}
      else if('return' in m&&stage===1){stage=2;sock.write(JSON.stringify({execute:'system_powerdown'})+'\n');}
      else if('return' in m&&stage===2)return finish();
      } catch(e){return finish(e);}
    }});
  });
}
async function stop(vm){
  if(!pid(vm))return facts(vm);
  await qmpPowerdown(vm);
  for(let n=0;n<40;n++){if(!pid(vm))return facts(vm);await new Promise(r=>setTimeout(r,500));}
  throw new Error('Guest did not shut down; VM remains running');
}
async function restart(vm) {
  if (!pid(vm)) throw new Error('Start the VM before restarting');
  await stop(vm);
  // A restart never force-kills a guest that refuses an ACPI shutdown.
  vm.isoBooted=true;
  return start(vm);
}
function archive(vm,confirmName) {
  if(confirmName!==vm.name) throw new Error('VM name confirmation is required');
  if(pid(vm))throw new Error('Shut down the VM before deleting it');
  if(!fs.lstatSync(diskPath(vm)).isFile())throw new Error('Managed disk missing or invalid');
  vm.archivedAt=vm.archivedAt||new Date().toISOString();
  save(vm);
  return {id:vm.id,archived:true,archivedAt:vm.archivedAt};
}
function create(body) {
  const {name,vcpu,memoryMb,diskGb,iso}=body;
  if(typeof name!=='string'||!/^[A-Za-z0-9][A-Za-z0-9._-]{0,62}$/.test(name)|| !Number.isInteger(vcpu)||vcpu<1||vcpu>32||!Number.isInteger(memoryMb)||memoryMb<512||memoryMb>65536||!Number.isInteger(diskGb)||diskGb<4||diskGb>512)throw new Error('Invalid VM configuration');
  if(iso!==undefined && (typeof iso!=='string'||!isoList().includes(iso)))throw new Error('Select a staged ISO');
  const reserved=records().reduce((acc,vm)=>acc+vm.diskGb,0);
  const stat=fs.statfsSync(disks);
  if((reserved+diskGb)*1073741824 > Number(stat.blocks)*Number(stat.bsize) || diskGb*1073741824 > Number(stat.bavail)*Number(stat.bsize))throw new Error('Insufficient managed storage capacity');
  const vm={id:crypto.randomUUID(),name,vcpu,memoryMb,diskGb,iso,createdAt:new Date().toISOString(),acceleration:capabilities().acceleration};
  run('qemu-img',['create','-f','qcow2',diskPath(vm),diskGb+'G']);
  try{save(vm);}catch(e){fs.unlinkSync(diskPath(vm));throw e;}
  return facts(vm);
}
let busy=false;
const server=http.createServer(async(req,res)=>{
  const supplied=Buffer.from(req.headers.authorization||''),expected=Buffer.from('Bearer '+token);
  const reply=(code,data)=>{res.writeHead(code,{'Content-Type':'application/json','Cache-Control':'no-store'});res.end(JSON.stringify(data));};
  if(supplied.length!==expected.length||!crypto.timingSafeEqual(supplied,expected))return reply(401,{error:'Unauthorized'});
  const url=new URL(req.url,'http://127.0.0.1');
  if(req.method==='GET'){try{
    if(url.pathname==='/v1/host')return reply(200,capabilities());
    if(url.pathname==='/v1/images')return reply(200,isoList());
    if(url.pathname==='/v1/instances')return reply(200,all());
    return reply(404,{error:'Not found'});
  }catch(e){return reply(500,{error:e.message});}}
  if(req.method!=='POST')return reply(405,{error:'Method not allowed'});
  if(busy)return reply(409,{error:'Another VM operation is running'});
  busy=true;
  try{
    let raw='';for await(const chunk of req){raw+=chunk;if(raw.length>16384){req.destroy();throw new Error('Request too large');}}
    const body=JSON.parse(raw||'{}');
    if(url.pathname==='/v1/instances')return reply(201,create(body));
    const match=/^\/v1\/instances\/([0-9a-f-]+)\/action$/.exec(url.pathname);
    if(!match)return reply(404,{error:'Not found'});
    const vm=read(match[1]);
    if(vm.archivedAt && body.action!=='delete')return reply(404,{error:'VM is archived'});
    if(body.action==='restart')return reply(200,await restart(vm));
    if(body.action==='delete')return reply(200,archive(vm,body.confirmName));
    if(body.action==='start')return reply(200,start(vm));
    if(body.action==='stop')return reply(200,await stop(vm));
    return reply(400,{error:'Unsupported action'});
  }catch(e){return reply(409,{error:e.message});}finally{busy=false;}
});
// Relay only the selected running VM's private Unix VNC socket.
const consoles = new Set();
server.on('upgrade', (req, socket, head) => {
  const deny = (status) => socket.end('HTTP/1.1 '+status+'\r\nConnection: close\r\n\r\n');
  socket.on('error',()=>socket.destroy());
  const supplied=Buffer.from(req.headers.authorization||''), expected=Buffer.from('Bearer '+token);
  if(supplied.length!==expected.length||!crypto.timingSafeEqual(supplied,expected))return deny('401 Unauthorized');
  const match=/^\/v1\/instances\/([0-9a-f-]{36})\/console$/.exec(req.url||'');
  if(req.method!=='GET'||req.headers.upgrade!=='nova-vnc'||!match||!uuid.test(match[1])||head.length)return deny('400 Bad Request');
  if(consoles.size>=16||consoles.has(match[1]))return deny('409 Conflict');
  let vm;try{vm=read(match[1]);if(vm.archivedAt||!pid(vm))return deny('409 Conflict');}catch{return deny('404 Not Found');}
  consoles.add(vm.id);
  const guest=net.createConnection(path.join(runtime,vm.id+'.vnc'));
  let closed=false;
  const cleanup=()=>{if(closed)return;closed=true;consoles.delete(vm.id);guest.destroy();socket.destroy();};
  guest.setTimeout(10000,cleanup);
  guest.on('error',cleanup);guest.on('close',cleanup);
  socket.on('close',cleanup);
  guest.once('connect',()=>{
    guest.setTimeout(0);
    socket.write('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: nova-vnc\r\n\r\n');
    guest.pipe(socket);socket.pipe(guest);
  });
});
server.requestTimeout=35000;
server.listen(9443,'127.0.0.1',()=>console.log('Nova local compute agent ready'));
