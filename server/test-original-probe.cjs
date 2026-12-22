const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const { test } = require('node:test');
const { OriginalCompute } = require('./originalCompute.cjs');

test('administrator boot probe runs real read-only VM and respects lifecycle lock', async () => {
  const root=fs.mkdtempSync(path.join(os.tmpdir(),'nova-probe-'));
  const images=path.join(root,'images'),state=path.join(root,'state');
  fs.mkdirSync(images,{mode:0o700});fs.mkdirSync(state,{mode:0o700});
  const original={};
  for(const key of ['NOVA_NATIVE_IMAGE_DIR','NOVA_NATIVE_STATE_DIR','NOVA_NATIVE_VMM'])original[key]=process.env[key];
  process.env.NOVA_NATIVE_IMAGE_DIR=images;
  process.env.NOVA_NATIVE_STATE_DIR=state;
  process.env.NOVA_NATIVE_VMM=path.resolve(__dirname,'../native-vmm/nova-vmm');
  const compute=new OriginalCompute();
  try {
    const boot=Buffer.alloc(512);
    Buffer.from([0xb0,0x4e,0xe6,0xe9,0xf4]).copy(boot);
    boot[510]=0x55;boot[511]=0xaa;
    fs.writeFileSync(path.join(images,'boot.raw'),boot,{mode:0o600});
    const vm=compute.create({name:'lab',vcpu:1,memoryMb:1,iso:'boot.raw'});
    const disk=path.join(state,vm.id,'disk.raw');
    await assert.rejects(compute.bootProbe(vm.id,0),/budget/);
    const pending=compute.bootProbe(vm.id,20);
    await assert.rejects(compute.bootProbe(vm.id,20),/idle probe/);
    await assert.rejects(compute.action(vm.id,'start'),/operation in progress/);
    const result=await pending;
    assert.equal(result.diagnostic,true);
    assert.equal(result.readOnly,true);
    assert.equal(result.result,'halted');
    assert.equal(result.instructions,3);
    assert.equal(result.outputBytes,1);
    assert.deepEqual(fs.readFileSync(disk),boot);
    assert.equal(compute.list().instances[0].status,'Stopped');
    assert.equal((await compute.bootProbe(vm.id,1)).result,'budget');
    await assert.rejects(compute.bootProbe('no-such-vm'),/not found/);
    await compute.action(vm.id,'start');
    await assert.rejects(compute.bootProbe(vm.id,20),/stopped VM/);
    await compute.action(vm.id,'stop');
  } finally {
    compute.close();
    for(const [key,val] of Object.entries(original)) {
      if(val===undefined)delete process.env[key];else process.env[key]=val;
    }
    fs.rmSync(root,{recursive:true,force:true});
  }
});
