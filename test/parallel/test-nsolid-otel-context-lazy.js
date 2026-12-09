// Flags: --expose-internals --no-experimental-async-context-frame
'use strict';

const common = require('../common');
const assert = require('assert');
require('http');
const { contextManager } = require('internal/otel/context');

assert.strictEqual(contextManager._asyncLocalStorage, null);
contextManager.disable();
assert.strictEqual(contextManager._asyncLocalStorage, null);

const context = {};
contextManager.with(context, common.mustCall(() => {
  assert.strictEqual(contextManager.active(), context);
}));
assert.strictEqual(contextManager._asyncLocalStorage.getStore(), undefined);
contextManager.disable();
