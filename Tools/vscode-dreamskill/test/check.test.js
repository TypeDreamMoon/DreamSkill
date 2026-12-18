'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const path = require('node:path');
const { command, report, registerChecks } = require('../check');

const editor = path.resolve('Engine Bin', process.platform === 'win32' ? 'UnrealEditor-Cmd.exe' : 'UnrealEditor-Cmd');
const project = path.resolve('My Project', 'Game.uproject');
const file = path.resolve('Skills & Tests (3)', '冰刃.dsk');
const set = path.resolve('Skills & Tests (3)', 'Rin.dsks');

test('only check commandlets with separate arguments; spaces, Unicode and metacharacters stay in the path', () => {
    for (const source of [file, set, file + 'l']) {
        const job = command(editor, project, source);
        assert.equal(job.editor, editor);
        assert.equal(job.options.shell, false);
        assert.equal(job.options.windowsHide, true);
        assert.ok(job.options.timeout > 0);
        assert.deepEqual(job.args.slice(0, 4), [project, '-run=DreamSkill', '-Check', (source === set ? '-Set=' : '-File=') + source]);
        assert.deepEqual(job.args.slice(4), ['-unattended', '-nop4', '-NullRHI', '-nosplash', '-stdout', '-FullStdOutLogOutput', '-UTF8Output']);
    }
});

test('reject other launchers, non-local paths and extra switches', () => {
    for (const exe of ['UnrealEditor-Cmd.exe', editor + '.bat', path.resolve('pwsh.exe'), '//host/UnrealEditor-Cmd.exe']) {
        assert.throws(() => command(exe, project, file));
    }
    for (const source of ['relative.dsk', '//host/share/a.dsk', file + '.txt', file + ' -Build.dsk', file + '\n.dsk', file + '".dsk']) {
        assert.throws(() => command(editor, project, source));
    }
    assert.throws(() => command(editor, project + '.cmd', file));
});

test('Unreal diagnostics use zero-based editor offsets and remove duplicate log summaries', () => {
    const message = '[2026.01.01][  0]LogDreamSkillCheck: Error: ' + file + '(12,3): DSK2005 Too deep.';
    const output = message + '\r\n' + message + '\nLogDreamSkillCheck: Display: Syntax check: 1 file(s), 1 failed.';
    assert.deepEqual(report(output, file), { completed: false,
        issues: [{ file, line: 11, column: 2, code: 'DSK2005', message: 'Too deep.' }] });
    assert.equal(report('LogDreamSkillCheck: Display: Syntax check: 1 file(s), 0 failed.', file).completed, true);
    assert.equal(report('LogDreamSkillSet: Display: Checked Set=Rin Version=unpublished', set).completed, true);
    assert.equal(report('Engine startup failed', set).completed, false);
    assert.equal(report('LogDreamSkillCheck: Display: Syntax check: 1 file(s), 0 failed.', set).completed, false);
});

test('set issues resolve below the set folder only', () => {
    const lines = ['Common/Frost.dskl', '../Other.dsk', 'notes.txt', '//host/file.dsk', 'Actors.dtr']
        .map(s => 'LogDreamSkillSet: Error: ' + s + '(1,1): DSK1105 Header').join('\n');
    assert.deepEqual(report(lines, set).issues.map(i => i.file),
        ['Common/Frost.dskl', 'Actors.dtr'].map(s => path.resolve(path.dirname(set), s)));
});

test('command handlers enforce trust and locality even outside menus', async () => {
    const handlers = new Map(), errors = [];
    let choices = 0;
    const vscode = {
        workspace: { isTrusted: false, onDidChangeTextDocument() {} }, env: {},
        commands: { registerCommand(name, fn) { handlers.set(name, fn); } },
        languages: { createDiagnosticCollection() {} },
        window: {
            createOutputChannel() {},
            showOpenDialog() { ++choices; return undefined; },
            showErrorMessage(e) { errors.push(e); }
        }
    };
    registerChecks(vscode, { subscriptions: [] });
    await handlers.get('dreamskill.configure')();
    await handlers.get('dreamskill.check')();
    vscode.workspace.isTrusted = true;
    vscode.env.remoteName = 'ssh-remote';
    await handlers.get('dreamskill.configure')();
    await handlers.get('dreamskill.check')();
    assert.equal(errors.length, 4);
    assert.ok(errors.every(e => e.includes('trusted local')));
    assert.equal(choices, 0);
    vscode.env.remoteName = undefined;
    await handlers.get('dreamskill.configure')();
    assert.equal(choices, 1);
});
