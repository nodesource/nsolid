'use strict';
// Flags: --expose-internals

const common = require('../../common');
const assert = require('assert');
const { spawnSync } = require('child_process');
const { internalBinding } = require('internal/test/binding');
const { UV_EBADF, UV_ENOENT } = internalBinding('uv');
const binding = require(`./build/${common.buildType}/binding`);

if (process.env.NSOLID_COMMAND)
  common.skip('required to run without the Console');

if (!process.argv[2]) {
  for (const mode of ['double-stop', 'sync-stop', 'pending',
                      'lock-order', 'stale-timer', 'worker-removal',
                      'registry-lock', 'worker-inflight']) {
    const child = spawnSync(process.execPath,
                            ['--expose-internals', __filename, mode],
                            { timeout: common.platformTimeout(10000) });
    assert.ifError(child.error);
    assert.strictEqual(child.status, 0, child.stderr.toString());
  }
  return;
}

function checkProfile() {
  const profile = JSON.parse(binding.getLastProfile());
  assert(Array.isArray(profile.nodes));
}

if (process.argv[2] === 'worker-inflight') {
  const { Worker } = require('worker_threads');
  const worker = new Worker(`
    const binding = require(${JSON.stringify(require.resolve(
      `./build/${common.buildType}/binding`))});
    binding.startExitProfile();
    setInterval(() => {}, 1000);
  `, { eval: true });
  worker.on('exit', common.mustCall((code) => {
    assert.strictEqual(code, 0);
    binding.waitForCallbacks(false);
    assert.strictEqual(binding.getCompletedProfiles(), 1);
    checkProfile();
  }));
} else if (process.argv[2] === 'worker-removal') {
  const { Worker } = require('worker_threads');
  binding.watchRemoval();
  const worker = new Worker('', { eval: true });
  worker.on('exit', common.mustCall((code) => {
    assert.strictEqual(code, 0);
    assert.strictEqual(binding.checkRemoval(), UV_EBADF);
    assert.strictEqual(binding.getCompletedProfiles(), 0);
  }));
} else if (process.argv[2] === 'stale-timer') {
  binding.holdCallbacks();
  binding.startAndStopSync(0);
  checkProfile();
  assert.strictEqual(binding.startCpuProfiler(0, 10000), 0);
  setImmediate(common.mustCall(() => {
    binding.releaseCallbacks();
    // The marker expires after the old zero-duration timer has been processed.
    binding.waitForCallbacks(true);
    // Let any interrupt requested by the expired timer run on the owner thread.
    setImmediate(common.mustCall(() => {
      binding.waitForCallbacks(false);
      assert.strictEqual(binding.getCompletedProfiles(), 1);
      assert.strictEqual(binding.stopCpuProfiler(0), 0);
      setImmediate(common.mustCall(() => {
        binding.waitForCallbacks(false);
        assert.strictEqual(binding.getCompletedProfiles(), 2);
        checkProfile();
      }));
    }));
  }));
} else if (process.argv[2] === 'lock-order') {
  binding.checkLockOrder();
  setImmediate(common.mustCall(() => {
    assert.strictEqual(binding.stopSync(), 0);
    checkProfile();
  }));
} else if (process.argv[2] === 'pending') {
  binding.startAndStopSync(10000);
  checkProfile();
  setImmediate(common.mustCall(() => {
    assert.strictEqual(binding.stopSync(), UV_ENOENT);
    assert.strictEqual(binding.getLastProfile(), '');
  }));
} else {
  assert.strictEqual(binding.startCpuProfiler(0, 10000), 0);
  setImmediate(common.mustCall(() => {
    // Both stops run before the N|Solid loop can serialize the result.
    binding.holdCallbacks();
    binding.stopTwice();
    setImmediate(common.mustCall(() => {
      assert.strictEqual(binding.stopCpuProfiler(0), UV_ENOENT);
      if (process.argv[2] === 'sync-stop') {
        assert.strictEqual(binding.stopSync(), 0);
        checkProfile();
      }
      if (process.argv[2] === 'registry-lock') binding.releaseAndCheckRegistry();
      else binding.releaseCallbacks();
      binding.waitForCallbacks(false);
      assert.strictEqual(binding.getCompletedProfiles(), 1);
      if (process.argv[2] === 'sync-stop') {
        assert.strictEqual(binding.getLastProfile(), '');
      } else {
        checkProfile();
      }
      assert.strictEqual(binding.stopSync(), UV_ENOENT);
    }));
  }));
}
