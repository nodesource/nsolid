'use strict';
const common = require('../../common');
const fixtures = require('../../common/fixtures');
const assert = require('assert');
const { spawnSync } = require('child_process');

if (process.argv[2] === 'child') {
  const addon = require(`./build/${common.buildType}/binding`);
  const inflight = process.argv[4] === 'inflight';
  const count = process.argv[4] === 'burst' ? 150 : 1;
  const { internalBinding } = require('internal/test/binding');
  const binding = internalBinding('nsolid_api');
  const api = require(require.resolve('@opentelemetry/api', {
    paths: [fixtures.fixturesDir],
  }));
  require('nsolid').otel.register(api);
  addon.prepare(process.argv[4] === 'timeout', inflight, count);
  binding.trace_flags[0] = binding.nsolid_consts.kSpanCustom;
  binding.trace_sample_rate[0] = 1;
  for (let i = 0; i < count; i++) {
    if (!inflight) api.trace.getTracer('exit').startSpan('last').end();
    binding.pushDnsBucket(1, 'exit.test', '');
  }
  addon.queueCommand();
  if (inflight) addon.waitForBatch();
  if (process.argv[3] === 'explicit') process.exit(0);
} else {
  for (const mode of ['normal', 'explicit']) {
    for (const wait of ['flush', 'burst', 'timeout', 'inflight']) {
      const child = spawnSync(process.execPath, [
        '--expose-internals', __filename, 'child', mode, wait,
      ], {
        timeout: common.platformTimeout(5000),
      });
      assert.ifError(child.error);
      assert.strictEqual(child.signal, null, child.stderr.toString());
      assert.strictEqual(child.status, 0, child.stderr.toString());
    }
  }
}
