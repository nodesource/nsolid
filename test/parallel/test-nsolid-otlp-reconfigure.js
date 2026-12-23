// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('assert');
const http = require('http');
const { once } = require('events');
const { setTimeout: delay } = require('timers/promises');
const { Worker } = require('worker_threads');
const { internalBinding } = require('internal/test/binding');
const fixtures = require('../common/fixtures');
const nsolid = require('nsolid');
const api = require(require.resolve('@opentelemetry/api',
                                    { paths: [fixtures.fixturesDir] }));
const binding = internalBinding('nsolid_api');
const { kSpanDns, kSpanHttpClient, kSpanHttpServer, kSpanCustom } =
  binding.nsolid_consts;
const flags = kSpanDns | kSpanHttpClient | kSpanHttpServer | kSpanCustom;

async function waitFor(check, message) {
  for (let i = 0; i < 500; i++) {
    if (check()) return;
    await delay(10);
  }
  assert.fail(message);
}

async function main() {
  let requests = 0;
  const server = http.createServer((req, res) => {
    let size = 0;
    req.on('data', (chunk) => { size += chunk.length; });
    req.on('end', () => {
      if (req.url === '/v1/traces' && size > 0) requests++;
      res.setHeader('content-type', 'application/x-protobuf');
      res.end();
    });
  });
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const endpoint = {
    url: `http://127.0.0.1:${server.address().port}`,
    protocol: 'http',
  };
  nsolid.otel.register(api);
  const tracer = api.trace.getTracer('otlp-reconfigure');
  const enable = () => nsolid.start({
    app: 'otlp-lifecycle-test',
    otlp: 'otlp',
    otlpConfig: endpoint,
    tracingEnabled: true,
    tracingModulesBlacklist: 0,
    traceSampleRate: 1,
    pauseMetrics: true,
  });

  enable();
  await waitFor(() => binding.trace_flags[0] === flags, 'initial enable');
  tracer.startSpan('first endpoint').end();
  await waitFor(() => requests > 0, 'initial export');

  for (const otlp of ['datadog', 'dynatrace', 'newrelic']) {
    // Native configuration bypasses the JavaScript removed-exporter filter.
    binding.updateConfig(JSON.stringify({ otlp, otlpConfig: endpoint }));
    await waitFor(() => binding.trace_flags[0] === 0, `disable ${otlp}`);
    tracer.startSpan('removed exporter').end();
    enable();
    await waitFor(() => binding.trace_flags[0] === flags, `re-enable after ${otlp}`);
    const exported = requests;
    tracer.startSpan('after removed exporter').end();
    await waitFor(() => requests > exported, `export after ${otlp}`);
  }

  for (let i = 0; i < 5; i++) {
    nsolid.start({ otlp: null });
    await waitFor(() => binding.trace_flags[0] === 0, 'disable');
    assert.strictEqual(nsolid.config.otlp, undefined);
    // Keep worker additions/removals ordered while exporters are disabled.
    const worker = new Worker('setTimeout(() => {}, 50)', { eval: true });
    const [code] = await once(worker, 'exit');
    assert.strictEqual(code, 0);
    // The idle configuration loop must also tolerate unrelated invalid metadata.
    nsolid.start({ app: 123 });
    enable();
    await waitFor(() => binding.trace_flags[0] === flags, 're-enable');
  }

  // Queue enables before the preceding disable has reached the agent loop.
  for (let i = 0; i < 50; i++) {
    nsolid.start({ otlp: null });
    enable();
  }
  nsolid.start({ tracingModulesBlacklist: flags & ~kSpanCustom });
  await waitFor(() => binding.trace_flags[0] === kSpanCustom, 'queued enable');
  const exported = requests;
  tracer.startSpan('after queued enable').end();
  await waitFor(() => requests > exported, 'export after queued enable');
  nsolid.start({ otlp: null });
  await waitFor(() => binding.trace_flags[0] === 0, 'final disable');
  server.close();
  await once(server, 'close');
}

main().then(common.mustCall());
