'use strict';
/* عميل LSP لتبيان: يشغّل «tibyan lsp» ويصل المحرر به.
 *
 * ترتيب البحث عن المترجم:
 *   ١) إعداد tibyan.path إن كان مكتوبًا
 *   ٢) tibyan في PATH
 *   ٣) النسخة المرفقة داخل الإضافة (bin/<platform>-<arch>/tibyan[.exe])
 * فلا يحتاج المستخدم أي خطوة بعد تثبيت الإضافة.
 */
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const vscode = require('vscode');
const { LanguageClient, TransportKind } = require('vscode-languageclient/node');

/** @type {LanguageClient | undefined} */
let client;

const AGENTS_FILE = 'AGENTS.md';
const DECLINED_KEY = (folderUri) => `tibyan.agentsMd.declined:${folderUri}`;
const CREATED_KEY = (folderUri) => `tibyan.agentsMd.created:${folderUri}`;

function config() {
    return vscode.workspace.getConfiguration('tibyan');
}

/** المترجم المرفق مع الإضافة، إن وُجد لمنصّتنا */
function bundledServer(context) {
    const name = process.platform === 'win32' ? 'tibyan.exe' : 'tibyan';
    const dir = `${process.platform}-${process.arch}`;
    const full = path.join(context.extensionPath, 'bin', dir, name);
    try {
        if (!fs.existsSync(full)) return undefined;
        if (process.platform !== 'win32') fs.chmodSync(full, 0o755);
        return full;
    } catch (err) {
        return undefined;
    }
}

function onPath(command) {
    try {
        const probe = spawnSync(command, ['--version'], { encoding: 'utf8', timeout: 5000 });
        return !probe.error && probe.status === 0;
    } catch (err) {
        return false;
    }
}

function resolveServer(context) {
    const cfg = config();
    const configured = (cfg.get('path') || '').trim() || (cfg.get('executablePath') || '').trim();
    if (configured) return configured;
    if (onPath('tibyan')) return 'tibyan';
    const bundled = bundledServer(context);
    if (bundled) return bundled;
    return undefined;
}

function serverOptions(command) {
    return {
        command,
        args: ['lsp'],
        transport: TransportKind.stdio,
        options: { cwd: vscode.workspace.workspaceFolders?.[0]?.uri.fsPath }
    };
}

function startClient(context) {
    const command = resolveServer(context);
    if (!command) {
        vscode.window.showErrorMessage(
            'تبيان: لم أجد المترجم. اضبط الإعداد tibyan.path على مسار tibyan، ' +
            'أو ثبّت تبيان في PATH، أو أعد تثبيت الإضافة (فيها نسخة للمنصّات الشائعة). ' +
            'التلوين يعمل بلا مترجم، أما التشخيصات والإكمال فتريده.');
        return Promise.resolve();
    }
    const trace = config().get('trace.server') || 'off';
    const clientOptions = {
        documentSelector: [{ scheme: 'file', language: 'tibyan' }],
        synchronize: {
            fileEvents: vscode.workspace.createFileSystemWatcher('**/*.tbn')
        },
        outputChannelName: 'تبيان',
        traceOutputChannel: vscode.window.createOutputChannel('تبيان — حوار LSP')
    };
    client = new LanguageClient('tibyan', 'خادم لغة تبيان', serverOptions(command),
        clientOptions, trace === 'off');
    return client.start();
}

/* ---------- AGENTS.md: نسخة تعليمات المشروع مرة واحدة ---------- */

function hasTibyanFile(folder) {
    // بحث سريع: أول ملف .tbn داخل المجلد (بلا node_modules ولا مجلدات مخفية)
    const found = vscode.workspace.findFiles(
        new vscode.RelativePattern(folder, '{*.tbn,**/*.tbn}'),
        '**/{node_modules,.git}/**', 1);
    return Promise.resolve(found).then((list) => list.length > 0);
}

function maybeCreateAgentsMd(context) {
    const folders = vscode.workspace.workspaceFolders || [];
    const tasks = folders.map(async (folder) => {
        const key = folder.uri.toString();
        if (context.globalState.get(DECLINED_KEY(key))) return;
        if (context.globalState.get(CREATED_KEY(key))) return;
        const target = path.join(folder.uri.fsPath, AGENTS_FILE);
        if (fs.existsSync(target)) return;
        if (!(await hasTibyanFile(folder))) return;

        const source = path.join(context.extensionPath, 'assets', AGENTS_FILE);
        try {
            fs.copyFileSync(source, target);
        } catch (err) {
            return;
        }
        await context.globalState.update(CREATED_KEY(key), true);
        const undo = 'تراجع';
        const answer = await vscode.window.showInformationMessage(
            `تبيان: أضفت ${AGENTS_FILE} فيه تعليمات اللغة لهذا المشروع (النحو، الكلمات، الفخاخ، أهم الدوال).`,
            undo);
        if (answer === undo) {
            try {
                if (fs.existsSync(target)) fs.unlinkSync(target);
            } catch (err) {
                /* لا شيء: الملف رُبما حُذف يدويًا */
            }
            await context.globalState.update(CREATED_KEY(key), undefined);
            await context.globalState.update(DECLINED_KEY(key), true);
        }
    });
    return Promise.all(tasks);
}

function activate(context) {
    context.subscriptions.push(
        vscode.commands.registerCommand('tibyan.restartServer', async () => {
            if (client) {
                await client.stop();
                client = undefined;
            }
            await startClient(context);
            vscode.window.showInformationMessage('تبيان: أُعيد تشغيل خادم اللغة');
        })
    );
    startClient(context).catch((err) => {
        vscode.window.showErrorMessage(
            'تبيان: تعذّر تشغيل «tibyan lsp». تأكد أن المترجم مثبّت في PATH ' +
            'أو اضبط tibyan.path. التفصيل: ' + err.message);
    });
    maybeCreateAgentsMd(context).catch(() => {
        /* نسخة التعليمات إضافة لطيفة: فشلها لا يعطّل الإضافة */
    });
}

function deactivate() {
    return client ? client.stop() : undefined;
}

module.exports = { activate, deactivate };
