'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const path = require('node:path')
const fs = require('node:fs')
const { promisify } = require('node:util')
const execFile = promisify(require('node:child_process').execFile)
const { fixture } = require('./helpers')
const root = path.resolve(__dirname, '..')

// Exercise the real child entry point from a temporary cwd so its ./tmp output
// cannot alter the checkout or another test's files.
async function certify (t, metadata, extra = {}, strict = false, policy) {
  const dir = fixture(t, {
    'package.json': JSON.stringify({ name: 'integration-fixture', version: '1.0.0', license: 'MIT', ...metadata }),
    'index.js': "'use strict'\nmodule.exports = 42\n",
    'README.md': 'fixture documentation',
    ...extra
  })
  const output = fixture(t)
  let entry = path.join(root, 'parallel/ncm-agent.js')
  if (policy) {
    const isolated = fixture(t, {
      'config.json': JSON.stringify({ name: 'test-policy', ...policy }),
      'parallel/ncm-agent.js': fs.readFileSync(entry)
    })
    for (const name of ['lib', 'util', 'worker-flows', 'workers', 'node_modules']) {
      fs.symlinkSync(path.join(root, name), path.join(isolated, name), 'dir')
    }
    entry = path.join(isolated, 'parallel/ncm-agent.js')
  }
  const args = [entry, dir, output]
  if (strict) args.push('true')
  const result = await execFile(process.execPath, args, { cwd: output, timeout: 15000 })
  return { ...result, dir, output }
}

test('real certification CLI writes package scores to the requested cache', async t => {
  const result = await certify(t, {})
  const cached = JSON.parse(fs.readFileSync(path.join(result.output, 'integrationfixture1.0.0.json'), 'utf8'))
  assert.equal(cached.id, 'integrationfixture1.0.0')
  const scores = new Map(cached.data.map(score => [score.name, score]))
  assert.equal(scores.get('license').pass, true)
  assert.equal(scores.get('deprecated').pass, true)
  assert.equal(scores.get('readme-exists').pass, true)
  assert.equal(scores.get('has-install-scripts').pass, true)
  assert.equal(scores.get('disk-usage-file-count').pass, true)
  assert.equal(cached.data.length, 9)
})

test('real strict mode accepts a package with only quality warnings', async t => {
  const result = await certify(t, {}, {}, true)
  assert.deepEqual(fs.readdirSync(result.output), ['tmp'])
})

test('real strict mode reports license and install-script policy violations', async t => {
  for (const metadata of [{ license: 'GPL-3.0' }, { scripts: { install: 'echo must-not-execute > SHOULD_NOT_EXIST' } }]) {
    await assert.rejects(certify(t, metadata, {}, true), err => {
      assert.equal(err.code, 1)
      assert.match(err.stdout, /access denied due to policy violation/)
      assert.match(err.stdout, /license|has-install-scripts/)
      return true
    })
  }
})

test('strict dependency CLI checks installed dependencies, including scoped packages', async t => {
  const dir = fixture(t, {
    'package.json': JSON.stringify({ dependencies: { '@scope/dep': '1.0.0' } }),
    'node_modules/@scope/dep/package.json': JSON.stringify({ name: '@scope/dep', version: '1.0.0', license: 'MIT' }),
    'node_modules/@scope/dep/index.js': ''
  })
  const cwd = fixture(t)
  const result = await execFile(process.execPath, [path.join(root, 'parallel/agent.js'), dir], { cwd, timeout: 15000 })
  assert.match(result.stdout, /verifying/)
  assert.match(result.stdout, /PASSED/)
})

test('strict dependency CLI skips directories without package.json', async t => {
  const dir = fixture(t)
  const result = await execFile(process.execPath, [path.join(root, 'parallel/agent.js'), dir], { cwd: dir, timeout: 15000 })
  assert.equal(result.stdout, '')
})

test('worker registry exposes real workers and predefined flow registers all steps', () => {
  const workers = require('../workers')
  assert.equal(typeof workers.allWorkers.general.getPackageInfo.run, 'function')
  assert.equal(typeof workers.allWorkers.certifyNG.license.run, 'function')
  const { flow } = require('../worker-flows/certifyNG')
  assert.equal(flow.name, 'certifyNG')
  assert.equal(flow.inProcess, true)
  assert.equal(flow.getStep('general/getPackageInfo').children.length, 3)
  assert.ok(flow.getStep('general/writeCert:license'))
})


test('strict policy honors selected rules and semver whitelist ranges', async t => {
  await certify(t, { license: 'GPL-3.0' }, {}, true, { rules: ['deprecated'] })
  await certify(t, { license: 'GPL-3.0' }, {}, true, { whitelist: { 'integration-fixture': '^1.0.0' } })
  await assert.rejects(certify(t, { license: 'GPL-3.0' }, {}, true, {
    whitelist: { 'integration-fixture': '^2.0.0' }
  }), err => {
    assert.equal(err.code, 1)
    assert.match(err.stdout, /license/)
    return true
  })
})
