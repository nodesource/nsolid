// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('node:assert');
const { isMainThread, Worker } = require('node:worker_threads');
const { internalBinding } = require('internal/test/binding');
const { codes } = require('internal/errors');
const nsolid = require('nsolid');
const binding = internalBinding('nsolid_api');

assert.strictEqual(nsolid.on, undefined);
for (const name of ['onCustomCommand', 'customCommandResponse', 'attachRequestToCustomCommand']) {
  assert.strictEqual(binding[name], undefined);
}
assert.strictEqual(codes.ERR_NSOLID_CUSTOM_COMMAND_ALREADY_RETURNED, undefined);
assert.strictEqual(codes.ERR_NSOLID_CUSTOM_COMMAND_OUT_OF_MEMORY, undefined);
assert.throws(() => require('internal/nsolid_custom_commands'), { code: 'MODULE_NOT_FOUND' });

// Built-in Console operations still have their runtime bindings.
for (const name of ['profile', 'profileEnd', 'heapProfile', 'heapSampling', 'snapshot']) {
  assert.strictEqual(typeof nsolid[name], 'function');
}
for (const name of ['getProcessMetrics', 'updateConfig', 'getThreadName']) {
  assert.strictEqual(typeof binding[name], 'function');
}

if (isMainThread) {
  // Legacy transport configuration keeps its warning-and-ignore behavior.
  nsolid.start({ command: 9001 });
  assert.strictEqual(nsolid.config.command, undefined);
  new Worker(__filename).on('exit', common.mustCall((code) => {
    assert.strictEqual(code, 0);
  }));
}
