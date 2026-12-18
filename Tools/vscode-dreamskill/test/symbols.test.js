'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { scan, definitions } = require('../symbols');

test('imports are resolved by alias and path, not by the first matching name', () => {
    const a = scan('lib/A.dskl', 'Library A {\nTemplate Tracks Trail(FX system) {}\n}');
    const b = scan('lib/B.dskl', 'Library B {\nTemplate Tracks Trail(FX system) {}\n}');
    const source = 'use "lib/B.dskl" as V\nSkill 雪 {\nAction A { Timeline {\ninclude V.Trail(冰)\n} }\n}';
    const doc = scan('Hero.dsk', source);
    const go = (line, column) => definitions([doc, a, b], doc, source.split('\n')[line], line, column);
    assert.deepEqual(go(0, 7), [b.symbols[0]]);
    assert.deepEqual(go(3, 12), [b.symbols[1]]);
    assert.equal(go(3, 8)[0].name, 'B');
    assert.deepEqual(go(3, 1), []);
});

test('compact groups, braces on next line, Unicode, comments, strings and action scopes', () => {
    const text = [
        '\ufeffSkill 冰刃', '{', 'Name = "Action Fake { // }" // Hit Bogus {}',
        'Action A { Markers { 命中 = 10f } }',
        'Action B', '{', 'Markers { 命中 = 12f }', 'Timeline {', 'hit',
        '@命中-2f..75% detect Cut', 'combo', '1f..2f window Chain', '}',
        'Transitions { Next -> A on Input.Light within Chain }', '}', 'Hit Cut {}', '}'
    ];
    const doc = scan('Ice.dsk', text.join('\r\n'));
    const go = (line, value) => definitions([doc], doc, text[line], line, text[line].indexOf(value));
    assert.deepEqual(doc.symbols.map(s => s.name), ['冰刃', 'A', '命中', 'B', '命中', 'Chain', 'Next', 'Cut']);
    assert.equal(go(9, '命中')[0].line, 6);
    assert.equal(go(9, 'Cut')[0].line, 15);
    assert.equal(go(13, 'A')[0].line, 3);
    assert.equal(go(13, 'Chain')[0].line, 11);
    assert.deepEqual(go(2, 'Fake'), []);
    assert.deepEqual(go(2, 'Bogus'), []);
});

test('skill set references and qualified slot actions', () => {
    const lines = ['SkillSet Rin {', 'Skills { Sword = Slash }', 'Entry = Sword.Swing', '}'];
    const set = scan('Rin.dsks', lines.join('\n'));
    const skill = scan('Slash.dsk', 'Skill Slash { Action Swing {} }');
    assert.equal(definitions([set, skill], set, lines[1], 1, 18)[0].name, 'Slash');
    assert.equal(definitions([set, skill], set, lines[2], 2, 15)[0].kind, 'Action');
});
