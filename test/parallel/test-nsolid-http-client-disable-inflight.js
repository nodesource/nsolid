// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('assert');
const http = require('http');
const { once } = require('events');
const { internalBinding } = require('internal/test/binding');
const { nsolidApi } = require('internal/async_hooks');
const { generateSpan } = require('internal/nsolid_trace');
const binding = internalBinding('nsolid_api');
const c = binding.nsolid_consts;
const { kSpanHttpClient } = c;
const spanSymbol = binding.nsolid_span_id_s;

async function main() {
  // Control the JS flag view without removing a native span consumer.
  const flags = nsolidApi.traceFlags;
  nsolidApi.traceFlags = new Uint32Array(1);

  const server = http.createServer();
  server.listen(0, '127.0.0.1');
  await once(server, 'listening');

  // Abort before socket assignment, disabling during or after construction.
  for (const duringConstruction of [false, true]) {
    nsolidApi.traceFlags[0] = kSpanHttpClient;
    const aborted = http.get({
      host: '127.0.0.1',
      port: server.address().port,
      agent: false,
      headers: {
        get 'x-disable-tracing'() {
          if (duringConstruction) nsolidApi.traceFlags[0] = 0;
          return 'yes';
        },
      },
    });
    const abortedSpan = aborted[spanSymbol];
    assert(abortedSpan._isSampled());
    assert.strictEqual(aborted.socket, null);
    const pushReason = abortedSpan._pushSpanDataUint64;
    abortedSpan._pushSpanDataUint64 = common.mustCall(function(type, reason) {
      assert.strictEqual(type, binding.nsolid_consts.kSpanEndReason);
      assert.strictEqual(reason, binding.nsolid_consts.kSpanEndError);
      return pushReason.call(this, type, reason);
    });
    aborted.on('error', common.mustNotCall());
    const abortedClose = once(aborted, 'close');
    nsolidApi.traceFlags[0] = 0;
    aborted.abort();
    await abortedClose;
    assert.strictEqual(abortedSpan.ended, true);
  }

  for (const completion of ['end', 'request-error', 'response-error', 'close-response']) {
    nsolidApi.traceFlags[0] = kSpanHttpClient;
    const incoming = once(server, 'request');
    const req = http.get({
      host: '127.0.0.1',
      port: server.address().port,
      agent: false,
    });
    const span = req[spanSymbol];
    assert(span);
    assert.strictEqual(span.ended, false);
    assert(span._isSampled());
    const metadata = [];
    for (const method of ['_pushSpanDataUint64', '_pushSpanDataString']) {
      const write = span[method];
      span[method] = function(type, value) {
        metadata.push([type, value]);
        return write.call(this, type, value);
      };
    }
    const push = span._pushSpanDataDouble;
    span._pushSpanDataDouble = common.mustCallAtLeast(function(type, time) {
      assert.strictEqual(type, binding.nsolid_consts.kSpanEnd);
      assert.strictEqual(generateSpan(kSpanHttpClient), 0);
      return push.call(this, type, time);
    });
    const closed = new Promise((resolve) => req.on('close', common.mustCall(() => {
      assert.strictEqual(span.ended, true);
      if (completion === 'close-response') {
        assert.strictEqual(req._ended, false);
        assert(metadata.some(([type, value]) => type === c.kSpanHttpStatusCode && value === 206));
        assert(metadata.some(([type, value]) => type === c.kSpanHttpStatusMessage && value === 'Partial Content'));
        assert(metadata.some(([type, value]) => type === c.kSpanEndReason && value === c.kSpanEndError));
      }
      resolve();
    })));
    const [, res] = await incoming;
    nsolidApi.traceFlags[0] = 0;
    assert.strictEqual(generateSpan(kSpanHttpClient), 0);

    const error = new Error('in-flight failure');
    function checkError() {
      assert.strictEqual(span.statusCode, 2);
      assert.strictEqual(span.statusMsg, error.message);
      assert(metadata.some(([type, value]) => type === c.kSpanCustomAttrs &&
        JSON.parse(value)['http.error_message'] === error.message));
      assert(metadata.some(([type, value]) => type === c.kSpanEvent &&
        JSON.parse(value).attributes['exception.message'] === error.message));
    }
    if (completion === 'request-error') {
      req.on('error', common.mustCall((err) => {
        assert.strictEqual(err, error);
        assert.strictEqual(span.ended, true);
        checkError();
      }));
      req.destroy(error);
    } else {
      req.on('response', common.mustCall((response) => {
        if (completion === 'response-error') {
          response.on('error', common.mustCall((err) => {
            assert.strictEqual(err, error);
            assert.strictEqual(span.ended, true);
            checkError();
          }));
          response.emit('error', error);
          response.resume();
        } else if (completion === 'close-response') {
          response.on('error', common.expectsError({ code: 'ECONNRESET' }));
          req.destroy();
        } else {
          response.on('end', common.mustCall(() => {
            assert.strictEqual(span.ended, true);
            assert(metadata.some(([type, value]) => type === c.kSpanHttpStatusCode && value === 200));
            assert(metadata.some(([type, value]) => type === c.kSpanHttpStatusMessage && value === 'OK'));
          }));
          response.resume();
        }
      }));
      if (completion === 'close-response') {
        res.writeHead(206);
        res.write('partial');
      } else {
        res.end('ok');
      }
    }
    await closed;
  }

  // Disabling new spans must still take effect.
  const req = http.get({ host: '127.0.0.1', port: server.address().port, agent: false });
  assert.strictEqual(req[spanSymbol], undefined);
  server.once('request', common.mustCall((req, res) => res.end()));
  const [res] = await once(req, 'response');
  res.resume();
  await once(res, 'end');
  server.close();
  await once(server, 'close');
  nsolidApi.traceFlags = flags;
}

main().then(common.mustCall());
