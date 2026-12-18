// Copyright DreamMoon. All Rights Reserved.
'use strict';

const path = require('node:path');
const sourcePattern = /\.(?:dsk|dsks|dskl)$/i;
const identifier = /^[_\p{L}][_\p{L}\p{N}]*$/u;
const namedBlocks = new Set(['Skill', 'SkillSet', 'Library', 'Action', 'Hit', 'Projectile']);
const fields = new Map([['Markers', 'Marker'], ['Skills', 'Slot'], ['Channels', 'Channel'],
    ['Inputs', 'Input'], ['InputGroups', 'Group']]);

// JS offsets, like VS Code positions, count UTF-16 code units.
function tokenize(line) {
    const result = [];
    for (const m of line.matchAll(/\/\/.*|"(?:\\.|[^"\\])*"?|[_\p{L}][_\p{L}\p{N}]*|->|==|\.\.|[^\s]/gu)) {
        if (m[0].startsWith('//')) break;
        result.push({ text: m[0], column: m.index });
    }
    return result;
}

function fileKey(file) {
    const normalized = path.resolve(file);
    return process.platform === 'win32' ? normalized.toLowerCase() : normalized;
}

function scan(file, text) {
    const symbols = [], scopes = [], stack = [];
    const imports = new Map();
    let pending;
    const lines = text.split(/\r\n?|\n/);
    for (let line = 0; line < lines.length; ++line) {
        const owner = () => stack.at(-1)?.owner;
        scopes.push(owner());
        const record = (token, kind, target) => {
            if (!token || !identifier.test(token.text)) return;
            const symbol = { file, line, column: token.column, name: token.text, kind, owner: owner(), target };
            symbols.push(symbol);
            return symbol;
        };
        function statement(words) {
            if (!words.length) return;
            if (words[0].text === 'Override') words = words.slice(1);
            const [head, second, third, fourth] = words;
            if (!head) return;
            const key = head.text;
            const parent = stack.at(-1)?.key;
            let declaration;
            if (key === 'use' && second?.text.startsWith('"') && third?.text === 'as' && fourth) {
                const target = path.resolve(path.dirname(file), second.text.slice(1, -1).replace(/\\/g, '/'));
                imports.set(fourth.text, fileKey(target));
                record(fourth, 'Import', target);
            } else if (key === 'Const' || key === 'Template') {
                declaration = record(third, key);
            } else if (second?.text === '->') {
                record(head, 'Transition');
            } else if (second?.text === '=' && fields.has(parent)) {
                record(head, fields.get(parent), third?.text);
            } else if (parent === 'Params' && third?.text === '=') {
                record(second, 'Parameter');
            } else if (namedBlocks.has(key)) {
                declaration = record(second, key);
            } else if (parent === 'Timeline') {
                const index = words.findIndex(t => t.text === 'window');
                if (index >= 0) record(words[index + 1], 'Window');
            }
            pending = { key, owner: declaration || owner() };
        }
        let words = [];
        for (const token of tokenize(lines[line])) {
            if (token.text !== '{' && token.text !== '}') {
                words.push(token);
                continue;
            }
            statement(words);
            words = [];
            if (token.text === '{') stack.push(pending || { owner: owner() });
            else stack.pop();
            pending = undefined;
        }
        statement(words);
    }
    return { file, symbols, scopes, imports };
}

function definitions(docs, doc, lineText, line, character) {
    const parts = tokenize(lineText);
    const i = parts.findIndex(t => t.column <= character && character < t.column + t.text.length);
    const word = parts[i]?.text;
    if (!word) return [];
    const all = docs.flatMap(d => d.symbols);
    const root = file => all.filter(s => !s.owner && fileKey(s.file) === file && s.kind !== 'Import');
    if (word.startsWith('"') && parts[0].text === 'use') return root(doc.imports.get(parts[3]?.text));
    if (!identifier.test(word)) return [];
    if (doc.imports.has(word)) return root(doc.imports.get(word));
    const matches = all.filter(s => s.name === word);
    const before = parts[i - 1]?.text;
    if (before === '.') {
        const qualifier = parts[i - 2]?.text;
        const imported = doc.imports.get(qualifier);
        if (imported) return matches.filter(s => fileKey(s.file) === imported);
        const slot = doc.symbols.find(s => s.kind === 'Slot' && s.name === qualifier);
        return matches.filter(s => s.owner?.name === (slot?.target || qualifier));
    }
    const here = doc.symbols.filter(s => s.name === word);
    const exact = here.find(s => s.line === line && s.column === parts[i].column);
    if (exact) return [exact];
    const kind = { '@': 'Marker', within: 'Window', detect: 'Hit', OnHit: 'Hit', '->': 'Action', else: 'Action' }[before];
    if (kind) {
        const local = here.filter(s => s.kind === kind);
        const scoped = local.filter(s => s.owner && s.owner === doc.scopes[line]);
        return scoped.length ? scoped : local;
    }
    if (here.length) return here;
    return matches.filter(s => !s.owner && s.kind !== 'Import');
}

module.exports = { scan, sourcePattern, definitions, fileKey };
