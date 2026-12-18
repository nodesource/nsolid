// Flags: --expose-internals
import { mustCall, mustSucceed } from '../common/index.mjs';
import assert from 'node:assert';
import {
  GRPCServer,
  TestClient,
} from '../common/nsolid-grpc-agent/index.js';

for (const paused of [false, true]) {
  await new Promise((resolve) => {
    const grpcServer = new GRPCServer();
    grpcServer.start(mustSucceed((port) => {
      let collected = false;
      grpcServer.on('metrics', () => { collected = true; });
      grpcServer.once('command', mustCall(async ({ agentId }) => {
        const checkMetrics = mustCall(async () => {
          const before = BigInt(Date.now()) * 1_000_000n;
          const { data, requestId } = await grpcServer.metrics(agentId);
          assert.strictEqual(data.msg.common.requestId, requestId);
          assert.strictEqual(data.msg.common.command, 'metrics');
          assert.strictEqual(data.msg.common.error, null);
          const metrics = data.msg.body.resourceMetrics[0].scopeMetrics[0].metrics;
          assert.ok(metrics.length > 0);
          for (const metric of metrics) {
            for (const point of metric[metric.data].dataPoints) {
              assert.ok(BigInt(point.timeUnixNano) >= before);
            }
          }
          const rss = metrics.find((metric) => metric.name === 'rss');
          assert.ok(BigInt(rss.gauge.dataPoints[0].asInt) > 0n);
        }, 2);

        await checkMetrics();
        await checkMetrics();
        assert.strictEqual(collected, false);

        const nextMetrics = new Promise((resolve) => {
          function onMetrics(data) {
            const metrics = data.resourceMetrics[0].scopeMetrics[0].metrics;
            if (metrics.some((metric) => metric.name === 'heapUsed')) {
              grpcServer.off('metrics', onMetrics);
              resolve();
            }
          }
          grpcServer.on('metrics', onMetrics);
        });
        await grpcServer.reconfigure(agentId, { pauseMetrics: false, interval: 100 });
        await nextMetrics;
        const { data } = await grpcServer.metrics(agentId);
        const metrics = data.msg.body.resourceMetrics[0].scopeMetrics[0].metrics;
        assert.ok(metrics.some((metric) => metric.name === 'heapUsed'));
        await child.shutdown(0);
        grpcServer.close();
        resolve();
      }));

      const child = new TestClient([], {
        stdio: ['inherit', 'inherit', 'inherit', 'ipc'],
        env: {
          NSOLID_GRPC: `localhost:${port}`,
          NSOLID_GRPC_INSECURE: 1,
          NSOLID_INTERVAL: 3600000,
          NSOLID_PAUSE_METRICS: paused ? 1 : 0,
        },
      });
    }));
  });
}
