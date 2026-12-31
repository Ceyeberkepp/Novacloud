// Cyverax mail endpoint discovery contract (DNS SRV, documented provider
// profiles). Discovery proposes settings only. No connection, authentication,
// mailbox read, sending, arbitrary URL fetch or saved credential is involved.
import {Resolver} from 'node:dns/promises';
import {domainToASCII} from 'node:url';
import {isIP} from 'node:net';

const services=[
 ['_submissions._tcp','smtp','tls'],
 ['_submission._tcp','smtp','starttls'],
 ['_imaps._tcp','imap','tls'],
 ['_imap._tcp','imap','starttls']
];
const terminalDns=new Set(['ENODATA','ENOTFOUND','ENOTIMP']);
function validHost(input){
 if(typeof input!=='string'||input.length>254||!input)return null;
 const host=input.replace(/\.$/,'').toLowerCase();
 if(isIP(host)||!host.includes('.')||host.endsWith('.localhost')||!host.split('.').every(l=>/^[a-z0-9](?:[a-z0-9-]{0,61}[a-z0-9])?$/.test(l)))return null;
 return host;
}
export function discoverableMailDomain(address){
 if(typeof address!=='string'||address.length>254||/[\s\x00-\x1f\x7f<>]/.test(address)||address.split('@').length!==2)throw Error('Enter a valid email address.');
 const [local,domain]=address.split('@');
 if(!local||local.length>64||local.startsWith('.')||local.endsWith('.')||local.includes('..')||domain.endsWith('.')||/[\/\\:#?]/.test(domain))throw Error('Enter a valid email address.');
 const host=validHost(domainToASCII(domain));if(!host)throw Error('Enter a valid email domain.');
 return host;
}
function candidate(protocol,security,host,port,source,authentication,priority=0,weight=0){
 return {protocol,host,port,security,source,authentication,priority,weight,requiresReview:true};
}
function providerProfile(domain){
 if(['gmail.com','googlemail.com'].includes(domain))return [
  candidate('smtp','starttls','smtp.gmail.com',587,'documented-provider','oauth-or-provider-app-password'),
  candidate('imap','tls','imap.gmail.com',993,'documented-provider','oauth-or-provider-app-password')
 ];
 if(['outlook.com','hotmail.com','live.com'].includes(domain))return [
  candidate('smtp','starttls','smtp-mail.outlook.com',587,'documented-provider','oauth-required'),
  candidate('imap','tls','outlook.office365.com',993,'documented-provider','oauth-required')
 ];
 return null;
}
function boundedRecord(row,protocol){
 if(!row||typeof row!=='object')return null;
 const host=validHost(row.name),port=row.port,priority=row.priority,weight=row.weight;
 if(!host||!Number.isSafeInteger(port)||port<1||port>65535||protocol==='smtp'&&port===25||
   !Number.isSafeInteger(priority)||priority<0||priority>65535||!Number.isSafeInteger(weight)||weight<0||weight>65535)return null;
 return {host,port,priority,weight};
}
export async function discoverMailSettings(address,{resolveSrv,timeoutMs=3500}={}){
 const domain=discoverableMailDomain(address);
 const provider=providerProfile(domain);
 if(provider)return {format:1,state:'candidates',domain,candidates:provider,unavailable:[],connected:false,credentialsSent:false};
 let resolver;
 if(!resolveSrv){resolver=new Resolver({timeout:1500,tries:1});resolveSrv=name=>resolver.resolveSrv(name);}
 if(typeof resolveSrv!=='function'||!Number.isSafeInteger(timeoutMs)||timeoutMs<1||timeoutMs>10_000)throw Error('Invalid mail discovery resolver.');
 let timer;const timeout=new Promise(resolve=>{timer=setTimeout(()=>resolve(null),timeoutMs);});
 const lookups=services.map(async ([name,protocol,security])=>{
  try{
   // Only domain is used; the account's local part and password stay local.
   const rows=await resolveSrv(name+'.'+domain);
   if(!Array.isArray(rows)||rows.length>64)return {state:'unavailable',records:[]};
   if(rows.some(r=>r?.name==='.'||r?.name===''))return {state:'disabled',protocol,security,records:[]};
   return {state:'observed',records:rows.map(row=>boundedRecord(row,protocol)).filter(Boolean).map(row=>candidate(protocol,security,row.host,row.port,'dns-srv','unknown',row.priority,row.weight))};
  }catch(error){return {state:terminalDns.has(error?.code)?'missing':'unavailable',records:[]};}
 });
 let result;try{result=await Promise.all(lookups.map(lookup=>Promise.race([lookup,timeout.then(()=>({state:'unavailable',records:[]}))])));}
 finally{clearTimeout(timer);resolver?.cancel();}
 if(!result)return {format:1,state:'unavailable',domain,candidates:[],unavailable:services.map(x=>x[0]),connected:false,credentialsSent:false};
 const seen=new Set(),candidates=[];
 for(const record of result.flatMap(x=>x.records).sort((a,b)=>a.protocol.localeCompare(b.protocol)||a.priority-b.priority||(a.security==='tls'?0:1)-(b.security==='tls'?0:1)||b.weight-a.weight||a.host.localeCompare(b.host)||a.port-b.port)){
  const key=[record.protocol,record.security,record.host,record.port].join('|');
  if(!seen.has(key)&&candidates.filter(x=>x.protocol===record.protocol).length<8){seen.add(key);candidates.push(record);}
 }
 const unavailable=result.flatMap((r,i)=>r.state==='unavailable'?[services[i][0]]:[]);
 const disabled=result.flatMap((r,i)=>r.state==='disabled'?[services[i][0]]:[]);
 return {format:1,state:candidates.length?'candidates':unavailable.length?'unavailable':'not-found',domain,candidates,unavailable,disabled,connected:false,credentialsSent:false};
}
