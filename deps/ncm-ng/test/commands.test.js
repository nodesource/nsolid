'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const { promisify } = require('node:util')
const { constants } = require('node:os')
const childProcess = require('../lib/child-process-exec')
const execFile = promisify(childProcess.execFile)
const std = require('../lib/std-command')

function command (source) {
  return `'${process.execPath.replaceAll("'", "'\\''")}' -e '${source.replaceAll("'", "'\\''")}'`
}

test('execFile collects stdout and stderr and supports callback overloads', async () => {
  const result = await execFile(process.execPath, ['-e', 'process.stdout.write("out"); process.stderr.write("err")'])
  assert.deepEqual(result, { stdout: 'out', stderr: 'err' })
  await new Promise((resolve, reject) => {
    const child = childProcess.execFile(process.execPath, ['-e', ''], err => err ? reject(err) : resolve())
    assert.equal(typeof child.pid, 'number')
  })
  assert.deepEqual(await execFile(process.execPath, ['-e', ''], { encoding: 'buffer' }), { stdout: Buffer.alloc(0), stderr: Buffer.alloc(0) })
  assert.deepEqual(await execFile(process.execPath, ['-e', ''], null), { stdout: '', stderr: '' })
})

test('exec shell and callback overloads run commands', async () => {
  assert.deepEqual(await promisify(childProcess.exec)(command('process.stdout.write("ok")')), { stdout: 'ok', stderr: '' })
  await new Promise((resolve, reject) => {
    childProcess.exec(command(''), err => err ? reject(err) : resolve())
  })
})

test('execFile reports nonzero exit, spawn errors and preserves output', async () => {
  await assert.rejects(execFile(process.execPath, ['-e', 'process.stdout.write("out"); process.stderr.write("err"); process.exitCode = 7']), err => {
    assert.equal(err.code, 7)
    assert.equal(err.stdout, 'out')
    assert.equal(err.stderr, 'err')
    assert.equal(err.killed, false)
    assert.ok(err.cmd.includes(process.execPath))
    return true
  })
  await assert.rejects(execFile('/ncm-ng-test-does-not-exist'), { code: 'ENOENT' })
})

for (const stream of ['stdout', 'stderr']) {
  test(`execFile truncates ${stream} on maxBuffer overflow`, async () => {
    await assert.rejects(execFile(process.execPath, ['-e', `process.${stream}.write("x".repeat(1024))`], { maxBuffer: 8 }), err => {
      assert.ok(err instanceof RangeError)
      assert.match(err.message, /MAXBUFFER/)
      assert.equal(err[stream], 'xxxxxxxx')
      return true
    })
  })
}

test('execFile kills timed-out children', async () => {
  await assert.rejects(execFile(process.execPath, ['-e', 'setInterval(() => {}, 1000)'], { timeout: 100 }), err => {
    assert.equal(err.killed, true)
    assert.equal(err.signal, 'SIGTERM')
    return true
  })
})

test('execFile validates timeout, maxBuffer and kill signal', async () => {
  for (const timeout of [-1, 0.1, '10']) assert.throws(() => childProcess.execFile(process.execPath, { timeout }), /timeout/)
  for (const maxBuffer of [-1, '10', NaN]) assert.throws(() => childProcess.execFile(process.execPath, { maxBuffer }), /maxBuffer/)
  for (const killSignal of ['INVALID', {}, 9999]) assert.throws(() => childProcess.execFile(process.execPath, { killSignal }), /SIGNAL|killSignal/)
  assert.deepEqual(await execFile(process.execPath, ['-e', ''], { killSignal: constants.signals.SIGTERM }), { stdout: '', stderr: '' })
})

test('std command trims trailing whitespace and run returns stdout', async () => {
  // Use JSON encoding to keep shell input literal.
  const safe = command(`process.stdout.write(${JSON.stringify('  hi  \n')})`)
  assert.equal(await std.run(safe), '  hi')
  assert.deepEqual(await std.exec(command('')), { stdout: '', stderr: '' })
})

test('std command extends environment without mutating caller options', async () => {
  const options = { env: { NCM_TEST_VALUE: 'present' } }
  const result = await std.run(command('process.stdout.write(process.env.NCM_TEST_VALUE + ":" + Boolean(process.env.PATH))'), options)
  assert.equal(result, 'present:true')
  assert.deepEqual(options, { env: { NCM_TEST_VALUE: 'present' } })
})

test('std command rejects unexpected stderr and nonzero exits unless ignored', async () => {
  const stderr = command('process.stdout.write("out"); process.stderr.write("err")')
  await assert.rejects(std.exec(stderr), err => {
    assert.match(err.message, /unexpected stderr/)
    assert.equal(err.stdout, 'out')
    assert.equal(err.stderr, 'err')
    return true
  })
  assert.deepEqual(await std.exec(stderr, { ignoreErrors: true }), { stdout: 'out', stderr: 'err' })
  const failure = command('process.stdout.write("partial  "); process.exitCode = 2')
  await assert.rejects(std.run(failure), { code: 2 })
  assert.deepEqual(await std.exec(failure, { ignoreErrors: true }), { stdout: 'partial', stderr: '' })
})
