'use strict';
const assert = require('assert');
const { validateDesiredPatch } = require('./server.js');

assert.deepStrictEqual(
  validateDesiredPatch({ desired: { alarms: { 0: { armed: true } } } }),
  { alarms: { 0: { armed: true } } }
);
assert.throws(() => validateDesiredPatch({ reported: { state: 'IDLE' } }), /desired/);
assert.throws(() => validateDesiredPatch({ desired: {}, reported: {} }), /desired/);
assert.throws(() => validateDesiredPatch(null), /object/);
assert.throws(() => validateDesiredPatch({ desired: 'nope' }), /object/);
assert.throws(() => validateDesiredPatch({ desired: [1, 2] }), /object/);

console.log('server.test.js: all checks passed');
