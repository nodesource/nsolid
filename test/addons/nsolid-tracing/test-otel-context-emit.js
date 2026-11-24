// Flags: --expose-internals
'use strict';

const common = require('../../common');
const assert = require('assert');
const { AsyncLocalStorage } = require('async_hooks');
const AsyncContextFrame = require('internal/async_context_frame');
const { ROOT_CONTEXT } = require('internal/otel/api');
const {
  contextManager,
  OtelEmitState,
} = require('internal/otel/context');

const context = ROOT_CONTEXT.setValue('test', 'bound');
const nestedContext = ROOT_CONTEXT.setValue('test', 'nested');
const state = new OtelEmitState(context);
const nested = new OtelEmitState(nestedContext);
const receiver = {};
const error = new Error('listener');
const als = new AsyncLocalStorage();

function check(store) {
  assert.strictEqual(this, receiver);
  assert.strictEqual(contextManager.active(), context);
  assert.strictEqual(als.getStore(), store);
  return 42;
}

// Exercise the undefined prior frame, then restore the test's original frame.
const original = AsyncContextFrame.exchange(undefined);
try {
  assert.strictEqual(state.run(check, receiver, [undefined]), 42);
  // The replacement frame is cached while the emit-time frame is unchanged.
  const frames = [];
  const capture = () => frames.push(AsyncContextFrame.current());
  state.run(capture, null, []);
  state.run(capture, null, []);
  if (AsyncContextFrame.enabled) {
    assert.notStrictEqual(frames[0], undefined);
    assert.strictEqual(frames[1], frames[0]);
    assert.strictEqual(AsyncContextFrame.current(), undefined);
  }
  state.run(common.mustCall(() => {
    contextManager.disable();
    contextManager.enable();
  }), null, []);
  assert.strictEqual(state.run(check, receiver, [undefined]), 42);
} finally {
  AsyncContextFrame.set(original);
}

for (const store of ['A', 'B']) {
  als.run(store, common.mustCall(() => {
    assert.strictEqual(state.run(check, receiver, [store]), 42);
    const prior = AsyncContextFrame.current();
    const throwing = common.mustCall(() => {
      assert.strictEqual(contextManager.active(), context);
      nested.run(common.mustCall(() => {
        assert.strictEqual(contextManager.active(), nestedContext);
        assert.strictEqual(als.getStore(), store);
      }), null, []);
      assert.strictEqual(contextManager.active(), context);
      throw error;
    });
    assert.throws(() => state.run(throwing, null, []),
                  (err) => err === error);
    assert.strictEqual(als.getStore(), store);
    if (AsyncContextFrame.enabled) {
      assert.strictEqual(AsyncContextFrame.current(), prior);
    }
  }));
}

contextManager.with(context, common.mustCall(() => {
  const prior = AsyncContextFrame.current();
  state.run(common.mustCall(() => {
    assert.strictEqual(contextManager.active(), context);
    assert.strictEqual(AsyncContextFrame.current(), prior);
  }), null, []);
}));

als.run('before', common.mustCall(() => {
  const prior = contextManager.active();
  state.run(common.mustCall(() => {
    als.enterWith('after');
    assert.strictEqual(contextManager.active(), context);
  }), null, []);
  assert.strictEqual(als.getStore(), 'after');
  assert.strictEqual(contextManager.active(), prior);
}));
