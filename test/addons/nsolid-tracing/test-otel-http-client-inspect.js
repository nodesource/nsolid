// Flags: --expose-internals --experimental-async-context-frame
'use strict';

const common = require('../../common');
const assert = require('assert');
const http = require('http');
const { inspect } = require('util');
const { AsyncLocalStorage } = require('async_hooks');
const { internalBinding } = require('internal/test/binding');
const { getApi } = require('internal/otel/core');
const { contextManager, kOtelEmitState } = require('internal/otel/context');

const binding = internalBinding('nsolid_api');
binding.trace_flags[0] = binding.nsolid_consts.kSpanHttpClient;

// The emit state holds the OTel context and caches frames holding every store
// active at emit time, so inspecting a traced request or response must not
// print either.
const als = new AsyncLocalStorage();
const secret = 'application-store-value';
const otelSecret = 'otel-context-value';
const otelContext = getApi().ROOT_CONTEXT.setValue(Symbol('test'), otelSecret);
const server = http.createServer(common.mustCall((req, res) => res.end('ok')));
server.listen(0, '127.0.0.1', common.mustCall(() => {
  als.run(secret, common.mustCall(() => {
    contextManager.with(otelContext, common.mustCall(() => {
      const req = http.get({
        host: '127.0.0.1', port: server.address().port, agent: false,
      }, common.mustCall((res) => {
        res.resume();
        res.on('end', common.mustCall(() => {
          for (const emitter of [req, res]) {
            assert.ok(Object.hasOwn(emitter, 'emit'));
            assert.strictEqual(emitter[kOtelEmitState].getContext(), otelContext);
            // console.dir() disables custom inspection by default.
            for (const customInspect of [true, false]) {
              for (const showHidden of [false, true]) {
                for (const getters of [false, true]) {
                  const out = inspect(emitter, {
                    depth: Infinity, customInspect, showHidden, getters,
                  });
                  assert.ok(!out.includes(secret));
                  assert.ok(!out.includes(otelSecret));
                }
              }
            }
          }
          server.close();
        }));
      }));
    }));
  }));
}));
