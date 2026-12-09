'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const Worker = require('../lib/worker')
const Flow = require('../lib/flow')
const Context = require('../lib/context')
const { fixture, load } = require('./helpers')

let next = 0
function worker (overrides = {}) {
  return Worker.create({
    fileName: `/workers/test/worker${++next}.js`, description: 'test worker',
    time: 1000, input: { value: 'value' }, output: { value: 'value' },
    run: async (context, input) => input, ...overrides
  })
}
function flow (steps, overrides = {}) {
  return Flow.create({ name: `test-flow-${++next}`, description: 'test flow', steps, ...overrides })
}

test('workers validate blueprints and derive names from paths', () => {
  assert.throws(() => Worker.create({ fileName: 'test' }), /description/)
  assert.throws(() => worker({ time: 'bad' }), /time/)
  for (const [fileName, name] of [
    ['/x/workers/general/example.js', 'general/example'],
    ['/x/worker-flows/example.js', 'example'],
    ['/x/test/example.js', 'test/example'],
    ['/x/elsewhere/example.js', '/x/elsewhere/example']
  ]) {
    const w = worker({ fileName })
    assert.equal(w.name, name)
    assert.equal(String(w), name)
  }
})

test('worker clones keep behavior and independently customize names and parameters', async () => {
  const w = worker({ run: async (ctx, input, config, params) => ({ input, config, params }) })
  const renamed = w.clone({ name: 'renamed', suffix: ':one', parameters: { enabled: true } })
  const suffixed = w.cloneWithSuffix(':two')
  assert.equal(renamed.name, 'renamed:one')
  assert.equal(suffixed.name, `${w.name}:two`)
  assert.deepEqual(w.params, {})
  assert.deepEqual(suffixed.params, {})
  assert.equal(renamed.runFn, w.runFn)
  const result = await renamed.run({}, 42)
  assert.deepEqual(result.output, { input: 42, config: {}, params: { enabled: true } })
  assert.equal(typeof result.timeStart, 'number')
  assert.ok(result.timeElapsed >= 0)
  assert.equal(result.error, undefined)
})

test('worker forwards context, input and explicit config', async () => {
  const ctx = {}
  const input = {}
  const config = {}
  const w = worker({ run: async (c, i, conf) => {
    assert.equal(c, ctx)
    assert.equal(i, input)
    assert.equal(conf, config)
    return 'done'
  } })
  assert.equal((await w.run(ctx, input, config)).output, 'done')
})

for (const synchronous of [false, true]) {
  test(`worker captures ${synchronous ? 'thrown' : 'rejected'} errors and cancels context`, async () => {
    const error = new Error('failure')
    let cancelled = false
    const w = worker({ run: synchronous ? () => { throw error } : async () => { throw error } })
    const result = await w.run({ cancel () { cancelled = true } }, {})
    assert.equal(result.error, error)
    assert.equal(cancelled, true)
    assert.equal(result.output, undefined)
    assert.ok(result.timeElapsed >= 0)
    assert.equal((await w.run({}, {})).error, error)
  })
}

test('worker timeout sets timedOut and cancels its context', async t => {
  t.mock.timers.enable({ apis: ['setTimeout'] })
  const w = worker({ time: 50, run: () => new Promise(() => {}) })
  const ctx = Context.createFlowContext({}).createWorkerContext(w)
  const pending = w.run(ctx, {})
  t.mock.timers.tick(50)
  const result = await pending
  assert.equal(result.error.timedOut, true)
  assert.match(result.error.message, /timed out after 50ms/)
  assert.equal(ctx.isCancelled(), true)
})

test('contexts isolate top-level data, share nested data and track time', () => {
  const f = { name: 'context-test' }
  const parent = Context.createFlowContext(f)
  parent.data = { value: 1, nested: {} }
  const w = worker()
  const child = parent.createWorkerContext(w)
  const sibling = parent.createWorkerContext(w)
  assert.equal(parent.flow, f)
  assert.equal(child.worker, w)
  assert.equal(child.flowContext, parent)
  for (const context of [parent, child, sibling]) {
    assert.match(context.id, /^[0-9a-f]{7}$/)
  }
  assert.notEqual(child.id, sibling.id)
  child.data.value = 2
  assert.equal(parent.data.value, 1)
  assert.equal(child.data.nested, parent.data.nested)
  assert.equal(child.isCancelled(), false)
  child.cancel()
  assert.equal(child.isCancelled(), true)
  assert.equal(sibling.isCancelled(), false)
  assert.ok(parent.startTimer() instanceof Date)
  assert.ok(parent.stopTimer() >= 0)
  assert.ok(parent.timeStop instanceof Date)
})

test('flows build sequential steps and register by name', () => {
  const a = worker()
  const b = worker()
  const f = flow([a, b], { config: { x: 1 }, inProcess: true })
  assert.equal(Flow.getFlowNamed(f.name), f)
  assert.ok(Flow.getAllFlows().includes(f))
  assert.equal(f.config.x, 1)
  assert.equal(f.inProcess, true)
  assert.equal(f.getStep(a.name).action, a)
  assert.equal(f.getStep(a.name).children[0].action, b)
  assert.equal(f.getStep('unknown'), undefined)
  assert.equal(f.steps.children.length, 1)
})

test('flow tree represents nested parallel branches', () => {
  const [a, b, c, d, e] = Array.from({ length: 5 }, () => worker())
  const f = flow([a, { parallel: [[b, c], [d, { parallel: [[e]] }]] }])
  assert.deepEqual(f.getStep(a.name).children.map(step => step.action), [b, d])
  assert.equal(f.getStep(b.name).children[0].action, c)
  assert.equal(f.getStep(d.name).children[0].action, e)
  assert.equal(f.stepsMap.size, 5)
})

test('flow validation rejects invalid specs, duplicate names and incompatible worker schemas', () => {
  assert.throws(() => flow([], { description: undefined }), /description/)
  assert.throws(() => Flow.buildSteps({ steps: {} }), /expecting steps/)
  assert.throws(() => Flow.buildSteps({ steps: [{ parallel: [42] }] }), /invalid structure/)
  const a = worker()
  assert.throws(() => flow([a, a]), /duplicate worker/)
  assert.throws(() => flow([worker({ output: undefined }), worker()]), /has no output/)
  assert.throws(() => flow([worker({ output: {} }), worker()]), /missing properties value/)
  assert.equal(flow([a, a.cloneWithSuffix(':copy')]).stepsMap.size, 2)
})

test('flow runner propagates outputs through parallel branches and scores cached certs', async t => {
  const cache = require('../lib/cache')
  const dir = fixture(t)
  const name = 'flow-fixture'
  cache[name] = []
  t.after(() => { delete cache[name] })
  const events = []
  const a = worker({ run: async (ctx, input, config) => {
    assert.equal(ctx.data.tmpPath, dir)
    assert.equal(config.TMP_PATH, dir)
    events.push('a')
    return { ...input, value: 42 }
  } })
  let release
  const gate = new Promise(resolve => { release = resolve })
  const b = worker({ run: async (ctx, input) => {
    events.push('b')
    assert.equal(input.value, 42)
    await gate
    events.push('b done')
  } })
  const c = worker({ run: async (ctx, input) => {
    events.push('c')
    cache[name].push({ name: 'deprecated', data: { deprecated: false } })
    release()
  } })
  const f = flow([a, { parallel: [[b], [c]] }])
  const runner = require('../lib/flow-runner')
  const result = await runner.runFlow(f.name, { name, version: '1' }, { TMP_PATH: dir }, true)
  assert.deepEqual(events, ['a', 'b', 'c', 'b done'])
  assert.equal(result.length, 1)
  assert.equal(result[0].name, 'deprecated')
  assert.equal(result[0].pass, true)
  await assert.rejects(runner.runFlow('missing', {}, {}), /flow not found/)
})

test('flow runner stops a failed branch but waits for successful siblings', async t => {
  const cache = require('../lib/cache')
  const name = 'failed-flow-fixture'
  cache[name] = []
  t.after(() => { delete cache[name] })
  const events = []
  const bad = worker({ run: async () => { throw new Error('bad branch') } })
  const never = worker({ run: async () => { events.push('must not run') } })
  const good = worker({ run: async () => { events.push('good branch') } })
  const f = flow([{ parallel: [[bad, never], [good]] }])
  const runner = require('../lib/flow-runner')
  assert.deepEqual(await runner.runFlow(f.name, { name, version: '1' }, { TMP_PATH: fixture(t) }), [])
  assert.deepEqual(events, ['good branch'])
})


test('flow runner requests a sanitized temporary-directory prefix and propagates tmp errors', async t => {
  const cache = require('../lib/cache')
  const name = 'temporary-flow-fixture'
  cache[name] = []
  t.after(() => { delete cache[name] })
  const dir = fixture(t)
  const f = flow([worker()], { name: 'test/temporary-flow' })
  let received
  const runner = load('lib/flow-runner.js', {
    tmp: { dir: (options, callback) => {
      received = options
      callback(null, dir, () => {})
    } }
  })
  assert.deepEqual(await runner.runFlow(f.name, { name, version: '1' }, {}), [])
  assert.deepEqual(received, { unsafeCleanup: true, prefix: 'ncm-worker-test_temporary_flow' })
  const broken = load('lib/flow-runner.js', {
    tmp: { dir: (options, callback) => callback(new Error('no space')) }
  })
  await assert.rejects(broken.runFlow(f.name, {}, {}), /error getting tmp directory: Error: no space/)
})

test('flow runner tolerates unexpected worker.run throws and timeouts', async t => {
  const cache = require('../lib/cache')
  const name = 'unexpected-worker-fixture'
  cache[name] = []
  t.after(() => { delete cache[name] })
  const runner = require('../lib/flow-runner')
  const throwing = worker()
  throwing.run = async () => { throw new Error('unexpected') }
  const timeout = worker({ time: 1, run: () => new Promise(() => {}) })
  for (const w of [throwing, timeout]) {
    const f = flow([w])
    assert.deepEqual(await runner.runFlow(f.name, { name, version: '1' }, { TMP_PATH: fixture(t) }), [])
  }
})
