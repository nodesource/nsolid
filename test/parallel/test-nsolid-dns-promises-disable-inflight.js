// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('assert');
const { internalBinding } = require('internal/test/binding');
const { nsolidApi } = require('internal/async_hooks');
const { generateSpan } = require('internal/nsolid_trace');
const binding = internalBinding('nsolid_api');
const cares = internalBinding('cares_wrap');
const { UV_ENOENT } = internalBinding('uv');
const c = binding.nsolid_consts;
const symbol = binding.nsolid_span_id_s;
let request;
let submissionError = false;

// Promise DNS captures these functions when its module is loaded.
function submit(req) {
  request = req;
  if (submissionError) {
    nsolidApi.traceFlags[0] = 0;
    return UV_ENOENT;
  }
  return 0;
}
cares.getaddrinfo = submit;
cares.getnameinfo = submit;
const dns = require('dns').promises;

async function main() {
  const flags = nsolidApi.traceFlags;
  nsolidApi.traceFlags = new Uint32Array(1);
  const resolver = new dns.Resolver();
  resolver._handle.queryA = submit;
  resolver._handle.getHostByAddr = submit;
  const operations = [
    [() => dns.lookup('example.test'), ['127.0.0.1'], { address: '127.0.0.1', family: 4 }],
    [() => dns.lookup('example.test', { all: true }), ['127.0.0.1'],
     [{ address: '127.0.0.1', family: 4 }]],
    [() => dns.lookupService('127.0.0.1', 80), 'example.test',
     { hostname: 'example.test', service: 'http' }],
    [() => resolver.resolve4('example.test', { ttl: true }), ['127.0.0.1'],
     [{ address: '127.0.0.1', ttl: 42 }]],
    [() => resolver.reverse('127.0.0.1'), ['example.test'], ['example.test']],
  ];
  for (const [operation, result, expected] of operations) {
    for (const error of [false, true]) {
      nsolidApi.traceFlags[0] = c.kSpanDns;
      const promise = operation();
      const rejection = error ? assert.rejects(promise, { code: 'ENOENT' }) : undefined;
      const span = request[symbol];
      assert(span._isSampled());
      assert.strictEqual(span.ended, false);
      const metadata = [];
      for (const method of ['_pushSpanDataUint64', '_pushSpanDataString']) {
        const write = span[method];
        span[method] = function(type, value) {
          metadata.push([type, value]);
          return write.call(this, type, value);
        };
      }
      const push = span._pushSpanDataDouble;
      span._pushSpanDataDouble = common.mustCall(function(type, time) {
        assert.strictEqual(type, c.kSpanEnd);
        assert.strictEqual(generateSpan(c.kSpanDns), 0);
        return push.call(this, type, time);
      });
      nsolidApi.traceFlags[0] = 0;
      request.oncomplete(error ? UV_ENOENT : 0, structuredClone(result),
                         request.port === 80 ? 'http' : [42]);
      assert.strictEqual(span.ended, true);
      if (error) {
        assert.deepStrictEqual(metadata, [[c.kSpanEndReason, c.kSpanEndError]]);
        await rejection;
      } else {
        assert.deepStrictEqual(metadata, request.port === 80 ?
          [[c.kSpanDnsHostname, 'example.test']] :
          [[c.kSpanDnsAddress, JSON.stringify(Array.isArray(expected) ? expected : expected.address)]]);
        assert.deepStrictEqual(await promise, expected);
      }
    }
    submissionError = true;
    nsolidApi.traceFlags[0] = c.kSpanDns;
    const promise = operation();
    const rejection = assert.rejects(promise, { code: 'ENOENT' });
    assert.strictEqual(request[symbol].ended, true);
    await rejection;
    submissionError = false;

    const disabled = operation();
    assert.strictEqual(request[symbol], undefined);
    request.oncomplete(0, structuredClone(result), request.port === 80 ? 'http' : [42]);
    assert.deepStrictEqual(await disabled, expected);
  }
  nsolidApi.traceFlags = flags;
}

main().then(common.mustCall());
