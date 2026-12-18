// Copyright DreamMoon. All Rights Reserved.
'use strict';

const path = require('node:path');
const fs = require('node:fs/promises');
const { execFile } = require('node:child_process');
const { fileKey, sourcePattern } = require('./symbols');

function localPath(file) {
    // Forbid UNC/device paths and option-like fragments that Unreal might parse a second time.
    return typeof file === 'string' && path.isAbsolute(file) && !/^[\\/]{2}|["\x00-\x1f]|\s[-@]/.test(file)
        && (process.platform !== 'win32' || /^[a-z]:[\\/]/i.test(file));
}

function validateSelection(editor, project) {
    const exe = process.platform === 'win32' ? 'UnrealEditor-Cmd.exe' : 'UnrealEditor-Cmd';
    if (![editor, project].every(localPath) || path.basename(editor).toLowerCase() !== exe.toLowerCase()
        || !/\.uproject$/i.test(project)) {
        throw new Error('Select a local UnrealEditor-Cmd and .uproject.');
    }
}

function command(editor, project, source) {
    validateSelection(editor, project);
    if (!localPath(source) || !sourcePattern.test(source)) throw new Error('Select a local DreamSkill source.');
    const mode = /\.dsks$/i.test(source) ? '-Set=' : '-File=';
    return {
        editor,
        args: [project, '-run=DreamSkill', '-Check', mode + source, '-unattended', '-nop4',
            '-NullRHI', '-nosplash', '-stdout', '-FullStdOutLogOutput', '-UTF8Output'],
        options: { cwd: path.dirname(editor), shell: false, windowsHide: true, timeout: 180000, maxBuffer: 16 * 1024 * 1024 }
    };
}

async function verifyFile(file) {
    if (!localPath(file)) throw new Error('Only absolute local paths are supported.');
    const resolved = await fs.realpath(file);
    if (!localPath(resolved) || fileKey(resolved) !== fileKey(file) || !(await fs.stat(resolved)).isFile()) {
        throw new Error('Select the local file directly, without links or junctions.');
    }
}

function report(text, source) {
    const issues = new Map();
    const set = /\.dsks$/i.test(source);
    let completed = false;
    for (const line of text.split(/\r?\n/)) {
        if (set ? /LogDreamSkillSet:\s+Display:\s+Checked Set=/.test(line)
            : /LogDreamSkillCheck:\s+Display:\s+Syntax check: 1 file\(s\), 0 failed\./.test(line)) {
            completed = true;
        }
        const m = /LogDreamSkill(?:Set|Check):\s+Error:\s+(.+?)\((\d+),(\d+)\):\s+([A-Z]+\d+)\s+(.+)$/.exec(line);
        if (!m) continue;
        const [, origin, row, column, code, message] = m;
        if (/^[\\/]{2}/.test(origin)) continue;
        const file = path.resolve(path.dirname(source), origin);
        const relative = path.relative(path.dirname(source), file);
        if (!localPath(file) || relative.startsWith('..') || path.isAbsolute(relative)) continue;
        if (set ? !/\.(?:dsk|dsks|dskl|dtr|dstage)$/i.test(file) : fileKey(file) !== fileKey(source)) continue;
        const issue = { file, line: Math.max(0, +row - 1), column: Math.max(0, +column - 1), code, message };
        issues.set(JSON.stringify(issue), issue);
    }
    return { completed, issues: [...issues.values()] };
}

function registerChecks(vscode, context) {
    const { workspace, window, commands, env } = vscode;
    const diagnostics = vscode.languages.createDiagnosticCollection('DreamSkill');
    const log = window.createOutputChannel('DreamSkill');
    // Session-only choices. No executable path, flags or commands are accepted from workspace files.
    let selected, running, revision = 0;
    function requireLocal() {
        if (!workspace.isTrusted || env.remoteName) throw new Error('DreamSkill checks require a trusted local workspace.');
    }
    async function choose(title, filters) {
        const [uri] = await window.showOpenDialog({ title, filters, canSelectMany: false, canSelectFiles: true,
            canSelectFolders: false }) || [];
        if (!uri) return;
        if (uri.scheme !== 'file') throw new Error('Select a local file.');
        await verifyFile(uri.fsPath);
        return uri.fsPath;
    }
    async function configure() {
        requireLocal();
        const editor = await choose('Select UnrealEditor-Cmd', process.platform === 'win32' ? { Executable: ['exe'] } : undefined);
        if (!editor) return;
        const project = await choose('Select the trusted Unreal project', { Unreal: ['uproject'] });
        if (!project) return;
        validateSelection(editor, project);
        selected = { editor, project };
        diagnostics.clear();
        return selected;
    }
    async function check() {
        requireLocal();
        const doc = window.activeTextEditor?.document;
        if (!doc || doc.uri.scheme !== 'file' || !sourcePattern.test(doc.fileName) || !workspace.getWorkspaceFolder(doc.uri)) {
            throw new Error('Open a DreamSkill source inside the local workspace.');
        }
        const source = doc.fileName;
        const choice = selected || await configure();
        if (!choice) return;
        const atStart = revision;
        await Promise.all([choice.editor, choice.project, source].map(verifyFile));
        if (doc.isDirty || (/\.dsks$/i.test(source) && workspace.textDocuments.some(d => d.isDirty
            && /\.(dsk|dsks|dskl|dtr|dstage)$/i.test(d.fileName)))) {
            throw new Error('Save changes before checking. DreamSkill only reads files from disk.');
        }
        const job = command(choice.editor, choice.project, source);
        if (running) throw new Error('A DreamSkill check is already running.');
        requireLocal();
        diagnostics.clear();
        log.clear();
        log.appendLine([job.editor, ...job.args].join('\n'));
        await window.withProgress({ location: vscode.ProgressLocation.Notification, cancellable: true,
            title: 'DreamSkill · Checking ' + path.basename(source) }, async (_, cancellation) => {
            if (cancellation.isCancellationRequested) return;
            const result = await new Promise(resolve => {
                requireLocal();
                if (running) throw new Error('A DreamSkill check is already running.');
                const child = execFile(job.editor, job.args, job.options, (error, stdout, stderr) => {
                    running = undefined;
                    resolve({ error, text: stdout + '\n' + stderr });
                });
                running = child;
                cancellation.onCancellationRequested(() => child.kill());
            });
            if (cancellation.isCancellationRequested) return;
            log.appendLine(result.text);
            if (revision !== atStart || choice !== selected) throw new Error('Sources or settings changed. Check again.');
            const { completed, issues } = report(result.text, source);
            const groups = new Map();
            for (const issue of issues) {
                const range = new vscode.Range(issue.line, issue.column, issue.line, issue.column + 1);
                const d = new vscode.Diagnostic(range, issue.message, vscode.DiagnosticSeverity.Error);
                d.source = 'DreamSkill';
                d.code = issue.code;
                if (!groups.has(issue.file)) groups.set(issue.file, []);
                groups.get(issue.file).push(d);
            }
            for (const [file, group] of groups) diagnostics.set(vscode.Uri.file(file), group);
            if (issues.length) {
                window.showWarningMessage('DreamSkill found ' + issues.length + ' issue(s). See Problems.');
            } else if (result.error || !completed) {
                log.show(true);
                const reason = result.error?.killed ? 'timeout' : result.error?.code ?? 'no check summary';
                throw new Error('DreamSkill check failed (' + reason + '). See DreamSkill output.');
            } else {
                window.showInformationMessage('DreamSkill check passed · ' + path.basename(source));
            }
        });
    }
    function register(name, action) {
        return commands.registerCommand('dreamskill.' + name, async () => {
            try { await action(); } catch (error) { window.showErrorMessage(error.message); }
        });
    }
    context.subscriptions.push(diagnostics, log, register('configure', configure), register('check', check),
        workspace.onDidChangeTextDocument(({ document }) => {
            if (/\.(dsk|dsks|dskl|dtr|dstage)$/i.test(document.fileName)) {
                revision++;
                diagnostics.clear();
            }
        }), { dispose() { running?.kill(); } });
}

module.exports = { command, report, registerChecks };
