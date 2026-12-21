'use strict';

const common = require('../common');
const assert = require('assert');
const { spawnSync } = require('child_process');
const { Worker, isMainThread, parentPort } = require('worker_threads');
const nsolid = require('nsolid');

function readConfig() {
  return {
    app: nsolid.app,
    tags: nsolid.tags,
    tracingEnabled: nsolid.tracingEnabled,
    config: {
      app: nsolid.config.app,
      tags: nsolid.config.tags,
      tracingEnabled: nsolid.config.tracingEnabled,
    },
  };
}

if (!isMainThread) {
  parentPort.postMessage(readConfig());
  parentPort.once('message', () => {
    parentPort.postMessage(readConfig());
    parentPort.close();
  });
} else if (process.argv[2] !== 'env') {
  const env = Object.fromEntries(
    Object.entries(process.env).filter(([key]) => !key.startsWith('NSOLID_')),
  );
  const child = spawnSync(process.execPath, [__filename, 'env'], {
    env: { ...env, NSOLID_APPNAME: 'worker-env', NSOLID_TAGS: 'from-env' },
    encoding: 'utf8',
  });
  assert.ifError(child.error);
  assert.strictEqual(child.status, 0, child.stderr);
  nsolid.start({ app: 'worker-start', tags: ['from-main'], tracingEnabled: true });
  checkWorker('worker-start', ['from-main']);
} else {
  // Let automatic startup publish the environment configuration first.
  setImmediate(common.mustCall(() => checkWorker('worker-env', ['from-env'])));
}

function checkWorker(app, tags) {
  assert.strictEqual(nsolid.app, app);
  assert.deepStrictEqual(nsolid.tags, tags);
  let expected = readConfig();
  const worker = new Worker(__filename);
  let messages = 0;
  worker.on('message', common.mustCall((config) => {
    assert.deepStrictEqual(config, expected);
    if (++messages === 1) {
      nsolid.start({ tags: ['updated'] });
      expected = readConfig();
      assert.deepStrictEqual(expected.tags, ['updated']);
      worker.postMessage('again');
    }
  }, 2));
  worker.on('exit', common.mustCall((code) => assert.strictEqual(code, 0)));
}
