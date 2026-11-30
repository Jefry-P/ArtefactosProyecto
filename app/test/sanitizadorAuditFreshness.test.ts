import {test} from 'node:test';
import assert from 'node:assert/strict';
import {readFileSync} from 'node:fs';
import {currentAudit} from '../src/features/sanitizador/model';
const fixture=(name:string)=>JSON.parse(readFileSync(new URL('../../contracts/fixtures/v2/'+name,import.meta.url),'utf8'));
test('audit projection rejects old jobs, boots, devices, errors and stale state',()=>{
 const s=fixture('states/sanitizador.valid.json'),e=fixture('events/sanitizador.audit.valid.json');
 e.device_id=s.device_id;e.boot_id=s.boot_id;
 const audit=e.payload.details;
 s.payload.module.audit_status='complete';s.payload.module.audit_job_id=audit.job_id;
 const view={audit:null,auditBoot:null};
 assert.equal(currentAudit(s,view,[e],true)?.audit.job_id,audit.job_id);
 assert.equal(currentAudit(s,view,[e],false),null);
 for(const audit_status of ['error','idle','running']){
  const x=structuredClone(s);x.payload.module.audit_status=audit_status;
  assert.equal(currentAudit(x,{audit,auditBoot:s.boot_id},[e],true),null);
 }
 const other=structuredClone(s);other.payload.module.audit_job_id='other-job';
 assert.equal(currentAudit(other,{audit,auditBoot:s.boot_id},[e],true),null);
 assert.equal(currentAudit(s,view,[{...e,boot_id:'old-boot'}],true),null);
 assert.equal(currentAudit(s,view,[{...e,device_id:'other-device'}],true),null);
 assert.equal(currentAudit(s,{audit,auditBoot:'old-boot'},[],true),null);
 assert.equal(currentAudit(s,{audit,auditBoot:s.boot_id},[],true)?.audit,audit);
});
