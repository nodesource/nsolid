// Flags: --expose-internals
import { mustCall, mustSucceed, platformTimeout } from '../common/index.mjs';
import assert from 'node:assert';
import { fork } from 'node:child_process';
import { once } from 'node:events';
import binding from 'internal/test/binding';
import { GRPCServer } from '../common/nsolid-grpc-agent/index.js';

const agent = binding.internalBinding('nsolid_grpc_agent');

if (process.argv[2]) {
  assert.strictEqual(agent.start(), 0);
  process.send('started');
  await once(process, 'message');
  if (process.argv[2] === 'fail') {
    const keep = Array.from({ length: 200000 }, (_, i) => ({ i, value: `item-${i}` }));
    assert.strictEqual(agent.heapProfile(1, false), 0);
    // Keep a multi-chunk heap profile alive until the server rejects it.
    await once(process, 'message');
    assert.strictEqual(keep.length, 200000);
  }
  assert.strictEqual(agent.profile(60000), 0);
  process.send('exiting', () => process.exit(0));
} else {
  for (const mode of ['hang', 'fail']) {
    const server = new GRPCServer({ hangAssets: mode === 'hang', failFirstAsset: mode === 'fail' });
    const port = await new Promise((resolve) => server.start(mustSucceed(resolve)));
    let child;
    try {
      const connected = once(server, 'command');
      const rejected = mode === 'fail' ? once(server, 'asset_failed') : null;
      server.once('exit', mustCall());
      child = fork(import.meta.filename, [mode], {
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
      const exiting = new Promise((resolve) => child.on('message', (message) => {
        if (message === 'exiting') resolve();
      }));
      const start = Date.now();
      child.send('go');
      if (rejected) {
        await Promise.race([
          rejected,
          exited.then((status) => assert.fail(`Exited before rejecting the upload: ${status}`)),
        ]);
        child.send('continue');
      }
      await Promise.race([
        exiting,
        exited.then((status) => assert.fail(`Exited before starting the exit test: ${status}`)),
      ]);
      const [code, signal] = await exited;
      assert.strictEqual(code, 0);
      assert.strictEqual(signal, null);
      if (mode === 'hang') {
        assert.ok(Date.now() - start >= 4000, 'Did not wait for the pending upload');
      }
    } finally {
      if (child?.exitCode === null && child.signalCode === null) child.kill('SIGKILL');
      server.close();
    }
  }
}
