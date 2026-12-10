// Flags: --expose-internals
'use strict';

const common = require('../../common');
if (!common.hasCrypto)
  common.skip('missing crypto');
const assert = require('assert');
const http2 = require('http2');
const nsolid = require('nsolid');
const dc = require('diagnostics_channel');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const binding = require(`./build/${common.buildType}/binding`);

// Check the state before onSessionHeaders queues EOF at its common tail.
dc.subscribe('http2.server.stream.created', common.mustCall(({ stream }) => {
  assert.strictEqual(stream.endAfterHeaders, true);
  assert.strictEqual(stream.readableEnded, false);
}));

nsolidTracer.once('flagsUpdated', common.mustCall(() => {
  assert(generateSpan(binding.kSpanHttpClient));
  assert(generateSpan(binding.kSpanHttpServer));
  assert(dc.tracingChannel('http2.server').hasSubscribers);

  const server = http2.createServer();
  server.on('stream', common.mustCall((stream, headers, flags) => {
    assert(flags & http2.constants.NGHTTP2_FLAG_END_STREAM);
    assert.strictEqual(stream.endAfterHeaders, true);
    stream.on('data', common.mustNotCall());
    stream.on('end', common.mustCall(() => {
      assert.strictEqual(stream.readableEnded, true);
      stream.respond();
      stream.end();
    }));
    stream.resume();
  }));
  server.listen(0, '127.0.0.1', common.mustCall(() => {
    const port = server.address().port;
    const attributes = {
      'http.method': 'GET',
      'http.status_code': 200,
      'http.url': `http://127.0.0.1:${port}/`,
      'network.protocol.version': '2',
    };
    checkTracesOnExit(binding, [{
      attributes,
      name: 'HTTP GET',
      kind: binding.kClient,
      type: binding.kSpanHttpClient,
      end_reason: binding.kSpanEndOk,
      children: [{ attributes, name: 'HTTP GET', kind: binding.kServer,
                   type: binding.kSpanHttpServer,
                   end_reason: binding.kSpanEndOk }],
    }]);
    const client = http2.connect(`http://127.0.0.1:${port}`);
    const request = client.request({}, { endStream: true });
    request.on('end', common.mustCall(() => {
      client.close();
      server.close();
    }));
    request.resume();
  }));
}));
nsolid.enableTraces();
binding.setupTracing();
