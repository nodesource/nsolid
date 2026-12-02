// Flags: --expose-internals
import { isWindows, mustCall, mustSucceed, platformTimeout } from '../common/index.mjs';
import assert from 'node:assert';
import { fork } from 'node:child_process';
import { once } from 'node:events';
import { setTimeout } from 'node:timers/promises';
import { Worker, isMainThread, parentPort, workerData } from 'node:worker_threads';
import binding from 'internal/test/binding';
import nsolid from 'nsolid';
import { GRPCServer } from '../common/nsolid-grpc-agent/index.js';

const { internalBinding } = binding;
const agent = internalBinding('nsolid_grpc_agent');
const unavailable = 404;

if (!isMainThread) {
  const { state, mode } = workerData;
  assert.strictEqual(agent.profile(10000), 0);
  parentPort.postMessage('ready');
  while (Atomics.load(state, 0) === 0) {
    if (mode === 'exit') {
      await new Promise(setImmediate);
    } else {
      agent.profile(1);
      agent.heapSampling(512, 16, 0, 1);
    }
  }
  if (mode === 'exit') {
    // Complete synchronously: ordinary exit holds the core command lock.
    while (agent.profileEnd() !== 0) await new Promise(setImmediate);
  } else {
    assert.strictEqual(agent.profile(1), unavailable);
    assert.strictEqual(agent.heapProfile(1, false), unavailable);
    assert.strictEqual(agent.heapSampling(512, 16, 0, 1), unavailable);
    assert.strictEqual(agent.snapshot(), unavailable);
  }
} else if (process.argv[2] !== undefined) {
  const mode = process.argv[2];
  assert.strictEqual(agent.start(), 0);
  process.send('started');
  await once(process, 'message');
  // The parent waits for actual delivery before testing signal shutdown there.
  if (mode === 'signal-lock') {
    agent.armProfileStartSignalForTesting();
    agent.snapshot();
    assert.fail('Profile start returned without delivering SIGTERM');
  } else if (mode === 'disable') {
    assert.strictEqual(agent.profile(10000), 0);
    assert.strictEqual(agent.heapSampling(512, 16, 0, 10000), 0);
    assert.strictEqual(agent.heapProfile(10000, false), 0);
    nsolid.start({ grpc: null, saas: null, pauseMetrics: true });
    // Let the agent apply the asynchronous configuration before any results.
    await setTimeout(500);
    assert.strictEqual(agent.heapSamplingEnd(), 0);
    assert.strictEqual(agent.heapProfileEnd(), 0);
    // Leave CPU profiling active so DoExit calls stop(true), which must retire
    // the undeliverable reservations before joining.
    process.exit(0);
  } else if (mode === 'results') {
    assert.strictEqual(agent.profile(1), 0);
    assert.strictEqual(agent.heapSampling(512, 16, 0, 1), 0);
    assert.strictEqual(agent.heapProfile(10000, false), 0);
    // Snapshot and heap profiling share a core profiler, but not a reservation.
    // This failure must roll back only the snapshot reservation.
    assert.notStrictEqual(agent.snapshot(), 0);
    while (agent.heapProfileEnd() !== 0) await new Promise(setImmediate);
    process.once('message', mustCall(() => {
      assert.strictEqual(agent.snapshot(), 0);
      process.once('message', () => process.exit(0));
    }));
    setInterval(() => {}, 1000);
  } else {
    const state = new Int32Array(new SharedArrayBuffer(4));
    const worker = new Worker(import.meta.filename, { workerData: { state, mode } });
    await once(worker, 'message');
    if (mode === 'start') {
      process.send('ready');
      // The signal may interrupt either JS thread during a start/core callback.
      for (;;) {
        agent.profile(1);
        agent.heapSampling(512, 16, 0, 1);
        agent.heapProfile(1, false);
        agent.snapshot();
      }
    }
    assert.strictEqual(agent.profile(10000), 0);
    if (mode === 'exit') {
      Atomics.store(state, 0, 1);
      process.exit(0);
    }
    assert.strictEqual(agent.stopForTesting(), 0);
    Atomics.store(state, 0, 1);
    assert.deepStrictEqual(await once(worker, 'exit'), [0]);
  }
} else {
  const server = new GRPCServer();
  const port = await new Promise((resolve) => server.start(mustSucceed(resolve)));
  async function run(mode, signal) {
    const connected = once(server, 'command');
    const child = fork(import.meta.filename, [mode], {
      env: {
        ...process.env,
        NSOLID_GRPC: `localhost:${port}`,
        NSOLID_GRPC_INSECURE: '1',
      },
      timeout: platformTimeout(20000),
      killSignal: 'SIGKILL',
    });
    const exited = once(child, 'exit');
    await Promise.race([
      Promise.all([once(child, 'message'), connected]),
      exited.then((status) => assert.fail(`Exited before connecting: ${status}`)),
    ]);
    if (mode === 'start') {
      child.once('message', mustCall(() => child.kill(signal)));
    } else if (mode === 'results') {
      // Register listeners before allowing the child to produce any results.
      const profiles = Promise.all(['profile', 'heap_profile', 'heap_sampling'].map((type) =>
        once(server, type).then(([data]) => {
          assert.ok(!data.msg.common.error);
          assert.ok(JSON.parse(data.msg.data));
        })));
      child.send('go');
      await Promise.race([
        profiles,
        exited.then((status) => assert.fail(`Exited before profiles: ${status}`)),
      ]);
      const snapshot = once(server, 'snapshot');
      child.send('snapshot');
      const [data] = await Promise.race([
        snapshot,
        exited.then((status) => assert.fail(`Exited before snapshot: ${status}`)),
      ]);
      assert.ok(!data.msg.common.error);
      assert.ok(JSON.parse(data.msg.data));
      if (signal) child.kill(signal);
      else child.send('exit');
    }
    if (mode !== 'results') child.send('go');
    assert.deepStrictEqual(await exited, signal ? [null, signal] : [0, null]);
  }
  try {
    if (!isWindows) await run('signal-lock', 'SIGTERM');
    // Native failure rollback and result delivery followed by stop(true) drain.
    await run('results');
    await run('disable');
    await run('exit');
    await run('stop');
    if (!isWindows) {
      for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP']) {
        await run('start', signal);
        await run('results', signal);
      }
    }
  } finally {
    server.close();
  }
}
