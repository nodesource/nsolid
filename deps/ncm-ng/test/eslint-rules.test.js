'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const isPromise = require('../lib/eslint-rules/lib/is-promise')
const isCallback = require('../lib/eslint-rules/lib/is-callback')
const hasPromiseCallback = require('../lib/eslint-rules/lib/has-promise-callback')

const identifier = name => ({ type: 'Identifier', name })
const call = (name, args = []) => ({ type: 'CallExpression', callee: identifier(name), arguments: args })
const memberCall = (object, method, args = [], computed = false) => ({
  type: 'CallExpression',
  callee: { type: 'MemberExpression', object: typeof object === 'string' ? identifier(object) : object, property: computed ? { type: 'Literal', value: method } : identifier(method), computed },
  arguments: args
})

// The runtime AST checker is currently a no-op and ESLint is not installed.
// Exercise rule visitors with their public ESLint context/ESTree contracts.
test('callback helpers recognize direct calls and non-computed promise methods', () => {
  assert.equal(isCallback(call('cb'), ['cb']), true)
  assert.equal(isCallback(call('other'), ['cb']), false)
  assert.equal(isCallback(identifier('cb'), ['cb']), false)
  assert.equal(hasPromiseCallback(memberCall('p', 'then')), true)
  assert.equal(hasPromiseCallback(memberCall('p', 'catch')), true)
  assert.equal(hasPromiseCallback(memberCall('p', 'map')), false)
  assert.equal(hasPromiseCallback(memberCall('p', 'then', [], true)), undefined)
  assert.equal(hasPromiseCallback(call('then')), undefined)
  assert.equal(hasPromiseCallback(identifier('then')), undefined)
})

test('promise detection recognizes statics, chains, async functions and variable definitions', () => {
  const detect = (expression, variables = []) => isPromise({ variables }, expression, ['catch', 'finally'], ['catch'])
  assert.equal(detect(identifier('p')), false)
  for (const name of ['all', 'race', 'reject', 'resolve']) assert.equal(detect(memberCall('Promise', name)), true)
  for (const name of ['then', 'catch', 'finally']) assert.equal(detect(memberCall('p', name)), true)
  assert.ok(!detect(memberCall('p', 'unrelated')))
  assert.equal(detect(call('missing')), false)
  const definition = init => [{ name: 'p', defs: [{ type: 'Variable', node: { init } }] }]
  assert.equal(detect(call('p'), definition({ type: 'NewExpression', callee: identifier('Promise') })), true)
  assert.equal(detect(call('p'), definition(memberCall('Promise', 'resolve'))), true)
  assert.equal(detect(call('p'), [{ name: 'other', defs: [] }, { name: 'p', defs: [] }]), false)
  assert.equal(detect(call('p'), [{ name: 'p', defs: [{ type: 'FunctionName', node: { async: true } }] }]), true)
  assert.equal(detect(call('p'), definition({ type: 'Literal', value: 1 })), false)
})

function promiseReports (expression, options = {}, variables = []) {
  const reports = []
  const visitor = require('../lib/eslint-rules/ncm-handle-promise-errors').create({
    options: [options], getScope: () => ({ variables }), report: report => reports.push(report)
  })
  visitor.ExpressionStatement({ type: 'ExpressionStatement', expression })
  return reports
}

test('promise rule reports abandoned promises and accepts catch/finally in a chain', () => {
  assert.equal(promiseReports(memberCall('p', 'then')).length, 1)
  assert.equal(promiseReports(memberCall('Promise', 'resolve'))[0].messageId, 'terminationMethod')
  assert.equal(promiseReports(call('ordinary')).length, 0)
  assert.equal(promiseReports(memberCall('p', 'catch')).length, 0)
  assert.equal(promiseReports(memberCall('p', 'finally')).length, 0)
  assert.equal(promiseReports(memberCall(memberCall('p', 'catch'), 'then')).length, 0)
  assert.equal(promiseReports(memberCall('p', 'then', [identifier('ok'), identifier('bad')]), { allowThen: true }).length, 0)
  assert.equal(promiseReports(memberCall('p', 'then', [identifier('ok')]), { allowThen: true }).length, 1)
  assert.equal(promiseReports(memberCall('p', 'done'), { terminationMethods: ['done'], detectableMethods: ['done'] }).length, 0)
  assert.equal(promiseReports(memberCall(memberCall('p', 'catch', [], true), 'then')).length, 0)
})

function callbackReports (node, ancestors, options = {}) {
  const reports = []
  require('../lib/eslint-rules/ncm-no-cb-in-async-fn').create({
    options: [options], getAncestors: () => ancestors, report: report => reports.push(report)
  }).CallExpression(node)
  return reports
}

test('async callback rule checks direct callbacks and callback passing only inside async functions', () => {
  for (const type of ['FunctionDeclaration', 'FunctionExpression', 'ArrowFunctionExpression']) {
    const ancestors = [{ type, async: true }]
    assert.equal(callbackReports(call('callback'), ancestors).length, 1)
    assert.equal(callbackReports(memberCall('p', 'then', [identifier('cb')]), ancestors).length, 1)
    assert.equal(callbackReports(memberCall('fs', 'readFile', [identifier('file'), identifier('done')]), ancestors).length, 1)
    assert.equal(callbackReports(call('ordinary'), ancestors).length, 0)
    assert.equal(callbackReports(memberCall('p', 'then', [identifier('other')]), ancestors).length, 0)
    assert.equal(callbackReports(call('finish'), ancestors, { namesToMatch: ['finish'] }).length, 1)
  }
  assert.equal(callbackReports(call('cb'), []).length, 0)
  assert.equal(callbackReports(call('cb'), [{ type: 'FunctionExpression', async: false }]).length, 0)
})

function errorReports (names, references = [], options = [], argumentsVariable) {
  const variables = names.map((name, i) => ({ name, defs: [{ type: 'Parameter' }], references: i === 0 ? references : [] }))
  if (argumentsVariable) variables.push(argumentsVariable)
  const reports = []
  const visitors = require('../lib/eslint-rules/ncm-handle-callback-err').create({
    options, getScope: () => ({ variables }), report: report => reports.push(report)
  })
  for (const type of ['FunctionDeclaration', 'FunctionExpression', 'ArrowFunctionExpression']) visitors[type]({ type })
  return reports
}

test('callback error rule reports unused error parameters but allows handled or single-argument callbacks', () => {
  assert.equal(errorReports(['err', 'data']).length, 3)
  assert.equal(errorReports(['err', 'data'], [{}]).length, 0)
  assert.equal(errorReports(['err']).length, 0)
  assert.equal(errorReports([]).length, 0)
  assert.equal(errorReports(['other', 'data']).length, 0)
  assert.equal(errorReports(['error', 'data'], [], [/err/i]).length, 3)
})

test('callback error rule allows arguments forwarding but ignores arguments.length and shadowed arguments', () => {
  const id = { type: 'Identifier', name: 'arguments' }
  id.parent = { type: 'CallExpression' }
  const implicit = { name: 'arguments', defs: [], identifiers: [], references: [{ identifier: id }] }
  assert.equal(errorReports(['err', 'data'], [], [], implicit).length, 0)
  id.parent = { type: 'MemberExpression', object: id, computed: false }
  assert.equal(errorReports(['err', 'data'], [], [], implicit).length, 3)
  id.parent.computed = true
  assert.equal(errorReports(['err', 'data'], [], [], implicit).length, 0)
  implicit.identifiers.push({})
  assert.equal(errorReports(['err', 'data'], [], [], implicit).length, 3)
})
