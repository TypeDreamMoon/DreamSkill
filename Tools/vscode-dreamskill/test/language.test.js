'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const manifest = require('../package.json');
const config = require('../language-configuration.json');
const grammar = require('../syntaxes/dreamskill.tmLanguage.json');

test('three file types, comments, balanced block indentation and snippet registration', () => {
    assert.deepEqual(manifest.contributes.languages[0].extensions, ['.dsk', '.dsks', '.dskl']);
    assert.equal(config.comments.lineComment, '//');
    assert.equal(grammar.scopeName, manifest.contributes.grammars[0].scopeName);
    const indent = new RegExp(config.indentationRules.increaseIndentPattern);
    assert.ok(indent.test('  Skill 冰刃 { // open'));
    assert.ok(!indent.test('  // comment {'));
    assert.ok(!indent.test('  Name = "{"'));
    assert.ok(!indent.test('  Skills { Sword = Slash }'));
    assert.ok(new RegExp(config.indentationRules.decreaseIndentPattern).test('    }'));
    const snippets = Object.values(require('../snippets/dreamskill.json'));
    assert.ok(snippets.length >= 6);
    assert.equal(new Set(snippets.map(s => s.prefix)).size, snippets.length);
    for (const s of snippets) {
        const body = s.body.join('\n');
        assert.ok(body.includes('$0'));
        assert.equal(body.match(/{/g)?.length, body.match(/}/g)?.length);
    }
});

test('grammar regex smoke checks for names, markers and time ranges', () => {
    const patterns = grammar.patterns.filter(p => p.match).map(p => ({ ...p, re: new RegExp(p.match, 'gu') }));
    assert.equal(patterns.find(p => p.captures).re.exec('Skill 训练')[2], '训练');
    const numbers = patterns.find(p => p.name?.startsWith('constant.numeric')).re;
    assert.deepEqual('24f..600ms 0.5s 80% 200cm/s'.match(numbers), ['24f', '600ms', '0.5s', '80%', '200cm/s']);
    const marker = patterns.find(p => p.name?.includes('marker')).re;
    assert.deepEqual('@命中-2f'.match(marker), ['@命中']);
});
