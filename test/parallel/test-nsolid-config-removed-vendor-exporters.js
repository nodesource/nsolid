'use strict';

const common = require('../common');
const assert = require('node:assert');
const { spawnSync } = require('node:child_process');
const { writeFileSync } = require('node:fs');
const { join } = require('node:path');
const tmpdir = require('../common/tmpdir');

tmpdir.refresh();
const packagePath = join(tmpdir.path, 'package.json');
for (const otlp of ['datadog', 'dynatrace', 'newrelic']) {
  const config = { otlp, otlpConfig: { key: 'secret', token: 'secret' } };
  writeFileSync(packagePath, JSON.stringify({ nsolid: config }));
  for (const source of ['api', 'env', 'package']) {
    const env = { NSOLID_PACKAGE_JSON: '' };
    if (source === 'env') {
      env.NSOLID_OTLP = otlp;
      env.NSOLID_OTLP_CONFIG = JSON.stringify(config.otlpConfig);
    } else if (source === 'package') {
      env.NSOLID_PACKAGE_JSON = packagePath;
    }
    const result = spawnSync(process.execPath, ['-e', `
      const assert = require('node:assert');
      const nsolid = require('nsolid');
      const config = ${source === 'api' ? JSON.stringify(config) : '{}'};
      nsolid.start(config);
      nsolid.start(config);
      assert.strictEqual(nsolid.config.otlp, undefined);
      assert.strictEqual(nsolid.config.otlpConfig, undefined);
      const { Worker } = require('node:worker_threads');
      new Worker("require('nsolid')", { eval: true });
      new Worker("require('nsolid')", { eval: true });
    `], { env, encoding: 'utf8', timeout: common.platformTimeout(15000) });
    assert.ifError(result.error);
    assert.strictEqual(result.status, 0, result.stderr);
    assert.strictEqual(result.stderr.split('[NSOLID_VENDOR_EXPORTER_REMOVED]').length - 1, 1);
    assert.match(result.stderr, /Use NSOLID_OTLP=otlp/);
    assert.doesNotMatch(result.stderr, /secret/);
  }
}
