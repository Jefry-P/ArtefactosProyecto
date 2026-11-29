// Build the five P2 suites against the same portable module and SDK doubles.
import {readdirSync, readFileSync} from 'node:fs';
import {basename, join} from 'node:path';
import {Ajv2020} from 'ajv/dist/2020.js';
import addFormats from 'ajv-formats';
import {cjsonSources, firmware, repo, run, sanitizeFlags, sketch, temporary} from '../host_support.mjs';

const src = join(sketch, 'src/sanitizador');
const tests = join(firmware, 'test/sanitizador');
const cj = await cjsonSources();
const flags = ['-std=c++17', '-g', ...sanitizeFlags, '-I' + cj, '-I' + join(tests, 'stubs')];
const schema = JSON.parse(readFileSync(join(repo, 'contracts/schemas/v2/common.schema.json')));
const ajv = new Ajv2020({strict: false});
addFormats(ajv);
ajv.addSchema(schema);

temporary('sentinel-p2-', cwd => {
  const build = (command, args) => run(command, args, {cwd});
  build('cc', [...sanitizeFlags, '-c', join(cj, 'cJSON.c')]);
  const sources = [
    ...readdirSync(src).filter(f => f.endsWith('.cpp')).map(f => join(src, f)),
    ...readdirSync(tests).filter(f => f.endsWith('_stub.cpp') || f === 'fake_nvs.cpp').map(f => join(tests, f)),
  ];
  build('c++', [...flags, '-c', ...sources]);
  const objects = ['cJSON.o', ...sources.map(f => basename(f, '.cpp') + '.o')];
  for (const suite of ['module', 'audit', 'gateway', 'dns', 'doh']) {
    build('c++', [...flags, join(tests, suite + '_test.cpp'), ...objects, '-o', suite]);
    build(join(cwd, suite), [cwd]);
  }
  const outputs = {
    V2SanitizadorModule: ['state_protected', 'state_doh_error', 'state_running', 'state_dns'],
    V2AuditResult: ['audit_event', 'audit_no_upstream'],
    V2DnsDetails: ['dns_event'],
    V2SanitizadorMetricValues: ['dns_metrics', 'metrics'],
    V2AckResult: ['audit_result', 'clients_page1', 'clients_page2', 'clients_result',
      'rule_result', 'rule_removed_result', 'rules_page1', 'rules_page2', 'rules_result'],
  };
  for (const [type, names] of Object.entries(outputs)) {
    const validate = ajv.getSchema(schema.$id + '#/$defs/' + type);
    for (const name of names) {
      const payload = JSON.parse(readFileSync(join(cwd, name + '.json')));
      if (!validate(payload)) throw new Error(name + ': ' + ajv.errorsText(validate.errors));
    }
  }
  console.log('P2 firmware outputs validated against V2');
});
