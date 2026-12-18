'use strict';
const common = require('../../common');
if (common.isWindows)
  common.skip('POSIX signal handlers are required');

const assert = require('assert');
const { fork } = require('child_process');
const { signals } = require('os').constants;

if (process.argv[2] === 'child') {
  const [signal, mode] = process.argv.slice(3);
  const binding = require(`./build/${common.buildType}/binding`);
  binding.setExitInfo(signals[signal], null, true);
  setInterval(() => {}, 10000);

  if (mode === 'stop') {
    const { internalBinding } = require('internal/test/binding');
    const { Signal } = internalBinding('signal_wrap');
    const wrap = new Signal();
    wrap.onsignal = common.mustNotCall();
    assert.strictEqual(wrap.start(signals[signal]), 0);
    assert.strictEqual(wrap.stop(), 0);
    wrap.close();
  } else if (mode === 'once') {
    process.once(signal, common.mustCall(() => process.send('ready')));
  } else {
    const listener = () => {};
    process.on(signal, listener);
    if (mode === 'remaining') {
      process.once(signal, common.mustCall(() => process.send('ready')));
    }
    process.removeListener(signal, listener);
  }
  process.send('ready');
  return;
}

for (const signal of ['SIGINT', 'SIGTERM', 'SIGHUP']) {
  for (const mode of ['remove', 'once', 'remaining', 'stop']) {
    const child = fork(__filename, ['child', signal, mode], {
      stdio: 'pipe',
      execArgv: ['--expose-internals'],
    });
    child.on('message', common.mustCall((message) => {
      assert.strictEqual(message, 'ready');
      child.kill(signal);
    }, mode === 'once' || mode === 'remaining' ? 2 : 1));
    let stdout = '';
    child.stdout.on('data', (data) => { stdout += data; });
    let stderr = '';
    child.stderr.on('data', (data) => { stderr += data; });
    child.on('close', common.mustCall((code, actualSignal) => {
      assert.strictEqual(code, null, stderr);
      assert.strictEqual(actualSignal, signal, stderr);
      assert.strictEqual(stdout, 'at_exit_hook', stderr);
    }));
  }
}
