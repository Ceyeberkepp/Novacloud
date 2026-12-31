import test from 'node:test';
import assert from 'node:assert/strict';
import {discoverMailSettings,discoverableMailDomain} from '../server/mail-discovery.mjs';

test('Cyverax discovery proposes only requested domain SRV settings without credentials',async()=>{
  const queries=[];
  const result=await discoverMailSettings('private.user@example.com',{resolveSrv: async name=>{
    queries.push(name);
    if(name==='_submission._tcp.example.com')return [{name:'mail.example.com.',port:587,priority:0,weight:1}];
    if(name==='_imaps._tcp.example.com')return [{name:'mail.example.com.',port:993,priority:0,weight:1}];
    throw Object.assign(Error('no answer'),{code:'ENODATA'});
  }});
  assert.equal(queries.length,4);assert.ok(queries.every(q=>q.endsWith('.example.com')&&!q.includes('private.user')));
  assert.equal(result.credentialsSent,false);assert.equal(result.connected,false);assert.ok(result.candidates.every(c=>c.requiresReview));
  assert.equal(result.candidates.find(c=>c.protocol==='smtp').security,'starttls');
  assert.equal(result.candidates.find(c=>c.protocol==='imap').security,'tls');
});
test('known provider OAuth remains required and invalid names fail before discovery',async()=>{
  const result=await discoverMailSettings('a@outlook.com',{resolveSrv:()=>assert.fail('Known provider profile')});
  assert.ok(result.candidates.every(c=>c.authentication==='oauth-required'));
  for(const v of ['a@127.0.0.1','a@localhost','a@http://bad.com'])assert.throws(()=>discoverableMailDomain(v));
});
