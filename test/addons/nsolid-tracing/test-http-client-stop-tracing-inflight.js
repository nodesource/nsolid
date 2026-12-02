// Flags: --expose-internals
'use strict';

const common = require('../../common');
const assert = require('assert');
const http = require('http');
const { once } = require('events');
const { internalBinding } = require('internal/test/binding');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const binding = require(`./build/${common.buildType}/binding`);
const { nsolid_span_id_s } = internalBinding('nsolid_api');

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

  // Remove the real consumer and wait for its flag update in this environment.
  binding.stopTracing();
  while (generateSpan(binding.kSpanHttpClient)) {
    await once(nsolidTracer, 'flagsUpdated');
  }
  res.end('ok');
  const [message] = await response;
  message.resume();
  await once(message, 'end');
  await closed;
  assert.strictEqual(span.ended, true);
  server.close();
  await once(server, 'close');
}

main().then(common.mustCall());
