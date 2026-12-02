// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('assert');
const dc = require('diagnostics_channel');
const { internalBinding } = require('internal/test/binding');
const { nsolidApi } = require('internal/async_hooks');
const { generateSpan, nsolidTracer } = require('internal/nsolid_trace');
const { getApi } = require('internal/otel/core');
const binding = internalBinding('nsolid_api');
const c = binding.nsolid_consts;
require('internal/nsolid_diag');

const flags = nsolidApi.traceFlags;
nsolidApi.traceFlags = new Uint32Array(1);
const api = getApi();
const nsolid = require('nsolid');
const tracingEnabled = nsolid.tracingEnabled;

// Even an unrelated client span must not become the fetch operation's span.
for (const parent of [
  { type: c.kSpanHttpServer },
  { type: c.kSpanCustom },
  { type: c.kSpanHttpClient },
  api.trace.wrapSpanContext(api.INVALID_SPAN_CONTEXT),
]) {
  const request = {};
  api.context.with(api.trace.setSpan(api.context.active(), parent), common.mustCall(() => {
    dc.channel('undici:request:create').publish({ request });
    assert.strictEqual(request[binding.nsolid_span_id_s], undefined);
    dc.channel('undici:request:headers').publish({ request, response: { statusCode: 200 } });
    dc.channel('undici:request:trailers').publish({ request });
  }));
}

// A fetch-created span is retained if flags change before request creation.
nsolid.enableTraces();
nsolidApi.traceFlags[0] = c.kSpanHttpClient;
nsolidTracer.emit('flagsUpdated', c.kSpanHttpClient);
dc.tracingChannel('undici:fetch').traceSync(common.mustCall(() => {
  const span = api.trace.getSpan(api.context.active());
  assert.strictEqual(span.type, c.kSpanHttpClient);
  nsolidApi.traceFlags[0] = 0;
  const request = { method: 'GET', origin: 'http://example.test' };
  dc.channel('undici:request:create').publish({ request });
  assert.strictEqual(request[binding.nsolid_span_id_s], span);
  dc.channel('undici:request:headers').publish({ request, response: { statusCode: 503 } });
  dc.channel('undici:request:trailers').publish({ request });
  assert.strictEqual(span.statusCode, api.SpanStatusCode.ERROR);
  assert.strictEqual(span.ended, true);
}), { req: { method: 'GET', url: 'http://example.test', headers: new Headers() } });
nsolidTracer.emit('flagsUpdated', 0);
if (!tracingEnabled) nsolid.disableTraces();

const error = new Error('in-flight failure');
const status = { code: getApi().SpanStatusCode.ERROR };
const errorStatus = { ...status, message: error.message };

for (const [channel, expected] of [
  ['undici:request:headers', [['status', c.kSpanHttpStatusCode, 503], ['setStatus', status]]],
  ['undici:request:trailers', [['end']]],
  ['undici:request:error', [['exception', error], ['setStatus', errorStatus], ['end']]],
  ['http2.client.stream.finish', [['status', c.kSpanHttpStatusCode, 503], ['setStatus', status]]],
  ['http2.client.stream.error', [['exception', error], ['setStatus', errorStatus], ['end']]],
  ['http2.server.stream.error', [['exception', error], ['setStatus', errorStatus], ['end']]],
]) {
  for (const traced of [true, false]) {
    const calls = [];
    const span = {
      _pushSpanDataUint64(type, value) { calls.push(['status', type, value]); },
      setStatus(value) { calls.push(['setStatus', value]); },
      recordException(value) { calls.push(['exception', value]); },
      end() { calls.push(['end']); },
    };
    const target = {
      method: 'GET',
      origin: 'http://example.test',
      [binding.nsolid_span_id_s]: traced ? span : undefined,
      [binding.nsolid_tracer_s]: channel.startsWith('undici:') ? performance.now() : {},
    };
    assert.strictEqual(generateSpan(c.kSpanHttpClient | c.kSpanHttpServer), 0);
    dc.channel(channel).publish({
      request: target,
      stream: target,
      response: { statusCode: 503 },
      headers: { ':status': 503 },
      error,
    });
    assert.deepStrictEqual(calls, traced ? expected : []);
    assert.strictEqual(target[binding.nsolid_span_id_s], traced ? span : undefined);
  }
}
nsolidApi.traceFlags = flags;
