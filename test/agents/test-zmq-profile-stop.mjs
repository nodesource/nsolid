// Flags: --expose-internals
import { getPort, isWindows, mustCall, platformTimeout } from '../common/index.mjs';
import assert from 'node:assert';
import { fork } from 'node:child_process';
import { Worker, isMainThread, parentPort, workerData } from 'node:worker_threads';
import binding from 'internal/test/binding';

const { internalBinding } = binding;
const agent = internalBinding('nsolid_zmq_agent');
const { UV_ENOTCONN } = internalBinding('uv');

if (isMainThread) {
  if (process.argv[2] === undefined) {
    for (const mode of isWindows ? ['exit'] : ['exit', 'signal']) {
      const child = fork(import.meta.filename, [mode], {
        timeout: platformTimeout(10000),
        killSignal: 'SIGKILL',
      });
      if (mode === 'signal') {
        child.once('message', mustCall(() => child.kill('SIGTERM')));
      }
      child.on('exit', mustCall((code, signal) => {
        assert.strictEqual(code, mode === 'signal' ? null : 0);
        assert.strictEqual(signal, mode === 'signal' ? 'SIGTERM' : null);
      }));
    }
  }
  assert.strictEqual(agent.start(), 0);
  const port = getPort();
  // Creating the data handle is enough to start profiles; no server is needed.
  agent.config({
    command: `tcp://127.0.0.1:${port}`,
    data: `tcp://127.0.0.1:${port + 1}`,
    bulk: `tcp://127.0.0.1:${port + 2}`,
  });
  const state = new Int32Array(new SharedArrayBuffer(4));
  const worker = new Worker(import.meta.filename, {
    workerData: { state, mode: process.argv[2] },
  });
  worker.once('message', mustCall(() => {
    if (process.argv[2] === 'exit') {
      assert.strictEqual(agent.profile(10000), 0);
      setImmediate(() => {
        Atomics.store(state, 0, 2);
        process.exit(0);
      });
      return;
    }
    if (process.argv[2] === 'signal') {
      process.send('ready');
      // Exercise signal delivery while the main thread starts profiles too.
      for (;;) agent.profile(1);
    }
    assert.strictEqual(agent.stop(), 0);
    Atomics.store(state, 0, 1);
  }));
  if (process.argv[2] === undefined) {
    worker.on('exit', mustCall((code) => assert.strictEqual(code, 0)));
  }
} else {
  const { state, mode } = workerData;
  let result;
  do {
    result = agent.profile(10000);
    if (result === UV_ENOTCONN) {
      await new Promise(setImmediate);
    }
  } while (result === UV_ENOTCONN);
  assert.strictEqual(result, 0);
  parentPort.postMessage('ready');
  while (Atomics.load(state, 0) === 0) {
    if (mode === 'exit') {
      await new Promise(setImmediate);
    } else {
      agent.profile(1);
    }
  }
  if (Atomics.load(state, 0) === 2) {
    // Exit can drain profiles while the core callback queue is blocked.
    while (agent.profileEnd() !== 0) {
      await new Promise(setImmediate);
    }
    process.exit(0);
  }
  assert.strictEqual(agent.profile(1), UV_ENOTCONN);
  assert.strictEqual(agent.heapProfile(1, false), UV_ENOTCONN);
  assert.strictEqual(agent.heapSampling(512, 16, 0, 1), UV_ENOTCONN);
  assert.strictEqual(agent.snapshot(), UV_ENOTCONN);
}
