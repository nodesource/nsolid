'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const { fixture, runWorker } = require('./helpers')

async function files (t, contents, packageJson = {}) {
  const dir = fixture(t, { 'package.json': JSON.stringify(packageJson), ...contents })
  const input = { name: 'module-fixture', version: '1', dir, packageJson }
  const result = await runWorker('general/getLocalModuleFilePaths', input)
  assert.equal(result.dir, dir)
  assert.equal(input.files, undefined)
  return result.files.sort()
}

test('module discovery traverses local requires, handles cycles and skips external/native/JSON dependencies', async t => {
  const result = await files(t, {
    'index.js': "require('./lib/a'); require('./data.json'); require('./addon.node'); require('fs'); require('/absolute'); require('./missing')",
    'lib/a.js': "require('../index'); require('./b')",
    'lib/b.js': 'module.exports = 42',
    'data.json': '{}', 'addon.node': '', 'unused.js': ''
  })
  assert.deepEqual(result, ['index.js', 'lib/a.js', 'lib/b.js'])
})

test('module discovery prefers explicit main and resolves directory entry points', async t => {
  assert.deepEqual(await files(t, {
    'index.js': '', 'src/start.js': "require('./nested')", 'src/nested/index.js': ''
  }, { main: './src/start' }), ['src/nested/index.js', 'src/start.js'])
})

test('missing main falls back to index.js', async t => {
  assert.deepEqual(await files(t, { 'index.js': '' }, { main: './missing.js' }), ['index.js'])
})

test('bin entry points require node hashbang and tolerate missing files', async t => {
  assert.deepEqual(await files(t, {
    'index.js': '', 'bin/cli': "#!/usr/bin/env node\nrequire('../lib/helper')",
    'bin/shell': '#!/bin/sh\necho hi', 'lib/helper.js': ''
  }, { bin: { cli: 'bin/cli', shell: 'bin/shell', missing: 'missing' } }),
  ['bin/cli', 'index.js', 'lib/helper.js'])
})

test('discovery without entry points globs source and excludes test/benchmark folders', async t => {
  assert.deepEqual(await files(t, {
    'src/a.js': '', 'src/b.js': '', 'test/t.js': '', 'tests/t.js': '',
    'benchmark/b.js': '', 'benchmarks/b.js': '', 'data.json': '{}'
  }), ['src/a.js', 'src/b.js'])
})

test('discovery falls back to all JavaScript if only tests exist', async t => {
  assert.deepEqual(await files(t, { 'test/only.js': '' }), ['test/only.js'])
})

test('type-only/empty packages return no files', async t => {
  assert.deepEqual(await files(t, { 'index.d.ts': 'declare const x: number' }), [])
})

test('discovery reports syntax errors in reachable JavaScript', async t => {
  const dir = fixture(t, { 'index.js': 'require( function {' })
  const worker = require('../workers/general/getLocalModuleFilePaths').worker
  const result = await worker.run({}, { dir, packageJson: {} })
  assert.match(result.error.message, /Unexpected token/)
})
