// Copyright DreamMoon. All Rights Reserved.
'use strict';

const vscode = require('vscode');
const { registerChecks } = require('./check');
const { scan, sourcePattern, definitions, fileKey } = require('./symbols');

const selector = { scheme: 'file', language: 'dreamskill' };
const files = '**/*.{dsk,dsks,dskl}';
const excluded = '**/{.git,node_modules,Binaries,Saved,Intermediate,DerivedDataCache}/**';

function location(s) {
    return new vscode.Location(vscode.Uri.file(s.file),
        new vscode.Range(s.line, s.column, s.line, s.column + s.name.length));
}

function symbol(s) {
    const kinds = vscode.SymbolKind;
    const kind = { Library: kinds.Module, Skill: kinds.Class, SkillSet: kinds.Namespace, Action: kinds.Method,
        Const: kinds.Constant, Template: kinds.Function, Marker: kinds.Event, Transition: kinds.Event }[s.kind];
    return new vscode.SymbolInformation(s.name, kind ?? kinds.Field, s.owner?.name || s.kind, location(s));
}

// Never load an arbitrary path from a use statement. Only resolve against workspace and open documents.
async function sources(token, current) {
    const docs = new Map();
    for (const doc of vscode.workspace.textDocuments) {
        if (doc.uri.scheme === 'file' && sourcePattern.test(doc.fileName)) {
            docs.set(fileKey(doc.fileName), doc === current?.document ? current.index : scan(doc.fileName, doc.getText()));
        }
    }
    const uris = await vscode.workspace.findFiles(files, excluded, undefined, token);
    for (const uri of uris) {
        if (token.isCancellationRequested) return [];
        if (uri.scheme !== 'file' || docs.has(fileKey(uri.fsPath))) continue;
        try {
            const content = await vscode.workspace.fs.readFile(uri);
            docs.set(fileKey(uri.fsPath), scan(uri.fsPath, Buffer.from(content).toString('utf8')));
        } catch {
            // A file may disappear or become inaccessible between enumeration and read.
        }
    }
    return [...docs.values()];
}

function activate(context) {
    registerChecks(vscode, context);
    context.subscriptions.push(
        vscode.languages.registerDocumentSymbolProvider(selector, {
            provideDocumentSymbols(document) {
                return scan(document.fileName, document.getText()).symbols.map(symbol);
            }
        }),
        vscode.languages.registerDefinitionProvider(selector, {
            async provideDefinition(document, position, token) {
                const index = scan(document.fileName, document.getText());
                const line = document.lineAt(position.line).text;
                const docs = await sources(token, { document, index });
                return definitions(docs, index, line, position.line, position.character).map(location);
            }
        }),
        vscode.languages.registerWorkspaceSymbolProvider({
            async provideWorkspaceSymbols(query, token) {
                const key = query.toLowerCase();
                return (await sources(token)).flatMap(d => d.symbols)
                    .filter(s => s.name.toLowerCase().includes(key)).map(symbol);
            }
        })
    );
}

module.exports = { activate };
