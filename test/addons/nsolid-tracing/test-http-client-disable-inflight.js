// Flags: --expose-internals
'use strict';

const common = require('../../common');
const assert = require('assert');
const http = require('http');
const { once } = require('events');
const { internalBinding } = require('internal/test/binding');
const { nsolidApi } = require('internal/async_hooks');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const binding = require(`./build/${common.buildType}/binding`);
const { nsolid_span_id_s } = internalBinding('nsolid_api');

checkTracesOnExit(binding, [{
  name: 'HTTP GET',
  kind: binding.kClient,
  type: binding.kSpanHttpClient,
  end_reason: binding.kSpanEndOk,
  attributes: { 'http.status_code': 200, 'http.status_text': 'OK' },
}]);

async function main() {
  binding.setupTracing(binding.kSpanHttpClient);
  while (!generateSpan(binding.kSpanHttpClient)) {
    await once(nsolidTracer, 'flagsUpdated');
  }
  const server = http.createServer();
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const incoming = once(server, 'request');
  const req = http.get({ host: '127.0.0.1', port: server.address().port, agent: false });
  const span = req[nsolid_span_id_s];
  assert(span._isSampled());
  const response = once(req, 'response');
  const closed = once(req, 'close');
  const [, res] = await incoming;

  // Keep the native consumer alive to verify export of the disabled JS path.
  const flags = nsolidApi.traceFlags;
  nsolidApi.traceFlags = new Uint32Array(1);
  res.end('ok');
  const [message] = await response;
  message.resume();
  await once(message, 'end');
  await closed;
  assert.strictEqual(generateSpan(binding.kSpanHttpClient), 0);
  assert.strictEqual(span.ended, true);
  nsolidApi.traceFlags = flags;
  server.close();
  await once(server, 'close');
}

main().then(common.mustCall());
