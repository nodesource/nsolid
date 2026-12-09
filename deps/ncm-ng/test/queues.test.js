'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const queues = require('../lib/queue')
const { load } = require('./helpers')

test('memory queue is FIFO and keeps read messages invisible until deleted', async () => {
  const q = await queues.get('memory:sample')
  assert.equal(String(q), 'MemoryQueue[sample]')
  assert.equal(q.buffered, 0)
  assert.equal(await q.read(), null)
  await q.post({ id: 1 })
  await q.postMulti([{ id: 2 }, { id: 3 }])
  assert.deepEqual(await q.getStats(), { visible: 3, notVisible: 0 })
  const first = await q.read()
  assert.deepEqual(first.message, { id: 1 })
  assert.deepEqual(await q.getStats(), { visible: 2, notVisible: 1 })
  const second = await q.read()
  assert.deepEqual(second.message, { id: 2 })
  assert.notEqual(first.handle, second.handle)
  await q.delete(first.handle)
  await assert.rejects(q.delete(first.handle), /not available/)
  await assert.rejects(q.delete('unknown'), /not available/)
  assert.deepEqual((await q.read()).message, { id: 3 })
  assert.equal(await q.read(), null)
  await q.postMulti([])
  await assert.rejects(q.postMulti({}), /must be an array/)
})

test('separately created memory queues are isolated', async () => {
  const first = await queues.get('memory:same')
  const second = await queues.get('memory:same')
  await first.post('first')
  assert.equal(await second.read(), null)
})

test('priority queue clamps priorities, defaults to middle and reads highest first', async () => {
  const backing = await Promise.all([0, 1, 2].map(n => queues.get(`memory:p${n}`)))
  const q = await queues.getPriority('priority', backing)
  assert.equal(String(q), 'PriorityQueue[priority]')
  assert.equal(q.buffered, 0)
  await q.post('default')
  await q.post('low', { priority: 99 })
  await q.postMulti(['high', 'high2'], { priority: -1 })
  await q.postMulti([])
  await assert.rejects(q.postMulti('bad'), /must be an array/)
  assert.deepEqual(await q.getStats(), { visible: 4, notVisible: 0 })
  for (const expected of ['high', 'high2', 'default', 'low']) {
    const result = await q.read()
    assert.equal(result.message, expected)
    assert.ok(backing.includes(result.handle.queue))
    await q.delete(result.handle)
  }
  assert.equal(await q.read(), null)
  assert.deepEqual(await q.getStats(), { visible: 0, notVisible: 0 })
})

test('priority queue prefers buffered messages and falls through if buffer is empty', async () => {
  let reads = 0
  const high = { buffered: 0, read: async () => ({ handle: 1, message: 'high' }) }
  const low = { buffered: 2, read: async () => ++reads === 1 ? { handle: 2, message: 'buffered' } : null }
  const q = await queues.getPriority('buffered', [high, low])
  assert.equal(q.buffered, 2)
  assert.equal((await q.read()).message, 'buffered')
  assert.equal((await q.read()).message, 'high')
})

function runner (options = {}, invoke = async () => ({ workers: {} })) {
  const mod = load('lib/queued-flow-runner.js', {
    './flow-invokers': { test: { create: () => ({ invoke }) }, invalid: {} }
  })
  return mod.create({ name: 'runner', concurrency: 2, flowInvoker: 'test', ...options })
}

test('queued runner validates invoker and exposes bounded concurrency', async () => {
  assert.throws(() => runner({ flowInvoker: 'missing' }), /unsupported flow invoker/)
  assert.throws(() => runner({ flowInvoker: 'invalid' }), /no create function/)
  const r = runner()
  assert.equal(String(r), 'runner')
  assert.equal(r.isRunning, false)
  assert.equal(r.concurrency, 2)
  r.concurrency = 2000
  assert.equal(r.concurrency, 1000)
  r.concurrency = 0
  assert.equal(r.concurrency, 1)
  await r.stop()
})

test('queued runner dispatches payload, deletes successful messages and frees pool', async () => {
  const config = require('../lib/config')
  config.initStatic({ test: true })
  const deleted = []
  let received
  const r = runner({ queue: { delete: async handle => deleted.push(handle) } }, async (...args) => {
    received = args
    return { timeElapsed: 4, workers: {
      ok: { timeElapsed: 1 }, failed: { timeElapsed: 1, error: 'bad' },
      timeout: { timeElapsed: 2, timedOut: true }
    } }
  })
  const object = {}
  object.poolId = r._flowPool.add(object)
  const payload = { flowName: 'flow', input: { n: 1 }, parameters: { x: 2 } }
  await r._runQueueMessage(object, { handle: 7, message: { type: 'run-flow', payload } })
  assert.deepEqual(received, ['flow', { n: 1 }, { test: true }, { x: 2 }])
  assert.deepEqual(deleted, [7])
  assert.equal(r._flowPool.isEmpty, true)
})

test('queued runner leaves invocation failures for retry and still frees pool', async () => {
  require('../lib/config').initStatic({})
  const r = runner({ queue: { delete: async () => assert.fail('must retain failed message') } }, async () => { throw new Error('invoke failed') })
  const object = {}
  object.poolId = r._flowPool.add(object)
  await r._runQueueMessage(object, { handle: 1, message: { type: 'run-flow', payload: { flowName: 'bad', input: {} } } })
  assert.equal(r._flowPool.isEmpty, true)
})

test('queued runner discards unknown messages and tolerates delete failures', async () => {
  require('../lib/config').initStatic({})
  let attempts = 0
  const r = runner({ queue: { delete: async () => { attempts++; throw new Error('delete failed') } } })
  await r._runQueueMessage({}, { handle: 1, message: { type: 'unknown' } })
  assert.equal(attempts, 1)
})

test('queued runner start/stop is idempotent and waits for active work', async t => {
  t.mock.timers.enable({ apis: ['setImmediate', 'setInterval'] })
  const r = runner({ queue: { read: async () => null } })
  r.start()
  r.start()
  assert.equal(r.isRunning, true)
  const id = r._flowPool.add({})
  let stopped = false
  const stopping = r.stop().then(() => { stopped = true })
  t.mock.timers.tick(500)
  await Promise.resolve()
  assert.equal(stopped, false)
  r._flowPool.delete(id)
  t.mock.timers.tick(500)
  await stopping
  assert.equal(r.isRunning, false)
  await r.stop()
})

for (const mode of ['idle', 'read error', 'full', 'pool error']) {
  test(`queued reader handles ${mode} without leaking capacity`, async t => {
    t.mock.timers.enable({ apis: ['setImmediate', 'setTimeout'] })
    let reads = 0
    const r = runner({ queue: { read: async () => {
      reads++
      if (mode === 'read error') throw new Error('offline')
      return null
    } } })
    r._running = true
    if (mode === 'full') {
      r.concurrency = 1
      r._flowPool.add({})
    }
    if (mode === 'pool error') t.mock.method(r._flowPool, 'add', () => null)
    await r._handleNextQueueMessage()
    assert.equal(reads, ['full', 'pool error'].includes(mode) ? 0 : 1)
    assert.equal(r._flowPool.size, mode === 'full' ? 1 : 0)
    r._running = false
    await r._handleNextQueueMessage()
  })
}


test('queued reader schedules and completes a real memory queue message', async t => {
  require('../lib/config').initStatic({})
  t.mock.timers.enable({ apis: ['setImmediate', 'setTimeout'] })
  const q = await queues.get('memory:runner-input')
  await q.post({ type: 'run-flow', payload: { flowName: 'flow', input: { value: 1 } } })
  let finished
  const done = new Promise(resolve => { finished = resolve })
  const originalDelete = q.delete.bind(q)
  t.mock.method(q, 'delete', async handle => { await originalDelete(handle); finished() })
  const calls = []
  const r = runner({ queue: q }, async (...args) => { calls.push(args); return { workers: {} } })
  r._running = true
  await r._handleNextQueueMessage()
  r._running = false
  t.mock.timers.tick(0)
  await done
  assert.deepEqual(calls, [['flow', { value: 1 }, {}, undefined]])
  assert.deepEqual(await q.getStats(), { visible: 0, notVisible: 0 })
  assert.equal(r._flowPool.isEmpty, true)
})
