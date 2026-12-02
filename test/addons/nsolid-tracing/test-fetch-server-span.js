// Flags: --expose-internals
'use strict';

const common = require('../../common');
const assert = require('assert');
const http = require('http');
const dc = require('diagnostics_channel');
const { once } = require('events');
const { internalBinding } = require('internal/test/binding');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const binding = require(`./build/${common.buildType}/binding`);
const { nsolid_span_id_s } = internalBinding('nsolid_api');

checkTracesOnExit(binding, [200, 503].map((status) => ({
  name: 'HTTP GET',
  kind: binding.kServer,
  type: binding.kSpanHttpServer,
  end_reason: binding.kSpanEndOk,
  attributes: { 'http.status_code': status },
})));

async function main() {
  binding.setupTracing(binding.kSpanHttpServer);
  while (!generateSpan(binding.kSpanHttpServer)) {
    await once(nsolidTracer, 'flagsUpdated');
  }
  assert.strictEqual(generateSpan(binding.kSpanHttpClient), 0);
  dc.subscribe('undici:request:create', common.mustCall(({ request }) => {
    assert.strictEqual(request[nsolid_span_id_s], undefined);
  }));

  const server = http.createServer(common.mustCall(async (req, res) => {
    if (req.url === '/upstream') {
      res.writeHead(503);
      res.end('upstream');
      return;
    }
    const span = req[nsolid_span_id_s];
    assert.strictEqual(span.ended, false);
    const response = await fetch(`http://127.0.0.1:${server.address().port}/upstream`);
    await response.text();
    assert.strictEqual(span.ended, false);
    res.end('done');
  }, 2));
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');
  const req = http.get({ host: '127.0.0.1', port: server.address().port, agent: false });
  const [res] = await once(req, 'response');
  assert.strictEqual(res.statusCode, 200);
  res.resume();
  await once(res, 'end');
  server.close();
  await once(server, 'close');
}

main().then(common.mustCall());
