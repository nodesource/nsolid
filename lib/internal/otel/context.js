'use strict';


const { FunctionPrototypeCall,
        ObjectDefineProperty,
        ObjectGetPrototypeOf,
        ReflectApply,
        SafeWeakMap,
        Symbol } = primordials;

const async_hooks = require('async_hooks');
const events = require('events');
const AsyncContextFrame = require('internal/async_context_frame');
const kOtelEmitState = Symbol('otelEmitState');
const kNoOtelFrame = Symbol('noOtelFrame');

const {
  getApi,
} = require('internal/otel/core');

const ADD_LISTENER_METHODS = [
  'addListener',
  'on',
  'once',
  'prependListener',
  'prependOnceListener',
];

class AbstractAsyncHooksContextManager {
  constructor() {
    this._kOtListeners = Symbol('OtListeners');
    this._wrapping = undefined;
  }
  /**
   * Binds a the certain context or the active one to the target function and
   * then returns the target
   * @param {Context} context A context (span) to be bind to target
   * @param {Function|EventEmitter} target When target or one of its
   *   callbacks is called, the provided context will be used as the active
   *   context for the duration of the call.
   * @returns {Function|EventEmitter} The target that was passed in
   */
  bind(context, target) {
    if (target instanceof events.EventEmitter) {
      return this._bindEventEmitter(context, target);
    }

    if (typeof target === 'function') {
      return this._bindFunction(context, target);
    }

    return target;
  }

  _bindFunction(context, target) {
    const manager = this;
    function contextWrapper(...args) {
      return manager.with(context, () => ReflectApply(target, this, args));
    }

    ObjectDefineProperty(contextWrapper, 'length', {
      __proto__: null,
      enumerable: false,
      configurable: true,
      writable: false,
      value: target.length,
    });

    return contextWrapper;
  }

  /**
   * By default, EventEmitter call their callback with their context, which we
   * do not want, instead we will bind a specific context to all callbacks that
   * go through it.
   * @param {Context} context The context we want to bind
   * @param {EventEmitter} ee An instance of EventEmitter to patch
   * @returns {EventEmitter} The EventEmitter that was passed in
   */
  _bindEventEmitter(context, ee) {
    const map = this._getPatchMap(ee);
    if (map !== undefined)
      return ee;
    this._createPatchMap(ee);
    // Patch methods that add a listener to propagate context
    ADD_LISTENER_METHODS.forEach((methodName) => {
      if (ee[methodName] === undefined)
        return;
      ee[methodName] = this._patchAddListener(ee, ee[methodName], context);
    });
    // Patch methods that remove a listener
    if (typeof ee.removeListener === 'function') {
      ee.removeListener = this._patchRemoveListener(ee, ee.removeListener);
    }
    if (typeof ee.off === 'function') {
      ee.off = this._patchRemoveListener(ee, ee.off);
    }
    // Patch method that remove all listeners
    if (typeof ee.removeAllListeners === 'function') {
      ee.removeAllListeners =
        this._patchRemoveAllListeners(ee, ee.removeAllListeners);
    }
    return ee;
  }
  /**
   * Patch methods that remove a given listener so that we match the "patched"
   * version of that listener (the one that propagate context).
   * @param {EventEmitter} ee EventEmitter instance
   * @param {Function} original reference to the patched method
   * @returns {Function} The patched method
   */
  _patchRemoveListener(ee, original) {
    const contextManager = this;
    return function(event, listener) {
      const map = contextManager._getPatchMap(ee);
      const events = map ? map[event] : undefined;
      if (events === undefined) {
        return original.call(this, event, listener);
      }
      const patchedListener = events.get(listener);
      return original.call(this, event, patchedListener || listener);
    };
  }
  /**
   * Patch methods that remove all listeners so we remove our
   * internal references for a given event.
   * @param {EventEmitter} ee EventEmitter instance
   * @param {Function} original reference to the patched method
   * @returns {Function} The patched method
   */
  _patchRemoveAllListeners(ee, original) {
    const contextManager = this;
    return function(event) {
      const map = contextManager._getPatchMap(ee);
      if (map !== undefined) {
        if (arguments.length === 0) {
          contextManager._createPatchMap(ee);
        } else if (map[event] !== undefined) {
          delete map[event];
        }
      }
      return ReflectApply(original, this, arguments);
    };
  }
  /**
   * Patch methods on an event emitter instance that can add listeners so we
   * can force them to propagate a given context.
   * @param {EventEmitter} ee EventEmitter instance
   * @param {Function} original reference to the patched method
   * @param {Context} context to propagate when calling listeners
   * @returns {Function} The patched method
   */
  _patchAddListener(ee, original, context) {
    const contextManager = this;
    return function(event, listener) {
      // once() calls on() internally with its native wrapper around our
      // listener; wrapping that again breaks listener removal. Listeners
      // added from a newListener handler meanwhile still need binding.
      const wrapping = contextManager._wrapping;
      if (wrapping !== undefined &&
          (listener === wrapping || listener?.listener === wrapping)) {
        return FunctionPrototypeCall(original, this, event, listener);
      }
      let map = contextManager._getPatchMap(ee);
      if (map === undefined) {
        map = contextManager._createPatchMap(ee);
      }
      let listeners = map[event];
      if (listeners === undefined) {
        listeners = new SafeWeakMap();
        map[event] = listeners;
      }
      // Reuse the wrapper so each registration of the same listener can be
      // removed, as removal maps the listener to its single stored wrapper.
      let patchedListener = listeners.get(listener);
      if (patchedListener === undefined) {
        patchedListener = contextManager.bind(context, listener);
        // Store a weak reference of the user listener to ours
        listeners.set(listener, patchedListener);
      }
      contextManager._wrapping = patchedListener;
      try {
        return FunctionPrototypeCall(original, this, event, patchedListener);
      } finally {
        contextManager._wrapping = wrapping;
      }
    };
  }
  _createPatchMap(ee) {
    const map = { __proto__: null };
    ee[this._kOtListeners] = map;
    return map;
  }
  _getPatchMap(ee) {
    return ee[this._kOtListeners];
  }
}

class AsyncLocalStorageContextManager extends AbstractAsyncHooksContextManager {
  constructor() {
    super();
    this._asyncLocalStorage = null;
  }

  active() {
    const context = this._getALS().getStore();
    if (!context) {
      return getApi().ROOT_CONTEXT;
    }

    return context;
  }

  with(context, fn, thisArg, ...args) {
    const als = this._getALS();
    if (thisArg == null) return als.run(context, fn, ...args);
    return als.run(context, ReflectApply, fn, thisArg, args);
  }

  enable() {
    return this;
  }

  disable() {
    this._asyncLocalStorage?.disable();
    return this;
  }

  _getALS() {
    return this._asyncLocalStorage ||= new async_hooks.AsyncLocalStorage();
  }
}

const contextManager = new AsyncLocalStorageContextManager();

// Keep the state private: inspection never shows private fields. The OTel
// context holds span data, and the emit-time frame and its replacement hold the
// stores of every AsyncLocalStorage.
class OtelEmitState {
  #ctx;
  #prior = kNoOtelFrame;
  #frame;

  constructor(ctx) {
    this.#ctx = ctx;
  }

  // A method, not a getter: inspection with `getters: true` evaluates getters.
  getContext() {
    return this.#ctx;
  }

  // Override only the OTel store, preserving other stores' emit-time values.
  run(fn, thisArg, args) {
    const ctx = this.#ctx;
    const als = contextManager._getALS();
    if (!AsyncContextFrame.enabled) {
      return als.run(ctx, ReflectApply, fn, thisArg, args);
    }
    if (als.getStore() === ctx) {
      return ReflectApply(fn, thisArg, args);
    }
    const prior = AsyncContextFrame.current();
    let frame = this.#frame;
    if (this.#prior !== prior || frame.get(als) !== ctx) {
      frame = new AsyncContextFrame(als, ctx);
      this.#prior = prior;
      this.#frame = frame;
    }
    // shortcut: other ALS stores' disables stay cached until the prior frame
    // changes; invalidate those stores too if exact ALS.run disable semantics
    // are needed.
    AsyncContextFrame.set(frame);
    try {
      return ReflectApply(fn, thisArg, args);
    } finally {
      // Preserve other stores changed by a listener's enterWith().
      AsyncContextFrame.set(AsyncContextFrame.current() === frame ? prior :
        new AsyncContextFrame(als, prior?.get(als)));
    }
  }
}

// Installed as an own property on traced emitters only, so untraced ones keep
// the inherited emit. Look it up on every call so subclass overrides and later
// patches of EventEmitter.prototype.emit (e.g. domain) still apply.
function otelEmit() {
  return this[kOtelEmitState].run(ObjectGetPrototypeOf(this).emit, this,
                                  arguments);
}

function bindEmitToOtelContext(target, ctx) {
  target[kOtelEmitState] = new OtelEmitState(ctx);
  target.emit = otelEmit;
}

module.exports = {
  bindEmitToOtelContext,
  contextManager,
  kOtelEmitState,
  OtelEmitState,
};
