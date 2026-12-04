// Flags: --expose-internals
'use strict';

const common = require('../../common');
if (!common.hasCrypto)
  common.skip('missing crypto');
const assert = require('assert');
const http2 = require('http2');
const nsolid = require('nsolid');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const binding = require(`./build/${common.buildType}/binding`);

const originalTraceparent =
  '00-11111111111111111111111111111111-1111111111111111-01';
const cases = ['defaults', 'explicit', 'existing', 'mixed', 'pseudo',
               'duplicate', 'object'];
const server = http2.createServer();
let tracing = false;
let client;

server.on('stream', common.mustCall((stream, headers, flags, rawHeaders) => {
  const values = [];
  for (let i = 0; i < rawHeaders.length; i += 2) {
    if (rawHeaders[i] === 'x-test')
      values.push(rawHeaders[i + 1]);
  }
  assert.deepStrictEqual(values, ['a', 'b']);
  assert.strictEqual(headers['x-secret'], 'secret');
  assert(headers[http2.sensitiveHeaders].includes('x-secret'));
  if (tracing) {
    assert.match(headers.traceparent, /^00-[a-f0-9]{32}-[a-f0-9]{16}-01$/);
    assert.notStrictEqual(headers.traceparent, originalTraceparent);
  } else {
    assert.strictEqual(headers.traceparent, undefined);
  }
  stream.respond();
  stream.end();
}, cases.length + 1));

function request(name, done) {
  let headers = ['x-test', 'a', 'x-test', 'b', 'x-secret', 'secret'];
  if (name !== 'defaults') {
    headers.unshift(':method', 'GET', ':path', `/${name}`,
                    ':scheme', 'http', ':authority', 'localhost');
  }
  if (name === 'pseudo') {
    headers[0] = ':Method';
    headers[2] = ':Path';
    headers[4] = ':Scheme';
    headers[6] = ':Authority';
  }
  if (name === 'existing' || name === 'mixed' || name === 'duplicate') {
    headers.push(name === 'mixed' ? 'TraceParent' : 'traceparent',
                 originalTraceparent);
  }
  if (name === 'duplicate')
    headers.push('TraceParent', originalTraceparent);
  headers[http2.sensitiveHeaders] = ['x-secret'];
  if (name === 'object') {
    headers = {
      ':path': '/object',
      ':authority': 'localhost',
      'x-test': ['a', 'b'],
      'x-secret': 'secret',
      [http2.sensitiveHeaders]: ['x-secret'],
    };
  }
  const original = structuredClone(headers);
  original[http2.sensitiveHeaders] = headers[http2.sensitiveHeaders];
  const stream = client.request(headers);
  assert.deepStrictEqual(headers, original);
  assert.deepStrictEqual(stream.sentHeaders[http2.sensitiveHeaders], ['x-secret']);
  stream.resume();
  stream.on('end', common.mustCall(done));
}

server.listen(0, '127.0.0.1', common.mustCall(() => {
  const port = server.address().port;
  client = http2.connect(`http://127.0.0.1:${port}`);
  nsolid.disableTraces();
  request('disabled', common.mustCall(() => {
    // A real native consumer is required to activate the diagnostic store.
    nsolidTracer.once('flagsUpdated', common.mustCall(() => {
      assert(generateSpan(binding.kSpanHttpClient));
      tracing = true;
      const expected = cases.map((name) => {
        const url = name === 'defaults' ? `http://127.0.0.1:${port}/` :
          `http://localhost/${name}`;
        const attributes = {
          'http.method': 'GET',
          'http.status_code': 200,
          'http.url': url,
          'network.protocol.version': '2',
        };
        return {
          attributes,
          name: 'HTTP GET',
          kind: binding.kClient,
          type: binding.kSpanHttpClient,
          children: [{ attributes, name: 'HTTP GET', kind: binding.kServer,
                       type: binding.kSpanHttpServer }],
        };
      });
      checkTracesOnExit(binding, expected);
      let remaining = cases.length;
      for (const name of cases) {
        request(name, () => {
          if (--remaining === 0) {
            client.close();
            server.close();
          }
        });
      }
    }));
    nsolid.enableTraces();
    binding.setupTracing();
  }));
}));
